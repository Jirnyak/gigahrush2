#pragma once

#include <bit>
#include <cstdint>

#include "core/row_law.h"
#include "game/body_const.h"
#include "game/body_frame.h"
#include "game/brain.h"
#include "game/combat.h"
#include "game/demand.h"
#include "game/effect.h"
#include "game/equip.h"
#include "game/guide.h"
#include "game/investigate.h"
#include "game/item_table.h"
#include "game/look.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/needs.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/perceive.h"
#include "game/player_command.h"
#include "game/ranged_pick.h"
#include "game/room.h"
#include "game/serve.h"
#include "game/settle.h"
#include "game/verb_table.h"
#include "game/weapon_table.h"
#include "game/zone_nav.h"

namespace giga::game {

struct WordLeg {
    RoomId zone = kNoRoom;
    std::uint8_t cooldown = 0;
    std::uint8_t hops = 0;
};

inline WordLeg leg_of(std::uint32_t word, const ZoneNav& zones) {
    WordLeg leg = std::bit_cast<WordLeg>(word);
    if (leg.zone > zones.dist.zones) leg.zone = kNoRoom;
    return leg;
}

inline std::uint32_t leg_word(const WordLeg& leg) { return std::bit_cast<std::uint32_t>(leg); }

} // namespace giga::game

GIGA_ROW_BYTES(giga::game::WordLeg, 4);
