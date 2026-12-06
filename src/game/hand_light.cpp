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
    const float upS = static_cast<float>(gf.upSign);
    const vec3 up = gf.axis == 0   ? vec3{upS, 0.0f, 0.0f}
                    : gf.axis == 1 ? vec3{0.0f, upS, 0.0f}
                                   : vec3{0.0f, 0.0f, upS};
    const vec3 tanAxis = gf.tanA == 0   ? vec3{1.0f, 0.0f, 0.0f}
                         : gf.tanA == 1 ? vec3{0.0f, 1.0f, 0.0f}
                                        : vec3{0.0f, 0.0f, 1.0f};
    auto view = reg.view<const Transform, const NpcRef, const Equipped>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.any_of<Corpse, Dead>(e)) continue;
        const NpcRef& nr = view.get<const NpcRef>(e);
        if (!npc_ref_current(pool, nr) || !pool.alive(nr.id)) continue;
        const Equipped& eq = view.get<const Equipped>(e);
        const AABB* box = reg.try_get<const AABB>(e);
        const vec3 eye = box ? body_eye(tr.pos, box->half, gf) : tr.pos;
        const Look* lk = reg.try_get<const Look>(e);
        const vec3 fwd = (lk && length(lk->dir) > 1e-4f) ? normalize(lk->dir) : tanAxis;
        const vec3 cr = cross(fwd, up);
        const vec3 right = length(cr) > 1e-4f ? normalize(cr) : tanAxis;
        for (int hIdx = 0; hIdx < 2; ++hIdx) {
            const ItemId tool = hand_lit(pool.inventory(nr.id), eq, hIdx == 1);
            if (tool == kInvalidItem) continue;
            const LightDef& ld = light_def(static_cast<LightId>(item_def(tool).light));
            // ПКМ-рука справа (+0.28), ЛКМ — слева (−0.28).
            const float side = hIdx == 1 ? 0.28f : -0.28f;
            HandLamp h;
            h.pos = wrap_pos(eye + right * side - up * 0.30f + fwd * 0.10f, kWorldExtent);
            h.dir = fwd;
            h.color = light_color(ld);
            h.radiusM = static_cast<float>(ld.radiusMm) * 0.001f;
            h.level = static_cast<float>(ld.intensityE3) * 0.001f;
            h.cosOuter = ld.coneDeg != 0
                             ? std::cos(static_cast<float>(ld.coneDeg) * (3.14159265f / 180.0f))
                             : kLampOmni;
            h.flicker = ld.flicker;
            out.push_back(h);
        }
    }
}

}
