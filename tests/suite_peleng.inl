#include <cstdint>

#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/ai.h"
#include "game/embody.h"
#include "game/guide.h"
#include "game/npc_pool.h"
#include "game/zone_nav.h"
#include "world/clearance.h"
#include "world/field.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/world.h"

namespace peleng_test {

using namespace giga;
using namespace giga::game;

constexpr int kY = 20, kZ = 10;
constexpr RoomId kWide = 1, kMid = 2, kFar = 3, kIsland = 4;

void arm_row(ZoneNav& zn, int y = kY, int z = kZ) {
    zn = ZoneNav{};
    World air;
    nav_lattice(air.grid(), GravityRegime::Zero, zn.stand);
    zn.part.zones = 4u;
    zn.part.at.assign(kMacroCells, kNoRoom);
    for (int x = 18; x <= 20; ++x) zn.part.at[macro_index(x, y, z)] = kWide;
    zn.part.at[macro_index(21, y, z)] = kMid;
    zn.part.at[macro_index(22, y, z)] = kFar;
    zn.part.at[macro_index(40, 40, z)] = kIsland;
    zn.part.cells = 6u;
    bake_zone_graph(zn.part, zn.stand, zn.graph);
    bake_zone_dist(zn.graph, zn.dist, /*threads=*/0);
    bake_zone_flow(zn.part, zn.graph, zn.stand, zn.flow);
}

vec3 centre(int x, int y = kY, int z = kZ) {
    return vec3{(static_cast<float>(x) + 0.5f) * kCellSize,
                (static_cast<float>(y) + 0.5f) * kCellSize,
                (static_cast<float>(z) + 0.5f) * kCellSize};
}

Entity resident(Registry& reg, NpcPool& pool, const vec3& pos) {
    const NpcId id = pool.spawn();
    const Entity e = reg.create();
    reg.emplace<Transform>(e, Transform{pos, 0u});
    reg.emplace<Velocity>(e);
    reg.emplace<AABB>(e, AABB{vec3{0.4f, 0.4f, 0.9f}});
    reg.emplace<NpcRef>(e, NpcRef{id, pool.generation(id)});
    return e;
}

void door_lets_the_zone_decide() {
    ZoneNav zn;
    arm_row(zn);
    CHECK(zn.built());
    Registry reg;
    NpcPool pool;
    pool.init();
    const vec3 at = centre(18);
    const Entity e = resident(reg, pool, at);
    const GravityFrame gf = steer_frame_of(nullptr);
    const SteerGround flat{};
    Target t;

    // ЦЕЛЬ В ДРУГОЙ ЗОНЕ — нав в её зону, а не пеленг на неё.
    const vec3 toFar = centre(22) - at;
    CHECK(steer_pursue(reg, e, &zn, gf, flat, at, toFar, toFar, kWalkSpeedMps,
                       SteerRank::Chase, t));
    CHECK(t.kind == TargetKind::Zone && t.zone == kFar);
    CHECK(t.speed == kWalkSpeedMps);
    // Контроль той же сцены без нава: тот же вызов — пеленг. Без этой строки
    // «Zone» выше могло бы быть ответом на что угодно, кроме зоны цели.
    CHECK(steer_pursue(reg, e, nullptr, gf, flat, at, toFar, toFar,
                       kWalkSpeedMps, SteerRank::Chase, t));
    CHECK(t.kind == TargetKind::Dir && t.dir.x > 0.0f);

    // ЦЕЛЬ В МОЕЙ ЗОНЕ — пеленг, и ведёт он по `bearing`, а не по `toTarget`
    // (слот вокруг жертвы ≠ сама жертва).
    const vec3 toNear = centre(20) - at;
    const vec3 slot{toNear.x, 3.0f, 0.0f};
    CHECK(steer_pursue(reg, e, &zn, gf, flat, at, toNear, slot, kWalkSpeedMps,
                       SteerRank::Chase, t));
    CHECK(t.kind == TargetKind::Dir && t.dir.y == 3.0f);

    const vec3 close{0.9f * kProgressMetres, 0.0f, 0.0f};
    CHECK(steer_pursue(reg, e, &zn, gf, flat, at, close, close, kWalkSpeedMps,
                       SteerRank::Chase, t));
    CHECK(t.kind == TargetKind::Hold);
    const vec3 past{1.1f * kProgressMetres, 0.0f, 0.0f};
    CHECK(steer_pursue(reg, e, &zn, gf, flat, at, past, past, kWalkSpeedMps,
                       SteerRank::Chase, t));
    CHECK(t.kind == TargetKind::Dir);

    // ЗОНА ЦЕЛИ ОТРЕЗАНА ОТ НАВА — заявки нет: заявляется только исполнимое.
    const vec3 toIsland = centre(40, 40) - at;
    CHECK(!steer_pursue(reg, e, &zn, gf, flat, at, toIsland, toIsland,
                        kWalkSpeedMps, SteerRank::Chase, t));
}

void door_honours_the_quit() {
    ZoneNav zn;
    arm_row(zn);
    Registry reg;
    NpcPool pool;
    pool.init();
    const vec3 at = centre(18);
    const Entity e = resident(reg, pool, at);
    const GravityFrame gf = steer_frame_of(nullptr);
    const vec3 toFar = centre(22) - at;
    Target t;
    SteerProgress quit;
    quit.quitZone = kWide;
    quit.quitRanks = steer_rank_bit(SteerRank::Chase);
    reg.emplace<SteerProgress>(e, quit);
    // Брошена погоня — и только она: слух той же сцены заявим.
    CHECK(!steer_pursue(reg, e, &zn, gf, SteerGround{}, at, toFar, toFar,
                        kWalkSpeedMps, SteerRank::Chase, t));
    CHECK(steer_pursue(reg, e, &zn, gf, SteerGround{}, at, toFar, toFar,
                       kWalkSpeedMps, SteerRank::Noise, t));
    // ...и только в той зоне, где тело упёрлось.
    const vec3 mid = centre(21);
    CHECK(steer_pursue(reg, e, &zn, gf, SteerGround{}, mid, centre(22) - mid,
                       centre(22) - mid, kWalkSpeedMps, SteerRank::Chase, t));
}

// Сколько тиков пеленг ранга Chase стоит, пока дозор не бросит цель.
std::uint64_t ticks_to_quit(Registry& reg, Entity e, const ZoneNav& zn) {
    for (std::uint64_t t = 1; t < 2000; ++t) {
        steer_claim(reg, e, t, SteerRank::Chase,
                    target_dir(vec3{1.0f, 0.0f, 0.0f}, kWalkSpeedMps));
        const GuideTick g = guide_step(reg, zn, 0u, t, nullptr, nullptr);
        if (steer_quit(reg, e, SteerRank::Chase, kWide)) {
            CHECK(g.stalledByRank[static_cast<std::size_t>(SteerRank::Chase)] == 1u);
            return t - 1; // отсчёт начат на тике 1
        }
    }
    return 0;
}

void watch_quits_and_zone_lifts() {
    ZoneNav zn;
    arm_row(zn);
    Registry reg;
    NpcPool pool;
    pool.init();
    const Entity e = resident(reg, pool, centre(18));
    // Окно пеленга — то же, что у зоны: мера хода шагом заявки дважды.
    const float win = 2.0f * kProgressMetres / kWalkSpeedMps *
                      static_cast<float>(kSimHz);
    const std::uint64_t w = ticks_to_quit(reg, e, zn);
    CHECK(w == static_cast<std::uint64_t>(win) + 1u);
    CHECK(reg.get<SteerProgress>(e).quitZone == kWide);
    // Шаг заявки дозор не путает с отказом: Hold и прогулка к зоне меняют ключ,
    // отказ остаётся.
    std::uint64_t t = w + 2u;
    steer_claim(reg, e, t, SteerRank::Walk, target_hold());
    (void)guide_step(reg, zn, 0u, t, nullptr, nullptr);
    ++t;
    steer_claim(reg, e, t, SteerRank::Walk, target_zone(kFar, kWalkSpeedMps));
    (void)guide_step(reg, zn, 0u, t, nullptr, nullptr);
    CHECK(steer_quit(reg, e, SteerRank::Chase, kWide));
    CHECK(!steer_quit(reg, e, SteerRank::Noise, kWide));
    // Смена зоны отказ снимает...
    reg.get<Transform>(e).pos = centre(21);
    ++t;
    steer_claim(reg, e, t, SteerRank::Walk, target_zone(kFar, kWalkSpeedMps));
    (void)guide_step(reg, zn, 0u, t, nullptr, nullptr);
    CHECK(reg.get<SteerProgress>(e).quitRanks == 0u);
    // ...и возврат в ту же зону его не воскрешает.
    reg.get<Transform>(e).pos = centre(18);
    CHECK(!steer_quit(reg, e, SteerRank::Chase, kWide));
}

void flee_takes_the_exit_away() {
    ZoneNav zn;
    arm_row(zn);
    Registry reg;
    NpcPool pool;
    pool.init();
    const vec3 mid = centre(21);
    const Entity e = resident(reg, pool, mid);
    const GravityFrame gf = steer_frame_of(nullptr);
    const SteerGround flat{};
    CHECK(steer_exit_toward(reg, e, zn, gf, flat, mid, kMid,
                            vec3{1.0f, 0.0f, 0.0f}) == kFar);
    CHECK(steer_exit_toward(reg, e, zn, gf, flat, mid, kMid,
                            vec3{-1.0f, 0.0f, 0.0f}) == kWide);
    // Выход, на котором дозор сказал «упёрся», — мимо, даже лучший.
    SteerProgress p;
    p.zone = kFar;
    p.stalled = true;
    reg.emplace<SteerProgress>(e, p);
    CHECK(steer_exit_toward(reg, e, zn, gf, flat, mid, kMid,
                            vec3{1.0f, 0.0f, 0.0f}) == kWide);
    // Изолированной зоне выходить некуда.
    CHECK(steer_exit_toward(reg, e, zn, gf, flat, centre(40, 40), kIsland,
                            vec3{1.0f, 0.0f, 0.0f}) == kNoRoom);
}

} // namespace peleng_test

static void test_peleng_all() {
    peleng_test::door_lets_the_zone_decide();
    peleng_test::door_honours_the_quit();
    peleng_test::watch_quits_and_zone_lifts();
    peleng_test::flee_takes_the_exit_away();
}
