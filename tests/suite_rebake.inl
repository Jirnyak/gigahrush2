#include <chrono>
#include <cstring>
#include <limits>
#include <thread>
#include <unordered_map>
#include <vector>

#include "ecs/components.h"
#include "game/door.h"
#include "game/elevator.h"
#include "game/floor_gen.h"
#include "game/floor_spec.h"
#include "game/network.h"
#include "game/prop_light.h"
#include "game/rebake.h"
#include "world/destruct.h"
#include "world/macro_grid.h"
#include "world/materials.h"
#include "world/medium.h"
#include "world/nav.h"
#include "world/types.h"
#include "world/world.h"

namespace rebake_test {

struct TickClock {
    std::chrono::steady_clock::time_point t0 =
        std::chrono::steady_clock::now();
    std::uint64_t now() const {
        return static_cast<std::uint64_t>(
                   std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::steady_clock::now() - t0)
                       .count()) /
               8u;
    }
};

void sla_holds_on_a_real_floor() {
    World w;
    generate_floor(w, 0, floor_spec(FloorKind::Padic), 1337u);

    FloorRooms fr;
    rooms_declare(fr, 0, floor_spec(FloorKind::Padic), 1337u);

    RebakeScheduler s;
    s.set_rebake_threads(2);

    TickClock clock;

    // Ёмкость клетки светосетки — ДО start_fresh (как в main): без неё
    // stride=1 и дельта-патчу некуда дописывать (проверяется ниже).
    s.set_light_table(nullptr, 0, 63, 1);

    s.start_fresh(w.grid(), FloorKind::Padic, 0, &fr,
                  w.gravity().regime);
    CHECK(s.baking());
    CHECK(!s.ready());    // живой граф освобождён — толпа стояла бы, не блуждала

    bool freshSwap = false;
    // Страховочный потолок 16384 тиков (~131 с wall) — чтобы сломанный свап
    // давал КРАСНЫЙ CHECK, а не вечный цикл.
    while (!freshSwap && clock.now() < 16384u) {
        freshSwap = s.step(clock.now());
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(freshSwap); // ровно кадр Fresh-свапа — сигнал finish_floor_nav
    CHECK(s.ready());
    CHECK(s.light_table_baked_tag() == 1);

    const auto& masks = w.grid().masks();
    int target = -1;
    int nbx = 0, nby = 0, nbz = 0;
    for (std::size_t i = 0; i < kMacroCells && target < 0; ++i) {
        if (!masks[i].full()) continue;
        const int x = static_cast<int>(i % kMacroDim);
        const int y = static_cast<int>((i / kMacroDim) % kMacroDim);
        const int z = static_cast<int>(i / (kMacroDim * kMacroDim));
        for (int d = 0; d < 6 && target < 0; ++d) {
            const int nx = wrap_macro(x + nav::kNavDir[d][0]);
            const int ny = wrap_macro(y + nav::kNavDir[d][1]);
            const int nz = wrap_macro(z + nav::kNavDir[d][2]);
            if (s.zones().part.cell(nx, ny, nz) != kNoRoom) {
                target = static_cast<int>(i);
                nbx = nx;
                nby = ny;
                nbz = nz;
            }
        }
    }
    CHECK(target >= 0);
    const int tx = target % kMacroDim;
    const int ty = (target / kMacroDim) % kMacroDim;
    const int tz = target / (kMacroDim * kMacroDim);

    // Запечённая разбивка зовёт стену стеной — исходная истина.
    CHECK(s.zones().part.cell(tx, ty, tz) == kNoRoom);

    w.grid().clear_cell(tx, ty, tz);
    const std::uint32_t dirty[] = {static_cast<std::uint32_t>(target)};
    const std::uint64_t genBefore = s.world_gen();
    CHECK(s.baked_gen() == genBefore);   // Fresh объявил запечённым текущее

    {
        const auto foreign = std::make_unique<MacroGrid>();
        s.patch_carved_cells(*foreign, dirty, 1, clock.now());
        CHECK(s.world_gen() == genBefore);
    }
    {
        const std::uint32_t untouched[] = {static_cast<std::uint32_t>(
            macro_index(nbx, nby, nbz))};
        s.patch_carved_cells(w.grid(), untouched, 1, clock.now());
        CHECK(s.world_gen() == genBefore);
    }
    s.patch_carved_cells(w.grid(), dirty, 1, clock.now());
    CHECK(s.world_gen() == genBefore + 1);
    // Пустой список поколения не двигает: запись без клеток ничего не старит.
    s.patch_carved_cells(w.grid(), dirty, 0, clock.now());
    CHECK(s.world_gen() == genBefore + 1);
    const std::uint64_t carveTick = clock.now();

    s.step(clock.now());
    CHECK(s.baked_gen() == genBefore);   // запечённое отстаёт от мира
    CHECK(s.zones().part.cell(tx, ty, tz) == kNoRoom);
    // Шаг из соседа В стену по старой разбивке: зоны у цели нет, значит и
    // спрашивать «куда шагнуть» не о чем — отказ приходит ДО двери.
    const RoomId staleFrom = s.zones().part.cell(nbx, nby, nbz);
    CHECK(staleFrom != kNoRoom);
    CHECK(zone_walk_dir(s.zones(), staleFrom, kNoRoom, nbx, nby, nbz, 2) ==
          kZoneFlowNone);

    std::uint64_t swapTick = 0;
    for (;;) {
        const std::uint64_t t = clock.now();
        s.step(t);
        if (s.baked_gen() == s.world_gen()) {
            swapTick = t;
            break;
        }
        // Страховка от вечного цикла: даём 2x потолка, ассерт ниже краснеет.
        if (t - carveTick > 2u * RebakeScheduler::kRebakeCeilTicks) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(s.baked_gen() == s.world_gen()); // свап случился
    CHECK(s.baked_gen() == genBefore + 1); // ...и он отражает ИМЕННО этот карв
    CHECK(swapTick - carveTick <= RebakeScheduler::kRebakeCeilTicks);

    const RoomId freshZone = s.zones().part.cell(tx, ty, tz);
    CHECK(freshZone != kNoRoom); // пролом попал в разбивку
    const RoomId freshFrom = s.zones().part.cell(nbx, nby, nbz);
    CHECK(freshFrom != kNoRoom);
    CHECK(s.zones().dist.at(static_cast<std::uint32_t>(freshFrom) - 1u,
                            static_cast<std::uint32_t>(freshZone) - 1u) !=
          kZoneUnreachable); // маршрут в проём существует

    {
        // Дренаж возможного патча первой фазы (0 ламп — пустой, но флаг
        // взводился): take одноразовый, начинаем с чистого.
        const std::vector<std::uint32_t>* drain = nullptr;
        (void)s.take_light_patch(&drain);

        // Лампа в проёме первого карва; стена в её радиусе — вторая цель.
        giga::game::LightVisLamp lamp;
        lamp.pos = vec3{(static_cast<float>(nbx) + 0.5f) * kCellSize,
                        (static_cast<float>(nby) + 0.5f) * kCellSize,
                        (static_cast<float>(nbz) + 0.5f) * kCellSize};
        lamp.radiusM = 8.0f;
        s.set_light_table(&lamp, 1, 63, 2);
        // ±2 клетки: худшая диагональ 6.9 м < охвата лампы 8+1.7 м — вторая
        // стена гарантированно в зоне затронутости.
        int target2 = -1;
        for (int dz = -2; dz <= 2 && target2 < 0; ++dz)
            for (int dy = -2; dy <= 2 && target2 < 0; ++dy)
                for (int dx = -2; dx <= 2 && target2 < 0; ++dx) {
                    const int cx = wrap_macro(nbx + dx);
                    const int cy = wrap_macro(nby + dy);
                    const int cz = wrap_macro(nbz + dz);
                    const std::size_t ci = macro_index(cx, cy, cz);
                    if (w.grid().masks()[ci].full())
                        target2 = static_cast<int>(ci);
                }
        CHECK(target2 >= 0); // стена рядом с проёмом обязана найтись
        w.grid().clear_cell(target2 % kMacroDim,
                            (target2 / kMacroDim) % kMacroDim,
                            target2 / (kMacroDim * kMacroDim));
        const std::uint32_t dirty2[] = {static_cast<std::uint32_t>(target2)};
        s.patch_carved_cells(w.grid(), dirty2, 1, clock.now());
        const std::uint64_t carve2 = clock.now();

        // Патч обязан свапнуться ДО того, как полный цикл вообще стартует
        // (его дебаунс kRebakeQuietTicks) — иначе он не ужимает окно ничем.
        const std::vector<std::uint32_t>* patched = nullptr;
        std::uint64_t patchTick = 0;
        for (;;) {
            const std::uint64_t t = clock.now();
            s.step(t);
            if (s.take_light_patch(&patched)) {
                patchTick = t;
                break;
            }
            if (t - carve2 > RebakeScheduler::kRebakeQuietTicks) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(patched != nullptr);
        CHECK(patchTick - carve2 <= RebakeScheduler::kRebakeQuietTicks);
        CHECK(!patched->empty());        // лампа увидела вторую дыру
        CHECK(s.light_gen() == s.world_gen());  // свет актуален патчем...
        CHECK(s.baked_gen() < s.world_gen());   // ...а нав ещё ждёт полного цикла

        for (;;) {
            const std::uint64_t t = clock.now();
            s.step(t);
            if (s.baked_gen() == s.world_gen()) break;
            if (t - carve2 > 2u * RebakeScheduler::kRebakeCeilTicks) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(s.baked_gen() == s.world_gen());
        CHECK(s.light_table_baked_tag() == 2);

        const std::uint32_t fullBakes = s.light_full_bakes();
        int target3 = -1;
        for (int dz = -2; dz <= 2 && target3 < 0; ++dz)
            for (int dy = -2; dy <= 2 && target3 < 0; ++dy)
                for (int dx = -2; dx <= 2 && target3 < 0; ++dx) {
                    const int cx = wrap_macro(nbx + dx);
                    const int cy = wrap_macro(nby + dy);
                    const int cz = wrap_macro(nbz + dz);
                    const std::size_t ci = macro_index(cx, cy, cz);
                    if (w.grid().masks()[ci].full())
                        target3 = static_cast<int>(ci);
                }
        CHECK(target3 >= 0);
        w.grid().clear_cell(target3 % kMacroDim,
                            (target3 / kMacroDim) % kMacroDim,
                            target3 / (kMacroDim * kMacroDim));
        const std::uint32_t dirty3[] = {static_cast<std::uint32_t>(target3)};
        s.patch_carved_cells(w.grid(), dirty3, 1, clock.now());
        const std::uint64_t carve3 = clock.now();
        for (;;) {
            const std::uint64_t t = clock.now();
            s.step(t);
            if (s.light_gen() == s.world_gen() &&
                s.baked_gen() == s.world_gen())
                break;
            if (t - carve3 > 2u * RebakeScheduler::kRebakeCeilTicks) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(s.light_gen() == s.world_gen());    // свет актуален...
        CHECK(s.baked_gen() == s.world_gen());    // ...нав доведён...
        CHECK(s.light_full_bakes() == fullBakes); // ...без полного бейка света

        const std::uint64_t genTable = s.world_gen();
        s.set_light_table(&lamp, 1, 63, 3); // смена состава → цикл будет полным
        CHECK(s.world_gen() == genTable + 1);
        const std::uint64_t race0 = clock.now();
        while (!s.baking() &&
               clock.now() - race0 < 4u * RebakeScheduler::kRebakeCeilTicks) {
            s.step(clock.now());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(s.baking()); // полный цикл в полёте, снапшот тега 3 снят
        const std::uint64_t raceGen = s.world_gen();
        s.set_light_table(&lamp, 1, 63, 4); // состав сменился во время полёта
        for (;;) {
            const std::uint64_t t = clock.now();
            s.step(t);
            if (s.baked_gen() == raceGen) break;
            if (t - race0 > 6u * RebakeScheduler::kRebakeCeilTicks) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(s.baked_gen() == raceGen);
        CHECK(s.light_table_baked_tag() == 3); // снапшот, не текущий тег 4
    }
}

void fresh_light_bakes_in_worker() {
    World w;
    generate_floor(w, 0, floor_spec(FloorKind::Padic), 1337u);
    FloorRooms fr;
    rooms_declare(fr, 0, floor_spec(FloorKind::Padic), 1337u);

    // Две лампы в воздухе — пустая таблица дала бы fnv пустоты и гейт,
    // зелёный на чём угодно.
    const LightVisLamp lamps[2] = {
        {vec3{33.0f, 33.0f, 3.0f}, 12.0f, vec3{1.0f, 1.0f, 1.0f}},
        {vec3{97.0f, 97.0f, 3.0f}, 12.0f, vec3{1.0f, 1.0f, 1.0f}},
    };

    // Эталон — синхронный дев-шов.
    std::uint64_t fnvSync = 0;
    {
        RebakeScheduler s;
        s.set_rebake_threads(2);
        s.set_light_table(lamps, 2, 63, 1);
        s.start_fresh(w.grid(), FloorKind::Padic, 0, &fr,
                      w.gravity().regime, /*lightAsync=*/false);
        CHECK(s.take_light_swap()); // свет лёг прямо в кадре входа
        fnvSync = light_vis_fnv(s.light_vis());
        CHECK(s.light_full_bakes() == 1);
        s.cancel();
    }

    // Машинный путь.
    {
        RebakeScheduler s;
        s.set_rebake_threads(2);
        s.set_light_table(lamps, 2, 63, 1);
        s.start_fresh(w.grid(), FloorKind::Padic, 0, &fr,
                      w.gravity().regime, /*lightAsync=*/true);
        CHECK(!s.take_light_swap()); // кадр входа свету ничего не должен
        CHECK(!s.ready());
        TickClock clock;
        bool freshSwap = false;
        while (!freshSwap && clock.now() < 16384u) {
            freshSwap = s.step(clock.now());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(freshSwap);
        CHECK(s.ready());            // створки ждут ровно этот уровень...
        CHECK(s.take_light_swap());  // ...и свет лёг тем же кадром
        CHECK(s.light_full_bakes() == 1);
        CHECK(light_vis_fnv(s.light_vis()) == fnvSync); // бит-в-бит
    }
}

void light_cache_miss_hit_and_invalidation() {
    World w;
    generate_floor(w, 0, floor_spec(FloorKind::Padic), 1337u);

    giga::game::LightVisLamp lamps[2] = {
        {vec3{33.0f, 33.0f, 3.0f}, 12.0f, vec3{1.0f, 1.0f, 1.0f}},
        {vec3{97.0f, 97.0f, 3.0f}, 12.0f, vec3{1.0f, 1.0f, 1.0f}},
    };
    constexpr std::uint32_t kSlots = 63u;

    struct MemLightCache {
        std::unordered_map<std::uint64_t, std::vector<std::uint8_t>> blobs;
        int loadCalls = 0;
        int loadHits = 0;
        int storeCalls = 0;
        std::uint64_t lastLoadKey = 0;
        std::uint64_t lastStoreKey = 0;
    } cache;

    auto loadFn = [&cache](std::uint64_t key,
                           giga::game::LightVisBake& out) -> bool {
        ++cache.loadCalls;
        cache.lastLoadKey = key;
        const auto it = cache.blobs.find(key);
        if (it == cache.blobs.end()) return false;
        const bool ok = giga::game::light_vis_cache_decode(
            it->second.data(), it->second.size(), key, out);
        if (ok) ++cache.loadHits;
        return ok;
    };
    auto storeFn = [&cache](std::uint64_t key,
                            const giga::game::LightVisBake& bake) {
        ++cache.storeCalls;
        cache.lastStoreKey = key;
        std::vector<std::uint8_t> encoded;
        giga::game::light_vis_cache_encode(bake, key, encoded);
        cache.blobs[key] = std::move(encoded);
    };

    auto waitFresh = [](RebakeScheduler& sched) -> bool {
        TickClock clock;
        bool swapped = false;
        while (!swapped && clock.now() < 16384u) {
            swapped = sched.step(clock.now());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return swapped;
    };

    // 1. First start_fresh: cache MISS -> bakes light and invokes store once.
    std::uint64_t key1 = 0;
    std::vector<std::uint32_t> cells1;
    std::uint64_t fnv1 = 0;
    std::uint32_t lit1 = 0;
    std::uint32_t max1 = 0;
    float rMax1 = 0.0f;
    {
        RebakeScheduler s1;
        s1.set_rebake_threads(2);
        s1.set_light_table(lamps, 2, kSlots, 1);
        s1.set_light_cache(loadFn, storeFn);
        s1.start_fresh(w.grid(), FloorKind::Padic, 0, nullptr,
                       w.gravity().regime, /*lightAsync=*/false);
        CHECK(waitFresh(s1));
        CHECK(s1.take_light_swap());
        CHECK(s1.light_full_bakes() == 1u);
        CHECK(cache.loadCalls == 1);
        CHECK(cache.loadHits == 0);
        CHECK(cache.storeCalls == 1);
        CHECK(cache.blobs.size() == 1u);
        CHECK(cache.lastLoadKey == cache.lastStoreKey);
        const auto it1 = cache.blobs.find(cache.lastStoreKey);
        CHECK(it1 != cache.blobs.end() && !it1->second.empty());
        CHECK(s1.light_vis().valid());
        CHECK(s1.light_vis().litCells > 0u);

        key1 = cache.lastStoreKey;
        cells1 = s1.light_vis().cells;
        fnv1 = giga::game::light_vis_fnv(s1.light_vis());
        lit1 = s1.light_vis().litCells;
        max1 = s1.light_vis().maxPerCell;
        rMax1 = s1.light_vis().rMaxM;
    }

    // 2. Second start_fresh on a fresh scheduler with identical world & lamps:
    //    cache HIT -> store not called, bake skipped, lightVis_ bitwise equal.
    RebakeScheduler s2;
    s2.set_rebake_threads(2);
    s2.set_light_table(lamps, 2, kSlots, 1);
    s2.set_light_cache(loadFn, storeFn);
    s2.start_fresh(w.grid(), FloorKind::Padic, 0, nullptr,
                   w.gravity().regime, /*lightAsync=*/false);
    CHECK(waitFresh(s2));
    CHECK(s2.take_light_swap());
    CHECK(s2.light_full_bakes() == 0u);
    CHECK(cache.loadCalls == 2);
    CHECK(cache.loadHits == 1);
    CHECK(cache.storeCalls == 1);
    CHECK(cache.lastLoadKey == key1);
    CHECK(s2.light_vis().cells.size() == cells1.size());
    CHECK(std::memcmp(s2.light_vis().cells.data(), cells1.data(),
                      cells1.size() * sizeof(std::uint32_t)) == 0);
    CHECK(giga::game::light_vis_fnv(s2.light_vis()) == fnv1);
    CHECK(s2.light_vis().litCells == lit1);
    CHECK(s2.light_vis().maxPerCell == max1);
    CHECK(s2.light_vis().rMaxM == rMax1);

    {
        RebakeScheduler sAsync;
        sAsync.set_rebake_threads(2);
        sAsync.set_light_table(lamps, 2, kSlots, 1);
        sAsync.set_light_cache(loadFn, storeFn);
        sAsync.start_fresh(w.grid(), FloorKind::Padic, 0, nullptr,
                           w.gravity().regime, /*lightAsync=*/true);
        CHECK(!sAsync.take_light_swap());
        CHECK(waitFresh(sAsync));
        CHECK(sAsync.take_light_swap());
        CHECK(sAsync.light_full_bakes() == 0u);
        CHECK(cache.loadCalls == 3);
        CHECK(cache.loadHits == 2);
        CHECK(cache.storeCalls == 1);
        CHECK(cache.lastLoadKey == key1);
        CHECK(sAsync.light_vis().cells.size() == cells1.size());
        CHECK(std::memcmp(sAsync.light_vis().cells.data(), cells1.data(),
                          cells1.size() * sizeof(std::uint32_t)) == 0);
        CHECK(giga::game::light_vis_fnv(sAsync.light_vis()) == fnv1);
    }

    // 4. Third start_fresh with mutated geometry -> different key, MISS + store.
    const CellType wasType = w.grid().cell(17, 16, 1);
    if (wasType == kCellAir) w.grid().fill_cell(17, 16, 1, CellType{3});
    else w.grid().clear_cell(17, 16, 1);

    s2.start_fresh(w.grid(), FloorKind::Padic, 0, nullptr,
                   w.gravity().regime, /*lightAsync=*/false);
    CHECK(waitFresh(s2));
    CHECK(s2.take_light_swap());
    CHECK(s2.light_full_bakes() == 1u);
    CHECK(cache.loadCalls == 4);
    CHECK(cache.loadHits == 2);
    CHECK(cache.storeCalls == 2);
    CHECK(cache.lastLoadKey != key1);
    CHECK(cache.lastStoreKey == cache.lastLoadKey);
    CHECK(cache.blobs.size() == 2u);
    const std::uint64_t keyGeom = cache.lastStoreKey;
    const auto it2 = cache.blobs.find(keyGeom);
    CHECK(it2 != cache.blobs.end() && !it2->second.empty());

    // 5. Mutated emitter -> another distinct key, MISS + store.
    lamps[0].radiusM = 16.0f;
    s2.set_light_table(lamps, 2, kSlots, 2);
    s2.start_fresh(w.grid(), FloorKind::Padic, 0, nullptr,
                   w.gravity().regime, /*lightAsync=*/false);
    CHECK(waitFresh(s2));
    CHECK(s2.take_light_swap());
    CHECK(s2.light_full_bakes() == 2u);
    CHECK(cache.loadCalls == 5);
    CHECK(cache.loadHits == 2);
    CHECK(cache.storeCalls == 3);
    CHECK(cache.lastLoadKey != key1);
    CHECK(cache.lastLoadKey != keyGeom);
    CHECK(cache.lastStoreKey == cache.lastLoadKey);
    CHECK(cache.blobs.size() == 3u);
}

void network_system_end_to_end() {
    World w;
    for (int x = 10; x <= 13; ++x) w.grid().fill_cell(x, 10, 5, material_row("concrete"));
    w.grid().fill_cell(11, 11, 5, material_row("concrete"));
    w.grid().fill_cell(12, 11, 5, material_row("concrete"));

    SubMask pipeMask{};
    for (int sz = 3; sz <= 6; ++sz) pipeMask.set(sub_bit(3, 3, sz));
    for (int x = 20; x <= 22; ++x) w.grid().fill_cell(x, 20, 5, material_row("pipe_metal"));
    w.grid().fill_cell(127, 30, 5, material_row("pipe_metal"));
    w.grid().fill_cell(0, 30, 5, material_row("pipe_metal"));
    w.grid().fill_cell(40, 40, 5, material_row("concrete"));
    w.grid().fill_cell(41, 40, 5, material_row("concrete"));

    NetworkTopology topo;
    for (int x = 10; x <= 13; ++x)
        network_add_route_cell(topo, NetworkDomain::Power, x, 10, 5);
    const std::uint16_t srcPower =
        network_add_source(topo, NetworkDomain::Power, 10, 10, 5);
    network_set_source_phases(topo, srcPower, 100u, 60u, 25u, 0u, 0u);
    const std::uint16_t swPower =
        network_add_switch(topo, NetworkDomain::Power, 12, 10, 5, true, 77u);
    network_add_consumer(topo, NetworkDomain::Power, 13, 10, 5, 99u);
    network_add_consumer(topo, NetworkDomain::Power, 14, 10, 5, 100u);

    for (int x = 20; x <= 22; ++x)
        network_add_route_mask(topo, NetworkDomain::Water, x, 20, 5, pipeMask);
    network_add_source(topo, NetworkDomain::Water, 20, 20, 5);
    network_add_consumer(topo, NetworkDomain::Water, 22, 20, 5, 101u);

    network_add_route_cell(topo, NetworkDomain::Gas, 127, 30, 5);
    network_add_route_cell(topo, NetworkDomain::Gas, 0, 30, 5);
    network_add_source(topo, NetworkDomain::Gas, 127, 30, 5);

    network_add_route_cell(topo, NetworkDomain::Vent, 40, 40, 5);
    network_add_route_cell(topo, NetworkDomain::Vent, 41, 40, 5);
    network_add_source(topo, NetworkDomain::Vent, 40, 40, 5);
    network_add_consumer(topo, NetworkDomain::Vent, 41, 40, 5, 102u);

    FloorRooms fr;
    rooms_reset(fr);
    const RoomBox rbA{10, 10, 6, 12, 12, 8};
    const RoomBox rbB{12, 10, 6, 14, 12, 8};
    room_declare(fr, &rbA, 1, 0, 0);
    room_declare(fr, &rbB, 1, 0, 0);

    RebakeScheduler s;
    s.set_rebake_threads(2);
    s.start_fresh(w.grid(), FloorKind::Padic, 0, &fr, w.gravity().regime,
                  false, nullptr, &topo);

    TickClock clock;
    bool freshSwap = false;
    while (!freshSwap && clock.now() < 16384u) {
        freshSwap = s.step(clock.now());
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(freshSwap);
    const NetworkField* nf = s.network();
    CHECK(nf != nullptr && nf->built());
    CHECK(nf->has_domain(NetworkDomain::Power));
    CHECK(nf->has_domain(NetworkDomain::Water));
    CHECK(nf->has_domain(NetworkDomain::Gas));
    CHECK(nf->has_domain(NetworkDomain::Vent));
    CHECK(nf->sourceCount == 4u);
    const std::uint64_t ep0 = nf->epoch;
    CHECK(ep0 > 0u);
    CHECK(network_cell_powered(*nf, NetworkDomain::Power, 13, 10, 5, 0u));
    CHECK(network_cell_powered(*nf, NetworkDomain::Water, 22, 20, 5, 0u));
    CHECK(network_cell_powered(*nf, NetworkDomain::Gas, 0, 30, 5, 0u));
    CHECK(network_cell_powered(*nf, NetworkDomain::Vent, 41, 40, 5, 0u));

    const float nanF = std::numeric_limits<float>::quiet_NaN();
    const vec3 nanPos{nanF, 10.5f * kCellSize, 5.5f * kCellSize};
    CHECK(network_pos_level(*nf, NetworkDomain::Power, nanPos, 0u) == 0u);
    CHECK(network_pos_level_01(*nf, NetworkDomain::Power, nanPos, 0u) == 0.0f);
    CHECK(network_find_switch_near(*nf, nanPos, 2.5f) == kNoNetworkNode);
    const vec3 swPos{12.5f * kCellSize, 10.5f * kCellSize, 5.5f * kCellSize};
    CHECK(network_find_switch_near(*nf, swPos, 2.5f) == swPower);
    CHECK(network_find_switch_near(*nf, swPos, nanF) == kNoNetworkNode);

    Registry reg;
    const LayerId layer = 0;
    const Entity lampEnt = reg.create();
    reg.emplace<Transform>(lampEnt,
                           Transform{vec3{13.5f * kCellSize, 10.5f * kCellSize,
                                          5.5f * kCellSize},
                                     layer});
    reg.emplace<StaticPropTag>(lampEnt);
    attach_prop_light(reg, lampEnt, light_row("bare_bulb"));
    reg.get<PropLight>(lampEnt).slot = 0u;

    LampTable lampTable;
    lampTable.lamps.resize(1u);
    lampTable.base.assign(1u, 0.0f);

    const std::uint64_t tick0 = 0u;
    const std::uint64_t tick1 = kLightPhaseTicks;
    const std::uint64_t tick2 = 2u * kLightPhaseTicks;
    const std::uint64_t tick3 = 3u * kLightPhaseTicks;

    lamp_levels_step(reg, layer, lampTable, s.network(), tick0);
    const float lv0 = lampTable.level[0];
    CHECK(lv0 > 1.7f);
    lamp_levels_step(reg, layer, lampTable, s.network(), tick1);
    const float lv1 = lampTable.level[0];
    CHECK(lv1 > 0.0f && lv1 < lv0);
    lamp_levels_step(reg, layer, lampTable, s.network(), tick2);
    const float lv2 = lampTable.level[0];
    CHECK(lv2 > 0.0f && lv2 < lv1);
    lamp_levels_step(reg, layer, lampTable, s.network(), tick3);
    CHECK(lampTable.level[0] == 0.0f);

    Doors testDoors;
    MaskGroup hermDoor;
    hermDoor.props = kMaskDoor | kMaskHermetic;
    hermDoor.mat = material_row("door_steel");
    hermDoor.mechanism = 0u;
    SubMask leaf{};
    leaf.set(sub_bit(0, 2, 2));
    hermDoor.cells.push_back(
        MaskCell{static_cast<std::uint32_t>(macro_index(14, 10, 5)), leaf});
    hermDoor.centre = vec3{14.5f * kCellSize, 10.5f * kCellSize, 5.5f * kCellSize};
    testDoors.list.push_back(hermDoor);
    MaskGroup hermZone;
    hermZone.props = kMaskShield;
    hermZone.cells.push_back(
        MaskCell{static_cast<std::uint32_t>(macro_index(14, 10, 5)), leaf});
    w.masks().groups.push_back(hermZone);
    w.masks().rebuild_shield_cache();
    std::vector<std::uint32_t> doorDirtyTest;
    door_close(w, testDoors.list[0], reg, layer, doorDirtyTest);

    const CabinCell cabinCell{14u, 10u, 5u};

    CHECK(s.set_network_node_enabled(swPower, false, tick0));
    const std::uint64_t ep1 = s.network()->epoch;
    CHECK(ep1 > ep0);
    CHECK(!network_cell_powered(*s.network(), NetworkDomain::Power, 13, 10, 5, tick0));
    lamp_levels_step(reg, layer, lampTable, s.network(), tick0);
    CHECK(lampTable.level[0] == 0.0f);
    CHECK(!elevator_cabin_powered(s.network(), cabinCell, tick0));
    CHECK(door_closed(w, testDoors.list[0]));
    CHECK(!door_toggle_at(w, testDoors, 0u, reg, layer, doorDirtyTest,
                          s.network(), tick0));
    CHECK(door_closed(w, testDoors.list[0]));

    CHECK(s.set_network_node_enabled(swPower, true, tick0));
    const std::uint64_t ep2 = s.network()->epoch;
    CHECK(ep2 > ep1);
    CHECK(elevator_cabin_powered(s.network(), cabinCell, tick0));
    CHECK(door_toggle_at(w, testDoors, 0u, reg, layer, doorDirtyTest,
                         s.network(), tick0));
    CHECK(!door_closed(w, testDoors.list[0]));
    lamp_levels_step(reg, layer, lampTable, s.network(), tick0);
    CHECK(lampTable.level[0] > 1.7f);
    CHECK(elevator_cabin_powered(nullptr, cabinCell, tick0));

    NetworkOutage drainOut[8]{};
    (void)network_take_outages(*s.network_mut(), drainOut, 8u);

    const std::uint32_t unrelatedCi =
        static_cast<std::uint32_t>(macro_index(11, 11, 5));
    w.grid().clear_cell(11, 11, 5);
    s.patch_carved_cells(w.grid(), &unrelatedCi, 1u, tick0);
    CHECK(s.network()->epoch == ep2);
    CHECK(network_cell_powered(*s.network(), NetworkDomain::Power, 13, 10, 5, tick0));

    const std::uint32_t cutCi =
        static_cast<std::uint32_t>(macro_index(11, 10, 5));
    w.grid().clear_cell(11, 10, 5);
    s.patch_carved_cells(w.grid(), &cutCi, 1u, tick0);
    const std::uint64_t ep3 = s.network()->epoch;
    CHECK(ep3 > ep2);
    CHECK(network_cell_powered(*s.network(), NetworkDomain::Power, 10, 10, 5, tick0));
    CHECK(!network_cell_powered(*s.network(), NetworkDomain::Power, 13, 10, 5, tick0));
    lamp_levels_step(reg, layer, lampTable, s.network(), tick0);
    CHECK(lampTable.level[0] == 0.0f);

    NetworkOutage outages[8]{};
    const std::size_t outageGot =
        network_take_outages(*s.network_mut(), outages, 8u);
    CHECK(outageGot >= 1u);

    NetworkBreach breaches[8]{};
    const std::size_t cutBreachGot =
        network_take_breaches(*s.network_mut(), breaches, 8u);
    CHECK(cutBreachGot == 1u);
    CHECK(breaches[0].ci == cutCi);
    CHECK(breaches[0].breachMode ==
          static_cast<std::uint8_t>(NetworkBreachMode::Cut));

    const std::uint32_t pipeCi =
        static_cast<std::uint32_t>(macro_index(21, 20, 5));
    const std::uint32_t waterBefore = medium_level_at(w, pipeCi) & 0xFFFFu;
    w.grid().clear_cell(21, 20, 5);
    s.patch_carved_cells(w.grid(), &pipeCi, 1u, tick0);
    const std::uint64_t ep4 = s.network()->epoch;
    CHECK(ep4 > ep3);
    CHECK(!network_cell_powered(*s.network(), NetworkDomain::Water, 22, 20, 5, tick0));
    const std::size_t waterBreachGot =
        network_take_breaches(*s.network_mut(), breaches, 8u);
    CHECK(waterBreachGot == 1u);
    CHECK(breaches[0].ci == pipeCi);
    CHECK(breaches[0].domain == static_cast<std::uint8_t>(NetworkDomain::Water));
    CHECK(breaches[0].breachMode ==
          static_cast<std::uint8_t>(NetworkBreachMode::Leak));
    CHECK(breaches[0].material == material_row("water"));
    CHECK(breaches[0].atomsPerSec > 0u);

    int bx = 0;
    int by = 0;
    int bz = 0;
    network_cell_coords(breaches[0].ci, bx, by, bz);
    const vec3 leakPos{(static_cast<float>(bx) + 0.5f) * kCellSize,
                       (static_cast<float>(by) + 0.5f) * kCellSize,
                       (static_cast<float>(bz) + 0.5f) * kCellSize};
    std::vector<std::uint32_t> pourDirty;
    const int poured = pour_matter(w, leakPos, breaches[0].material,
                                   static_cast<int>(breaches[0].atomsPerSec),
                                   pourDirty);
    CHECK(poured > 0);
    CHECK(!pourDirty.empty());
    CHECK((medium_level_at(w, pipeCi) & 0xFFFFu) > waterBefore);

    const std::uint32_t rebakeCi =
        static_cast<std::uint32_t>(macro_index(12, 11, 5));
    w.grid().clear_cell(12, 11, 5);
    s.patch_carved_cells(w.grid(), &rebakeCi, 1u, clock.now());
    const std::uint64_t rbStart = clock.now();
    for (;;) {
        const std::uint64_t t = clock.now();
        s.step(t);
        if (s.baked_gen() == s.world_gen()) break;
        if (t - rbStart > 2u * RebakeScheduler::kRebakeCeilTicks) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(s.baked_gen() == s.world_gen());
    CHECK(s.network() != nullptr && s.network()->built());

    s.start_fresh(w.grid(), FloorKind::Padic, 0, nullptr, w.gravity().regime);
    bool freshSwap2 = false;
    const std::uint64_t clrStart = clock.now();
    while (!freshSwap2 && clock.now() - clrStart < 16384u) {
        freshSwap2 = s.step(clock.now());
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(freshSwap2);
    CHECK(s.network() == nullptr ||
          (!s.network()->built() && s.network()->bytes() == 0u));
}

// Форма Б24/Р10, главный критерий пробы: карв субвокселя с атомом маски рвёт
// маршрут — поле за разрывом обнуляется, лампа гаснет.
void network_mask_carve_lamp_goes_dark() {
    World w;
    for (int x = 10; x <= 14; ++x)
        w.grid().fill_cell(x, 10, 5, material_row("concrete"));

    NetworkTopology topo;
    // Маршрут — маска: разрешены атомы клетки на момент прокладки (как кладёт
    // padic); карв любого из них снимает бит и рвёт маршрут.
    for (int x = 10; x <= 14; ++x)
        network_add_route_mask(topo, NetworkDomain::Power, x, 10, 5,
                               w.grid().mask(x, 10, 5));
    // Магистраль — source с бесконечной ёмкостью; consumer — пустой (0).
    const std::uint16_t srcId =
        network_add_source(topo, NetworkDomain::Power, 10, 10, 5);
    CHECK(srcId != kNoNetworkNode);
    CHECK(topo.nodes[srcId].capacity == kCapInfinite);
    const std::uint16_t consId =
        network_add_consumer(topo, NetworkDomain::Power, 14, 10, 5, 99u);
    CHECK(consId != kNoNetworkNode);
    CHECK(topo.nodes[consId].capacity == 0u);
    // Закрытый словарь рода узла — слова владельца: 0=source, 1=consumer, 2=switch.
    CHECK(static_cast<std::uint8_t>(NetworkNodeKind::Source) == 0u);
    CHECK(static_cast<std::uint8_t>(NetworkNodeKind::Consumer) == 1u);
    CHECK(static_cast<std::uint8_t>(NetworkNodeKind::Switch) == 2u);

    NetworkField field;
    bake_network_field(topo, w.grid(), field);
    CHECK(field.built());
    CHECK(network_cell_powered(field, NetworkDomain::Power, 14, 10, 5, 0u));

    Registry reg;
    const LayerId layer = 0;
    const Entity lampEnt = reg.create();
    reg.emplace<Transform>(lampEnt,
                           Transform{vec3{14.5f * kCellSize, 10.5f * kCellSize,
                                          5.5f * kCellSize},
                                     layer});
    reg.emplace<StaticPropTag>(lampEnt);
    attach_prop_light(reg, lampEnt, light_row("bare_bulb"));
    reg.get<PropLight>(lampEnt).slot = 0u;

    LampTable lampTable;
    lampTable.lamps.resize(1u);
    lampTable.base.assign(1u, 0.0f);
    lamp_levels_step(reg, layer, lampTable, &field, 0u);
    CHECK(lampTable.level[0] > 0.0f);

    // Карв одного атома маски в промежуточной клетке — маршрут рвётся.
    const std::uint32_t ci12 = macro_index(12, 10, 5);
    w.grid().masks_mut()[ci12].clear(sub_bit(3, 3, 3));
    CHECK(network_patch_cells(field, w.grid(), &ci12, 1u, 0u, false) != 0ull);
    CHECK(!network_cell_powered(field, NetworkDomain::Power, 14, 10, 5, 0u));

    // Лампа за разрывом погасла.
    lamp_levels_step(reg, layer, lampTable, &field, 0u);
    CHECK(lampTable.level[0] == 0.0f);
}

} // namespace rebake_test

void test_rebake_all() {
    rebake_test::sla_holds_on_a_real_floor();
    rebake_test::fresh_light_bakes_in_worker();
    rebake_test::light_cache_miss_hit_and_invalidation();
    rebake_test::network_system_end_to_end();
    rebake_test::network_mask_carve_lamp_goes_dark();
}
