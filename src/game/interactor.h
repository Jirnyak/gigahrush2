#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/condition_table.h"
#include "game/inventory.h"
#include "world/level_stack.h"

namespace giga::game {

using LockCheckFn = bool (*)(void* user, Entity actor, CondId cond,
                             ItemId item);

struct LockGate {
    LockCheckFn eval = nullptr;
    void* user = nullptr;

    bool allows(Entity actor, CondId cond,
                ItemId item = kInvalidItem) const noexcept {
        if (cond == kNoCond) return true;
        return eval != nullptr && eval(user, actor, cond, item);
    }
};

struct InteractLock {
    CondId cond = kNoCond;
};

CondId interact_lock(const Registry& reg, Entity e);
void attach_interact_lock(Registry& reg, Entity e, CondId cond,
                          ItemId needItem = kInvalidItem);
bool interact_can_access(const Registry& reg, Entity e, Entity actor,
                         const LockGate& gate);

struct InteractorCensus {
    std::uint32_t hangs = 0;
    std::uint32_t serve = 0;
    std::uint64_t print = 0;
};
InteractorCensus interactor_census(const Registry& reg, LayerId layer);

} // namespace giga::game
