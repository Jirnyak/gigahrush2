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
struct CondView;
class MacroSim;
struct NetworkField;

enum class ConsoleRequest : std::uint32_t {
    Menu,
    Quit,
    Hud,
    Console,
    Mouselook,
    Fly,
    Save,
    Load,
    Relief,
    Interact,
    Throw,
    Elevator,
    Craft,
    Journal,
    Inventory,
    Count
};

constexpr std::uint32_t request_bit(ConsoleRequest r) {
    return 1u << static_cast<std::uint32_t>(r);
}

enum class DealVerb : std::uint8_t { None = 0, Give, Take, Sign };

struct ConsoleContext {
    static constexpr int kNoRequest = 0x7fffffff;

    const CondView* cond = nullptr;
    Registry* ecs = nullptr;
    NpcPool* pool = nullptr;
    LevelStack* stack = nullptr;
    FloorRegistry* floors = nullptr;
    const FloorCatalog* catalog = nullptr;
    Entity player = entt::null;
    int currentFloor = 0;
    std::uint64_t tick = 0;

    FastTravelState* fastTravel = nullptr;

    EventBus* bus = nullptr;

    bool* godWanted = nullptr;

    ItemInstances* instances = nullptr;

    const MacroSim* macro = nullptr;
    const NetworkField* network = nullptr;

    // Reset to kNoRequest by the app once handled.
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

    bool exec(ConsoleContext& ctx, const char* line, char* out, std::size_t cap);

    std::uint32_t complete(const ConsoleContext& ctx, const char* line,
                           const char** out, std::uint32_t cap) const;

    std::size_t count() const { return count_; }
    const ConsoleCommand& at(std::size_t i) const { return commands_[i]; }

private:
    friend bool console_register_defaults(Console& con);
    bool add(const ConsoleCommand& cmd);
    const ConsoleCommand* find(const char* name) const;

    ConsoleCommand commands_[kMaxCommands] = {};
    std::size_t count_ = 0;
};

bool console_register_defaults(Console& con);

} // namespace giga::game
