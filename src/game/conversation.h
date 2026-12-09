#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"
#include "game/dialogue_table.h"
#include "game/interact_table.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/object_ref.h"
#include "game/speech.h"

namespace giga::game {

class EventBus;
struct Desires;
struct CondView;
struct CraftingState;
struct FactionRelations;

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
    std::uint64_t tick = 0;
    char* line = nullptr;
    std::size_t lineCap = 0;
    ObjectRef target{};
    InteractId interact = kNoInteract;
    CraftingState* craft = nullptr;
    FactionRelations* relations = nullptr;
};

struct ConvState {
    DialogueId node = kNoDialogue;
    ItemId item = kInvalidItem;
    std::uint16_t n = 0;
    std::uint32_t debt = 0;
    Entity session = entt::null;
    ObjectRef target{};
    InteractId interact = kNoInteract;
};

enum class ConvShell : std::uint8_t {
    None = 0,
    Barter,
    Crate,
    Elevator,
    Teller,
    Craft,
};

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

struct ConvDeedOutcome {
    bool published = false;
    VerbId verb = 0;
    NpcHandle victim = kInvalidHandle;
    std::uint32_t xp = 0;
};

enum class TeachRecipeSaid : std::uint8_t {
    NoCraft = 0,
    InvalidItem,
    NotDiscoverable,
    AlreadyKnown,
    Learned,
    Count
};

struct ConvTeachOutcome {
    TeachRecipeSaid said = TeachRecipeSaid::NoCraft;
    ItemId item = kInvalidItem;
    std::uint32_t learnedCount = 0;
};

struct ConvRelationOutcome {
    bool changed = false;
    std::uint8_t rowA = 0;
    std::uint8_t rowB = 0;
    std::int8_t before = 0;
    std::int8_t after = 0;
};

inline constexpr std::size_t kConvMaxOptions = 16;

// текст узла пишется в ctx.line ОДИН раз, на входе в узел: слот реплики тянет память речи и повторный вызов сменил бы фразу
bool conv_enter(ConvContext& ctx, VerbId verb, ConvState& st);

bool conv_enter_object(ConvContext& ctx, ObjectRef target, InteractId interact,
                       DialogueId entryNode, ConvState& st);

ConvShell conv_interact_shell(InteractId interact);

std::size_t conv_options(const ConvContext& ctx, const ConvState& st, ConvOption* out,
                         std::size_t cap);

ConvStep conv_choose(ConvContext& ctx, ConvState& st, std::size_t option);

ConvStep conv_leave(ConvContext& ctx, ConvState& st);

ConvDeedOutcome conv_door_deed(const ConvContext& ctx, VerbId verb,
                               NpcHandle victim = kInvalidHandle,
                               std::uint32_t xpOverride = 0xFFFFFFFFu);

ConvTeachOutcome conv_door_teach_recipe(ConvContext& ctx, ConvState& st, ItemId recipe);

ConvTeachOutcome conv_door_teach_source(ConvContext& ctx, ConvState& st,
                                        std::size_t sourceIndex);

ConvRelationOutcome conv_door_relation(const ConvContext& ctx, int delta);

} // namespace giga::game
