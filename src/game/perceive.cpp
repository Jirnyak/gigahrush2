#include "game/perceive.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "game/body_pose.h"
#include "game/body_kind.h"
#include "game/body_sheet.h"
#include "game/damage.h"
#include "game/deed.h"
#include "game/effect.h"
#include "game/event_bus.h"
#include "game/floor_place.h"
#include "game/item_charge.h"
#include "game/prey.h"
#include "game/light_vis_bake.h"
#include "game/look.h"
#include "game/mob_table.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga::game {

bool sight_blocked(const MacroGrid& grid, const vec3& eye, const vec3& at) {
    return sight_transmittance(grid, nullptr, eye, at) <= 0.0f;
}

namespace {

using Body = PerceiveBody;
using Said = PerceiveSaid;
using WitnessDeed = PerceiveDeed;

constexpr float kDegToRad = 3.14159265f / 180.0f;

float fov_cos_of_deg(std::uint8_t deg) {
    if (deg == 0u) return 2.0f;
    if (deg >= 180u) return -1.0f;
    return std::cos(static_cast<float>(deg) * kDegToRad);
}

struct SenseBase {
    float sightM;
    float fovCos;
    float hearing;
    float vis;
    float dark;
};

SenseBase sense_base_of(const MobDef& d) {
    return SenseBase{static_cast<float>(d.sightM), fov_cos_of_deg(d.fovDeg),
                     static_cast<float>(d.hearingE3) * 0.001f,
                     static_cast<float>(d.visE3) * 0.001f,
                     static_cast<float>(d.darkPct) * 0.01f};
}

bool finite3(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

float effective_fov_cos(float baseFovCos, float fovMult) {
    if (baseFovCos > 1.0f || !(fovMult > 0.0f) || !std::isfinite(fovMult))
        return 2.0f;
    if (std::fabs(fovMult - 1.0f) <= 1e-5f) return baseFovCos;
    constexpr float kPi = 3.14159265f;
    const float halfRad =
        std::clamp(std::acos(std::clamp(baseFovCos, -1.0f, 1.0f)) * fovMult,
                   0.0f, kPi);
    return std::cos(halfRad);
}

void census_bodies(Registry& reg, const NpcPool& pool, LayerId layer,
                   std::uint64_t tick, std::vector<Body>& out, FloorPlace& place,
                   float (&sideVis)[kFactionCount]) {
    out.clear();
    place_clear(place);
    for (float& v : sideVis) v = 0.0f;
    auto live = reg.view<const BodyKind, const Transform>(entt::exclude<Dead>);
    for (auto e : live) {
        const Transform& tr = live.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const BodySheetView sheet = body_sheet(std::as_const(reg), pool, e);
        const float vis = std::max(0.0f, sense_base_of(*sheet.row).vis *
                                             body_quantity(reg, e, Quantity::Visibility, tick));
        sideVis[sheet.side.row] = std::max(sideVis[sheet.side.row], vis);
        out.push_back(Body{e, tr.pos, sheet.row, sheet.side, body_sight(reg, e).pos, vis,
                           -1.0f});
        place_put(place, e, tr.pos, sheet.side);
    }
}

std::uint64_t feud_key(const BodySide& side, Entity e) {
    return side.id != kInvalidNpc
               ? std::uint64_t{side.id}
               : (std::uint64_t{1} << 32) | static_cast<std::uint32_t>(entt::to_integral(e));
}

// с обоих концов: обиду держит один, а число у пары одно, и вторая сторона ищет врага так же
void collect_feuds(const Registry& reg, const NpcPool& pool, const FoeMasks& foes,
                   const std::vector<Body>& bodies, std::vector<PerceiveFeud>& out) {
    out.clear();
    const auto feud = [&](std::uint64_t a, std::uint8_t aSide, std::uint64_t b, std::uint8_t bSide) {
        if (((foes.of[aSide] >> bSide) & 1u) != 0u) return;
        out.push_back(PerceiveFeud{a, bSide});
        out.push_back(PerceiveFeud{b, aSide});
    };
    for (const Body& b : bodies)
        if (const auto* rels = pool.relations_if_present(b.side.id))
            for (const Relationship& r : *rels)
                if ((r.fallen != 0 || r.affinity < 0) && pool.embodied(r.target))
                    feud(b.side.id, b.side.row, r.target,
                         static_cast<std::uint8_t>(pool.faction(r.target)));
    for (auto [e, own, kind] : reg.view<const BodyRelations, const BodyKind>().each()) {
        const BodySide side = body_sheet(reg, pool, e).side;
        for (const Relationship& r : own.rel) {
            const Entity t = static_cast<Entity>(r.target);
            if (r.fallen == 0 || !reg.valid(t) || !reg.all_of<BodyKind>(t)) continue;
            const BodySide other = body_sheet(reg, pool, t).side;
            feud(feud_key(side, e), side.row, feud_key(other, t), other.row);
        }
    }
}

// смерть уже оплачена ударами: стоимость «убить» — заслуга, и долг за неё взял бы цену тела дважды
bool deed_indebts(const Fact& f) {
    return f.value != 0u && kVerbRelDelta[f.what.verb] < 0 && deed_merit(f) == 0u &&
           (f.flags & kFactDefence) == 0u;
}

bool collect_witness_deeds(const Registry& reg, const NpcPool& pool, const EventBus& bus, LayerId layer,
                           std::uint64_t tick, std::vector<WitnessDeed>& out) {
    out.clear();
    bool harm = false;
    const std::uint32_t end = bus.deeds_end();
    for (std::uint32_t k = 1; k <= end && k <= EventBus::kDeedWindowCap; ++k) {
        const std::uint32_t seq = end - k;
        const Fact& f = bus.deed(seq);
        if (f.tick + 2u * kPerceivePeriod < tick) break;
        if (f.tick >= tick || f.tick + kPerceivePeriod < tick) continue;
        const VerbId verb = f.what.verb;
        if (verb >= kVerbCount || (!deed_indebts(f) && deed_merit(f) == 0u)) continue;
        const Entity who = bus.deed_actor(seq);
        if (who == entt::null || !reg.valid(who)) continue;
        const BodySheetView doer = body_sheet(reg, pool, who);
        if (doer.row == nullptr) continue;
        const Transform* tr = reg.try_get<const Transform>(who);
        if (tr == nullptr || tr->layer != layer) continue;
        constexpr std::uint32_t kDim = static_cast<std::uint32_t>(kMacroDim);
        const vec3 at{(static_cast<float>(f.cell % kDim) + 0.5f) * kCellSize,
                      (static_cast<float>((f.cell / kDim) % kDim) + 0.5f) * kCellSize,
                      (static_cast<float>(f.cell / (kDim * kDim)) + 0.5f) * kCellSize};
        const NpcHandle victim = record_of(f.what.object);
        const bool indebts = deed_indebts(f) && doer.rpg != nullptr && doer.side.id != kInvalidNpc &&
                             pool.handle_owns_row(victim) && npc_handle_id(victim) != doer.side.id;
        if (!indebts && deed_merit(f) == 0u) continue;
        harm = harm || indebts;
        const float vis = std::max(0.0f, sense_base_of(*doer.row).vis *
                                             body_quantity(reg, who, Quantity::Visibility, tick));
        out.push_back(WitnessDeed{seq, who, at, deed_level_db(reg, who, verb, tick), vis, doer.side,
                                  indebts ? npc_handle_id(victim) : kInvalidNpc,
                                  indebts ? f.value : 0u, verb == kVerbStrike});
    }
    return harm;
}

struct Dear {
    NpcId who;
    std::uint32_t weight;
};

std::size_t dear_to(const NpcPool& pool, NpcId self, Dear (&out)[kRelSlots + 1]) {
    std::size_t n = 0;
    out[n++] = Dear{self, kRelMax};
    if (const auto* rels = pool.relations_if_present(self))
        for (const Relationship& r : *rels)
            if (r.affinity > r.fallen && pool.valid(r.target))
                out[n++] = Dear{r.target,
                                static_cast<std::uint32_t>(std::min<int>(r.affinity - r.fallen, kRelMax))};
    return n;
}

// доля долга в 1/kRelMax: округлить её здесь — потерять падение отношения у малой раны
std::uint64_t debt_share(const WitnessDeed& d, const Dear* dear, std::size_t n) {
    if (d.loss == 0u) return 0u;
    for (std::size_t i = 0; i < n; ++i)
        if (dear[i].who == d.victim) return std::uint64_t{d.loss} * dear[i].weight;
    return 0u;
}

// долг в половину цены кредитора роняет отношение ровно на порог вражды
constexpr std::uint64_t kDropAtOwnPrice = 2u * static_cast<std::uint64_t>(-kHostileRelation);

std::uint64_t div_near(std::uint64_t a, std::uint64_t b) { return (a + b / 2u) / b; }

void owe_harm(NpcPool& pool, const BodySheetView& creditor, const BodySide& debtor,
              std::uint64_t share) {
    const std::uint64_t price = std::max(kill_price(creditor), std::uint32_t{1});
    const std::uint64_t drop =
        std::min(div_near(share * kDropAtOwnPrice, price * kRelMax), std::uint64_t{255});
    // падение без долга вернуть нечем: выплата возвращает отношение долей погашенного
    const std::uint64_t debt = std::max(div_near(share, kRelMax), std::uint64_t{drop != 0u});
    pool.owe(creditor.side.id, debtor.id, static_cast<std::uint32_t>(debt),
             static_cast<std::uint8_t>(drop));
}

// фраза слышна раз, в фазе слушателя: волна, не дошедшая к этому тику, пропала бы для него навсегда
constexpr float kArrivedS = 1.0e6f;

std::uint32_t voice_token(Entity e) {
    return noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(e)));
}

void collect_noises(const NoiseField& field, LayerId layer, std::vector<SoundSource>& out) {
    out.clear();
    if (layer > kNoiseLayerMax) return;
    for (const Noise& n : field.slot)
        if (n.id != 0u && n.layer == layer)
            out.push_back(sound_source(vec3{n.x, n.y, n.z}, n.levelDb,
                                       static_cast<float>(n.lifeMs - n.ttlMs) * 0.001f, n.actor));
}

void collect_said(const Registry& reg, const EventBus& bus, LayerId layer,
                  std::uint64_t tick, PerceiveScratch& scratch) {
    std::swap(scratch.said, scratch.saidWas);
    scratch.said.clear();
    scratch.voices.clear();
    auto was = scratch.saidWas.begin();
    const std::uint32_t end = bus.deeds_end();
    for (std::uint32_t k = 1; k <= end && k <= EventBus::kDeedWindowCap; ++k) {
        const std::uint32_t seq = end - k;
        const Fact& f = bus.deed(seq);
        // окно читается назад с запасом в период: шина нестрого упорядочена по тику
        if (f.tick + 2u * kPerceivePeriod < tick) break;
        if (f.what.verb != kVerbSay || f.tick >= tick || f.tick + kPerceivePeriod < tick)
            continue;
        const Entity who = bus.deed_actor(seq);
        if (who == entt::null || !reg.valid(who) || reg.any_of<Dead, Corpse>(who)) continue;
        const Transform* tr = reg.try_get<const Transform>(who);
        if (tr == nullptr || tr->layer != layer || !finite3(tr->pos)) continue;
        const float db = deed_level_db(reg, who, kVerbSay, tick);
        if (!(db > 0.0f)) continue;
        // точка фразы берётся раз: идущий за говорящим звук требовал бы нового обхода каждый тик
        while (was != scratch.saidWas.end() && was->seq > seq) ++was;
        const bool known = was != scratch.saidWas.end() && was->seq == seq && was->who == who;
        const vec3 at = known ? was->at : body_sight(reg, who).pos;
        scratch.said.push_back(Said{who, seq, at, said_phrase(f.what)});
        scratch.voices.push_back(sound_source(at, db, kArrivedS, voice_token(who)));
    }
}

struct Watcher {
    vec3 pos;
    Frame eye[kMaxFormEyes];
    std::uint8_t eyes;
    vec3 ear[kMaxFormEars];
    std::uint8_t ears;
    float sightM;
    float fovCos;
    float dark;
    float hearing;
};

bool watcher_of(const Registry& reg, Entity e, const MobDef& row, const vec3& pos,
                std::uint64_t tick, Watcher& out) {
    const SenseBase base = sense_base_of(row);
    const float sightM =
        base.sightM * std::max(0.0f, body_quantity(reg, e, Quantity::SightRange, tick));
    const float dark = base.dark * body_quantity(reg, e, Quantity::DarkSight, tick);
    const float hearing = base.hearing * body_quantity(reg, e, Quantity::Hearing, tick);
    out.pos = pos;
    out.sightM = std::isfinite(sightM) ? sightM : 0.0f;
    out.fovCos = effective_fov_cos(base.fovCos, body_quantity(reg, e, Quantity::SightFov, tick));
    out.dark = std::isfinite(dark) ? std::clamp(dark, 0.0f, 1.0f) : 0.0f;
    out.eyes = 0;
    while (out.eyes < kMaxFormEyes && body_organ(reg, e, FormOrgan::Eye, out.eyes, out.eye[out.eyes])) ++out.eyes;
    out.ears = 0;
    for (Frame ear; out.ears < kMaxFormEars && body_organ(reg, e, FormOrgan::Ear, out.ears, ear);)
        out.ear[out.ears++] = ear.pos;
    out.hearing = out.ears > 0 && std::isfinite(hearing) && hearing > 0.0f ? hearing : 0.0f;
    return out.eyes > 0 && !(out.fovCos > 1.0f) && out.sightM > 0.0f;
}

enum class SightCut : std::uint8_t { Far, Cone, Dark, Occluded, Seen };

template <class LightOf>
SightCut eye_law(const MacroGrid& grid, const SubField<std::uint16_t>* subMat,
                 const Watcher& w, const Frame& eye, const vec3& targetPos, const vec3& targetEye,
                 float targetVis, LightOf&& light_of) {
    const float maxSight = w.sightM * targetVis;
    if (!(maxSight > 0.0f)) return SightCut::Far;
    const float d2 = wrap_dist2(w.pos, targetPos, kWorldExtent);
    if (!std::isfinite(d2) || d2 > maxSight * maxSight) return SightCut::Far;
    const vec3 delta = wrap_delta3(eye.pos, targetEye, kWorldExtent);
    if (!looking_at(frame_fwd(eye), delta.x, delta.y, delta.z, w.fovCos)) return SightCut::Cone;
    float effSight = maxSight;
    const float light = light_of();
    if (light >= 0.0f) {
        effSight = std::min(maxSight, std::max(maxSight * perceive_light_factor(light, w.dark),
                                               kSightCloseFloorM));
        if (d2 > effSight * effSight) return SightCut::Dark;
    }
    const vec3 at = eye.pos + delta;
    if (!finite3(at)) return SightCut::Occluded;
    const float trMed = sight_transmittance(grid, subMat, eye.pos, at);
    if (!(trMed > 0.0f)) return SightCut::Occluded;
    if (trMed < 1.0f && d2 > (effSight * trMed) * (effSight * trMed)) return SightCut::Occluded;
    return SightCut::Seen;
}

template <class LightOf>
SightCut sight_law(const MacroGrid& grid, const SubField<std::uint16_t>* subMat,
                   const Watcher& w, const vec3& targetPos, const vec3& targetEye,
                   float targetVis, LightOf&& light_of) {
    SightCut best = SightCut::Far;
    for (std::uint8_t i = 0; i < w.eyes && best != SightCut::Seen; ++i)
        best = std::max(best, eye_law(grid, subMat, w, w.eye[i], targetPos, targetEye, targetVis, light_of));
    return best;
}

float body_light(const LightVisBake* vis, const LampTable* lamps, const MacroGrid& grid,
                 const vec3& pos, const vec3& eye) {
    if (!vis->valid()) return -1.0f;
    return std::max(light_at(*vis, *lamps, grid, pos), light_at(*vis, *lamps, grid, eye));
}

static_assert(kAimFreshTicks == kPerceivePeriod,
              "заявка прицела живёт ровно период восприятия: мозг "
              "перезаявляет её на свежем восприятии ([look.h] Aim)");

}

void perceive_step(Registry& reg, const MacroGrid& grid,
                   const NoiseField& noise, const EventBus& bus, NpcPool& pool,
                   const FoeMasks& foes, FloorPlace& place, PerceiveScratch& scratch,
                   std::uint16_t* witnessed,
                   LayerId layer,
                   std::uint64_t tick,
                   const SoundField* sound,
                   const SubField<std::uint16_t>* subMat,
                   const LightVisBake* lightVis,
                   const LampTable* lamps) {
    const std::uint64_t phase = tick % kPerceivePeriod;
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);

    (void)reg.storage<Senses>();
    std::vector<Body>& bodies = scratch.bodies;
    float sideVis[kFactionCount];
    census_bodies(reg, pool, layer, tick, bodies, place, sideVis);
    collect_feuds(reg, pool, foes, bodies, scratch.feuds);
    collect_said(reg, bus, layer, tick, scratch);
    collect_noises(noise, layer, scratch.noises);
    std::vector<WitnessDeed>& deeds = scratch.deeds;
    const bool harm = collect_witness_deeds(reg, pool, bus, layer, tick, deeds);

    for (std::size_t si = 0; si < bodies.size(); ++si) {
        const Body& self = bodies[si];
        const Entity e = self.e;
        const vec3& pos = self.pos;
        if (hash_u32(static_cast<std::uint32_t>(entt::to_integral(e))) %
                kPerceivePeriod !=
            phase)
            continue;

        Watcher w;
        const bool blind = !watcher_of(reg, e, *self.row, pos, tick, w);

        Senses& sen = reg.get_or_emplace<Senses>(e);
        sen = Senses{};
        sen.blind = blind ? 1u : 0u;
        sen.tick = stamp;

        float bestDist2 = 1e30f;
        vec3 bestBearing{0.0f, 0.0f, 0.0f};
        const Body* bestBody = nullptr;

        if (!blind) {
            auto check_candidate = [&](Body& other) {
                const Entity t = other.e;
                if (t == e) return;
                if (pair_number(reg, pool, foes.rel[self.side.row][other.side.row],
                                {e, self.side.id}, {t, other.side.id}) > kHostileRelation)
                    return;
                const SightCut cut =
                    sight_law(grid, subMat, w, other.pos, other.eye, other.vis, [&] {
                        if (other.light < 0.0f)
                            other.light = body_light(lightVis, lamps, grid, other.pos, other.eye);
                        return other.light;
                    });
                if (cut != SightCut::Seen) return;
                const float d2 = wrap_dist2(pos, other.pos, kWorldExtent);
                const vec3 bearing = wrap_delta3(self.eye, other.eye, kWorldExtent);
                if (sen.visible < 255) ++sen.visible;
                if (sen.foe == entt::null || d2 < bestDist2 ||
                    (d2 == bestDist2 && t < sen.foe)) {
                    bestDist2 = d2;
                    bestBearing = bearing;
                    bestBody = &other;
                    sen.foe = t;
                    sen.foeDist = std::sqrt(d2);
                }
            };

            const std::uint64_t key = feud_key(self.side, e);
            std::uint16_t sides = foes.of[self.side.row];
            for (const PerceiveFeud& f : scratch.feuds)
                if (f.who == key) sides = static_cast<std::uint16_t>(sides | (1u << f.side));
            float sideMaxVis = 0.0f;
            for (std::size_t sd = 0; sd < kFactionCount; ++sd)
                if (((sides >> sd) & 1u) != 0u) sideMaxVis = std::max(sideMaxVis, sideVis[sd]);
            place_near(place, pos, w.sightM * sideMaxVis, sides,
                       [&](std::uint32_t i) { check_candidate(bodies[i]); });
        }

        // метит только запись: иначе культист, убивший своего на глазах у твари, нажил бы её вражду
        if (self.side.id != kInvalidNpc) {
            const std::uint16_t row = static_cast<std::uint16_t>(1u << self.side.row);
            // веса сняты до первой записи: новый долг вытесняет место, а с ним и вес следующего деяния
            Dear dear[kRelSlots + 1];
            const std::size_t dears = harm ? dear_to(pool, self.side.id, dear) : 0u;
            for (const WitnessDeed& d : deeds) {
                if (d.actor == e) continue;
                std::uint16_t& mark = witnessed[d.seq & (EventBus::kDeedWindowCap - 1u)];
                const std::uint64_t share = debt_share(d, dear, dears);
                if ((mark & row) != 0u && share == 0u) continue;
                bool perceived = d.touched && d.victim == self.side.id;
                for (std::uint8_t i = 0; i < w.ears && !perceived; ++i)
                    perceived =
                        sound_heard_point(sound, grid, subMat, d.at, w.ear[i], d.db, w.hearing).audible;
                if (!perceived && !blind)
                    perceived = sight_law(grid, subMat, w, d.at, d.at, d.vis, [&] {
                                    return body_light(lightVis, lamps, grid, d.at, d.at);
                                }) == SightCut::Seen;
                if (!perceived) continue;
                mark = static_cast<std::uint16_t>(mark | row);
                if (share != 0u)
                    owe_harm(pool, body_sheet(std::as_const(reg), pool, e), d.doer, share);
            }
        }

        if (sen.foe != entt::null) {
            sen.foeBearing = bestBearing;
            std::int64_t value = 0;
            const BodySheetView sheet = body_sheet(std::as_const(reg), pool, sen.foe);
            if (sheet.rpg != nullptr) sen.foeTier = sheet.rpg->level;
            sen.foeSide = bestBody->side.row;
            if (sheet.bag != nullptr) value = inventory_value(*sheet.bag);
            sen.foeValue = static_cast<std::uint32_t>(
                std::clamp<std::int64_t>(value, 0, 0xFFFFFFFFll));
        }

        const std::uint32_t selfToken = voice_token(e);
        auto loudest = [&](const std::vector<SoundSource>& src, SoundEval& best) {
            const SoundSource* got = nullptr;
            for (std::uint8_t i = 0; i < w.ears; ++i) {
                SoundEval at;
                const SoundSource* s = sound_loudest_heard(sound, grid, subMat, src.data(), src.size(),
                                                           w.ear[i], w.hearing, selfToken, &at);
                if (s == nullptr || (got != nullptr && at.heardDb <= best.heardDb)) continue;
                got = s;
                best = at;
            }
            return got;
        };
        SoundEval said;
        if (const SoundSource* voice = loudest(scratch.voices, said)) {
            const Said& sd = scratch.said[static_cast<std::size_t>(voice - scratch.voices.data())];
            sen.speaker = sd.who;
            sen.phraseSeq = sd.seq;
            sen.phrase = sd.phrase;
        }
        SoundEval se;
        const SoundSource* n = loudest(scratch.noises, se);
        if (n == nullptr) continue;
        sen.heardDb = static_cast<std::uint8_t>(std::clamp(std::lround(se.heardDb), 1L, 255L));
        sen.heardAt = se.apparentPos;
        sen.heardSource = n->at;
        sen.heardPathM = se.pathM;
    }
}

}
