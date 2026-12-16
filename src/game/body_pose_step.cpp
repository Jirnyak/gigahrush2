#include "game/body_pose_step.h"

#include <cmath>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/action_table.h"
#include "game/body_const.h"
#include "game/body_look.h"
#include "game/body_mesh_table.h"
#include "game/combat.h"
#include "game/encumbrance.h"
#include "game/equip.h"
#include "game/item_table.h"
#include "game/look.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/prop_table.h"
#include "game/verb_table.h"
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

namespace {

struct PoseInput {
    BodyScale scale;
    BodyFrame frame;
    GaitState gait;
    ActingPoseState act;
    ItemId held[kPersonSlots];
};

void pose_input(const Registry& reg, const NpcPool& pool, const GravityFrame& gf, Entity e,
                FormId form, const vec3& half, std::uint64_t tick, PoseInput& in) {
    const Look* lk = reg.try_get<const Look>(e);
    const BodyScale scale = body_scale(gf, half);
    in.scale = scale;
    GaitState& gs = in.gait;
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
    ActingPoseState& aps = in.act;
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
        static_assert(kMaxFormSockets <= 2, "окно руки на гнездо хвата: гнездо 0 — ЛКМ, гнездо 1 — ПКМ");
        for (std::uint8_t s = 0; s < kMaxFormSockets; ++s)
            aps.hand[s] = read_slot(s == 1u ? ActSlot::HandR : ActSlot::HandL);
        aps.body = read_slot(ActSlot::Body);
    }
    in.frame = body_frame(gf, lk ? lk->dir : vec3{0.0f, 0.0f, 0.0f});
    if (lk != nullptr && dot(lk->dir, lk->dir) > 1e-8f)
        aps.lookPitch = std::asin(
            std::fmax(-1.0f, std::fmin(1.0f, dot(normalize(lk->dir), in.frame.up))));
    ItemId* held = in.held;
    for (std::size_t r = 0; r < kPersonSlots; ++r) held[r] = kInvalidItem;
    const NpcRef* nr = reg.try_get<const NpcRef>(e);
    const Equipped* eq = reg.try_get<const Equipped>(e);
    if (nr != nullptr && eq != nullptr && npc_ref_current(pool, *nr) &&
        !reg.all_of<Dead>(e)) {
        const Inventory& inv = pool.inventory(nr->id);
        for (std::size_t r = 0; r < kPersonSlots; ++r) {
            const EquipSlot slot = slot_of_row(r);
            const std::uint8_t socket = slot_seg(slot).socket;
            if (socket == kFormNoSocket) continue;
            held[r] = equipped_item(inv, *eq, slot);
            if (held[r] == kInvalidItem) continue;
            if (socket < kMaxFormSockets) aps.hold[socket] = &carry_pose_def(item_carry(held[r]));
        }
    }
    if (const AnchorLoad* load = reg.try_get<const AnchorLoad>(e);
        load != nullptr && load->nodes != 0u) {
        const FormDef& fd = form_def(form);
        for (std::uint16_t i = 1; i < fd.count; ++i) {
            const std::uint8_t socket = kFormSegs[fd.first + i].socket;
            if (socket == kFormNoSocket || (load->nodes & (1u << i)) == 0u) continue;
            if (socket < kMaxFormSockets) aps.hold[socket] = &verb_pose_def(kVerbHaul);
        }
    }
}

void pose_body(Registry& reg, const NpcPool& pool, const GravityFrame& gf, Entity e,
               const Transform& tr, FormId form, const vec3& half, std::uint64_t tick,
               BodyPoseTick& out) {
    PoseInput in;
    pose_input(reg, pool, gf, e, form, half, tick, in);
    const ItemId* held = in.held;
    PartPose pose[kMaxFormSegs];
    const PoseDrive* drive = reg.try_get<const PoseDrive>(e);
    const std::uint16_t n =
        drive != nullptr && drive->count == form_def(form).count
            ? form_drive_pose(form, in.scale, in.frame, tr.pos, in.gait, drive->at,
                              in.act.lookPitch, pose)
            : form_action_pose(form, in.scale, in.frame, tr.pos, in.gait, in.act, pose);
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
    for (std::size_t r = 0; r < kPersonSlots; ++r) {
        if (held[r] == kInvalidItem || !prop_valid(item_def(held[r]).prop)) continue;
        if (bp.count >= kMaxBodyParts) break;
        Frame at;
        if (!body_slot_frame(reg, e, gf, slot_of_row(r), at)) continue;
        const PropDef& d = prop_def(item_def(held[r]).prop);
        BodyPart& p = bp.part[bp.count++];
        p.pos = tr.pos + wrap_delta3(tr.pos, at.pos, kWorldExtent) +
                quat_rotate(at.q, prop_grip_centre(d));
        p.q = at.q;
        p.half = prop_half(d);
        p.mesh = prop_mesh(d);
        p.layer = prop_layer(d);
        p.matId = d.matId;
        ++out.things;
    }
}


bool drive_still(const PoseDrive& d, const JointAngles& target) {
    for (std::uint8_t i = 0; i < d.count; ++i)
        if (d.at.pitch[i] != target.pitch[i] || d.at.yaw[i] != target.yaw[i] ||
            d.rate.pitch[i] != 0.0f || d.rate.yaw[i] != 0.0f)
            return false;
    return true;
}

}

PoseDriveTick pose_drive_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                              LayerId layer, std::uint64_t tick, float dt) {
    PoseDriveTick out;
    if (!stack.valid(layer) || !(dt > 0.0f)) return out;
    const GravityFrame gf = steer_frame_of(&stack.layer(layer).gravity());
    (void)reg.storage<PoseDrive>();
    auto view = reg.view<const BodyPlan, const Transform, const AABB>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer || reg.all_of<Corpse>(e)) continue;
        const FormId form = view.get<const BodyPlan>(e).form;
        const FormDef& def = form_def(form);
        PoseInput in;
        pose_input(reg, pool, gf, e, form, view.get<const AABB>(e).half, tick, in);
        JointAngles target;
        form_pose_targets(form, in.scale, in.gait, in.act, target);
        PoseDrive& d = reg.get_or_emplace<PoseDrive>(e);
        if (d.count != def.count) {
            d.at = target;
            d.rate = JointAngles{};
            d.count = static_cast<std::uint8_t>(def.count);
            continue;
        }
        if (drive_still(d, target)) continue;
        ++out.driven;
        const float force = body_carry_force(reg, e, tick);
        const Mass* mass = reg.try_get<const Mass>(e);
        const float bodyKg = mass != nullptr ? mass->kg : Mass{}.kg;
        float socketKg[kMaxFormSockets]{};
        for (std::size_t r = 0; r < kPersonSlots; ++r) {
            if (in.held[r] == kInvalidItem) continue;
            const std::uint8_t socket = slot_seg(slot_of_row(r)).socket;
            if (socket < kMaxFormSockets)
                socketKg[socket] += 0.001f * static_cast<float>(item_def(in.held[r]).massG);
        }
        for (std::uint16_t i = 0; i < def.count; ++i) {
            const FormSegDef& sd = kFormSegs[def.first + i];
            const float lever = 2.0f * length(form_part_joint(form, in.scale, i).inPart);
            const float held = sd.socket < kMaxFormSockets ? socketKg[sd.socket] : 0.0f;
            const float inertiaOverLever = lever * (bodyKg * sd.massFrac / 3.0f + held);
            if (!(force > 0.0f) || !(inertiaOverLever > 0.0f)) {
                d.at.pitch[i] = target.pitch[i];
                d.at.yaw[i] = target.yaw[i];
                d.rate.pitch[i] = 0.0f;
                d.rate.yaw[i] = 0.0f;
                continue;
            }
            const float accel = force / inertiaOverLever;
            const float vMax = kMotorSpeedMps / lever;
            motor_follow(target.pitch[i], accel, vMax, dt, d.at.pitch[i], d.rate.pitch[i]);
            motor_follow(target.yaw[i], accel, vMax, dt, d.at.yaw[i], d.rate.yaw[i]);
        }
    }
    return out;
}

BodyPoseTick body_parts_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                             LayerId layer, std::uint64_t tick) {
    BodyPoseTick out;
    if (!stack.valid(layer)) return out;
    const GravityFrame gf = steer_frame_of(&stack.layer(layer).gravity());
    // Хранилище существует до обхода: первое тело рождает BodyParts внутри цикла.
    (void)reg.storage<BodyParts>();
    auto view = reg.view<const BodyPlan, const Transform, const AABB>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer || reg.all_of<Corpse>(e)) continue;
        pose_body(reg, pool, gf, e, tr, view.get<const BodyPlan>(e).form,
                  view.get<const AABB>(e).half, tick, out);
    }
    return out;
}

BodyPoseTick body_carriers_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                                LayerId layer, std::uint64_t tick) {
    BodyPoseTick out;
    if (!stack.valid(layer)) return out;
    const GravityFrame gf = steer_frame_of(&stack.layer(layer).gravity());
    (void)reg.storage<BodyParts>();
    auto view = reg.view<const AnchorLoad, const BodyPlan, const Transform, const AABB>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer || view.get<const AnchorLoad>(e).nodes == 0u ||
            reg.all_of<Corpse>(e))
            continue;
        pose_body(reg, pool, gf, e, tr, view.get<const BodyPlan>(e).form,
                  view.get<const AABB>(e).half, tick, out);
    }
    return out;
}

}
