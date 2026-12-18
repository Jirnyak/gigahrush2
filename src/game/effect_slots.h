#pragma once

#include <cstdint>
#include <type_traits>

#include "game/effect_table.h"

namespace giga::game {

struct EffectSlots {
    std::uint64_t until[kTimedEffectCount] = {};
};
static_assert(std::is_trivially_copyable_v<EffectSlots>);

inline std::uint64_t effect_until(const EffectSlots& s, EffectId id) {
    if (id >= kEffectCount || kEffectTimedSlot[id] == kNoTimedSlot) return 0;
    return s.until[kEffectTimedSlot[id]];
}

} // namespace giga::game
