#pragma once

#include <cstdint>

#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/damage.h"
#include "game/mob_ref.h"
#include "game/npc_ref.h"

namespace giga::game {

enum class Decider : std::uint8_t {
    Human,
    Resident,
    Monster,
    None,
};

inline Decider decider_of(const Registry& reg, Entity e) {
    if (reg.all_of<Corpse>(e)) return Decider::None;
    if (reg.all_of<Controller>(e)) return Decider::Human;
    if (reg.all_of<MobRef>(e)) return Decider::Monster;
    if (reg.all_of<NpcRef>(e)) return Decider::Resident;
    return Decider::None;
}

} // namespace giga::game
