#pragma once

#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "ecs/registry.h"
#include "game/elevator.h"
#include "game/floor_column.h"
#include "game/floor_registry.h"
#include "game/light_bake.h"
#include "game/npc_pool.h"
#include "game/room.h"
#include "world/level_stack.h"
#include "game/antourage/antourage.h"

namespace giga::game {

struct FloorEntityState;

struct FloorRaised {
    FloorRooms zones;
    std::shared_ptr<FloorEntityState> things;
    FloorLightFields fields;
    bool restored = false;
};

struct LoadResult {
    LayerId layer = kInvalidLayer;
    Entity player = entt::null;
};

struct StreamerDiagnostics {
    std::uint32_t slotExhaustions = 0;
    std::uint32_t duplicateSlotFrees = 0;
    std::uint32_t rideRejects = 0;
    std::uint32_t cabinOverflows = 0;
};

class FloorStreamer {
public:
    void init(LevelStack& stack, FloorColumn& column, FloorDeltas& deltas,
              int keepRadius = 0);

    LoadResult ensure_loaded(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                             NpcPool& pool, int number, NpcId& playerId,
                             std::uint64_t tick);

    void unload(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                NpcPool& pool, int number);

    void add_body(const FloorRegistry& reg, int number, Entity e);

    bool take_raised(const FloorRegistry& reg, int number, FloorRaised& out);

    // leaving: страницы вещества уводятся из слоя, кодировка идёт в фоне — слой после этого только под выгрузку
    void fold(LevelStack& stack, const FloorRegistry& reg, Registry& ecs,
              const FloorRooms& rooms, int number, bool leaving);
    void fold_wait();
    bool fold_ready() const;

    std::uint32_t embody_live(const FloorRegistry& reg, Registry& ecs,
                              const World& world, int number,
                              const SpawnPoint* points, std::uint32_t count,
                              std::uint64_t tick);

    std::uint32_t embody_arrivals(LevelStack& stack, const FloorRegistry& reg,
                                  Registry& ecs, NpcPool& pool,
                                  const FloorRooms& zones, int number,
                                  std::uint64_t tick);

    void keep_only(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                   NpcPool& pool, int activeNumber);

    RideResult travel(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                      NpcPool& pool, Entity player, int fromFloor, int dir,
                      std::uint8_t arrivalCoord, NpcId& playerId,
                      std::uint64_t tick);

    bool cabin_depart(LevelStack& stack, const FloorRegistry& reg,
                      Registry& ecs, const NpcPool& pool, Entity rider,
                      int fromFloor, int hub, std::uint8_t cabinCoord,
                      CabinCargo& out, NoiseField* noise = nullptr) const;
    RideResult cabin_arrive(LevelStack& stack, const FloorRegistry& reg,
                            Registry& ecs, NpcPool& pool,
                            const CabinCargo& cargo, int toFloor, int hub,
                            std::uint8_t cabinCoord,
                            NoiseField* noise = nullptr);

    bool prebuild_begin(LevelStack& stack, const FloorRegistry& reg, int number,
                        std::function<void()>& outJob);
    // ecs-половина + строка `[lift] prebuild N: world X ms | ecs Y ms` —
    // замер, который нельзя потерять (restore 6.4 с против generate 130 мс).
    LoadResult prebuild_finish(LevelStack& stack, FloorRegistry& reg,
                               Registry& ecs, NpcPool& pool, NpcId& playerId,
                               std::uint64_t tick);
    void prebuild_cancel();
    // Этаж, который сейчас строит воркер (kNoFloor — никакой): гейт
    // «второй поездки нет» и табло кабины читают отсюда.
    int prebuild_floor() const { return prebuildNumber_; }

    // True when floor `number` currently has a resident layer.
    bool loaded(const FloorRegistry& reg, int number) const {
        return reg.layer_at(number) != kInvalidLayer;
    }

    AntourageBake* antourage_at_layer(const FloorRegistry& reg, LayerId layer) const;

    const StreamerDiagnostics& diagnostics() const { return diag_; }
    std::size_t free_slot_count() const { return freeSlots_.size(); }

private:
    RideResult ride_cabin(LevelStack& stack, const FloorRegistry& reg,
                          Registry& ecs, NpcPool& pool, Entity rider,
                          int fromFloor, int toFloor, std::uint8_t arrivalCoord,
                          int landHub = -1);

    RideResult teleport(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                        NpcPool& pool, Entity player, int fromFloor, int toFloor,
                        std::uint8_t arrivalCoord, NpcId& playerId,
                        std::uint64_t tick, int landHub = -1);

    LayerId alloc_slot();
    void free_slot(LayerId slot);

    std::unique_ptr<AntourageBake> build_world_half(
        World& w, int number, FloorKind kind, std::uint32_t seed,
        std::shared_ptr<FloorEntityState>& things) const;

    std::unique_ptr<FloorRooms> declare_zones(const World& world,
                                              SpawnPoints& points, int number,
                                              FloorKind kind,
                                              std::uint32_t seed) const;

    void embody_crowd(Registry& ecs, NpcPool& pool, const World& world,
                      const FloorRooms& zones, const SpawnPoints& points,
                      int number, FloorRow& row, std::vector<Entity>& bodies,
                      LayerId layer, NpcId& playerId, Entity& outPlayer,
                      std::uint64_t tick);

    void embody_mobs(Registry& ecs, const World& world, int number,
                     const FloorRow& row, const SpawnPoints& points,
                     std::vector<Entity>& bodies, LayerId layer,
                     std::uint64_t tick);

    bool embody_saved(Registry& ecs, NpcPool& pool, const World& world, ModuleId m,
                      int number, const FloorRow& row, LayerId layer, NpcId seat,
                      Entity& outPlayer, std::uint64_t tick);

    FloorColumn* column_ = nullptr;
    FloorDeltas* deltas_ = nullptr;
    std::shared_ptr<FloorEntityState> things_[kMaxModules];
    std::shared_ptr<FloorEntityState> prebuildThings_;
    bool restored_[kMaxModules] = {};
    bool prebuildRestored_ = false;
    std::shared_future<void> fold_;
    std::vector<Entity> bodies_[kMaxModules];
    std::unique_ptr<AntourageBake> antourage_[kMaxModules];
    std::unique_ptr<SpawnPoints> points_[kMaxModules];
    std::unique_ptr<FloorRooms> zones_[kMaxModules];
    std::unique_ptr<FloorLightFields> fields_[kMaxModules];
    std::vector<LayerId> freeSlots_;
    ModuleId prebuildModule_ = kInvalidModule;
    int prebuildNumber_ = FloorRegistry::kNoFloor;
    LayerId prebuildSlot_ = kInvalidLayer;
    std::unique_ptr<AntourageBake> prebuildBake_;
    std::unique_ptr<FloorRooms> prebuildZones_;
    std::unique_ptr<SpawnPoints> prebuildPoints_;
    std::unique_ptr<FloorLightFields> prebuildFields_;
    float prebuildWorldMs_ = 0.0f;
    int keepRadius_ = 0;
    StreamerDiagnostics diag_{};
};

} // namespace giga::game
