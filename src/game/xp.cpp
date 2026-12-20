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
        const NpcRef* ref = reg.try_get<const NpcRef>(actor);
        const bool row = ref != nullptr && pool.valid(ref->id);
        const XpAward a = row ? award_granted(*sheet, effectiveBase, &pool.hp(ref->id))
                              : award_granted(*sheet, effectiveBase);
        if (row) pool.rpg(ref->id) = *sheet;
        ++out.awarded;
        out.xp += effectiveBase;
        out.levels += a.levelsGained;
    }
    return out;
}

} // namespace giga::game
