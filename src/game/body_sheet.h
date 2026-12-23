#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/npc_pool.h"

namespace giga::game {

struct BodySheet {
    // пусто — тела нет в живых или у него нет здоровья
    std::int16_t* hp = nullptr;
    std::int16_t hpCap = 0;
};

BodySheet body_sheet(Registry& reg, NpcPool& pool, Entity e);

}
