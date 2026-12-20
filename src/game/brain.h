#pragma once

#include <cstdint>

#include "core/row_law.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/brain_table.h"
#include "game/brain_words.h"
#include "game/damage.h"
#include "game/guide.h"
#include "game/mob_ref.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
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

struct Claim {
    Deed what{};
    Deed say{};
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

inline void claim_do(Claim& c, VerbId verb, RoomId zone) {
    c.what = Deed{zone == kNoRoom ? ObjectRef{} : ObjectRef{ObjectKind::Zone, {}, 0, zone}, 0,
                  verb};
}

inline void claim_utter(Claim& c, const Deed& phrase) { c.say = phrase; }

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

GIGA_ROW_BYTES(giga::game::Claim, 32);
