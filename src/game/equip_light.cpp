#include "game/equip_light.h"

#include <cmath>

#include "core/math.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/combat.h"
#include "game/equip.h"
#include "game/light_table.h"
#include "game/light_vis_bake.h"
#include "game/look.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/projectile.h"
#include "game/prop_light.h"

namespace giga::game {

void equip_lamps_step(const Registry& reg, NpcPool& pool, LayerId layer, const GravityFrame& gf,
                      std::uint64_t tick, std::vector<HandLamp>& out) {
    out.clear();
    const int upAxis = (gf.axis >= 0 && gf.axis <= 2) ? gf.axis : 2;
    const int tanA = (gf.tanA >= 0 && gf.tanA <= 2 && gf.tanA != upAxis)
                         ? gf.tanA
                         : (upAxis == 0 ? 1 : 0);
    const vec3 tanAxis = tanA == 0   ? vec3{1.0f, 0.0f, 0.0f}
                         : tanA == 1 ? vec3{0.0f, 1.0f, 0.0f}
                                     : vec3{0.0f, 0.0f, 1.0f};
    const auto finite_v3 = [](const vec3& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    };
    const auto safe_unit = [&finite_v3](const vec3& v, const vec3& fallback) {
        if (!finite_v3(v)) return fallback;
        const double dx = static_cast<double>(v.x);
        const double dy = static_cast<double>(v.y);
        const double dz = static_cast<double>(v.z);
        const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(len) || !(len > 1e-4)) return fallback;
        const double inv = 1.0 / len;
        return vec3{static_cast<float>(dx * inv),
                    static_cast<float>(dy * inv),
                    static_cast<float>(dz * inv)};
    };
    auto view = reg.view<const Transform, const NpcRef, const Equipped>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (!finite_v3(tr.pos)) continue;
        if (reg.any_of<Corpse, Dead>(e)) continue;
        const NpcRef& nr = view.get<const NpcRef>(e);
        if (!npc_ref_current(pool, nr) || !pool.alive(nr.id)) continue;
        const Equipped& eq = view.get<const Equipped>(e);
        Inventory& inv = pool.inventory(nr.id);
        // заряд света — секунды горения: очко раз в kSimHz тиков, фаза по телу разносит списания
        const bool second = (tick + entt::to_integral(e)) % static_cast<std::uint64_t>(kSimHz) == 0;
        for (std::size_t r = 0; r < kEquipSlotCount; ++r) {
            const EquipSlot slot = slot_of_row(r);
            const ItemId lit = slot_lit(inv, eq, slot);
            if (lit == kInvalidItem) continue;
            const int cell = equipped_intact_index(inv, eq, slot);
            if (cell < 0) continue;
            if (second) (void)stack_spend(inv.slots[cell], 1);
            const LightId lid = static_cast<LightId>(item_def(lit).light);
            if (!light_valid(lid)) continue;
            const LightDef& ld = light_def(lid);
            Frame at;
            if (!body_slot_frame(reg, e, gf, slot, at) || !finite_v3(at.pos)) continue;
            HandLamp h;
            h.pos = at.pos;
            h.dir = safe_unit(frame_fwd(body_sight(reg, e)), tanAxis);
            h.color = light_color(ld);
            h.radiusM = static_cast<float>(ld.radiusMm) * 0.001f;
            h.level = static_cast<float>(ld.intensityE3) * 0.001f;
            h.cosOuter = (ld.coneDeg > 0u && ld.coneDeg < 180u)
                             ? std::cos(static_cast<float>(ld.coneDeg) * (3.14159265f / 180.0f))
                             : kLampOmni;
            h.flicker = ld.flicker;
            h.seed = static_cast<std::uint32_t>(entt::to_integral(e)) *
                         static_cast<std::uint32_t>(kEquipSlotCount) +
                     static_cast<std::uint32_t>(r);
            out.push_back(h);
        }
    }
    for (auto [e, tr, pl] : reg.view<const Transform, const PropLight>().each()) {
        if (tr.layer != layer || !finite_v3(tr.pos)) continue;
        if (reg.all_of<StaticPropTag>(e) && pl.slot != kNoLightSlot) continue;
        HandLamp h;
        h.pos = lamp_point(reg, e, tr.pos, pl);
        h.color = pl.color;
        h.radiusM = pl.radiusM;
        h.level = pl.intensity;
        h.flicker = pl.flicker;
        h.seed = static_cast<std::uint32_t>(entt::to_integral(e));
        out.push_back(h);
    }
    for (auto [e, tr, shot] : reg.view<const Transform, const Projectile>().each()) {
        if (tr.layer != layer || shot.ttlMs == 0 || !light_valid(shot.light) || !finite_v3(tr.pos))
            continue;
        const LightDef& ld = light_def(shot.light);
        HandLamp h;
        h.pos = tr.pos;
        h.color = light_color(ld);
        h.radiusM = static_cast<float>(ld.radiusMm) * 0.001f;
        h.level = static_cast<float>(ld.intensityE3) * 0.001f;
        h.flicker = ld.flicker;
        h.seed = static_cast<std::uint32_t>(entt::to_integral(e));
        out.push_back(h);
    }
}

}
