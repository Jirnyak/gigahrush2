#include "game/rebake.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include "game/embody.h"
#include "world/destruct.h"
#include "world/macro_grid.h"
#include "world/world.h"

namespace giga::game {

namespace {
inline float ms_between(std::chrono::steady_clock::time_point a,
                        std::chrono::steady_clock::time_point b) {
    return std::chrono::duration<float, std::milli>(b - a).count();
}

void release_network_field(NetworkField& f) {
    NetworkField empty{};
    std::swap(f, empty);
}

void release_network_topology(NetworkTopology& t) {
    NetworkTopology empty{};
    std::swap(t, empty);
}

void preserve_network_facts(const NetworkField& from, NetworkField& to) {
    to.breaches = from.breaches;
    to.breachCount = from.breachCount;
    to.totalBreaches = from.totalBreaches;
    to.outages = from.outages;
    to.outageCount = from.outageCount;
    to.totalOutages = from.totalOutages;
}

void sync_network_node_states(const NetworkTopology& liveTopo,
                              NetworkField& target, std::uint64_t simTick) {
    const std::size_t n =
        liveTopo.nodes.size() < target.nodes.size() ? liveTopo.nodes.size()
                                                    : target.nodes.size();
    for (std::size_t i = 0; i < n; ++i) {
        if (target.nodes[i].enabled != liveTopo.nodes[i].enabled)
            network_set_node_enabled(target, static_cast<std::uint16_t>(i),
                                     liveTopo.nodes[i].enabled != 0u, simTick);
    }
}

} // namespace

RebakeScheduler::RebakeScheduler() {
    // max(2, hw/2) — вывод в заголовке у set_rebake_threads.
    int hw = static_cast<int>(std::thread::hardware_concurrency());
    if (hw < 1) hw = 1;
    rebakeThreads_ = hw / 2 < 2 ? 2 : hw / 2;
}

RebakeScheduler::~RebakeScheduler() {
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
}

void RebakeScheduler::join_worker() {
    if (worker_.joinable()) worker_.join();
    running_ = false;
}

void RebakeScheduler::set_light_table(const LightVisLamp* lamps, std::size_t n,
                                      std::uint32_t slots,
                                      std::uint32_t tableGen) {
    lampsLive_.assign(lamps, lamps + n);
    lightSlots_ = slots;
    lightTableTag_ = tableGen;
    // Состав таблицы изменился (рождение/смерть лампы) — следующий
    // Rebake-цикл обязан печь свет ПОЛНОСТЬЮ (форма: слоты).
    ++lightTableGen_;
    // ...и этот цикл обязан СЛУЧИТЬСЯ: таблица ламп — такой же вход бейка,
    // как клетки, поэтому её смена поднимает поколение мира сама.
    ++worldGen_;
}

void RebakeScheduler::sync_shadow() {
    if (shadowGrid_ == nullptr || liveGrid_ == nullptr) return;
    const std::vector<SubMask>& masks = liveGrid_->masks();
    const std::vector<CellType>& types = liveGrid_->types();
    for (std::uint32_t idx : carvedSinceLight_) {
        const int x = static_cast<int>(idx % kMacroDim);
        const int y = static_cast<int>((idx / kMacroDim) % kMacroDim);
        const int z = static_cast<int>(idx / (kMacroDim * kMacroDim));
        shadowGrid_->mask(x, y, z) = masks[idx];
        shadowGrid_->set_cell(x, y, z, types[idx]);
    }
}

void RebakeScheduler::start_light_patch() {
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
    discard_pending();
    cancel_.store(false, std::memory_order_relaxed);

    const auto tSnap = std::chrono::steady_clock::now();
    sync_shadow();
    snapCopyMs_ = ms_between(tSnap, std::chrono::steady_clock::now());
    carvedSnap_ = std::move(carvedSinceLight_);
    carvedSinceLight_.clear();
    std::sort(carvedSnap_.begin(), carvedSnap_.end());
    carvedSnap_.erase(std::unique(carvedSnap_.begin(), carvedSnap_.end()),
                      carvedSnap_.end());
    lampsSnap_ = lampsLive_;
    lightSlotsSnap_ = lightSlots_;
    snapGen_ = worldGen_;

    running_ = true;
    mode_ = Mode::LightPatch;
    const int threads = rebakeThreads_;
    worker_ = std::thread([this, threads]() {
        if (shadowGrid_ != nullptr && !cancel_.load(std::memory_order_relaxed))
            bake_light_visibility_patch(*shadowGrid_, lampsSnap_.data(),
                                        lampsSnap_.size(), carvedSnap_.data(),
                                        carvedSnap_.size(), pendingPatch_,
                                        threads, &cancel_);
        exited_.store(true, std::memory_order_release);
    });
}

void RebakeScheduler::start_network_bake() {
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
    discard_pending();
    cancel_.store(false, std::memory_order_relaxed);

    sync_shadow();
    networkTopoWorkerSnap_ = networkTopo_;
    haveNetworkSnap_ = haveNetwork_;
    networkTopoGenSnap_ = networkTopoGen_;

    running_ = true;
    mode_ = Mode::NetworkBake;
    worker_ = std::thread([this]() {
        using clock = std::chrono::steady_clock;
        const auto tn0 = clock::now();
        if (haveNetworkSnap_ && !cancel_.load(std::memory_order_relaxed) &&
            shadowGrid_ != nullptr)
            game::bake_network_field(networkTopoWorkerSnap_, *shadowGrid_,
                                     pendingNetwork_);
        const auto tn1 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed))
            pendingNetworkMs_ = ms_between(tn0, tn1);
        exited_.store(true, std::memory_order_release);
    });
}

void RebakeScheduler::discard_pending() {
    zonesPending_ = ZoneNav{};
    soundFieldPending_ = SoundField{};
    release_network_field(pendingNetwork_);
    release_network_topology(networkTopoWorkerSnap_);
    haveNetworkSnap_ = false;
    pendingLight_ = LightVisBake{};
    pendingPatch_ = LightVisPatch{};
    // Карвы отменённого цикла — назад в живой список: выброс оставил бы их
    // клетки навсегда непокрытыми патчем (карв-долг обязан быть допечён).
    carvedSinceLight_.insert(carvedSinceLight_.end(), carvedSnap_.begin(),
                             carvedSnap_.end());
    carvedSnap_.clear();
    // shadowGrid_ НЕ трогаем: тень — резидент этажа, воркер её только читал.
    lightDone_.store(false, std::memory_order_relaxed);
    exited_.store(false, std::memory_order_relaxed);
    lightSwapped_ = false;
    freshLightAsync_ = false; // отменённый машинный Fresh свет не свапает
    freshLightBaked_ = false;
    pendingZonesMs_ = 0.0f;
    pendingSoundMs_ = 0.0f;
    pendingNetworkMs_ = 0.0f;
}

void RebakeScheduler::set_network_topology(const NetworkTopology* topo) {
    if (topo == nullptr || topo->empty()) {
        release_network_topology(networkTopo_);
        haveNetwork_ = false;
        ++networkTopoGen_;
        networkTopoBakedGen_ = networkTopoGen_;
        release_network_field(network_);
        ++networkGen_;
        return;
    }
    networkTopo_ = *topo;
    haveNetwork_ = true;
    ++networkTopoGen_;
    if (!running_ && shadowGrid_ != nullptr)
        start_network_bake();
}

std::uint64_t RebakeScheduler::patch_network_cells(const MacroGrid& grid,
                                                   const std::uint32_t* cells,
                                                   std::size_t n,
                                                   std::uint64_t simTick) {
    if (!network_.built()) return 0ull;
    const std::uint64_t dirty =
        game::network_patch_cells(network_, grid, cells, n, simTick);
    if (dirty != 0ull) ++networkGen_;
    return dirty;
}

bool RebakeScheduler::set_network_node_enabled(std::uint16_t nodeId,
                                               bool enabled,
                                               std::uint64_t simTick) {
    if (nodeId < networkTopo_.nodes.size())
        networkTopo_.nodes[nodeId].enabled = enabled ? 1u : 0u;
    if (!network_.built()) return false;
    if (game::network_set_node_enabled(network_, nodeId, enabled, simTick)) {
        ++networkGen_;
        return true;
    }
    return false;
}

void RebakeScheduler::cancel() {
    if (running_) cancel_.store(true, std::memory_order_relaxed);
}

void RebakeScheduler::start_fresh(const MacroGrid& grid, FloorKind kind,
                                  int floorNumber, const FloorRooms* rooms,
                                  GravityRegime gravity, bool lightAsync,
                                  const Doors* doors,
                                  const NetworkTopology* network) {
    const auto tJoin = std::chrono::steady_clock::now();
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
    const double joinMs = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - tJoin)
                              .count();
    cancel_.store(false, std::memory_order_relaxed);
    discard_pending();
    // Карв-долг света — прошлого этажа: Fresh печёт текущую геометрию с нуля.
    carvedSinceLight_.clear();
    carvedSnap_.clear();
    patchChangedCells_.clear();
    lightPatchPending_ = false;

    (void)kind; // вид этажа печь не читает — поле kind_ было write-only
    floorNumber_ = floorNumber;

    const auto tClear = std::chrono::steady_clock::now();
    navClear_.build(grid);
    const double clearMs = std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - tClear)
                               .count();
    liveGrid_ = &grid;
    const auto tShadow = std::chrono::steady_clock::now();
    shadowGrid_ = std::make_unique<MacroGrid>(grid);
    const double shadowMs = std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - tShadow)
                                .count();
    // ПРИБОР ВХОДА: джойн чужого бейка + два полных обхода объёма подряд.
    std::fprintf(stderr,
                 "[entry] prior bake join %.1f ms | clearance build %.1f ms | "
                 "shadow grid copy %.1f ms\n",
                 joinMs, clearMs, shadowMs);

    freshLightAsync_ = lightAsync;
    freshLightBaked_ = false;
    if (lightAsync) {
        // Снапшоты для воркера — ровно те, которыми живёт Rebake-цикл:
        // лампы по значению, теги состава на старте полёта.
        lampsSnap_ = lampsLive_;
        lightSlotsSnap_ = lightSlots_;
        lightTableGenSnap_ = lightTableGen_;
        lightTableTagSnap_ = lightTableTag_;
    } else {
        std::uint64_t cacheKey = 0;
        double keyMs = 0.0;
        bool cached = false;
        if (lightCacheLoad_ || lightCacheStore_) {
            const auto tKey = std::chrono::steady_clock::now();
            cacheKey = light_vis_cache_key(grid, lampsLive_.data(),
                                           lampsLive_.size(), lightSlots_);
            keyMs = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - tKey)
                        .count();
        }
        if (lightCacheLoad_) {
            const auto tLoad = std::chrono::steady_clock::now();
            cached = lightCacheLoad_(cacheKey, lightVis_);
            if (cached)
                std::fprintf(
                    stderr,
                    "[lightvis] floor %d CACHED: %u lamps -> %u lit cells "
                    "(mean %.1f packed %.1f max %u/cell, overflow %u), "
                    "R_max %.1f m, key %.1f + load %.1f ms (bake skipped)\n",
                    floorNumber, lightVis_.lampCount, lightVis_.litCells,
                    lightVis_.meanPerCell, lightVis_.packedMeanPerCell,
                    lightVis_.maxPerCell, lightVis_.overflowCells,
                    lightVis_.rMaxM, keyMs,
                    std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - tLoad)
                        .count());
        }
        if (!cached) {
            bake_light_visibility(grid, lampsLive_.data(), lampsLive_.size(),
                                  lightSlots_, lightVis_, /*threads=*/0,
                                  nullptr);
            ++lightFullBakes_;
            if (lightCacheStore_) lightCacheStore_(cacheKey, lightVis_);
            std::fprintf(stderr,
                         "[lightvis] floor %d FRESH: %u lamps -> %u lit cells "
                         "(mean %.1f packed %.1f max %u/cell, overflow %u), "
                         "R_max %.1f m, "
                         "%.0f ms sync (key %.1f ms)\n",
                         floorNumber, lightVis_.lampCount, lightVis_.litCells,
                         lightVis_.meanPerCell, lightVis_.packedMeanPerCell,
                         lightVis_.maxPerCell, lightVis_.overflowCells,
                         lightVis_.rMaxM, lightVis_.bakeMs, keyMs);
        }
        lightGen_ = worldGen_;
        lightSwapPending_ = true;
        lightTableBakedGen_ = lightTableGen_; // Fresh = полный бейк состава
        lightTableBakedTag_ = lightTableTag_; // синхронно с живой таблицы
        static const bool kPin = std::getenv("GIGA_LIGHT_VIS_PIN") != nullptr;
        if (kPin)
            std::fprintf(stderr, "[lightvis-pin] floor %d fnv=%016llx\n",
                         floorNumber,
                         static_cast<unsigned long long>(
                             light_vis_fnv(lightVis_)));
    }

    // Живой nav-граф освободить сразу: до свапа ready() == false и толпа
    // стоит, а не ходит по геометрии чужого этажа (семантика AsyncBake).
    forget_live_graph();

    // Снапшот по значению — воркер не знает про World вообще.
    snapClear_.vals = navClear_.vals;
    haveZones_ = rooms != nullptr && !rooms->roomAt.empty();
    if (haveZones_) {
        snapRooms_.roomAt = rooms->roomAt;
        snapRooms_.features.assign(rooms->features.size(), RoomFeature{});
        snapGravity_ = gravity;
    } else {
        snapRooms_ = FloorRooms{};
    }
    liveDoors_ = doors;
    liveSubMat_ = nullptr;
    if (doors != nullptr) doorsSnap_ = *doors;
    else doorsSnap_ = Doors{};
    if (network != nullptr && !network->empty()) {
        networkTopo_ = *network;
        haveNetwork_ = true;
        ++networkTopoGen_;
        networkTopoWorkerSnap_ = networkTopo_;
        haveNetworkSnap_ = true;
        networkTopoGenSnap_ = networkTopoGen_;
    } else {
        release_network_topology(networkTopo_);
        release_network_topology(networkTopoWorkerSnap_);
        release_network_field(network_);
        release_network_field(pendingNetwork_);
        haveNetwork_ = false;
        haveNetworkSnap_ = false;
        ++networkTopoGen_;
        networkTopoBakedGen_ = networkTopoGen_;
        networkTopoGenSnap_ = networkTopoGen_;
    }
    soundMs_ = 0.0f;
    networkMs_ = 0.0f;
    snapGen_ = worldGen_;
    bakedGen_ = worldGen_;
    lastSeenGen_ = worldGen_;
    haveDirty_ = false;
    lastRebakeDurTicks_ = 0;
    lastStartTick_ = 0;

    running_ = true;
    mode_ = Mode::Fresh;
    worker_ = std::thread([this]() {
        using clock = std::chrono::steady_clock;
        if (freshLightAsync_ && shadowGrid_ != nullptr &&
            !cancel_.load(std::memory_order_relaxed)) {
            std::uint64_t cacheKey = 0;
            double keyMs = 0.0;
            bool cached = false;
            if (lightCacheLoad_ || lightCacheStore_) {
                const auto tKey = clock::now();
                cacheKey = light_vis_cache_key(*shadowGrid_, lampsSnap_.data(),
                                               lampsSnap_.size(), lightSlotsSnap_);
                keyMs = ms_between(tKey, clock::now());
            }
            if (lightCacheLoad_ && !cancel_.load(std::memory_order_relaxed)) {
                const auto tLoad = clock::now();
                cached = lightCacheLoad_(cacheKey, pendingLight_);
                if (cached && !cancel_.load(std::memory_order_relaxed))
                    std::fprintf(
                        stderr,
                        "[lightvis] floor %d CACHED worker: %u lamps -> %u "
                        "lit cells, R_max %.1f m, key %.1f + load %.1f ms "
                        "(bake skipped)\n",
                        floorNumber_, pendingLight_.lampCount,
                        pendingLight_.litCells, pendingLight_.rMaxM, keyMs,
                        ms_between(tLoad, clock::now()));
            }
            if (!cached && !cancel_.load(std::memory_order_relaxed)) {
                bake_light_visibility(*shadowGrid_, lampsSnap_.data(),
                                      lampsSnap_.size(), lightSlotsSnap_,
                                      pendingLight_, /*threads=*/0, &cancel_);
                if (!cancel_.load(std::memory_order_relaxed)) {
                    freshLightBaked_ = true;
                    if (lightCacheStore_)
                        lightCacheStore_(cacheKey, pendingLight_);
                    std::fprintf(
                        stderr,
                        "[lightvis] floor %d FRESH worker: %u lamps -> %u lit "
                        "cells (overflow %u), R_max %.1f m, %.0f ms async "
                        "(key %.1f ms)\n",
                        floorNumber_, pendingLight_.lampCount,
                        pendingLight_.litCells, pendingLight_.overflowCells,
                        pendingLight_.rMaxM, pendingLight_.bakeMs, keyMs);
                }
            }
            static const bool kPinW =
                std::getenv("GIGA_LIGHT_VIS_PIN") != nullptr;
            if (kPinW && !cancel_.load(std::memory_order_relaxed))
                std::fprintf(stderr, "[lightvis-pin] floor %d fnv=%016llx\n",
                             floorNumber_,
                             static_cast<unsigned long long>(
                                 light_vis_fnv(pendingLight_)));
        }
        const auto t0 = clock::now();
        if (haveZones_ && !cancel_.load(std::memory_order_relaxed))
            game::bake_zone_nav(snapRooms_, snapClear_, kBodyClearanceSub,
                                snapGravity_, zonesPending_, /*threads=*/0);
        const auto t1 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed))
            pendingZonesMs_ = ms_between(t0, t1);
        const auto ts0 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed) && shadowGrid_ != nullptr)
            game::bake_sound_field(
                snapRooms_, snapClear_, *shadowGrid_,
                doorsSnap_.list.empty() ? nullptr : doorsSnap_.list.data(),
                doorsSnap_.list.size(), soundFieldPending_, nullptr);
        const auto ts1 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed))
            pendingSoundMs_ = ms_between(ts0, ts1);
        const auto tn0 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed) && haveNetworkSnap_ &&
            shadowGrid_ != nullptr)
            game::bake_network_field(networkTopoWorkerSnap_, *shadowGrid_,
                                     pendingNetwork_);
        const auto tn1 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed))
            pendingNetworkMs_ = ms_between(tn0, tn1);
        exited_.store(true, std::memory_order_release);
    });
}

void RebakeScheduler::start_prebuild(std::function<void()> job) {
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
    cancel_.store(false, std::memory_order_relaxed);
    discard_pending();
    prebuiltPending_ = false;

    running_ = true;
    mode_ = Mode::Prebuild;
    worker_ = std::thread([this, job = std::move(job)]() {
        if (!cancel_.load(std::memory_order_relaxed)) job();
        exited_.store(true, std::memory_order_release);
    });
}

void RebakeScheduler::start_rebake(std::uint64_t simTick) {
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
    discard_pending();
    cancel_.store(false, std::memory_order_relaxed);

    snapClear_.vals = navClear_.vals;
    if (liveDoors_ != nullptr) doorsSnap_ = *liveDoors_;
    else doorsSnap_ = Doors{};
    if (haveNetwork_) {
        networkTopoWorkerSnap_ = networkTopo_;
        haveNetworkSnap_ = true;
        networkTopoGenSnap_ = networkTopoGen_;
    } else {
        release_network_topology(networkTopoWorkerSnap_);
        haveNetworkSnap_ = false;
        networkTopoGenSnap_ = networkTopoGen_;
    }
    const auto tSnap = std::chrono::steady_clock::now();
    sync_shadow();
    snapCopyMs_ = ms_between(tSnap, std::chrono::steady_clock::now());
    lampsSnap_ = lampsLive_;
    lightSlotsSnap_ = lightSlots_;
    carvedSnap_.insert(carvedSnap_.end(), carvedSinceLight_.begin(),
                       carvedSinceLight_.end());
    carvedSinceLight_.clear();
    std::sort(carvedSnap_.begin(), carvedSnap_.end());
    carvedSnap_.erase(std::unique(carvedSnap_.begin(), carvedSnap_.end()),
                      carvedSnap_.end());
    const bool overdue =
        haveDirty_ && simTick - firstDirtyTick_ >= kRebakeDeadlineTicks;
    cycleLightFull_ = (lightTableGen_ != lightTableBakedGen_) || overdue;
    lightTableGenSnap_ = lightTableGen_;
    lightTableTagSnap_ = lightTableTag_;
    if (!cycleLightFull_ && carvedSnap_.empty())
        lightSwapped_ = true;
    snapGen_ = worldGen_;
    lastStartTick_ = simTick;

    running_ = true;
    mode_ = Mode::Rebake;
    const int threads = rebakeThreads_;
    const int number = floorNumber_;
    worker_ = std::thread([this, threads, number]() {
        using clock = std::chrono::steady_clock;
        if (shadowGrid_ != nullptr && !cancel_.load(std::memory_order_relaxed)) {
            if (cycleLightFull_) {
                bake_light_visibility(*shadowGrid_, lampsSnap_.data(),
                                      lampsSnap_.size(), lightSlotsSnap_,
                                      pendingLight_, threads, &cancel_);
                if (!cancel_.load(std::memory_order_relaxed)) {
                    std::fprintf(
                        stderr,
                        "[lightvis] floor %d gen %llu rebaked FULL: %u lamps -> "
                        "%u lit cells (overflow %u) in %.0f ms @ %d threads\n",
                        number, static_cast<unsigned long long>(snapGen_),
                        pendingLight_.lampCount, pendingLight_.litCells,
                        pendingLight_.overflowCells, pendingLight_.bakeMs,
                        threads);
                    lightDone_.store(true, std::memory_order_release);
                }
            } else if (!carvedSnap_.empty()) {
                bake_light_visibility_patch(*shadowGrid_, lampsSnap_.data(),
                                            lampsSnap_.size(), carvedSnap_.data(),
                                            carvedSnap_.size(), pendingPatch_,
                                            threads, &cancel_);
                if (!cancel_.load(std::memory_order_relaxed))
                    lightDone_.store(true, std::memory_order_release);
            }
        }
        const auto t0 = clock::now();
        if (haveZones_ && !cancel_.load(std::memory_order_relaxed))
            game::bake_zone_nav(snapRooms_, snapClear_, kBodyClearanceSub,
                                snapGravity_, zonesPending_, threads);
        const auto t1 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed)) {
            pendingZonesMs_ = ms_between(t0, t1);
            std::fprintf(stderr,
                         "[rebake] floor %d gen %llu baked: zones %.0f ms "
                         "= %.1f s @ %d threads | shadow sync %.2f ms MAIN\n",
                         number, static_cast<unsigned long long>(snapGen_),
                         pendingZonesMs_, ms_between(t0, t1) / 1000.0f, threads,
                         snapCopyMs_);
        }
        const auto ts0 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed) && shadowGrid_ != nullptr)
            game::bake_sound_field(
                snapRooms_, snapClear_, *shadowGrid_,
                doorsSnap_.list.empty() ? nullptr : doorsSnap_.list.data(),
                doorsSnap_.list.size(), soundFieldPending_, nullptr);
        const auto ts1 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed))
            pendingSoundMs_ = ms_between(ts0, ts1);
        const auto tn0 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed) && haveNetworkSnap_ &&
            shadowGrid_ != nullptr)
            game::bake_network_field(networkTopoWorkerSnap_, *shadowGrid_,
                                     pendingNetwork_);
        const auto tn1 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed))
            pendingNetworkMs_ = ms_between(tn0, tn1);
        exited_.store(true, std::memory_order_release);
    });
}

bool RebakeScheduler::step(std::uint64_t simTick) {
    lastSimTick_ = simTick;
    // 1. Летопись мутаций: дебаунс меряется от ПОСЛЕДНЕЙ, дедлайн — от ПЕРВОЙ
    // незапечённой.
    if (worldGen_ != lastSeenGen_) {
        lastSeenGen_ = worldGen_;
        lastMutTick_ = simTick;
        if (!haveDirty_) {
            haveDirty_ = true;
            firstDirtyTick_ = simTick;
        }
    }

    // 2. Свап готовых секций — единственная точка записи живых структур.
    if (running_) {
        if (cancel_.load(std::memory_order_relaxed)) {
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                discard_pending();
                cancel_.store(false, std::memory_order_relaxed);
                mode_ = Mode::Idle;
            }
        } else if (mode_ == Mode::Fresh) {
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                if (freshLightAsync_) {
                    lightVis_ = std::move(pendingLight_);
                    pendingLight_ = LightVisBake{};
                    lightGen_ = snapGen_;
                    lightSwapPending_ = true; // вызывающий перезальёт GPU
                    lightTableBakedGen_ = lightTableGenSnap_;
                    lightTableBakedTag_ = lightTableTagSnap_;
                    if (freshLightBaked_) ++lightFullBakes_;
                    freshLightAsync_ = false;
                }
                if (haveZones_) zones_ = std::move(zonesPending_);
                soundField_ = std::move(soundFieldPending_);
                if (haveNetworkSnap_ && haveNetwork_ &&
                    networkTopoGenSnap_ == networkTopoGen_) {
                    if (pendingNetwork_.epoch <= network_.epoch)
                        pendingNetwork_.epoch = network_.epoch + 1u;
                    network_ = std::move(pendingNetwork_);
                    release_network_field(pendingNetwork_);
                    sync_network_node_states(networkTopo_, network_, simTick);
                    networkTopoBakedGen_ = networkTopoGenSnap_;
                    ++networkGen_;
                } else {
                    release_network_field(pendingNetwork_);
                    if (!haveNetwork_) {
                        release_network_field(network_);
                        networkTopoBakedGen_ = networkTopoGen_;
                    }
                }
                zonesMs_ = pendingZonesMs_;
                soundMs_ = pendingSoundMs_;
                networkMs_ = pendingNetworkMs_;
                if (liveGrid_ != nullptr && liveDoors_ != nullptr)
                    game::sound_field_sync_doors(
                        soundField_, *liveGrid_, liveSubMat_,
                        liveDoors_->list.data(), liveDoors_->list.size());
                bakedGen_ = snapGen_;
                if (bakedGen_ == lastSeenGen_) {
                    haveDirty_ = false;
                } else {
                    // Мутации пришли во время входного бейка: дедлайн-часы
                    // перезапускаются от свапа — цикл догонит сам.
                    haveDirty_ = true;
                    firstDirtyTick_ = simTick;
                }
                mode_ = Mode::Idle;
                return true; // вызывающий делает finish_floor_nav
            }
        } else if (mode_ == Mode::Prebuild) {
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                mode_ = Mode::Idle;
                prebuiltPending_ = true;
            }
        } else if (mode_ == Mode::LightPatch) {
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                const std::size_t changed = light_vis_apply_patch(
                    lightVis_, pendingPatch_, lampsSnap_.data(),
                    lampsSnap_.size(), &patchChangedCells_);
                lightGen_ = snapGen_;
                lightPatchPending_ = true; // вызывающий зальёт клетки на GPU
                std::fprintf(
                    stderr,
                    "[lightvis] floor %d gen %llu patch: %u lamps affected -> "
                    "%zu cells changed in %.1f ms @ %d threads | shadow sync "
                    "%.2f ms MAIN\n",
                    floorNumber_, static_cast<unsigned long long>(snapGen_),
                    pendingPatch_.affectedLamps, changed,
                    pendingPatch_.bakeMs, rebakeThreads_, snapCopyMs_);
                carvedSnap_.clear(); // допечены
                pendingPatch_ = LightVisPatch{};
                mode_ = Mode::Idle;
            }
        } else if (mode_ == Mode::NetworkBake) {
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                if (haveNetworkSnap_ && haveNetwork_ &&
                    networkTopoGenSnap_ == networkTopoGen_) {
                    if (pendingNetwork_.epoch <= network_.epoch)
                        pendingNetwork_.epoch = network_.epoch + 1u;
                    network_ = std::move(pendingNetwork_);
                    release_network_field(pendingNetwork_);
                    sync_network_node_states(networkTopo_, network_, simTick);
                    networkTopoBakedGen_ = networkTopoGenSnap_;
                    networkMs_ = pendingNetworkMs_;
                    ++networkGen_;
                } else {
                    release_network_field(pendingNetwork_);
                }
                mode_ = Mode::Idle;
            }
        } else { // Mode::Rebake — посекционно: свет -> зоны
            if (!lightSwapped_ &&
                lightDone_.load(std::memory_order_acquire)) {
                if (cycleLightFull_) {
                    lightVis_ = std::move(pendingLight_);
                    pendingLight_ = LightVisBake{};
                    lightSwapPending_ = true; // перезалить GPU-грид целиком
                    lightTableBakedGen_ = lightTableGenSnap_;
                    lightTableBakedTag_ = lightTableTagSnap_;
                    ++lightFullBakes_;
                } else {
                    // Свет цикла — патчем: те же добавки в живые списки и
                    // частичная заливка, что у одиночного LightPatch.
                    const std::size_t changed = light_vis_apply_patch(
                        lightVis_, pendingPatch_, lampsSnap_.data(),
                        lampsSnap_.size(), &patchChangedCells_);
                    lightPatchPending_ = true;
                    std::fprintf(
                        stderr,
                        "[lightvis] floor %d gen %llu patch-in-cycle: %u "
                        "lamps affected -> %zu cells changed in %.1f ms\n",
                        floorNumber_,
                        static_cast<unsigned long long>(snapGen_),
                        pendingPatch_.affectedLamps, changed,
                        pendingPatch_.bakeMs);
                    pendingPatch_ = LightVisPatch{};
                }
                lightGen_ = snapGen_;
                lightSwapped_ = true;
                carvedSnap_.clear(); // долг покрыт (полным или патчем)
            }
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                if (haveZones_) zones_ = std::move(zonesPending_);
                soundField_ = std::move(soundFieldPending_);
                if (haveNetworkSnap_ && haveNetwork_ &&
                    networkTopoGenSnap_ == networkTopoGen_) {
                    sync_network_node_states(networkTopo_, pendingNetwork_,
                                             simTick);
                    preserve_network_facts(network_, pendingNetwork_);
                    if (pendingNetwork_.epoch <= network_.epoch)
                        pendingNetwork_.epoch = network_.epoch + 1u;
                    network_ = std::move(pendingNetwork_);
                    release_network_field(pendingNetwork_);
                    networkTopoBakedGen_ = networkTopoGenSnap_;
                    ++networkGen_;
                } else {
                    release_network_field(pendingNetwork_);
                }
                zonesMs_ = pendingZonesMs_;
                soundMs_ = pendingSoundMs_;
                networkMs_ = pendingNetworkMs_;
                if (liveGrid_ != nullptr && liveDoors_ != nullptr)
                    game::sound_field_sync_doors(
                        soundField_, *liveGrid_, liveSubMat_,
                        liveDoors_->list.data(), liveDoors_->list.size());
                bakedGen_ = snapGen_;
                lastRebakeDurTicks_ = simTick - lastStartTick_;
                mode_ = Mode::Idle;
                std::fprintf(
                    stderr,
                    "[rebake] swap: floor %d gen %llu live | %llu ticks "
                    "start->swap | resident %.1f MiB\n",
                    floorNumber_,
                    static_cast<unsigned long long>(bakedGen_),
                    static_cast<unsigned long long>(lastRebakeDurTicks_),
                    static_cast<double>(resident_bytes()) /
                        (1024.0 * 1024.0));
                if (bakedGen_ == lastSeenGen_) {
                    haveDirty_ = false;
                } else {
                    haveDirty_ = true;
                    firstDirtyTick_ = simTick; // цикл перезапустится сам
                }
            }
        }
        return false;
    }

    // 3. Планировщик старта фонового цикла.
    if (haveNetwork_ && networkTopoGen_ != networkTopoBakedGen_ &&
        shadowGrid_ != nullptr) {
        start_network_bake();
        return false;
    }
    if (!ready()) return false; // нет живого графа — Fresh ещё не свапнулся
    if (!navClear_.built()) return false;
    if (bakedGen_ == worldGen_) return false; // запечённое актуально
    const bool quiet = simTick - lastMutTick_ >= kRebakeQuietTicks;
    const bool overdue =
        haveDirty_ && simTick - firstDirtyTick_ >= kRebakeDeadlineTicks;
    const bool fullDue = (quiet || overdue) &&
                         simTick - lastStartTick_ >= lastRebakeDurTicks_;
    if (!fullDue && lightVis_.valid() && !carvedSinceLight_.empty() &&
        simTick - lastMutTick_ >= kLightPatchQuietTicks) {
        start_light_patch();
        return false;
    }
    if (!fullDue) return false;
    start_rebake(simTick);
    return false;
}

void RebakeScheduler::patch_carved_cells(const MacroGrid& grid,
                                         const std::uint32_t* cells,
                                         std::size_t n) {
    if (!navClear_.built() || cells == nullptr || n == 0u) return;
    if (&grid != liveGrid_) return;
    const std::vector<CellType>& types = grid.types();
    const std::vector<SubMask>& masks = grid.masks();
    std::size_t aged = 0;  // клеток, РАЗОШЕДШИХСЯ с тем, что видел бейк
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t idx = cells[i];
        if (idx >= kMacroCells) continue;
        const int cx = static_cast<int>(idx % kMacroDim);
        const int cy = static_cast<int>((idx / kMacroDim) % kMacroDim);
        const int cz = static_cast<int>(idx / (kMacroDim * kMacroDim));
        for (int axis = 0; axis < 3; ++axis) {
            navClear_.set_face(cx, cy, cz, axis,
                               face_clearance_at(grid, cx, cy, cz, axis));
            const int mx = axis == 0 ? cx - 1 : cx;
            const int my = axis == 1 ? cy - 1 : cy;
            const int mz = axis == 2 ? cz - 1 : cz;
            navClear_.set_face(mx, my, mz, axis,
                               face_clearance_at(grid, mx, my, mz, axis));
        }
    }
    if (soundField_.built())
        game::sound_field_patch_cells(
            soundField_, grid, navClear_, cells, n,
            liveDoors_ != nullptr ? liveDoors_->list.data() : nullptr,
            liveDoors_ != nullptr ? liveDoors_->list.size() : 0u, liveSubMat_);
    if (network_.built())
        patch_network_cells(grid, cells, n, lastSimTick_);
    // Долг — только клетки, разошедшиеся с тенью: иначе каждый вход на этаж давал бы холостой цикл
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t idx = cells[i];
        if (idx >= kMacroCells) continue;
        if (shadowGrid_ != nullptr) {
            const int x = static_cast<int>(idx % kMacroDim);
            const int y = static_cast<int>((idx / kMacroDim) % kMacroDim);
            const int z = static_cast<int>(idx / (kMacroDim * kMacroDim));
            const SubMask& was = shadowGrid_->mask(x, y, z);
            bool same = shadowGrid_->cell(x, y, z) == types[idx];
            for (std::size_t wd = 0; same && wd < kSubMaskWords; ++wd)
                same = was.words[wd] == masks[idx].words[wd];
            if (same) continue;
        }
        carvedSinceLight_.push_back(idx);
        ++aged;
    }
    // Поколение поднимает сам сток (довод в заголовке) — и только если хоть
    // одна клетка действительно состарила запечённое.
    if (aged != 0) ++worldGen_;
}

void RebakeScheduler::sync_sound_doors(const World& world, const Doors& doors,
                                       const std::uint32_t* dirtyCells,
                                       std::size_t n) {
    liveDoors_ = &doors;
    liveSubMat_ = world.subfields().find<CellType>(kSubMaterialName);
    if (!soundField_.built()) return;
    if (dirtyCells != nullptr && n > 0u)
        game::sound_field_patch_cells(
            soundField_, world.grid(), navClear_, dirtyCells, n,
            doors.list.data(), doors.list.size(), liveSubMat_);
    game::sound_field_sync_doors(soundField_, world.grid(), liveSubMat_,
                                 doors.list.data(), doors.list.size());
}

} // namespace giga::game
