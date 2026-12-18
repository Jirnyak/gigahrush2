#include "game/witness.h"

#include <algorithm>
#include <cmath>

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

// rep −= rep / 256 раз в секунду: полураспад ≈ 3 мин — место помнит стычку дольше боя
constexpr int kRepDecayShift = 8;

bool finite3(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

} // namespace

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

    // Снапшот пачки ДО цикла: RelationChanged падают в то же кольцо
    // (образец relations_drain_deaths — иначе цикл ел бы собственный выход).
    const std::size_t n = bus.size();
    const Event* batch = bus.events();
    constexpr std::size_t kDedupCap = 64;
    std::uint16_t seenDeeds[kDedupCap];
    std::size_t seenDeedCount = 0;

    for (std::size_t i = 0; i < n; ++i) {
        const Event& ev = batch[i];
        if (ev.type != EventType::Deed) continue;
        bool duplicate = false;
        for (std::size_t s = 0; s < seenDeedCount; ++s) {
            const Event& prev = batch[seenDeeds[s]];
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
        // Деяние без цены — не деяние для этой системы (publish легален,
        // цена нулевая: новая цена = правка CSV, не правка здесь).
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

        // Жертва (опционально) — её строка нужна и гейту «враг свидетеля»,
        // и множителю «своя жертва».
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

        // СВИДЕТЕЛИ: воплощённые записи слоя, кроме актора. Дедуп по строке
        // матрицы — толпа одной фракции гнёт пару один раз за деяние.
        bool rowSeen[kRelFactionCount] = {};
        bool anyWitness = false;
        const SoundRow deedSound = kVerbSound[verb];
        const float deedDb = deedSound < SoundRow::Count ? sound_def(deedSound).levelDb : 0.0f;
        const float rawActorNoise = body_quantity(reg, actor, Quantity::Noise, tick);
        const float actorNoise =
            (std::isfinite(rawActorNoise) && rawActorNoise > 0.0f) ? rawActorNoise : 0.0f;
        const bool hasDeedSound = deedDb > 0.0f && actorNoise > 0.0f;
        const float effDeedDb =
            hasDeedSound ? (deedDb + 20.0f * std::log10(actorNoise)) : 0.0f;
        auto view = reg.view<const NpcRef, const Transform>();
        for (auto w : view) {
            if (w == actor) continue;
            if (reg.any_of<Dead, Corpse>(w)) continue;
            const Transform& tr = view.get<const Transform>(w);
            if (tr.layer != layer || !finite3(tr.pos)) continue;
            const NpcRef& wref = view.get<const NpcRef>(w);
            const NpcId wid = wref.id;
            if (wid == actorId || !npc_ref_current(pool, wref) || !pool.alive(wid)) continue;

            const std::uint8_t rowW = rel_row(pool, wid);
            if (rowW >= kRelFactionCount) continue;
            if (anyWitness && (rowW == rowA || rowSeen[rowW])) continue;

            const float dist2 = wrap_dist2(tr.pos, deedPos, kWorldExtent);
            if (!std::isfinite(dist2)) continue;

            bool perceived = false;
            if (hasDeedSound) {
                const float rawWitHear =
                    brain_traits(pool.brain(wid)).hearing *
                    body_quantity(reg, w, Quantity::Hearing, tick);
                const float witHear =
                    (std::isfinite(rawWitHear) && rawWitHear > 0.0f) ? rawWitHear : 0.0f;
                if (witHear > 0.0f) {
                    const float hearM = sound_free_range_m(
                        effDeedDb + 20.0f * std::log10(witHear));
                    if (hearM > 0.0f && dist2 <= hearM * hearM)
                        perceived = sound_eval_point(sound, world.grid(), subMat,
                                                     deedPos, tr.pos, effDeedDb,
                                                     witHear, kBodyBandHz)
                                        .audible;
                }
            }
            if (!perceived) {
                perceived = perceive_sees(reg, world.grid(), w, actor, deedPos,
                                          deedPos, &world.gravity(), tick,
                                          lightVis, lamps, subMat, &pool);
            }
            if (!perceived) continue;
            anyWitness = true;
            if (overSelf) break;

            if (rowW == rowA) continue;      // свои — преступление, не дипломатия
            if (rowSeen[rowW]) continue;     // эта фракция уже отреагировала
            rowSeen[rowW] = true;

            // Жертва, ВРАЖДЕБНАЯ свидетелю, зануляет цену для него:
            // лечишь врага — не заслуга, бьёшь врага — не преступление.
            if (hasVictim && rel.at(rowW, rowV) < 0) continue;
            if (selfDefense) continue;

            int delta = kVerbRelDelta[verb];
            if (rec != nullptr && rec->owner >= 1 &&
                rec->owner <= kSocietyCount &&
                static_cast<std::uint8_t>(rec->owner - 1) == rowW)
                delta = delta * kVerbTurfMultE3[verb] / 1000;
            if (hasVictim && rowV == rowW)
                delta = delta * kVerbVictimMultE3[verb] / 1000;
            if (delta == 0) continue;

            const std::int8_t nv = rel.add_mutual(rowA, rowW, delta);
            ++out.changes;
            bus.publish(EventType::RelationChanged, rowA, rowW,
                        pack_relation(nv), tick);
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
    return out;
}

} // namespace giga::game
