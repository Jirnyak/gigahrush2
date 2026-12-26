#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/registry.h"
#include "game/faction.h"
#include "game/interact_table.h"
#include "game/rpg.h"
#include "world/types.h"

namespace giga::game {

inline constexpr int kPlaceBlockDim = kMacroDim / 8;
inline constexpr float kPlaceBlockM = kWorldExtent / static_cast<float>(kPlaceBlockDim);
inline constexpr std::size_t kPlaceBlocks =
    static_cast<std::size_t>(kPlaceBlockDim) * kPlaceBlockDim * kPlaceBlockDim;
inline constexpr std::uint32_t kPlaceNone = 0xFFFFFFFFu;
static_assert(kFactionCount <= 64, "маска ключей места — u64");

struct PlaceBody {
    Entity e;
    vec3 pos;
    BodySide side;
};

struct PlaceSpot {
    Entity e;
    vec3 pos;
};

// Вёдра блока 16 м по ключу: у тел ключ — сторона вражды, у навесов — строка интерактора
template <class Item, std::size_t Keys>
struct PlaceOf {
    std::vector<Item> bodies;
    std::vector<std::uint32_t> next;
    std::vector<std::uint32_t> head = std::vector<std::uint32_t>(Keys * kPlaceBlocks, kPlaceNone);
    std::vector<std::uint32_t> touched;
};

struct FloorPlace : PlaceOf<PlaceBody, kFactionCount> {};

struct ObjectPlace : PlaceOf<PlaceSpot, kInteractCount> {};
static_assert(kInteractCount <= 64, "маска ключей места — u64");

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

template <class Item, std::size_t Keys>
void place_clear(PlaceOf<Item, Keys>& p) {
    for (const std::uint32_t h : p.touched) p.head[h] = kPlaceNone;
    p.touched.clear();
    p.bodies.clear();
    p.next.clear();
}

template <class Item, std::size_t Keys>
void place_put(PlaceOf<Item, Keys>& p, std::size_t key, const Item& item) {
    const std::uint32_t i = static_cast<std::uint32_t>(p.bodies.size());
    p.bodies.push_back(item);
    const std::uint32_t h = static_cast<std::uint32_t>(
        key * kPlaceBlocks +
        place_block_index(place_block_coord(item.pos.x), place_block_coord(item.pos.y),
                          place_block_coord(item.pos.z)));
    if (p.head[h] == kPlaceNone) p.touched.push_back(h);
    p.next.push_back(p.head[h]);
    p.head[h] = i;
}

inline void place_put(FloorPlace& p, Entity e, const vec3& pos, const BodySide& side) {
    place_put(p, side.row, PlaceBody{e, pos, side});
}

template <class Item, std::size_t Keys, class Visit>
void place_near(const PlaceOf<Item, Keys>& p, const vec3& at, float radiusM, std::uint64_t keys,
                Visit&& visit) {
    const int r = static_cast<int>(std::ceil(radiusM / kPlaceBlockM));
    const bool all = !(radiusM >= 0.0f) || 2 * r + 1 >= kPlaceBlockDim;
    const int cx = place_block_coord(at.x);
    const int cy = place_block_coord(at.y);
    const int cz = place_block_coord(at.z);
    const int lo = all ? 0 : -r;
    const int hi = all ? kPlaceBlockDim - 1 : r;
    for (std::size_t s = 0; s < Keys; ++s) {
        if (((keys >> s) & 1u) == 0u) continue;
        for (int dz = lo; dz <= hi; ++dz)
            for (int dy = lo; dy <= hi; ++dy)
                for (int dx = lo; dx <= hi; ++dx)
                    for (std::uint32_t i =
                             p.head[s * kPlaceBlocks + place_block_index(cx + dx, cy + dy, cz + dz)];
                         i != kPlaceNone; i = p.next[i])
                        visit(i);
    }
}

}
