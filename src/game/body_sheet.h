#pragma once

#include <iterator>

#include "ecs/registry.h"
#include "game/mob_table.h"
#include "game/npc_pool.h"
#include "game/rpg.h"

namespace giga::game {

static_assert(std::size(MobDef{}.attr) == kAttrCount && std::size(MobDef{}.perks) == kPerkWords,
              "анкета вида и лист тела — одни и те же слова");

// анкета, с которой вид рождается, на полном запасе
inline BodyBase body_base(const MobDef& row) {
    BodyBase b;
    b.hp = row.hp;
    b.killXp = row.value;
    b.level = row.tier;
    b.carryG = row.carryG;
    b.perks = row.perks;
    return b;
}

BodySheet body_sheet(Registry& reg, NpcPool& pool, Entity e);
BodySheetView body_sheet(const Registry& reg, const NpcPool& pool, Entity e);

}
