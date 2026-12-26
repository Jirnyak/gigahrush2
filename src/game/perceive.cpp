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
#include "game/prey.h"
#include "game/light_vis_bake.h"
#include "game/look.h"
#include "game/mob_table.h"
#include "game/npc_pool.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga::game {

bool sight_blocked(const MacroGrid& grid, const vec3& eye, const vec3& at) {
    return sight_transmittance(grid, nullptr, eye, at) <= 0.0f;
}

namespace {

using Body = PerceiveBody;

constexpr float kDegToRad = 3.14159265f / 180.0f;

float fov_cos_of_deg(std::uint8_t deg) {
    if (deg == 0u) return 2.0f;
    if (deg >= 180u) return -1.0f;
    return std::cos(static_cast<float>(deg) * kDegToRad);
}

struct SenseBase {
    float sightM;
    float fovCos;
    float vis;
    float dark;
};

SenseBase sense_base_of(const MobDef& d) {
    return SenseBase{static_cast<float>(d.sightM), fov_cos_of_deg(d.fovDeg),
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

struct Watcher {
    vec3 pos;
    Frame eye[kMaxFormEyes];
    std::uint8_t eyes;
    float sightM;
    float fovCos;
    float dark;
};

bool watcher_of(const Registry& reg, Entity e, const MobDef& row, const vec3& pos,
                std::uint64_t tick, Watcher& out) {
    const SenseBase base = sense_base_of(row);
    const float sightM =
        base.sightM * std::max(0.0f, body_quantity(reg, e, Quantity::SightRange, tick));
    const float dark = base.dark * body_quantity(reg, e, Quantity::DarkSight, tick);
    out.pos = pos;
    out.sightM = std::isfinite(sightM) ? sightM : 0.0f;
    out.fovCos = effective_fov_cos(base.fovCos, body_quantity(reg, e, Quantity::SightFov, tick));
    out.dark = std::isfinite(dark) ? std::clamp(dark, 0.0f, 1.0f) : 0.0f;
    out.eyes = 0;
    while (out.eyes < kMaxFormEyes && body_organ(reg, e, FormOrgan::Eye, out.eyes, out.eye[out.eyes])) ++out.eyes;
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

bool watcher_sees(const PerceiveWorld& s, const Watcher& w, Body& other) {
    return sight_law(*s.grid, s.subMat, w, other.pos, other.eye, other.vis, [&] {
               if (other.light < 0.0f)
                   other.light = body_light(s.lightVis, s.lamps, *s.grid, other.pos, other.eye);
               return other.light;
           }) == SightCut::Seen;
}

// самый зоркий глаз этажа: дальше его дальности, умноженной на заметность деятеля, свидетеля нет
float sight_reach(const Registry& reg, const FloorPlace& place, std::uint64_t tick) {
    float reach = 0.0f;
    for (const PlaceBody& b : place.bodies) {
        const MobDef* const row = reg.valid(b.e) ? kind_row(reg, b.e) : nullptr;
        if (row == nullptr) continue;
        const float m = sense_base_of(*row).sightM *
                        std::max(0.0f, body_quantity(reg, b.e, Quantity::SightRange, tick));
        if (std::isfinite(m)) reach = std::max(reach, m);
    }
    return reach;
}

static_assert(kAimFreshTicks == kPerceivePeriod,
              "заявка прицела живёт ровно период восприятия: мозг "
              "перезаявляет её на свежем восприятии ([look.h] Aim)");

}

void perceive_step(Registry& reg, const MacroGrid& grid, const PairBook& pairs,
                   NpcPool& pool,
                   const FoeMasks& foes, FloorPlace& place, PerceiveScratch& scratch,
                   LayerId layer,
                   std::uint64_t tick,
                   const SubField<std::uint16_t>* subMat,
                   const LightVisBake* lightVis,
                   const LampTable* lamps) {
    const std::uint64_t phase = tick % kPerceivePeriod;
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);

    (void)reg.storage<Senses>();
    std::vector<Body>& bodies = scratch.bodies;
    float sideVis[kFactionCount];
    census_bodies(reg, pool, layer, tick, bodies, place, sideVis);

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

        if (sen.foe != entt::null) {
            sen.foeBearing = bestBearing;
            const BodySheetView sheet = body_sheet(std::as_const(reg), pool, sen.foe);
            if (sheet.rpg != nullptr) sen.foeTier = sheet.rpg->level;
            sen.foeSide = bestBody->side.row;
        }
    }
}

void witness_step(const Registry& reg, const NpcPool& pool, EventBus& bus, const FloorPlace& place,
                  const PerceiveWorld& world, LayerId layer, std::uint64_t tick) {
    float reach = -1.0f;
    for (std::uint32_t s = bus.deeds_begin(); s != bus.deeds_end(); ++s) {
        const Fact& f = bus.deed(s);
        if (f.outcome != DeedRefusal::None || f.value == 0u) continue;
        const Entity doer = bus.deed_actor(s);
        const Transform* const at =
            doer != entt::null && reg.valid(doer) ? reg.try_get<const Transform>(doer) : nullptr;
        if (at == nullptr || at->layer != layer || kind_row(reg, doer) == nullptr) continue;
        Body seen = census_body(reg, pool, tick, doer, at->pos);
        if (reach < 0.0f) reach = sight_reach(reg, place, tick);
        bool known = false;
        place_near(place, at->pos, reach * seen.vis, ~std::uint64_t{0}, [&](std::uint32_t i) {
            const Entity who = place.bodies[i].e;
            if (known || who == doer || !reg.valid(who) || reg.all_of<Dead>(who)) return;
            const Transform* const tr = reg.try_get<const Transform>(who);
            const MobDef* const row = kind_row(reg, who);
            Watcher w;
            if (tr == nullptr || row == nullptr || tr->layer != layer ||
                !watcher_of(reg, who, *row, tr->pos, tick, w))
                return;
            known = watcher_sees(world, w, seen);
        });
        if (known) bus.deed_known(s);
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
    Body other = census_body(reg, pool, tick, target, at->pos);
    return watcher_sees(world, w, other);
}

}
