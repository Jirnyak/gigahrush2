#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/row_law.h"
#include "ecs/registry.h"
#include "game/brain_table.h"
#include "game/brain_words.h"
#include "game/guide.h"
#include "game/object_ref.h"
#include "game/verb_table.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga {
class MacroGrid;
}

namespace giga::game {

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

inline void claim_zone_set(Claim& c, RoomId zone) {
    c.what.object = zone == kNoRoom ? ObjectRef{} : ObjectRef{ObjectKind::Zone, {}, 0, zone};
}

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

struct BrainWorldView {
    GravityFrame gf{};
    SteerGround ground{};
    const ZoneNav* zones = nullptr;
    const MacroGrid* grid = nullptr;
    LayerId layer = 0;
    std::uint64_t tick = 0;
    double now = 0.0;
    float dt = 0.0f;
    void* driverCtx = nullptr;
    bool (*steerPursue)(void* ctx, Entity self, const vec3& pos,
                        const vec3& toTarget, const vec3& bearing,
                        float speed, SteerRank rank, Target& out) = nullptr;
    bool (*steerQuit)(void* ctx, Entity self, SteerRank rank, RoomId here) = nullptr;
    RoomId (*steerExit)(void* ctx, Entity self, const vec3& pos,
                        RoomId from, const vec3& want) = nullptr;
    bool (*steerStalled)(void* ctx, Entity self, RoomId target) = nullptr;
};

struct BrainBodyView {
    vec3 pos{0.0f, 0.0f, 0.0f};
    vec3 eye{0.0f, 0.0f, 0.0f};
    vec3 half{0.4f, 0.4f, 0.4f};
    vec3 lookDir{1.0f, 0.0f, 0.0f};
    vec3 foePos{0.0f, 0.0f, 0.0f};
    vec3 foeEye{0.0f, 0.0f, 0.0f};
    vec3 aimPoint{0.0f, 0.0f, 0.0f};
    vec3 friendlyAvoidDir{0.0f, 0.0f, 0.0f};
    std::uint32_t idSeed = 0;
    float stateTimer = 0.0f;
    float foeDist = -1.0f;
    float meleeReach = 0.0f;
    float moveSpeed = kWalkSpeedMps;
    float hpFrac = 1.0f;
    RoomId myZone = kNoRoom;
    RoomId wanderZone = kNoRoom;
    std::uint8_t currentVerb = kVerbNone;
    std::uint8_t gunSockets = 0;
    std::uint8_t readyGunSockets = 0;
    std::uint8_t meleeSockets = 0;
    std::uint8_t heardDb = 0;
    bool hasLook = false;
    bool hasFoe = false;
    bool hasAim = false;
    bool aimFresh = false;
    bool reloading = false;
    bool rapidGunInBurst = false;
    bool losBlocked = false;
    bool friendlyBlockingFire = false;
    bool climbs = false;
};

struct BrainRequest {
    Target steerTarget{};
    SteerRank steerRank = SteerRank::None;
    std::uint8_t triggerSockets = 0;
    bool hasSteer = false;
    bool offnav = false;
    bool edgeFail = false;
    bool routeFail = false;
    bool stepUpFail = false;
    bool noBearing = false;
};

using BrainDecideFn = void (*)(const BrainWorldView& world,
                               const BrainBodyView& body,
                               Entity self,
                               BrainWords& words,
                               BrainRequest& out);

} // namespace giga::game

GIGA_ROW_BYTES(giga::game::Claim, 16);
GIGA_ROW_BYTES(giga::game::WordLeg, 4);
