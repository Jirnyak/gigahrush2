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
std::int32_t pocket_fill(std::uint16_t faction, int floor, const char* module,
                         std::uint32_t r, Inventory& inv);

NpcId seed_floor_population(NpcPool& pool, int floor, std::uint32_t n,
                            std::uint32_t seed);

void give_sheet(NpcPool& pool, NpcId id, const RpgStats& sheet);

void assign_npc_name(NpcPool& pool, NpcId id, std::uint32_t r,
                     const char* inheritSurname = nullptr);

std::uint16_t height_for_age(std::uint8_t age, std::uint32_t jitter);

} // namespace giga::game
