#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

#include "game/core.h"
#include "game/embody.h"
#include "game/npc_ref.h"
#include "game/world_passport.h"

using namespace giga;

namespace {

std::uint64_t fnv64(const std::vector<std::uint8_t>& bytes) {
    std::uint64_t h = 1469598103934665603ull;
    for (const std::uint8_t b : bytes) h = (h ^ b) * 1099511628211ull;
    return h;
}

std::vector<std::uint8_t> floor_record(game::Core& core, const char* when) {
    game::core_floor_fold(core, false);
    const std::vector<std::uint8_t>* rec = core.tower.deltas.at(core.floor.number);
    std::vector<std::uint8_t> out = rec != nullptr ? *rec : std::vector<std::uint8_t>{};
    std::fprintf(stderr, "[otpechatok] %s: запись этажа %d — %zu Б, отпечаток %016llx\n",
                 when, core.floor.number, out.size(),
                 static_cast<unsigned long long>(fnv64(out)));
    return out;
}

std::vector<std::uint8_t> world_record(game::Core& core, const char* when) {
    game::sheets_to_rows(core.floor.reg, core.tower.pool);
    std::vector<std::uint8_t> out;
    core.tower.sim.dump(core.tower.pool, core.tower.floors, out);
    std::fprintf(stderr, "[otpechatok] %s: запись мира (макропоп) — %zu Б, отпечаток %016llx\n",
                 when, out.size(), static_cast<unsigned long long>(fnv64(out)));
    return out;
}

bool same_record(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b,
                 const char* law) {
    const std::size_t common = a.size() < b.size() ? a.size() : b.size();
    std::size_t diff = a.size() + b.size() - 2 * common;
    std::size_t first = common;
    for (std::size_t i = common; i-- > 0;)
        if (a[i] != b[i]) {
            ++diff;
            first = i;
        }
    if (a.empty()) {
        std::fprintf(stderr, "[otpechatok] %s: запись пуста — сравнивать нечего\n", law);
        return false;
    }
    if (diff == 0)
        std::fprintf(stderr, "[otpechatok] %s: записи равны (%zu Б)\n", law, a.size());
    else
        std::fprintf(stderr,
                     "[otpechatok] %s: НЕ РАВНЫ — %zu Б против %zu Б, расходится %zu Б, "
                     "первый на смещении %zu\n",
                     law, a.size(), b.size(), diff, first);
    return diff == 0;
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
    game::world_birth(core, seed);
    const auto t0 = std::chrono::steady_clock::now();
    const game::FloorUp up = game::core_floor_up(core, floor, game::kInvalidNpc);
    const double upMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0)
            .count();
    if (up.player == entt::null) {
        std::fprintf(stderr, "[headless] этаж %d не поднят: тела ввода нет\n", floor);
        return 1;
    }
    std::fprintf(stderr, "[headless] этаж %d поднят за %.0f ms, слой %u\n", floor, upMs,
                 static_cast<unsigned>(f.layer));
    (void)floor_record(core, "тик 0");

    std::uint64_t& tick = core.tower.passport.tick;
    const auto t1 = std::chrono::steady_clock::now();
    for (long long i = 0; i < ticks; ++i) {
        game::core_tick(core);
        f.particleBursts.clear();
    }
    const double tickMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1)
            .count();

    std::fprintf(stderr, "[headless] тик %llu, тики %.0f ms (%.3f ms на тик)\n",
                 static_cast<unsigned long long>(tick), tickMs,
                 ticks > 0 ? tickMs / static_cast<double>(ticks) : 0.0);

    const std::vector<std::uint8_t> world = world_record(core, "после тиков");
    const std::vector<std::uint8_t> folded = floor_record(core, "после тиков");
    const game::NpcRef* seat = f.reg.try_get<const game::NpcRef>(f.player);
    const game::NpcId seatId = seat != nullptr ? seat->id : game::kInvalidNpc;
    core.streamer.unload(f.stack, core.tower.registry, f.reg, core.tower.pool, floor);
    const game::FloorUp again = game::core_floor_up(core, floor, seatId);
    if (again.player == entt::null) {
        std::fprintf(stderr, "[headless] этаж %d не поднят из записи\n", floor);
        return 1;
    }
    const std::vector<std::uint8_t> worldAgain = world_record(core, "после подъёма из записи");
    const std::vector<std::uint8_t> raised = floor_record(core, "после подъёма из записи");
    const bool floorSame = same_record(folded, raised, "свернуть и поднять, запись этажа");
    const bool worldSame = same_record(world, worldAgain, "свернуть и поднять, запись мира");
    return floorSame && worldSame ? 0 : 2;
}
