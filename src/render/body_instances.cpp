#include "render/body_instances.h"

#include <algorithm>
#include <cmath>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/mob_table.h"
#include "game/prop_system.h"
#include "render/prop_pass.h"
#include "world/types.h"

namespace giga::gpu {

static_assert(kActorContract == static_cast<std::uint32_t>(game::kMobBudgetCap),
              "render kActorContract must stay locked to sim kMobBudgetCap");

namespace {

void stamp_look(PropInstance& inst, const Appearance* ap, std::uint16_t layer) {
    inst.seed = ap != nullptr ? ap->seed : 0u;
    if (layer == 0) {
        inst.look = 0;
        return;
    }
    inst.look = static_cast<std::uint32_t>(layer);
    if (ap != nullptr)
        inst.look |= (static_cast<std::uint32_t>(ap->faction) << 16) |
                     (static_cast<std::uint32_t>(ap->age) << 24);
}

} // namespace

std::uint32_t collect_body_instances(const Registry& reg, LayerId layer,
                                     const vec3& camPos, float fogEnd,
                                     PropPass& out) {
    out.clear_dynamic();
    const float period = kWorldExtent;
    std::uint32_t bodies = 0;

    auto view = reg.view<const Transform, const AABB, const Renderable>();
    for (auto e : view) {
        if (reg.all_of<CameraTag>(e)) continue;
        if (reg.all_of<StaticPropTag>(e)) continue;
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;

        const vec3 c{nearest_image(tr.pos.x, camPos.x, period),
                     nearest_image(tr.pos.y, camPos.y, period),
                     nearest_image(tr.pos.z, camPos.z, period)};
        const float dx = c.x - camPos.x, dy = c.y - camPos.y, dz = c.z - camPos.z;
        const float distSq = dx * dx + dy * dy + dz * dz;
        if (!std::isfinite(distSq)) continue;
        if (fogEnd > 0.0f) {
            const vec3& half = view.get<const AABB>(e).half;
            const float lim = fogEnd + std::fabs(half.x) + std::fabs(half.y) + std::fabs(half.z) + 0.1f;
            if (!(distSq <= lim * lim)) continue;
        }

        const auto* bp = reg.try_get<BodyParts>(e);
        const bool hasParts = bp != nullptr && bp->count != 0;
        if (out.dynamic_full()) {
            const std::uint32_t needed =
                hasParts ? static_cast<std::uint32_t>(std::min(bp->count, kMaxBodyParts))
                         : 1u;
            out.note_dynamic_overflow(needed);
            continue;
        }
        ++bodies;

        PropInstance inst{};
        inst.color = view.get<const Renderable>(e).color;

        if (hasParts) {
            const vec3 shift = c - tr.pos;
            const Appearance* ap = reg.try_get<Appearance>(e);
            const std::uint8_t partCount = std::min(bp->count, kMaxBodyParts);
            for (std::uint8_t i = 0; i < partCount; ++i) {
                const BodyPart& p = bp->part[i];
                stamp_look(inst, ap, p.layer);
                inst.origin = p.pos + shift;
                inst.rot = p.q;
                inst.scale = p.half * 2.0f;
                if (!out.add_dynamic(p.mesh, inst)) {
                    const std::uint32_t rem =
                        static_cast<std::uint32_t>(partCount - i - 1u);
                    out.note_dynamic_overflow(rem);
                    break;
                }
            }
            continue;
        }

        inst.origin = c;
        inst.scale = view.get<const AABB>(e).half * 2.0f;
        bool isSphere = false;
        if (const auto* rb = reg.try_get<RigidBody>(e)) {
            inst.rot = rb->q;
            isSphere = !reg.all_of<ContactForm>(e);
        }
        const Renderable& rr = view.get<const Renderable>(e);
        const std::uint16_t named = rr.mesh;
        stamp_look(inst, reg.try_get<Appearance>(e), rr.layer);
        if (const auto* pm = reg.try_get<game::PropMesh>(e)) {
            inst.matId = pm->matId;
            inst.flags = pm->flags;
        }
        const std::uint16_t mesh =
            named != kMeshNone ? named : (isSphere ? kMeshSphere : kMeshBox);
        out.add_dynamic(mesh, inst);
    }
    return bodies;
}

} // namespace giga::gpu
