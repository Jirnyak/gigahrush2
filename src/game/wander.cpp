#include "core/rng.h"
#include "game/wander.h"

#include <cmath>
#include <vector>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/ai.h"
#include "game/brains/beast_brain.h"
#include "game/brains/brain_registry.h"
#include "game/embody.h"
#include "game/guide.h"
#include "game/mob_table.h"
#include "game/mob_spawn.h"
#include "game/perceive.h"
#include "world/gravity.h"
#include "world/types.h"

namespace giga::game {

namespace {


// Visits to wait before choosing a new destination after arriving or failing.
// Staggered visits, not ticks: with kWanderPeriod = 8 at 120 Hz this is ~1.1 s.
constexpr std::uint8_t kRepathCooldown = 16;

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
        if (const MobRef* m = reg.try_get<const MobRef>(e)) {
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

struct WanderDriverCtx {
    const Registry* reg = nullptr;
    const ZoneNav* zones = nullptr;
    GravityFrame gf{};
    SteerGround ground{};
};

bool wander_steer_pursue(void* raw, Entity self, const vec3& pos,
                         const vec3& toTarget, const vec3& bearing,
                         float speed, SteerRank rank, Target& out) {
    const auto* c = static_cast<const WanderDriverCtx*>(raw);
    return steer_pursue(*c->reg, self, c->zones, c->gf, c->ground, pos,
                        toTarget, bearing, speed, rank, out);
}

bool wander_steer_quit(void* raw, Entity self, SteerRank rank, RoomId here) {
    const auto* c = static_cast<const WanderDriverCtx*>(raw);
    return steer_quit(*c->reg, self, rank, here);
}

bool wander_steer_stalled(void* raw, Entity self, RoomId target) {
    const auto* c = static_cast<const WanderDriverCtx*>(raw);
    return steer_stalled(*c->reg, self, target);
}

const BrainModuleDesc* resolve_beast_brain() {
    static const bool registered = [] {
        register_beast_brain();
        return true;
    }();
    (void)registered;
    return brain_find("beast");
}

} // namespace

WanderTick wander_step(Registry& reg, const MacroGrid& grid, NpcPool& pool,
                 const ZoneNav& zones, LayerId layer, std::uint64_t tick,
                 const GravityField* gravity) {
    (void)pool;
    WanderTick out;
    if (!zones.built()) return out;

    const GravityFrame gf = steer_frame_of(gravity);
    // Земля под сторожа края — та же, что возьмёт писатель ([game/guide.h]).
    const SteerGround ground = steer_ground_of(&grid, gravity);
    WanderDriverCtx driverCtx{&reg, &zones, gf, ground};
    const BrainWorldView worldView{
        gf, ground, &zones, &grid, layer, tick, 0.0, 0.0f, &driverCtx,
        &wander_steer_pursue, &wander_steer_quit, nullptr, &wander_steer_stalled};
    const BrainModuleDesc* beastMod = resolve_beast_brain();

    const std::uint32_t phase = static_cast<std::uint32_t>(tick % kWanderPeriod);

    steer_pool_warm(reg);
    // СКОРОСТИ В ВИДЕ БОЛЬШЕ НЕТ: прогулка заявляет цель, а пишет
    // `guide_step`. Вид сузился до того, что проход читает и правит сам.
    auto view = reg.view<const Transform, WanderTarget>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;

        const MobRef* mr = reg.try_get<const MobRef>(e);

        if (steer_claimed_by_stronger(reg, e, SteerRank::Walk, tick)) continue;

        // Отсекает решатель, а не компонент: take_pult оставляет телу его WanderTarget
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

        const AABB* box = reg.try_get<const AABB>(e);
        const vec3 half = box != nullptr ? box->half : vec3{0.4f, 0.4f, 0.4f};

        if (mr != nullptr && beastMod != nullptr && beastMod->decide != nullptr) {
            BrainBodyView body;
            body.pos = tr.pos;
            body.half = half;
            body.myZone = myZone;
            body.wanderZone = wt.zone;
            body.wanderPack = wt.pack;
            body.climbs = steer_climbs(reg, e);
            body.moveSpeed =
                static_cast<float>(kMobTable[mr->kind].speedMmps) * 0.001f;
            if (const Senses* sen = reg.try_get<const Senses>(e);
                sen != nullptr && sen->foe != entt::null && reg.valid(sen->foe) &&
                !reg.any_of<Dead, Corpse>(sen->foe)) {
                if (const Transform* ft = reg.try_get<const Transform>(sen->foe);
                    ft != nullptr && ft->layer == layer) {
                    body.foePos = ft->pos;
                    body.foeDist = sen->foeDist;
                    body.hasFoe = true;
                }
            }
            BrainWordState localState{};
            localState.words[1] = static_cast<std::uint32_t>(wt.zone);
            BrainRequest req;
            beastMod->decide(worldView, body, e, localState, req);

            if (req.edgeFail) {
                ++out.edge;
                if (req.dropZone) wt.zone = kNoRoom;
                wt.cooldown = kRepathCooldown;
                stop();
                continue;
            }
            if (req.routeFail || req.stepUpFail) {
                if (req.routeFail) ++out.unreachable;
                else ++out.stepup;
                if (req.dropZone) wt.zone = kNoRoom;
                wt.cooldown = kRepathCooldown;
                stop();
                continue;
            }
            if (wt.pack == 0 && req.steerRank == SteerRank::Walk) {
                const std::uint16_t zd = zones.dist.at(
                    static_cast<std::uint32_t>(myZone) - 1u,
                    static_cast<std::uint32_t>(wt.zone) - 1u);
                if (zd != kZoneUnreachable) {
                    out.zoneDistSum += zd;
                    ++out.zoneDistBodies;
                }
            }
            if (req.noBearing) {
                stop();
                continue;
            }
            if (req.hasSteer) {
                ++out.walking;
                steer_claim(reg, e, tick, req.steerRank, req.steerTarget);
            }
            continue;
        }

        const SteerStep st = steer_to_zone(
            zones, gf, ground, tr.pos, half, cx, cy, cz,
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

        ++out.walking;
        // Заявка — только после найденного шага: неисполнимая цель отняла бы тело у того, кто его проведёт
        steer_claim(reg, e, tick, SteerRank::Walk,
                    target_zone(wt.zone, kWalkSpeedMps));
    }
    return out;
}

} // namespace giga::game
