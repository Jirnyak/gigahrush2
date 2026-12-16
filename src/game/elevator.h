#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include <vector>

#include "game/fast_travel.h"
#include "game/floor_registry.h"
#include "game/network.h"
#include "game/npc_pool.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga::game {

struct NoiseField;

struct RideResult {
    Entity player = entt::null;
    LayerId layer = kInvalidLayer;
    int floor = 0;
    std::uint32_t movedTotal = 0;
    std::uint32_t movedBodies = 0;
    std::uint32_t movedOther = 0;
    bool moved = false;
};

std::uint32_t floor_ride_ms(int floor);
std::uint32_t elevator_ride_ms(int fromFloor, int toFloor);
std::uint32_t elevator_ride_ticks(int fromFloor, int toFloor);

bool in_cabin(const vec3& pos, const CabinCell& cabin);
bool elevator_cabin_powered(const NetworkField* network, const CabinCell& cabin,
                            std::uint64_t simTick = 0u);
quat cabin_frame_rotation(const GravityFrame& fromFrame,
                          const GravityFrame& dstFrame);

struct CabinCargo {
    std::vector<Entity> e;
    std::vector<std::uint8_t> clampToCabin;
    CabinCell from{};
    GravityFrame frame{};
    Entity rider = entt::null;
};

CabinCell ride_from_cell(const Registry& reg, Entity rider, int hub,
                         std::uint8_t coord, const GravityFrame& frame);
CabinCell ride_to_cell(CabinCell from, int hub, std::uint8_t coord,
                       const GravityFrame& frame);

// Груз уходит со слоя (layer = kInvalidLayer) до cabin_arrive: этаж отправления пишется без него, назначения готовится до него
bool cabin_depart(Registry& reg, const NpcPool& pool, LayerId fromLayer,
                  CabinCell from, const GravityFrame& fromFrame, bool sweep,
                  Entity rider, CabinCargo& out, NoiseField* noise = nullptr);
RideResult cabin_arrive(Registry& reg, NpcPool& pool, const CabinCargo& cargo,
                        int dstFloor, LayerId dstLayer, CabinCell dst,
                        const GravityFrame& dstFrame,
                        Entity* outMovedBodies = nullptr,
                        std::uint32_t outMovedCap = 0,
                        std::uint32_t* outMovedWritten = nullptr,
                        NoiseField* noise = nullptr);

RideResult ride_elevator_cabin(Registry& reg, NpcPool& pool,
                               const FloorRegistry& registry,
                               int fromFloor, int dstFloor,
                               CabinCell fromCabin, CabinCell dstCabin,
                               const GravityFrame& fromFrame = regime_frame(GravityRegime::NegZ),
                               const GravityFrame& dstFrame = regime_frame(GravityRegime::NegZ),
                               Entity* outMovedBodies = nullptr,
                               std::uint32_t outMovedCap = 0,
                               std::uint32_t* outMovedWritten = nullptr,
                               const NetworkField* network = nullptr,
                               std::uint64_t simTick = 0u,
                               NoiseField* noise = nullptr);

RideResult ride_elevator(Registry& reg, NpcPool& pool,
                         const FloorRegistry& registry, Entity rider,
                         int fromFloor, int dir, std::uint8_t arrivalCoord,
                         int landHub = -1,
                         const GravityFrame& fromFrame = regime_frame(GravityRegime::NegZ),
                         const GravityFrame& dstFrame = regime_frame(GravityRegime::NegZ),
                         Entity* outMovedBodies = nullptr,
                         std::uint32_t outMovedCap = 0,
                         std::uint32_t* outMovedWritten = nullptr,
                         const NetworkField* network = nullptr,
                         std::uint64_t simTick = 0u,
                         NoiseField* noise = nullptr);

} // namespace giga::game
