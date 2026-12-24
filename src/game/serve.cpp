#include "game/serve.h"

#include <algorithm>
#include <cmath>

#include "core/tick.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/deed.h"
#include "game/equip.h"
#include "game/item_charge.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/prop_system.h"
#include "game/prop_verb.h"
#include "game/room_supply.h"

namespace giga::game {

namespace {

float span_left(const Needs& row, VerbId verb) {
    Needs probe = row;
    const SatisfyResult s = needs_satisfy(probe, verb, kNeedMax);
    return s.served ? s.span : 0.0f;
}

struct ServePlan {
    ItemSlot* from = nullptr;
    ActCarrier carrier{};
    ActionId action = static_cast<ActionId>(kActionCount);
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
    bool swap = false;
    if (act != nullptr && act_open(act_slot(*act, ActSlot::Body), ctx.tick)) {
        const ActWindow& w = act_slot(*act, ActSlot::Body);
        if (!act_is_flow(w) || w.what.verb == verb) return DeedRefusal::Busy;
        swap = true;
    }

    const Needs row = needs_row_for(ctx.pool, id);
    const RoomId room = room_at_pos(ctx.fr, pos);

    Inventory& bag = ctx.pool.inventory(id);
    ItemId item = kInvalidItem;
    ItemSlot* from = nullptr;
    if (what.kind == ObjectKind::Bag) {
        if (what.id >= kInvSlots) return DeedRefusal::NoItem;
        const ItemSlot& named = bag.slots[what.id];
        if (named.item == kInvalidItem || named.count == 0) return DeedRefusal::NoItem;
        item = named.item;
        if (!item_valid(item) || item_verbs(item)[verb] <= 0) return DeedRefusal::NoRow;
        from = stack_open(bag, item);
        if (from == nullptr || charge_of(*from) == 0) return DeedRefusal::NoItem;
    }
    if (verb == kVerbHeal && item == kInvalidItem) return DeedRefusal::NoPlace;
    const ServeFlow flow = serve_flow(ctx.fr, room, a, item, place);
    if (flow.rowTicks == 0) return DeedRefusal::NoRow;
    if (flow.points <= 0.0f) return DeedRefusal::NoPlace;

    std::uint32_t len = 0;
    if (from != nullptr) {
        // вещь отдаёт весь свой заряд, хочется телу или нет: длина окна — заряд по скорости строки
        const std::uint32_t pts = static_cast<std::uint32_t>(flow.points);
        len = (charge_of(*from) * flow.rowTicks + pts - 1u) / pts;
    } else {
        const float left = span_left(row, verb);
        // шкала тратится и во время занятия: длину окна даёт чистая скорость, а не скорость источника
        Needs later = row;
        const float upkeep = body_quantity(ctx.reg, e, Quantity::Upkeep, ctx.tick);
        needs_advance(later, 1.0f, NeedsFlow{upkeep, 0.0f, 0.0f});
        // не меньше нуля: проба через невольный слив обнуляет давление и дала бы «убыль» остатка
        const float grow = std::max(0.0f, span_left(later, verb) - left) * kSimDt;
        const float net = flow.points / static_cast<float>(flow.rowTicks) - grow;
        const float need = net > 0.0f ? std::ceil(left / net) : 65536.0f;
        len = need > 65535.0f ? 0xFFFFu : static_cast<std::uint32_t>(need);
    }
    // ноль в lenMs окно читает как «длина строки»; потолок — ширина durTicks
    len = len < 1u ? 1u : len > 0xFFFFu ? 0xFFFFu : len;
    const ObjectRef source = from != nullptr                       ? item_ref(item)
                             : what.kind == ObjectKind::Interactor ? what
                                                                   : ObjectRef{};
    const ActCarrier carrier{.lenMs = len * static_cast<std::uint32_t>(kSimStepMs),
                             .what = Deed{.object = source, .verb = verb}};
    if (!act_can_pay(a, carrier, ActPurse{.carrier = from, .bag = &bag}))
        return DeedRefusal::Busy;
    plan = ServePlan{from, carrier, a, swap};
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
    Acting& acting = ctx.reg.get_or_emplace<Acting>(e);
    if (plan.swap && break_action(acting, ActSlot::Body, kBreakLeave, ctx.tick).broken)
        ++out.broke;
    if (!act_start(acting, plan.action, plan.carrier, ctx.tick,
                   ActPurse{.carrier = plan.from, .bag = &ctx.pool.inventory(id)}))
        return DeedRefusal::Busy;

    if (plan.from != nullptr) ++out.bag;
    ++out.began;
    ++out.byVerb[deed.verb];
    return DeedRefusal::None;
}

DeedRefusal fill(Registry& reg, NpcPool& pool, Entity e, NpcId id, const Deed& deed,
                 std::uint64_t tick) {
    if (!pool.valid(id) || deed.object.kind != ObjectKind::Bag || deed.object.id >= kInvSlots)
        return DeedRefusal::NoItem;
    Inventory& bag = pool.inventory(id);
    const std::uint8_t cell = static_cast<std::uint8_t>(deed.object.id);
    ItemSlot& s = bag.slots[cell];
    if (s.count == 0 || !item_valid(s.item)) return DeedRefusal::NoItem;
    const ItemId unit = item_charge_fill(s.item);
    if (!item_valid(unit)) return DeedRefusal::NoRow;
    if (charge_of(s) >= item_charge_max(s.item)) return DeedRefusal::None;
    if (inventory_count(bag, unit) == 0) return DeedRefusal::NoItem;
    ActSlot at = ActSlot::Body;
    if (const Equipped* eq = reg.try_get<const Equipped>(e))
        for (const bool right : {false, true})
            if (equip_cell(*eq, hand_slot(right)) == cell) at = hand_act(right);
    const ActCarrier carrier{.windupMs = item_use_ms(s.item),
                             .what = Deed{.object = item_ref(s.item),
                                          .verb = deed.verb,
                                          .slot = static_cast<std::uint8_t>(cell + 1)},
                             .slot = at};
    return act_start(reg.get_or_emplace<Acting>(e), kActReload, carrier, tick,
                     ActPurse{.carrier = &s, .bag = &bag})
               ? DeedRefusal::None
               : DeedRefusal::Busy;
}

VerbId serve_holding(const Registry& reg, Entity e, std::uint64_t tick) {
    const VerbId none = static_cast<VerbId>(kVerbCount);
    const Acting* act = reg.try_get<const Acting>(e);
    if (act == nullptr) return none;
    const ActWindow& w = act_slot(*act, ActSlot::Body);
    return act_is_flow(w) && act_open(w, tick) ? w.what.verb : none;
}

}
