#include "render/body_instances.h"

#include <algorithm>
#include <cmath>

#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/body_pose.h"
#include "game/condition_body.h"
#include "game/damage.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/prop_system.h"
#include "render/body_anim_fx.h"
#include "render/prop_pass.h"
#include "sim/camera.h"
#include "world/gravity.h"
#include "world/types.h"
#include "world/world.h"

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

vec3 resolve_up(const GravityField* gf, const vec3& at) {
    if (gf != nullptr) {
        const vec3 g = gf->at(at);
        const float gLen = length(g);
        if (std::isfinite(gLen) && gLen > 1e-6f) return g * (-1.0f / gLen);
    }
    return vec3{0.0f, 0.0f, 1.0f};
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
    const auto* mobRefPool      = reg.storage<game::MobRef>();
    const auto* npcRefPool      = reg.storage<game::NpcRef>();
    const auto* bodyPlanPool    = reg.storage<game::BodyPlan>();
    const auto* velPool         = reg.storage<Velocity>();
    const auto* gaitPool        = reg.storage<game::Gait>();
    const auto* actingPool      = reg.storage<game::Acting>();
    const auto* offencePool     = reg.storage<game::Offence>();
    const auto* deadPool        = reg.storage<game::Dead>();
    const auto* corpsePool      = reg.storage<game::Corpse>();
    const auto* gravPool        = reg.storage<GravityAffected>();

    const game::BodyView* bv = game::body_view_of(reg);
    const bool hasSimTick = bv != nullptr && bv->tick != nullptr;
    const std::uint64_t simTick = hasSimTick ? *bv->tick : 0u;
    const float animTime = hasSimTick ? static_cast<float>(simTick) * kSimDt : 0.0f;
    const game::NpcPool* npcPool = bv != nullptr ? bv->pool : nullptr;
    const GravityField* gravity =
        (bv != nullptr && bv->stack != nullptr && bv->stack->valid(layer))
            ? &bv->stack->layer(layer).gravity()
            : nullptr;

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

        BodyAnimPose animPose{};
        game::FormId bodyForm = game::FormId::Humanoid;
        const bool inAnimRange = distSq < kAnimLodMidDistSq && e != seatOf;
        if (inAnimRange && vec3_finite(aabb.half)) {
            const bool stopped =
                (deadPool != nullptr && deadPool->contains(e)) ||
                (corpsePool != nullptr && corpsePool->contains(e)) ||
                (rigidBodyPool != nullptr && rigidBodyPool->contains(e));
            if (!stopped) {
                const game::MobRef* mr = pool_get(mobRefPool, e);
                const game::NpcRef* nr = mr == nullptr ? pool_get(npcRefPool, e) : nullptr;
                bool actorAlive = false;
                float hpRatio = 1.0f;
                const game::MobDef* mobDef = nullptr;
                if (mr != nullptr && mr->hp > 0) {
                    actorAlive = true;
                    hpRatio = mr->maxHp > 0
                                  ? static_cast<float>(mr->hp) / static_cast<float>(mr->maxHp)
                                  : 1.0f;
                    mobDef = &game::mob_def(static_cast<game::MobKind>(mr->kind));
                } else if (nr != nullptr) {
                    if (npcPool != nullptr) {
                        if (game::npc_ref_current(*npcPool, *nr) && npcPool->alive(nr->id)) {
                            const std::int16_t curHp = npcPool->hp(nr->id);
                            const std::int16_t maxHp = npcPool->max_hp(nr->id);
                            if (curHp > 0) {
                                actorAlive = true;
                                hpRatio = maxHp > 0
                                              ? static_cast<float>(curHp) / static_cast<float>(maxHp)
                                              : 1.0f;
                            }
                        }
                    } else {
                        actorAlive = true;
                    }
                }
                if (actorAlive) {
                    if (const game::BodyPlan* plan = pool_get(bodyPlanPool, e))
                        bodyForm = plan->form;
                    const Velocity* vel = pool_get(velPool, e);
                    const game::Gait* gait = pool_get(gaitPool, e);
                    const GravityAffected* ga = pool_get(gravPool, e);
                    const quat rootQ = hasParts && quat_valid(bp->part[0].q)
                                           ? quat_normalize(bp->part[0].q)
                                           : (quat_valid(tr.q) ? quat_normalize(tr.q) : quat{});
                    BodyAnimInput in{};
                    in.entitySeed = static_cast<std::uint32_t>(entt::to_integral(e));
                    in.distSq = distSq;
                    in.animTime = animTime;
                    in.simTick = simTick;
                    in.hasSimTick = hasSimTick;
                    in.grounded = ga == nullptr || ga->grounded;
                    in.isMob = mr != nullptr;
                    in.faction = ap != nullptr ? ap->faction : 0u;
                    in.form = bodyForm;
                    in.mobDef = mobDef;
                    in.hpRatio = hpRatio;
                    in.worldPos = tr.pos;
                    in.halfExtents = aabb.half;
                    in.vel = vel != nullptr ? vel->v : vec3{0.0f, 0.0f, 0.0f};
                    in.up = resolve_up(gravity, tr.pos);
                    in.rootQuat = rootQ;
                    in.gaitMetres = gait != nullptr ? gait->metres : 0.0f;
                    in.acting = pool_get(actingPool, e);
                    in.offence = pool_get(offencePool, e);
                    in.period = period;
                    animPose = compute_body_anim(in);
                }
            }
        }

        if (hasParts) {
            const vec3 shift = c - tr.pos;
            const std::uint8_t partCount = std::min(bp->count, kMaxBodyParts);
            if (animPose.active) {
                AnimPartOut animParts[kMaxBodyParts]{};
                eval_body_anim_parts(animPose, bodyForm, bp->part, partCount, shift, animParts);
                for (std::uint8_t i = 0; i < partCount; ++i) {
                    if (e == seatOf && seatNode == i) continue;
                    if (!animParts[i].valid) continue;
                    const BodyPart& p = bp->part[i];
                    stamp_look(inst, p.matId != 0 ? nullptr : ap, p.layer);
                    inst.matId = p.matId;
                    inst.color = p.matId != 0 ? game::prop_material_color(p.matId) : rr.color;
                    inst.origin = animParts[i].origin;
                    inst.rot = animParts[i].rot;
                    inst.scale = animParts[i].scale;
                    if (!out.add_dynamic(p.mesh, inst)) {
                        const std::uint32_t rem =
                            static_cast<std::uint32_t>(partCount - i - 1u);
                        out.note_dynamic_overflow(rem);
                        break;
                    }
                }
            } else {
                for (std::uint8_t i = 0; i < partCount; ++i) {
                    const BodyPart& p = bp->part[i];
                    if (e == seatOf && seatNode == i) continue;
                    if (!vec3_finite(p.pos) || !vec3_finite(p.half) || !quat_valid(p.q)) continue;
                    stamp_look(inst, p.matId != 0 ? nullptr : ap, p.layer);
                    inst.matId = p.matId;
                    inst.color = p.matId != 0 ? game::prop_material_color(p.matId) : rr.color;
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
        } else if (animPose.active) {
            const quat qBase = quat_valid(tr.q) ? quat_normalize(tr.q)
                                                : quat{0.0f, 0.0f, 0.0f, 1.0f};
            inst.rot = quat_normalize(quat_mul(animPose.rootDelta, qBase));
            inst.scale.x *= animPose.scalePulse.x;
            inst.scale.y *= animPose.scalePulse.y;
            inst.scale.z *= animPose.scalePulse.z;
            inst.origin = c + animPose.bodyShift;
            if (animPose.mode != AnimMoveMode::Floater) {
                const float baseExt = anim_obb_half_extent_along(qBase, aabb.half, animPose.up);
                const float postExt =
                    anim_obb_half_extent_along(inst.rot, inst.scale * 0.5f, animPose.up);
                const float botDelta = dot(animPose.bodyShift, animPose.up) - postExt + baseExt;
                if (botDelta < 0.0f) inst.origin = inst.origin - animPose.up * botDelta;
            }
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
