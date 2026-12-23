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
    NpcHandle whom = kInvalidHandle;
    ActionId action = static_cast<ActionId>(kActionCount);
    std::uint32_t lenMs = 0;
    bool swap = false;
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
    // новое занятие сменяет прежнее, если глагол другой; то же самое — «занят»
    // занятие не начинают на ходу: следующий же тик хода сорвал бы его, а вещь уже оплачена
    if (steer_moves(ctx.reg, e, ctx.tick)) return ServeRefusal::Busy;
    bool swap = false;
    if (act != nullptr && act_open(act_slot(*act, ActSlot::Body), ctx.tick)) {
        const VerbId doing = window_verb(act_slot(*act, ActSlot::Body));
        if (doing >= kVerbCount || doing == verb) return ServeRefusal::Busy;
        swap = true;
    }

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
    float left = 0.0f;
    if (verb == kVerbHeal) {
        if (item == kInvalidItem) return ServeRefusal::NoPlace;
        left = static_cast<float>(ctx.pool.max_hp(id)) - static_cast<float>(ctx.pool.hp(id));
        whom = ctx.pool.handle(id);
    } else {
        left = span_left(row, verb);
    }
    // таблицы дают утоление целыми очками: остаток меньше очка — не нужда
    if (left < 1.0f) return ServeRefusal::Full;
    const ServeFlow flow = serve_flow(ctx.fr, room, a, item);
    if (flow.rowTicks == 0) return ServeRefusal::NoRow;
    if (flow.points <= 0.0f) return ServeRefusal::NoPlace;

    // шкала тратится и во время занятия: длину окна даёт чистая скорость, а не скорость источника
    float grow = 0.0f;
    if (verb != kVerbHeal) {
        Needs later = row;
        needs_advance(later, 1.0f, NeedsFlow{body_upkeep(ctx.reg, e, ctx.tick), 0.0f, 0.0f});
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
        return ServeRefusal::Busy;
    plan = ServePlan{from, item, whom, a, carrier.lenMs, swap};
    return ServeRefusal::None;
}

}

ServeFlow serve_flow(const FloorRooms& fr, RoomId room, ActionId a, ItemId item) {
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
    } else if (room != kNoRoom && room <= fr.features.size()) {
        pts = fr.room_declared(room)[verb];
    }
    f.points = pts > 0 ? static_cast<float>(pts) : 0.0f;
    return f;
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
    const ActCarrier carrier{.lenMs = plan.lenMs, .item = item};
    Acting& acting = ctx.reg.get_or_emplace<Acting>(e);
    if (plan.swap && break_action(acting, ActSlot::Body, kBreakLeave, ctx.tick).broken)
        ++out.broke;
    if (!act_start(acting, plan.action, carrier, ctx.tick,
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

VerbId serve_holding(const Registry& reg, Entity e, std::uint64_t tick) {
    const VerbId none = static_cast<VerbId>(kVerbCount);
    const Acting* act = reg.try_get<const Acting>(e);
    if (act == nullptr) return none;
    const ActWindow& w = act_slot(*act, ActSlot::Body);
    return act_open(w, tick) ? window_verb(w) : none;
}

}
