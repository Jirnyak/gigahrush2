#pragma once
#include <cstdint>
#include <vector>

#include "core/math.h"

namespace giga {

class World;

// One stained atom's colour. Additive with per-channel saturation; {0,0,0} is
// the unpainted base, so a page that fades back to black folds away.
struct StainRGB {
    std::uint8_t r = 0, g = 0, b = 0;
    bool operator==(const StainRGB& o) const {
        return r == o.r && g == o.g && b == o.b;
    }
};

inline constexpr const char* kStainFieldName = "stain";

// Substance colours — the data rows of the layer. Mixing needs no rules:
// channels add, so blood-then-urine IS their blend.
inline constexpr StainRGB kStainBlood{150, 12, 10};
inline constexpr StainRGB kStainUrine{140, 120, 25};

std::uint32_t stain_paint(World& w, int gx, int gy, int gz, StainRGB add);

std::int32_t stain_splat(World& w, vec3 origin, vec3 bias, float reach,
                         int rays, StainRGB colour, std::uint32_t seed,
                         std::vector<std::uint32_t>& dirty);

} // namespace giga
