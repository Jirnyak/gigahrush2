#include "render/body_instances.h"

#include <algorithm>
#include <cmath>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/mob_table.h"
#include "game/prop_system.h"
#include "render/prop_pass.h"
#include "sim/camera.h"
#include "world/types.h"

namespace giga::gpu {

static_assert(kActorContract == static_cast<std::uint32_t>(game::kMobBudgetCap),
              "render kActorContract must stay locked to sim kMobBudgetCap");

namespace {

bool vec3_finite(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool quat_valid(const quat& q) {
    if (!std::isfinite(q.x) || !std::isfinite(q.y) ||
        !std::isfinite(q.z) || !std::isfinite(q.w))
        return false;
    const float n2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    return std::isfinite(n2) && n2 > 1e-8f;
}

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

template <typename Pool>
auto pool_get(const Pool* pool, Entity e) -> decltype(&pool->get(e)) {
    return (pool != nullptr && pool->contains(e)) ? &pool->get(e) : nullptr;
}

} // namespace

std::uint32_t collect_body_instances(const Registry& reg, LayerId layer,
                                     const vec3& camPos, float fogEnd,
                                     PropPass& out) {
    out.clear_dynamic();
    const float period = kWorldExtent;
    std::uint32_t bodies = 0;

    const auto* bodyPartsPool   = reg.storage<BodyParts>();
    const auto* appearancePool  = reg.storage<Appearance>();
    const auto* rigidBodyPool   = reg.storage<RigidBody>();
    const auto* contactFormPool = reg.storage<ContactForm>();
    const auto* propMeshPool    = reg.storage<game::PropMesh>();
    Entity seatOf = entt::null;
    std::uint8_t seatNode = 0;
    if (const Entity camE = camera_entity(reg); camE != entt::null)
        if (const Anchor* seat = reg.try_get<const Anchor>(camE)) {
            seatOf = seat->to;
            seatNode = seat->node;
        }

    auto view = reg.view<const Transform, const AABB, const Renderable>(
        entt::exclude<StaticPropTag>);
    for (auto [e, tr, aabb, rr] : view.each()) {
        if (tr.layer != layer) continue;

        const vec3 d = wrap_delta3(camPos, tr.pos, period);
        const float distSq = dot(d, d);
        if (!std::isfinite(distSq)) continue;
        if (fogEnd > 0.0f) {
            const vec3& half = aabb.half;
            const float lim = fogEnd + std::fabs(half.x) + std::fabs(half.y) + std::fabs(half.z) + 0.1f;
            if (!(distSq <= lim * lim)) continue;
        }

        const vec3 c = camPos + d;
        const BodyParts* bp = pool_get(bodyPartsPool, e);
        const bool hasParts = bp != nullptr && bp->count != 0;
        if (e == seatOf && !hasParts) continue;
        if (out.dynamic_full()) {
            const std::uint32_t needed =
                hasParts ? static_cast<std::uint32_t>(std::min(bp->count, kMaxBodyParts))
                         : 1u;
            out.note_dynamic_overflow(needed);
            continue;
        }
        ++bodies;

        PropInstance inst{};
        inst.color = rr.color;
        const Appearance* ap = pool_get(appearancePool, e);

        if (hasParts) {
            const vec3 shift = c - tr.pos;
            const std::uint8_t partCount = std::min(bp->count, kMaxBodyParts);
            for (std::uint8_t i = 0; i < partCount; ++i) {
                const BodyPart& p = bp->part[i];
                if (e == seatOf && seatNode == i) continue;
                if (!vec3_finite(p.pos) || !vec3_finite(p.half) || !quat_valid(p.q)) continue;
                stamp_look(inst, p.held != 0 ? nullptr : ap, p.layer);
                inst.matId = p.held != 0 ? p.matId : 0;
                inst.color = p.held != 0 ? game::prop_material_color(p.matId) : rr.color;
                inst.origin = p.pos + shift;
                inst.rot = quat_normalize(p.q);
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

        if (!vec3_finite(aabb.half)) continue;
        inst.origin = c;
        inst.scale = aabb.half * 2.0f;
        bool isSphere = false;
        // Габарит тела без твердотела — по осям мира: поворот его коробке не положен
        if (rigidBodyPool != nullptr && rigidBodyPool->contains(e)) {
            inst.rot = quat_valid(tr.q) ? quat_normalize(tr.q)
                                        : quat{0.0f, 0.0f, 0.0f, 1.0f};
            isSphere = contactFormPool == nullptr || !contactFormPool->contains(e);
        }
        stamp_look(inst, ap, rr.layer);
        if (const game::PropMesh* pm = pool_get(propMeshPool, e)) {
            inst.matId = pm->matId;
            inst.flags = pm->flags;
        }
        const std::uint16_t mesh =
            rr.mesh != kMeshNone ? rr.mesh : (isSphere ? kMeshSphere : kMeshBox);
        out.add_dynamic(mesh, inst);
    }
    return bodies;
}

} // namespace giga::gpu
