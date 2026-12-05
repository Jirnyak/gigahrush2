#include "game/conversation.h"

#include <cstdio>
#include <cstring>
#include <iterator>

#include "game/condition.h"
#include "game/desire.h"
#include "game/dice.h"
#include "game/embody.h"
#include "game/item_table.h"

namespace giga::game {

namespace {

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

CondCtx cond_ctx(const ConvContext& ctx) {
    CondCtx c;
    c.reg = ctx.reg;
    c.pool = ctx.pool;
    c.self = ctx.player;
    c.partner = ctx.npcBody;
    return c;
}

DesireCtx desire_ctx(const ConvContext& ctx) {
    DesireCtx d;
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
    if (st.node >= kDialogueCount || ctx.pool == nullptr || !ctx.pool->valid(ctx.npc)) return;
    const std::uint16_t faction = ctx.pool->faction(ctx.npc);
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
        switch (static_cast<DialogueSlot>(slot)) {
            case DialogueSlot::Item:
                put(item_valid(st.item) ? item_name(st.item) : "");
                break;
            case DialogueSlot::N:
                std::snprintf(num, sizeof num, "%u", static_cast<unsigned>(st.n));
                put(num);
                break;
            case DialogueSlot::Debt:
                std::snprintf(num, sizeof num, "%u", static_cast<unsigned>(st.debt));
                put(num);
                break;
            case DialogueSlot::Bark:
                put(ctx.speech != nullptr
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

DiceSaid dice_said(const ConvContext& ctx) {
    const std::int32_t stake = dice_stake_for(*ctx.pool, ctx.npc);
    if (stake <= 0) return DiceSaid::PartnerBroke;
    const NpcRef* me = ctx.reg != nullptr && ctx.reg->valid(ctx.player)
                           ? ctx.reg->try_get<NpcRef>(ctx.player)
                           : nullptr;
    if (me == nullptr || !ctx.pool->valid(me->id) ||
        inventory_money(ctx.pool->inventory(me->id)) < stake)
        return DiceSaid::SelfBroke;
    return DiceSaid::Ready;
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

std::size_t conv_options(const ConvContext& ctx, const ConvState& st, ConvOption* out,
                         std::size_t cap) {
    if (st.node >= kDialogueCount || !partner_alive(ctx)) return 0;
    const DialogueNode& n = kDialogueNodes[st.node];
    std::size_t count = 0;
    for (std::size_t i = 0; i < n.answerCount && count < cap; ++i) {
        const DialogueAnswer& a = kDialogueAnswers[n.firstAnswer + i];
        if (!answer_open(ctx, a)) continue;
        out[count].label = kDialogueAnswerText[n.firstAnswer + i];
        out[count].marked = a.door == ConvDoor::Desire && desire_marked(desire_ctx(ctx));
        out[count].door = a.door;
        ++count;
    }
    return count;
}

ConvStep conv_choose(ConvContext& ctx, ConvState& st, std::size_t option) {
    ConvStep step;
    if (st.node >= kDialogueCount || !partner_alive(ctx)) return step;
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
            const DesireTalk t = desire_talk(desire_ctx(ctx));
            st.item = t.target;
            st.n = t.amount;
            st.debt = t.debt;
            step.said = static_cast<std::uint8_t>(desire_said(t));
            break;
        }
        case ConvDoor::Dice:
            step.said = static_cast<std::uint8_t>(dice_said(ctx));
            if (step.said == static_cast<std::uint8_t>(DiceSaid::Ready))
                step.shell = ConvShell::Dice;
            break;
        case ConvDoor::Barter:
            step.shell = ConvShell::Barter;
            break;
        case ConvDoor::None:
        case ConvDoor::Count: break;
    }
    st.node = settle(ctx, picked->next, step.said);
    say_node(ctx, st);
    return step;
}

} // namespace giga::game
