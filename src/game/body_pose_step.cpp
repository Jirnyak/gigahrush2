#include "game/body_pose_step.h"

#include <algorithm>
#include <cmath>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/action_table.h"
#include "game/body_const.h"
#include "game/body_look.h"
#include "game/body_mesh_table.h"
#include "game/damage.h"
#include "game/encumbrance.h"
#include "game/equip.h"
#include "game/item_table.h"
#include "game/look.h"
#include "game/npc_pool.h"
#include "game/npc_ref.h"
#include "game/prop_table.h"
#include "game/verb_table.h"
#include "sim/joint.h"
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
        if (reg.all_of<Corpse>(e)) continue;
        if (Gait* g = reg.try_get<Gait>(e)) g->mps = 0.0f;
        if (!view.get<const GravityAffected>(e).grounded) continue;
        const vec3& v = view.get<const Velocity>(e).v;
        const vec3 t = steer_tangent(gf, v.x, v.y, v.z);
        const float speed = length(t);
        if (speed <= 0.0f) continue;
        Gait& g = reg.get_or_emplace<Gait>(e);
        g.metres += speed * dt;
        g.mps = speed;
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
        const Motor* m = reg.try_get<const Motor>(e);
        const float stride =
            kStepStrideOfHeight * (m != nullptr && m->stroke > 0.0f ? m->stroke : scale.H);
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
        const Aim* aim = reg.try_get<const Aim>(e);
        const bool aimFresh = aim != nullptr && aim->ready &&
                              static_cast<std::uint32_t>(tick) - aim->tick < kAimFreshTicks;
        const Inventory& inv = pool.inventory(nr->id);
        for (std::size_t r = 0; r < kPersonSlots; ++r) {
            const EquipSlot slot = slot_of_row(r);
            const std::uint8_t socket = slot_seg(slot).socket;
            if (socket == kFormNoSocket) continue;
            held[r] = equipped_item(inv, *eq, slot);
            if (held[r] == kInvalidItem) continue;
            if (socket < kMaxFormSockets) {
                const bool reloading = aps.hand[socket].active &&
                                       aps.hand[socket].action == kActReload;
                if (aimFresh && !reloading && hand_verb(held[r]) == HandVerb::Shoot)
                    aps.hold[socket] = &action_pose_def(kActShoot);
                else
                    aps.hold[socket] = &carry_pose_def(item_carry(held[r]));
            }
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
    const FormDef& def = form_def(form);
    const PoseDrive* drive = reg.try_get<const PoseDrive>(e);
    FormWish wish;
    const bool driven = drive != nullptr && drive->count == def.count;
    if (!driven) form_pose_targets(form, in.scale, in.gait, in.act, wish);
    const std::uint16_t n = form_drive_pose(form, in.scale, in.frame, tr.pos,
                                            driven ? drive->q : wish.q, pose);
    BodyParts& bp = reg.get_or_emplace<BodyParts>(e);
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
        p.matId = kFormSegs[def.first + i].matId;
        p.held = 0;
    }
    ++out.posed;
    out.parts += n;
    for (std::size_t r = 0; r < kPersonSlots; ++r) {
        if (held[r] == kInvalidItem || !prop_valid(item_def(held[r]).prop)) continue;
        if (bp.count >= kMaxBodyParts) break;
        const EquipSlot slot = slot_of_row(r);
        Frame at;
        if (!body_slot_frame(reg, e, gf, slot, at)) continue;
        const PropDef& d = prop_def(item_def(held[r]).prop);
        BodyPart& p = bp.part[bp.count++];
        p.pos = tr.pos + wrap_delta3(tr.pos, at.pos, kWorldExtent) +
                quat_rotate(at.q, prop_grip_centre(d));
        p.q = quat_normalize(at.q);
        p.half = prop_half(d);
        p.mesh = prop_mesh(d);
        p.layer = prop_layer(d);
        p.matId = d.matId;
        p.held = 1;
        ++out.things;
    }
}


// Ближе микрорадиана — уже в цели: точного равенства ошибка округления не даёт, и тело считалось бы вечно идущим
constexpr float kThere = 1e-6f;

bool joint_there(const quat& q, const vec3& w, const quat& to) {
    const quat d{q.x - to.x, q.y - to.y, q.z - to.z, q.w - to.w};
    return quat_dot(d, d) < kThere * kThere && dot(w, w) == 0.0f;
}

// Взгляд и мах ведут часть мимо мотора; что ушло за край, в тот же миг добирает родитель — и так вверх по цепи
void lead_joints(PoseDrive& d, const FormDef& def, const float* lead) {
    float led[kMaxFormSegs];
    for (std::uint16_t i = 0; i < def.count; ++i) {
        const float turn = lead[i] - d.lead[i];
        d.lead[i] = lead[i];
        led[i] = std::fabs(turn);
        if (turn != 0.0f) d.q[i] = quat_normalize(quat_mul(d.q[i], quat_about(vec3{0.0f, 1.0f, 0.0f}, turn)));
    }
    for (std::uint16_t i = def.count; i-- > 0;) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        if (led[i] == 0.0f || sd.parent == kFormNoParent ||
            kFormSegs[def.first + sd.parent].parent == kFormNoParent)
            continue;
        const JointTurn t = joint_turn(d.q[i], joint_mid(d.q[sd.parent], sd.rest), sd.bend);
        const float over = std::fmin(-t.left, led[i]);
        if (!(over > 0.0f)) continue;
        d.q[sd.parent] = quat_normalize(quat_mul(quat_about(t.axis, over), d.q[sd.parent]));
        led[sd.parent] += over;
    }
}

void drive_joint(PoseDrive& d, std::uint16_t i, const FormSegDef& sd, const quat& wish, float moment,
                 float vMax, float h) {
    const quat mid = joint_mid(d.q[sd.parent], sd.rest);
    const quat to = joint_to_edge(wish, mid, sd.bend, sd.edge);
    quat& q = d.q[i];
    vec3& w = d.w[i];
    const float accel = moment * d.invInertia[i];
    if (!(accel > 0.0f) || joint_there(q, w, to)) {
        q = to;
        w = vec3{0.0f, 0.0f, 0.0f};
        return;
    }
    const vec3 gap = joint_gap(q, to, mid);
    motor_push(w, motor_want(gap, h, accel, vMax), accel, h);
    const vec3 miss = gap - w * h;
    quat next = dot(miss, miss) < kThere * kThere ? to : quat_integrate(q, w, h);
    if (!joint_inside(next, mid, sd.edge)) {
        const JointTurn t = joint_turn(q, mid, sd.bend);
        const float iiP = d.invInertia[sd.parent];
        // Родитель свой ход этого тика уже сделал, и остаток до края его учёл
        const float stop = joint_stop(t, w, d.invInertia[i] + iiP, 0.0f, h);
        w += t.axis * (-stop * d.invInertia[i]);
        d.w[sd.parent] += t.axis * (stop * iiP);
        next = joint_to_edge(quat_integrate(q, w, h), mid, sd.bend, sd.edge);
    }
    q = next;
}

}

void pose_drive_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                     LayerId layer, std::uint64_t tick, float dt) {
    if (!stack.valid(layer) || !(dt > 0.0f)) return;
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
        FormWish wish;
        form_pose_targets(form, in.scale, in.gait, in.act, wish);
        PoseDrive& d = reg.get_or_emplace<PoseDrive>(e);
        if (d.count != def.count) {
            d = PoseDrive{};
            std::copy_n(wish.q, def.count, d.q);
            std::copy_n(wish.lead, def.count, d.lead);
            d.count = static_cast<std::uint8_t>(def.count);
        }
        bool still = true;
        for (std::uint16_t i = 0; i < def.count && still; ++i)
            still = d.lead[i] == wish.lead[i] && joint_there(d.q[i], d.w[i], wish.q[i]);
        const float force = still ? 0.0f : body_carry_force(reg, e, tick);
        if (!still) lead_joints(d, def, wish.lead);
        d.wide = in.scale.W;
        d.tall = in.scale.H;
        const Mass* mass = reg.try_get<const Mass>(e);
        const float bodyKg = mass != nullptr ? mass->kg - mass->load : Mass{}.kg;
        float socketKg[kMaxFormSockets]{};
        for (std::size_t r = 0; r < kPersonSlots; ++r) {
            if (in.held[r] == kInvalidItem) continue;
            const std::uint8_t socket = slot_seg(slot_of_row(r)).socket;
            if (socket < kMaxFormSockets)
                socketKg[socket] += 0.001f * static_cast<float>(item_def(in.held[r]).massG);
        }
        for (std::uint16_t i = 0; i < def.count; ++i) {
            const FormSegDef& sd = kFormSegs[def.first + i];
            if (sd.parent == kFormNoParent) continue;
            const PartJoint pj = form_part_joint(form, in.scale, i);
            const float lever = 2.0f * length(pj.inPart);
            const float held = sd.socket < kMaxFormSockets ? socketKg[sd.socket] : 0.0f;
            const float inertia = bodyKg * sd.massFrac * pj.spin + held * lever * lever;
            d.pivot[i] = pj.inPart;
            d.invInertia[i] = inertia > 0.0f ? 1.0f / inertia : 0.0f;
            if (still) continue;
            const float vMax = lever > 0.0f ? kMotorSpeedMps / lever : 0.0f;
            drive_joint(d, i, sd, wish.q[i], force * lever, vMax, dt);
        }
    }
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
