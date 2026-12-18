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

struct RecordBirth {
    std::int16_t floor = kNoFloorLabel;
    std::uint8_t cx = 0, cy = 0, cz = 0;
    std::uint8_t age = 0;
    std::uint8_t sex = SexUnset;
    std::uint16_t heightMm = 0;
    std::uint32_t look = 0;
    std::uint16_t faction = 0;
    std::uint8_t brain = 0;
    RpgStats sheet{};
    PerkMask gifts{};
    const char* name = nullptr;
    const char* surname = nullptr;
};

void birth_record(NpcPool& pool, NpcId id, const RecordBirth& b);

struct NameRoll {
    const char* name;
    const char* surname;
};

NameRoll roll_name(std::uint8_t sex, std::uint32_t r,
                   const char* inheritSurname = nullptr);

std::uint16_t height_for_age(std::uint8_t age, std::uint32_t jitter);

} // namespace giga::game
