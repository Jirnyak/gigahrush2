#include <chrono>
#include <cstdint>
#include <cstdio>

#include "game/macro_sim.h"
#include "game/npc_pool.h"

using namespace giga;
using namespace giga::game;

int main() {
    NpcPool pool;
    pool.init();

    // Fill to the active target with a realistic age spread so both mortality and
    // births fire every tick; vary floor/faction so the columns aren't uniform.
    constexpr std::uint32_t target = 950000u;
    static_assert(target < kNpcPoolSize);
    for (std::uint32_t i = 0; i < target; ++i) {
        NpcId id = pool.spawn();
        if (id == kInvalidNpc) break;
        pool.age(id) = static_cast<std::uint8_t>(1 + (i % 100u));
        pool.set_floor(id, static_cast<std::int16_t>(i % 64u));
        pool.faction(id) = static_cast<std::uint16_t>(i % 4u);
        pool.height_mm(id) = 1700;
        pool.rpg(id) = RpgStats{};
        pool.hp(id) = 100;
        pool.level(id) = 1;
    }

    MacroSim macro;
    macro.init();
    const MacroParams p = MacroParams::world_calendar();
    std::uint64_t simTick = 0;

    auto measure = [&](const MacroParams& params, const char* label) {
        const int warmup = 5;
        const int iters = 200;
        for (int i = 0; i < warmup; ++i) {
            simTick += kMacroStepTicks;
            macro.step_world(pool, simTick, params);
        }
        auto t0 = std::chrono::steady_clock::now();
        MacroStats last{};
        for (int i = 0; i < iters; ++i) {
            simTick += kMacroStepTicks;
            last = macro.step_world(pool, simTick, params);
        }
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

    measure(p, "demographic");

    return 0;
}
