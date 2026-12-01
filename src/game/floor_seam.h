// КОНТРАКТ ШВА МОДУЛЯ ЭТАЖА — то, что сборщик и модуль знают оба (класс M).
// Модуль видит его через окно ([floor_window.h]), сборщик ([floor_gen.h]) — прямо.
// До 2026-12-01 контракт жил в самом сборщике, и окно включало сборщик целиком:
// `floor_gen → floors/* → floor_window → floor_gen` — кольцо из пяти модулей
// (CANON S33, ацикличность). Теперь модуль знает контракт, а не сборщика.
#pragma once

#include <cstdint>

#include "ecs/registry.h"        // Registry — контекст постановки содержимого
#include "game/floor_spec.h"     // FloorSpec — строка правил модуля
#include "world/level_stack.h"   // LayerId

namespace giga {
class World;
}

namespace giga::game {

// Детерминированный выбор собственника комнаты (1..kFactionCount = faction + 1,
// 0 = нейтральная земля) по политике `FloorSpec::factionMix`. Гермозоны
// (`kRoomTagHermetic`) и вызов с `spec == nullptr` или нулевой суммой весов
// всегда возвращают 0.
std::uint16_t floor_room_owner(const FloorSpec* spec, unsigned seed, int number,
                               std::uint32_t roomIdx, std::uint16_t tags);

// КОНТЕКСТ РАССТАНОВКИ МОДУЛЯ — шаг 4 входа на этаж (`floor_place_content`,
// [floor_gen.h]): геометрия финальна, комнаты объявлены этим прибытием.
struct FloorRooms;
struct FloorPlaceCtx {
    Registry& reg;
    const World& world;      // ТОЛЬКО ЧИТАТЬ: геометрия финальна (шаг 3 входа)
    const FloorRooms& rooms; // комнаты УЖЕ объявлены этим прибытием
    const FloorSpec& spec;   // строка этажа — ею же диспатчится расстановщик
    LayerId layer;           // слой-слот: Transform помечается им
    int number;              // внутриигровой номер этажа
    unsigned seed;           // сид ЭТОГО этажа (тот же, что у его геометрии)
    // ЖИВОЙ СИМ-ТИК, и он обязателен без умолчания — ровно как у
    // `spawn_floor_mobs`/`spawn_mob_at` (CANON S22): авторский моб рождается с
    // ОКНОМ действия, открытым «сейчас», а окно без «сейчас» выразить нечем.
    // Поле завелось 2026-11-08 ВМЕСТЕ С ПЕРВЫМ ЧИТАТЕЛЕМ (`khrushi_place`
    // сажает по мобу на крышу); до того дня его здесь намеренно не было.
    std::uint64_t tick;
};

} // namespace giga::game
