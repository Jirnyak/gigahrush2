#include "game/conversation.h"

#include <cstdio>
#include <cstring>
#include <iterator>

#include "core/rng.h"

#include "ecs/components.h"
#include "game/condition.h"
#include "game/damage.h"
#include "game/deed.h"
#include "game/desire.h"
#include "game/item_table.h"
#include "game/npc_ref.h"
#include "game/session.h"
#include "game/session_types.h"
#include "game/xp.h"

namespace giga::game {

namespace {

constexpr std::uint8_t kConvSeat = 0;

constexpr bool menus_fit() {
    for (const DialogueNode& n : kDialogueNodes) {
        if (n.answerCount > kConvMaxOptions) return false;
        if (static_cast<std::size_t>(n.firstAnswer) + n.answerCount > kDialogueAnswerCount)
            return false;
    }
    for (const DialogueAnswer& a : kDialogueAnswers)
        if (a.next >= kDialogueCount && a.next != kNoDialogue) return false;
    return true;
}
static_assert(menus_fit(), "kConvMaxOptions must cover the widest node of dialogue_answers.csv");
static_assert(std::size(kDialogueSlotNames) == static_cast<std::size_t>(DialogueSlot::Count));
static_assert(static_cast<std::uint8_t>(GiveSaid::AskedBroken) -
                      static_cast<std::uint8_t>(GiveSaid::AskedWounded) ==
                  static_cast<std::uint8_t>(Urgent::Broken) -
                      static_cast<std::uint8_t>(Urgent::Wounded),
              "итоги asked_* идут в порядке Urgent: одно смещение переводит нужду в итог");

bool partner_alive(const ConvContext& ctx) {
    if (ctx.pool == nullptr || !ctx.pool->valid(ctx.npc) || !ctx.pool->alive(ctx.npc))
        return false;
    if (ctx.reg != nullptr && ctx.npcBody != entt::null) {
        if (!ctx.reg->valid(ctx.npcBody) || ctx.reg->any_of<Dead, Corpse>(ctx.npcBody))
            return false;
        if (const NpcRef* nr = ctx.reg->try_get<const NpcRef>(ctx.npcBody);
            nr != nullptr && (nr->id != ctx.npc || !npc_ref_current(*ctx.pool, *nr)))
            return false;
    }
    if (ctx.reg != nullptr && ctx.player != entt::null) {
        if (!ctx.reg->valid(ctx.player) || ctx.reg->any_of<Dead, Corpse>(ctx.player))
            return false;
        if (const NpcRef* pr = ctx.reg->try_get<const NpcRef>(ctx.player);
            pr != nullptr && (!npc_ref_current(*ctx.pool, *pr) || !ctx.pool->alive(pr->id)))
            return false;
    }
    return true;
}

CondCtx cond_ctx(const ConvContext& ctx) {
    CondCtx c;
    c.view = ctx.cond;
    c.self = CondWho{ctx.player};
    c.partner = CondWho{ctx.npcBody};
    return c;
}

DesireCtx desire_ctx(const ConvContext& ctx) {
    DesireCtx d;
    d.reg = ctx.reg;
    d.pool = ctx.pool;
    d.desires = ctx.desires;
    d.bus = ctx.bus;
    d.floors = ctx.floors;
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
    std::size_t hops = 0;
    while (node < kDialogueCount && kDialogueNodes[node].show == DialogueShow::Fork) {
        if (++hops > kDialogueCount) return kNoDialogue;
        const DialogueNode& n = kDialogueNodes[node];
        DialogueId next = kNoDialogue;
        for (std::size_t i = 0; i < n.answerCount; ++i) {
            const std::size_t idx = static_cast<std::size_t>(n.firstAnswer) + i;
            if (idx >= kDialogueAnswerCount) break;
            const DialogueAnswer& a = kDialogueAnswers[idx];
            if (a.on != kDialogueAnyResult ? a.on != said : !answer_open(ctx, a)) continue;
            next = a.next;
            break;
        }
        node = next;
        said = kDialogueAnyResult;
    }
    return node < kDialogueCount ? node : kNoDialogue;
}

void say_node(const ConvContext& ctx, const ConvState& st) {
    if (ctx.line == nullptr || ctx.lineCap == 0) return;
    ctx.line[0] = '\0';
    if (st.node >= kDialogueCount || ctx.pool == nullptr || !ctx.pool->valid(ctx.npc)) return;
    const std::uint16_t faction = ctx.pool->faction(ctx.npc);
    const char* p = dialogue_text(st.node, faction);
    if (p == nullptr) return;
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
                std::snprintf(num, sizeof num, "%u", static_cast<unsigned>(st.n));
                put(num);
                break;
            case DialogueSlot::Debt:
                std::snprintf(num, sizeof num, "%u", static_cast<unsigned>(st.debt));
                put(num);
                break;
            case DialogueSlot::Bark:
                if (ctx.speech != nullptr) {
                    char barkBuf[kSpeechComposeCap] = {};
                    SpeechContext sc = (ctx.reg != nullptr)
                                           ? speech_context(*ctx.reg, *ctx.pool, ctx.npc)
                                           : SpeechContext{};
                    if (ctx.reg == nullptr) {
                        sc.hp = ctx.pool->hp(ctx.npc);
                        sc.maxHp = ctx.pool->max_hp(ctx.npc);
                        sc.needs = ctx.pool->needs(ctx.npc);
                        const RpgStats& r = ctx.pool->rpg(ctx.npc);
                        sc.psi = r.psi;
                        sc.maxPsi = max_psi(r);
                        const std::int16_t fl = ctx.pool->floor(ctx.npc);
                        sc.floorZ = (fl == kNoFloorLabel) ? 0 : fl;
                    }
                    if (speech_compose(*ctx.speech, ctx.npc, sc, faction, ctx.seed,
                                       barkBuf, sizeof(barkBuf)) > 0) {
                        put(barkBuf);
                    } else {
                        put(speech_say(*ctx.speech, ctx.npc, SpeechSituation::Ambient, faction,
                                       ctx.seed));
                    }
                }
                break;
            case DialogueSlot::Count: break;
        }
        p = close + 1;
    }
    ctx.line[at] = '\0';
}

GiveSaid give_said(const DesireTalk& t) {
    switch (t.outcome) {
        case DesireOutcome::Silent:   return GiveSaid::Silent;
        case DesireOutcome::NoNeed:   return GiveSaid::NoNeed;
        case DesireOutcome::Waiting:  return GiveSaid::Waiting;
        case DesireOutcome::Done:     return GiveSaid::Done;
        case DesireOutcome::Owed:     return GiveSaid::Owed;
        case DesireOutcome::Resting:  return GiveSaid::Resting;
        case DesireOutcome::NotGiven: return GiveSaid::NotGiven;
        case DesireOutcome::Asked:
            if (t.need == Urgent::None)
                return item_valid(t.target) ? GiveSaid::AskedBroken : GiveSaid::NoNeed;
            return static_cast<GiveSaid>(static_cast<std::uint8_t>(GiveSaid::AskedWounded) +
                                         static_cast<std::uint8_t>(t.need) -
                                         static_cast<std::uint8_t>(Urgent::Wounded));
    }
    return GiveSaid::Silent;
}

std::uint8_t program_step(ConvContext& ctx, ConvState& st, const ObjectRef& row,
                          std::uint8_t move) {
    if (ctx.reg == nullptr || ctx.pool == nullptr || !is_row(row, RowTable::Programs) ||
        row.id >= kProgramCount)
        return kProgramNoSaid;
    const ProgramId program = static_cast<ProgramId>(row.id);
    if (move != kProgramStartMove)
        return session_move(*ctx.reg, *ctx.pool, ctx.bus, ctx.tick, st.session, kConvSeat, move);
    session_end(*ctx.reg, st.session);
    const Entity seats[] = {ctx.player, ctx.npcBody};
    const SessionStart s = session_start(
        *ctx.reg, *ctx.pool, program, seats, static_cast<std::uint8_t>(std::size(seats)),
        hash2(static_cast<std::uint32_t>(ctx.tick), ctx.npc));
    st.session = s.session;
    return s.said;
}

void close_over(ConvContext& ctx, ConvState& st) {
    if (ctx.reg == nullptr) {
        st.session = entt::null;
        return;
    }
    if (st.node == kNoDialogue || !session_live(*ctx.reg, st.session)) {
        session_end(*ctx.reg, st.session);
        st.session = entt::null;
    }
}

}

bool conv_enter(ConvContext& ctx, VerbId verb, ConvState& st) {
    if (ctx.reg != nullptr && ctx.reg->valid(st.session)) session_end(*ctx.reg, st.session);
    st = ConvState{};
    if (ctx.line != nullptr && ctx.lineCap > 0) ctx.line[0] = '\0';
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
    if (out == nullptr || cap == 0 || st.node >= kDialogueCount || !partner_alive(ctx)) return 0;
    const DialogueNode& n = kDialogueNodes[st.node];
    std::size_t count = 0;
    for (std::size_t i = 0; i < n.answerCount && count < cap; ++i) {
        const std::size_t idx = static_cast<std::size_t>(n.firstAnswer) + i;
        if (idx >= kDialogueAnswerCount) break;
        const DialogueAnswer& a = kDialogueAnswers[idx];
        if (!answer_open(ctx, a)) continue;
        out[count].label = kDialogueAnswerText[idx];
        out[count].marked = a.what.verb == kVerbGive && desire_marked(desire_ctx(ctx));
        out[count].verb = a.what.verb;
        ++count;
    }
    return count;
}

ConvStep conv_choose(ConvContext& ctx, ConvState& st, std::size_t option) {
    ConvStep step;
    if (st.node >= kDialogueCount || !partner_alive(ctx)) {
        if (ctx.reg != nullptr && ctx.reg->valid(st.session)) session_end(*ctx.reg, st.session);
        st.session = entt::null;
        st.node = kNoDialogue;
        if (ctx.line != nullptr && ctx.lineCap > 0) ctx.line[0] = '\0';
        return step;
    }
    const DialogueNode& n = kDialogueNodes[st.node];
    const DialogueAnswer* picked = nullptr;
    for (std::size_t i = 0, seen = 0; i < n.answerCount; ++i) {
        const std::size_t idx = static_cast<std::size_t>(n.firstAnswer) + i;
        if (idx >= kDialogueAnswerCount) break;
        const DialogueAnswer& a = kDialogueAnswers[idx];
        if (!answer_open(ctx, a)) continue;
        if (seen++ == option) {
            picked = &a;
            break;
        }
    }
    if (picked == nullptr) return step;
    step.chosen = true;
    step.what = picked->what;
    step.move = picked->move;
    const VerbDoor door =
        picked->what.verb < kVerbCount ? kVerbDoor[picked->what.verb] : VerbDoor::None;
    switch (door) {
        case VerbDoor::Deal:
            if (picked->what.verb == kVerbGive) {
                const DesireTalk t = desire_talk(desire_ctx(ctx));
                st.item = t.target;
                st.n = t.amount;
                st.debt = t.debt;
                step.said = static_cast<std::uint8_t>(give_said(t));
            } else {
                step.shell = ConvShell::Barter;
            }
            break;
        case VerbDoor::Session:
            step.said = program_step(ctx, st, picked->what.object, picked->move);
            break;
        case VerbDoor::Perk:
            if (ctx.reg != nullptr && ctx.pool != nullptr &&
                is_row(picked->what.object, RowTable::Perks) && picked->what.object.id < kPerkCount) {
                const PerkId gift = static_cast<PerkId>(picked->what.object.id);
                PerkMask one;
                perk_add(one, gift);
                if (grant_perk(*ctx.reg, *ctx.pool, ctx.player, gift, one) && ctx.bus != nullptr &&
                    ctx.reg->valid(ctx.npcBody)) {
                    const Transform* tr = ctx.reg->try_get<const Transform>(ctx.npcBody);
                    deed_publish(*ctx.bus, picked->what, ctx.npcBody,
                                 tr != nullptr ? tr->pos : vec3{}, ctx.tick);
                }
            }
            break;
        case VerbDoor::None:
        case VerbDoor::Anomaly: break;
    }
    st.node = settle(ctx, picked->next, step.said);
    say_node(ctx, st);
    close_over(ctx, st);
    return step;
}

ConvStep conv_leave(ConvContext& ctx, ConvState& st) {
    ConvStep step;
    if (ctx.reg == nullptr || ctx.pool == nullptr || !ctx.reg->valid(st.session)) {
        st.session = entt::null;
        return step;
    }
    if (session_live(*ctx.reg, st.session)) {
        const ProgramId prog = ctx.reg->get<const Session>(st.session).program;
        step.chosen = true;
        step.what = Deed{row_ref(RowTable::Programs, prog), 0, kVerbPlay};
        if (prog < kProgramCount) step.move = kProgramLeave[kProgramModule[prog]];
        step.said = session_leave(*ctx.reg, *ctx.pool, ctx.bus, ctx.tick, st.session, kConvSeat);
    }
    session_end(*ctx.reg, st.session);
    st.session = entt::null;
    return step;
}

} // namespace giga::game
