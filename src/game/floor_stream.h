#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ecs/registry.h"
#include "game/elevator.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/network.h"
#include "game/npc_pool.h"
#include "game/room.h"
#include "world/level_stack.h"
#include "game/antourage/antourage.h"

namespace giga::game {

struct FloorModule {
    bool used = false;                    // a real module was registered here
    int number = FloorRegistry::kNoFloor; // logical label (drives gen + seed)
    FloorKind kind = FloorKind::Count;    // модуль; Count — «не задан» (used == false)
    std::uint32_t seed = 0;               // base seed; geometry + population derive

    bool seeded = false;

    // хэндл с поколением, не голый id: держится всю сессию, а слоты записей переиспользуются
    NpcHandle candidate = kInvalidHandle; // the seed's player-designate (gen-checked)

    // Live set while loaded (empty when cold): the entities embodied for this
    // module, so unload folds exactly them back.
    std::vector<Entity> bodies;
};

static_assert(sizeof(NpcHandle) == sizeof(NpcId),
              "FloorModule::candidate became a generation-checked handle IN PLACE: the "
              "two must stay the same width or this struct's layout moves");

struct LoadResult {
    LayerId layer = kInvalidLayer;
    Entity player = entt::null;
};

struct StreamerDiagnostics {
    std::uint32_t slotExhaustions = 0;
    std::uint32_t duplicateSlotFrees = 0;
    std::uint32_t invalidModules = 0;
    std::uint32_t rideRejects = 0;
    std::uint32_t cabinOverflows = 0;
};

class FloorStreamer {
public:
    void init(LevelStack& stack, int keepRadius = 0);

    void set_floor_restore(std::function<bool(World&, int)> fn) {
        restore_ = std::move(fn);
    }

    ModuleId add_module(FloorRegistry& reg, int number, FloorKind kind,
                        std::uint32_t seed);

    std::uint32_t seed_all_modules(NpcPool& pool);

    // единственный сид этажа: второй (двери, нав-кеш) развёл бы план проёмов и стен по разным зданиям
    std::uint32_t floor_seed_of(const FloorRegistry& reg, int number) const;

    LoadResult ensure_loaded(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                             NpcPool& pool, int number, NpcId& playerId);

    void unload(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                NpcPool& pool, int number);

    void add_body(const FloorRegistry& reg, int number, Entity e);

    void keep_only(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                   NpcPool& pool, int activeNumber);

    RideResult travel(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                      NpcPool& pool, Entity player, int fromFloor, int dir,
                      std::uint8_t arrivalCoord, NpcId& playerId);

    bool cabin_depart(LevelStack& stack, const FloorRegistry& reg,
                      Registry& ecs, const NpcPool& pool, Entity rider,
                      int fromFloor, int hub, std::uint8_t cabinCoord,
                      CabinCargo& out) const;
    RideResult cabin_arrive(LevelStack& stack, const FloorRegistry& reg,
                            Registry& ecs, NpcPool& pool,
                            const CabinCargo& cargo, int toFloor, int hub,
                            std::uint8_t cabinCoord);

    RideResult ride_cabin(LevelStack& stack, const FloorRegistry& reg,
                          Registry& ecs, NpcPool& pool, Entity rider,
                          int fromFloor, int toFloor, std::uint8_t arrivalCoord,
                          int landHub = -1);

    RideResult teleport(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                        NpcPool& pool, Entity player, int fromFloor, int toFloor,
                        std::uint8_t arrivalCoord, NpcId& playerId,
                        int landHub = -1);

    bool prebuild_begin(LevelStack& stack, const FloorRegistry& reg, int number,
                        std::function<void()>& outJob);
    // ecs-половина + строка `[lift] prebuild N: world X ms | ecs Y ms` —
    // замер, который нельзя потерять (restore 6.4 с против generate 130 мс).
    LoadResult prebuild_finish(LevelStack& stack, FloorRegistry& reg,
                               Registry& ecs, NpcPool& pool, NpcId& playerId);
    void prebuild_cancel();
    // Этаж, который сейчас строит воркер (kNoFloor — никакой): гейт
    // «второй поездки нет» и табло кабины читают отсюда.
    int prebuild_floor() const {
        return prebuildModule_ == kInvalidModule
                   ? FloorRegistry::kNoFloor
                   : modules_[prebuildModule_].number;
    }

    // True when floor `number` currently has a resident layer.
    bool loaded(const FloorRegistry& reg, int number) const {
        return reg.layer_at(number) != kInvalidLayer;
    }

    // The resident floor's antourage bake (wire chains etc.), or null when the
    // floor is cold. Render-side consumers only.
    const AntourageBake* antourage_at(const FloorRegistry& reg, int number) const;
    // Same, keyed by the RESIDENT layer — what a render feeder that only knows
    // its LayerId asks.
    const AntourageBake* antourage_at_layer(const FloorRegistry& reg,
                                            LayerId layer) const;

    const NetworkTopology* network_at(const FloorRegistry& reg,
                                      int number) const;
    const NetworkTopology* network_at_layer(const FloorRegistry& reg,
                                            LayerId layer) const;
    NetworkTopology* network_mut_at(const FloorRegistry& reg, int number);
    NetworkTopology* network_mut_at_layer(const FloorRegistry& reg,
                                          LayerId layer);

    int keep_radius() const { return keepRadius_; }

    const StreamerDiagnostics& diagnostics() const { return diag_; }
    std::size_t free_slot_count() const { return freeSlots_.size(); }

private:
    static constexpr std::uint32_t kPopSeedSalt = 0x51ed270bu;

    LayerId alloc_slot();
    void free_slot(LayerId slot);

    void seed_module_once(NpcPool& pool, FloorModule& fm);

    std::unique_ptr<AntourageBake> build_world_half(World& w, int number,
                                                    FloorKind kind,
                                                    std::uint32_t seed) const;

    std::unique_ptr<FloorRooms> declare_zones(int number, FloorKind kind,
                                              std::uint32_t seed) const;

    void embody_crowd(Registry& ecs, NpcPool& pool, const World& world,
                      const FloorRooms& zones, FloorModule& fm, LayerId layer,
                      NpcId& playerId, Entity& outPlayer);

    FloorModule modules_[kMaxModules];
    std::unique_ptr<AntourageBake> antourage_[kMaxModules];
    std::unique_ptr<NetworkTopology> network_[kMaxModules];
    ModuleId next_ = 0;
    std::vector<LayerId> freeSlots_;
    ModuleId prebuildModule_ = kInvalidModule;
    LayerId prebuildSlot_ = kInvalidLayer;
    std::unique_ptr<AntourageBake> prebuildBake_;
    std::unique_ptr<FloorRooms> prebuildZones_;
    std::unique_ptr<NetworkTopology> prebuildNetwork_;
    float prebuildWorldMs_ = 0.0f;
    int keepRadius_ = 0;
    StreamerDiagnostics diag_{};
    std::function<bool(World&, int)> restore_;
};

} // namespace giga::game
