#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <thread>
#include <utility>

#include "game/door.h"
#include "game/floor_spec.h"
#include "game/network.h"
#include "game/sound_field.h"
#include "game/zone_nav.h"
#include "game/light_vis_bake.h"
#include "world/macro_grid.h"
#include "world/clearance.h"

namespace giga {
class World;
}

namespace giga::game {

class RebakeScheduler {
public:

    // 8192 тика = 65.5 с: потолок устаревания «порядка минуты»
    static constexpr std::uint64_t kRebakeCeilTicks = 8192;

    // 2560 тиков = 20.5 с: верхняя оценка полного бейка на худшем целевом железе (8 потоков)
    static constexpr std::uint64_t kWorstBakeTicks = 2560;

    static constexpr std::uint64_t kRebakeDeadlineTicks =
        kRebakeCeilTicks - 2 * kWorstBakeTicks;

    // 256 тиков = 2.05 с: нижний край боевой пачки карвов (2–3 с), бой с паузами не ждёт дедлайна
    static constexpr std::uint64_t kRebakeQuietTicks = 256;

    // 32 тика = 0.26 с: два межвыстрельных интервала очереди 600 в мин (12.5 тика) с запасом
    static constexpr std::uint64_t kLightPatchQuietTicks = 32;

    RebakeScheduler();
    ~RebakeScheduler();
    RebakeScheduler(const RebakeScheduler&) = delete;
    RebakeScheduler& operator=(const RebakeScheduler&) = delete;

    void set_light_table(const LightVisLamp* lamps, std::size_t n,
                         std::uint32_t slots, std::uint32_t tableGen);

    void set_light_cache(
        std::function<bool(std::uint64_t, LightVisBake&)> load,
        std::function<void(std::uint64_t, const LightVisBake&)> store) {
        lightCacheLoad_ = std::move(load);
        lightCacheStore_ = std::move(store);
    }

    std::uint32_t light_table_baked_tag() const { return lightTableBakedTag_; }

    void start_fresh(const MacroGrid& grid, FloorKind kind, int floorNumber,
                     const FloorRooms* rooms = nullptr,
                     GravityRegime gravity = GravityRegime::Zero,
                     bool lightAsync = false,
                     const Doors* doors = nullptr,
                     const NetworkTopology* network = nullptr);

    void set_network_topology(const NetworkTopology* topo);
    std::uint64_t patch_network_cells(const MacroGrid& grid,
                                      const std::uint32_t* cells, std::size_t n,
                                      std::uint64_t simTick = 0u);
    bool set_network_node_enabled(std::uint16_t nodeId, bool enabled,
                                  std::uint64_t simTick = 0u);

    void cancel();
    const std::atomic<bool>& cancel_flag() const noexcept { return cancel_; }

    void start_prebuild(std::function<void()> job);
    bool take_prebuilt() {
        const bool f = prebuiltPending_;
        prebuiltPending_ = false;
        return f;
    }

    bool step(std::uint64_t simTick);

    void patch_carved_cells(const MacroGrid& grid, const std::uint32_t* cells,
                            std::size_t n);

    void sync_sound_doors(const World& world, const Doors& doors,
                          const std::uint32_t* dirtyCells = nullptr,
                          std::size_t n = 0);

    void set_rebake_threads(int t) { rebakeThreads_ = t; }
    int rebake_threads() const { return rebakeThreads_; }

    bool baking() const { return running_; }
    bool ready() const { return zones_.built(); }
    bool sound_ready() const { return soundField_.built(); }
    bool network_ready() const { return network_.built(); }

    void forget_live_graph() {
        if (running_ && mode_ != Mode::Prebuild) cancel();
        zones_ = ZoneNav{};
        soundField_ = SoundField{};
        {
            NetworkField emptyNet{};
            std::swap(network_, emptyNet);
        }
        liveDoors_ = nullptr;
        liveSubMat_ = nullptr;
    }

    const game::ZoneNav& zones() const { return zones_; }
    const game::SoundField& sound_field() const { return soundField_; }
    const game::NetworkField* network() const {
        return network_.built() ? &network_ : nullptr;
    }
    game::NetworkField* network_mut() {
        return network_.built() ? &network_ : nullptr;
    }
    const game::NetworkField& network_field() const { return network_; }
    game::NetworkField& network_field_mut() { return network_; }
    std::uint64_t network_gen() const { return networkGen_; }

    const LightVisBake& light_vis() const { return lightVis_; }
    std::uint64_t light_gen() const { return lightGen_; }
    // true один раз после каждого свапа секции света (Fresh или Rebake) —
    // сигнал вызывающему перезалить bakedGrid на GPU.
    bool take_light_swap() {
        const bool f = lightSwapPending_;
        lightSwapPending_ = false;
        return f;
    }
    // Пустой список (карв в темноте) тоже заливать: заливка поднимает поколение запечённого
    bool take_light_patch(const std::vector<std::uint32_t>** cells) {
        if (!lightPatchPending_) return false;
        lightPatchPending_ = false;
        *cells = &patchChangedCells_;
        return true;
    }
    // Поколение мира, которое отражает живой граф. bakedGen != worldGen —
    // запечённое устарело, планировщик сам доведёт (SLA-тест ассертит это).
    std::uint64_t baked_gen() const { return bakedGen_; }
    std::uint64_t world_gen() const { return worldGen_; }
    std::uint32_t light_full_bakes() const { return lightFullBakes_; }

    float last_zones_ms() const { return zonesMs_; }
    float last_sound_ms() const { return soundMs_; }
    float last_network_ms() const { return networkMs_; }

    std::size_t resident_bytes() const {
        return zones_.bytes() + zonesPending_.bytes() +
               soundField_.bytes() + soundFieldPending_.bytes() +
               network_.bytes() + pendingNetwork_.bytes() +
               (navClear_.vals.capacity() + snapClear_.vals.capacity()) *
                   sizeof(std::uint16_t) +
               (shadowGrid_ ? shadowGrid_->masks().capacity() * sizeof(SubMask) +
                                  shadowGrid_->types().capacity() *
                                      sizeof(CellType)
                            : 0) +
               lightVis_.resident_bytes() +
               pendingLight_.resident_bytes() +
               (lampsLive_.capacity() + lampsSnap_.capacity()) *
                   sizeof(LightVisLamp) +
               (carvedSinceLight_.capacity() + carvedSnap_.capacity() +
                patchChangedCells_.capacity()) *
                   sizeof(std::uint32_t) +
               pendingPatch_.hits.capacity() * sizeof(LightVisPatch::Hit);
    }

private:
    enum class Mode : std::uint8_t { Idle, Fresh, Rebake, LightPatch, NetworkBake, Prebuild };

    void join_worker();
    void discard_pending();
    void start_rebake(std::uint64_t simTick);
    void start_light_patch();
    void start_network_bake();
    void sync_shadow(); // O(1)-долив карвнутых клеток в теневую сетку

    ClearanceField navClear_;
    const MacroGrid* liveGrid_ = nullptr;
    LightVisBake lightVis_; // живой запечённый грид видимости
    std::vector<LightVisLamp> lampsLive_; // статик-таблица (индекс = слот id)
    // Ход H: хуки дискового кэша Fresh-бейка (контракт у set_light_cache).
    std::function<bool(std::uint64_t, LightVisBake&)> lightCacheLoad_;
    std::function<void(std::uint64_t, const LightVisBake&)> lightCacheStore_;
    std::uint32_t lightSlots_ = 0;
    std::uint32_t lightSlotsSnap_ = 0;
    std::uint64_t lightGen_ = 0;
    bool lightSwapPending_ = false;
    bool lightPatchPending_ = false;
    std::uint64_t lightTableGen_ = 1;
    std::uint64_t lightTableBakedGen_ = 0;
    std::uint64_t lightTableGenSnap_ = 0; // состав на старте цикла
    std::uint32_t lightTableTag_ = 0;
    std::uint32_t lightTableTagSnap_ = 0;
    std::uint32_t lightTableBakedTag_ = 0;
    bool cycleLightFull_ = false; // свет этого Rebake-цикла: полный или патч
    std::uint32_t lightFullBakes_ = 0; // счётчик полных бейков (тест #1)
    std::vector<std::uint32_t> patchChangedCells_; // выход последнего патча
    std::vector<std::uint32_t> carvedSinceLight_;
    std::vector<std::uint32_t> carvedSnap_;
    int floorNumber_ = 0;

    LightVisBake pendingLight_{};
    ClearanceField snapClear_; // снапшот по значению (4 МиБ, доли мс)
    // НАВ ПО ЗОНАМ: живой + свежепечёный, и снапшот его входа по значению.
    game::ZoneNav zones_;
    game::ZoneNav zonesPending_;
    game::SoundField soundField_;
    game::SoundField soundFieldPending_;
    game::NetworkField network_;
    game::NetworkField pendingNetwork_;
    game::NetworkTopology networkTopo_;
    game::NetworkTopology networkTopoWorkerSnap_;
    bool haveNetwork_ = false;
    bool haveNetworkSnap_ = false;
    std::uint64_t networkTopoGen_ = 0;
    std::uint64_t networkTopoBakedGen_ = 0;
    std::uint64_t networkTopoGenSnap_ = 0;
    std::uint64_t networkGen_ = 0;
    std::uint64_t lastSimTick_ = 0;
    Doors doorsSnap_;
    const Doors* liveDoors_ = nullptr;
    const SubField<CellType>* liveSubMat_ = nullptr;
    FloorRooms snapRooms_;  // только `roomAt` и `list.size()` — остальное бейку не нужно
    GravityRegime snapGravity_ = GravityRegime::Zero;
    bool haveZones_ = false;
    std::unique_ptr<MacroGrid> shadowGrid_;
    std::vector<LightVisLamp> lampsSnap_;
    LightVisPatch pendingPatch_; // выход воркера дельта-патча

    std::thread worker_;
    std::atomic<bool> cancel_{false};
    // release-store воркера / acquire-load step() — посекционная передача.
    std::atomic<bool> lightDone_{false};
    std::atomic<bool> exited_{false};
    bool running_ = false;
    Mode mode_ = Mode::Idle;
    bool prebuiltPending_ = false; // см. take_prebuilt
    bool lightSwapped_ = false;
    // Свет ЭТОГО Fresh-полёта печёт воркер (машинный путь, вывод у
    // start_fresh); свап кладёт pendingLight_ в живое на кадре Fresh-свапа.
    bool freshLightAsync_ = false;
    // Воркер честно ПЁК (не кэш-HIT) — на свапе двигается lightFullBakes_.
    // Пишет воркер до release exited_, читает step() после acquire.
    bool freshLightBaked_ = false;

    std::uint64_t worldGen_ = 0;    // поколение мутаций мира (ведёт сам)
    std::uint64_t bakedGen_ = 0;    // что отражает живой граф
    std::uint64_t snapGen_ = 0;     // что отражает снапшот в полёте
    std::uint64_t lastSeenGen_ = 0; // летопись мутаций
    std::uint64_t lastMutTick_ = 0;
    std::uint64_t firstDirtyTick_ = 0;
    bool haveDirty_ = false;
    std::uint64_t lastStartTick_ = 0;
    std::uint64_t lastRebakeDurTicks_ = 0; // замер = мин-интервал
    int rebakeThreads_;

    float zonesMs_ = 0.0f;
    float soundMs_ = 0.0f;
    float networkMs_ = 0.0f;
    float pendingZonesMs_ = 0.0f;
    float pendingSoundMs_ = 0.0f;
    float pendingNetworkMs_ = 0.0f;
    float snapCopyMs_ = 0.0f; // O(1)-долив тени на главном потоке (59.21)
};

} // namespace giga::game
