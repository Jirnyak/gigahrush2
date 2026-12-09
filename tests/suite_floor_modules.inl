#include <cstdint>
#include <cstdio>
#include <functional>
#include <vector>

#include "game/elevator.h"
#include "game/fast_travel.h"
#include "game/floor_catalog.h"
#include "game/floor_gen.h"
#include "game/floor_kind.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/floor_stream.h"
#include "game/save.h"
#include "world/lattice.h"
#include "world/stain.h"
#include "world/world.h"

namespace floor_modules_test {

inline bool cell_walkable_at(const MacroGrid& g, int x, int y, int z) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int wz = wrap_macro(z);
    const int zBelow = wrap_macro(z - 1);
    const int zHead = wrap_macro(z + 1);
    return g.mask(wx, wy, wz).empty() && g.mask(wx, wy, zHead).empty() &&
           !g.mask(wx, wy, zBelow).empty();
}

inline bool lobby_escapes_to_void(const MacroGrid& g, int startX, int startY,
                                  int hubX, int hubY, int z) {
    if (!cell_walkable_at(g, startX, startY, z)) return false;
    std::vector<std::uint8_t> seen(
        static_cast<std::size_t>(kMacroDim) * kMacroDim, 0u);
    std::vector<int> queue;
    queue.reserve(256);
    const int sx = wrap_macro(startX);
    const int sy = wrap_macro(startY);
    seen[static_cast<std::size_t>(sy) * kMacroDim + static_cast<std::size_t>(sx)] = 1u;
    queue.push_back(sy * kMacroDim + sx);

    static constexpr int kStep[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    std::size_t head = 0;
    while (head < queue.size()) {
        const int cur = queue[head++];
        const int x = cur % kMacroDim;
        const int y = cur / kMacroDim;
        const int dx = wrap_delta(hubX, x, kMacroDim);
        const int dy = wrap_delta(hubY, y, kMacroDim);
        const int ax = dx < 0 ? -dx : dx;
        const int ay = dy < 0 ? -dy : dy;
        if ((ax > kFastLobbyR || ay > kFastLobbyR) &&
            g.mask(x, y, wrap_macro(z + 2)).empty()) {
            return true;
        }
        for (int d = 0; d < 4; ++d) {
            const int nx = wrap_macro(x + kStep[d][0]);
            const int ny = wrap_macro(y + kStep[d][1]);
            const std::size_t idx =
                static_cast<std::size_t>(ny) * kMacroDim +
                static_cast<std::size_t>(nx);
            if (seen[idx] != 0u) continue;
            if (!cell_walkable_at(g, nx, ny, z)) continue;
            seen[idx] = 1u;
            queue.push_back(ny * kMacroDim + nx);
        }
    }
    return false;
}

inline bool paint_first_solid_stain(World& w) {
    const auto& masks = w.grid().masks();
    for (std::size_t i = 0; i < kMacroCells; ++i) {
        if (masks[i].empty()) continue;
        const int cx = static_cast<int>(i % kMacroDim);
        const int cy = static_cast<int>((i / kMacroDim) % kMacroDim);
        const int cz = static_cast<int>(i / (kMacroDim * kMacroDim));
        for (int b = 0; b < kSubVoxels; ++b) {
            if (!masks[i].test(b)) continue;
            const int sx = b & 7;
            const int sy = (b >> 3) & 7;
            const int sz = b >> 6;
            const std::uint32_t res = stain_paint(
                w, cx * kSubDim + sx, cy * kSubDim + sy, cz * kSubDim + sz,
                kStainBlood);
            return res != UINT32_MAX;
        }
    }
    return false;
}

static void test_blame_arrival_lobbies_unsealed() {
    struct Case {
        int number;
        std::uint32_t seed;
    };
    static constexpr Case kCases[] = {
        {5, 5001u},
        {5, 1337u},
        {5, 42u},
        {-17, 9999u},
        {100, 0xCAFEu},
    };
    static constexpr int kLiftStep[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

    const FloorSpec& spec = floor_spec(FloorKind::Blame);
    World w;
    int sealedHubs = 0;
    int sealedNodes = 0;

    for (const Case& c : kCases) {
        floor_declare_rules(w, c.number, spec, c.seed);
        generate_floor(w, c.number, spec, c.seed);
        const MacroGrid& g = w.grid();

        for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
            std::uint8_t cx8 = 0, cy8 = 0;
            fast_hub_cell(hub, cx8, cy8);
            const int cx = static_cast<int>(cx8);
            const int cy = static_cast<int>(cy8);
            const LiftEntrance ent =
                lift_entrance(FloorKind::Blame, c.number, hub, c.seed);
            const int stepX = cx + 2 * kLiftStep[ent.side][0];
            const int stepY = cy + 2 * kLiftStep[ent.side][1];
            const int doorX = wrap_macro(cx + kLiftStep[ent.side][0]);
            const int doorY = wrap_macro(cy + kLiftStep[ent.side][1]);
            CHECK_LOOP(sealedHubs, g.mask(doorX, doorY, ent.h).empty());
            CHECK_LOOP(sealedHubs,
                       lobby_escapes_to_void(g, stepX, stepY, cx, cy, ent.h));
        }

        for (int ny = 0; ny < kLatticeDim; ++ny) {
            for (int nx = 0; nx < kLatticeDim; ++nx) {
                const int cx = lattice_coord(nx);
                const int cy = lattice_coord(ny);
                CHECK_LOOP(sealedNodes,
                           lobby_escapes_to_void(g, cx + 2, cy + 2, cx, cy,
                                                 kFloorArrivalCoord));
            }
        }
    }
    CHECK(sealedHubs == 0);
    CHECK(sealedNodes == 0);
}

static void test_floor_determinism_and_slot_scrub() {
    static constexpr FloorKind kKinds[] = {
        FloorKind::Padic,
        FloorKind::Blame,
        FloorKind::Khrushi,
    };
    int detBad = 0;
    for (FloorKind kind : kKinds) {
        const FloorSpec& spec = floor_spec(kind);
        World a;
        World b;
        floor_declare_rules(b, 99, floor_spec(FloorKind::Blame), 0xBADu);
        generate_floor(b, 99, floor_spec(FloorKind::Blame), 0xBADu);
        CHECK_LOOP(detBad, paint_first_solid_stain(b));

        floor_declare_rules(a, 5, spec, 4242u);
        generate_floor(a, 5, spec, 4242u);
        floor_apply_rules(a, 5, spec, 4242u);

        floor_declare_rules(b, 5, spec, 4242u);
        generate_floor(b, 5, spec, 4242u);
        floor_apply_rules(b, 5, spec, 4242u);

        std::vector<std::uint8_t> snapA, snapB;
        snapshot_floor(a, 5, snapA);
        snapshot_floor(b, 5, snapB);
        CHECK_LOOP(detBad, snapA == snapB);
    }
    CHECK(detBad == 0);

    Registry ecs;
    NpcPool pool;
    pool.init();
    FloorRegistry reg;
    LevelStack stack;
    FloorStreamer stream;
    stream.init(stack, /*keepRadius=*/0);
    CHECK(stream.free_slot_count() == 2u);

    CHECK(stream.add_module(reg, 4, FloorKind::Padic, 401u) != kInvalidModule);
    CHECK(stream.add_module(reg, 5, FloorKind::Blame, 501u) != kInvalidModule);
    CHECK(stream.add_module(reg, 6, FloorKind::Khrushi, 601u) != kInvalidModule);

    CHECK(stream.add_module(reg, kMaxFloor + 1, FloorKind::Padic, 1u) ==
          kInvalidModule);
    CHECK(stream.add_module(reg, kMinFloor - 1, FloorKind::Padic, 1u) ==
          kInvalidModule);
    CHECK(stream.add_module(reg, 7, FloorKind::Count, 1u) == kInvalidModule);
    CHECK(stream.add_module(reg, 4, FloorKind::Blame, 2u) == kInvalidModule);
    CHECK(stream.diagnostics().invalidModules == 4u);

    NpcId playerId = kInvalidNpc;
    LoadResult l4 = stream.ensure_loaded(stack, reg, ecs, pool, 4, playerId);
    CHECK(l4.layer != kInvalidLayer && l4.player != entt::null);
    CHECK(stream.free_slot_count() == 1u);

    World& w4 = stack.layer(l4.layer);
    CHECK(paint_first_solid_stain(w4));
    const SubField<StainRGB>* st4 =
        w4.subfields().find<StainRGB>(kStainFieldName);
    CHECK(st4 != nullptr && st4->pages_in_use() > 0u);

    stream.unload(stack, reg, ecs, pool, 4);
    CHECK(!stream.loaded(reg, 4));
    CHECK(stream.free_slot_count() == 2u);
    CHECK(st4->pages_in_use() == 0u);
    CHECK(w4.masks().groups.empty());
    int leftOnLayer = 0;
    for (auto e : ecs.view<const Transform>())
        if (ecs.get<const Transform>(e).layer == l4.layer) ++leftOnLayer;
    CHECK(leftOnLayer == 0);

    playerId = kInvalidNpc;
    LoadResult l5 = stream.ensure_loaded(stack, reg, ecs, pool, 5, playerId);
    CHECK(l5.layer == l4.layer);
    const SubField<StainRGB>* st5 =
        stack.layer(l5.layer).subfields().find<StainRGB>(kStainFieldName);
    CHECK(st5 == nullptr || st5->pages_in_use() == 0u);

    CHECK(paint_first_solid_stain(stack.layer(l5.layer)));
    stream.unload(stack, reg, ecs, pool, 5);
    stream.set_floor_restore([](World&, int) { return true; });
    CHECK(paint_first_solid_stain(stack.layer(l5.layer)));
    playerId = kInvalidNpc;
    LoadResult l5r = stream.ensure_loaded(stack, reg, ecs, pool, 5, playerId);
    CHECK(l5r.layer == l5.layer);
    const SubField<StainRGB>* st5r =
        stack.layer(l5r.layer).subfields().find<StainRGB>(kStainFieldName);
    CHECK(st5r == nullptr || st5r->pages_in_use() == 0u);
    stream.set_floor_restore(nullptr);

    RideResult badTp = stream.teleport(stack, reg, ecs, pool, entt::null, 5, 6,
                                       kFloorArrivalCoord, playerId);
    CHECK(!badTp.moved);
    CHECK(!stream.loaded(reg, 6));
    CHECK(stream.free_slot_count() == 1u);

    Entity rider = l5r.player;
    RideResult tp56 = stream.teleport(stack, reg, ecs, pool, rider, 5, 6,
                                      kFloorArrivalCoord, playerId);
    CHECK(tp56.moved && tp56.floor == 6);
    CHECK(stream.loaded(reg, 6) && !stream.loaded(reg, 5));
    CHECK(stream.free_slot_count() == 1u);

    RideResult tp64 = stream.teleport(stack, reg, ecs, pool, tp56.player, 6, 4,
                                      kFloorArrivalCoord, playerId);
    CHECK(tp64.moved && tp64.floor == 4);
    CHECK(stream.loaded(reg, 4) && !stream.loaded(reg, 6));
    CHECK(stream.free_slot_count() == 1u);
    CHECK(stream.diagnostics().slotExhaustions == 0u);
    CHECK(stream.diagnostics().duplicateSlotFrees == 0u);

    std::function<void()> preJob;
    CHECK(stream.prebuild_begin(stack, reg, 5, preJob));
    CHECK(stream.free_slot_count() == 0u);
    LoadResult noSlot = stream.ensure_loaded(stack, reg, ecs, pool, 6, playerId);
    CHECK(noSlot.layer == kInvalidLayer);
    CHECK(stream.diagnostics().slotExhaustions == 1u);
    stream.prebuild_cancel();
    CHECK(stream.free_slot_count() == 1u);
}

static void test_registry_and_catalog_hardening() {
    static_assert(sizeof(FloorClaimRow) == 8, "FloorClaimRow ABI: 8 bytes");

    FloorCatalog cat;
    CHECK(build_default_floor_catalog(cat));
    CHECK(cat.conflicts() == 0);
    CHECK(cat.claim_count() == static_cast<int>(kFloorClaimCount));

    int badCsv = 0;
    for (std::size_t i = 0; i < kFloorClaimCount; ++i) {
        const FloorClaimRow& row = kFloorClaims[i];
        CHECK_LOOP(badCsv, FloorRegistry::valid_number(row.number));
        CHECK_LOOP(badCsv, static_cast<std::size_t>(row.kind) < kFloorKindCount);
        const FloorDef* def = cat.claimed(row.number);
        CHECK_LOOP(badCsv, def != nullptr);
        if (def != nullptr) {
            CHECK_LOOP(badCsv, def->kind == row.kind);
            CHECK_LOOP(badCsv, def->name != nullptr && def->name[0] != '\0');
        }
        const std::uint32_t rms = floor_ride_ms(row.number);
        CHECK_LOOP(badCsv, rms > 0u && rms <= 60000u);
    }
    CHECK(badCsv == 0);

    CHECK(!cat.claim(10, {"bad_kind", FloorKind::Count}));
    CHECK(!cat.claim(11, {nullptr, FloorKind::Padic}));
    CHECK(cat.conflicts() == 2);
    CHECK(cat.claimed(10) == nullptr);
    CHECK(cat.claimed(11) == nullptr);

    FloorRegistry reg;
    reg.assign(kMinFloor, 0);
    reg.assign(-50, 1);
    reg.assign(0, 2);
    reg.assign(kMaxFloor, 3);

    CHECK(next_labelled_floor(reg, kMinFloor, +1) == -50);
    CHECK(next_labelled_floor(reg, kMinFloor, +7) == -50);
    CHECK(next_labelled_floor(reg, kMaxFloor, -1) == 0);
    CHECK(next_labelled_floor(reg, kMaxFloor, -9) == 0);
    CHECK(next_labelled_floor(reg, kMinFloor, -1) == kMinFloor);
    CHECK(next_labelled_floor(reg, kMaxFloor, +1) == kMaxFloor);
    CHECK(next_labelled_floor(reg, 0, 0) == 0);
    CHECK(next_labelled_floor(reg, FloorRegistry::kNoFloor, +1) ==
          FloorRegistry::kNoFloor);
    CHECK(next_labelled_floor(reg, FloorRegistry::kNoFloor, -1) == kMaxFloor);

    reg.set_resident(0, 2u);
    CHECK(reg.module_on_layer(2u) == 0);
    CHECK(reg.layer_collisions() == 0u);
    reg.set_resident(1, 2u);
    CHECK(reg.layer_collisions() == 1u);
    CHECK(reg.module_on_layer(2u) == 1);
    CHECK(reg.layer_of(0) == kInvalidLayer);
    CHECK(reg.layer_of(1) == 2u);

    reg.assign(kMaxFloor + 1, 4);
    reg.assign(10, kInvalidModule);
    CHECK(reg.invalid_assigns() == 2u);
}

} // namespace floor_modules_test

static void test_floor_modules_all() {
    floor_modules_test::test_blame_arrival_lobbies_unsealed();
    floor_modules_test::test_floor_determinism_and_slot_scrub();
    floor_modules_test::test_registry_and_catalog_hardening();
    std::printf("floor_modules suite done\n");
}
