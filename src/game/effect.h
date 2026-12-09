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

EffectId effect_by_string(const char* id);

bool effect_apply(Registry& reg, Entity e, EffectId id, std::uint64_t tick);

bool effect_remove(Registry& reg, Entity e, EffectId id, std::uint64_t tick);

std::uint32_t effect_clear_quantity(Registry& reg, Entity e, Quantity q,
                                    std::uint64_t tick, bool debuffsOnly = false);

void effect_restore(Registry& reg, Entity e, const EffectSlots& slots,
                    std::uint64_t tick);

float effect_eval(const Registry& reg, Entity e, EffectId id, std::uint64_t tick);

bool effect_active(const Registry& reg, Entity e, EffectId id, std::uint64_t tick);

bool effect_mitigated(const Registry& reg, Entity e, EffectId id, std::uint64_t tick);

std::uint64_t effect_remaining_ticks(const Registry& reg, Entity e, EffectId id,
                                     std::uint64_t tick);

float body_quantity(const Registry& reg, Entity e, Quantity q, std::uint64_t tick);

float body_quantity_total(const Registry& reg, Entity e, Quantity q, std::uint64_t tick);

bool effects_any(const EffectSlots& s, std::uint64_t tick);

} // namespace giga::game
