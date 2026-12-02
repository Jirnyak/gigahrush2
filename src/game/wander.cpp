#include "core/rng.h"
#include "game/wander.h"

#include <cmath>
#include <vector>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/ai.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/prey.h"
#include "game/guide.h"
#include "game/hunt.h"
#include "game/look.h"
#include "game/mob_behaviour.h"
#include "game/mob_table.h"
#include "game/mob_spawn.h"
#include "world/gravity.h"
#include "world/types.h"

namespace giga::game {

namespace {


// Visits to wait before choosing a new destination after arriving or failing.
// Staggered visits, not ticks: with kWanderPeriod = 8 at 120 Hz this is ~1.1 s.
constexpr std::uint8_t kRepathCooldown = 16;

// kAggroRadius moved to wander.h — [investigate.h] needs the same number to decide
// whether a mob is already hunting by sight or is free to investigate a sound.

// Cell the agent currently occupies.
void agent_cell(const vec3& pos, int& cx, int& cy, int& cz) {
    cx = wrap_macro(static_cast<int>(std::floor(pos.x / kCellSize)));
    cy = wrap_macro(static_cast<int>(std::floor(pos.y / kCellSize)));
    cz = wrap_macro(static_cast<int>(std::floor(pos.z / kCellSize)));
}

} // namespace

RoomId pack_target_zone(std::uint8_t pack, std::uint64_t tick,
                        std::uint32_t zones) {
    // Ноль зон — бейк не построен или этаж пуст. Делить на него нельзя, а
    // «цели нет» уже имеет имя.
    if (zones == 0) return kNoRoom;
    const std::uint32_t epoch = static_cast<std::uint32_t>(tick / kPackEpochTicks);
    const std::uint32_t h =
        hash_u32((static_cast<std::uint32_t>(pack) * 0x9e3779b9u) ^ hash_u32(epoch));
    // `RoomId` нумерует с единицы (ноль занят `kNoRoom`), таблица зон — с нуля.
    // Та же поправка на единицу, что у наряда ([game/ai.cpp] выбор зоны).
    return static_cast<RoomId>(h % zones + 1u);
}

std::uint32_t wander_init(Registry& reg, LayerId layer) {
    struct Candidate {
        Entity e;
        std::uint8_t pack;
    };
    std::vector<Candidate> fresh;

    auto view = reg.view<const Transform>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        {
            const Decider dec = decider_of(reg, e);
            if (dec == Decider::Human) continue; // за человеком решает человек
            if (dec == Decider::None) continue;
        }
        if (reg.all_of<WanderTarget>(e)) continue;       // already wandering
        std::uint8_t pack = 0;
        if (const MobRef* m = reg.try_get<MobRef>(e)) {
            // Immobile mobs are architecture; giving them a destination would only
            // make them fight their own zero speed every pass.
            if (has_flag(kMobTable[m->kind].aiFlags, AiFlag::Immobile)) continue;
            pack = m->pack;
        }
        fresh.push_back(Candidate{e, pack});
    }

    for (const Candidate& c : fresh) {
        reg.emplace<WanderTarget>(c.e, WanderTarget{kNoRoom, 0, c.pack});
    }
    return static_cast<std::uint32_t>(fresh.size());
}

namespace {

RoomId pick_leg_zone(const ZoneNav& zones, RoomId myZone, std::uint32_t id,
                     std::uint64_t tick, bool isMob) {
    const std::uint16_t legMax = zone_hops_for_metres(
        zones.part, isMob ? kWanderLegMetresMob : kWanderLegMetres);
    return zone_pick_near(zones, myZone,
                          hash_u32(id ^ static_cast<std::uint32_t>(tick)),
                          legMax);
}

} // namespace

WanderTick wander_step(Registry& reg, const MacroGrid& grid, NpcPool& pool,
                 const ZoneNav& zones, LayerId layer, std::uint64_t tick,
                 const GravityField* gravity) {
    WanderTick out;
    if (!zones.built()) return out;

    const GravityFrame gf = steer_frame_of(gravity);
    // Земля под сторожа края — та же, что возьмёт писатель ([game/guide.h]).
    const SteerGround ground = steer_ground_of(&grid, gravity);

    const std::uint32_t phase = static_cast<std::uint32_t>(tick % kWanderPeriod);

    bool haveVictim = false;
    vec3 victimPos{0, 0, 0};
    std::uint32_t victimId = 0;
    for (auto e : reg.view<const CameraTag, const Transform>()) {
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        // Тот же гейт добычи, что у атаки моба: иначе моб гнался бы за тем, кого не бьёт
        if (const NpcRef* nr = reg.try_get<NpcRef>(e))
            if (!mob_hostile_to(pool, nr->id)) continue;
        victimPos = t.pos;
        victimId = static_cast<std::uint32_t>(entt::to_integral(e));
        haveVictim = true;
        break;
    }

    steer_pool_warm(reg);
    static thread_local CellBins preyBins8m;
    bool preyBinsBuilt = false;
    // СКОРОСТИ В ВИДЕ БОЛЬШЕ НЕТ: прогулка заявляет цель, а пишет
    // `guide_step`. Вид сузился до того, что проход читает и правит сам.
    auto view = reg.view<Transform, WanderTarget>();
    for (auto e : view) {
        Transform& tr = view.get<Transform>(e);
        if (tr.layer != layer) continue;

        const MobRef* mr = reg.try_get<MobRef>(e);

        if (steer_claimed_by_stronger(reg, e, SteerRank::Walk, tick)) continue;

        // Отсекает решатель, а не компонент: вселение (take_camera) оставляет телу его WanderTarget
        {
            const Decider dec = decider_of(reg, e);
            if (dec == Decider::Human || dec == Decider::None) continue;
        }

        // Identity-hash stagger: an agent's slot is a function of its own id, so
        // the crowd spreads evenly across the period with no scheduling state.
        const std::uint32_t id = static_cast<std::uint32_t>(entt::to_integral(e));
        if (hash_u32(id) % kWanderPeriod != phase) continue;
        ++out.considered;

        WanderTarget& wt = view.get<WanderTarget>(e);

        // Цель пачки выводится каждый проход, не запоминается: иначе члены в разных слотах разойдутся
        if (wt.pack != 0) {
            wt.zone = pack_target_zone(wt.pack, tick, zones.dist.zones);
            ++out.packed;
        }

        if (mr) {
            const MobDef& md = kMobTable[mr->kind];
            const MobBehaviour beh = static_cast<MobBehaviour>(md.behaviour);
            const float radius = behaviour_aggro_radius(beh, kAggroRadius);

            // Скан добычи внутри живого вида безопасен: nearest_prey и бины читают const Registry
            bool chasing = false;
            float ax = 0.0f, ay = 0.0f, az = 0.0f;
            std::uint32_t chaseId = victimId;
            if (haveVictim) {
                ax = wrap_delta_f(tr.pos.x, victimPos.x, kWorldExtent);
                ay = wrap_delta_f(tr.pos.y, victimPos.y, kWorldExtent);
                az = wrap_delta_f(tr.pos.z, victimPos.z, kWorldExtent);
                if (ax * ax + ay * ay + az * az < radius * radius) chasing = true;
            }
            if (!chasing && mob_hunts_npcs(id, tick)) {
                // Свой радиус моба: с обзором уже kHuntRadius он ел бы жителя, не видя игрока ближе
                const float preyRadius = radius < kHuntRadius ? radius : kHuntRadius;
                if (!preyBinsBuilt) {
                    fill_npc_bins_8m(reg, layer, preyBins8m);
                    preyBinsBuilt = true;
                }
                const Prey pr = nearest_prey(reg, pool, layer, tr.pos,
                                             preyRadius, &preyBins8m);
                if (pr.e != entt::null) {
                    ax = wrap_delta_f(tr.pos.x, pr.pos.x, kWorldExtent);
                    ay = wrap_delta_f(tr.pos.y, pr.pos.y, kWorldExtent);
                    az = wrap_delta_f(tr.pos.z, pr.pos.z, kWorldExtent);
                    chaseId = static_cast<std::uint32_t>(entt::to_integral(pr.e));
                    chasing = true;
                }
            }
            if (chasing) {
                const float len = std::sqrt(ax * ax + ay * ay);
                if (len > 0.05f) {
                    const PursuitOffset off =
                        pursuit_offset(beh, id, chaseId, ax / len, ay / len);
                    float tx = ax + off.x;
                    float ty = ay + off.y;
                    float tl = std::sqrt(tx * tx + ty * ty);
                    // Standing exactly on the slot must not divide by zero, and
                    // must not stop the chase either: fall back to the direct line.
                    if (tl < 0.05f) { tx = ax; ty = ay; tl = len; }
                    float sp = static_cast<float>(md.speedMmps) * 0.001f;  // мм/с → м/с
                    if (wall_query_needed(md.aiFlags, beh)) {
                        const bool wall = body_wall_adjacent(grid, tr.pos);
                        const MoveMult bm = behaviour_move_mult(beh, wall);
                        sp *= bm.claimed ? bm.mult
                                         : wall_bias_speed(md.aiFlags, wall);
                    }
                    const game::BurstPhase bp = game::burst_phase(beh, id, tick, len);
                    sp *= game::burst_speed_mult(bp);
                    sp *= game::behaviour_hurt_move_mult(beh, mr->hp, mr->maxHp);
                    Target chase;
                    if (!steer_pursue(reg, e, &zones, gf, ground, tr.pos,
                                      vec3{ax, ay, az}, vec3{tx, ty, 0.0f}, sp,
                                      SteerRank::Chase, chase)) {
                        chasing = false;
                    } else {
                        steer_claim(reg, e, tick, SteerRank::Chase, chase);
                    }
                }
                if (chasing) {
                    ++out.chasing;
                    continue;  // no repath, no flow read — it has a target
                }
            }
        }

        int cx, cy, cz;
        agent_cell(tr.pos, cx, cy, cz);

        if (wt.cooldown > 0) --wt.cooldown;

        const auto stop = [&] {
            steer_claim(reg, e, tick, SteerRank::Walk, target_hold());
        };

        const RoomId myZone = zone_of_body(zones, cx, cy, cz);
        if (myZone == kNoRoom) {
            ++out.offnav;
            stop();
            continue;
        }

        const bool arrived = (wt.zone != kNoRoom && myZone == wt.zone);
        if (arrived) ++out.arrived;
        if (wt.zone == kNoRoom || arrived) {
            if (wt.pack == 0 && wt.cooldown == 0) {
                wt.zone = pick_leg_zone(zones, myZone, id, tick, mr != nullptr);
                wt.cooldown = kRepathCooldown;
                if (wt.zone == kNoRoom) ++out.unreachable;
                else ++out.repicked;
            }
            stop();
            continue;
        }

        const AABB* box = reg.try_get<AABB>(e);
        const SteerStep st = steer_to_zone(
            zones, gf, ground, tr.pos,
            box != nullptr ? box->half : vec3{0.4f, 0.4f, 0.4f}, cx, cy, cz,
            myZone, wt.zone, steer_climbs(reg, e));
        if (st.fail == SteerFail::Edge) {
            ++out.edge;
            if (wt.pack == 0) wt.zone = kNoRoom;
            wt.cooldown = kRepathCooldown;
            stop();
            continue;
        }
        if (st.fail == SteerFail::NoRoute || st.fail == SteerFail::StepUp ||
            steer_stalled(reg, e, wt.zone)) {
            if (st.fail == SteerFail::NoRoute) ++out.unreachable;
            else ++out.stepup;
            if (wt.pack == 0) wt.zone = kNoRoom;
            wt.cooldown = kRepathCooldown;
            stop();
            continue;
        }
        if (wt.pack == 0) {
            const std::uint16_t zd = zones.dist.at(
                static_cast<std::uint32_t>(myZone) - 1u,
                static_cast<std::uint32_t>(wt.zone) - 1u);
            if (zd != kZoneUnreachable) {
                out.zoneDistSum += zd;
                ++out.zoneDistBodies;
            }
        }

        if (st.fail == SteerFail::NoBearing) {
            stop();
            continue;
        }

        float speed = kWalkSpeedMps;
        if (mr != nullptr) {
            // Скорость строки — м/с в фиксированной точке (мм/с), таблица в СИ.
            speed = static_cast<float>(kMobTable[mr->kind].speedMmps) * 0.001f;
        }

        ++out.walking;
        // Заявка — только после найденного шага: неисполнимая цель отняла бы тело у того, кто его проведёт
        steer_claim(reg, e, tick, SteerRank::Walk,
                    target_zone(wt.zone, speed));
    }
    return out;
}

} // namespace giga::game
