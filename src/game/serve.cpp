#include "game/serve.h"

#include <algorithm>
#include <cmath>

#include "core/tick.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/deed.h"
#include "game/event_bus.h"
#include "game/guide.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/needs_step.h"
#include "game/prop_system.h"
#include "game/prop_verb.h"
#include "game/room_supply.h"

namespace giga::game {

namespace {

VerbId window_verb(const ActWindow& w) {
    if (w.durTicks == 0 || w.action >= kActionCount)
        return static_cast<VerbId>(kVerbCount);
    return kActionVerb[w.action];
}

float span_left(const Needs& row, VerbId verb) {
    Needs probe = row;
    const SatisfyResult s = needs_satisfy(probe, verb, kNeedMax);
    return s.served ? s.span : 0.0f;
}

struct ServePlan {
    ItemSlot* from = nullptr;
    ItemId item = kInvalidItem;
    InteractId place = kNoInteract;
    NpcHandle whom = kInvalidHandle;
    ActionId action = static_cast<ActionId>(kActionCount);
    std::uint32_t lenMs = 0;
    bool swap = false;
};

// Суд без записи: объект деяния называет источник — ячейку своей сумки или место
DeedRefusal serve_judge(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                        const Deed& deed, ServePlan& plan) {
    const VerbId verb = deed.verb;
    if (verb >= kVerbCount) return DeedRefusal::NoRow;
    const ObjectRef& what = deed.object;
    ActionId a = kVerbAction[verb];
    InteractId place = kNoInteract;
    if (what.kind == ObjectKind::Interactor) {
        const Entity at = static_cast<Entity>(what.id);
        const Interactable* ia = ctx.reg.valid(at) ? ctx.reg.try_get<const Interactable>(at) : nullptr;
        if (ia == nullptr || !interact_valid(ia->row) || !ctx.reg.all_of<StaticPropTag>(at))
            return DeedRefusal::Dead;
        place = ia->row;
        a = serve_interact_act(place, verb);
    }
    if (a >= kActionCount || kActionVerb[a] != verb) return DeedRefusal::NoRow;
    const Acting* act = ctx.reg.try_get<const Acting>(e);
    // новое занятие сменяет прежнее, если глагол другой; то же самое — «занят»
    // занятие не начинают на ходу: следующий же тик хода сорвал бы его, а вещь уже оплачена
    if (steer_moves(ctx.reg, e, ctx.tick)) return DeedRefusal::Moving;
    bool swap = false;
    if (act != nullptr && act_open(act_slot(*act, ActSlot::Body), ctx.tick)) {
        const VerbId doing = window_verb(act_slot(*act, ActSlot::Body));
        if (doing >= kVerbCount || doing == verb) return DeedRefusal::Busy;
        swap = true;
    }

    const Needs row = needs_row_for(ctx.pool, id);
    const RoomId room = room_at_pos(ctx.fr, pos);

    Inventory& bag = ctx.pool.inventory(id);
    ItemId item = kInvalidItem;
    ItemSlot* from = nullptr;
    if (what.kind == ObjectKind::Bag) {
        if (what.id >= kInvSlots) return DeedRefusal::NoItem;
        from = &bag.slots[what.id];
        if (from->item == kInvalidItem || from->count == 0) return DeedRefusal::NoItem;
        item = from->item;
        if (!item_valid(item) || item_verbs(item)[verb] <= 0) return DeedRefusal::NoRow;
    }

    NpcHandle whom = kInvalidHandle;
    float left = 0.0f;
    if (verb == kVerbHeal) {
        if (item == kInvalidItem) return DeedRefusal::NoPlace;
        left = static_cast<float>(body_ceiling(ctx.reg, e, Quantity::Hpmax, ctx.tick) -
                                  ctx.pool.hp(id));
        whom = ctx.pool.handle(id);
    } else {
        left = span_left(row, verb);
    }
    // таблицы дают утоление целыми очками: остаток меньше очка — не нужда
    if (left < 1.0f) return DeedRefusal::Full;
    const ServeFlow flow = serve_flow(ctx.fr, room, a, item, place);
    if (flow.rowTicks == 0) return DeedRefusal::NoRow;
    if (flow.points <= 0.0f) return DeedRefusal::NoPlace;

    // шкала тратится и во время занятия: длину окна даёт чистая скорость, а не скорость источника
    float grow = 0.0f;
    if (verb != kVerbHeal) {
        Needs later = row;
        const float upkeep = body_quantity(ctx.reg, e, Quantity::Upkeep, ctx.tick);
        needs_advance(later, 1.0f, NeedsFlow{upkeep, 0.0f, 0.0f});
        // не меньше нуля: проба через невольный слив обнуляет давление и дала бы «убыль» остатка
        grow = std::max(0.0f, span_left(later, verb) - left) * kSimDt;
    }
    const float net = flow.points / static_cast<float>(flow.rowTicks) - grow;
    // ноль в lenMs окно читает как «длина строки»; потолок — ширина durTicks
    const float need = net > 0.0f ? std::ceil(left / net) : 65536.0f;
    std::uint32_t len = need < 1.0f ? 1u : need > 65535.0f ? 0xFFFFu : static_cast<std::uint32_t>(need);
    if (item != kInvalidItem && len > flow.rowTicks) len = flow.rowTicks;
    const ActCarrier carrier{
        .lenMs = len * static_cast<std::uint32_t>(kSimStepMs), .item = item};
    if (!act_can_pay(a, carrier, ActPurse{.carrier = from, .bag = &bag}))
        return DeedRefusal::Busy;
    plan = ServePlan{from, item, place, whom, a, carrier.lenMs, swap};
    return DeedRefusal::None;
}

}

ServeFlow serve_flow(const FloorRooms& fr, RoomId room, ActionId a, ItemId item, InteractId place) {
    ServeFlow f;
    if (a >= kActionCount) return f;
    const VerbId verb = kActionVerb[a];
    if (verb >= kVerbCount) return f;
    const std::uint32_t own = item != kInvalidItem ? item_use_ms(item) : 0u;
    f.rowTicks = ms_to_ticks(own > 0 ? own : kActionDurMs[a]);
    std::int32_t pts = 0;
    if (item != kInvalidItem) {
        pts = item_verbs(item)[verb];
    } else if (const float body = needs_body_total(verb); body > 0.0f) {
        f.points = body;
        return f;
    } else if (interact_valid(place)) {
        pts = kInteractVerbs[static_cast<std::size_t>(place)][verb];
    } else if (room != kNoRoom && room <= fr.features.size()) {
        pts = fr.room_declared(room)[verb];
    }
    f.points = pts > 0 ? static_cast<float>(pts) : 0.0f;
    return f;
}

VerbId serve_item_verb(ItemId item) {
    const ActionId a = item_action(item);
    return a < kActionCount ? kActionVerb[a] : static_cast<VerbId>(kVerbCount);
}

DeedRefusal serve_start(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                        const Deed& deed, ServeTick& out) {
    ServePlan plan;
    if (const DeedRefusal no = serve_judge(ctx, e, id, pos, deed, plan);
        no != DeedRefusal::None)
        return no;
    const ItemId item = plan.item;
    const ActCarrier carrier{.lenMs = plan.lenMs, .item = item, .place = plan.place};
    Acting& acting = ctx.reg.get_or_emplace<Acting>(e);
    if (plan.swap && break_action(acting, ActSlot::Body, kBreakLeave, ctx.tick).broken)
        ++out.broke;
    if (!act_start(acting, plan.action, carrier, ctx.tick,
                   ActPurse{.carrier = plan.from, .bag = &ctx.pool.inventory(id)}))
        return DeedRefusal::Busy;

    if (item != kInvalidItem) {
        ++out.bag;
        for (const EffectId fx : item_effects(item))
            (void)effect_land(ctx.reg, ctx.pool, e, id, fx, ctx.tick);
    }
    if (ctx.bus != nullptr)
        deed_publish(*ctx.bus, Deed{record_ref(plan.whom), 0, deed.verb}, e, pos, ctx.tick);
    ++out.began;
    ++out.byVerb[deed.verb];
    return DeedRefusal::None;
}

VerbId serve_holding(const Registry& reg, Entity e, std::uint64_t tick) {
    const VerbId none = static_cast<VerbId>(kVerbCount);
    const Acting* act = reg.try_get<const Acting>(e);
    if (act == nullptr) return none;
    const ActWindow& w = act_slot(*act, ActSlot::Body);
    return act_open(w, tick) ? window_verb(w) : none;
}

}
