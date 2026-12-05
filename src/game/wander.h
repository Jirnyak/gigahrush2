#pragma once

#include <cstdint>

#include "core/tick.h"
#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "game/guide.h"
#include "game/zone_nav.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"
#include "world/nav.h"

namespace giga {
struct GravityField;
}

namespace giga::game {

// Зона — RoomId (u16): зон на этаже тысячи, u8 их не назовёт; 2 + 1 + 1 = 4 без дырки
struct WanderTarget {
    RoomId zone = kNoRoom;      // зона-цель; kNoRoom = ноги ещё нет
    std::uint8_t cooldown = 0;  // staggered visits to wait before repathing
    std::uint8_t pack = 0;      // spawn group (MobRef::pack); 0 = walks alone
};
static_assert(sizeof(WanderTarget) == 4,
              "вся навигация агента — четыре байта: зона (u16) и два байта, "
              "купленных замером (стаггер пере-выбора и пачка)");

// 8 тиков при 125 Гц ≈ 16 решений в секунду: ходоку довольно, а цена — восьмая часть обхода
inline constexpr std::uint32_t kWanderPeriod = 8;

inline constexpr float kAggroRadius = 20.0f;

// Квант, а не решение: цель пачки — функция (пачка, эпоха), члены в разных слотах согласны
inline constexpr std::uint64_t kPackEpochTicks = 15u * static_cast<std::uint64_t>(kSimHz);

inline constexpr float kWanderLegMetres =
    15.0f * kWalkSpeedMps; // kPackEpochTicks / kSimHz × шаг ≈ 45.9 м

// Нога моба по его скорости, а не по шагу жителя: 15 с × 2.7 = 40.5 м длиннее kAggroRadius
inline constexpr float kMobMedianSpeedMps = 2.7f;  // медиана speed_mps, mobs.csv (СИ)
inline constexpr float kWanderLegMetresMob =
    15.0f * kMobMedianSpeedMps;  // 40.5 м

RoomId pack_target_zone(std::uint8_t pack, std::uint64_t tick,
                        std::uint32_t zones);

std::uint32_t wander_init(Registry& reg, LayerId layer);

struct WanderTick {
    std::uint32_t considered = 0;  // тел, ПОСЕЩЁННЫХ этим тиком (стаггер учтён)
    std::uint32_t walking = 0;     // тел, которым выдана скорость хода
    std::uint32_t arrived = 0;     // целей достигнуто этим тиком
    std::uint32_t repicked = 0;    // новых целей выбрано
    std::uint32_t unreachable = 0; // целей брошено: маршрута нет
    std::uint32_t offnav = 0;      // тело вне проходимого множества (нет зоны)
    std::uint32_t stepup = 0;
    std::uint32_t edge = 0;
    std::uint32_t chasing = 0;     // тел на прямой погоне (нав не спрашивался)
    std::uint32_t packed = 0;
    std::uint32_t zoneDistSum = 0;
    std::uint32_t zoneDistBodies = 0;
};

WanderTick wander_step(Registry& reg, const MacroGrid& grid, NpcPool& pool,
                       const ZoneNav& zones, LayerId layer, std::uint64_t tick,
                       const GravityField* gravity = nullptr);

} // namespace giga::game
