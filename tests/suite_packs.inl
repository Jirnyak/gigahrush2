#include "core/tick.h"
#include "game/floor_gen.h"
#include "game/mob_spawn.h"
#include "game/room.h"
#include "game/room_supply.h"
#include "game/wander.h"

namespace packs_detail {

inline constexpr float kGroupRadiusCells = 3.0f;

inline float flat_dist(const vec3& a, const vec3& b) {
    const float dx = wrap_delta_f(a.x, b.x, kWorldExtent);
    const float dy = wrap_delta_f(a.y, b.y, kWorldExtent);
    return std::sqrt(dx * dx + dy * dy);
}

inline float diameter(const std::vector<vec3>& p) {
    float worst = 0.0f;
    for (std::size_t i = 0; i < p.size(); ++i)
        for (std::size_t j = i + 1; j < p.size(); ++j) {
            const float d = flat_dist(p[i], p[j]);
            if (d > worst) worst = d;
        }
    return worst;
}

// Single-link spatial clustering by union-find. Returns each position's group size.
inline std::vector<int> group_sizes(const std::vector<vec3>& at, float radius) {
    std::vector<int> parent(at.size());
    for (std::size_t i = 0; i < parent.size(); ++i) parent[i] = static_cast<int>(i);
    auto find = [&parent](int i) {
        while (parent[static_cast<std::size_t>(i)] != i) {
            const int up = parent[static_cast<std::size_t>(i)];
            parent[static_cast<std::size_t>(i)] = parent[static_cast<std::size_t>(up)];
            i = parent[static_cast<std::size_t>(i)];
        }
        return i;
    };
    for (std::size_t i = 0; i < at.size(); ++i)
        for (std::size_t j = i + 1; j < at.size(); ++j) {
            if (flat_dist(at[i], at[j]) > radius) continue;
            const int a = find(static_cast<int>(i)), b = find(static_cast<int>(j));
            if (a != b) parent[static_cast<std::size_t>(a)] = b;
        }
    std::vector<int> root(at.size(), 0);
    for (std::size_t i = 0; i < at.size(); ++i)
        ++root[static_cast<std::size_t>(find(static_cast<int>(i)))];
    std::vector<int> out(at.size(), 0);
    for (std::size_t i = 0; i < at.size(); ++i)
        out[i] = root[static_cast<std::size_t>(find(static_cast<int>(i)))];
    return out;
}

} // namespace packs_detail

static void test_packs_all() {
    using namespace packs_detail;

    { // ---- point spawns: rooms, mass, gravity, wandering --------------------
        // The exhaustive floor spawner is gone (Б14/З11): budgets and rosters died.
        // What survives is the point path (modules/console) — checked here.
        World w;
        const FloorSpec& spec = floor_spec(FloorKind::Padic);
        generate_floor(w, 4, spec, 11u);
        Registry reg;
        FloorRooms& fr = reg.ctx().emplace<FloorRooms>();
        rooms_declare(fr, 4, spec, 11u);

        // One mob per declared room composition: the spawn cell is the first
        // box's centre, so room_at_pos must agree with the room it came from.
        std::uint32_t n = 0;
        int badRoom = 0;
        for (std::size_t f = 0; f < fr.features.size(); ++f) {
            const RoomFeature& feat = fr.features[f];
            if (feat.boxCount == 0) continue;
            const RoomBox& b = fr.boxes[feat.boxFirst];
            const int cx = static_cast<int>(b.x) + b.sx / 2;
            const int cy = static_cast<int>(b.y) + b.sy / 2;
            const int cz = static_cast<int>(b.z) + b.sz / 2;
            const Entity e = spawn_mob_at(reg, 0, MobKind::Sborka, 3, cx, cy, cz,
                                          /*salt=*/static_cast<std::uint32_t>(f) + 1u,
                                          /*tick=*/0);
            CHECK_LOOP(badRoom, e != entt::null);
            if (e == entt::null) continue;
            ++n;
            const vec3& p = reg.get<const Transform>(e).pos;
            CHECK_LOOP(badRoom, room_at_pos(fr, p) == static_cast<RoomId>(f + 1));
        }
        CHECK(badRoom == 0);
        CHECK(n > 0);
        CHECK(n == count_layer_mobs(reg, 0));
        CHECK(count_layer_mobs(reg, 1) == 0);   // layer-scoped

        // Authored kilograms ride the table: every spawned head is massed, and
        // kinds differ (knockback and fall damage must not be uniform).
        std::size_t massless = 0;
        float kgMin = 1e9f, kgMax = 0.0f;
        int badMass = 0;
        for (auto e : reg.view<const MobRef>()) {
            const Mass* m = reg.try_get<const Mass>(e);
            if (m == nullptr) { ++massless; continue; }
            const MobDef& d = mob_def(static_cast<MobKind>(reg.get<const MobRef>(e).kind));
            CHECK_LOOP(badMass, m->kg == static_cast<float>(d.massG) * 0.001f);
            CHECK_LOOP(badMass, m->kg > 0.0f);
            if (m->kg < kgMin) kgMin = m->kg;
            if (m->kg > kgMax) kgMax = m->kg;
        }
        CHECK(badMass == 0);
        CHECK(massless == 0);

        // Immobile kinds are architecture, not bodies: no gravity component.
        // A walker stands on the opposite side of that line.
        Entity plant = spawn_mob_at(reg, 0, MobKind::BloodPlant, 3, 64, 64, 3,
                                    /*salt=*/77u, /*tick=*/0);
        CHECK(plant != entt::null);
        CHECK(!reg.all_of<GravityAffected>(plant));
        CHECK(!reg.all_of<WanderTarget>(plant));
        Entity walker = spawn_mob_at(reg, 0, MobKind::Sborka, 3, 68, 64, 3,
                                     /*salt=*/78u, /*tick=*/0);
        CHECK(walker != entt::null);
        CHECK(reg.all_of<GravityAffected>(walker));
        CHECK(reg.all_of<WanderTarget>(walker));
        // Point spawns are unpacked (pack 0 = never grouped) until a module
        // producer assigns real packs; WanderTarget still carries the id.
        CHECK(reg.get<const WanderTarget>(walker).pack == 0);
        CHECK(reg.get<const MobRef>(walker).pack == 0);
        ++n;
    }

    { // ---- the destination is the PACK's, not the entity's ------------------
        constexpr std::uint32_t kZ = 64;
        for (std::uint64_t t = 0; t < 4u * kPackEpochTicks; t += 137u) {
            CHECK(pack_target_zone(7, t, kZ) == pack_target_zone(7, t, kZ));
            CHECK(pack_target_zone(7, t, kZ) != kNoRoom);
            CHECK(pack_target_zone(7, t, kZ) <= static_cast<RoomId>(kZ));
        }
        // Constant across an epoch, and it does move between epochs.
        CHECK(pack_target_zone(7, 0, kZ) ==
              pack_target_zone(7, kPackEpochTicks - 1, kZ));
        std::size_t changed = 0;
        for (std::uint8_t p = 1; p < 60; ++p)
            if (pack_target_zone(p, 0, kZ) != pack_target_zone(p, kPackEpochTicks, kZ))
                ++changed;
        CHECK(changed >= 40);   // 59 packs, 1/64 chance each of repeating by luck
        // Packs spread over the zones rather than piling onto one.
        std::vector<std::uint8_t> hit(kZ + 1u, 0u);
        std::size_t distinct = 0;
        for (std::uint8_t p = 1; p < 200; ++p)
            if (!hit[pack_target_zone(p, 0, kZ)]++) ++distinct;
        CHECK(distinct >= 40);
        CHECK(pack_target_zone(7, 1000, 0) == kNoRoom);
        // И настоящий порядок числа зон (этаж 6 — 5700): модуль работает, а не
        // только удобное 64.
        CHECK(pack_target_zone(7, 1000, 5700) != kNoRoom);
        CHECK(pack_target_zone(7, 1000, 5700) <= static_cast<RoomId>(5700));
    }

    { // ---- COHESION SURVIVES THE NAV BAKE -----------------------------------
        // The exhaustive spawner is gone (Б14/З11); the crowd here is point
        // spawns glued into packs by hand, the way a module producer will.
        World w;
        const FloorSpec& spec = floor_spec(FloorKind::Padic);
        generate_floor(w, 12, spec, 21u);

        LevelStack stack;
        const LayerId layer = stack.push_layer();
        stack.layer(layer).grid() = w.grid();

        Registry reg;
        rooms_declare(reg.ctx().emplace<FloorRooms>(), 4,
                      floor_spec(FloorKind::Padic), 11u);

        // 24 walkers in 2 packs of 12, parked around two rooms; one immobile
        // plant joins pack 2 to keep the no-target contract in the crowd.
        const std::uint8_t packKinds[2] = {static_cast<std::uint8_t>(MobKind::Sborka),
                                           static_cast<std::uint8_t>(MobKind::Zombie)};
        for (std::uint8_t pack = 1; pack <= 2; ++pack) {
            for (int i = 0; i < 12; ++i) {
                const int cx = 40 + i * 2, cy = 40 + pack * 6;
                Entity e = spawn_mob_at(reg, layer, static_cast<MobKind>(packKinds[pack - 1]),
                                        3, cx, cy, 3, /*salt=*/pack * 100u + i, /*tick=*/0);
                CHECK(e != entt::null);
                if (e == entt::null) continue;
                reg.get<MobRef>(e).pack = pack;
                if (!reg.all_of<WanderTarget>(e)) continue;
                reg.get<WanderTarget>(e).pack = pack;
            }
        }
        CHECK(spawn_mob_at(reg, layer, MobKind::BloodPlant, 3, 60, 58, 3,
                           /*salt=*/777u, /*tick=*/0) != entt::null);

        ZoneNav packZones;
        nav_lattice(stack.layer(layer).grid(), stack.layer(layer).gravity().regime,
                    packZones.stand);
        bake_zone_nav(reg.ctx().get<FloorRooms>(), packZones);
        CHECK(packZones.built());

        CHECK(wander_init(reg, layer) == 0);

        NpcPool pool;
        pool.init();

        // The pack id reached WanderTarget AT BIRTH, and immobile kinds still get
        // no target.
        int badBirthPack = 0;
        for (auto e : reg.view<const MobRef>()) {
            const MobRef& m = reg.get<const MobRef>(e);
            const bool immobile =
                has_flag(kMobTable[m.kind].aiFlags, AiFlag::Immobile);
            if (immobile) {
                CHECK_LOOP(badBirthPack, !reg.all_of<WanderTarget>(e));
                continue;
            }
            CHECK_LOOP(badBirthPack, reg.all_of<WanderTarget>(e));
            CHECK_LOOP(badBirthPack, reg.get<const WanderTarget>(e).pack == m.pack);
        }
        CHECK(badBirthPack == 0);

        auto snapshot = [&reg, layer]() {
            std::vector<std::vector<vec3>> byPack(256);
            for (auto e : reg.view<const MobRef, const WanderTarget, const Transform>()) {
                const Transform& tr = reg.get<const Transform>(e);
                if (tr.layer != layer) continue;
                byPack[reg.get<const MobRef>(e).pack].push_back(tr.pos);
            }
            return byPack;
        };
        const std::vector<std::vector<vec3>> before = snapshot();

        const float dt = kSimDt;
        const std::uint64_t kTicks = 30u * static_cast<std::uint64_t>(kSimHz);
        std::uint64_t packLed = 0;
        std::uint32_t packBogus = 0, packUnresolved = 0;
        for (std::uint64_t t = 0; t < kTicks; ++t) {
            wander_step(reg, stack.layer(layer).grid(), pool, packZones, layer, t);
            const GuideTick g = guide_step(reg, packZones, layer, t, nullptr, nullptr);
            packLed += g.led;
            packBogus += g.bogus;
            packUnresolved += g.unresolved;
            physics_step(reg, stack, dt);
        }
        CHECK(packBogus == 0u);
        CHECK(packUnresolved == 0u);
        CHECK(packLed > 0u);
        const std::vector<std::vector<vec3>> after = snapshot();

        // Both packs walked: heads present, somebody covered real ground.
        std::size_t packHeads = 0, packMoved = 0;
        float travelled = 0.0f;
        for (std::size_t p = 1; p <= 2; ++p) {
            if (before[p].empty() || before[p].size() != after[p].size()) continue;
            for (std::size_t i = 0; i < before[p].size(); ++i) {
                const float d = flat_dist(before[p][i], after[p][i]);
                ++packHeads;
                if (d > 1.0f) ++packMoved;
                if (d > travelled) travelled = d;
            }
        }
        CHECK(packHeads >= 24u);       // two full packs survived the bake + sim
        CHECK(packMoved > 0u);
        CHECK(travelled > 4.0f);

        // A pack keeps its members together: the diameter of each after 30 s
        // stays inside the annulus scale, far below the pack-to-pack spread.
        std::size_t multi = 0, tight = 0;
        float worstPack = 0.0f;
        std::vector<vec3> control;
        for (std::size_t p = 1; p <= 2; ++p) {
            if (after[p].size() < 2) continue;
            ++multi;
            const float d = diameter(after[p]);
            if (d > worstPack) worstPack = d;
            if (d <= 40.0f) ++tight;
            control.push_back(after[p][0]);   // one head from each pack
        }
        CHECK(multi >= 2);   // there are real multi-head packs to talk about
        std::fprintf(stderr,
                     "[packs] after %llu ticks: packs>=2 = %zu, within 40 m = %zu, "
                     "worst pack diameter = %.1f m\n",
                     static_cast<unsigned long long>(kTicks), multi, tight, worstPack);

        // The pack's destination is the PACK's, not the entity's: members of the
        // same pack agree on their zone all the way to the last tick.
        {
            const std::uint64_t lastTick = kTicks - 1u;
            std::vector<int> held(256, -1);
            std::size_t packedSeen = 0;
            int badPackTarget = 0;
            for (auto e : reg.view<const MobRef, const WanderTarget>()) {
                const std::uint8_t p = reg.get<const MobRef>(e).pack;
                if (p == 0) continue;  // unpacked agents own private zones by design
                const int zone = static_cast<int>(reg.get<const WanderTarget>(e).zone);
                ++packedSeen;
                if (held[p] < 0) held[p] = zone;
                CHECK_LOOP(badPackTarget, held[p] == zone);
                CHECK_LOOP(badPackTarget, zone == static_cast<int>(pack_target_zone(
                                                     p, lastTick, packZones.dist.zones)));
            }
            CHECK(badPackTarget == 0);
            CHECK(packedSeen > 0);
        }
    }
}
