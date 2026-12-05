#pragma once

#include "ecs/registry.h"
#include "game/condition_table.h"
#include "game/inventory.h"

namespace giga::game {

class NpcPool;

struct CondCtx {
    const Registry* reg = nullptr;
    const NpcPool* pool = nullptr;
    Entity self = entt::null;
    ItemId item = kInvalidItem;
    std::int32_t amount = 0;
    Entity partner = entt::null;
};

bool cond_eval(const CondCtx& ctx, CondId id);

}
