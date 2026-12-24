#include "game/serve_step.h"

#include "core/rng.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/body_kind.h"
#include "game/brain.h"
#include "game/combat.h"
#include "game/deed.h"
#include "game/guide.h"
#include "game/item_charge.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/needs_step.h"
#include "game/npc_ref.h"
#include "game/prop_system.h"
#include "game/room_supply.h"

namespace giga::game {

namespace {

InteractId act_place(const Registry& reg, const ActWindow& w) {
    const Entity at = static_cast<Entity>(w.what.object.id);
    if (w.what.object.kind != ObjectKind::Interactor || !reg.valid(at) ||
        !reg.all_of<StaticPropTag>(at))
        return kNoInteract;
    const Interactable* ia = reg.try_get<const Interactable>(at);
    return ia != nullptr ? ia->row : kNoInteract;
}

struct FlowTick {
    float relief = 0.0f;
    bool full = false;
    // в этот квант телу досталась первая доля окна: с неё деяние и есть факт
    bool first = false;
};

FlowTick flow_item(const ServeCtx& ctx, Entity e, NpcId id, const ActWindow& w,
                   const ServeFlow& f, VerbId verb, std::uint32_t ticks) {
    FlowTick out;
    const ItemId item = act_item(w);
    ItemSlot* const s = stack_open(ctx.pool.inventory(id), item);
    if (s == nullptr) return out;
    const std::int64_t a = static_cast<std::int64_t>(f.points);
    const std::int64_t done = w.applyTicks;
    const std::int64_t row = f.rowTicks;
    const std::int64_t before = a * (done - ticks) / row;
    const std::int64_t due = a * done / row - before;
    const std::uint16_t whole = item_charge_max(item);
    const std::uint16_t had = charge_of(*s);
    const std::uint16_t got = static_cast<std::uint16_t>(due < had ? due : had);
    if (got == 0) return out;
    const std::uint64_t last = w.startTick + w.applyTicks;
    if (verb == kVerbHeal) {
        (void)apply_heal(ctx.reg, ctx.pool, e, static_cast<std::int16_t>(got), ctx.tick);
    } else {
        const SatisfyResult sat = needs_satisfy(ctx.pool.needs(id), verb,
                                                static_cast<float>(got),
                                                static_cast<std::uint32_t>(last));
        out.relief = sat.served ? sat.gained : 0.0f;
    }
    (void)stack_spend(*s, got);
    const EffectPart part{static_cast<std::uint16_t>(whole - had),
                          static_cast<std::uint16_t>(whole - had + got), whole};
    for (const EffectId fx : item_effects(item)) {
        if (ctx.reg.all_of<Dead>(e)) break;
        (void)effect_land(ctx.reg, ctx.pool, e, id, fx, ctx.tick, part);
    }
    out.first = before == 0;
    return out;
}

FlowTick flow_effect(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                     const ActWindow& w, const ServeFlow& f, VerbId verb, std::uint32_t ticks,
                     ServeTick& out) {
    if (ticks == 0 || f.rowTicks == 0) return {};
    if (act_item(w) != kInvalidItem) return flow_item(ctx, e, id, w, f, verb, ticks);
    FlowTick flow;
    const std::uint64_t last = w.startTick + w.applyTicks;
    const float amount =
        f.points * static_cast<float>(ticks) / static_cast<float>(f.rowTicks);
    const SatisfyResult sat = needs_satisfy(ctx.pool.needs(id), verb, amount,
                                            static_cast<std::uint32_t>(last));
    flow.full = !(sat.span > 0.0f);
    flow.first = w.applyTicks == ticks && sat.served && sat.span > 0.0f;
    if (sat.relievedPee > 0.0f && ctx.world != nullptr && ctx.excreted != nullptr) {
        const float p = sat.relievedPee / kNeedMax *
                        static_cast<float>(kReliefUrineAtoms) / static_cast<float>(ticks);
        for (std::uint32_t i = 0; i < ticks; ++i) {
            const std::uint32_t h = giga::hash2(
                static_cast<std::uint32_t>(entt::to_integral(e)),
                static_cast<std::uint32_t>(last - i));
            if (giga::rand01(h) >= p) continue;
            out.puddles += static_cast<std::uint32_t>(
                relief_urine(*ctx.world, pos, 1, *ctx.excreted));
        }
    }
    flow.relief = sat.served ? sat.gained : 0.0f;
    return flow;
}

bool body_left(const Registry& reg, Entity e, std::uint64_t tick) {
    return reg.all_of<BodyKind>(e) && steer_moves(reg, e, tick);
}

bool serve_busy(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos, ServeTick& out) {
    Acting* act = ctx.reg.try_get<Acting>(e);
    if (act == nullptr) return false;
    ActWindow& w = act_slot(*act, ActSlot::Body);
    const VerbId mine = w.what.verb;
    const bool wasDone = w.applied != 0;
    const ItemId item = act_item(w);
    const InteractId place = act_place(ctx.reg, w);
    const ServeFlow f = serve_flow(ctx.fr, room_at_pos(ctx.fr, pos), w.action, item, place);
    // судить до взятия кванта: последний квант закрыл бы окно свершившимся
    const bool gone =
        w.what.object.kind == ObjectKind::Interactor
            ? !interact_valid(place)
            : item != kInvalidItem && stack_open(ctx.pool.inventory(id), item) == nullptr;
    if (!wasDone && (gone || f.points <= 0.0f)) {
        if (break_action(*act, ActSlot::Body, kBreakLeave, ctx.tick).broken) ++out.broke;
        return false;
    }
    const std::uint32_t ticks = acting_take_flow(*act, ActSlot::Body, ctx.tick);
    if (ticks > 0) {
        const FlowTick flow = flow_effect(ctx, e, id, pos, w, f, mine, ticks, out);
        out.reliefSum += flow.relief;
        if (flow.first && ctx.bus != nullptr) {
            const NpcHandle whom = mine == kVerbHeal ? ctx.pool.handle(id) : kInvalidHandle;
            deed_publish(*ctx.bus, Deed{record_ref(whom), 0, mine}, e, pos, ctx.tick);
        }
        if (flow.full) acting_finish_flow(*act, ActSlot::Body);
    }
    if (!wasDone && w.applied != 0) ++out.applied;
    if (!act_busy(w, ctx.tick)) return false;
    ++out.holding;
    return true;
}

ItemSlot* fill_carrier(Inventory& bag, const ActWindow& w) {
    const ItemId item = act_item(w);
    if (w.what.slot != 0 && w.what.slot <= kInvSlots)
        if (ItemSlot& s = bag.slots[w.what.slot - 1]; s.item == item && s.count != 0) return &s;
    return stack_open(bag, item);
}

void fill_contact(const ServeCtx& ctx, Entity e, NpcId id, Acting& act) {
    Inventory& bag = ctx.pool.inventory(id);
    for (std::size_t i = 0; i < kActSlotCount; ++i) {
        const ActWindow& w = act.slot[i];
        if (w.durTicks == 0 || w.applied != 0 || kActionCost[w.action] != ActCost::Fill) continue;
        // вещь могла уйти из сумки: контакт снимается и без неё, иначе слот открыт навсегда
        const ActPurse purse{.carrier = fill_carrier(bag, w), .bag = &bag};
        if (acting_take_apply(act, static_cast<ActSlot>(i), ctx.tick, purse))
            sync_armour(ctx.reg, ctx.pool, e);
    }
}

}

void serve_step(const ServeCtx& ctx, LayerId layer, ServeTick& out) {
    (void)ctx.reg.storage<Dead>();
    auto view = ctx.reg.view<Acting, const NpcRef, const Transform>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        Acting& act = view.get<Acting>(e);
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!ctx.pool.valid(id)) continue;
        if (!ctx.reg.all_of<Dead>(e)) fill_contact(ctx, e, id, act);
        ActWindow& w = act_slot(act, ActSlot::Body);
        if (!act_is_flow(w) || !act_open(w, ctx.tick)) continue;
        if (body_left(ctx.reg, e, ctx.tick)) {
            if (break_action(act, ActSlot::Body, kBreakLeave, ctx.tick).broken)
                ++out.broke;
            continue;
        }
        serve_busy(ctx, e, id, tr.pos, out);
    }
}

}
