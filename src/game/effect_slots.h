#pragma once

#include <cstdint>
#include <type_traits>

#include "game/effect_table.h"

namespace giga::game {

struct EffectSlots {
    std::uint64_t until[kTimedEffectCount] = {};
};
static_assert(std::is_trivially_copyable_v<EffectSlots>);

}
