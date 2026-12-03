#pragma once

#include <cstdint>
#include <type_traits>

#include "ecs/registry.h"
#include "game/effect_table.h"
#include "game/quantity.h"

namespace giga::game {

// слот на строку таблицы: повтор той же строки сливается в один срок, ёмкость — производное таблицы
struct EffectSlots {
    std::uint64_t until[kEffectCount] = {};
};
static_assert(std::is_trivially_copyable_v<EffectSlots>);

bool effect_apply(Registry& reg, Entity e, EffectId id, std::uint64_t tick);

float body_quantity(const Registry& reg, Entity e, Quantity q, std::uint64_t tick);

bool effects_any(const EffectSlots& s, std::uint64_t tick);

} // namespace giga::game
