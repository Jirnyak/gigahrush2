#pragma once

#include <cstdint>
#include <vector>

#include "world/gravity.h"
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

    bool touching(int x, int y, int z, int size) const {
        for (int dir = 0; dir < 6; ++dir)
            if (at(x, y, z, dir) < size) return true;
        return false;
    }

    bool supported(int x, int y, int z, int size, GravityRegime g) const {
        const CellStep d = regime_down(g);
        if (d.x == 0 && d.y == 0 && d.z == 0) return true; // Zero/Custom
        return at(x, y, z, static_cast<int>(g)) < size;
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

constexpr bool clearance_regime_is_nav_dir(GravityRegime r) {
    const int d = static_cast<int>(r);
    if (d < 0 || d > 5) return false;
    const int axis = d >> 1;                // как в at()
    const int sign = (d & 1) != 0 ? 1 : -1; // (dir&1)==0 — минус-сторона
    const CellStep s = regime_down(r);
    return s.x == (axis == 0 ? sign : 0) && s.y == (axis == 1 ? sign : 0) &&
           s.z == (axis == 2 ? sign : 0);
}
static_assert(clearance_regime_is_nav_dir(GravityRegime::NegX) &&
                  clearance_regime_is_nav_dir(GravityRegime::PosX) &&
                  clearance_regime_is_nav_dir(GravityRegime::NegY) &&
                  clearance_regime_is_nav_dir(GravityRegime::PosY) &&
                  clearance_regime_is_nav_dir(GravityRegime::NegZ) &&
                  clearance_regime_is_nav_dir(GravityRegime::PosZ),
              "порядок GravityRegime разошёлся с порядком dir в "
              "ClearanceField::at — supported() читает НЕ ТУ грань");
static_assert(regime_down(GravityRegime::Zero).x == 0 &&
                  regime_down(GravityRegime::Zero).z == 0 &&
                  regime_down(GravityRegime::Custom).z == 0,
              "Zero/Custom обзавелись направлением — ветка «опора везде» мертва");

} // namespace giga
