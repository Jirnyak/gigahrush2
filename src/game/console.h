#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"
#include "game/inventory.h"

namespace giga {
class LevelStack;
}

namespace giga::game {

class FloorRegistry;
class FloorCatalog;
class NpcPool;
class EventBus;
class FloorStreamer;
struct FastTravelState;
struct ItemInstances;

enum class ConsoleRequest : std::uint32_t {
    Menu,      // toggle the pause menu
    Quit,      // quit to desktop
    Hud,       // toggle the HUD overlay
    Console,   // toggle the console overlay
    Mouselook, // toggle mouse look
    Fly,       // toggle fly — routed through the input bridge so it stays a
    Save,      // save the run
    Load,      // load the run
    Heal,      // survival one-shot (аптечка — мгновенно; деяния у `heal` нет)
    Relief,
    Door, Possess, Interact, // world interaction one-shots
    Throw,     // throw the best grenade in the bag ([combat.h] player_throw_step)
    // (Sell/Vendor/Resupply died with the pad shop — торговля стала сделкой
    // с телом на экране обыска, [conversation.md].)
    Elevator,  // toggle the shaft menu: the three KINDS of transition the manifesto
               // asks for (fast-travel / procedural down / procedural up) offered by
               // ONE set of 16 columns rather than three sets of 16 ([fast_travel.h])
    Craft,
    AttrStr, AttrAgi, AttrInt, // ATTR1: spend one unspent point on STR/AGI/INT
    Journal,
    Inventory, // toggle the inventory grid
               // widget; торговля уже сложилась в него deal-политикой)
    Stereo3d,  // 3D-режим Side-by-Side — две картинки рядом. НЕ VR: трекинга
    Count
};

constexpr std::uint32_t request_bit(ConsoleRequest r) {
    return 1u << static_cast<std::uint32_t>(r);
}

enum class DealVerb : std::uint8_t { None = 0, Give, Take, Sign };

struct ConsoleContext {
    static constexpr int kNoRequest = 0x7fffffff;

    Registry* ecs = nullptr;
    NpcPool* pool = nullptr;
    LevelStack* stack = nullptr;
    FloorRegistry* floors = nullptr;
    const FloorCatalog* catalog = nullptr;
    Entity player = entt::null;
    int currentFloor = 0;
    std::uint64_t tick = 0;

    FastTravelState* fastTravel = nullptr;

    // Шина событий — для cmd_prop (перевод RagdollRoll-строки в живое тело
    // публикует PropDetached тем же швом, что честный отрыв).
    EventBus* bus = nullptr;

    bool* godWanted = nullptr;

    ItemInstances* instances = nullptr;

    // Out: a cross-floor move the APP must perform (see header note). Reset to
    // kNoRequest by the app once handled.
    int requestFloor = kNoRequest;

    bool propsChanged = false;

    int requestLandHub = -1;

    float carveRadius = 0.0f;
    std::uint32_t carvePower = 0;

    float paintRadius = 0.0f;
    std::uint16_t paintMat = 0;

    ItemId useItem = kInvalidItem;

    int convAnswer = -1;

    DealVerb dealVerb = DealVerb::None;
    ItemId dealItem = kInvalidItem;
    std::int32_t dealN = 0;

    std::uint32_t waitTicks = 0;

    // Out: one-shot action requests (ConsoleRequest bits). The app drains them
    // once per frame with take_requests() at its safe point.
    std::uint32_t requestBits = 0;

    FloorStreamer* streamer = nullptr;

    std::uint32_t take_requests() {
        const std::uint32_t bits = requestBits;
        requestBits = 0;
        return bits;
    }
};

inline constexpr std::size_t kConsoleMaxArgs = 8;

using ConsoleRunFn = bool (*)(ConsoleContext& ctx, int argc,
                              const char* const* argv, char* out,
                              std::size_t cap);

using ConsoleCompleteFn = std::uint32_t (*)(const ConsoleContext& ctx,
                                            int argIndex, const char* prefix,
                                            const char** out, std::uint32_t cap);

// One command row. `complete` may be null (no argument completion).
struct ConsoleCommand {
    const char* name = "";
    const char* usage = "";
    const char* help = "";
    ConsoleRunFn run = nullptr;
    ConsoleCompleteFn complete = nullptr;
};

class Console {
public:
    static constexpr std::size_t kMaxCommands = 64;

    bool add(const ConsoleCommand& cmd);

    // The row named `name` (case-sensitive), or nullptr.
    const ConsoleCommand* find(const char* name) const;

    bool exec(ConsoleContext& ctx, const char* line, char* out, std::size_t cap);

    std::uint32_t complete(const ConsoleContext& ctx, const char* line,
                           const char** out, std::uint32_t cap) const;

    std::size_t count() const { return count_; }
    const ConsoleCommand& at(std::size_t i) const { return commands_[i]; }

private:
    ConsoleCommand commands_[kMaxCommands] = {};
    std::size_t count_ = 0;
};

bool console_register_defaults(Console& con);

} // namespace giga::game
