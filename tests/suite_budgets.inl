#include "core/tick.h"
#include "game/floor_gen.h"
#include "game/npc_pool.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/floor_spec.h"
#include "game/room.h"
#include "game/zone_nav.h"
#include "world/clearance.h"
#include "world/world.h"

#include <chrono>

namespace budgets_test {

// Print measured AND limit, always; assert only the ceiling.
// `unit` keeps the line greppable and self-describing a year from now.
static void check_budget(const char* name, double measured, double limit,
                         const char* unit) {
    std::fprintf(stderr, "[budget] %-22s %12.1f %-4s  limit %12.1f  %s\n", name,
                 measured, unit, limit,
                 measured <= limit ? "ok" : "OVER");
    CHECK(measured <= limit);
}

static void nav_footprint_is_measured_on_a_real_floor() {
    static constexpr FloorKind kKinds[] = {
        FloorKind::Padic,
        FloorKind::Blame,
        FloorKind::Khrushi,
    };
    World w;
    ClearanceField oracle;
    for (FloorKind kind : kKinds) {
        const FloorSpec spec = floor_spec(kind);
        generate_floor(w, /*number=*/0, spec, 1337u);
        FloorRooms fr;
        rooms_declare(fr, /*number=*/0, spec, 1337u);
        oracle.build(w.grid());
        ZoneNav zn;
        bake_zone_nav(fr, oracle, kBodyClearanceSub, w.gravity().regime, zn,
                      /*threads=*/0);
        CHECK(zn.built());
        CHECK(zn.flow.planes <= kZoneFlowMaxPlanes);

        check_budget("zone_dist_bytes", static_cast<double>(zn.dist.bytes()),
                     2.0 * 1024.0 * 1024.0, "B");
        check_budget("zone_nav_total_bytes", static_cast<double>(zn.bytes()),
                     48.0 * 1024.0 * 1024.0, "B");
        CHECK(zn.part.at.size() == kMacroCells);
        std::fprintf(stderr,
                     "[budget] zone_nav kind=%d zones=%u sectors=%u maxDeg=%u planes=%u "
                     "table=%.2f MiB flow=%.2f MiB total=%.2f MiB\n",
                     static_cast<int>(kind), zn.part.zones, zn.dist.sectors,
                     zn.flow.maxDegree, zn.flow.planes,
                     static_cast<double>(zn.dist.bytes()) / (1024.0 * 1024.0),
                     static_cast<double>(zn.flow.bytes()) / (1024.0 * 1024.0),
                     static_cast<double>(zn.bytes()) / (1024.0 * 1024.0));
    }
}


static void pool_cost_per_head() {
    NpcPool pool;
    CHECK(pool.capacity() == kNpcPoolSize);
    pool.init();

    const std::size_t eager = pool.resident_bytes();
    CHECK(eager != 0);   // the 0.0 B/head trap, pinned shut
    check_budget("pool_eager_bytes", static_cast<double>(eager),
                 512.0 * 1024.0 * 1024.0, "B");
    check_budget("pool_eager_bytes_per_row",
                 static_cast<double>(eager) / static_cast<double>(kNpcPoolSize),
                 512.0, "B");

    constexpr std::uint32_t kHeads = 4096u;
    bool allSpawned = true;
    for (std::uint32_t i = 0; i < kHeads; ++i)
        if (pool.spawn() == kInvalidNpc) allSpawned = false;
    CHECK(allSpawned);   // one CHECK, not kHeads of them
    CHECK(pool.count() == kHeads);

    const std::size_t afterSpawn = pool.resident_bytes();
    CHECK(afterSpawn > eager);
    const double perLive = static_cast<double>(afterSpawn - eager) /
                           static_cast<double>(kHeads);
    check_budget("pool_bytes_per_live_row", perLive, 256.0, "B");
    check_budget("pool_bytes_at_2e20",
                 static_cast<double>(eager) +
                     perLive * static_cast<double>(kNpcPoolSize),
                 1024.0 * 1024.0 * 1024.0, "B");
}

static void carve_queue_overflow_is_counted_not_silent() {
    CarveProposalQueue q;
    q.clear();
    check_budget("carve_dropped_full", static_cast<double>(q.droppedFull), 0.0, "n");
    check_budget("carve_queued", static_cast<double>(q.count), 0.0, "n");

    for (int i = 0; i < static_cast<int>(kMaxCarveProposals); ++i)
        CHECK(q.push(1.0f, 1.0f, 1.0f, 1.0f, 100u, static_cast<std::uint32_t>(i)));
    CHECK(q.count == kMaxCarveProposals);
    CHECK(!q.push(1.0f, 1.0f, 1.0f, 1.0f, 100u, 0u));
    check_budget("carve_dropped_after_overfill",
                 static_cast<double>(q.droppedFull), 1.0, "n");
    CHECK(q.droppedFull == 1);

    q.clear();
    CHECK(!q.push(1.0f, 1.0f, 1.0f, 0.0f, 100u, 0u));   // zero radius
    CHECK(q.droppedDegenerate == 1);
    CHECK(!q.push(1.0f, 1.0f, 1.0f, 1.0f, 0u, 0u));     // zero power
    CHECK(q.droppedDegenerate == 2);
    CHECK(q.push(1.0f, 1.0f, 1.0f, 99.0f, 100u, 0u));   // over-wide: clamped, kept
    CHECK(q.clampedRadius == 1);
    CHECK(q.droppedFull == 0);
}

}  // namespace budgets_test

static void test_budgets_all() {
    using namespace budgets_test;
    nav_footprint_is_measured_on_a_real_floor();
    pool_cost_per_head();
    carve_queue_overflow_is_counted_not_silent();
}
