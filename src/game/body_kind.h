#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/inventory.h"
#include "game/mob_table.h"
#include "game/rpg.h"

namespace giga::game {

// есть у живого тела и только у него: труп вид теряет
struct BodyKind {
    std::uint8_t row = 0;
};

// лист и здоровье тела, которого нет среди записей мира
struct OwnSheet {
    std::int16_t hp = 0;
    RpgStats rpg;
};

// сумка того же тела: у записи она в пуле
struct Bag {
    Inventory inv{};
};

inline void kind_put(Registry& reg, Entity e, MobKind kind) {
    reg.emplace_or_replace<BodyKind>(e, BodyKind{static_cast<std::uint8_t>(kind)});
}

inline void kind_drop(Registry& reg, Entity e) {
    reg.remove<BodyKind>(e);
    reg.remove<OwnSheet>(e);
}

inline const MobDef* kind_row(const Registry& reg, Entity e) {
    const BodyKind* k = reg.try_get<const BodyKind>(e);
    return k != nullptr ? &mob_def(static_cast<MobKind>(k->row)) : nullptr;
}

}
