#pragma once

#include <cstdint>

#include "game/faction.h"
#include "game/rpg.h"

namespace giga::game {

class NpcPool;

struct FoeMasks {
    std::uint16_t of[kFactionCount] = {};
    std::int8_t rel[kFactionCount][kFactionCount] = {};
};
static_assert(kFactionCount <= 16, "строка маски — u16: бит на фракцию");

bool foe_pair(const NpcPool& pool, const FoeMasks& foes, const BodySide& a, const BodySide& b);

}
