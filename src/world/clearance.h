#pragma once

#include <cstdint>

namespace giga {

struct SubMask;
class MacroGrid;

int face_open_lanes(const SubMask& a, const SubMask& b, int axis);

std::uint8_t face_clearance_at(const MacroGrid& grid, int x, int y, int z,
                               int axis);

}
