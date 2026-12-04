#pragma once

#include <cstdint>

#include "game/floor_spec.h"
#include "game/npc_pool.h"

namespace giga::game {

// floor — знаковый int: метки этажей бывают отрицательными (kMinFloor = -127)
NpcId seed_floor_from_spec(NpcPool& pool, int floor, const FloorSpec& spec,
                           std::uint32_t seed);

void seed_pocket(NpcPool& pool, NpcId id, int floor, const FloorSpec& spec,
                 std::uint32_t r);
void pocket_fill(std::uint16_t faction, std::uint8_t age, int floor,
                 const char* module, std::uint32_t r, Inventory& inv);

NpcId seed_floor_population(NpcPool& pool, int floor, std::uint32_t n,
                            std::uint32_t seed);

void give_sheet(NpcPool& pool, NpcId id, const RpgStats& sheet);

// Deterministic stature (mm) for an age, matching the reference's rule: children
// scale up with age, adults settle around ~1.8 m with per-record variation.
std::uint16_t height_for_age(std::uint8_t age, std::uint32_t jitter);

} // namespace giga::game
