#include <chrono>
#include <cstdint>
#include <cstdio>

#include "game/faction_relations.h"
#include "game/macro_sim.h"
#include "game/npc_pool.h"

using namespace giga;
using namespace giga::game;

int main() {
    NpcPool pool;
    pool.init();

    // Fill to the active target with a realistic age spread so both mortality and
    // births fire every tick; vary floor/faction so the columns aren't uniform.
    const std::uint32_t target = kNpcActiveTarget;
    for (std::uint32_t i = 0; i < target; ++i) {
        NpcId id = pool.spawn();
        if (id == kInvalidNpc) break;
        pool.age(id) = static_cast<std::uint8_t>(1 + (i % 100u));
        pool.set_floor(id, static_cast<std::int16_t>(i % 64u));
        pool.faction(id) = static_cast<std::uint16_t>(i % 4u);
        pool.height_mm(id) = 1700;
        pool.max_hp(id) = 100;
        pool.hp(id) = 100;
        pool.level(id) = 1;
    }

    MacroSim macro;
    macro.init();
    MacroParams p;
    p.daysPerTick = 7;  // weekly ticks

    FactionRelations factions = kBaseFactionMatrix;

    auto measure = [&](const MacroParams& params, const char* label,
                       const FactionRelations* fac = nullptr) {
        const int warmup = 5;
        const int iters = 200;
        for (int i = 0; i < warmup; ++i) macro.step(pool, params, fac);
        auto t0 = std::chrono::steady_clock::now();
        MacroStats last{};
        for (int i = 0; i < iters; ++i) last = macro.step(pool, params, fac);
        auto t1 = std::chrono::steady_clock::now();
        double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() /
                    static_cast<double>(iters);
        std::printf(
            "macro_bench[%s]: pool=%u ticks=%d  %.3f ms/tick "
            "(living=%u births=%u deaths=%u inTransit=%u simDay=%.0f)\n",
            label, pool.count(), iters, ms, last.living, last.births, last.deaths,
            last.inTransit, static_cast<double>(last.dayTenths) / 10.0);
        std::printf("  throughput: %.1f M records/sec\n",
                    (static_cast<double>(pool.count()) / (ms / 1000.0)) / 1e6);
    };

    // Phase 1: demographic sweep only (migration off — no floor band configured).
    measure(p, "demographic");

    // Register 0..63 floor band for migration & social passes.
    std::int16_t floors[64];
    for (int i = 0; i < 64; ++i) floors[i] = static_cast<std::int16_t>(i);
    macro.set_floors(floors, 64);

    MacroParams pm = p;
    pm.migrateRecordsPerTick = 65536;
    pm.migrateRatePerYear = 1.0f;
    measure(pm, "migration");

    MacroParams ps = pm;
    ps.socialFormRatePerYear = 1.0f;
    ps.socialRecordsPerTick = 65536;
    measure(ps, "social", &factions);
    return 0;
}
