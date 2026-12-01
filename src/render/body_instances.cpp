#include "render/body_instances.h"

#include "core/wrap.h"
#include "ecs/components.h"
#include "render/prop_pass.h"
#include "world/types.h"

namespace giga::gpu {

namespace {

// Вид тела в экземпляр (И5в+г, [render/prop_mesh.h] seed/look): зерно палитры
// и слой атласа | фракция | возраст. Без вида или без слоя — нули: часть
// красится `color`, как до атласа.
void stamp_look(PropInstance& inst, const Appearance* ap, std::uint16_t layer) {
    if (ap == nullptr || layer == 0) {
        inst.seed = 0;
        inst.look = 0;
        return;
    }
    inst.seed = ap->seed;
    inst.look = static_cast<std::uint32_t>(layer) |
                (static_cast<std::uint32_t>(ap->faction) << 16) |
                (static_cast<std::uint32_t>(ap->age) << 24);
}

} // namespace

std::uint32_t collect_body_instances(const Registry& reg, LayerId layer,
                                     const vec3& camPos, float fogEnd,
                                     PropPass& out) {
    out.clear_dynamic();
    const float fogEndSq = fogEnd * fogEnd;
    // Toroidal (minimal-image) placement, identical to every pass: the body
    // lands at the tile-copy nearest the camera, so one across the seam shows
    // in front of the player instead of vanishing at the wrap. One shared
    // definition (core/wrap.h), mirrored by prop.vert / cull.comp.
    const float period = kWorldExtent;
    std::uint32_t bodies = 0;

    auto view = reg.view<const Transform, const AABB, const Renderable>();
    for (auto e : view) {
        // Don't draw the viewer's own body: it would fill the first-person view.
        if (reg.all_of<CameraTag>(e)) continue;
        // Static furniture is the static set's ([jirnyak.md] section 18).
        // Detached props drop StaticPropTag for DynamicBodyTag and land here.
        if (reg.all_of<StaticPropTag>(e)) continue;
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;

        const vec3 c{nearest_image(tr.pos.x, camPos.x, period),
                     nearest_image(tr.pos.y, camPos.y, period),
                     nearest_image(tr.pos.z, camPos.z, period)};
        const float dx = c.x - camPos.x, dy = c.y - camPos.y, dz = c.z - camPos.z;
        if (dx * dx + dy * dy + dz * dz > fogEndSq) continue; // fogged to black
        ++bodies;

        PropInstance inst{};
        inst.color = view.get<const Renderable>(e).color;

        // ТЕЛО ИЗ ЧАСТЕЙ (CANON S28.3, И2): живое тело с позой рисуется
        // частями своего плана, а не боксом коллайдера. Поза написана игровым
        // проходом (`body_parts_step`), здесь она только читается. Торический
        // образ — ОДИН на тело (сдвиг центра).
        if (const auto* bp = reg.try_get<BodyParts>(e);
            bp != nullptr && bp->count != 0) {
            const vec3 shift = c - tr.pos;
            const Appearance* ap = reg.try_get<Appearance>(e);
            for (std::uint8_t i = 0; i < bp->count; ++i) {
                const BodyPart& p = bp->part[i];
                stamp_look(inst, ap, p.layer);
                inst.origin = p.pos + shift;
                inst.rot = p.q;
                inst.scale = p.half * 2.0f; // the unit mesh spans +-0.5
                if (!out.add_dynamic(p.mesh, inst))
                    return bodies;
            }
            continue;
        }

        inst.origin = c;
        inst.scale = view.get<const AABB>(e).half * 2.0f;
        // Tumbling bodies carry a RigidBody orientation; everything else draws
        // axis-aligned (identity quat). Read-only skin over sim state —
        // sim -> render only, as ever.
        bool isSphere = false;
        if (const auto* rb = reg.try_get<RigidBody>(e)) {
            inst.rot = rb->q;
            isSphere = !reg.all_of<ContactForm>(e);
        }
        // The mesh the birth door named (И5б-3: the prop's row, the plan's
        // segment); none — the form of the physics, as before.
        const Renderable& rr = view.get<const Renderable>(e);
        const std::uint16_t named = rr.mesh;
        stamp_look(inst, reg.try_get<Appearance>(e), rr.layer);
        const std::uint16_t mesh =
            named != kMeshNone ? named : (isSphere ? kMeshSphere : kMeshBox);
        if (!out.add_dynamic(mesh, inst))
            return bodies;
    }
    return bodies;
}

} // namespace giga::gpu
