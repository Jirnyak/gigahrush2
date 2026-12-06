#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/condition_atom.h"
#include "game/inventory.h"

namespace giga::game {

class NpcPool;
struct SamosborState;

struct BodyView {
    const Registry* reg = nullptr;
    const NpcPool* pool = nullptr;
    const std::uint64_t* tick = nullptr;
    const std::uint32_t* liveLayer = nullptr;
    const SamosborState* samosbor = nullptr;
};

bool body_answer(const BodyView& v, const CondAtom& a, Entity who, ItemId ctxItem,
                 std::int32_t& out);

}
