#pragma once

#include <cstdint>

#include "game/npc_pool.h"

namespace giga::game {

struct NpcRef {
    NpcId id = kInvalidNpc;
    // поколение слота при воплощении: слоты записей переиспользуются, голый id указал бы на наследника
    std::uint16_t gen = 0;
};

inline bool npc_ref_current(const NpcPool& pool, const NpcRef& ref) {
    return pool.valid(ref.id) && pool.generation(ref.id) == ref.gen;
}

}
