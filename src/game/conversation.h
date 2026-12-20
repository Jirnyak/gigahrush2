#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"
#include "game/dialogue_table.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/speech.h"

namespace giga::game {

class EventBus;
struct Desires;
struct FloorColumn;
struct CondView;

struct ConvContext {
    const CondView* cond = nullptr;
    Registry* reg = nullptr;
    NpcPool* pool = nullptr;
    Entity player = entt::null;
    Entity npcBody = entt::null;
    NpcId npc = kInvalidNpc;
    SpeechMemory* speech = nullptr;
    std::uint32_t seed = 0;
    Desires* desires = nullptr;
    EventBus* bus = nullptr;
    const FloorColumn* floors = nullptr;
    std::uint64_t tick = 0;
    char* line = nullptr;
    std::size_t lineCap = 0;
};

struct ConvState {
    DialogueId node = kNoDialogue;
    ItemId item = kInvalidItem;
    std::uint16_t n = 0;
    std::uint32_t debt = 0;
    Entity session = entt::null;
};

enum class ConvShell : std::uint8_t { None = 0, Barter };

struct ConvStep {
    bool chosen = false;
    ConvDoor door = ConvDoor::None;
    ProgramId program = kNoProgram;
    std::uint8_t move = 0;
    std::uint8_t said = kDialogueAnyResult;
    ConvShell shell = ConvShell::None;
};

struct ConvOption {
    const char* label = "";
    bool marked = false;
    ConvDoor door = ConvDoor::None;
};

inline constexpr std::size_t kConvMaxOptions = 24;

// текст узла пишется в ctx.line ОДИН раз, на входе в узел: слот реплики тянет память речи и повторный вызов сменил бы фразу
bool conv_enter(ConvContext& ctx, VerbId verb, ConvState& st);

std::size_t conv_options(const ConvContext& ctx, const ConvState& st, ConvOption* out,
                         std::size_t cap);

ConvStep conv_choose(ConvContext& ctx, ConvState& st, std::size_t option);

ConvStep conv_leave(ConvContext& ctx, ConvState& st);

} // namespace giga::game
