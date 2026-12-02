#pragma once

#include <cstdint>

#include "game/faction.h"

namespace giga::game {

enum class VendorKind : std::uint8_t {
    Citizen = 0,     // the default: buy 1.15, sell 0.85
    Scientist,       // pays better: sell 0.92
    Wild,            // pays worse: sell 0.72
    Count
};

// Buy multiplier — what taking a partner's goods costs above face value. One
// rate for everyone, because the reference authors one.
inline constexpr float kBuyMult = 1.15f;

// Sell multipliers by vendor kind, indexed by VendorKind.
inline constexpr float kSellMult[static_cast<std::size_t>(VendorKind::Count)] = {
    0.85f, 0.92f, 0.72f
};

VendorKind vendor_kind_for(Faction who);

} // namespace giga::game
