#include "game/perceive.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "game/body_frame.h"
#include "game/damage.h"
#include "game/effect.h"
#include "game/event_bus.h"
#include "game/floor_place.h"
#include "game/item_charge.h"
#include "game/prey.h"
#include "game/light_vis_bake.h"
#include "game/look.h"
#include "game/loot.h"
#include "game/mob_kind.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/sound_field.h"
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

SenseBase sense_base_of(const MobRef* mr) {
    if (mr != nullptr) {
        const MobDef& d = mob_def(static_cast<MobKind>(mr->kind));
        return SenseBase{static_cast<float>(d.sightM), fov_cos_of_deg(d.fovDeg),
                         static_cast<float>(d.hearingE3) * 0.001f,
                         static_cast<float>(d.visE3) * 0.001f,
                         static_cast<float>(d.darkPct) * 0.01f};
    }
    return SenseBase{kBodySightM, fov_cos_of_deg(kBodyFovDeg), kBodyHearing, kBodyVis,
                     kBodyDarkSight};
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

bool foe_pair(const NpcPool& pool, const FoeMasks& foes,
                  bool selfIsMob, NpcId selfId, bool otherIsMob, NpcId otherId) {
    if (selfIsMob) {
        // Монстр и монстр не враждуют — у монстра нет строки алайфа вовсе,
        // поэтому вопрос к нему невыразим (и это перепись, не выбор).
        if (otherIsMob) return false;
        return mob_hostile_to(pool, otherId);
    }
    if (otherIsMob) return true;
    return bodies_foes(foes, pool, selfId, otherId);
}

vec3 eye_of(const Registry& reg, Entity e, const vec3& pos,
            const GravityFrame& gf) {
    const AABB* box = reg.try_get<const AABB>(e);
    return (box != nullptr && finite3(box->half)) ? body_eye(pos, box->half, gf)
                                                  : pos;
}

void census_bodies(Registry& reg, const NpcPool& pool, LayerId layer, const GravityFrame& gf,
                   std::uint64_t tick, std::vector<Body>& out, FloorPlace& place,
                   float (&sideVis)[kPlaceSides]) {
    out.clear();
    place_clear(place);
    for (float& v : sideVis) v = 0.0f;
    auto mobs = reg.view<const Transform, const MobRef>();
    for (auto e : mobs) {
        const Transform& tr = mobs.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const MobRef* mr = &mobs.get<const MobRef>(e);
        const NpcRef* nr = reg.try_get<const NpcRef>(e);
        const float vis = std::max(
            0.0f, sense_base_of(mr).vis * body_quantity(reg, e, Quantity::Visibility, tick));
        sideVis[kPlaceSideBeast] = std::max(sideVis[kPlaceSideBeast], vis);
        out.push_back(Body{e, tr.pos, mr, nr, eye_of(reg, e, tr.pos, gf), vis, -1.0f});
        place_put(place, e, tr.pos, kPlaceSideBeast);
    }
    auto npcs = reg.view<const Transform, const NpcRef>();
    for (auto e : npcs) {
        if (reg.all_of<MobRef>(e)) continue;
        const Transform& tr = npcs.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const NpcRef* nr = &npcs.get<const NpcRef>(e);
        const float vis = std::max(
            0.0f, sense_base_of(nullptr).vis * body_quantity(reg, e, Quantity::Visibility, tick));
        const std::uint8_t side = body_row(pool, nr->id);
        sideVis[side] = std::max(sideVis[side], vis);
        out.push_back(Body{e, tr.pos, nullptr, nr, eye_of(reg, e, tr.pos, gf), vis, -1.0f});
        place_put(place, e, tr.pos, side);
    }
}

std::uint16_t foe_sides(const Registry& reg, const NpcPool& pool, const FoeMasks& foes,
                        const MobRef* mr, const NpcRef* nr, Entity offender) {
    std::uint16_t sides = 0;
    if (mr != nullptr) {
        for (std::size_t r = 0; r < kFactionCount; ++r)
            if (kMobVsFaction[r] <= kHostileRelation) sides |= static_cast<std::uint16_t>(1u << r);
    } else if (nr != nullptr && pool.valid(nr->id)) {
        sides |= static_cast<std::uint16_t>(1u << kPlaceSideBeast);
        sides |= foes.of[body_row(pool, nr->id)];
        if (const auto* rels = pool.relations_if_present(nr->id))
            for (const Relationship& r : *rels)
                if (r.affinity <= kRelHostile && pool.valid(r.target))
                    sides |= static_cast<std::uint16_t>(1u << body_row(pool, r.target));
    }
    if (offender != entt::null) {
        if (reg.all_of<MobRef>(offender))
            sides |= static_cast<std::uint16_t>(1u << kPlaceSideBeast);
        else if (const NpcRef* on = reg.try_get<const NpcRef>(offender); on != nullptr && pool.valid(on->id))
            sides |= static_cast<std::uint16_t>(1u << body_row(pool, on->id));
    }
    return sides;
}

void collect_witness_deeds(const Registry& reg, const EventBus& bus, LayerId layer,
                           std::uint64_t tick, std::vector<WitnessDeed>& out) {
    out.clear();
    const std::uint32_t end = bus.deeds_end();
    for (std::uint32_t k = 1; k <= end && k <= EventBus::kDeedWindowCap; ++k) {
        const std::uint32_t seq = end - k;
        const Fact& f = bus.deed(seq);
        if (f.tick + 2u * kPerceivePeriod < tick) break;
        if (f.tick >= tick || f.tick + kPerceivePeriod < tick) continue;
        const VerbId verb = f.what.verb;
        if (verb >= kVerbCount || (kVerbRelDelta[verb] == 0 && f.value == 0) ||
            f.what.object.kind == ObjectKind::Body)
            continue;
        const Entity who = bus.deed_actor(seq);
        if (who == entt::null || !reg.valid(who) || !reg.all_of<NpcRef>(who)) continue;
        const Transform* tr = reg.try_get<const Transform>(who);
        if (tr == nullptr || tr->layer != layer) continue;
        constexpr std::uint32_t kDim = static_cast<std::uint32_t>(kMacroDim);
        const vec3 at{(static_cast<float>(f.cell % kDim) + 0.5f) * kCellSize,
                      (static_cast<float>((f.cell / kDim) % kDim) + 0.5f) * kCellSize,
                      (static_cast<float>(f.cell / (kDim * kDim)) + 0.5f) * kCellSize};
        const float vis = std::max(0.0f, sense_base_of(reg.try_get<const MobRef>(who)).vis *
                                             body_quantity(reg, who, Quantity::Visibility, tick));
        out.push_back(WitnessDeed{seq, who, at, deed_level_db(reg, who, verb, tick), vis});
    }
}

void collect_said(const Registry& reg, const EventBus& bus, LayerId layer,
                  const GravityFrame& gf, std::uint64_t tick, std::vector<Said>& out) {
    out.clear();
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
        out.push_back(Said{who, seq, eye_of(reg, who, tr->pos, gf), db, said_phrase(f.what)});
    }
}

struct Watcher {
    vec3 pos;
    vec3 eye;
    vec3 dir;
    float sightM;
    float fovCos;
    float dark;
    float hearing;
};

bool watcher_of(const Registry& reg, Entity e, const MobRef* mr, const vec3& pos,
                const vec3& eye, std::uint64_t tick, Watcher& out) {
    const SenseBase base = sense_base_of(mr);
    const float sightM =
        base.sightM * std::max(0.0f, body_quantity(reg, e, Quantity::SightRange, tick));
    const float dark = base.dark * body_quantity(reg, e, Quantity::DarkSight, tick);
    const float hearing = base.hearing * body_quantity(reg, e, Quantity::Hearing, tick);
    const Look* look = reg.try_get<const Look>(e);
    out = Watcher{pos,
                  eye,
                  look != nullptr ? look->dir : vec3{},
                  std::isfinite(sightM) ? sightM : 0.0f,
                  effective_fov_cos(base.fovCos,
                                    body_quantity(reg, e, Quantity::SightFov, tick)),
                  std::isfinite(dark) ? std::clamp(dark, 0.0f, 1.0f) : 0.0f,
                  std::isfinite(hearing) && hearing > 0.0f ? hearing : 0.0f};
    return look != nullptr && !(out.fovCos > 1.0f) && out.sightM > 0.0f;
}

enum class SightCut : std::uint8_t { Far, Cone, Dark, Occluded, Seen };

template <class LightOf>
SightCut sight_law(const MacroGrid& grid, const SubField<std::uint16_t>* subMat,
                   const Watcher& w, const vec3& targetPos, const vec3& targetEye,
                   float targetVis, LightOf&& light_of) {
    const float maxSight = w.sightM * targetVis;
    if (!(maxSight > 0.0f)) return SightCut::Far;
    const float d2 = wrap_dist2(w.pos, targetPos, kWorldExtent);
    if (!std::isfinite(d2) || d2 > maxSight * maxSight) return SightCut::Far;
    const vec3 delta = wrap_delta3(w.eye, targetEye, kWorldExtent);
    if (!looking_at(w.dir, delta.x, delta.y, delta.z, w.fovCos)) return SightCut::Cone;
    float effSight = maxSight;
    const float light = light_of();
    if (light >= 0.0f) {
        effSight = std::min(maxSight, std::max(maxSight * perceive_light_factor(light, w.dark),
                                               kSightCloseFloorM));
        if (d2 > effSight * effSight) return SightCut::Dark;
    }
    const vec3 at{w.eye.x + delta.x, w.eye.y + delta.y, w.eye.z + delta.z};
    if (!finite3(at)) return SightCut::Occluded;
    const float trMed = sight_transmittance(grid, subMat, w.eye, at);
    if (!(trMed > 0.0f)) return SightCut::Occluded;
    if (trMed < 1.0f && d2 > (effSight * trMed) * (effSight * trMed)) return SightCut::Occluded;
    return SightCut::Seen;
}

float body_light(const LightVisBake* vis, const LampTable* lamps, const MacroGrid& grid,
                 const vec3& pos, const vec3& eye) {
    if (vis == nullptr || lamps == nullptr || !vis->valid()) return -1.0f;
    return std::max(light_at(*vis, *lamps, grid, pos), light_at(*vis, *lamps, grid, eye));
}

static_assert(kAimFreshTicks == kPerceivePeriod,
              "заявка прицела живёт ровно период восприятия: мозг "
              "перезаявляет её на свежем восприятии ([look.h] Aim)");

}

PerceiveTick perceive_step(Registry& reg, const MacroGrid& grid,
                           const NoiseField& noise, const EventBus& bus, NpcPool& pool,
                           const FoeMasks& foes, FloorPlace& place, PerceiveScratch& scratch,
                           std::uint16_t* witnessed,
                           LayerId layer,
                           std::uint64_t tick, const GravityField* gravity,
                           const SoundField* sound,
                           const SubField<std::uint16_t>* subMat,
                           const LightVisBake* lightVis,
                           const LampTable* lamps) {
    PerceiveTick out{};
    const GravityFrame gf = steer_frame_of(gravity);
    const std::uint64_t phase = tick % kPerceivePeriod;
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);

    (void)reg.storage<Senses>();
    (void)reg.storage<Offence>();
    std::vector<Body>& bodies = scratch.bodies;
    float sideVis[kPlaceSides];
    census_bodies(reg, pool, layer, gf, tick, bodies, place, sideVis);
    std::vector<Said>& said = scratch.said;
    collect_said(reg, bus, layer, gf, tick, said);
    std::vector<WitnessDeed>& deeds = scratch.deeds;
    collect_witness_deeds(reg, bus, layer, tick, deeds);

    for (std::size_t si = 0; si < bodies.size(); ++si) {
        const Body& self = bodies[si];
        const Entity e = self.e;
        const vec3& pos = self.pos;
        const MobRef* mr = self.mr;
        const NpcRef* nr = self.nr;
        if (hash_u32(static_cast<std::uint32_t>(entt::to_integral(e))) %
                kPerceivePeriod !=
            phase)
            continue;
        ++out.bodies;

        Watcher w;
        const bool blind = !watcher_of(reg, e, mr, pos, self.eye, tick, w);
        if (blind) ++out.blind;

        Senses& sen = reg.get_or_emplace<Senses>(e);
        sen = Senses{};
        sen.blind = blind ? 1u : 0u;
        sen.tick = stamp;

        Entity offender = entt::null;
        const Offence* off = reg.try_get<const Offence>(e);
        if (off != nullptr) {
            const Transform* ot = reg.valid(off->who) ? reg.try_get<const Transform>(off->who) : nullptr;
            if (ot == nullptr || ot->layer != layer || reg.any_of<Dead, Corpse>(off->who)) {
                reg.remove<Offence>(e);
                off = nullptr;
            } else {
                offender = off->who;
                ++out.offended;
            }
        }

        float bestDist2 = 1e30f;
        vec3 bestBearing{0.0f, 0.0f, 0.0f};
        const Body* bestBody = nullptr;

        if (!blind) {
            auto check_candidate = [&](Body& other) {
                const Entity t = other.e;
                if (t == e) return;
                ++out.scanned;
                const MobRef* tmr = other.mr;
                const NpcRef* tnr = other.nr;
                if (t != offender &&
                    !foe_pair(pool, foes, mr != nullptr,
                              nr != nullptr ? nr->id : kInvalidNpc,
                              tmr != nullptr,
                              tnr != nullptr ? tnr->id : kInvalidNpc))
                    return;
                const SightCut cut =
                    sight_law(grid, subMat, w, other.pos, other.eye, other.vis, [&] {
                        if (other.light < 0.0f)
                            other.light = body_light(lightVis, lamps, grid, other.pos, other.eye);
                        return other.light;
                    });
                if (cut == SightCut::Far) return;
                ++out.pairsNear;
                if (cut == SightCut::Cone || cut == SightCut::Dark) return;
                ++out.pairsCone;
                ++out.rays;
                if (cut == SightCut::Occluded) {
                    ++out.occluded;
                    return;
                }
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

            const std::uint16_t sides = foe_sides(reg, pool, foes, mr, nr, offender);
            float sideMaxVis = 0.0f;
            for (std::size_t sd = 0; sd < kPlaceSides; ++sd)
                if (((sides >> sd) & 1u) != 0u) sideMaxVis = std::max(sideMaxVis, sideVis[sd]);
            place_near(place, pos, w.sightM * sideMaxVis, sides,
                       [&](std::uint32_t i) { check_candidate(bodies[i]); });
        }

        if (mr == nullptr && nr != nullptr && witnessed != nullptr && pool.valid(nr->id)) {
            const std::uint16_t row = static_cast<std::uint16_t>(1u << body_row(pool, nr->id));
            for (WitnessDeed& d : deeds) {
                if (d.actor == e) continue;
                std::uint16_t& mark = witnessed[d.seq & (EventBus::kDeedWindowCap - 1u)];
                if ((mark & row) != 0u) continue;
                bool perceived =
                    d.db > 0.0f && w.hearing > 0.0f &&
                    sound_heard_point(sound, grid, subMat, d.at, pos, d.db, w.hearing).audible;
                if (!perceived && !blind)
                    perceived = sight_law(grid, subMat, w, d.at, d.at, d.vis, [&] {
                                    return body_light(lightVis, lamps, grid, d.at, d.at);
                                }) == SightCut::Seen;
                if (perceived) mark = static_cast<std::uint16_t>(mark | row);
            }
        }

        if (sen.foe != entt::null) {
            ++out.sawFoe;
            sen.foeBearing = bestBearing;
            std::int64_t value = 0;
            if (bestBody->mr != nullptr) {
                sen.foeSide = kPlaceSideBeast;
                if (static_cast<std::size_t>(bestBody->mr->kind) < kMobKindCount)
                    sen.foeTier = kMobTable[bestBody->mr->kind].tier;
                if (const Bag* bag = reg.try_get<const Bag>(sen.foe)) value = inventory_value(bag->inv);
            } else if (bestBody->nr != nullptr && pool.valid(bestBody->nr->id)) {
                sen.foeSide = body_row(pool, bestBody->nr->id);
                sen.foeTier = pool.rpg(bestBody->nr->id).level;
                value = inventory_value(pool.inventory(bestBody->nr->id));
            }
            sen.foeValue = static_cast<std::uint32_t>(
                std::clamp<std::int64_t>(value, 0, 0xFFFFFFFFll));
        }

        const float hearMult = w.hearing;
        if (hearMult <= 0.0f) continue;
        float saidDb = 0.0f;
        for (const Said& sd : said) {
            if (sd.who == e) continue;
            const SoundEval ev =
                sound_heard_point(sound, grid, subMat, sd.at, pos, sd.db, hearMult);
            if (!ev.audible || ev.heardDb <= saidDb) continue;
            saidDb = ev.heardDb;
            sen.speaker = sd.who;
            sen.phraseSeq = sd.seq;
            sen.phrase = sd.phrase;
        }
        const std::uint32_t listenerActor =
            noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(e)));
        SoundEval se;
        const Noise* n = sound_loudest_heard(sound, grid, subMat, noise, layer, pos,
                                             hearMult, listenerActor, &se);
        if (n == nullptr) continue;
        ++out.heard;
        sen.heardDb = static_cast<std::uint8_t>(std::clamp(std::lround(se.heardDb), 1L, 255L));
        sen.heardAt = se.apparentPos;
        sen.heardSource = vec3{n->x, n->y, n->z};
        sen.heardPathM = se.pathM;
    }
    return out;
}

}
