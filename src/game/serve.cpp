#include "game/serve.h"

#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/deed.h"
#include "game/event_bus.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/needs_step.h"
#include "game/prop_verb.h"
#include "game/room_supply.h"

namespace giga::game {

namespace {

VerbId window_verb(const ActWindow& w) {
    if (w.durTicks == 0 || w.action >= kActionCount)
        return static_cast<VerbId>(kVerbCount);
    return kActionVerb[w.action];
}

float would_gain(const Needs& row, VerbId verb, float amount) {
    Needs probe = row;
    const SatisfyResult s = needs_satisfy(probe, verb, amount);
    return s.served ? s.gained : 0.0f;
}

struct ServePlan {
    ItemSlot* from = nullptr;
    ItemId item = kInvalidItem;
    NpcHandle whom = kInvalidHandle;
    ActionId action = static_cast<ActionId>(kActionCount);
};

// Суд без записи: объект деяния называет источник — ячейку своей сумки или место
ServeRefusal serve_judge(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                         const Deed& deed, ServePlan& plan) {
    const VerbId verb = deed.verb;
    if (verb >= kVerbCount) return ServeRefusal::NoRow;
    const ObjectRef& what = deed.object;
    const ActionId a = what.kind == ObjectKind::Interactor
                           ? serve_interact_act(static_cast<InteractId>(what.id), verb)
                           : kVerbAction[verb];
    if (a >= kActionCount || kActionVerb[a] != verb) return ServeRefusal::NoRow;
    const Acting* act = ctx.reg.try_get<const Acting>(e);
    if (act != nullptr && act_open(act_slot(*act, ActSlot::Body), ctx.tick))
        return ServeRefusal::Busy;

    const Needs row = needs_row_for(ctx.pool, id);
    const RoomId room = room_at_pos(ctx.fr, pos);

    Inventory& bag = ctx.pool.inventory(id);
    ItemId item = kInvalidItem;
    ItemSlot* from = nullptr;
    if (what.kind == ObjectKind::Bag) {
        if (what.id >= kInvSlots) return ServeRefusal::NoItem;
        from = &bag.slots[what.id];
        if (from->item == kInvalidItem || from->count == 0) return ServeRefusal::NoItem;
        item = from->item;
        if (!item_valid(item) || item_verbs(item)[verb] <= 0) return ServeRefusal::NoRow;
    }

    NpcHandle whom = kInvalidHandle;
    if (verb == kVerbHeal) {
        if (item == kInvalidItem) return ServeRefusal::NoPlace;
        if (ctx.pool.hp(id) >= ctx.pool.max_hp(id)) return ServeRefusal::Full;
        whom = ctx.pool.handle(id);
    } else if (item != kInvalidItem) {
        if (would_gain(row, verb, static_cast<float>(item_verbs(item)[verb])) <= 0.0f)
            return ServeRefusal::Full;
    } else {
        if (would_gain(row, verb, kNeedMax) <= 0.0f) return ServeRefusal::Full;
        if (would_gain(row, verb, serve_flow_total(ctx.fr, room, verb)) <= 0.0f)
            return ServeRefusal::NoPlace;
    }

    const ActCarrier carrier{
        .lenMs = item != kInvalidItem ? item_use_ms(item) : 0u, .item = item};
    if (act != nullptr && act_open(act_slot(*act, act_slot_of(a, carrier.right)), ctx.tick))
        return ServeRefusal::Busy;
    if (!act_can_pay(a, carrier, ActPurse{.carrier = from, .bag = &bag}))
        return ServeRefusal::Busy;
    plan = ServePlan{from, item, whom, a};
    return ServeRefusal::None;
}

}

float serve_flow_total(const FloorRooms& fr, RoomId room, VerbId verb) {
    const float body = needs_body_total(verb);
    if (body > 0.0f) return body;
    if (room == kNoRoom || room > fr.features.size() || verb >= kVerbCount) return 0.0f;
    const std::int16_t pts = fr.room_declared(room)[verb];
    return pts > 0 ? static_cast<float>(pts) : 0.0f;
}

const char* serve_refusal_text(ServeRefusal r) {
    switch (r) {
        case ServeRefusal::None: return "";
        case ServeRefusal::Busy: return "ЗАНЯТ";
        case ServeRefusal::NoRow: return "ЭТИМ НЕ УТОЛИТЬ";
        case ServeRefusal::NoItem: return "ПРЕДМЕТА НЕТ";
        case ServeRefusal::Full: return "НЕ ХОЧЕТСЯ";
        case ServeRefusal::NoPlace: return "ЗДЕСЬ НЕЧЕМ";
    }
    return "";
}

VerbId serve_item_verb(ItemId item) {
    const ActionId a = item_action(item);
    return a < kActionCount ? kActionVerb[a] : static_cast<VerbId>(kVerbCount);
}

ServeRefusal serve_start(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                         const Deed& deed, ServeTick& out) {
    ServePlan plan;
    if (const ServeRefusal no = serve_judge(ctx, e, id, pos, deed, plan);
        no != ServeRefusal::None)
        return no;
    const ItemId item = plan.item;
    const ActCarrier carrier{
        .lenMs = item != kInvalidItem ? item_use_ms(item) : 0u, .item = item};
    if (!act_start(ctx.reg.get_or_emplace<Acting>(e), plan.action, carrier, ctx.tick,
                   ActPurse{.carrier = plan.from, .bag = &ctx.pool.inventory(id)}))
        return ServeRefusal::Busy;

    if (item != kInvalidItem) {
        ++out.bag;
        for (const EffectId fx : item_effects(item))
            (void)effect_land(ctx.reg, ctx.pool, e, id, fx, ctx.tick);
    }
    if (ctx.bus != nullptr)
        deed_publish(*ctx.bus, Deed{record_ref(plan.whom), 0, deed.verb}, e, pos, ctx.tick);
    ++out.began;
    ++out.byVerb[deed.verb];
    return ServeRefusal::None;
}

bool serve_holding(const Registry& reg, Entity e, std::uint64_t tick) {
    const Acting* act = reg.try_get<const Acting>(e);
    if (act == nullptr) return false;
    const ActWindow& w = act_slot(*act, ActSlot::Body);
    if (window_verb(w) >= kVerbCount) return false;
    return act_open(w, tick);
}

}
