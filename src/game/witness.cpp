#include "game/witness.h"

#include <algorithm>
#include <cmath>
#include <memory>

#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/brain_table.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/noise.h"
#include "game/npc_ref.h"
#include "game/sound_field.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

static_assert(kVerbRelDelta[kVerbKill] == kKillRelationDelta,
              "цена глагола «убить» (verbs.csv) обязана равняться прежней "
              "kKillRelationDelta — поведение матрицы сохранено по выводу");

static_assert(kDeedNotPerson == kInvalidNpc - 1u,
              "kDeedNotPerson обязан быть kInvalidNpc - 1 (deed.h)");

namespace {

constexpr int kRepDecayShift = 8;
constexpr int kBucketDim = 32;
constexpr int kBucketMask = kBucketDim - 1;
constexpr float kBucketM = kWorldExtent / static_cast<float>(kBucketDim);
constexpr std::size_t kBucketCount =
    static_cast<std::size_t>(kBucketDim * kBucketDim * kBucketDim);
constexpr int kLocalShellMax = 4;
constexpr std::size_t kWitnessCap = 16384u;
constexpr std::uint32_t kEmpty = ~std::uint32_t{0};

static_assert((kBucketDim & (kBucketDim - 1)) == 0);
static_assert(kLocalShellMax * 2 < kBucketDim);
static_assert(kRelFactionCount <= 8u);

bool finite3(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

int bucket_coord(float v) {
    return static_cast<int>(std::floor(wrapf(v, kWorldExtent) / kBucketM)) &
           kBucketMask;
}

std::uint32_t bucket_index(int bx, int by, int bz) {
    return static_cast<std::uint32_t>(((bz & kBucketMask) << 10) |
                                      ((by & kBucketMask) << 5) |
                                      (bx & kBucketMask));
}

int bucket_torus_delta(int a, int b) {
    int d = (b - a) & kBucketMask;
    if (d > kBucketDim / 2) d -= kBucketDim;
    return d < 0 ? -d : d;
}

struct WitnessEntry {
    Entity e;
    vec3 pos;
    NpcId id;
    float hear;
    float hearDb;
    float sight;
    std::uint8_t rowW;
    std::uint8_t bx;
    std::uint8_t by;
    std::uint8_t bz;
};

struct WitnessScratch {
    WitnessEntry bodies[kWitnessCap];
    std::uint32_t bucketHead[kBucketCount];
    std::uint8_t bucketFactions[kBucketCount];
    std::uint32_t bucketNext[kWitnessCap];
    std::uint32_t factionHead[kRelFactionCount];
    std::uint32_t factionNext[kWitnessCap];
    std::uint32_t touchedBuckets[kWitnessCap];
    bool ready = false;
};

}

WitnessTick witness_step(Registry& reg, NpcPool& pool, FactionRelations& rel,
                         EventBus& bus, FloorRooms& rooms, Chronicle& chron,
                         const World& world, LayerId layer, std::int16_t floor,
                         std::uint64_t tick, const SoundField* sound,
                         const SubField<CellType>* subMat,
                         const LightVisBake* lightVis,
                         const LampTable* lamps) {
    WitnessTick out;

    if (tick % static_cast<std::uint64_t>(kSimHz) == 0) {
        for (RoomRecord& rec : rooms.records) {
            if (rec.rep == 0) continue;
            int step = rec.rep / (1 << kRepDecayShift);
            if (step == 0) step = rec.rep > 0 ? 1 : -1;
            rec.rep = static_cast<std::int16_t>(rec.rep - step);
        }
    }

    const std::size_t n = bus.size();
    const Event* batch = bus.events();
    constexpr std::size_t kDedupCap = 64;
    std::uint16_t seenDeeds[kDedupCap];
    std::size_t seenDeedCount = 0;

    static thread_local std::unique_ptr<WitnessScratch> scratchPtr;
    WitnessScratch* s = nullptr;
    bool censusBuilt = false;
    bool censusOverflow = false;
    std::size_t bodyCount = 0;
    std::size_t touchedCount = 0;
    std::uint8_t floorFactionMask = 0;
    float maxWitSight = 0.0f;
    float maxWitHear = 0.0f;

    auto ensure_census = [&]() {
        if (censusBuilt) return;
        censusBuilt = true;
        if (!scratchPtr) scratchPtr = std::make_unique<WitnessScratch>();
        s = scratchPtr.get();
        if (!s->ready) {
            std::fill_n(s->bucketHead, kBucketCount, kEmpty);
            std::fill_n(s->bucketFactions, kBucketCount, std::uint8_t{0});
            s->ready = true;
        }
        std::fill_n(s->factionHead, kRelFactionCount, kEmpty);
        auto view = reg.view<const NpcRef, const Transform>();
        for (auto w : view) {
            if (reg.any_of<Dead, Corpse>(w)) continue;
            const Transform& tr = view.get<const Transform>(w);
            if (tr.layer != layer || !finite3(tr.pos)) continue;
            const NpcRef& wref = view.get<const NpcRef>(w);
            const NpcId wid = wref.id;
            if (!npc_ref_current(pool, wref) || !pool.alive(wid)) continue;
            const std::uint8_t rowW = rel_row(pool, wid);
            if (rowW >= kRelFactionCount) continue;
            if (bodyCount >= kWitnessCap) {
                censusOverflow = true;
                break;
            }
            const BrainTraits& bt = brain_traits(pool.brain(wid));
            const float rawHear =
                bt.hearing * body_quantity(reg, w, Quantity::Hearing, tick);
            const float witHear =
                (std::isfinite(rawHear) && rawHear > 0.0f) ? rawHear : 0.0f;
            const float hearDb =
                witHear > 0.0f ? (20.0f * std::log10(witHear)) : 0.0f;
            float witSight = 0.0f;
            if (reg.try_get<const Look>(w) != nullptr) {
                const float rawSight =
                    bt.sightM *
                    std::max(0.0f,
                             body_quantity(reg, w, Quantity::SightRange, tick));
                if (std::isfinite(rawSight) && rawSight > 0.0f)
                    witSight = rawSight;
            }
            if (witSight > maxWitSight) maxWitSight = witSight;
            if (witHear > maxWitHear) maxWitHear = witHear;
            const int bx = bucket_coord(tr.pos.x);
            const int by = bucket_coord(tr.pos.y);
            const int bz = bucket_coord(tr.pos.z);
            const std::uint32_t bi = bucket_index(bx, by, bz);
            const std::uint32_t idx = static_cast<std::uint32_t>(bodyCount++);
            s->bodies[idx] = WitnessEntry{
                w, tr.pos, wid, witHear, hearDb, witSight, rowW,
                static_cast<std::uint8_t>(bx), static_cast<std::uint8_t>(by),
                static_cast<std::uint8_t>(bz)};
            if (s->bucketHead[bi] == kEmpty)
                s->touchedBuckets[touchedCount++] = bi;
            s->bucketNext[idx] = s->bucketHead[bi];
            s->bucketHead[bi] = idx;
            const std::uint8_t fbit = static_cast<std::uint8_t>(1u << rowW);
            s->bucketFactions[bi] =
                static_cast<std::uint8_t>(s->bucketFactions[bi] | fbit);
            floorFactionMask =
                static_cast<std::uint8_t>(floorFactionMask | fbit);
            s->factionNext[idx] = s->factionHead[rowW];
            s->factionHead[rowW] = idx;
        }
    };

    for (std::size_t i = 0; i < n; ++i) {
        const Event& ev = batch[i];
        if (ev.type != EventType::Deed) continue;
        bool duplicate = false;
        for (std::size_t j = 0; j < seenDeedCount; ++j) {
            const Event& prev = batch[seenDeeds[j]];
            if (prev.a == ev.a && prev.b == ev.b && prev.c == ev.c && prev.tick == ev.tick) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;
        if (seenDeedCount < kDedupCap) seenDeeds[seenDeedCount++] = static_cast<std::uint16_t>(i);
        ++out.deeds;

        const std::uint8_t verb = deed_verb(ev.c);
        if (verb >= kVerbCount) continue;
        if (kVerbRelDelta[verb] == 0 && kVerbRepDelta[verb] == 0) continue;
        if (ev.b == kDeedNotPerson) continue;

        int dx = 0, dy = 0, dz = 0;
        deed_cell(ev.c, dx, dy, dz);
        dx = wrap_macro(dx);
        dy = wrap_macro(dy);
        dz = wrap_macro(dz);
        const vec3 deedPos{(static_cast<float>(dx) + 0.5f) * kCellSize,
                           (static_cast<float>(dy) + 0.5f) * kCellSize,
                           (static_cast<float>(dz) + 0.5f) * kCellSize};

        const Entity actor = static_cast<Entity>(ev.a);
        if (actor == entt::null || !reg.valid(actor)) continue;
        if (!reg.all_of<NpcRef>(actor)) continue;
        if (const auto* actorTr = reg.try_get<const Transform>(actor);
            actorTr != nullptr && actorTr->layer != layer)
            continue;
        const NpcRef& actorRef = reg.get<const NpcRef>(actor);
        const NpcId actorId = actorRef.id;
        const NpcHandle actorHandle = npc_handle(actorId, actorRef.gen);
        if (!pool.handle_owns_row(actorHandle)) continue;
        const std::uint8_t rowA = rel_row(pool, actorId);
        if (rowA >= kRelFactionCount) continue;

        const NpcHandle victimHandle = ev.b;
        const NpcId victim = npc_handle_id(victimHandle);
        const bool hasVictim = victimHandle != kInvalidHandle && pool.handle_owns_row(victimHandle);
        const bool overSelf = hasVictim && victimHandle == actorHandle;
        const std::uint8_t rowV = hasVictim ? rel_row(pool, victim) : 0;
        const bool combatVerb = (verb == kVerbStrike || verb == kVerbKill);
        const Offence* actorOff = combatVerb ? reg.try_get<const Offence>(actor) : nullptr;
        const bool selfDefense = hasVictim && actorOff != nullptr &&
                                 actorOff->whoHandle == victimHandle &&
                                 !actorOff->retaliatory;

        const RoomId rid = room_at(rooms, dx, dy, dz);
        const bool validRoom = (rid != kNoRoom && rid <= rooms.records.size());
        RoomRecord* rec = validRoom ? &rooms.records[rid - 1] : nullptr;
        if (validRoom && room_offers(rooms, rid, verb)) {
            ++out.free;
            continue;
        }

        ensure_census();

        std::uint8_t seenMask = 0;
        bool anyWitness = false;
        const SoundRow deedSound = kVerbSound[verb];
        const float deedDb = deedSound < SoundRow::Count ? sound_def(deedSound).levelDb : 0.0f;
        const float rawActorNoise = body_quantity(reg, actor, Quantity::Noise, tick);
        const float actorNoise =
            (std::isfinite(rawActorNoise) && rawActorNoise > 0.0f) ? rawActorNoise : 0.0f;
        const bool hasDeedSound = deedDb > 0.0f && actorNoise > 0.0f;
        const float effDeedDb =
            hasDeedSound ? (deedDb + 20.0f * std::log10(actorNoise)) : 0.0f;
        const float rawActorVis =
            brain_traits(pool.brain(actorId)).vis *
            std::max(0.0f, body_quantity(reg, actor, Quantity::Visibility, tick));
        const float actorVis =
            (std::isfinite(rawActorVis) && rawActorVis > 0.0f) ? rawActorVis : 0.0f;

        auto apply_witness = [&](std::uint8_t rowW) {
            anyWitness = true;
            if (overSelf) return;
            if (rowW == rowA) return;
            const std::uint8_t fbit = static_cast<std::uint8_t>(1u << rowW);
            if ((seenMask & fbit) != 0u) return;
            seenMask = static_cast<std::uint8_t>(seenMask | fbit);

            if (hasVictim && rel.at(rowW, rowV) < 0) return;
            if (selfDefense) return;

            int delta = kVerbRelDelta[verb];
            if (rec != nullptr && rec->owner >= 1 &&
                rec->owner <= kSocietyCount &&
                static_cast<std::uint8_t>(rec->owner - 1) == rowW)
                delta = delta * kVerbTurfMultE3[verb] / 1000;
            if (hasVictim && rowV == rowW)
                delta = delta * kVerbVictimMultE3[verb] / 1000;
            if (delta == 0) return;

            (void)rel.add_mutual(rowA, rowW, delta);
            ++out.changes;
        };

        auto test_entry = [&](const WitnessEntry& wb) {
            if (wb.e == actor || wb.id == actorId) return;
            const std::uint8_t fbit = static_cast<std::uint8_t>(1u << wb.rowW);
            if (anyWitness && (wb.rowW == rowA || (seenMask & fbit) != 0u))
                return;
            const float dist2 = wrap_dist2(wb.pos, deedPos, kWorldExtent);
            if (!std::isfinite(dist2)) return;

            bool perceived = false;
            if (hasDeedSound && wb.hear > 0.0f) {
                const float hearM = sound_free_range_m(effDeedDb + wb.hearDb);
                if (hearM > 0.0f && dist2 <= hearM * hearM)
                    perceived = sound_eval_point(sound, world.grid(), subMat,
                                                 deedPos, wb.pos, effDeedDb,
                                                 wb.hear, kBodyBandHz)
                                    .audible;
            }
            if (!perceived && wb.sight > 0.0f && actorVis > 0.0f) {
                const float maxSight = wb.sight * actorVis;
                if (dist2 <= maxSight * maxSight)
                    perceived = perceive_sees(reg, world.grid(), wb.e, actor,
                                              deedPos, deedPos,
                                              &world.gravity(), tick, lightVis,
                                              lamps, subMat, &pool);
            }
            if (!perceived) return;
            apply_witness(wb.rowW);
        };

        if (!censusOverflow) {
            const float maxSightDist = maxWitSight * actorVis;
            const float maxHearDist =
                (hasDeedSound && maxWitHear > 0.0f)
                    ? sound_free_range_m(effDeedDb +
                                         20.0f * std::log10(maxWitHear))
                    : 0.0f;
            const float maxDist = std::max(maxSightDist, maxHearDist);
            if (maxDist > 0.0f && floorFactionMask != 0u) {
                const float clampedMax =
                    std::min(maxDist, kWorldExtent * 0.87f);
                const float maxDist2 = clampedMax * clampedMax;
                const int maxRad = std::min(
                    kBucketDim / 2,
                    static_cast<int>(std::ceil(clampedMax / kBucketM)));
                const int localRad = std::min(maxRad, kLocalShellMax);
                const int cx = bucket_coord(deedPos.x);
                const int cy = bucket_coord(deedPos.y);
                const int cz = bucket_coord(deedPos.z);
                const std::uint8_t otherMask = static_cast<std::uint8_t>(
                    floorFactionMask & ~static_cast<std::uint8_t>(1u << rowA));
                auto need_mask = [&]() -> std::uint8_t {
                    if (overSelf) return anyWitness ? std::uint8_t{0} : floorFactionMask;
                    return anyWitness
                               ? static_cast<std::uint8_t>(otherMask & ~seenMask)
                               : floorFactionMask;
                };

                for (int r = 0; r <= localRad; ++r) {
                    if (need_mask() == 0u) break;
                    for (int oz = -r; oz <= r; ++oz) {
                        const int az = oz < 0 ? -oz : oz;
                        const int ez = az > 0 ? az - 1 : 0;
                        for (int oy = -r; oy <= r; ++oy) {
                            const int ay = oy < 0 ? -oy : oy;
                            const int ey = ay > 0 ? ay - 1 : 0;
                            for (int ox = -r; ox <= r; ++ox) {
                                const int ax = ox < 0 ? -ox : ox;
                                if (ax != r && ay != r && az != r) continue;
                                const int ex = ax > 0 ? ax - 1 : 0;
                                const float minD2 =
                                    static_cast<float>(ex * ex + ey * ey +
                                                       ez * ez) *
                                    (kBucketM * kBucketM);
                                if (minD2 > maxDist2) continue;
                                const std::uint8_t curNeed = need_mask();
                                if (curNeed == 0u) break;
                                const std::uint32_t bi =
                                    bucket_index(cx + ox, cy + oy, cz + oz);
                                if ((s->bucketFactions[bi] & curNeed) == 0u)
                                    continue;
                                for (std::uint32_t idx = s->bucketHead[bi];
                                     idx != kEmpty; idx = s->bucketNext[idx]) {
                                    test_entry(s->bodies[idx]);
                                    if (overSelf && anyWitness) break;
                                }
                            }
                        }
                    }
                }

                if (maxRad > kLocalShellMax && need_mask() != 0u) {
                    for (std::uint8_t f = 0; f < kRelFactionCount; ++f) {
                        const std::uint8_t curNeed = need_mask();
                        if (curNeed == 0u) break;
                        const std::uint8_t fbit =
                            static_cast<std::uint8_t>(1u << f);
                        if ((curNeed & fbit) == 0u) continue;
                        for (std::uint32_t idx = s->factionHead[f];
                             idx != kEmpty; idx = s->factionNext[idx]) {
                            const WitnessEntry& wb = s->bodies[idx];
                            const int cheb = std::max(
                                bucket_torus_delta(cx, wb.bx),
                                std::max(bucket_torus_delta(cy, wb.by),
                                         bucket_torus_delta(cz, wb.bz)));
                            if (cheb <= kLocalShellMax) continue;
                            test_entry(wb);
                            if (overSelf && anyWitness) break;
                            if (anyWitness &&
                                (f == rowA || (seenMask & fbit) != 0u))
                                break;
                        }
                    }
                }
            }
        } else {
            auto view = reg.view<const NpcRef, const Transform>();
            for (auto w : view) {
                if (w == actor) continue;
                if (reg.any_of<Dead, Corpse>(w)) continue;
                const Transform& tr = view.get<const Transform>(w);
                if (tr.layer != layer || !finite3(tr.pos)) continue;
                const NpcRef& wref = view.get<const NpcRef>(w);
                const NpcId wid = wref.id;
                if (wid == actorId || !npc_ref_current(pool, wref) ||
                    !pool.alive(wid))
                    continue;
                const std::uint8_t rowW = rel_row(pool, wid);
                if (rowW >= kRelFactionCount) continue;
                const std::uint8_t fbit =
                    static_cast<std::uint8_t>(1u << rowW);
                if (anyWitness && (rowW == rowA || (seenMask & fbit) != 0u))
                    continue;
                const float dist2 = wrap_dist2(tr.pos, deedPos, kWorldExtent);
                if (!std::isfinite(dist2)) continue;
                bool perceived = false;
                if (hasDeedSound) {
                    const float rawWitHear =
                        brain_traits(pool.brain(wid)).hearing *
                        body_quantity(reg, w, Quantity::Hearing, tick);
                    const float witHear =
                        (std::isfinite(rawWitHear) && rawWitHear > 0.0f)
                            ? rawWitHear
                            : 0.0f;
                    if (witHear > 0.0f) {
                        const float hearM = sound_free_range_m(
                            effDeedDb + 20.0f * std::log10(witHear));
                        if (hearM > 0.0f && dist2 <= hearM * hearM)
                            perceived =
                                sound_eval_point(sound, world.grid(), subMat,
                                                 deedPos, tr.pos, effDeedDb,
                                                 witHear, kBodyBandHz)
                                    .audible;
                    }
                }
                if (!perceived) {
                    perceived = perceive_sees(reg, world.grid(), w, actor,
                                              deedPos, deedPos,
                                              &world.gravity(), tick, lightVis,
                                              lamps, subMat, &pool);
                }
                if (!perceived) continue;
                apply_witness(rowW);
                if (overSelf && anyWitness) break;
            }
        }

        if (anyWitness) {
            ++out.witnessed;
            if (rec != nullptr && !overSelf && !selfDefense) {
                const int nr = rec->rep + kVerbRepDelta[verb];
                rec->rep = static_cast<std::int16_t>(
                    nr < -32000 ? -32000 : (nr > 32000 ? 32000 : nr));
            }
            const std::uint64_t at = ev.tick != 0 ? ev.tick : tick;
            if (chron.file(at, verb, npc_handle(actorId, actorRef.gen),
                           hasVictim ? victimHandle : kInvalidHandle, floor,
                           rec != nullptr ? rid : kNoRoom))
                ++out.filed;
        }
    }

    if (censusBuilt) {
        for (std::size_t t = 0; t < touchedCount; ++t) {
            const std::uint32_t bi = s->touchedBuckets[t];
            s->bucketHead[bi] = kEmpty;
            s->bucketFactions[bi] = 0;
        }
    }
    return out;
}

}
