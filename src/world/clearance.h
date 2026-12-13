#pragma once

#include <cstdint>
#include <vector>

#include "world/types.h"

namespace giga {

struct SubMask;  // world/macro_grid.h — источник правды, 8³ атомов клетки
class MacroGrid;

int max_square(std::uint64_t bitmap);

std::uint8_t face_clearance(const SubMask& a, const SubMask& b, int axis);

std::uint8_t face_clearance_at(const MacroGrid& grid, int x, int y, int z,
                               int axis);

struct ClearanceField {
    std::vector<std::uint16_t> vals; // [macro_index] = c_x | c_y<<4 | c_z<<8

    bool built() const { return !vals.empty(); }

    std::uint8_t at(int x, int y, int z, int dir) const {
        const int axis = dir >> 1;
        if ((dir & 1) == 0) { // -axis: плюс-грань соседа снизу по оси
            if (axis == 0) x -= 1;
            else if (axis == 1) y -= 1;
            else z -= 1;
        }
        const std::size_t i =
            macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z));
        return static_cast<std::uint8_t>((vals[i] >> (4 * axis)) & 0xFu);
    }

    void build(const MacroGrid& grid);

    void patch(const MacroGrid& grid, int x, int y, int z);

    void set_face(int x, int y, int z, int axis, std::uint8_t v) {
        std::uint16_t& w =
            vals[macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z))];
        w = static_cast<std::uint16_t>(
            (w & ~(0xFu << (4 * axis))) |
            (static_cast<std::uint16_t>(v & 0xFu) << (4 * axis)));
    }
};

} // namespace giga
