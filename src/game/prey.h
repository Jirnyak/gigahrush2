#pragma once

#include <cstdint>

#include "game/faction.h"
#include "game/object_ref.h"

namespace giga::game {

class NpcPool;

std::uint8_t body_row(const NpcPool& pool, NpcId id);

struct FoeMasks {
    std::uint16_t of[kFactionCount] = {};
};
static_assert(kFactionCount <= 16, "строка маски — u16: бит на фракцию");

bool foe_pair(const NpcPool& pool, const FoeMasks& foes,
              bool selfIsMob, NpcId selfId, bool otherIsMob, NpcId otherId);

}
