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

    { // ---- placement is per-room, and the population is untouched ----------
        // Floor 4, Derelict, seed 77 — the same floor test_mob_spawn already pins,
        // so these numbers sit beside ones that are already asserted elsewhere.
        World w;
        const FloorSpec& spec = floor_spec(FloorKind::Padic);
        generate_floor(w, 4, spec, 11u);
        const std::uint8_t danger = danger_for_hostility(spec.hostility);
        Registry reg;
        FloorRooms& fr = reg.ctx().emplace<FloorRooms>();
        rooms_declare(fr, 4, spec, 11u);
        const std::uint32_t n =
            spawn_floor_mobs(reg, w, 4, danger, /*layer=*/0, /*seed=*/77u,
                             /*tick=*/0, /*cap=*/0);

        CHECK(n == 152);
        CHECK(n == static_cast<std::uint32_t>(mob_count_for_floor(4, danger)));
        CHECK(count_layer_mobs(reg, 0) == n);

        std::vector<vec3> at;
        std::vector<std::uint8_t> kindOf, packOf;
        std::vector<std::uint8_t> roomTaken(fr.size() + 1, 0u);
        std::size_t occupied = 0;
        int badMobSpawn = 0;
        for (auto e : reg.view<const MobRef, const Transform>()) {
            const MobRef& m = reg.get<const MobRef>(e);
            const vec3& p = reg.get<const Transform>(e).pos;
            at.push_back(p);
            kindOf.push_back(m.kind);
            packOf.push_back(m.pack);
            const RoomId room = room_at_pos(fr, p);
            CHECK_LOOP(badMobSpawn, room != kNoRoom);
            if (!roomTaken[room]++) ++occupied;
            // Every head belongs to a pack; 0 is reserved for "never grouped".
            CHECK_LOOP(badMobSpawn, m.pack != 0);
        }
        CHECK(badMobSpawn == 0);
        CHECK(at.size() == n);

        std::size_t massless = 0;
        float kgMin = 1e9f, kgMax = 0.0f;
        int badMass = 0;
        for (auto e : reg.view<const MobRef>()) {
            const Mass* m = reg.try_get<const Mass>(e);
            if (m == nullptr) { ++massless; continue; }
            const MobDef& d = mob_def(static_cast<MobKind>(reg.get<const MobRef>(e).kind));
            CHECK_LOOP(badMass, m->kg == static_cast<float>(d.massG) * 0.001f);
            CHECK_LOOP(badMass, m->kg > 0.0f);   // a massless body drops out of E = mv^2/2 silently
            if (m->kg < kgMin) kgMin = m->kg;
            if (m->kg > kgMax) kgMax = m->kg;
        }
        CHECK(badMass == 0);
        std::fprintf(stderr, "[packs] mass: massless=%zu kg_min=%.1f kg_max=%.1f\n",
                     massless, static_cast<double>(kgMin), static_cast<double>(kgMax));
        CHECK(massless == 0);
        // The spread is the point: if every head weighed the same, knockback and
        // fall damage would be uniform and the column would be decorative.
        CHECK(kgMax > kgMin);

        std::fprintf(stderr,
                     "[packs] floor 4 derelict: heads=%u rooms=%zu occupied=%zu\n",
                     n, fr.size(), occupied);
        CHECK(occupied > 0);
        CHECK(occupied < fr.size() / 4); // паки — соль, не сплошная заливка

        // One kind per pack. This is the room contract — a room's roster is rolled
        // once — and it is what makes a group read as a swarm rather than a queue.
        int badPackKind = 0;
        for (std::size_t i = 0; i < at.size(); ++i)
            for (std::size_t j = i + 1; j < at.size(); ++j)
                if (packOf[i] == packOf[j]) CHECK_LOOP(badPackKind, kindOf[i] == kindOf[j]);
        CHECK(badPackKind == 0);

        const std::vector<int> sizes = group_sizes(at, kGroupRadiusCells * kCellSize);
        std::size_t crowdHeads = 0, crowdGrouped = 0, crowdKindsChecked = 0;
        std::size_t lonerHeads = 0, lonerGrouped = 0;
        int badCrowdKind = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k) {
            const MobPackMode mode = static_cast<MobPackMode>(kMobTable[k].packMode);
            std::size_t heads = 0, grouped = 0;
            for (std::size_t i = 0; i < at.size(); ++i) {
                if (kindOf[i] != k) continue;
                ++heads;
                if (sizes[i] >= 2) ++grouped;
            }
            if (heads == 0) continue;
            if (mode == MobPackMode::Crowd) {
                crowdHeads += heads;
                crowdGrouped += grouped;
                std::fprintf(stderr, "[packs]   crowd %-22s heads=%2zu grouped=%2zu\n",
                             mob_name(static_cast<MobKind>(k)), heads, grouped);
                if (heads >= 20) {
                    ++crowdKindsChecked;
                    CHECK_LOOP(badCrowdKind, grouped * 100 >= heads * 80);
                }
            }
            if (mode == MobPackMode::Loner) {
                lonerHeads += heads;
                lonerGrouped += grouped;
                if (heads >= 8)
                    std::fprintf(stderr,
                                 "[packs]   loner %-22s heads=%2zu grouped=%2zu\n",
                                 mob_name(static_cast<MobKind>(k)), heads, grouped);
            }
        }
        CHECK(badCrowdKind == 0);
        std::fprintf(stderr,
                     "[packs] crowd heads=%zu grouped=%zu | loner heads=%zu "
                     "grouped=%zu\n",
                     crowdHeads, crowdGrouped, lonerHeads, lonerGrouped);
        CHECK(crowdHeads >= 100);                        // not a vacuous aggregate
        CHECK(crowdGrouped * 100 >= crowdHeads * 80);    // the brief's 80%
        CHECK(crowdKindsChecked >= 1);
        CHECK(lonerHeads >= 8);
        CHECK(lonerGrouped * 100 <= lonerHeads * 25);

        std::vector<int> perPack(256, 0);
        std::vector<int> kindPerPack(256, -1);
        for (std::size_t i = 0; i < at.size(); ++i) {
            ++perPack[packOf[i]];
            kindPerPack[packOf[i]] = kindOf[i];
        }
        std::size_t packs = 0, biggestPack = 0;
        int badPackSize = 0;
        for (std::size_t p = 1; p < 256; ++p) {
            if (perPack[p] == 0) continue;
            ++packs;
            if (static_cast<std::size_t>(perPack[p]) > biggestPack)
                biggestPack = static_cast<std::size_t>(perPack[p]);
            const MobDef& d = kMobTable[static_cast<std::size_t>(kindPerPack[p])];
            if (static_cast<MobPackMode>(d.packMode) == MobPackMode::Loner)
                CHECK_LOOP(badPackSize, perPack[p] == 1);
            else
                CHECK_LOOP(badPackSize, perPack[p] <= static_cast<int>(d.packMax));
        }
        CHECK(badPackSize == 0);
        std::fprintf(stderr, "[packs] packs=%zu biggest=%zu occupied=%zu\n", packs,
                     biggestPack, occupied);
        CHECK(packs < 255);          // no pack-id wrap on this floor
        CHECK(biggestPack >= 5);     // at least one real swarm landed
        CHECK(packs == occupied);    // one pack per room while rooms are spare

        // Determinism survives the restructure: same floor + seed, same result.
        Registry again;
        rooms_declare(again.ctx().emplace<FloorRooms>(), 4, spec, 11u);
        CHECK(spawn_floor_mobs(again, w, 4, danger, 0, 77u, /*tick=*/0,
                               0) == n);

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
        World w;
        const FloorSpec& spec = floor_spec(FloorKind::Padic);
        generate_floor(w, 12, spec, 21u);

        LevelStack stack;
        const LayerId layer = stack.push_layer();
        stack.layer(layer).grid() = w.grid();

        Registry reg;
        // Комнаты ГЕОМЕТРИИ (4, Derelict, 11u): мир w сгенерирован ею, а
        // номер 12 в спавне — только бюджет; зоны обязаны совпадать с миром.
        rooms_declare(reg.ctx().emplace<FloorRooms>(), 4,
                      floor_spec(FloorKind::Padic), 11u);
        const std::uint32_t n = spawn_floor_mobs(
            reg, w, 12, /*danger=*/5, layer, /*seed=*/31u,
            /*tick=*/0, /*cap=*/300);
        CHECK(n == 300);

        ClearanceField packOracle;
        packOracle.build(stack.layer(layer).grid());
        ZoneNav packZones;
        bake_zone_nav(reg.ctx().get<FloorRooms>(), packOracle, kBodyClearanceSub,
                      stack.layer(layer).gravity().regime, packZones);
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

        float travelled = 0.0f;
        std::size_t packHeads = 0, packMoved = 0;
        for (std::size_t p = 1; p < 256; ++p) {
            if (before[p].empty() || before[p].size() != after[p].size()) continue;
            for (std::size_t i = 0; i < before[p].size(); ++i) {
                const float d = flat_dist(before[p][i], after[p][i]);
                ++packHeads;
                if (d > 1.0f) ++packMoved;
                if (d > travelled) travelled = d;
            }
        }
        std::fprintf(stderr,
                     "[packs] ведение: %llu записей скорости, сдвинулось %zu из "
                     "%zu голов, дальше всех %.1f м\n",
                     static_cast<unsigned long long>(packLed), packMoved,
                     packHeads, static_cast<double>(travelled));
        CHECK(packHeads > 0u);
        CHECK(packMoved > 0u);
        CHECK(travelled > 4.0f);

        std::size_t multi = 0, tight = 0;
        float worstPack = 0.0f;
        std::vector<vec3> control;
        for (std::size_t p = 1; p < 256; ++p) {
            if (after[p].size() < 2) continue;
            ++multi;
            const float d = diameter(after[p]);
            if (d > worstPack) worstPack = d;
            if (d <= 40.0f) ++tight;
            control.push_back(after[p][0]);   // one head from each pack
        }
        CHECK(multi >= 5);   // there are real multi-head packs to talk about

        const float controlDiameter = diameter(control);
        std::fprintf(stderr,
                     "[packs] after %llu ticks: packs>=2 = %zu, within 40 m = %zu, "
                     "worst pack diameter = %.1f m, across-pack control = %.1f m\n",
                     static_cast<unsigned long long>(kTicks), multi, tight, worstPack,
                     controlDiameter);

        CHECK(tight * 100 >= multi * 70);
        CHECK(controlDiameter > 2.0f * 40.0f);

        struct Shaft { float dist; int column; };
        auto nearest_shaft = [](const vec3& p) {
            Shaft best{1e9f, 0};
            for (int ny = 0; ny < kLatticeDim; ++ny)
                for (int nx = 0; nx < kLatticeDim; ++nx) {
                    const float tx = static_cast<float>(lattice_coord(nx)) * kCellSize;
                    const float ty = static_cast<float>(lattice_coord(ny)) * kCellSize;
                    const float dx = wrap_delta_f(p.x, tx, kWorldExtent);
                    const float dy = wrap_delta_f(p.y, ty, kWorldExtent);
                    const float d = std::sqrt(dx * dx + dy * dy);
                    if (d < best.dist) best = Shaft{d, ny * kLatticeDim + nx};
                }
            return best;
        };
        float sumBefore = 0.0f, sumAfter = 0.0f;
        std::size_t heads = 0, nearAfter = 0;
        std::vector<std::uint8_t> columnHit(
            static_cast<std::size_t>(kLatticeDim * kLatticeDim), 0u);
        std::size_t columns = 0;
        for (std::size_t p = 1; p < 256; ++p) {
            if (before[p].size() != after[p].size()) continue;
            for (std::size_t i = 0; i < after[p].size(); ++i) {
                ++heads;
                sumBefore += nearest_shaft(before[p][i]).dist;
                const Shaft a = nearest_shaft(after[p][i]);
                sumAfter += a.dist;
                if (a.dist < 8.0f) ++nearAfter;
                if (!columnHit[static_cast<std::size_t>(a.column)]++) ++columns;
            }
        }
        CHECK(heads > 0);
        std::fprintf(stderr,
                     "[packs] shaft drift: mean distance to nearest of 16 columns "
                     "%.1f m -> %.1f m; within 8 m: %zu/%zu; columns occupied %zu/16\n",
                     sumBefore / static_cast<float>(heads),
                     sumAfter / static_cast<float>(heads), nearAfter, heads, columns);
        CHECK(columns >= 8);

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
                // Members of the same pack agree with each other...
                CHECK_LOOP(badPackTarget, held[p] == zone);
                CHECK_LOOP(badPackTarget, zone == static_cast<int>(pack_target_zone(
                                                     p, lastTick, packZones.dist.zones)));
            }
            CHECK(badPackTarget == 0);
            // An empty view would make both CHECKs above vacuous, which is the other
            // way this block could quietly stop testing anything.
            CHECK(packedSeen > 0);
        }
    }
}
