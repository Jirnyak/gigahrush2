#pragma once

#include <cstdint>

#include "core/row_law.h"
#include "ecs/registry.h"
#include "game/effect_slots.h"
#include "game/effect_table.h"
#include "game/quantity.h"

namespace giga::game {

class NpcPool;

// из whole очков вещи до шага съедено before, после — after; whole = 0 нельзя: на него делят
struct EffectPart {
    std::uint16_t before = 0;
    std::uint16_t after = 1;
    std::uint16_t whole = 1;
};

// разность накопленного, а не доля шага: иначе усечение шагов не сложится в целое
inline constexpr std::int64_t effect_part_of(std::int64_t total, EffectPart part) {
    return total * part.after / part.whole - total * part.before / part.whole;
}

bool effect_apply(Registry& reg, Entity e, EffectId id, std::uint64_t tick,
                  EffectPart part = {});

void effect_restore(Registry& reg, Entity e, const EffectSlots& slots,
                    std::uint64_t tick);

float body_quantity(const Registry& reg, Entity e, Quantity q, std::uint64_t tick);
std::uint16_t body_e3(const Registry& reg, Entity e, Quantity q, std::uint64_t tick);
// потолок запаса тела: Hpmax — здоровье, Psimax — пси; условия видит, как всякая величина тела
std::uint16_t body_ceiling(const Registry& reg, Entity e, Quantity q, std::uint64_t tick);

std::int16_t apply_heal(Registry& reg, NpcPool& pool, Entity e, std::int16_t amount,
                        std::uint64_t tick);

}

GIGA_ROW(giga::game::EffectPart);
