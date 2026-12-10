#pragma once

#include <cstdint>
#include <type_traits>

#include "ecs/registry.h"
#include "game/effect_table.h"
#include "game/quantity.h"

namespace giga::game {

struct EffectSlots {
    std::uint64_t until[kEffectCount] = {};
};
static_assert(std::is_trivially_copyable_v<EffectSlots>);

bool effect_apply(Registry& reg, Entity e, EffectId id, std::uint64_t tick);

void effect_restore(Registry& reg, Entity e, const EffectSlots& slots,
                    std::uint64_t tick);

float body_quantity(const Registry& reg, Entity e, Quantity q, std::uint64_t tick);
std::uint16_t body_e3(const Registry& reg, Entity e, Quantity q, std::uint64_t tick);
std::uint16_t body_max_hp(const Registry& reg, Entity e, std::uint64_t tick);
std::uint16_t body_max_psi(const Registry& reg, Entity e, std::uint64_t tick);


bool effects_any(const EffectSlots& s, std::uint64_t tick);

} // namespace giga::game
