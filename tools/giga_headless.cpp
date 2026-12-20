#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>

#include "ecs/components.h"
#include "game/ai.h"
#include "game/core.h"
#include "game/damage.h"
#include "game/mob_ref.h"
#include "game/npc_ref.h"
#include "game/wander.h"
#include "game/world_passport.h"

using namespace giga;

namespace {

void wait_fresh_nav(game::ActiveFloor& f, std::uint64_t tick, std::uint32_t& fresh) {
    bool done = f.nav.step(tick);
    while (!done && !f.nav.ready() && f.nav.baking()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        done = f.nav.step(tick);
    }
    if (!done) return;
    ++fresh;
    const LayerId l =
        f.reg.valid(f.player) ? f.reg.get<const Transform>(f.player).layer : f.layer;
    const std::uint32_t legs = game::wander_init(f.reg, l);
    const std::uint32_t brains = game::ai_init(f.reg, l);
    std::fprintf(stderr,
                 "[headless] перепечка готова на тике %llu: ног %u, мозгов %u, "
                 "зоны %.0f ms\n",
                 static_cast<unsigned long long>(tick), legs, brains,
                 static_cast<double>(f.nav.last_zones_ms()));
}

void pay_built_doors(game::Core& core) {
    game::ActiveFloor& f = core.floor;
    if (f.doorDirtyBuilt.empty()) return;
    (void)game::core_geometry_changed(core, game::GeomWriter::Door, f.doorDirtyBuiltLayer,
                                      f.doorDirtyBuilt, 0xD00Du);
    if (f.doorDirtyBuiltLayer == f.layer && f.layer != kInvalidLayer)
        f.nav.sync_sound_doors(f.stack.layer(f.layer), f.doors);
    f.doorDirtyBuilt.clear();
}

} // namespace

int main(int argc, char** argv) {
    const int floor = argc > 1 ? std::atoi(argv[1]) : 0;
    const long long ticks = argc > 2 ? std::atoll(argv[2]) : 1280;
    const std::uint32_t seed =
        argc > 3 ? static_cast<std::uint32_t>(std::strtoul(argv[3], nullptr, 10))
                 : game::kDefaultWorldSeed;
    std::fprintf(stderr, "[headless] этаж %d, тиков %lld, сид мира %u\n", floor, ticks,
                 seed);

    const auto owner = std::make_unique<game::Core>();
    game::Core& core = *owner;
    game::ActiveFloor& f = core.floor;
    core.streamer.init(f.stack, core.tower.floors, 0);
    game::world_birth(core.tower, seed);
    const auto t0 = std::chrono::steady_clock::now();
    const game::FloorUp up = game::core_floor_up(core, floor, game::kInvalidNpc, {});
    const double upMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0)
            .count();
    if (up.player == entt::null) {
        std::fprintf(stderr, "[headless] этаж %d не поднят: тела ввода нет\n", floor);
        return 1;
    }
    std::fprintf(stderr, "[headless] этаж %d поднят за %.0f ms, слой %u\n", floor, upMs,
                 static_cast<unsigned>(f.layer));

    std::uint64_t& tick = core.tower.passport.tick;
    std::uint32_t fresh = 0;
    const auto t1 = std::chrono::steady_clock::now();
    for (long long i = 0; i < ticks; ++i) {
        wait_fresh_nav(f, tick, fresh);
        game::core_tick(core);
        f.particleBursts.clear();
        pay_built_doors(core);
    }
    const double tickMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1)
            .count();

    std::uint32_t residents = 0;
    std::uint32_t mobs = 0;
    std::uint32_t dead = 0;
    for (auto e : f.reg.view<const Transform>()) {
        if (f.reg.get<const Transform>(e).layer != f.layer) continue;
        const bool isNpc = f.reg.all_of<game::NpcRef>(e);
        const bool isMob = f.reg.all_of<game::MobRef>(e);
        if (!isNpc && !isMob) continue;
        if (f.reg.all_of<game::Dead>(e)) {
            ++dead;
            continue;
        }
        if (isNpc) ++residents;
        if (isMob) ++mobs;
    }
    const game::NpcPool& pool = core.tower.pool;
    std::uint32_t records = 0;
    for (game::NpcId id = 0; id < pool.count(); ++id)
        if (pool.alive(id) && pool.floor(id) == floor) ++records;
    std::fprintf(stderr,
                 "[headless] итог: тик %llu, тел на этаже %u (жителей %u, мобов %u, "
                 "мёртвых %u), записей этажа %u, перепечек %u, тики %.0f ms (%.3f ms на "
                 "тик)\n",
                 static_cast<unsigned long long>(tick), residents + mobs, residents, mobs,
                 dead, records, fresh, tickMs,
                 ticks > 0 ? tickMs / static_cast<double>(ticks) : 0.0);
    return 0;
}
