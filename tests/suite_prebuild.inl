#include <atomic>
#include <chrono>
#include <functional>
#include <thread>
#include <vector>

#include "game/floor_gen.h"
#include "game/floor_spec.h"
#include "game/floor_stream.h"
#include "game/rebake.h"
#include "game/save.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/world.h"

namespace prebuild_test {

// Всё, что обязано совпасть между двумя путями загрузки одного этажа.
struct PathResult {
    std::vector<std::uint8_t> snap; // snapshot_floor построенного мира
    NpcId player = kInvalidNpc;     // кого путь назначил игроком
    NpcId poolCount = 0;            // численность пула после сидинга
    std::size_t antInstances = 0;   // антураж по счётчикам (бейк детерминирован)
    std::size_t antWires = 0;
    std::size_t antCloths = 0;
    std::uint32_t pipeCells = 0;
};

PathResult run_path(bool viaPrebuild, int number, std::uint32_t seed,
                    const std::vector<std::uint8_t>* restoreFile,
                    std::atomic<bool>* hookOnOtherThread) {
    Registry ecs;
    NpcPool pool;
    pool.init();
    FloorRegistry reg;
    LevelStack stack;
    FloorStreamer stream;
    stream.init(stack, /*keepRadius=*/0);
    CHECK(stream.add_module(reg, number, FloorKind::Padic, seed) !=
          kInvalidModule);

    const std::thread::id mainId = std::this_thread::get_id();
    if (restoreFile != nullptr) {
        stream.set_floor_restore(
            [restoreFile, hookOnOtherThread, mainId](World& w, int /*floor*/) {
                if (hookOnOtherThread != nullptr)
                    hookOnOtherThread->store(std::this_thread::get_id() !=
                                             mainId);
                return floor_file_read(restoreFile->data(),
                                       restoreFile->size(), w);
            });
    }

    NpcId playerId = kInvalidNpc;
    LoadResult r;
    if (!viaPrebuild) {
        r = stream.ensure_loaded(stack, reg, ecs, pool, number, playerId);
    } else {
        std::function<void()> job;
        CHECK(stream.prebuild_begin(stack, reg, number, job));
        CHECK(stream.prebuild_floor() == number);
        // Один Prebuild за раз: второй begin в полёте обязан отказать.
        std::function<void()> job2;
        CHECK(!stream.prebuild_begin(stack, reg, number, job2));

        RebakeScheduler sched;
        sched.start_prebuild(std::move(job));
        CHECK(sched.baking());
        bool done = false;
        const auto t0 = std::chrono::steady_clock::now();
        while (!done && std::chrono::steady_clock::now() - t0 <
                            std::chrono::seconds(120)) {
            const std::uint64_t tick =
                static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - t0)
                        .count()) /
                8u;
            sched.step(tick);
            done = sched.take_prebuilt();
            if (!done)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(done);
        r = stream.prebuild_finish(stack, reg, ecs, pool, playerId);
        CHECK(stream.prebuild_floor() == FloorRegistry::kNoFloor);
    }

    CHECK(r.layer != kInvalidLayer);
    CHECK(r.player != entt::null); // свежий пул: путь обязан назначить игрока

    PathResult out;
    snapshot_floor(stack.layer(r.layer), number, out.snap);
    out.player = playerId;
    out.poolCount = pool.count();
    const AntourageBake* ab = stream.antourage_at_layer(reg, r.layer);
    CHECK(ab != nullptr);
    if (ab != nullptr) {
        out.antInstances = ab->instances.size();
        out.antWires = ab->wires.size();
        out.antCloths = ab->cloths.size();
        out.pipeCells = ab->pipeCells;
    }
    const giga::FloorFrontierStats again =
        giga::floor_open_frontier(stack.layer(r.layer));
    CHECK(again.sources > 0);
    CHECK(again.pages == 0);
    return out;
}

void paths_agree(const PathResult& a, const PathResult& b) {
    CHECK(a.snap == b.snap); // мир байт в байт: типы, маски, страницы
    CHECK(a.player == b.player);
    CHECK(a.poolCount == b.poolCount);
    CHECK(a.antInstances == b.antInstances);
    CHECK(a.antWires == b.antWires);
    CHECK(a.antCloths == b.antCloths);
    CHECK(a.pipeCells == b.pipeCells);
}

// Гарантия 1: generate-ветка бит-в-бит между путями.
void generate_branch_bit_identical() {
    const PathResult sync =
        run_path(/*viaPrebuild=*/false, /*number=*/0, 1234u, nullptr, nullptr);
    const PathResult pre =
        run_path(/*viaPrebuild=*/true, /*number=*/0, 1234u, nullptr, nullptr);
    paths_agree(sync, pre);
}

// Гарантия 2: restore-ветка бит-в-бит, и у Prebuild её исполняет ВОРКЕР.
void restore_branch_bit_identical_and_on_worker() {
    std::vector<std::uint8_t> file;
    {
        World src;
        generate_floor(src, /*number=*/2, floor_spec(FloorKind::Padic),
                       777u);
        std::vector<std::uint8_t> pristine;
        snapshot_floor(src, 2, pristine);
        const auto& masks = src.grid().masks();
        int carved = -1;
        for (std::size_t i = 0; i < kMacroCells && carved < 0; ++i) {
            if (!masks[i].full()) continue;
            const int x = static_cast<int>(i % kMacroDim);
            const int y = static_cast<int>((i / kMacroDim) % kMacroDim);
            const int z = static_cast<int>(i / (kMacroDim * kMacroDim));
            src.grid().clear_cell(x, y, z);
            carved = static_cast<int>(i);
        }
        CHECK(carved >= 0);
        std::vector<std::uint8_t> mutated;
        snapshot_floor(src, 2, mutated);
        CHECK(mutated != pristine); // мутация видна снимку — эталон честен
        floor_file_write(src, 2, file);
    }

    std::atomic<bool> syncHookOnOther{true};  // обязан стать false (main)
    std::atomic<bool> preHookOnOther{false};  // обязан стать true (воркер)
    const PathResult sync = run_path(/*viaPrebuild=*/false, /*number=*/2, 777u,
                                     &file, &syncHookOnOther);
    const PathResult pre = run_path(/*viaPrebuild=*/true, /*number=*/2, 777u,
                                    &file, &preHookOnOther);
    paths_agree(sync, pre);
    CHECK(!syncHookOnOther.load()); // ensure_loaded читает снимок на main
    CHECK(preHookOnOther.load());   // Prebuild читает снимок ВОРКЕРОМ
}

// Гарантия 3: протокол отмены — на обеих сторонах шва.
void cancel_protocol() {
    Registry ecs;
    NpcPool pool;
    pool.init();
    FloorRegistry reg;
    LevelStack stack;
    FloorStreamer stream;
    stream.init(stack, /*keepRadius=*/0);
    CHECK(stream.add_module(reg, 0, FloorKind::Padic, 42u) !=
          kInvalidModule);

    // Сторона стримера: cancel возвращает слот — begin после него живёт, и
    // обычная загрузка тоже (слотов снова два).
    std::function<void()> job;
    CHECK(stream.prebuild_begin(stack, reg, 0, job));
    stream.prebuild_cancel();
    CHECK(stream.prebuild_floor() == FloorRegistry::kNoFloor);
    std::function<void()> job2;
    CHECK(stream.prebuild_begin(stack, reg, 0, job2));
    stream.prebuild_cancel();
    NpcId playerId = kInvalidNpc;
    LoadResult r = stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
    CHECK(r.layer != kInvalidLayer);

    // Сторона планировщика: отменённый Prebuild никогда не отдаёт
    // take_prebuilt() — задание неделимо, доработает и будет выброшено.
    stream.unload(stack, reg, ecs, pool, 0);
    std::function<void()> job3;
    CHECK(stream.prebuild_begin(stack, reg, 0, job3));
    RebakeScheduler sched;
    sched.start_prebuild(std::move(job3));
    sched.cancel();
    bool sawPrebuilt = false;
    const auto t0 = std::chrono::steady_clock::now();
    while (sched.baking() && std::chrono::steady_clock::now() - t0 <
                                 std::chrono::seconds(120)) {
        sched.step(/*simTick=*/0);
        sawPrebuilt = sawPrebuilt || sched.take_prebuilt();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(!sched.baking());
    CHECK(!sawPrebuilt);
    stream.prebuild_cancel(); // мусорный World выбрасывается со слотом
    CHECK(stream.prebuild_floor() == FloorRegistry::kNoFloor);
}

} // namespace prebuild_test

static void test_prebuild_all() {
    prebuild_test::generate_branch_bit_identical();
    prebuild_test::restore_branch_bit_identical_and_on_worker();
    prebuild_test::cancel_protocol();
    std::printf("prebuild suite done\n");
}
