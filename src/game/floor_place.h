#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/registry.h"
#include "game/faction.h"
#include "world/types.h"

namespace giga::game {

inline constexpr int kPlaceBlockDim = kMacroDim / 8;
inline constexpr float kPlaceBlockM = kWorldExtent / static_cast<float>(kPlaceBlockDim);
inline constexpr std::size_t kPlaceBlocks =
    static_cast<std::size_t>(kPlaceBlockDim) * kPlaceBlockDim * kPlaceBlockDim;
inline constexpr std::size_t kPlaceSides = kFactionCount + 1;
inline constexpr std::uint8_t kPlaceSideBeast = static_cast<std::uint8_t>(kFactionCount);
inline constexpr std::uint32_t kPlaceNone = 0xFFFFFFFFu;
static_assert(kPlaceSides <= 16, "маска сторон места — u16");

struct PlaceBody {
    Entity e;
    vec3 pos;
    std::uint8_t side;
};

struct FloorPlace {
    std::vector<PlaceBody> bodies;
    std::vector<std::uint32_t> next;
    std::vector<std::uint32_t> head =
        std::vector<std::uint32_t>(kPlaceSides * kPlaceBlocks, kPlaceNone);
    std::vector<std::uint32_t> touched;
};

inline int place_block_coord(float v) {
    return static_cast<int>(std::floor(wrapf(v, kWorldExtent) / kPlaceBlockM)) &
           (kPlaceBlockDim - 1);
}

inline std::size_t place_block_index(int bx, int by, int bz) {
    const int m = kPlaceBlockDim - 1;
    return static_cast<std::size_t>(bx & m) +
           static_cast<std::size_t>(by & m) * kPlaceBlockDim +
           static_cast<std::size_t>(bz & m) * kPlaceBlockDim * kPlaceBlockDim;
}

inline void place_clear(FloorPlace& p) {
    for (const std::uint32_t h : p.touched) p.head[h] = kPlaceNone;
    p.touched.clear();
    p.bodies.clear();
    p.next.clear();
}

inline void place_put(FloorPlace& p, Entity e, const vec3& pos, std::uint8_t side) {
    const std::uint32_t i = static_cast<std::uint32_t>(p.bodies.size());
    p.bodies.push_back(PlaceBody{e, pos, side});
    const std::uint32_t h = static_cast<std::uint32_t>(
        side * kPlaceBlocks +
        place_block_index(place_block_coord(pos.x), place_block_coord(pos.y),
                          place_block_coord(pos.z)));
    if (p.head[h] == kPlaceNone) p.touched.push_back(h);
    p.next.push_back(p.head[h]);
    p.head[h] = i;
}

template <class Visit>
void place_near(const FloorPlace& p, const vec3& at, float radiusM, std::uint16_t sides,
                Visit&& visit) {
    const int r = static_cast<int>(std::ceil(radiusM / kPlaceBlockM));
    if (!(radiusM >= 0.0f) || 2 * r + 1 >= kPlaceBlockDim) {
        for (std::uint32_t i = 0; i < p.bodies.size(); ++i)
            if (((sides >> p.bodies[i].side) & 1u) != 0u) visit(i);
        return;
    }
    const int cx = place_block_coord(at.x);
    const int cy = place_block_coord(at.y);
    const int cz = place_block_coord(at.z);
    for (std::size_t s = 0; s < kPlaceSides; ++s) {
        if (((sides >> s) & 1u) == 0u) continue;
        for (int dz = -r; dz <= r; ++dz)
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx)
                    for (std::uint32_t i =
                             p.head[s * kPlaceBlocks + place_block_index(cx + dx, cy + dy, cz + dz)];
                         i != kPlaceNone; i = p.next[i])
                        visit(i);
    }
}

} // namespace giga::game
