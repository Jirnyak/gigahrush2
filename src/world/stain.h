#pragma once
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "world/material_props.h"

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

inline constexpr StainRGB stain_of(CellType mat, std::uint8_t deposit) {
    const float r = kMatAlbedoR[mat], g = kMatAlbedoG[mat], b = kMatAlbedoB[mat];
    const float peak = r > g ? (r > b ? r : b) : (g > b ? g : b);
    if (peak <= 0.0f) return StainRGB{};
    const float k = static_cast<float>(deposit) / peak;
    return StainRGB{static_cast<std::uint8_t>(r * k + 0.5f),
                    static_cast<std::uint8_t>(g * k + 0.5f),
                    static_cast<std::uint8_t>(b * k + 0.5f)};
}

inline constexpr StainRGB kStainBlood = stain_of(kMatBlood, 150);

std::uint32_t stain_paint(World& w, int gx, int gy, int gz, StainRGB add);

std::int32_t stain_splat(World& w, vec3 origin, vec3 bias, float reach,
                         int rays, StainRGB colour, std::uint32_t seed,
                         std::vector<std::uint32_t>& dirty);

} // namespace giga
