#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "world/gravity.h"
#include "world/types.h"

namespace giga {

struct SubMask;
class MacroGrid;

struct StandBox {
    std::uint8_t n[3] = {0, 0, 0};
};

StandBox stand_box(vec3 half);

struct StandWindow {
    bool open = false;
    std::uint8_t u = 0;
    std::uint8_t v = 0;
};

struct StandField {
    std::vector<std::uint32_t> cells;
    StandBox box{};
    GravityRegime regime = GravityRegime::Zero;

    bool built() const { return !cells.empty(); }

    bool rest(int x, int y, int z) const {
        return (cells[macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z))] >> kRestBit) & 1u;
    }

    StandWindow window(int x, int y, int z, int dir) const {
        const int axis = dir >> 1;
        if ((dir & 1) == 0) {
            if (axis == 0) x -= 1;
            else if (axis == 1) y -= 1;
            else z -= 1;
        }
        const std::uint32_t f =
            cells[macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z))] >> (kFaceBits * axis);
        return StandWindow{(f & 1u) != 0u, static_cast<std::uint8_t>((f >> 1) & 7u),
                           static_cast<std::uint8_t>((f >> 4) & 7u)};
    }

    std::size_t bytes() const { return cells.capacity() * sizeof(std::uint32_t); }

    bool build(const MacroGrid& grid, StandBox b, GravityRegime r, int threads = 0);

    void patch(const MacroGrid& grid, int x, int y, int z);

    static constexpr int kFaceBits = 7;
    static constexpr int kRestBit = 3 * kFaceBits;
};

bool stand_cell_masks(const MacroGrid& grid, StandBox b, GravityRegime r, int x, int y,
                      int z, SubMask& fit, SubMask& stand);

} // namespace giga
