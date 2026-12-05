#include "game/perceive.h"

#include <cmath>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/prey.h"
#include "game/guide.h"
#include "game/investigate.h"
#include "game/look.h"
#include "game/mob_behaviour.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/wander.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga::game {

static_assert(kWitnessSightM == kGazeRange,
              "дальность глаза жителя (perceive.h) обязана равняться kGazeRange");

// ЕДИНСТВЕННЫЙ ЧИТАТЕЛЬ ЗАСЛОНЕНИЯ В ВОСПРИЯТИИ. Довод за дверь — в заголовке.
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

float sense_sight_m(SenseClass cls, const MobRef* mr) {
    const SenseRow& row = kSenseRows[static_cast<std::size_t>(cls)];
    if (cls != SenseClass::Monster || mr == nullptr) return row.sightM;
    if (static_cast<std::size_t>(mr->kind) >= kMobKindCount) return row.sightM;
    return behaviour_aggro_radius(
        static_cast<MobBehaviour>(mob_def(static_cast<MobKind>(mr->kind)).behaviour),
        row.sightM);
}

float sense_hearing_mult(SenseClass cls, const MobRef* mr) {
    const SenseRow& row = kSenseRows[static_cast<std::size_t>(cls)];
    if (cls != SenseClass::Monster || mr == nullptr) return row.hearingMult;
    if (static_cast<std::size_t>(mr->kind) >= kMobKindCount) return row.hearingMult;
    const MobBehaviour beh = static_cast<MobBehaviour>(
        mob_def(static_cast<MobKind>(mr->kind)).behaviour);
    return beh == MobBehaviour::DeadEcho ? 0.0f : row.hearingMult;
}

namespace {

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
    vec3 eye; // глаз тела (`body_eye@game/embody.h`) — один на движок, Ш2б
};

// Глаз из габарита тела; тело без AABB смотрит из центра.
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
                           reg.try_get<NpcRef>(e), eye_of(reg, e, tr.pos, gf)});
    }
    auto npcs = reg.view<const Transform, const NpcRef>();
    for (auto e : npcs) {
        if (reg.all_of<MobRef>(e)) continue;  // уже вписан первым видом
        const Transform& tr = npcs.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;  // довод — выше
        out.push_back(Body{e, tr.pos, nullptr, &npcs.get<const NpcRef>(e),
                           eye_of(reg, e, tr.pos, gf)});
    }
}

static_assert(kAimFreshTicks == kPerceivePeriod,
              "заявка прицела живёт ровно период восприятия: восприятие "
              "перезаявляет её раз в свой период ([look.h] Aim)");

} // namespace

PerceiveTick perceive_step(Registry& reg, const MacroGrid& grid,
                           const NoiseField& noise, NpcPool& pool,
                           const FoeMasks& foes, LayerId layer,
                           std::uint64_t tick, const GravityField* gravity,
                           const ZoneNav* zones) {
    PerceiveTick out{};
    const GravityFrame gf = steer_frame_of(gravity);
    // Земля сторожа края — та же, что возьмёт писатель: дверь пеленга судит
    // исполнимость шага к зоне цели ею же ([game/guide.h] `steer_pursue`).
    const SteerGround ground = steer_ground_of(&grid, gravity);
    const std::uint64_t phase = tick % kPerceivePeriod;
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);

    (void)reg.storage<Senses>();
    (void)reg.storage<Offence>();
    (void)reg.storage<Aim>(); // заявка прицела рождается внутри обхода (Ш2б)
    steer_pool_warm(reg);
    // Буфер переживает проходы — аллокаций в тике нет (тот же приём, что у
    // бинов в [game/combat.cpp]).
    static thread_local std::vector<Body> bodies;
    census_bodies(reg, layer, gf, bodies);
    for (const Body& self : bodies) {
        const Entity e = self.e;
        const vec3& pos = self.pos;
        const MobRef* mr = self.mr;
        const NpcRef* nr = self.nr;
        const bool human = reg.all_of<CameraTag>(e);
        if (hash_u32(static_cast<std::uint32_t>(entt::to_integral(e))) %
                kPerceivePeriod !=
            phase)
            continue;
        ++out.bodies;

        const SenseClass cls = human      ? SenseClass::Human
                               : mr != nullptr ? SenseClass::Monster
                                               : SenseClass::Resident;
        const SenseRow& row = kSenseRows[static_cast<std::size_t>(cls)];
        const float sightM = sense_sight_m(cls, mr);
        const float sight2 = sightM * sightM;
        const Look* look = reg.try_get<Look>(e);
        // СЛЕПОТА — СТРОКА, А НЕ ВЕТКА: `fovCos > 1` значит «конус пуст».
        // Телу без взгляда зрение тоже невыразимо, и это тот же случай.
        const bool blind = row.fovCos > 1.0f || look == nullptr;
        if (blind) ++out.blind;

        Senses& sen = reg.get_or_emplace<Senses>(e);
        sen.foe = entt::null;
        sen.foeDist = -1.0f;
        sen.visible = 0;
        sen.heardSev = 0;
        sen.tick = stamp;

        Entity offender = entt::null;
        const Offence* off = reg.try_get<Offence>(e);
        if (off != nullptr) {
            const Transform* ot = reg.valid(off->who) ? reg.try_get<Transform>(off->who) : nullptr;
            if (ot == nullptr || ot->layer != layer || reg.any_of<Dead, Corpse>(off->who)) {
                reg.remove<Offence>(e);
                off = nullptr;
            } else {
                offender = off->who;
                ++out.offended;
            }
        }

        const vec3 eye = self.eye;
        float bestDist2 = sight2;
        vec3 bestBearing{0.0f, 0.0f, 0.0f};

        if (!blind) {
            for (const Body& other : bodies) {
                const Entity t = other.e;
                if (t == e) continue;
                ++out.scanned;
                const MobRef* tmr = other.mr;
                const NpcRef* tnr = other.nr;
                // ОТСЕЧКА 1 — дистанция, тороидальная.
                const float d2 = wrap_dist2(pos, other.pos, kWorldExtent);
                if (d2 > sight2) continue;
                if (t != offender &&
                    !foe_pair(pool, foes, mr != nullptr,
                              nr != nullptr ? nr->id : kInvalidNpc,
                              tmr != nullptr,
                              tnr != nullptr ? tnr->id : kInvalidNpc))
                    continue;
                ++out.pairsNear;
                const float bx = wrap_delta_f(eye.x, other.eye.x, kWorldExtent);
                const float by = wrap_delta_f(eye.y, other.eye.y, kWorldExtent);
                const float bz = wrap_delta_f(eye.z, other.eye.z, kWorldExtent);
                // ОТСЕЧКА 2 — КОНУС. Агностичен к тому, что в клетке: это
                // чистая геометрия над направлением взгляда любого тела.
                if (!looking_at(look->dir, bx, by, bz, row.fovCos)) continue;
                ++out.pairsCone;
                // ОТСЕЧКА 3 — ЗАСЛОНЕНИЕ, одной дверью и ПОСЛЕДНЕЙ.
                ++out.rays;
                const vec3 at{eye.x + bx, eye.y + by, eye.z + bz};
                if (sight_blocked(grid, eye, at)) {
                    ++out.occluded;
                    continue;
                }
                if (sen.visible < 255) ++sen.visible;
                // Равные дистанции разводит id, а не порядок обхода: ближайший враг — свойство мира
                if (sen.foe == entt::null || d2 < bestDist2 ||
                    (d2 == bestDist2 && t < sen.foe)) {
                    bestDist2 = d2;
                    bestBearing = vec3{bx, by, bz};
                    sen.foe = t;
                    sen.foeDist = std::sqrt(d2);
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

        const float hearMult = sense_hearing_mult(cls, mr);
        if (hearMult <= 0.0f) continue;
        float dist = 0.0f;
        const Noise* n = loudest_heard(
            noise, layer, pos, hearMult,
            kInvestigateMinSeverity,
            static_cast<std::uint32_t>(entt::to_integral(e)), &dist);
        if (n == nullptr) continue;
        ++out.heard;
        sen.heardSev = n->severity;
        if (immobile || human) continue;
        if (dist <= kInvestigateArriveRadius) {
            if (steer_claim(reg, e, tick, SteerRank::Noise, target_hold()))
                ++out.claimNoise;
            continue;
        }
        const float hx = wrap_delta_f(pos.x, n->x, kWorldExtent);
        const float hy = wrap_delta_f(pos.y, n->y, kWorldExtent);
        const float hz = wrap_delta_f(pos.z, n->z, kWorldExtent);
        const float sp = mr != nullptr
                             ? static_cast<float>(
                                   mob_def(static_cast<MobKind>(mr->kind)).speedMmps) *
                                   0.001f
                             : kWalkSpeedMps;
        const vec3 toNoise{hx, hy, hz};
        Target heard;
        if (steer_pursue(reg, e, zones, gf, ground, pos, toNoise, toNoise, sp,
                         SteerRank::Noise, heard) &&
            steer_claim(reg, e, tick, SteerRank::Noise, heard))
            ++out.claimNoise;
    }
    return out;
}

} // namespace giga::game
