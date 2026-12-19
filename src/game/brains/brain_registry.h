#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/brain_table.h"
#include "game/guide.h"
#include "game/verb_table.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga {
class MacroGrid;
}

namespace giga::game {

struct BrainWordState {
    std::uint32_t words[8] = {};
};
static_assert(std::is_trivially_copyable_v<BrainWordState>,
              "BrainWordState must be trivially copyable POD");
static_assert(sizeof(BrainWordState) == 32,
              "BrainWordState is 8 agnostic u32 words per body");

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
    vec3 dangerGrad{0.0f, 0.0f, 0.0f};
    vec3 memoryAway{0.0f, 0.0f, 0.0f};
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
    std::uint8_t brainProfileId = 0;
    std::uint8_t currentVerb = kVerbNone;
    std::uint8_t gunSockets = 0;
    std::uint8_t readyGunSockets = 0;
    std::uint8_t meleeSockets = 0;
    std::uint8_t heardDb = 0;
    std::uint8_t wanderPack = 0;
    bool hasLook = false;
    bool hasFoe = false;
    bool hasDangerGrad = false;
    bool hasMemoryAway = false;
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
    bool viaMemory = false;
    bool dropZone = false;
    bool offnav = false;
    bool edgeFail = false;
    bool routeFail = false;
    bool stepUpFail = false;
    bool noBearing = false;
};

using BrainDecideFn = void (*)(const BrainWorldView& world,
                               const BrainBodyView& body,
                               Entity self,
                               BrainWordState& state,
                               BrainRequest& out);

struct BrainModuleDesc {
    const char* id = nullptr;
    BrainDecideFn decide = nullptr;
    BrainDecideFn combat = nullptr;
};

inline constexpr std::size_t kMaxBrainModules = 32;

bool brain_register(const BrainModuleDesc& desc);
const BrainModuleDesc* brain_find(const char* id);

} // namespace giga::game
