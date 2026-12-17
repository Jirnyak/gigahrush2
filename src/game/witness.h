#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/chronicle.h"
#include "game/deed.h"
#include "game/event_bus.h"
#include "game/faction_relations.h"
#include "game/npc_pool.h"
#include "game/perceive.h"
#include "game/room.h"
#include "game/verb_table.h"
#include "world/level_stack.h"

namespace giga {
class World;
template <class T>
class SubField;
}

namespace giga::game {

struct SoundField;
struct LightVisBake;
struct LampTable;

// Что сделал один проход свидетеля — наблюдения для HUD/тестов.
struct WitnessTick {
    std::uint32_t deeds = 0;     // деяний рассмотрено
    std::uint32_t witnessed = 0; // из них воспринято хотя бы кем-то
    std::uint32_t free = 0;      // занулено уместностью (комната предлагает)
    std::uint32_t changes = 0;   // сдвигов матрицы
    std::uint32_t filed = 0;
};

WitnessTick witness_step(Registry& reg, NpcPool& pool, FactionRelations& rel,
                         EventBus& bus, FloorRooms& rooms, Chronicle& chron,
                         const World& world, LayerId layer, std::int16_t floor,
                         std::uint64_t tick,
                         const SoundField* sound = nullptr,
                         const SubField<std::uint16_t>* subMat = nullptr,
                         const LightVisBake* lightVis = nullptr,
                         const LampTable* lamps = nullptr);

} // namespace giga::game
