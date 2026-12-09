#include "game/hand_light.h"

#include <cmath>

#include "core/math.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_frame.h"
#include "game/combat.h"
#include "game/equip.h"
#include "game/light_table.h"
#include "game/light_vis_bake.h"
#include "game/look.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"

namespace giga::game {

void hand_lamps_step(const Registry& reg, const NpcPool& pool, LayerId layer,
                     const GravityFrame& gf, std::vector<HandLamp>& out) {
    out.clear();
    const int upAxis = (gf.axis >= 0 && gf.axis <= 2) ? gf.axis : 2;
    const float upS = gf.upSign < 0 ? -1.0f : 1.0f;
    const vec3 up = upAxis == 0   ? vec3{upS, 0.0f, 0.0f}
                    : upAxis == 1 ? vec3{0.0f, upS, 0.0f}
                                  : vec3{0.0f, 0.0f, upS};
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
        const AABB* box = reg.try_get<const AABB>(e);
        const vec3 eye =
            (box && finite_v3(box->half)) ? body_eye(tr.pos, box->half, gf) : tr.pos;
        if (!finite_v3(eye)) continue;
        const Look* lk = reg.try_get<const Look>(e);
        const vec3 fwd = lk ? safe_unit(lk->dir, tanAxis) : tanAxis;
        const vec3 right = safe_unit(cross(fwd, up), tanAxis);
        const Inventory& inv = pool.inventory(nr.id);
        for (int hIdx = 0; hIdx < 2; ++hIdx) {
            const bool isRight = hIdx == 1;
            const ItemId tool = hand_lit(inv, eq, isRight);
            if (tool == kInvalidItem) continue;
            if (equipped_intact_index(inv, eq, hand_slot(isRight)) < 0)
                continue;
            const LightId lid = static_cast<LightId>(item_def(tool).light);
            if (!light_valid(lid)) continue;
            const LightDef& ld = light_def(lid);
            // ПКМ-рука справа (+0.28), ЛКМ — слева (−0.28).
            const float side = isRight ? 0.28f : -0.28f;
            HandLamp h;
            h.pos = wrap_pos(eye + right * side - up * 0.30f + fwd * 0.10f, kWorldExtent);
            h.dir = fwd;
            h.color = light_color(ld);
            h.radiusM = static_cast<float>(ld.radiusMm) * 0.001f;
            h.level = static_cast<float>(ld.intensityE3) * 0.001f;
            h.cosOuter = (ld.coneDeg > 0u && ld.coneDeg < 180u)
                             ? std::cos(static_cast<float>(ld.coneDeg) * (3.14159265f / 180.0f))
                             : kLampOmni;
            h.flicker = ld.flicker;
            out.push_back(h);
        }
    }
}

}
