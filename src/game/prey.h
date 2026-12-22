#pragma once

#include <cstdint>

#include "game/faction.h"
#include "game/object_ref.h"

namespace giga::game {

class NpcPool;

std::uint8_t body_row(const NpcPool& pool, NpcId id);

struct FoeMasks {
    std::uint8_t of[kFactionCount] = {};
};
static_assert(kFactionCount <= 8, "строка маски — u8: бит на фракцию");

bool foe_pair(const NpcPool& pool, const FoeMasks& foes,
              bool selfIsMob, NpcId selfId, bool otherIsMob, NpcId otherId);

}
