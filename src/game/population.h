#pragma once

#include <cstdint>

#include "game/floor_kind.h"
#include "game/npc_pool.h"

namespace giga::game {

NpcId seed_floor(NpcPool& pool, const FloorClaimRow& row, std::uint32_t seed);

inline constexpr BrainId kBrainDraw = static_cast<BrainId>(~BrainId{});
static_assert(kBrainCount <= kBrainDraw,
              "мозг «тянуть жребий» совпал бы со строкой таблицы мозгов");

struct RecordBirth {
    std::int16_t floor = kNoFloorLabel;
    std::uint8_t cx = 0, cy = 0, cz = 0;
    std::uint8_t age = 0;
    std::uint8_t sex = SexUnset;
    MobKind body = kPersonKind;
    std::uint16_t heightMm = 0;
    std::uint32_t look = 0;
    // строка пары «голова × причёска», 0 — бросает дверь рождения
    std::uint8_t hair = 0;
    std::uint16_t faction = 0;
    BrainId brain = kBrainDraw;
    // общий бросок мозга и причёски; номер записи к нему подмешивает дверь рождения
    std::uint32_t roll = 0;
    RpgStats sheet{};
    PerkMask gifts{};
    Inventory bag{};
    std::int32_t account = 0;
    const char* name = nullptr;
    const char* surname = nullptr;
};

void birth_record(NpcPool& pool, NpcId id, const RecordBirth& b);

void age_record(NpcPool& pool, NpcId id, std::uint8_t age, std::uint32_t roll);

struct NameRoll {
    const char* name;
    const char* surname;
};

NameRoll roll_name(std::uint8_t sex, std::uint32_t r,
                   const char* inheritSurname = nullptr);

std::uint16_t height_for_age(const MobDef& row, std::uint8_t age, std::uint32_t jitter);

}
