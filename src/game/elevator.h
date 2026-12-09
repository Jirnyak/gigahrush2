#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/floor_registry.h"
#include "game/npc_pool.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga::game {

struct CabinCell {
    std::uint8_t cx = 0;
    std::uint8_t cy = 0;
    std::uint8_t cz = 0;
};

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
quat cabin_frame_rotation(const GravityFrame& fromFrame,
                          const GravityFrame& dstFrame);

RideResult ride_elevator_cabin(Registry& reg, NpcPool& pool,
                               const FloorRegistry& registry,
                               int fromFloor, int dstFloor,
                               CabinCell fromCabin, CabinCell dstCabin,
                               const GravityFrame& fromFrame = regime_frame(GravityRegime::NegZ),
                               const GravityFrame& dstFrame = regime_frame(GravityRegime::NegZ),
                               Entity* outMovedBodies = nullptr,
                               std::uint32_t outMovedCap = 0,
                               std::uint32_t* outMovedWritten = nullptr);

RideResult ride_elevator(Registry& reg, NpcPool& pool,
                         const FloorRegistry& registry, Entity rider,
                         int fromFloor, int dir, std::uint8_t arrivalCoord,
                         int landHub = -1,
                         const GravityFrame& fromFrame = regime_frame(GravityRegime::NegZ),
                         const GravityFrame& dstFrame = regime_frame(GravityRegime::NegZ),
                         Entity* outMovedBodies = nullptr,
                         std::uint32_t outMovedCap = 0,
                         std::uint32_t* outMovedWritten = nullptr);

} // namespace giga::game
