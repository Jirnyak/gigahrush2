#pragma once

#include <cstddef>
#include <cstdint>

#include "game/faction.h"

namespace giga::game {

enum class VendorKind : std::uint8_t {
    Citizen = 0,
    Scientist,
    Wild,
    Count
};

inline constexpr float kBuyMult = 1.15f;

inline constexpr float kSellMult[static_cast<std::size_t>(VendorKind::Count)] = {
    0.85f, 0.92f, 0.72f
};
static_assert(kBuyMult > kSellMult[0] && kBuyMult > kSellMult[1] && kBuyMult > kSellMult[2],
              "kBuyMult must strictly exceed every kSellMult to prevent buy/sell arbitrage");

VendorKind vendor_kind_for(Faction who);

} // namespace giga::game
