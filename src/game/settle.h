#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "game/room.h"

namespace giga {
class MacroGrid;
class World;
enum class GravityRegime : std::uint8_t;
}

namespace giga::game {

void rooms_bake_anchors(FloorRooms& fr, const World& world);

}
