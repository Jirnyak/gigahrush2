#include "game/floor_seam.h"

#include <cstddef>

#include "core/rng.h"            // hash_u32 — детерминированный жребий
#include "game/faction.h"        // kFactionCount
#include "game/room.h"           // kRoomTagHermetic

namespace giga::game {

std::uint16_t floor_room_owner(const FloorSpec* spec, unsigned seed, int number,
                               std::uint32_t roomIdx, std::uint16_t tags) {
    if (spec == nullptr || (tags & kRoomTagHermetic) != 0) return 0;
    std::uint32_t totalWeight = 0;
    for (std::size_t f = 0; f < kFactionCount; ++f)
        totalWeight += spec->factionMix[f];
    if (totalWeight == 0) return 0;
    const std::uint32_t h = hash_u32(
        static_cast<std::uint32_t>(seed) ^
        (roomIdx * 0x9E3779B9u) ^
        (static_cast<std::uint32_t>(number) * 0x85EBCA6Bu) ^
        0x4F574E52u);
    std::uint32_t pick = h % totalWeight;
    for (std::size_t f = 0; f < kFactionCount; ++f) {
        const std::uint32_t w = spec->factionMix[f];
        if (w == 0) continue;
        if (pick < w) return static_cast<std::uint16_t>(f + 1u);
        pick -= w;
    }
    return 0;
}

} // namespace giga::game
