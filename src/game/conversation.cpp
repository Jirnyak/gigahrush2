#include "game/conversation.h"

#include <cstdio>
#include <cstring>
#include <iterator>

#include "core/rng.h"
#include "ecs/components.h"

#include "game/condition.h"
#include "game/craft.h"
#include "game/deed.h"
#include "game/desire.h"
#include "game/faction_relations.h"
#include "game/item_need.h"
#include "game/item_table.h"
#include "game/npc_ref.h"
#include "game/session.h"
#include "game/session_types.h"
#include "game/verb_table.h"

namespace giga::game {

namespace {

constexpr std::uint8_t kConvSeat = 0;

constexpr bool menus_fit() {
    for (const DialogueNode& n : kDialogueNodes)
        if (n.answerCount > kConvMaxOptions) return false;
    return true;
}
static_assert(menus_fit(), "kConvMaxOptions must cover the widest node of dialogue_answers.csv");
static_assert(std::size(kDialogueSlotNames) == static_cast<std::size_t>(DialogueSlot::Count));
static_assert(static_cast<std::uint8_t>(DesireSaid::AskedBroken) -
                      static_cast<std::uint8_t>(DesireSaid::AskedWounded) ==
                  static_cast<std::uint8_t>(Urgent::Broken) -
                      static_cast<std::uint8_t>(Urgent::Wounded),
              "итоги asked_* идут в порядке Urgent: одно смещение переводит нужду в итог");

bool partner_alive(const ConvContext& ctx) {
    return ctx.pool != nullptr && ctx.pool->valid(ctx.npc) && ctx.pool->alive(ctx.npc);
}

bool object_mode(const ConvContext& ctx, const ConvState& st) {
    return interact_valid(st.interact) || st.target.kind != ObjectKind::None ||
           interact_valid(ctx.interact) || ctx.target.kind != ObjectKind::None;
}

bool speaker_valid(const ConvContext& ctx) {
    if (ctx.reg == nullptr) return true;
    return ctx.player != entt::null && ctx.reg->valid(ctx.player);
}

bool conv_live(const ConvContext& ctx, const ConvState& st) {
    if (!object_mode(ctx, st)) return partner_alive(ctx);
    if (!speaker_valid(ctx)) return false;
    if (ctx.reg != nullptr && ctx.npcBody != entt::null && !ctx.reg->valid(ctx.npcBody))
        return false;
    return true;
}

ItemId object_lock_item(const ConvContext& ctx, ObjectRef target) {
    if (ctx.reg != nullptr && ctx.npcBody != entt::null) {
        const ItemId need = need_item_of(*ctx.reg, ctx.npcBody);
        if (item_valid(need)) return need;
    }
    if (target.kind == ObjectKind::Item || target.kind == ObjectKind::CtxItem) {
        const ItemId id = static_cast<ItemId>(target.id);
        if (item_valid(id)) return id;
    }
    return kInvalidItem;
}

CondCtx cond_ctx(const ConvContext& ctx) {
    CondCtx c;
    c.view = ctx.cond;
    c.self = ctx.player;
    c.partner = ctx.npcBody;
    c.item = object_lock_item(ctx, ctx.target);
    c.amount = item_valid(c.item) ? 1 : 0;
    return c;
}

DesireCtx desire_ctx(const ConvContext& ctx) {
    DesireCtx d;
    d.cond = ctx.cond;
    d.reg = ctx.reg;
    d.pool = ctx.pool;
    d.desires = ctx.desires;
    d.bus = ctx.bus;
    d.executor = ctx.player;
    d.customer = ctx.npc;
    d.tick = ctx.tick;
    return d;
}

bool answer_open(const ConvContext& ctx, const DialogueAnswer& a) {
    bool named = false;
    const CondCtx c = cond_ctx(ctx);
    for (const CondId id : a.anyOf) {
        if (id == kNoCond) continue;
        named = true;
        if (cond_eval(c, id)) return true;
    }
    return !named;
}

DialogueId settle(const ConvContext& ctx, DialogueId node, std::uint8_t said) {
    while (node < kDialogueCount && kDialogueNodes[node].show == DialogueShow::Fork) {
        const DialogueNode& n = kDialogueNodes[node];
        DialogueId next = kNoDialogue;
        for (std::size_t i = 0; i < n.answerCount; ++i) {
            const DialogueAnswer& a = kDialogueAnswers[n.firstAnswer + i];
            if (a.on != kDialogueAnyResult ? a.on != said : !answer_open(ctx, a)) continue;
            next = a.next;
            break;
        }
        node = next;
        said = kDialogueAnyResult;
    }
    return node;
}

void say_node(const ConvContext& ctx, const ConvState& st) {
    if (ctx.line == nullptr || ctx.lineCap == 0) return;
    ctx.line[0] = '\0';
    if (st.node >= kDialogueCount) return;
    const bool hasNpc = ctx.pool != nullptr && ctx.pool->valid(ctx.npc);
    if (!hasNpc && !object_mode(ctx, st)) return;
    const std::uint16_t faction =
        hasNpc ? ctx.pool->faction(ctx.npc) : static_cast<std::uint16_t>(kSocietyCount);
    const char* p = dialogue_text(st.node, faction);
    std::size_t at = 0;
    auto put = [&](const char* s) {
        for (; s != nullptr && *s && at + 1 < ctx.lineCap; ++s) ctx.line[at++] = *s;
    };
    while (*p) {
        const char* close = *p == '{' ? std::strchr(p, '}') : nullptr;
        if (close == nullptr) {
            if (at + 1 < ctx.lineCap) ctx.line[at++] = *p;
            ++p;
            continue;
        }
        const std::size_t len = static_cast<std::size_t>(close - p - 1);
        std::size_t slot = 0;
        while (slot < std::size(kDialogueSlotNames) &&
               (std::strlen(kDialogueSlotNames[slot]) != len ||
                std::strncmp(kDialogueSlotNames[slot], p + 1, len) != 0))
            ++slot;
        char num[16] = "";
        std::int32_t value = 0;
        if (slot == std::size(kDialogueSlotNames) && ctx.reg != nullptr &&
            session_slot(*ctx.reg, st.session, kConvSeat, p + 1, len, value)) {
            std::snprintf(num, sizeof num, "%d", static_cast<int>(value));
            put(num);
        }
        switch (static_cast<DialogueSlot>(slot)) {
            case DialogueSlot::Item:
                put(item_valid(st.item) ? item_name(st.item) : "");
                break;
            case DialogueSlot::N:
                std::snprintf(num, sizeof num, "%u", static_cast<std::uint32_t>(st.n));
                put(num);
                break;
            case DialogueSlot::Debt:
                std::snprintf(num, sizeof num, "%u", static_cast<std::uint32_t>(st.debt));
                put(num);
                break;
            case DialogueSlot::Bark:
                put(hasNpc && ctx.speech != nullptr
                        ? speech_say(*ctx.speech, ctx.npc, SpeechSituation::Ambient, faction,
                                     ctx.seed)
                        : nullptr);
                break;
            case DialogueSlot::Count: break;
        }
        p = close + 1;
    }
    ctx.line[at] = '\0';
}

DesireSaid desire_said(const DesireTalk& t) {
    switch (t.outcome) {
        case DesireOutcome::Silent:   return DesireSaid::Silent;
        case DesireOutcome::NoNeed:   return DesireSaid::NoNeed;
        case DesireOutcome::Waiting:  return DesireSaid::Waiting;
        case DesireOutcome::Done:     return DesireSaid::Done;
        case DesireOutcome::Owed:     return DesireSaid::Owed;
        case DesireOutcome::Resting:  return DesireSaid::Resting;
        case DesireOutcome::NotGiven: return DesireSaid::NotGiven;
        case DesireOutcome::Asked:
            if (t.need == Urgent::None) return DesireSaid::NoNeed;
            return static_cast<DesireSaid>(static_cast<std::uint8_t>(DesireSaid::AskedWounded) +
                                           static_cast<std::uint8_t>(t.need) -
                                           static_cast<std::uint8_t>(Urgent::Wounded));
    }
    return DesireSaid::Silent;
}

std::uint8_t program_step(ConvContext& ctx, ConvState& st, ProgramId program,
                          std::uint8_t move) {
    if (ctx.reg == nullptr || ctx.pool == nullptr) return kProgramNoSaid;
    if (move != kProgramStartMove)
        return session_move(*ctx.reg, *ctx.pool, st.session, kConvSeat, move);
    session_end(*ctx.reg, st.session);
    const Entity seats[] = {ctx.player, ctx.npcBody};
    const std::uint8_t seatCount =
        ctx.npcBody != entt::null ? static_cast<std::uint8_t>(std::size(seats)) : 1u;
    const std::uint32_t salt =
        ctx.pool->valid(ctx.npc)
            ? ctx.npc
            : (st.target.id ^ static_cast<std::uint32_t>(st.interact));
    const SessionStart s = session_start(
        *ctx.reg, *ctx.pool, program, seats, seatCount,
        hash2(static_cast<std::uint32_t>(ctx.tick), salt));
    st.session = s.session;
    return s.said;
}

void close_over(ConvContext& ctx, ConvState& st) {
    if (ctx.reg != nullptr && !session_live(*ctx.reg, st.session)) {
        session_end(*ctx.reg, st.session);
        st.session = entt::null;
    }
}

}

bool conv_enter(ConvContext& ctx, VerbId verb, ConvState& st) {
    st = ConvState{};
    if (!partner_alive(ctx)) return false;
    const CondCtx c = cond_ctx(ctx);
    const DialogueEntry* best = nullptr;
    for (const DialogueEntry& e : kDialogueEntries) {
        if (e.verb != verb || !cond_eval(c, e.cond)) continue;
        if (best == nullptr || e.cover > best->cover ||
            (e.cover == best->cover && e.cond != kNoCond && best->cond == kNoCond))
            best = &e;
    }
    if (best == nullptr) return false;
    st.node = settle(ctx, best->node, kDialogueAnyResult);
    say_node(ctx, st);
    return st.node != kNoDialogue;
}

bool conv_enter_object(ConvContext& ctx, ObjectRef target, InteractId interact,
                       DialogueId entryNode, ConvState& st) {
    st = ConvState{};
    if (!interact_valid(interact) && target.kind == ObjectKind::None) return false;
    if (!speaker_valid(ctx)) return false;
    if (ctx.reg != nullptr && ctx.npcBody != entt::null && !ctx.reg->valid(ctx.npcBody))
        return false;
    ctx.target = target;
    ctx.interact = interact;
    if (interact_valid(interact)) {
        const CondId lockCond = interact_def(interact).need;
        if (lockCond != kNoCond && !cond_eval(cond_ctx(ctx), lockCond)) return false;
    }
    DialogueId start = entryNode;
    if (start == kNoDialogue) {
        const CondCtx c = cond_ctx(ctx);
        for (const DialogueEntry& e : kDialogueEntries) {
            if (cond_eval(c, e.cond)) {
                start = e.node;
                break;
            }
        }
    }
    if (start >= kDialogueCount) return false;
    st.target = target;
    st.interact = interact;
    if (target.kind == ObjectKind::Item || target.kind == ObjectKind::CtxItem)
        st.item = static_cast<ItemId>(target.id);
    st.node = settle(ctx, start, kDialogueAnyResult);
    say_node(ctx, st);
    return st.node != kNoDialogue;
}

ConvShell conv_interact_shell(InteractId interact) {
    if (!interact_valid(interact)) return ConvShell::None;
    if (interact_craft_station(interact) != kNoInteract) return ConvShell::Craft;
    switch (interact_def(interact).kind) {
        case InteractKind::Crate:     return ConvShell::Crate;
        case InteractKind::LiftPanel: return ConvShell::Elevator;
        case InteractKind::Teller:    return ConvShell::Teller;
        default:                      return ConvShell::None;
    }
}

std::size_t conv_options(const ConvContext& ctx, const ConvState& st, ConvOption* out,
                         std::size_t cap) {
    if (st.node >= kDialogueCount || !conv_live(ctx, st)) return 0;
    const DialogueNode& n = kDialogueNodes[st.node];
    std::size_t count = 0;
    for (std::size_t i = 0; i < n.answerCount && count < cap; ++i) {
        const DialogueAnswer& a = kDialogueAnswers[n.firstAnswer + i];
        if (!answer_open(ctx, a)) continue;
        out[count].label = kDialogueAnswerText[n.firstAnswer + i];
        out[count].marked = a.door == ConvDoor::Desire && partner_alive(ctx) &&
                            desire_marked(desire_ctx(ctx));
        out[count].door = a.door;
        ++count;
    }
    return count;
}

ConvStep conv_choose(ConvContext& ctx, ConvState& st, std::size_t option) {
    ConvStep step;
    if (st.node >= kDialogueCount || !conv_live(ctx, st)) return step;
    const DialogueNode& n = kDialogueNodes[st.node];
    const DialogueAnswer* picked = nullptr;
    for (std::size_t i = 0, seen = 0; i < n.answerCount; ++i) {
        const DialogueAnswer& a = kDialogueAnswers[n.firstAnswer + i];
        if (!answer_open(ctx, a)) continue;
        if (seen++ == option) {
            picked = &a;
            break;
        }
    }
    if (picked == nullptr) return step;
    step.chosen = true;
    step.door = picked->door;
    switch (picked->door) {
        case ConvDoor::Desire: {
            const DesireTalk t = partner_alive(ctx) ? desire_talk(desire_ctx(ctx)) : DesireTalk{};
            st.item = t.target;
            st.n = t.amount;
            st.debt = t.debt;
            step.said = static_cast<std::uint8_t>(desire_said(t));
            break;
        }
        case ConvDoor::Program:
            step.program = picked->program;
            step.move = picked->move;
            step.said = program_step(ctx, st, picked->program, picked->move);
            break;
        case ConvDoor::Barter:
            step.shell = partner_alive(ctx) ? ConvShell::Barter
                                            : conv_interact_shell(st.interact);
            break;
        case ConvDoor::None:
        case ConvDoor::Count: break;
    }
    st.node = settle(ctx, picked->next, step.said);
    say_node(ctx, st);
    close_over(ctx, st);
    return step;
}

ConvStep conv_leave(ConvContext& ctx, ConvState& st) {
    ConvStep step;
    if (ctx.reg == nullptr || ctx.pool == nullptr || !ctx.reg->valid(st.session)) return step;
    if (session_live(*ctx.reg, st.session)) {
        step.chosen = true;
        step.door = ConvDoor::Program;
        step.program = ctx.reg->get<Session>(st.session).program;
        step.move = kProgramLeave[kProgramModule[step.program]];
        step.said = session_leave(*ctx.reg, *ctx.pool, st.session, kConvSeat);
    }
    session_end(*ctx.reg, st.session);
    st.session = entt::null;
    return step;
}

ConvDeedOutcome conv_door_deed(const ConvContext& ctx, VerbId verb, NpcHandle victim,
                               std::uint32_t xpOverride) {
    ConvDeedOutcome out;
    if (ctx.bus == nullptr || verb >= kVerbCount) return out;
    if (ctx.reg == nullptr || ctx.player == entt::null || !ctx.reg->valid(ctx.player)) return out;
    NpcHandle target = victim;
    if (target == kInvalidHandle) {
        if (ctx.pool != nullptr && ctx.pool->valid(ctx.npc))
            target = ctx.pool->handle(ctx.npc);
        else
            target = kDeedNotPerson;
    }
    const Transform* tf = ctx.reg->try_get<Transform>(ctx.player);
    const std::uint32_t xp = xpOverride != 0xFFFFFFFFu ? xpOverride : kVerbXp[verb];
    deed_publish(*ctx.bus, verb, ctx.player, target, tf != nullptr ? tf->pos : vec3{},
                 ctx.tick, xp);
    out.published = true;
    out.verb = verb;
    out.victim = target;
    out.xp = xp;
    return out;
}

ConvTeachOutcome conv_door_teach_recipe(ConvContext& ctx, ConvState& st, ItemId recipe) {
    ConvTeachOutcome out;
    out.item = recipe;
    if (ctx.craft == nullptr) {
        out.said = TeachRecipeSaid::NoCraft;
        return out;
    }
    if (!item_valid(recipe)) {
        out.said = TeachRecipeSaid::InvalidItem;
        return out;
    }
    if ((craft_recipe(recipe).flags & kCraftDiscoverable) == 0) {
        out.said = TeachRecipeSaid::NotDiscoverable;
        return out;
    }
    if (craft_known(*ctx.craft, recipe)) {
        out.said = TeachRecipeSaid::AlreadyKnown;
        return out;
    }
    if (!craft_learn(*ctx.craft, recipe)) {
        out.said = TeachRecipeSaid::NotDiscoverable;
        return out;
    }
    st.item = recipe;
    st.n = 1;
    out.said = TeachRecipeSaid::Learned;
    out.learnedCount = 1;
    return out;
}

ConvTeachOutcome conv_door_teach_source(ConvContext& ctx, ConvState& st,
                                        std::size_t sourceIndex) {
    ConvTeachOutcome out;
    if (ctx.craft == nullptr) {
        out.said = TeachRecipeSaid::NoCraft;
        return out;
    }
    if (sourceIndex >= kCraftSourceCount) {
        out.said = TeachRecipeSaid::InvalidItem;
        return out;
    }
    const std::uint32_t learned = craft_learn_from_source(*ctx.craft, sourceIndex);
    out.learnedCount = learned;
    if (learned == 0) {
        out.said = TeachRecipeSaid::AlreadyKnown;
        return out;
    }
    st.n = static_cast<std::uint16_t>(learned > 0xFFFFu ? 0xFFFFu : learned);
    out.said = TeachRecipeSaid::Learned;
    return out;
}

ConvRelationOutcome conv_door_relation(const ConvContext& ctx, int delta) {
    ConvRelationOutcome out;
    if (ctx.relations == nullptr || ctx.pool == nullptr || ctx.reg == nullptr) return out;
    if (ctx.player == entt::null || !ctx.reg->valid(ctx.player)) return out;
    const NpcRef* actorRef = ctx.reg->try_get<NpcRef>(ctx.player);
    if (actorRef == nullptr || !npc_ref_current(*ctx.pool, *actorRef)) return out;
    if (!ctx.pool->valid(ctx.npc)) return out;
    const std::uint8_t a = rel_row(*ctx.pool, actorRef->id);
    const std::uint8_t b = rel_row(*ctx.pool, ctx.npc);
    out.rowA = a;
    out.rowB = b;
    out.before = ctx.relations->at(a, b);
    if (a == b || delta == 0) {
        out.after = out.before;
        return out;
    }
    out.after = ctx.relations->add_mutual(a, b, delta);
    out.changed = out.after != out.before;
    return out;
}

} // namespace giga::game
