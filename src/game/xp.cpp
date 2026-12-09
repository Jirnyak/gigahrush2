#include "game/xp.h"

#include <cmath>

#include "game/combat.h"
#include "game/effect.h"
#include "game/embody.h"
#include "game/event_bus.h"
#include "game/loot.h"
#include "game/npc_pool.h"
#include "game/rpg.h"

namespace giga::game {

namespace {

std::uint32_t scale_deed_xp(std::uint32_t base, float mult) {
    if (base == 0u || !(mult > 0.0f) || !std::isfinite(mult)) return 0u;
    if (mult == 1.0f) return base;
    const double scaled = std::floor(static_cast<double>(base) * static_cast<double>(mult) + 0.5);
    if (scaled <= 0.0) return 0u;
    return scaled >= 4294967295.0 ? 0xFFFFFFFFu : static_cast<std::uint32_t>(scaled);
}

} // namespace

std::uint32_t deed_xp_preview(const Registry& reg, Entity actor, std::uint32_t baseXp,
                              std::uint64_t tick) {
    if (baseXp == 0u || actor == entt::null || !reg.valid(actor)) return 0u;
    const float total = body_quantity_total(reg, actor, Quantity::Xp, tick);
    return scale_deed_xp(baseXp, total);
}

XpTick deed_xp_step(Registry& reg, NpcPool& pool, const EventBus& bus) {
    XpTick out;
    const std::size_t n = bus.size();
    const Event* batch = bus.events();
    for (std::size_t i = 0; i < n; ++i) {
        const Event& ev = batch[i];
        if (ev.type != EventType::Deed) continue;
        ++out.deeds;
        if (ev.d == 0) continue;
        const Entity actor = static_cast<Entity>(ev.a);
        if (actor == entt::null || !reg.valid(actor)) continue;
        RpgStats* sheet = reg.try_get<RpgStats>(actor);
        if (sheet == nullptr) continue;
        const std::uint32_t effectiveBase =
            scale_deed_xp(ev.d, body_quantity(reg, actor, Quantity::Xp, ev.tick));
        if (effectiveBase == 0u) continue;
        const NpcRef* ref = reg.try_get<NpcRef>(actor);
        const bool row = ref != nullptr && pool.valid(ref->id);
        const XpAward a = row ? award_xp(*sheet, effectiveBase, &pool.hp(ref->id),
                                         &pool.max_hp(ref->id))
                              : award_xp(*sheet, effectiveBase);
        ++out.awarded;
        out.xp += effectiveBase;
        out.levels += a.levelsGained;
    }
    return out;
}

namespace {

RankEntry rank_entry(const NpcPool& pool, NpcId id, const RpgStats& sheet) {
    RankEntry r;
    r.id = id;
    r.xp = xp_total(sheet);
    r.value = inventory_value(pool.inventory(id));
    r.score = r.xp + static_cast<std::uint64_t>(r.value > 0 ? r.value : 0);
    r.level = sheet.level;
    return r;
}

void rank_insert(RankCensus& c, const RankEntry& r) {
    for (std::size_t i = 0; i < kRankTop; ++i) {
        if (c.top[i].id != 0xFFFFFFFFu && c.top[i].score >= r.score) continue;
        for (std::size_t j = kRankTop - 1; j > i; --j) c.top[j] = c.top[j - 1];
        c.top[i] = r;
        return;
    }
}

} // namespace

RankCensus rank_census(const Registry& reg, const NpcPool& pool, NpcId who) {
    RankCensus out;
    // Счёт `who` — первым: его место = 1 + число записей со счётом строго выше.
    bool haveWho = false;
    auto bodies = reg.view<const NpcRef, const RpgStats>();
    for (auto e : bodies) {
        const NpcRef& ref = bodies.get<const NpcRef>(e);
        if (ref.id != who || !npc_ref_current(pool, ref) || !pool.alive(who)) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        out.who = rank_entry(pool, who, bodies.get<const RpgStats>(e));
        haveWho = true;
    }
    if (!haveWho && who < pool.count() && pool.alive(who) && !pool.embodied(who)) {
        out.who = rank_entry(pool, who, pool.rpg(who));
        haveWho = true;
    }
    std::uint32_t above = 0;
    const auto count = [&](const RankEntry& r) {
        ++out.records;
        rank_insert(out, r);
        if (haveWho && r.score > out.who.score) ++above;
    };
    // Невоплощённые — листом строки.
    for (NpcId id = 0; id < pool.count(); ++id)
        if (pool.alive(id) && !pool.embodied(id)) count(rank_entry(pool, id, pool.rpg(id)));
    // Воплощённые — живым листом тела.
    for (auto e : bodies) {
        const NpcRef& ref = bodies.get<const NpcRef>(e);
        if (!npc_ref_current(pool, ref) || !pool.alive(ref.id)) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;
        count(rank_entry(pool, ref.id, bodies.get<const RpgStats>(e)));
    }
    if (haveWho) out.place = above + 1u;
    return out;
}

} // namespace giga::game
