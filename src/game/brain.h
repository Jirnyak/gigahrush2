#pragma once

#include <cstdint>

#include "core/row_law.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/body_kind.h"
#include "game/brain_face.h"
#include "game/brain_table.h"
#include "game/brain_words.h"
#include "game/damage.h"
#include "game/guide.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/object_ref.h"
#include "game/prey.h"
#include "game/verb_table.h"
#include "world/gravity.h"
#include "world/types.h"

namespace giga {
class MacroGrid;
}

namespace giga::game {

struct FloorPlace;
struct ObjectPlace;
struct PlayerCommand;

inline void claim_put(Registry& reg, Entity e) { reg.emplace_or_replace<Claim>(e); }

inline void words_put(Registry& reg, Entity e) { reg.emplace_or_replace<BrainWords>(e); }

inline void brain_drop(Registry& reg, Entity e) {
    reg.remove<Claim>(e);
    reg.remove<BrainWords>(e);
}

inline Claim& claim_of(Registry& reg, Entity e) { return reg.get<Claim>(e); }

inline BrainWords& body_words(Registry& reg, Entity e) { return reg.get<BrainWords>(e); }

struct BrainCtx {
    Registry& reg;
    NpcPool& pool;
    FloorRooms& rooms;
    const ZoneNav& zones;
    const FloorPlace& place;
    const ObjectPlace& objects;
    FoeMasks foes;
    const MacroGrid& grid;
    const GravityField* gravity;
    GravityFrame gf;
    SteerGround ground;
    std::uint64_t tick;
    double now;
};

void brain_face(const BrainCtx& c, BrainSelf& s);

}
