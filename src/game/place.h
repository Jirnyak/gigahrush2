#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/ai.h"
#include "game/inventory.h"
#include "game/npc_pool.h"
#include "game/room.h"
#include "game/zone_nav.h"
#include "world/level_stack.h"

namespace giga::game {
struct ServeTick;
class EventBus;
} // namespace giga::game

namespace giga {
struct GravityField;
} // namespace giga

namespace giga::game {

using DemandE3 = std::int16_t;

inline constexpr DemandE3 kDemandFull = 1000; // «хочу на всё»

inline constexpr DemandE3 kDemandWanderFloor = kVerbDemandFloorE3[kVerbWander];

void demand_from_needs_table(const Needs& n, std::size_t verbCount,
                             const std::uint8_t* needMask,
                             const std::uint16_t* weightE3,
                             const std::int16_t* floorE3,
                             const VerbId* patienceSource, DemandE3* out);

// Спрос ИЗ НУЖД: пишет весь вектор целиком (включая нули), чтобы у вызывающего
// не было способа передать недоинициализированный массив.
void demand_from_needs(const Needs& n, DemandE3 out[kVerbCount]);

void demand_add_health(float hp, float maxHp, DemandE3 out[kVerbCount]);

inline constexpr std::int32_t kPlacePathCostPerCell = 1;

std::int32_t place_interest(const Room& r, const DemandE3 demand[kVerbCount],
                            VerbId* topVerb = nullptr);
std::int32_t place_interest(const FloorRooms& fr, RoomId id,
                            const DemandE3 demand[kVerbCount],
                            VerbId* topVerb = nullptr);

int place_target_cell(const FloorRooms& fr, const Room& r, int cx, int cy, int cz,
                      int& tx, int& ty, int& tz);
int place_target_cell(const FloorRooms& fr, RoomId id, int cx, int cy, int cz,
                      int& tx, int& ty, int& tz);

std::int32_t place_cost(const FloorRooms& fr, const Room& r, int cx, int cy, int cz);
std::int32_t place_cost(const FloorRooms& fr, RoomId id, int cx, int cy, int cz);

// Лишнее тело стоит как путь в один бин: kPlacePathCostPerCell (1) × 8 клеток
inline constexpr std::int32_t kRoomCrowdCostPerExtra = kRoomBinEdge;

// Издержка переполнения комнаты `r` с точки `(cx, cy, cz)`. Если тело уже стоит
// внутри этой комнаты, само себя в числе лишних тел оно не считает (`occ - 1`).
std::int32_t place_crowd_cost(const FloorRooms& fr, const Room& r,
                              int cx, int cy, int cz);
std::int32_t place_crowd_cost(const FloorRooms& fr, RoomId id,
                              int cx, int cy, int cz);

// Пересчитать занятость комнат `fr.occupants` по живым воплощённым телам слоя
// (стоящие в комнате + уже направленные к ней по `ErrandPlan`).
void rooms_occupants_rebuild(FloorRooms& fr, const Registry& reg,
                             LayerId layer);

struct PlacePick {
    RoomId room = kNoRoom;      // kNoRoom = ничего не обгоняет место под ногами
    VerbId verb = static_cast<VerbId>(kVerbCount);
    std::int32_t score = 0;     // интерес − издержка
    std::int32_t cost = 0;      // издержка выбранного
    std::uint32_t judged = 0;   // СУЖДЕНИЙ комнат (комната в N бинах судится N раз)
    std::uint32_t bins = 0;
    std::uint32_t zoneDistSum = 0;
    std::uint32_t zoneDistBodies = 0;     // бинов осмотрено
};

PlacePick place_pick(const FloorRooms& fr, const DemandE3 demand[kVerbCount],
                     int cx, int cy, int cz,
                     const std::int32_t* carried = nullptr);

void carried_offer(const Inventory& inv, std::int32_t out[kVerbCount]);

struct ErrandPlan {
    RoomId room = kNoRoom;       // выбранное место; kNoRoom = цели нет
    VerbId verb = static_cast<VerbId>(kVerbCount);
    std::uint16_t picks = 0;     // сколько раз выбирал — телеметрия и соль стаггера
    float nextPickAt = 0.0f;
};

// Канал стаггера пере-выбора. Отдельный поток хеша от `kRethinkChannel`, чтобы
// фаза выбора места не коррелировала с фазой пере-решения интента.
inline constexpr const char* kPlaceRepickChannel = "place_repick";

// Что сделал один `place_errand_step`.
struct PlaceTick {
    std::uint32_t considered = 0;  // тел в области прохода
    std::uint32_t picked = 0;      // новых целей выбрано этим тиком
    std::uint32_t walking = 0;     // тел, которые проход ВЁЛ (забрал токен)
    std::uint32_t arrived = 0;     // дошедших этим тиком
    std::uint32_t unreachable = 0; // целей брошено: маршрута нет
    std::uint32_t edge = 0;        // из них — у края (сторож ведения)
    std::uint32_t offnav = 0;
    std::uint32_t idle = 0;        // тел без цели (делегируют wander_step)
    std::uint32_t serving = 0;
    std::uint32_t byVerb[kVerbCount] = {};
    std::uint32_t judged = 0;      // Σ суждений комнат — ЦЕНА запроса числом
    std::uint32_t bins = 0;
    std::uint32_t zoneDistSum = 0;
    std::uint32_t zoneDistBodies = 0;        // Σ осмотренных бинов
};

PlaceTick place_errand_step(Registry& reg, NpcPool& pool, FloorRooms& fr,
                            LayerId layer, double now, std::uint64_t tick,
                            const GravityField* gravity = nullptr,
                            const ZoneNav* zones = nullptr,
                            ServeTick* serve = nullptr,
                            EventBus* bus = nullptr,
                            const MacroGrid* grid = nullptr);

} // namespace giga::game

#include "core/row_law.h"

GIGA_ROW_BYTES(giga::game::ErrandPlan, 12);
