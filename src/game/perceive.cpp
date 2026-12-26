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

Body census_body(const Registry& reg, const NpcPool& pool, std::uint64_t tick, Entity e,
                 const vec3& pos) {
    const BodySheetView sheet = body_sheet(reg, pool, e);
    const float vis = std::max(0.0f, sense_base_of(*sheet.row).vis *
                                         body_quantity(reg, e, Quantity::Visibility, tick));
    return Body{e, pos, sheet.row, sheet.side, body_sight(reg, e).pos, vis, -1.0f};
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
        const Body body = census_body(reg, pool, tick, e, tr.pos);
        sideVis[body.side.row] = std::max(sideVis[body.side.row], body.vis);
        out.push_back(body);
        place_put(place, e, tr.pos, body.side);
    }
}

bool witness_deed(const Registry& reg, const NpcPool& pool, LayerId layer, std::uint64_t tick,
                  const Fact& f, std::uint32_t seq, Entity who, Entity over, WitnessDeed& out) {
    const VerbId verb = f.what.verb;
    if (verb >= kVerbCount || f.value == 0u) return false;
    if (who == entt::null || !reg.valid(who)) return false;
    const BodySheetView doer = body_sheet(reg, pool, who);
    if (doer.row == nullptr) return false;
    const Transform* tr = reg.try_get<const Transform>(who);
    if (tr == nullptr || tr->layer != layer) return false;
    constexpr std::uint32_t kDim = static_cast<std::uint32_t>(kMacroDim);
    const vec3 at{(static_cast<float>(f.cell % kDim) + 0.5f) * kCellSize,
                  (static_cast<float>((f.cell / kDim) % kDim) + 0.5f) * kCellSize,
                  (static_cast<float>(f.cell / (kDim * kDim)) + 0.5f) * kCellSize};
    const float vis = std::max(0.0f, sense_base_of(*doer.row).vis *
                                         body_quantity(reg, who, Quantity::Visibility, tick));
    out = WitnessDeed{seq, who, at, deed_level_db(reg, who, verb, tick), vis,
                      verb == kVerbStrike ? over : Entity{entt::null}};
    return true;
}

void collect_witness_deeds(const Registry& reg, const NpcPool& pool, const EventBus& bus, LayerId layer,
                           std::uint64_t tick, std::vector<WitnessDeed>& out) {
    out.clear();
    const std::uint32_t end = bus.deeds_end();
    for (std::uint32_t k = 1; k <= end && k <= EventBus::kDeedWindowCap; ++k) {
        const std::uint32_t seq = end - k;
        const Fact& f = bus.deed(seq);
        if (f.tick + 2u * kPerceivePeriod < tick) break;
        if (f.tick >= tick || f.tick + kPerceivePeriod < tick) continue;
        WitnessDeed d;
        if (witness_deed(reg, pool, layer, tick, f, seq, bus.deed_actor(seq), bus.deed_over(seq), d))
            out.push_back(d);
    }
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

bool deed_sensed(const PerceiveWorld& s, const Watcher& w, bool blind, Entity self,
                 const WitnessDeed& d) {
    if (d.over == self) return true;
    for (std::uint8_t i = 0; i < w.ears; ++i)
        if (sound_heard_point(s.sound, *s.grid, s.subMat, d.at, w.ear[i], d.db, w.hearing).audible)
            return true;
    return !blind && sight_law(*s.grid, s.subMat, w, d.at, d.at, d.vis, [&] {
                         return body_light(s.lightVis, s.lamps, *s.grid, d.at, d.at);
                     }) == SightCut::Seen;
}

static_assert(kAimFreshTicks == kPerceivePeriod,
              "заявка прицела живёт ровно период восприятия: мозг "
              "перезаявляет её на свежем восприятии ([look.h] Aim)");

}

void perceive_step(Registry& reg, const MacroGrid& grid,
                   const NoiseField& noise, const EventBus& bus, const PairBook& pairs,
                   NpcPool& pool,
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
    collect_said(reg, bus, layer, tick, scratch);
    collect_noises(noise, layer, scratch.noises);
    std::vector<WitnessDeed>& deeds = scratch.deeds;
    collect_witness_deeds(reg, pool, bus, layer, tick, deeds);
    const PerceiveWorld world{&grid, sound, subMat, lightVis, lamps};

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
                if (relation_number(reg, pool, foes.rel[self.side.row][other.side.row],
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

            const std::uint16_t sides = foes.of[self.side.row];
            float sideMaxVis = 0.0f;
            for (std::size_t sd = 0; sd < kFactionCount; ++sd)
                if (((sides >> sd) & 1u) != 0u) sideMaxVis = std::max(sideMaxVis, sideVis[sd]);
            place_near(place, pos, w.sightM * sideMaxVis, sides,
                       [&](std::uint32_t i) { check_candidate(bodies[i]); });

            pairs_each(pairs, static_cast<std::uint32_t>(entt::to_integral(e)),
                       [&](const PairView& v) {
                               const Entity t = static_cast<Entity>(v.other);
                               if (v.owed <= 0 || !reg.valid(t) || !reg.all_of<BodyKind>(t) ||
                                   reg.all_of<Dead>(t))
                                   return;
                               const Transform& at = reg.get<const Transform>(t);
                               if (at.layer != layer) return;
                               Body other = census_body(std::as_const(reg), pool, tick, t, at.pos);
                               if (sight_law(grid, subMat, w, other.pos, other.eye, other.vis, [&] {
                                       return body_light(lightVis, lamps, grid, other.pos, other.eye);
                                   }) != SightCut::Seen)
                                   return;
                               const float d2 = wrap_dist2(pos, other.pos, kWorldExtent);
                               if (sen.debtor != entt::null && d2 >= sen.debtorDist * sen.debtorDist)
                                   return;
                               sen.debtor = t;
                               sen.debtorDist = std::sqrt(d2);
                               sen.debtorBearing = wrap_delta3(self.eye, other.eye, kWorldExtent);
                               sen.debt = v.owed;
                           });
        }

        if (self.side.id != kInvalidNpc)
            for (const WitnessDeed& d : deeds) {
                std::uint16_t& mark = witnessed[d.seq & (EventBus::kDeedWindowCap - 1u)];
                if (d.actor != e && mark == 0u && deed_sensed(world, w, blind, e, d)) mark = 1u;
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

bool body_seen(const Registry& reg, const NpcPool& pool, const PerceiveWorld& world, Entity who,
               Entity target, std::uint64_t tick) {
    if (!reg.valid(who) || !reg.valid(target)) return false;
    const Transform* const tr = reg.try_get<const Transform>(who);
    const Transform* const at = reg.try_get<const Transform>(target);
    const MobDef* const row = kind_row(reg, who);
    if (tr == nullptr || at == nullptr || row == nullptr || at->layer != tr->layer ||
        kind_row(reg, target) == nullptr)
        return false;
    Watcher w;
    if (!watcher_of(reg, who, *row, tr->pos, tick, w)) return false;
    const Body other = census_body(reg, pool, tick, target, at->pos);
    return sight_law(*world.grid, world.subMat, w, other.pos, other.eye, other.vis, [&] {
               return body_light(world.lightVis, world.lamps, *world.grid, other.pos, other.eye);
           }) == SightCut::Seen;
}

}
