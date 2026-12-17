#include "game/perceive.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "game/brain_table.h"
#include "game/combat.h"
#include "game/condition_body.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/guide.h"
#include "game/investigate.h"
#include "game/light_table.h"
#include "game/light_vis_bake.h"
#include "game/look.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/prey.h"
#include "game/sound_field.h"
#include "game/wander.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga::game {

bool sight_blocked(const MacroGrid& grid, const vec3& eye, const vec3& at) {
    SubRayHit hit;
    return sub_march(grid, eye, at, hit);
}

const SenseRow kSenseRows[kSenseClassCount] = {
    {SenseClass::Monster, "монстр", kAggroRadius, kGazeCosHalfAngle,
     kInvestigateHearing},
    {SenseClass::Resident, "житель", kWitnessSightM, kGazeCosHalfAngle,
     kInvestigateHearing},
    {SenseClass::Human, "человек", kWitnessSightM, kGazeCosHalfAngle,
     kInvestigateHearing},
};

namespace {

constexpr float kLightFullScale = 0.80f;
constexpr float kBeaconMinLight01 = 0.75f;
constexpr float kCloseContactM = 2.0f;
constexpr float kCrouchHeightRatio = 0.78f;
constexpr float kDecoyBonusDb = 8.0f;

bool foe_pair(const NpcPool& pool, const FoeMasks& foes,
              bool selfIsMob, NpcId selfId, bool otherIsMob, NpcId otherId) {
    if (selfIsMob) {
        if (otherIsMob) return false;
        return mob_hostile_to(pool, otherId);
    }
    if (otherIsMob) return true;
    return bodies_foes(foes, pool, selfId, otherId);
}

bool ally_pair(const NpcPool& pool, const FoeMasks& foes,
               bool selfIsMob, NpcId selfId, bool otherIsMob, NpcId otherId) {
    if (selfIsMob) return otherIsMob;
    if (otherIsMob) return false;
    return !bodies_foes(foes, pool, selfId, otherId);
}

DetectionProfileId profile_from_mob_def(const MobDef& def) noexcept {
    if (has_flag(def.aiFlags, AiFlag::Immobile))
        return DetectionProfileId::TurretSensor;
    if (def.tier >= static_cast<std::uint8_t>(MobTier::Boss))
        return DetectionProfileId::ApexHorror;
    if (def.tier == static_cast<std::uint8_t>(MobTier::Elite) && def.dmg >= 28u)
        return DetectionProfileId::ApexHorror;
    if (has_flag(def.aiFlags, AiFlag::Ranged))
        return DetectionProfileId::GuardAlert;
    if (def.packMode == static_cast<std::uint8_t>(MobPackMode::Crowd) &&
        def.massG <= 90000u)
        return DetectionProfileId::PackVermin;
    if (def.massG >= 200000u && def.speedMmps <= 2400u)
        return DetectionProfileId::HeavyBrute;
    if (def.speedMmps >= 4500u &&
        def.packMode == static_cast<std::uint8_t>(MobPackMode::Loner) &&
        def.massG <= 100000u)
        return DetectionProfileId::ShadowAmbusher;
    if (def.speedMmps <= 1800u && def.massG <= 100000u)
        return DetectionProfileId::BlindStalker;
    return DetectionProfileId::WildRaider;
}

DetectionProfileId profile_from_brain(std::uint8_t brainId) noexcept {
    const BrainTraits& tr = brain_traits(brainId);
    if (tr.drivePatrol >= 0.70f && tr.duty >= 0.75f)
        return DetectionProfileId::LiquidatorPatrol;
    if (tr.drivePatrol >= 0.50f && tr.sociability <= 0.35f)
        return DetectionProfileId::CultistZealot;
    if (tr.risk >= 0.55f && tr.sociability <= 0.30f)
        return DetectionProfileId::WildRaider;
    if (tr.duty >= 0.70f && tr.drivePatrol <= 0.20f)
        return DetectionProfileId::Scientist;
    return DetectionProfileId::Resident;
}

DetectionProfileId resolve_profile(const Registry& reg, const NpcPool& pool,
                                   Entity e, const MobRef* mr,
                                   const NpcRef* nr) noexcept {
    if (const Senses* sen = reg.try_get<const Senses>(e);
        sen != nullptr && sen->profile < kDetectionProfileCount) {
        return static_cast<DetectionProfileId>(sen->profile);
    }
    if (mr != nullptr && static_cast<std::size_t>(mr->kind) < kMobKindCount) {
        return profile_from_mob_def(mob_def(static_cast<MobKind>(mr->kind)));
    }
    if (nr != nullptr && npc_ref_current(pool, *nr)) {
        return profile_from_brain(pool.brain(nr->id));
    }
    return DetectionProfileId::Resident;
}

bool body_is_crouching(const Registry& reg, const NpcPool& pool, Entity e,
                       const NpcRef* nr) noexcept {
    if (const Controller* ctl = reg.try_get<const Controller>(e);
        ctl != nullptr && ctl->crouch) {
        return true;
    }
    if (nr != nullptr && npc_ref_current(pool, *nr)) {
        const float nomH = static_cast<float>(pool.height_mm(nr->id)) * 0.001f;
        if (nomH > 0.5f) {
            if (const AABB* box = reg.try_get<const AABB>(e)) {
                const float halfMax =
                    std::max(box->half.x, std::max(box->half.y, box->half.z));
                if (2.0f * halfMax <= nomH * kCrouchHeightRatio) return true;
            }
        }
    }
    return false;
}

bool body_has_lit_beacon(const Registry& reg, const NpcPool& pool, Entity e,
                         const NpcRef* nr, const vec3& pos,
                         const LampTable* lamps) noexcept {
    if (nr != nullptr && npc_ref_current(pool, *nr) && pool.alive(nr->id)) {
        if (const Equipped* eq = reg.try_get<const Equipped>(e)) {
            const Inventory& inv = pool.inventory(nr->id);
            for (std::size_t r = 0; r < kEquipSlotCount; ++r) {
                const EquipSlot slot = slot_of_row(r);
                const ItemId lit = slot_lit(inv, *eq, slot);
                if (lit == kInvalidItem) continue;
                if (equipped_intact_index(inv, *eq, slot) < 0) continue;
                if (light_valid(static_cast<LightId>(item_def(lit).light))) return true;
            }
        }
    }
    if (lamps != nullptr) {
        for (const HandLamp& h : lamps->hands) {
            if (h.level > 0.05f && h.radiusM > 0.5f &&
                wrap_dist2(pos, h.pos, kWorldExtent) <= 2.25f) {
                return true;
            }
        }
    }
    return false;
}

float sample_light01(const MacroGrid& grid, const LightVisBake* lightVis,
                     const LampTable* lamps, const vec3& pos,
                     bool useLight) noexcept {
    if (!useLight) return 1.0f;
    static const LightVisBake kEmptyVis{};
    static const LampTable kEmptyLamps{};
    const LightVisBake& visRef = lightVis != nullptr ? *lightVis : kEmptyVis;
    const LampTable& lampRef = lamps != nullptr ? *lamps : kEmptyLamps;
    const float raw = light_at(visRef, lampRef, grid, pos);
    if (!std::isfinite(raw) || raw <= 0.0f) return 0.0f;
    return giga::clamp01(raw / kLightFullScale);
}

struct Body {
    Entity e;
    vec3 pos;
    const MobRef* mr;
    const NpcRef* nr;
    vec3 eye;
    bool stealthCached = false;
    bool crouching = false;
    bool hasBeacon = false;
    float light01 = 1.0f;
};

vec3 eye_of(const Registry& reg, Entity e, const vec3& pos,
            const GravityFrame& gf) {
    const AABB* box = reg.try_get<const AABB>(e);
    return box != nullptr ? body_eye(pos, box->half, gf) : pos;
}

void census_bodies(Registry& reg, LayerId layer, const GravityFrame& gf,
                   std::vector<Body>& out) {
    out.clear();
    auto mobs = reg.view<const Transform, const MobRef>();
    for (auto e : mobs) {
        const Transform& tr = mobs.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        out.push_back(Body{e, tr.pos, &mobs.get<const MobRef>(e),
                           reg.try_get<const NpcRef>(e), eye_of(reg, e, tr.pos, gf)});
    }
    auto npcs = reg.view<const Transform, const NpcRef>();
    for (auto e : npcs) {
        if (reg.all_of<MobRef>(e)) continue;
        const Transform& tr = npcs.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        out.push_back(Body{e, tr.pos, nullptr, &npcs.get<const NpcRef>(e),
                           eye_of(reg, e, tr.pos, gf)});
    }
}

void ensure_stealth_sample(Body& b, const Registry& reg, const NpcPool& pool,
                           const MacroGrid& grid,
                           const LightVisBake* lightVis, const LampTable* lamps,
                           bool useLight) noexcept {
    if (b.stealthCached) return;
    b.stealthCached = true;
    b.crouching = body_is_crouching(reg, pool, b.e, b.nr);
    b.hasBeacon = body_has_lit_beacon(reg, pool, b.e, b.nr, b.pos, lamps);
    b.light01 = sample_light01(grid, lightVis, lamps, b.pos, useLight);
}

void alert_nearby_allies(Registry& reg, const NpcPool& pool, const FoeMasks& foes,
                         const std::vector<Body>& bodies, const Body& sender,
                         float radiusM, const vec3& targetPos) {
    if (!(radiusM > 0.0f) || !std::isfinite(radiusM)) return;
    const float r2 = radiusM * radiusM;
    const bool selfMob = sender.mr != nullptr;
    const NpcId selfId = sender.nr != nullptr ? sender.nr->id : kInvalidNpc;
    for (const Body& ally : bodies) {
        if (ally.e == sender.e) continue;
        if (reg.all_of<Controller>(ally.e)) continue;
        if (wrap_dist2(sender.pos, ally.pos, kWorldExtent) > r2) continue;
        if (!ally_pair(pool, foes, selfMob, selfId, ally.mr != nullptr,
                       ally.nr != nullptr ? ally.nr->id : kInvalidNpc))
            continue;
        Senses* as = reg.try_get<Senses>(ally.e);
        if (as == nullptr) continue;
        if (as->alertState == AlertState::Alerted) continue;
        const DetectionProfileDef& ap =
            detection_profile(resolve_profile(reg, pool, ally.e, ally.mr, ally.nr));
        as->lastKnownPos = targetPos;
        as->investigatePos = targetPos;
        as->stealthFlags = static_cast<std::uint8_t>(
            as->stealthFlags | kStealthHasLastKnown | kStealthHasInvestigate);
        if (as->suspicion < 0.65f) as->suspicion = 0.65f;
        const float minSearch = ap.searchTimeS * 0.75f;
        if (as->memoryTimer < minSearch) as->memoryTimer = minSearch;
        as->alertState = AlertState::Searching;
    }
}

static_assert(kAimFreshTicks == kPerceivePeriod,
              "заявка прицела живёт ровно период восприятия");

} // namespace

DetectionProfileId detection_profile_for(const Registry& reg, const NpcPool& pool,
                                         Entity e) noexcept {
    if (!reg.valid(e)) return DetectionProfileId::Resident;
    return resolve_profile(reg, pool, e, reg.try_get<const MobRef>(e),
                           reg.try_get<const NpcRef>(e));
}

float stealth_effective_sight_m(const DetectionProfileDef& prof, float light01,
                                bool crouching, bool hasBeacon) noexcept {
    const float lit = std::isfinite(prof.visionRangeLitM) && prof.visionRangeLitM > 0.0f
                          ? prof.visionRangeLitM
                          : 0.0f;
    const float dark = std::isfinite(prof.visionRangeDarkM) && prof.visionRangeDarkM > 0.0f
                           ? prof.visionRangeDarkM
                           : 0.0f;
    const float maxBase = std::max(lit, dark);
    if (!(maxBase > 0.0f) || prof.fovCos > 1.0f) return 0.0f;
    float l = std::isfinite(light01) ? giga::clamp01(light01) : 0.0f;
    if (hasBeacon && l < kBeaconMinLight01) l = kBeaconMinLight01;
    const float base = dark + (lit - dark) * l;
    const float stance = crouching ? prof.crouchStealthMult : 1.0f;
    const float beacon = hasBeacon ? prof.flashlightBeaconMult : 1.0f;
    float eff = base * stance * beacon;
    const float closeFloor = std::min(kCloseContactM, maxBase);
    if (eff < closeFloor) eff = closeFloor;
    return std::isfinite(eff) ? eff : 0.0f;
}

StealthHudState highest_threat_stealth_state(const Registry& reg, const NpcPool& pool,
                                             const FoeMasks& foes, Entity target,
                                             LayerId layer) noexcept {
    StealthHudState out{};
    if (target == entt::null || !reg.valid(target) || reg.any_of<Dead, Corpse>(target))
        return out;
    const bool tIsMob = reg.all_of<MobRef>(target);
    const NpcRef* tnr = reg.try_get<const NpcRef>(target);
    const NpcId tId = tnr != nullptr ? tnr->id : kInvalidNpc;

    auto view = reg.view<const Transform, const Senses>();
    for (auto e : view) {
        if (e == target) continue;
        if (view.get<const Transform>(e).layer != layer) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        if (reg.all_of<Controller>(e)) continue;
        const Senses& sen = view.get<const Senses>(e);
        if (sen.alertState == AlertState::Unaware && !(sen.suspicion > 0.0f)) continue;
        const bool eIsMob = reg.all_of<MobRef>(e);
        const NpcRef* enr = reg.try_get<const NpcRef>(e);
        const NpcId eId = enr != nullptr ? enr->id : kInvalidNpc;
        const Offence* off = reg.try_get<const Offence>(e);
        const bool hostile = (off != nullptr && off->who == target) ||
                             foe_pair(pool, foes, eIsMob, eId, tIsMob, tId);
        if (!hostile) continue;
        const float s = std::isfinite(sen.suspicion) ? giga::clamp01(sen.suspicion) : 0.0f;
        if (s > out.maxSuspicion) out.maxSuspicion = s;
        if (sen.alertState == AlertState::Suspicious) {
            ++out.suspiciousCount;
        } else if (sen.alertState == AlertState::Searching) {
            ++out.searchingCount;
        } else if (sen.alertState == AlertState::Alerted) {
            ++out.alertedCount;
        }
        if (static_cast<std::uint8_t>(sen.alertState) >
            static_cast<std::uint8_t>(out.highest)) {
            out.highest = sen.alertState;
        }
    }
    return out;
}

PerceiveTick perceive_step(Registry& reg, const MacroGrid& grid,
                           const NoiseField& noise, NpcPool& pool,
                           const FoeMasks& foes, LayerId layer,
                           std::uint64_t tick, const GravityField* gravity,
                           const ZoneNav* zones, const SoundField* sound,
                           const SubField<std::uint16_t>* subMat,
                           const LightVisBake* lightVis,
                           const LampTable* lamps) {
    PerceiveTick out{};
    const GravityFrame gf = steer_frame_of(gravity);
    const SteerGround ground = steer_ground_of(&grid, gravity);
    const std::uint64_t phase = tick % kPerceivePeriod;
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);

    if (lightVis == nullptr && lamps == nullptr) {
        if (const BodyView* bv = body_view_of(reg);
            bv != nullptr && bv->lightVis != nullptr && bv->lamps != nullptr &&
            bv->lightVis->valid()) {
            lightVis = bv->lightVis;
            lamps = bv->lamps;
        }
    }
    const bool useLight = (lightVis != nullptr || lamps != nullptr);

    (void)reg.storage<Senses>();
    (void)reg.storage<Offence>();
    (void)reg.storage<Aim>();
    steer_pool_warm(reg);

    static thread_local std::vector<Body> bodies;
    census_bodies(reg, layer, gf, bodies);
    for (std::size_t si = 0; si < bodies.size(); ++si) {
        const Body& self = bodies[si];
        const Entity e = self.e;
        const vec3& pos = self.pos;
        const MobRef* mr = self.mr;
        const NpcRef* nr = self.nr;
        const bool human = reg.all_of<Controller>(e);
        if (hash_u32(static_cast<std::uint32_t>(entt::to_integral(e))) %
                kPerceivePeriod !=
            phase)
            continue;
        ++out.bodies;

        Senses& sen = reg.get_or_emplace<Senses>(e);
        const bool hadPrior = sen.tick != 0u && stamp > sen.tick;
        const float dt = hadPrior
                             ? std::clamp(static_cast<float>(stamp - sen.tick) * kSimDt,
                                          kSimDt, 0.5f)
                             : static_cast<float>(kPerceivePeriod) * kSimDt;
        if (!std::isfinite(sen.suspicion)) sen.suspicion = 0.0f;
        if (!std::isfinite(sen.memoryTimer)) sen.memoryTimer = 0.0f;
        const AlertState prevState = sen.alertState;

        const DetectionProfileId profId = resolve_profile(reg, pool, e, mr, nr);
        const DetectionProfileDef& prof = detection_profile(profId);

        const float baseMaxM =
            std::max(prof.visionRangeLitM, prof.visionRangeDarkM);
        const float maxSightM =
            baseMaxM * std::max(1.0f, prof.flashlightBeaconMult);
        const float baseMax2 = baseMaxM * baseMaxM;
        const float maxSight2 = maxSightM * maxSightM;
        const Look* look = reg.try_get<const Look>(e);
        const bool blind = prof.fovCos > 1.0f || look == nullptr;
        if (blind) ++out.blind;

        sen.foe = entt::null;
        sen.foeDist = -1.0f;
        sen.visible = 0;
        sen.heardDb = 0;
        sen.tick = stamp;

        Entity offender = entt::null;
        const Offence* off = reg.try_get<const Offence>(e);
        if (off != nullptr) {
            const Transform* ot =
                reg.valid(off->who) ? reg.try_get<const Transform>(off->who) : nullptr;
            if (ot == nullptr || ot->layer != layer || reg.any_of<Dead, Corpse>(off->who)) {
                reg.remove<Offence>(e);
                off = nullptr;
            } else {
                offender = off->who;
                ++out.offended;
            }
        }

        const vec3 eye = self.eye;
        float bestDist2 = maxSight2 + 1.0f;
        float bestEffRange = maxSightM;
        float bestLight01 = 1.0f;
        bool bestHasBeacon = false;
        vec3 bestBearing{0.0f, 0.0f, 0.0f};
        vec3 bestTargetPos{0.0f, 0.0f, 0.0f};

        if (!blind) {
            for (std::size_t oi = 0; oi < bodies.size(); ++oi) {
                Body& other = bodies[oi];
                const Entity t = other.e;
                if (t == e) continue;
                ++out.scanned;
                const float d2 = wrap_dist2(pos, other.pos, kWorldExtent);
                if (d2 > maxSight2) continue;
                if (t != offender &&
                    !foe_pair(pool, foes, mr != nullptr,
                              nr != nullptr ? nr->id : kInvalidNpc,
                              other.mr != nullptr,
                              other.nr != nullptr ? other.nr->id : kInvalidNpc))
                    continue;
                const bool withinBase = (d2 <= baseMax2);
                if (withinBase) ++out.pairsNear;
                const float bx = wrap_delta_f(eye.x, other.eye.x, kWorldExtent);
                const float by = wrap_delta_f(eye.y, other.eye.y, kWorldExtent);
                const float bz = wrap_delta_f(eye.z, other.eye.z, kWorldExtent);
                if (!looking_at(look->dir, bx, by, bz, prof.fovCos)) continue;
                ensure_stealth_sample(other, reg, pool, grid, lightVis, lamps, useLight);
                const float effRange = stealth_effective_sight_m(
                    prof, other.light01, other.crouching, other.hasBeacon);
                if (d2 > effRange * effRange) continue;
                if (!withinBase) ++out.pairsNear;
                ++out.pairsCone;
                ++out.rays;
                const vec3 at{eye.x + bx, eye.y + by, eye.z + bz};
                if (sight_blocked(grid, eye, at)) {
                    ++out.occluded;
                    continue;
                }
                if (sen.visible < 255) ++sen.visible;
                if (sen.foe == entt::null || d2 < bestDist2 ||
                    (d2 == bestDist2 && t < sen.foe)) {
                    bestDist2 = d2;
                    bestEffRange = effRange;
                    bestLight01 = other.light01;
                    bestHasBeacon = other.hasBeacon;
                    bestBearing = vec3{bx, by, bz};
                    bestTargetPos = other.pos;
                    sen.foe = t;
                    sen.foeDist = std::sqrt(d2);
                }
            }
        }

        const bool immobile =
            mr != nullptr &&
            static_cast<std::size_t>(mr->kind) < kMobKindCount &&
            (mob_def(static_cast<MobKind>(mr->kind)).aiFlags &
             static_cast<std::uint32_t>(AiFlag::Immobile)) != 0u;
        const float moveSp =
            mr != nullptr
                ? static_cast<float>(mob_def(static_cast<MobKind>(mr->kind)).speedMmps) * 0.001f
                : kWalkSpeedMps;

        if (sen.foe != entt::null) {
            ++out.sawFoe;
            const float distFrac = giga::clamp01(
                1.0f - sen.foeDist / std::max(bestEffRange, 0.1f));
            float visRate = 0.55f + 1.15f * distFrac;
            if (sen.foeDist < kCloseContactM) visRate *= 3.0f;
            visRate *= (0.65f + 0.55f * bestLight01) * (bestHasBeacon ? 1.35f : 1.0f);
            const float riseS = sen.suspicion < 0.5f ? prof.suspicionRiseS : prof.alertRiseS;
            const float delta = 0.5f * (dt / std::max(riseS, 0.05f)) * visRate;
            sen.suspicion = giga::clamp01(sen.suspicion + delta);
            sen.lastKnownPos = bestTargetPos;
            sen.investigatePos = bestTargetPos;
            sen.stealthFlags = static_cast<std::uint8_t>(
                sen.stealthFlags | kStealthHasLastKnown | kStealthHasInvestigate);
            sen.memoryTimer = prof.searchTimeS;
            if (sen.suspicion >= 1.0f || prevState == AlertState::Alerted) {
                sen.suspicion = 1.0f;
                sen.alertState = AlertState::Alerted;
                if (prevState != AlertState::Alerted && !human &&
                    prof.packAlertRadiusM > 0.0f) {
                    alert_nearby_allies(reg, pool, foes, bodies, self,
                                        prof.packAlertRadiusM, bestTargetPos);
                }
            } else {
                sen.alertState = AlertState::Suspicious;
            }
            if (!human) {
                ++out.claimAim;
                reg.emplace_or_replace<Aim>(
                    e, Aim{vec3{eye.x + bestBearing.x, eye.y + bestBearing.y,
                                eye.z + bestBearing.z},
                           stamp});
            }
            if (!immobile && !human) {
                Target chase;
                if (steer_pursue(reg, e, zones, gf, ground, pos, bestBearing,
                                 bestBearing, moveSp, SteerRank::Chase, chase) &&
                    steer_claim(reg, e, tick, SteerRank::Chase, chase))
                    ++out.claimSight;
            }
            continue;
        }

        if (off != nullptr && !blind && !human && tick - off->tick <= kPerceivePeriod) {
            ++out.turned;
            sen.lastKnownPos = off->from;
            sen.investigatePos = off->from;
            sen.stealthFlags = static_cast<std::uint8_t>(
                sen.stealthFlags | kStealthHasLastKnown | kStealthHasInvestigate);
            if (sen.suspicion < 0.75f) sen.suspicion = 0.75f;
            if (sen.memoryTimer < prof.searchTimeS) sen.memoryTimer = prof.searchTimeS;
            sen.alertState = AlertState::Searching;
            reg.emplace_or_replace<Aim>(e, Aim{off->from, stamp});
            continue;
        }

        bool actedOnNoise = false;
        const float hearMult = prof.hearingMult;
        if (hearMult > 0.0f) {
            const std::uint32_t listenerActor =
                noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(e)));
            SoundEval se;
            const Noise* n = sound_loudest_heard(sound, grid, subMat, noise, layer, pos,
                                                 hearMult, listenerActor, &se);
            if (n != nullptr) {
                ++out.heard;
                sen.heardDb =
                    static_cast<std::uint8_t>(std::clamp(std::lround(se.heardDb), 1L, 255L));
                const bool isDecoy =
                    n->source == static_cast<std::uint8_t>(NoiseSource::Decoy);
                const float trigDb = isDecoy ? (kInvestigateDb - kDecoyBonusDb) : kInvestigateDb;
                if (!human && se.heardDb > trigDb) {
                    const vec3 srcPos =
                        (std::isfinite(se.apparentPos.x) && std::isfinite(se.apparentPos.y) &&
                         std::isfinite(se.apparentPos.z))
                            ? se.apparentPos
                            : vec3{n->x, n->y, n->z};
                    sen.investigatePos = srcPos;
                    sen.stealthFlags = static_cast<std::uint8_t>(
                        sen.stealthFlags | kStealthHasInvestigate);
                    if (sen.memoryTimer < prof.searchTimeS) sen.memoryTimer = prof.searchTimeS;
                    const float gain =
                        giga::clamp01((se.heardDb - (kInvestigateDb - kDecoyBonusDb)) / 40.0f);
                    const float floorS = isDecoy ? 0.55f : 0.35f;
                    sen.suspicion = std::min(0.95f, std::max(sen.suspicion + gain * 0.45f, floorS));
                    if (isDecoy || se.heardDb > kInvestigateDb || sen.suspicion >= 0.5f) {
                        sen.alertState = AlertState::Searching;
                    } else if (sen.alertState == AlertState::Unaware) {
                        sen.alertState = AlertState::Suspicious;
                    }
                    reg.emplace_or_replace<Aim>(e, Aim{srcPos, stamp});
                    if (!immobile) {
                        actedOnNoise = true;
                        const float dist = se.pathM;
                        if (dist <= kInvestigateArriveRadius) {
                            if (steer_claim(reg, e, tick, SteerRank::Noise, target_hold()))
                                ++out.claimNoise;
                        } else {
                            const vec3 toNoise =
                                wrap_delta3(pos, vec3{n->x, n->y, n->z}, kWorldExtent);
                            const vec3 toApparent = wrap_delta3(pos, srcPos, kWorldExtent);
                            Target heard;
                            if (steer_pursue(reg, e, zones, gf, ground, pos, toNoise,
                                             toApparent, moveSp, SteerRank::Noise, heard) &&
                                steer_claim(reg, e, tick, SteerRank::Noise, heard))
                                ++out.claimNoise;
                        }
                    }
                }
            }
        }
        if (actedOnNoise) continue;

        if (prevState == AlertState::Alerted) {
            sen.alertState = AlertState::Searching;
            sen.investigatePos = sen.lastKnownPos;
            sen.stealthFlags = static_cast<std::uint8_t>(
                sen.stealthFlags | kStealthHasInvestigate);
            sen.memoryTimer = prof.searchTimeS;
        }

        if (sen.alertState == AlertState::Searching) {
            sen.memoryTimer -= dt;
            if (sen.memoryTimer > 0.0f) {
                if (!immobile && !human &&
                    (sen.stealthFlags & kStealthHasInvestigate) != 0u) {
                    const vec3 toMem = wrap_delta3(pos, sen.investigatePos, kWorldExtent);
                    const float memDist = std::sqrt(
                        toMem.x * toMem.x + toMem.y * toMem.y + toMem.z * toMem.z);
                    if (memDist <= kInvestigateArriveRadius) {
                        if (steer_claim(reg, e, tick, SteerRank::Noise, target_hold()))
                            ++out.claimSearch;
                        const float ang = sen.memoryTimer * 1.4f;
                        vec3 scanOff{0.0f, 0.0f, 0.0f};
                        const float ca = std::cos(ang) * 4.0f;
                        const float sa = std::sin(ang) * 4.0f;
                        if (gf.tanA == 0) scanOff.x = ca;
                        else if (gf.tanA == 1) scanOff.y = ca;
                        else scanOff.z = ca;
                        if (gf.tanB == 0) scanOff.x = sa;
                        else if (gf.tanB == 1) scanOff.y = sa;
                        else scanOff.z = sa;
                        reg.emplace_or_replace<Aim>(e, Aim{pos + scanOff, stamp});
                    } else {
                        Target searchTgt;
                        if (steer_pursue(reg, e, zones, gf, ground, pos, toMem, toMem,
                                         moveSp, SteerRank::Noise, searchTgt) &&
                            steer_claim(reg, e, tick, SteerRank::Noise, searchTgt))
                            ++out.claimSearch;
                        reg.emplace_or_replace<Aim>(e, Aim{sen.investigatePos, stamp});
                    }
                }
            } else {
                sen.memoryTimer = 0.0f;
                sen.stealthFlags = static_cast<std::uint8_t>(
                    sen.stealthFlags & ~kStealthHasInvestigate);
                sen.alertState = AlertState::Suspicious;
            }
        } else if (sen.alertState == AlertState::Suspicious) {
            sen.suspicion -= dt / std::max(prof.coolDownS, 0.1f);
            if (sen.suspicion <= 0.0f) {
                sen.suspicion = 0.0f;
                sen.memoryTimer = 0.0f;
                sen.alertState = AlertState::Unaware;
                sen.stealthFlags = 0u;
            }
        }
    }
    return out;
}

} // namespace giga::game
