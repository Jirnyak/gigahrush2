#include "game/serve_step.h"

#include "core/rng.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/ai.h"
#include "game/combat.h"
#include "game/guide.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/npc_ref.h"
#include "game/room_supply.h"
#include "sim/controller.h"

namespace giga::game {

namespace {

VerbId window_verb(const ActWindow& w) {
    if (w.durTicks == 0 || w.action >= kActionCount)
        return static_cast<VerbId>(kVerbCount);
    return kActionVerb[w.action];
}

float flow_effect(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                  LayerId layer, VerbId verb, ItemId item, std::uint32_t ticks,
                  std::uint32_t dur, std::uint32_t done, std::uint64_t lastTick,
                  ServeTick& out) {
    if (ticks == 0 || dur == 0) return 0.0f;
    if (verb == kVerbHeal) {
        if (item == kInvalidItem) return 0.0f;
        const std::int64_t a = item_verbs(item)[kVerbHeal];
        const std::int64_t got = a * done / dur - a * (done - ticks) / dur;
        (void)apply_heal(ctx.reg, ctx.pool, e, static_cast<std::int16_t>(got));
        return 0.0f;
    }
    Needs& n = ctx.pool.needs(id);
    const float share = static_cast<float>(ticks) / static_cast<float>(dur);
    if (item != kInvalidItem) {
        const SatisfyResult sat =
            needs_satisfy(n, verb, static_cast<float>(item_verbs(item)[verb]) * share);
        return sat.served ? sat.gained : 0.0f;
    }
    const RoomId room = room_at_pos(ctx.fr, pos);
    const float total = serve_flow_total(ctx.reg, ctx.fr, room, layer, verb);
    const SatisfyResult sat = needs_satisfy(n, verb, total * share);
    if (needs_body_total(verb) > 0.0f && !room_offers(ctx.fr, room, verb) &&
        ctx.world != nullptr && ctx.excreted != nullptr) {
        const float p = static_cast<float>(kReliefUrineAtoms) /
                        static_cast<float>(dur);
        for (std::uint32_t i = 0; i < ticks; ++i) {
            const std::uint32_t h = giga::hash2(
                static_cast<std::uint32_t>(entt::to_integral(e)),
                static_cast<std::uint32_t>(lastTick - i));
            if (giga::rand01(h) >= p) continue;
            out.puddles += static_cast<std::uint32_t>(
                relief_urine(*ctx.world, pos, 1, *ctx.excreted));
        }
    }
    return sat.served ? sat.gained : 0.0f;
}

bool body_left(const Registry& reg, Entity e, std::uint64_t tick) {
    switch (decider_of(reg, e)) {
        case Decider::Resident:
            return steer_claimed_by_stronger(reg, e, SteerRank::Errand, tick);
        case Decider::Human: {
            const Controller* c = reg.try_get<Controller>(e);
            return c != nullptr && length(c->wishDir) > kWishMinLen;
        }
        case Decider::Monster:
        case Decider::None:
            return false;
    }
    return false;
}

}

bool serve_busy(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                LayerId layer, ServeTick& out) {
    Acting* act = ctx.reg.try_get<Acting>(e);
    if (act == nullptr) return false;
    ActWindow& w = act_slot(*act, ActSlot::Body);
    const VerbId mine = window_verb(w);
    if (mine >= kVerbCount) return false;
    const bool wasDone = w.applied != 0;
    const std::uint32_t ticks = acting_take_flow(*act, ActSlot::Body, ctx.tick);
    if (ticks > 0)
        out.reliefSum += flow_effect(ctx, e, id, pos, layer, mine, w.item, ticks,
                                     w.durTicks, w.applyTicks, w.startTick + w.applyTicks,
                                     out);
    if (!wasDone && w.applied != 0) ++out.applied;
    if (!act_busy(w, ctx.tick)) return false;
    ++out.holding;
    return true;
}

void serve_step(const ServeCtx& ctx, LayerId layer, ServeTick& out) {
    (void)ctx.reg.storage<Dead>();
    auto view = ctx.reg.view<Acting, const NpcRef, const Transform>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        Acting& act = view.get<Acting>(e);
        ActWindow& w = act_slot(act, ActSlot::Body);
        if (window_verb(w) >= kVerbCount) continue;
        if (!act_open(w, ctx.tick)) continue;
        const NpcId id = view.get<const NpcRef>(e).id;
        if (!ctx.pool.valid(id)) continue;
        if (body_left(ctx.reg, e, ctx.tick)) {
            if (break_action(act, ActSlot::Body, kBreakLeave, ctx.tick).broken)
                ++out.broke;
            continue;
        }
        serve_busy(ctx, e, id, tr.pos, layer, out);
    }
}

}
