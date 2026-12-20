#pragma once

#include <cstdint>

#include "core/row_law.h"
#include "ecs/registry.h"
#include "game/brain_table.h"
#include "game/brain_words.h"
#include "game/guide.h"
#include "game/npc_pool.h"
#include "game/object_ref.h"
#include "game/verb_table.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga {
class MacroGrid;
}

namespace giga::game {

class EventBus;
struct PlayerCommand;
struct ServeTick;

struct Claim {
    Deed what{};
};

inline void claim_put(Registry& reg, Entity e) { reg.emplace_or_replace<Claim>(e); }

inline void words_put(Registry& reg, Entity e) { reg.emplace_or_replace<BrainWords>(e); }

inline void brain_drop(Registry& reg, Entity e) {
    reg.remove<Claim>(e);
    reg.remove<BrainWords>(e);
}

inline Claim& claim_of(Registry& reg, Entity e) { return reg.get<Claim>(e); }

inline BrainWords& body_words(Registry& reg, Entity e) { return reg.get<BrainWords>(e); }

inline RoomId claim_zone(const Claim& c) {
    return c.what.object.kind == ObjectKind::Zone ? static_cast<RoomId>(c.what.object.id)
                                                  : kNoRoom;
}

inline void claim_say(Claim& c, VerbId verb, RoomId zone) {
    c.what = Deed{zone == kNoRoom ? ObjectRef{} : ObjectRef{ObjectKind::Zone, {}, 0, zone}, 0,
                  verb};
}

struct BrainCtx {
    Registry& reg;
    NpcPool& pool;
    FloorRooms& rooms;
    EventBus& bus;
    ServeTick& serve;
    const ZoneNav& zones;
    const MacroGrid& grid;
    const GravityField* gravity;
    GravityFrame gf;
    SteerGround ground;
    LayerId layer;
    std::uint64_t tick;
    double now;
    float dt;
};

struct BrainSelf {
    Entity e;
    NpcId id;
    BrainId brain;
    Claim& claim;
    BrainWords& words;
    const PlayerCommand* command = nullptr;
};

}

GIGA_ROW_BYTES(giga::game::Claim, 16);
