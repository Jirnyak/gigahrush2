#include "game/serve_step.h"

#include "core/rng.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/action_table.h"
#include "game/brain.h"
#include "game/combat.h"
#include "game/guide.h"
#include "game/item_table.h"
#include "game/needs.h"
#include "game/npc_ref.h"
#include "game/room_supply.h"

namespace giga::game {

namespace {

VerbId window_verb(const ActWindow& w) {
    if (w.durTicks == 0 || w.action >= kActionCount)
        return static_cast<VerbId>(kVerbCount);
    return kActionVerb[w.action];
}

float flow_effect(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                  const ActWindow& w, const ServeFlow& f, VerbId verb, std::uint32_t ticks,
                  bool& full, ServeTick& out) {
    if (ticks == 0 || f.rowTicks == 0) return 0.0f;
    if (verb == kVerbHeal) {
        if (w.item == kInvalidItem) return 0.0f;
        const std::int64_t a = static_cast<std::int64_t>(f.points);
        const std::int64_t done = w.applyTicks;
        const std::int64_t row = f.rowTicks;
        const std::int64_t got = a * done / row - a * (done - ticks) / row;
        (void)apply_heal(ctx.reg, ctx.pool, e, static_cast<std::int16_t>(got));
        full = ctx.pool.hp(id) >= ctx.pool.max_hp(id);
        return 0.0f;
    }
    const std::uint64_t last = w.startTick + w.applyTicks;
    const float amount =
        f.points * static_cast<float>(ticks) / static_cast<float>(f.rowTicks);
    const SatisfyResult sat = needs_satisfy(ctx.pool.needs(id), verb, amount,
                                            static_cast<std::uint32_t>(last));
    full = !(sat.span > 0.0f);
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
    return sat.served ? sat.gained : 0.0f;
}

bool body_left(const Registry& reg, Entity e, std::uint64_t tick) {
    return decider_of(reg, e) == Decider::Resident && steer_moves(reg, e, tick);
}

bool serve_busy(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos, ServeTick& out) {
    Acting* act = ctx.reg.try_get<Acting>(e);
    if (act == nullptr) return false;
    ActWindow& w = act_slot(*act, ActSlot::Body);
    const VerbId mine = window_verb(w);
    if (mine >= kVerbCount) return false;
    const bool wasDone = w.applied != 0;
    const ServeFlow f = serve_flow(ctx.fr, room_at_pos(ctx.fr, pos), w.action, w.item);
    // место перестало давать (тело вытолкнули, койку сломали): занятие сорвано, а не идёт вхолостую
    if (!wasDone && f.points <= 0.0f) {
        if (break_action(*act, ActSlot::Body, kBreakLeave, ctx.tick).broken) ++out.broke;
        return false;
    }
    const std::uint32_t ticks = acting_take_flow(*act, ActSlot::Body, ctx.tick);
    if (ticks > 0) {
        bool full = false;
        out.reliefSum += flow_effect(ctx, e, id, pos, w, f, mine, ticks, full, out);
        if (full) acting_finish_flow(*act, ActSlot::Body);
    }
    if (!wasDone && w.applied != 0) ++out.applied;
    if (!act_busy(w, ctx.tick)) return false;
    ++out.holding;
    return true;
}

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
        // окно этого тика ход не рвёт: начавший есть на ходу остановится следующей заявкой
        if (w.startTick < ctx.tick && body_left(ctx.reg, e, ctx.tick)) {
            if (break_action(act, ActSlot::Body, kBreakLeave, ctx.tick).broken)
                ++out.broke;
            continue;
        }
        serve_busy(ctx, e, id, tr.pos, out);
    }
}

}
