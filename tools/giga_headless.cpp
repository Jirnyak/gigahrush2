#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

#include "core/rng.h"
#include "ecs/components.h"
#include "game/core.h"
#include "game/save.h"
#include "game/world_passport.h"
#include "input/text/console.h"

#ifdef GIGA_PROBE
#include "game/body_kind.h"
#include "game/damage.h"
#include "game/floor_kind.h"
#include "game/population.h"

namespace giga::probe {
void price_bodies(double bodies, double rigids);
void price_print(double ticks);
}
#endif

using namespace giga;

namespace {

struct Scene {
    int floor;
    int ticks;
    std::uint32_t seed;
};

constexpr Scene kScenes[] = {
    {6, 1000, 1337}, {4, 1000, 5357}, {0, 1000, 1337},  {5, 1000, 77},
    {20, 1000, 4242}, {6, 1000, 9001}, {6, 1000, 5357},
};

void matter_print(game::Core& core, const char* when) {
    const World& w = core.floor.stack.layer(core.floor.layer);
    const MacroGrid& g = w.grid();
    const std::vector<CellType>& types = g.types();
    const std::vector<SubMask>& masks = g.masks();
    std::uint64_t h = fnv64_bytes(kFnv64Basis, types.data(), types.size() * sizeof(CellType));
    h = fnv64_bytes(h, masks.data(), masks.size() * sizeof(SubMask));
    const SubField<CellType>* sub = w.cached_sub_material();
    std::uint32_t pages = 0;
    for (std::uint32_t ci = 0; ci < types.size(); ++ci) {
        if (const CellType* page = sub != nullptr ? sub->page(ci) : nullptr) {
            h = fnv64_bytes(h, &ci, sizeof(ci));
            h = fnv64_bytes(h, page, kSubVoxels * sizeof(CellType));
            ++pages;
        }
        if (const SubMask* pin = g.pinned(ci)) {
            h = fnv64_bytes(h, &ci, sizeof(ci));
            h = fnv64_bytes(h, pin, sizeof(SubMask));
        }
    }
    std::fprintf(stderr, "[otpechatok] %s: материя этажа %d — страниц атомов %u, отпечаток %016llx\n",
                 when, core.floor.number, pages, static_cast<unsigned long long>(h));
}

std::vector<std::uint8_t> floor_record(game::Core& core, const char* when) {
    game::core_floor_fold(core, false);
    const std::vector<std::uint8_t>* rec = core.tower.deltas.at(core.floor.number);
    std::vector<std::uint8_t> out = rec != nullptr ? *rec : std::vector<std::uint8_t>{};
    std::fprintf(stderr, "[otpechatok] %s: запись этажа %d — %zu Б, отпечаток %016llx\n",
                 when, core.floor.number, out.size(),
                 static_cast<unsigned long long>(fnv64_bytes(kFnv64Basis, out.data(), out.size())));
    return out;
}

std::vector<std::uint8_t> world_record(game::Core& core, game::SaveState& record,
                                       const char* when) {
    std::vector<std::uint8_t> out;
    if (game::core_world_fold(core, record)) game::save_write(record, out);
    std::fprintf(stderr, "[otpechatok] %s: запись мира — %zu Б, отпечаток %016llx\n", when,
                 out.size(),
                 static_cast<unsigned long long>(fnv64_bytes(kFnv64Basis, out.data(), out.size())));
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

// тот же пакет, что собирает окно: взгляд держится прежний, заявки консоли идут кнопками и деянием
void seat_say(game::Core& core, game::ConsoleContext& ctx) {
    game::PlayerCommand cmd{};
    if (const Look* const held = core.floor.reg.valid(core.floor.player)
                                     ? core.floor.reg.try_get<const Look>(core.floor.player)
                                     : nullptr)
        cmd.look = held->dir;
    cmd.buttons = std::exchange(ctx.buttons, 0u);
    if (!ctx.deeds.empty()) {
        cmd.act = ctx.deeds.front();
        ctx.deeds.erase(ctx.deeds.begin());
    }
    core.floor.seat.cmd = cmd;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--scenes") == 0) {
        for (const Scene& s : kScenes) std::printf("%d %d %u\n", s.floor, s.ticks, s.seed);
        return 0;
    }
    const char* place[3] = {};
    int places = 0;
    game::ExecScript script;
    [[maybe_unused]] std::uint32_t crowd = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--exec") == 0 && i + 1 < argc) {
            script.rest = argv[++i];
#ifdef GIGA_PROBE
        } else if (std::strcmp(argv[i], "--price") == 0 && i + 1 < argc) {
            crowd = static_cast<std::uint32_t>(std::atoi(argv[++i]));
#endif
        } else if (std::strncmp(argv[i], "--", 2) == 0 || places == 3) {
            std::fprintf(stderr,
                         "[headless] не разобрано: '%s' | giga_headless [этаж] [тиков] [сид] "
                         "[--exec \"команда; wait N; …\"] | --scenes\n",
                         argv[i]);
            return 1;
        } else {
            place[places++] = argv[i];
        }
    }
    const bool scripted = !script.over();
    const int floor = places > 0 ? std::atoi(place[0]) : 0;
    const long long ticks = places > 1 ? std::atoll(place[1]) : 1280;
    const std::uint32_t seed =
        places > 2 ? static_cast<std::uint32_t>(std::strtoul(place[2], nullptr, 10))
                   : game::kDefaultWorldSeed;
    std::fprintf(stderr, "[headless] этаж %d, тиков %lld, сид мира %u\n", floor, ticks,
                 seed);

    const auto owner = std::make_unique<game::Core>();
    game::Core& core = *owner;
    core.navLockstep = true;
    game::ActiveFloor& f = core.floor;
    game::world_birth(core, seed);
#ifdef GIGA_PROBE
    // кратность тел цены: жителей этажа досевает та же дверь, что при рождении мира, тварей множит число столба
    if (const game::FloorClaimRow* claim = game::floor_claim(floor); claim != nullptr && crowd > 1) {
        game::FloorClaimRow more = *claim;
        more.population *= crowd - 1;
        (void)game::seed_floor(core.tower.pool, more, hash2(seed, crowd));
        core.tower.floors.rows[floor - game::kMinFloor].mobs *= crowd;
    }
#endif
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
    matter_print(core, "тик 0");
    (void)floor_record(core, "тик 0");

    game::Console console;
    if (!game::console_register_defaults(console)) return 1;
    game::ConsoleContext say;
    say.geomUser = &core;
    say.geomChanged = [](void* user, game::GeomWriter who, LayerId layer,
                         const std::vector<std::uint32_t>& cells, std::uint32_t salt) {
        (void)game::core_geometry_changed(*static_cast<game::Core*>(user), who, layer, cells,
                                          salt);
    };

    std::uint64_t& tick = core.tower.passport.tick;
    const auto t1 = std::chrono::steady_clock::now();
    long long done = 0;
    for (; done < ticks || !script.over() || tick < script.resumeTick; ++done) {
        if (scripted) {
            char line[256];
            char msg[512];
            game::console_bind(say, core);
            (void)game::script_step(console, say, script, line, sizeof line, msg, sizeof msg);
            seat_say(core, say);
        }
#ifdef GIGA_PROBE
        if (crowd != 0) {
            double bodies = 0.0;
            double rigids = 0.0;
            for ([[maybe_unused]] const Entity e : f.reg.view<const game::BodyKind>(entt::exclude<game::Dead>))
                bodies += 1.0;
            for (auto [e, rb] : f.reg.view<const RigidBody>().each()) rigids += rb.asleep ? 0.0 : 1.0;
            probe::price_bodies(bodies, rigids);
        }
#endif
        game::core_tick(core);
        game::seat_print(core, say);
        f.particleBursts.clear();
    }
    const double tickMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1)
            .count();

    std::fprintf(stderr, "[headless] тик %llu, тики %.0f ms (%.3f ms на тик)\n",
                 static_cast<unsigned long long>(tick), tickMs,
                 done > 0 ? tickMs / static_cast<double>(done) : 0.0);
#ifdef GIGA_PROBE
    if (crowd != 0) probe::price_print(static_cast<double>(done));
#endif
    if (scripted)
        std::fprintf(stderr, "[headless] сценарий исполнен: команд %u, отказов %u\n", script.said,
                     script.refused);

    matter_print(core, "после тиков");
    game::SaveState record;
    const std::vector<std::uint8_t> world = world_record(core, record, "после тиков");
    const std::vector<std::uint8_t> folded = floor_record(core, "после тиков");
    if (world.empty()) {
        std::fprintf(stderr, "[headless] запись мира не собрана: тела ввода нет\n");
        return 2;
    }
    core.streamer.unload(f.stack, core.tower.registry, f.reg, core.tower.pool, floor);
    const game::FloorUp again = game::core_world_up(core, record);
    if (again.player == entt::null) {
        std::fprintf(stderr, "[headless] этаж %d не поднят из записи\n", floor);
        return 1;
    }
    game::SaveState recordAgain;
    const std::vector<std::uint8_t> worldAgain =
        world_record(core, recordAgain, "после подъёма из записи");
    const std::vector<std::uint8_t> raised = floor_record(core, "после подъёма из записи");
    const bool floorSame = same_record(folded, raised, "свернуть и поднять, запись этажа");
    const bool worldSame = same_record(world, worldAgain, "свернуть и поднять, запись мира");
    return floorSame && worldSame ? 0 : 2;
}
