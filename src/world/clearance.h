#pragma once

#include <cstdint>

namespace giga {

class MacroGrid;

std::uint8_t face_clearance_at(const MacroGrid& grid, int x, int y, int z,
                               int axis);

}
