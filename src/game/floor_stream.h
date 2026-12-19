#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ecs/registry.h"
#include "game/elevator.h"
#include "game/floor_column.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/npc_pool.h"
#include "game/room.h"
#include "world/level_stack.h"
#include "game/antourage/antourage.h"

namespace giga::game {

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
    void init(LevelStack& stack, FloorColumn& column, int keepRadius = 0);

    void set_floor_restore(std::function<bool(World&, int)> fn) {
        restore_ = std::move(fn);
    }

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
                               Registry& ecs, NpcPool& pool, NpcId& playerId);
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
                        int landHub = -1);

    LayerId alloc_slot();
    void free_slot(LayerId slot);

    std::unique_ptr<AntourageBake> build_world_half(World& w, int number,
                                                    FloorKind kind,
                                                    std::uint32_t seed) const;

    std::unique_ptr<FloorRooms> declare_zones(int number, FloorKind kind,
                                              std::uint32_t seed) const;

    void embody_crowd(Registry& ecs, NpcPool& pool, const World& world,
                      const FloorRooms& zones, int number, FloorRow& row,
                      std::vector<Entity>& bodies, LayerId layer,
                      NpcId& playerId, Entity& outPlayer);

    FloorColumn* column_ = nullptr;
    std::vector<Entity> bodies_[kMaxModules];
    std::unique_ptr<AntourageBake> antourage_[kMaxModules];
    std::vector<LayerId> freeSlots_;
    ModuleId prebuildModule_ = kInvalidModule;
    int prebuildNumber_ = FloorRegistry::kNoFloor;
    LayerId prebuildSlot_ = kInvalidLayer;
    std::unique_ptr<AntourageBake> prebuildBake_;
    std::unique_ptr<FloorRooms> prebuildZones_;
    float prebuildWorldMs_ = 0.0f;
    int keepRadius_ = 0;
    StreamerDiagnostics diag_{};
    std::function<bool(World&, int)> restore_;
};

} // namespace giga::game
