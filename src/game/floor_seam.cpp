#include "game/floor_seam.h"

#include <cstddef>

#include "core/rng.h"
#include "game/faction.h"
#include "game/room.h"

namespace giga::game {

std::uint16_t floor_room_owner(unsigned seed, int number, std::uint32_t roomIdx,
                               std::uint16_t tags) {
    if ((tags & kRoomTagHermetic) != 0) return 0;
    const FloorClaimRow* row = nullptr;
    for (const FloorClaimRow& c : kFloorClaims)
        if (c.number == number) row = &c;
    if (row == nullptr) return 0;
    std::uint32_t totalWeight = 0;
    for (std::size_t f = 0; f < kSocietyCount; ++f)
        totalWeight += row->mix[f];
    if (totalWeight == 0) return 0;
    const std::uint32_t h = hash_u32(
        static_cast<std::uint32_t>(seed) ^
        (roomIdx * 0x9E3779B9u) ^
        (static_cast<std::uint32_t>(number) * 0x85EBCA6Bu) ^
        0x4F574E52u);
    std::uint32_t pick = h % totalWeight;
    for (std::size_t f = 0; f < kSocietyCount; ++f) {
        const std::uint32_t w = row->mix[f];
        if (w == 0) continue;
        if (pick < w) return static_cast<std::uint16_t>(f + 1u);
        pick -= w;
    }
    return 0;
}

} // namespace giga::game
