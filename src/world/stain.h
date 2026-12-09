#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "world/material_props.h"

namespace giga {

class World;

// Additive per-atom RGB; {0,0,0} is unpainted so empty pages fold away.
struct StainRGB {
    std::uint8_t r = 0, g = 0, b = 0;
    bool operator==(const StainRGB& o) const {
        return r == o.r && g == o.g && b == o.b;
    }
};

inline constexpr const char* kStainFieldName = "stain";
// Matches VoxelMirror::kStainPageCap (24 MiB CPU / 32 MiB GPU).
inline constexpr std::size_t kStainPageBudget = 16384u;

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

std::size_t stain_live_pages(const World& w);
std::size_t stain_page_slots(const World& w);

bool stain_clear_atom(World& w, int gx, int gy, int gz,
                      std::vector<std::uint32_t>* dirty = nullptr);
bool stain_clear_cell(World& w, std::uint32_t ci,
                      std::vector<std::uint32_t>* dirty = nullptr);
std::size_t stain_clear_all(World& w,
                            std::vector<std::uint32_t>* dirty = nullptr);

std::size_t stain_fade(World& w, std::uint8_t delta, std::size_t& cursor,
                       std::size_t cellsToScan,
                       std::vector<std::uint32_t>* dirty = nullptr);

std::size_t stain_reclaim_empty(World& w,
                                std::vector<std::uint32_t>* dirty = nullptr,
                                bool compact = false);

}
