#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/speech.h"

namespace giga::game {

class EventBus;
struct Desires;

struct ConvContext {
    Registry* reg = nullptr;
    NpcPool* pool = nullptr;
    Entity player = entt::null;
    Entity npcBody = entt::null;
    NpcId npc = kInvalidNpc;
    SpeechMemory* speech = nullptr;      // talk option: no-repeat memory
    std::uint32_t seed = 0;              // deterministic line pick
    Desires* desires = nullptr;
    EventBus* bus = nullptr;
    std::uint64_t tick = 0;
    char* line = nullptr;
    std::size_t lineCap = 0;
};

// What the app should do about an activated option.
enum class ConvActionKind : std::uint8_t {
    None = 0,   // nothing (option refused itself at the last moment)
    Line,       // show `line` in the conversation panel, stay open
    Barter,     // switch to the barter-mode search screen ([barter.h])
    Dice,       // put the dice on the table ([dice.h]) — the app starts the game
    Teller,     // открыть КАССУ ([economy.h] teller_deposit_cash/withdraw_cash)
    Close,      // close the conversation
};

struct ConvAction {
    ConvActionKind kind = ConvActionKind::None;
    const char* line = nullptr;   // Line: static/table-owned text, never freed
};

// One menu row, resolved for display.
struct ConvOption {
    const char* id = "";      // stable slug, what conv_activate takes back
    const char* label = "";   // display text (may carry the quest marker)
    std::uint16_t order = 0;
};

// The most options a menu can show at once; the fixed table is far under it
// and a future games row still fits. A cap, not an allocation.
inline constexpr std::size_t kConvMaxOptions = 16;

// The visible menu for this context, sorted by (order, id). Returns how many
// were written into `out` (at most `cap`).
std::size_t conv_options(const ConvContext& ctx, ConvOption* out,
                         std::size_t cap);

// Activate option `id`. Unknown or currently-invisible ids return None — the
// menu the player saw is the only contract, and a stale id must not act.
ConvAction conv_activate(ConvContext& ctx, const char* id);

bool conv_party_holds(const ConvContext& ctx, ItemId item);

} // namespace giga::game
