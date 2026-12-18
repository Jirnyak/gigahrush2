#include "game/perceive.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "game/brain_table.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/embody.h"
#include "game/prey.h"
#include "game/guide.h"
#include "game/investigate.h"
#include "game/light_vis_bake.h"
#include "game/look.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/sound_field.h"
#include "game/wander.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga::game {

// ЕДИНСТВЕННЫЙ ЧИТАТЕЛЬ ЗАСЛОНЕНИЯ В ВОСПРИЯТИИ. Довод за дверь — в заголовке.
bool sight_blocked(const MacroGrid& grid, const vec3& eye, const vec3& at) {
    return sight_transmittance(grid, nullptr, eye, at) <= 0.0f;
}

namespace {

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
};

SenseBase sense_base_of(const NpcPool* pool, const MobRef* mr, const NpcRef* nr) {
    if (mr != nullptr) {
        const MobDef& d = mob_def(static_cast<MobKind>(mr->kind));
        return SenseBase{static_cast<float>(d.sightM), fov_cos_of_deg(d.fovDeg),
                         static_cast<float>(d.hearingE3) * 0.001f,
                         static_cast<float>(d.visE3) * 0.001f};
    }
    const std::uint8_t bid =
        (pool != nullptr && nr != nullptr && pool->valid(nr->id))
            ? pool->brain(nr->id)
            : kModuleCitizens;
    const BrainTraits& bt = brain_traits(bid);
    return SenseBase{bt.sightM, bt.fovCos, bt.hearing, bt.vis};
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

std::uint64_t hash_mix_u32(std::uint64_t h, std::uint32_t v) {
    h ^= static_cast<std::uint64_t>(v);
    return h * 1099511628211ull;
}

std::uint64_t lamps_fingerprint(const LampTable& lamps) {
    std::uint64_t h = 14695981039346656037ull;
    h = hash_mix_u32(h, static_cast<std::uint32_t>(lamps.level.size()));
    h = hash_mix_u32(h, static_cast<std::uint32_t>(lamps.hands.size()));
    for (float lv : lamps.level)
        h = hash_mix_u32(h, std::bit_cast<std::uint32_t>(lv));
    for (const HandLamp& hl : lamps.hands) {
        h = hash_mix_u32(h, std::bit_cast<std::uint32_t>(hl.pos.x));
        h = hash_mix_u32(h, std::bit_cast<std::uint32_t>(hl.pos.y));
        h = hash_mix_u32(h, std::bit_cast<std::uint32_t>(hl.pos.z));
        h = hash_mix_u32(h, std::bit_cast<std::uint32_t>(hl.dir.x));
        h = hash_mix_u32(h, std::bit_cast<std::uint32_t>(hl.dir.y));
        h = hash_mix_u32(h, std::bit_cast<std::uint32_t>(hl.dir.z));
        h = hash_mix_u32(h, std::bit_cast<std::uint32_t>(hl.level));
        h = hash_mix_u32(h, std::bit_cast<std::uint32_t>(hl.radiusM));
        h = hash_mix_u32(h, std::bit_cast<std::uint32_t>(hl.cosOuter));
    }
    return h;
}

struct LightCacheSlot {
    const void* regPtr = nullptr;
    const void* visPtr = nullptr;
    const void* gridPtr = nullptr;
    std::uint64_t period = ~0ull;
    std::uint64_t lampsHash = 0;
    std::uint32_t entity = ~0u;
    std::int16_t qx = 0;
    std::int16_t qy = 0;
    std::int16_t qz = 0;
    float factor = 1.0f;
};

constexpr std::size_t kLightCacheSize = 4096u;
constexpr std::size_t kLightCacheMask = kLightCacheSize - 1u;

float target_light_factor(const void* regPtr, const MacroGrid& grid,
                          const LightVisBake& lightVis, const LampTable& lamps,
                          std::uint64_t lampsHash, std::uint64_t period,
                          Entity target, const vec3& pos, const vec3& eye) {
    static thread_local LightCacheSlot cache[kLightCacheSize];
    const std::uint32_t eid = static_cast<std::uint32_t>(entt::to_integral(target));
    const std::int16_t qx = static_cast<std::int16_t>(std::lround(pos.x * 4.0f));
    const std::int16_t qy = static_cast<std::int16_t>(std::lround(pos.y * 4.0f));
    const std::int16_t qz = static_cast<std::int16_t>(std::lround(pos.z * 4.0f));
    LightCacheSlot& slot = cache[hash_u32(eid) & kLightCacheMask];
    if (slot.regPtr == regPtr && slot.visPtr == &lightVis && slot.gridPtr == &grid &&
        slot.period == period && slot.lampsHash == lampsHash && slot.entity == eid &&
        slot.qx == qx && slot.qy == qy && slot.qz == qz)
        return slot.factor;
    const float lPos = light_at(lightVis, lamps, grid, pos);
    const float lEye = light_at(lightVis, lamps, grid, eye);
    const float f = perceive_light_factor(std::max(lPos, lEye));
    slot.regPtr = regPtr;
    slot.visPtr = &lightVis;
    slot.gridPtr = &grid;
    slot.period = period;
    slot.lampsHash = lampsHash;
    slot.entity = eid;
    slot.qx = qx;
    slot.qy = qy;
    slot.qz = qz;
    slot.factor = f;
    return f;
}

constexpr int kBucketDim = 16;
constexpr int kBucketMask = kBucketDim - 1;
constexpr float kBucketM = kWorldExtent / static_cast<float>(kBucketDim);
constexpr std::size_t kBucketCount =
    static_cast<std::size_t>(kBucketDim * kBucketDim * kBucketDim);

int bucket_coord(float v) {
    return static_cast<int>(std::floor(wrapf(v, kWorldExtent) / kBucketM)) &
           kBucketMask;
}

std::uint32_t bucket_index(int bx, int by, int bz) {
    return static_cast<std::uint32_t>(((bz & kBucketMask) << 8) |
                                      ((by & kBucketMask) << 4) |
                                      (bx & kBucketMask));
}

bool foe_pair(const NpcPool& pool, const FoeMasks& foes,
                  bool selfIsMob, NpcId selfId, bool otherIsMob, NpcId otherId) {
    if (selfIsMob) {
        // Монстр и монстр не враждуют — у монстра нет строки алайфа вовсе,
        // поэтому вопрос к нему невыразим (и это перепись, не выбор).
        if (otherIsMob) return false;
        return mob_hostile_to(pool, otherId);
    }
    if (otherIsMob) return true;  // монстр враждебен любому телу с тождеством
    return bodies_foes(foes, pool, selfId, otherId);
}

struct Body {
    Entity e;
    vec3 pos;
    const MobRef* mr;
    const NpcRef* nr;
    vec3 eye;
    float vis;
};

vec3 eye_of(const Registry& reg, Entity e, const vec3& pos,
            const GravityFrame& gf) {
    const AABB* box = reg.try_get<const AABB>(e);
    return (box != nullptr && finite3(box->half)) ? body_eye(pos, box->half, gf)
                                                  : pos;
}

float census_bodies(Registry& reg, const NpcPool& pool, LayerId layer,
                    const GravityFrame& gf, std::uint64_t tick,
                    std::vector<Body>& out) {
    out.clear();
    float maxVis = 1.0f;
    auto mobs = reg.view<const Transform, const MobRef>();
    for (auto e : mobs) {
        const Transform& tr = mobs.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const MobRef* mr = &mobs.get<const MobRef>(e);
        const NpcRef* nr = reg.try_get<const NpcRef>(e);
        const SenseBase sb = sense_base_of(&pool, mr, nr);
        const float vis =
            std::max(0.0f, sb.vis * body_quantity(reg, e, Quantity::Visibility, tick));
        if (vis > maxVis) maxVis = vis;
        out.push_back(Body{e, tr.pos, mr, nr, eye_of(reg, e, tr.pos, gf), vis});
    }
    auto npcs = reg.view<const Transform, const NpcRef>();
    for (auto e : npcs) {
        if (reg.all_of<MobRef>(e)) continue;
        const Transform& tr = npcs.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        const NpcRef* nr = &npcs.get<const NpcRef>(e);
        const SenseBase sb = sense_base_of(&pool, nullptr, nr);
        const float vis =
            std::max(0.0f, sb.vis * body_quantity(reg, e, Quantity::Visibility, tick));
        if (vis > maxVis) maxVis = vis;
        out.push_back(Body{e, tr.pos, nullptr, nr, eye_of(reg, e, tr.pos, gf), vis});
    }
    return maxVis;
}

static_assert(kAimFreshTicks == kPerceivePeriod,
              "заявка прицела живёт ровно период восприятия: восприятие "
              "перезаявляет её раз в свой период ([look.h] Aim)");

} // namespace

bool perceive_sees(const Registry& reg, const MacroGrid& grid,
                   Entity observer, Entity target, const vec3& targetPos,
                   const vec3& targetEye, const GravityField* gravity,
                   std::uint64_t tick, const LightVisBake* lightVis,
                   const LampTable* lamps,
                   const SubField<std::uint16_t>* subMat,
                   const NpcPool* pool) {
    if (observer == entt::null || !reg.valid(observer)) return false;
    if (!finite3(targetPos) || !finite3(targetEye)) return false;
    const Transform* tr = reg.try_get<const Transform>(observer);
    if (tr == nullptr || !finite3(tr->pos)) return false;
    const Look* look = reg.try_get<const Look>(observer);
    if (look == nullptr) return false;
    const SenseBase obsBase =
        sense_base_of(pool, reg.try_get<const MobRef>(observer),
                      reg.try_get<const NpcRef>(observer));
    const float rawSightM =
        obsBase.sightM *
        std::max(0.0f, body_quantity(reg, observer, Quantity::SightRange, tick));
    const float sightM = std::isfinite(rawSightM)
                             ? std::min(kMaxSightRangeM, rawSightM)
                             : 0.0f;
    const float fovCos = effective_fov_cos(
        obsBase.fovCos, body_quantity(reg, observer, Quantity::SightFov, tick));
    if (fovCos > 1.0f || !(sightM > 0.0f)) return false;
    float targetVis = 1.0f;
    if (target != entt::null && reg.valid(target)) {
        const SenseBase tgtBase =
            sense_base_of(pool, reg.try_get<const MobRef>(target),
                          reg.try_get<const NpcRef>(target));
        targetVis = std::max(
            0.0f, tgtBase.vis * body_quantity(reg, target, Quantity::Visibility, tick));
    }
    const float maxSight = sightM * targetVis;
    if (!(maxSight > 0.0f)) return false;
    const float d2 = wrap_dist2(tr->pos, targetPos, kWorldExtent);
    if (!std::isfinite(d2) || d2 > maxSight * maxSight) return false;
    const GravityFrame gf = steer_frame_of(gravity);
    const vec3 eye = eye_of(reg, observer, tr->pos, gf);
    if (!finite3(eye)) return false;
    const vec3 delta = wrap_delta3(eye, targetEye, kWorldExtent);
    if (!looking_at(look->dir, delta.x, delta.y, delta.z, fovCos)) return false;
    float effSight = maxSight;
    if (lightVis != nullptr && lamps != nullptr && lightVis->valid()) {
        const float lPos = light_at(*lightVis, *lamps, grid, targetPos);
        const float lEye = light_at(*lightVis, *lamps, grid, targetEye);
        const float lightSight =
            maxSight * perceive_light_factor(std::max(lPos, lEye));
        effSight = std::min(maxSight, std::max(lightSight, kSightCloseFloorM));
        if (d2 > effSight * effSight) return false;
    }
    const vec3 at{eye.x + delta.x, eye.y + delta.y, eye.z + delta.z};
    if (!finite3(at)) return false;
    const float trMed = sight_transmittance(grid, subMat, eye, at);
    if (!(trMed > 0.0f)) return false;
    if (trMed < 1.0f) {
        const float medSight = effSight * trMed;
        if (d2 > medSight * medSight) return false;
    }
    return true;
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
    const std::uint64_t period = tick / kPerceivePeriod;
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);
    const bool hasLight =
        lightVis != nullptr && lamps != nullptr && lightVis->valid();
    const std::uint64_t lampsHash = hasLight ? lamps_fingerprint(*lamps) : 0ull;

    (void)reg.storage<Senses>();
    (void)reg.storage<Offence>();
    (void)reg.storage<Aim>();
    steer_pool_warm(reg);
    static thread_local std::vector<Body> bodies;
    const float maxVisInLayer = census_bodies(reg, pool, layer, gf, tick, bodies);

    static thread_local std::uint32_t bucketHead[kBucketCount];
    static thread_local bool bucketInit = false;
    static thread_local std::vector<std::uint32_t> bucketNext;
    static thread_local std::vector<std::uint32_t> touchedBuckets;
    const bool useBuckets = bodies.size() > 32u;
    if (useBuckets) {
        if (!bucketInit) {
            std::fill_n(bucketHead, kBucketCount, ~std::uint32_t{0});
            bucketInit = true;
        }
        bucketNext.resize(bodies.size());
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            const vec3& bp = bodies[i].pos;
            const std::uint32_t bi =
                bucket_index(bucket_coord(bp.x), bucket_coord(bp.y),
                             bucket_coord(bp.z));
            if (bucketHead[bi] == ~std::uint32_t{0}) touchedBuckets.push_back(bi);
            bucketNext[i] = bucketHead[bi];
            bucketHead[bi] = static_cast<std::uint32_t>(i);
        }
    }

    const std::size_t bodyCount = bodies.size();
    const std::size_t startIdx =
        bodyCount > 0u ? static_cast<std::size_t>((tick * 131ull) % bodyCount)
                       : 0u;
    for (std::size_t bodyStep = 0u; bodyStep < bodyCount; ++bodyStep) {
        const Body& self = bodies[(startIdx + bodyStep) % bodyCount];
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

        const SenseBase base = sense_base_of(&pool, mr, nr);
        const float rawSightM =
            base.sightM *
            std::max(0.0f, body_quantity(reg, e, Quantity::SightRange, tick));
        const float sightM = std::isfinite(rawSightM)
                                 ? std::min(kMaxSightRangeM, rawSightM)
                                 : 0.0f;
        const float fovCos = effective_fov_cos(
            base.fovCos, body_quantity(reg, e, Quantity::SightFov, tick));
        const Look* look = reg.try_get<const Look>(e);
        const bool blind = fovCos > 1.0f || !(sightM > 0.0f) || look == nullptr;
        if (blind) ++out.blind;

        Senses& sen = reg.get_or_emplace<Senses>(e);
        const Entity prevFoe = sen.foe;
        const float prevFoeDist = sen.foeDist;
        const std::uint8_t prevVisible = sen.visible;
        sen.foe = entt::null;
        sen.foeDist = -1.0f;
        sen.visible = 0;
        sen.heardDb = 0;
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

        const vec3 eye = self.eye;
        float bestDist2 = 1e30f;
        vec3 bestBearing{0.0f, 0.0f, 0.0f};

        if (!blind) {
            bool hitBudget = false;
            auto check_candidate = [&](const Body& other) {
                const Entity t = other.e;
                if (t == e) return;
                ++out.scanned;
                const float maxSight = sightM * other.vis;
                if (!(maxSight > 0.0f)) return;
                const float d2 = wrap_dist2(pos, other.pos, kWorldExtent);
                if (d2 > maxSight * maxSight) return;
                const MobRef* tmr = other.mr;
                const NpcRef* tnr = other.nr;
                if (t != offender &&
                    !foe_pair(pool, foes, mr != nullptr,
                              nr != nullptr ? nr->id : kInvalidNpc,
                              tmr != nullptr,
                              tnr != nullptr ? tnr->id : kInvalidNpc))
                    return;
                ++out.pairsNear;
                const float bx = wrap_delta_f(eye.x, other.eye.x, kWorldExtent);
                const float by = wrap_delta_f(eye.y, other.eye.y, kWorldExtent);
                const float bz = wrap_delta_f(eye.z, other.eye.z, kWorldExtent);
                if (!looking_at(look->dir, bx, by, bz, fovCos)) return;
                float effSight = maxSight;
                if (hasLight) {
                    const float lf = target_light_factor(
                        &reg, grid, *lightVis, *lamps, lampsHash, period, t,
                        other.pos, other.eye);
                    const float lightSight = maxSight * lf;
                    effSight =
                        std::min(maxSight, std::max(lightSight, kSightCloseFloorM));
                    if (d2 > effSight * effSight) return;
                }
                ++out.pairsCone;
                if (out.rays >= kMaxSightRaysPerTick) {
                    hitBudget = true;
                    return;
                }
                ++out.rays;
                const vec3 at{eye.x + bx, eye.y + by, eye.z + bz};
                const float trMed = sight_transmittance(grid, subMat, eye, at);
                if (!(trMed > 0.0f)) {
                    ++out.occluded;
                    return;
                }
                if (trMed < 1.0f) {
                    const float medSight = effSight * trMed;
                    if (d2 > medSight * medSight) {
                        ++out.occluded;
                        return;
                    }
                }
                if (sen.visible < 255) ++sen.visible;
                if (sen.foe == entt::null || d2 < bestDist2 ||
                    (d2 == bestDist2 && t < sen.foe)) {
                    bestDist2 = d2;
                    bestBearing = vec3{bx, by, bz};
                    sen.foe = t;
                    sen.foeDist = std::sqrt(d2);
                }
            };

            const float searchR = sightM * maxVisInLayer;
            const int radCells = static_cast<int>(std::ceil(searchR / kBucketM));
            if (useBuckets && radCells < kBucketDim / 2) {
                const int cx = bucket_coord(pos.x);
                const int cy = bucket_coord(pos.y);
                const int cz = bucket_coord(pos.z);
                for (int dz = -radCells; dz <= radCells && !hitBudget; ++dz)
                    for (int dy = -radCells; dy <= radCells && !hitBudget; ++dy)
                        for (int dx = -radCells; dx <= radCells && !hitBudget; ++dx) {
                            std::uint32_t idx =
                                bucketHead[bucket_index(cx + dx, cy + dy, cz + dz)];
                            while (idx != ~std::uint32_t{0} && !hitBudget) {
                                check_candidate(bodies[idx]);
                                idx = bucketNext[idx];
                            }
                        }
            } else {
                for (const Body& other : bodies) {
                    check_candidate(other);
                    if (hitBudget) break;
                }
            }
            if (hitBudget) {
                ++out.budgetHit;
                if (sen.foe == entt::null && prevFoe != entt::null &&
                    reg.valid(prevFoe) && !reg.any_of<Dead, Corpse>(prevFoe)) {
                    const Transform* pt = reg.try_get<const Transform>(prevFoe);
                    if (pt != nullptr && pt->layer == layer) {
                        sen.foe = prevFoe;
                        sen.foeDist = prevFoeDist;
                        sen.visible = prevVisible;
                        const vec3 prevEye = eye_of(reg, prevFoe, pt->pos, gf);
                        bestBearing = wrap_delta3(eye, prevEye, kWorldExtent);
                    }
                }
            }
        }

        const bool immobile =
            mr != nullptr &&
            static_cast<std::size_t>(mr->kind) < kMobKindCount &&
            (mob_def(static_cast<MobKind>(mr->kind)).aiFlags &
             static_cast<std::uint8_t>(AiFlag::Immobile)) != 0;
        if (sen.foe != entt::null) {
            ++out.sawFoe;
            if (!human) {
                ++out.claimAim;
                reg.emplace_or_replace<Aim>(
                    e, Aim{vec3{eye.x + bestBearing.x, eye.y + bestBearing.y,
                                eye.z + bestBearing.z},
                           stamp});
            }
            if (!immobile && !human) {
                const float sp =
                    mr != nullptr
                        ? static_cast<float>(
                              mob_def(static_cast<MobKind>(mr->kind)).speedMmps) *
                              0.001f
                        : kWalkSpeedMps;
                Target chase;
                if (steer_pursue(reg, e, zones, gf, ground, pos, bestBearing,
                                 bestBearing, sp, SteerRank::Chase, chase) &&
                    steer_claim(reg, e, tick, SteerRank::Chase, chase))
                    ++out.claimSight;
            }
            continue;  // ЗРЕНИЕ СТАРШЕ СЛУХА — услышанное уже не нужно
        }
        if (off != nullptr && !blind && !human && tick - off->tick <= kPerceivePeriod) {
            ++out.turned;
            reg.emplace_or_replace<Aim>(e, Aim{off->from, stamp});
            continue;
        }

        const float rawHear =
            base.hearing * body_quantity(reg, e, Quantity::Hearing, tick);
        const float hearMult =
            (std::isfinite(rawHear) && rawHear > 0.0f) ? rawHear : 0.0f;
        if (hearMult <= 0.0f) continue;
        const std::uint32_t listenerActor =
            noise_actor_token(static_cast<std::uint32_t>(entt::to_integral(e)));
        SoundEval se;
        const Noise* n = sound_loudest_heard(sound, grid, subMat, noise, layer, pos,
                                             hearMult, listenerActor, &se);
        if (n == nullptr) continue;
        ++out.heard;
        sen.heardDb = static_cast<std::uint8_t>(std::clamp(std::lround(se.heardDb), 1L, 255L));
        if (human) continue;
        if (!(se.heardDb > kInvestigateDb)) continue;
        const Steer* prevSteer = reg.try_get<const Steer>(e);
        const bool fleeing = prevSteer != nullptr &&
                             prevSteer->rank == SteerRank::Flee &&
                             stamp - prevSteer->tick <= static_cast<std::uint32_t>(kPerceivePeriod);
        if (!blind && !fleeing && finite3(se.apparentPos)) {
            reg.emplace_or_replace<Aim>(e, Aim{se.apparentPos, stamp});
        }
        if (immobile) continue;
        const float dist = se.pathM;
        const vec3 apparentPos = se.apparentPos;
        if (dist <= kInvestigateArriveRadius) {
            if (steer_claim(reg, e, tick, SteerRank::Noise, target_hold()))
                ++out.claimNoise;
            continue;
        }
        const vec3 toNoise =
            wrap_delta3(pos, vec3{n->x, n->y, n->z}, kWorldExtent);
        const vec3 toApparent = wrap_delta3(pos, apparentPos, kWorldExtent);
        const float sp = mr != nullptr
                             ? static_cast<float>(
                                   mob_def(static_cast<MobKind>(mr->kind)).speedMmps) *
                                   0.001f
                             : kWalkSpeedMps;
        Target heard;
        if (steer_pursue(reg, e, zones, gf, ground, pos, toNoise, toApparent,
                         sp, SteerRank::Noise, heard) &&
            steer_claim(reg, e, tick, SteerRank::Noise, heard))
            ++out.claimNoise;
    }
    if (useBuckets) {
        for (std::uint32_t bi : touchedBuckets) bucketHead[bi] = ~std::uint32_t{0};
        touchedBuckets.clear();
    }
    return out;
}

} // namespace giga::game
