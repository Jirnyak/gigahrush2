#include "game/body_pose_step.h"

#include <cmath>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/action_table.h"
#include "game/body_const.h"
#include "game/body_look.h"
#include "game/body_mesh_table.h"
#include "game/combat.h"
#include "game/equip.h"
#include "game/item_table.h"
#include "game/look.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/prop_table.h"
#include "world/gravity.h"
#include "world/types.h"

namespace giga::game {

std::uint32_t gait_step(Registry& reg, const LevelStack& stack, LayerId layer,
                        float dt) {
    std::uint32_t walked = 0;
    if (!stack.valid(layer) || dt <= 0.0f) return walked;
    const GravityFrame gf = steer_frame_of(&stack.layer(layer).gravity());
    (void)reg.storage<Gait>();
    auto view = reg.view<const BodyPlan, const Transform, const Velocity,
                         const GravityAffected>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        if (!view.get<const GravityAffected>(e).grounded) continue;
        if (reg.all_of<Corpse>(e)) continue;
        const vec3& v = view.get<const Velocity>(e).v;
        const vec3 t = steer_tangent(gf, v.x, v.y, v.z);
        const float speed = length(t);
        if (speed <= 0.0f) continue;
        reg.get_or_emplace<Gait>(e).metres += speed * dt;
        ++walked;
    }
    return walked;
}

BodyPoseTick body_parts_step(Registry& reg, const LevelStack& stack,
                             LayerId layer, std::uint64_t tick) {
    BodyPoseTick out;
    if (!stack.valid(layer)) return out;
    const GravityFrame gf = steer_frame_of(&stack.layer(layer).gravity());
    // Хранилище существует до обхода: первое тело рождает BodyParts внутри цикла.
    (void)reg.storage<BodyParts>();
    auto view = reg.view<const BodyPlan, const Transform, const AABB>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.all_of<Corpse>(e)) continue;
        const Look* lk = reg.try_get<const Look>(e);
        PartPose pose[kMaxFormSegs];
        const FormId form = view.get<const BodyPlan>(e).form;
        const BodyScale scale = body_scale(gf, view.get<const AABB>(e).half);
        GaitState gs;
        if (const Gait* gt = reg.try_get<const Gait>(e)) {
            const float stride = kStepStrideOfHeight * scale.H;
            if (stride > 0.0f) {
                const float cycles = gt->metres / (2.0f * stride);
                gs.phase = cycles - std::floor(cycles);
            }
        }
        const GravityAffected* ga = reg.try_get<const GravityAffected>(e);
        const Velocity* vel = reg.try_get<const Velocity>(e);
        if (ga && ga->grounded && vel) {
            const float sp =
                length(steer_tangent(gf, vel->v.x, vel->v.y, vel->v.z));
            gs.amp = sp >= kWalkSpeedMps ? 1.0f : sp / kWalkSpeedMps;
        }
        ActingPoseState aps;
        if (const Acting* act = reg.try_get<const Acting>(e)) {
            auto read_slot = [&](ActSlot s) -> SlotPoseInput {
                SlotPoseInput in;
                const ActWindow& w = act_slot(*act, s);
                if (tick >= w.startTick && act_busy(w, tick) &&
                    w.action < kActionCount) {
                    in.active = true;
                    in.action = w.action;
                    in.phaseE3 = acting_phase_e3(*act, s, tick);
                }
                return in;
            };
            aps.handL = read_slot(ActSlot::HandL);
            aps.handR = read_slot(ActSlot::HandR);
            aps.body = read_slot(ActSlot::Body);
        }
        const std::uint16_t n = form_action_pose(
            form, scale, body_frame(gf, lk ? lk->dir : vec3{0.0f, 0.0f, 0.0f}),
            tr.pos, gs, aps, pose);
        BodyParts& bp = reg.get_or_emplace<BodyParts>(e);
        const FormDef& def = form_def(form);
        std::uint16_t silFirst = kMeshNone;
        const Appearance* ap = reg.try_get<const Appearance>(e);
        if (ap != nullptr && ap->silhouette < kSilhouetteCount &&
            kSilhouettes[ap->silhouette].planForm == form &&
            kSilhouettes[ap->silhouette].segCount == n)
            silFirst = kSilhouettes[ap->silhouette].firstMesh;
        bp.count = static_cast<std::uint8_t>(n);
        for (std::uint16_t i = 0; i < n; ++i) {
            BodyPart& p = bp.part[i];
            p.pos = pose[i].pos;
            p.q = pose[i].q;
            p.half = pose[i].half;
            p.mesh = silFirst != kMeshNone
                         ? body_part_mesh(*ap, i)
                         : (kFormSegs[def.first + i].prim == FormPrim::Sphere
                                ? kMeshSphere
                                : kMeshBox);
            p.layer = silFirst != kMeshNone ? body_part_layer(*ap, i) : 0;
            p.matId = 0;
        }
        ++out.posed;
        out.parts += n;
    }
    return out;
}

std::uint32_t body_things_step(Registry& reg, const NpcPool& pool,
                               const LevelStack& stack, LayerId layer) {
    std::uint32_t drawn = 0;
    if (!stack.valid(layer)) return drawn;
    const GravityFrame gf = steer_frame_of(&stack.layer(layer).gravity());
    auto view = reg.view<BodyParts, const Transform, const NpcRef, const Equipped>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.any_of<Corpse, Dead>(e)) continue;
        const NpcRef& nr = view.get<const NpcRef>(e);
        if (!npc_ref_current(pool, nr)) continue;
        const Inventory& inv = pool.inventory(nr.id);
        const Equipped& eq = view.get<const Equipped>(e);
        BodyParts& bp = view.get<BodyParts>(e);
        for (std::size_t r = 0; r < kPersonSlots; ++r) {
            const EquipSlot slot = slot_of_row(r);
            if (slot_seg(slot).socket == kFormNoSocket) continue;
            const ItemId it = equipped_item(inv, eq, slot);
            if (it == kInvalidItem || !prop_valid(item_def(it).prop)) continue;
            if (bp.count >= kMaxBodyParts) break;
            SlotFrame at;
            if (!body_slot_frame(reg, e, gf, slot, at)) continue;
            const PropDef& d = prop_def(item_def(it).prop);
            BodyPart& p = bp.part[bp.count++];
            p.pos = tr.pos + wrap_delta3(tr.pos, at.pos, kWorldExtent) +
                    quat_rotate(at.q, prop_grip_centre(d));
            p.q = at.q;
            p.half = prop_half(d);
            p.mesh = prop_mesh(d);
            p.layer = prop_layer(d);
            p.matId = d.matId;
            ++drawn;
        }
    }
    return drawn;
}

}
