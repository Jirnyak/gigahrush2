#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/condition_atom.h"
#include "game/inventory.h"

namespace giga::game {

class NpcPool;

struct BodyView {
    const Registry* reg = nullptr;
    const NpcPool* pool = nullptr;
    const std::uint64_t* tick = nullptr;
};

bool body_answer(const BodyView& v, const CondAtom& a, Entity who, ItemId ctxItem,
                 std::int32_t& out);

}
