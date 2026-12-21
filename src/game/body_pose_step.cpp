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

float weapon_recoil_impulse(ItemId item) {
    const RangedDef* def = ranged_for_item(item);
    if (def == nullptr) return 0.0f;
    const float pellets = static_cast<float>(def->pellets > 0u ? def->pellets : 1u);
    const float v = proj_speed_mps(def->projSpeedDmps);
    const float bulletKg =
        static_cast<float>(prop_def(static_cast<PropId>(def->projProp)).massG) * 0.001f;
    const float energy = 0.5f * bulletKg * v * v * kImpactHpPerJoule * pellets;
    const float velScale = 0.35f + 0.65f * std::fmin(v, 1000.0f) * 0.002f;
    const float massKg = std::fmax(0.5f, static_cast<float>(item_def(item).massG) * 0.001f);
    const float raw = std::sqrt(std::fmax(energy, 0.0f)) * velScale / std::pow(massKg, 0.45f);
    return std::isfinite(raw) ? std::fmin(raw * 0.16f, 1.8f) : 0.0f;
}

float recoil_envelope(float elapsedSec) {
    if (!(elapsedSec > 0.0f) || elapsedSec >= 0.22f) return 0.0f;
    const float u = elapsedSec / 0.024f;
    return u * std::exp(1.0f - u);
}

float flinch_envelope(float elapsedSec) {
    if (!(elapsedSec > 0.0f) || elapsedSec >= 0.20f) return 0.0f;
    const float u = elapsedSec / 0.032f;
    return u * std::exp(1.0f - u);
}

float hand_recoil_kick(const Registry& reg, Entity e, std::uint8_t socket, ItemId item,
                       std::uint64_t tick) {
    if (item == kInvalidItem || socket >= kMaxFormSockets) return 0.0f;
    const Acting* act = reg.try_get<const Acting>(e);
    if (act == nullptr) return 0.0f;
    const ActWindow& w = act_slot(*act, socket == 1u ? ActSlot::HandR : ActSlot::HandL);
    if (!act_busy(w, tick) || w.action != kActShoot) return 0.0f;
    const float elapsedSec = static_cast<float>(act_elapsed(w, tick)) * kSimDt;
    const float env = recoil_envelope(elapsedSec);
    if (!(env > 0.0f)) return 0.0f;
    return weapon_recoil_impulse(item) * env;
}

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
        const Aim* aim = reg.try_get<const Aim>(e);
        const bool aimFresh = aim != nullptr &&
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

float smoothstep_f(float a, float b, float x) {
    if (b <= a) return x >= b ? 1.0f : 0.0f;
    const float t = std::fmax(0.0f, std::fmin(1.0f, (x - a) / (b - a)));
    return t * t * (3.0f - 2.0f * t);
}

float bell_f(float center, float halfW, float x) {
    if (!(halfW > 0.0f)) return 0.0f;
    const float d = std::fabs(x - center) / halfW;
    if (d >= 1.0f) return 0.0f;
    const float t = 1.0f - d;
    return t * t * (3.0f - 2.0f * t);
}

void apply_reload_pose(FormId form, const PoseInput& in, JointAngles& angles) {
    std::uint8_t reloadSock = kFormNoSocket;
    for (std::uint8_t s = 0; s < kMaxFormSockets; ++s) {
        if (in.act.hand[s].active && in.act.hand[s].action == kActReload) {
            reloadSock = s;
            break;
        }
    }
    if (reloadSock == kFormNoSocket) return;

    const float u = std::fmax(
        0.0f, std::fmin(1.0f, static_cast<float>(in.act.hand[reloadSock].phaseE3) * 0.001f));
    const float enter = smoothstep_f(0.00f, 0.09f, u);
    const float exit = 1.0f - smoothstep_f(0.90f, 1.00f, u);
    const float env = enter * exit;
    if (!(env > 1e-4f)) return;

    bool otherBusy = false;
    for (std::size_t r = 0; r < kPersonSlots; ++r) {
        if (in.held[r] == kInvalidItem) continue;
        const std::uint8_t s = slot_seg(slot_of_row(r)).socket;
        if (s != kFormNoSocket && s != reloadSock) otherBusy = true;
    }
    for (std::uint8_t s = 0; s < kMaxFormSockets; ++s) {
        if (s != reloadSock && in.act.hand[s].active) otherBusy = true;
    }
    const bool useOffhand = !otherBusy;
    const float lp = in.act.lookPitch;
    const float lpClamped = std::fmax(-0.55f, std::fmin(0.65f, lp));

    const float stripDip = bell_f(0.11f, 0.06f, u);
    const float seatJolt = bell_f(0.64f, 0.06f, u);
    const float boltTug = bell_f(0.84f, 0.055f, u);

    const FormDef& fd = form_def(form);
    float reloadSide = 1.0f;
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        const FormSegDef& sd = kFormSegs[fd.first + i];
        if (sd.partRole == FormRole::Grasp && sd.socket == reloadSock) {
            reloadSide = sd.jy > 0.0f ? 1.0f : (sd.jy < 0.0f ? -1.0f : 1.0f);
            break;
        }
    }

    for (std::uint16_t i = 0; i < fd.count; ++i) {
        const FormSegDef& sd = kFormSegs[fd.first + i];
        if (sd.parent == kFormNoParent) continue;
        if (sd.partRole == FormRole::Grasp && sd.socket == reloadSock) {
            const float inward = -reloadSide;
            const float cantRaise =
                smoothstep_f(0.00f, 0.14f, u) * (1.0f - smoothstep_f(0.86f, 1.00f, u));
            const float sway = 0.025f * std::sin(u * 12.56637f) * cantRaise;
            const float wantPitch = -1.38f - lp - 0.14f * cantRaise + 0.055f * stripDip -
                                    0.11f * seatJolt + 0.085f * boltTug + sway;
            const float wantYaw =
                inward * (0.30f * cantRaise + 0.04f * seatJolt - 0.09f * boltTug);
            angles.pitch[i] = angles.pitch[i] + (wantPitch - angles.pitch[i]) * env;
            angles.yaw[i] = angles.yaw[i] + (wantYaw - angles.yaw[i]) * env;
        } else if (useOffhand && sd.partRole == FormRole::Grasp && sd.socket != kFormNoSocket &&
                   sd.socket != reloadSock) {
            const float side = sd.jy > 0.0f ? 1.0f : (sd.jy < 0.0f ? -1.0f : -reloadSide);
            const float inward = -side;
            float wantPitch = angles.pitch[i];
            float wantYaw = angles.yaw[i];
            if (u < 0.22f) {
                const float tReach = smoothstep_f(0.00f, 0.09f, u);
                const float tPull = smoothstep_f(0.10f, 0.22f, u);
                const float pMag = -1.36f - lpClamped;
                const float pDrop = -0.72f - 0.35f * lpClamped;
                const float yMag = inward * 0.44f;
                const float yDrop = inward * 0.16f;
                const float pMid = angles.pitch[i] + (pMag - angles.pitch[i]) * tReach;
                const float yMid = angles.yaw[i] + (yMag - angles.yaw[i]) * tReach;
                wantPitch = pMid + (pDrop - pMid) * tPull;
                wantYaw = yMid + (yDrop - yMid) * tPull;
            } else if (u < 0.55f) {
                const float tDown = smoothstep_f(0.22f, 0.35f, u);
                const float tUp = smoothstep_f(0.41f, 0.55f, u);
                const float pDrop = -0.72f - 0.35f * lpClamped;
                const float pPouch = -0.44f - 0.18f * lpClamped;
                const float pBring = -1.34f - lpClamped;
                const float yDrop = inward * 0.16f;
                const float yPouch = -inward * 0.14f;
                const float yBring = inward * 0.42f;
                const float p1 = pDrop + (pPouch - pDrop) * tDown;
                const float y1 = yDrop + (yPouch - yDrop) * tDown;
                wantPitch = p1 + (pBring - p1) * tUp;
                wantYaw = y1 + (yBring - y1) * tUp;
            } else if (u < 0.78f) {
                const float tSeat = smoothstep_f(0.55f, 0.64f, u);
                const float tShift = smoothstep_f(0.70f, 0.78f, u);
                const float pBring = -1.34f - lpClamped;
                const float pSeat = -1.52f - lpClamped;
                const float pBoltPrep = -1.44f - lpClamped;
                const float yBring = inward * 0.42f;
                const float ySeat = inward * 0.46f;
                const float yBoltPrep = inward * 0.34f;
                const float p1 = pBring + (pSeat - pBring) * tSeat;
                const float y1 = yBring + (ySeat - yBring) * tSeat;
                wantPitch = p1 + (pBoltPrep - p1) * tShift;
                wantYaw = y1 + (yBoltPrep - y1) * tShift;
            } else {
                const float tRack = smoothstep_f(0.78f, 0.85f, u);
                const float tRet = smoothstep_f(0.87f, 1.00f, u);
                const float pBoltPrep = -1.44f - lpClamped;
                const float pRack = -1.10f - lpClamped;
                const float yBoltPrep = inward * 0.34f;
                const float yRack = inward * 0.10f;
                const float p1 = pBoltPrep + (pRack - pBoltPrep) * tRack;
                const float y1 = yBoltPrep + (yRack - yBoltPrep) * tRack;
                wantPitch = p1 + (angles.pitch[i] - p1) * tRet;
                wantYaw = y1 + (angles.yaw[i] - y1) * tRet;
            }
            angles.pitch[i] = wantPitch;
            angles.yaw[i] = wantYaw;
        } else if (sd.partRole == FormRole::Rigid) {
            angles.pitch[i] = 0.05f * env;
            angles.yaw[i] = -reloadSide * 0.06f * env;
        } else if (sd.partRole == FormRole::Sense) {
            angles.pitch[i] = 0.07f * env;
        }
    }
}

void apply_reload_prop_frame(const PoseInput& in, FormId form, std::uint8_t socket, Frame& at) {
    if (socket >= kMaxFormSockets || !in.act.hand[socket].active ||
        in.act.hand[socket].action != kActReload)
        return;
    const float u = std::fmax(
        0.0f, std::fmin(1.0f, static_cast<float>(in.act.hand[socket].phaseE3) * 0.001f));
    const float cantEnv =
        smoothstep_f(0.00f, 0.14f, u) * (1.0f - smoothstep_f(0.86f, 1.00f, u));
    const float stripDip = bell_f(0.11f, 0.055f, u);
    const float seatJolt = bell_f(0.64f, 0.055f, u);
    const float boltTug = bell_f(0.84f, 0.050f, u);

    float side = 1.0f;
    const FormDef& fd = form_def(form);
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        const FormSegDef& sd = kFormSegs[fd.first + i];
        if (sd.partRole == FormRole::Grasp && sd.socket == socket) {
            side = sd.jy > 0.0f ? 1.0f : (sd.jy < 0.0f ? -1.0f : 1.0f);
            break;
        }
    }

    const float roll = side * (0.62f * cantEnv - 0.10f * seatJolt + 0.08f * boltTug);
    const float pitch = -0.14f * cantEnv - 0.07f * seatJolt + 0.08f * boltTug;
    const vec3 localShift{-0.028f * boltTug, 0.0f, 0.022f * seatJolt - 0.012f * stripDip};
    if (dot(localShift, localShift) > 1e-10f)
        at.pos = wrap_pos(at.pos + quat_rotate(at.q, localShift), kWorldExtent);
    const quat qRoll{std::sin(0.5f * roll), 0.0f, 0.0f, std::cos(0.5f * roll)};
    const quat qPitch{0.0f, std::sin(0.5f * pitch), 0.0f, std::cos(0.5f * pitch)};
    at.q = quat_normalize(quat_mul(at.q, quat_mul(qRoll, qPitch)));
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
    JointAngles angles{};
    if (drive != nullptr && drive->count == def.count) {
        angles = drive->at;
    } else {
        form_pose_targets(form, in.scale, in.gait, in.act, angles);
        apply_reload_pose(form, in, angles);
    }
    float handKick[kMaxFormSockets]{};
    for (std::size_t r = 0; r < kPersonSlots; ++r) {
        if (held[r] == kInvalidItem) continue;
        const std::uint8_t socket = slot_seg(slot_of_row(r)).socket;
        if (socket < kMaxFormSockets)
            handKick[socket] = hand_recoil_kick(reg, e, socket, held[r], tick);
    }
    float flinchPitch = 0.0f;
    if (const Offence* off = reg.try_get<const Offence>(e);
        off != nullptr && tick >= off->tick && tick - off->tick < 25u) {
        const float env = flinch_envelope(static_cast<float>(tick - off->tick) * kSimDt);
        if (env > 0.0f) {
            const vec3 away = wrap_delta3(off->from, tr.pos, kWorldExtent);
            const float sign = dot(away, in.frame.fwd) >= 0.0f ? -1.0f : 1.0f;
            flinchPitch = sign * 0.20f * env;
        }
    }
    for (std::uint16_t i = 0; i < def.count; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        if (sd.partRole == FormRole::Grasp && sd.socket < kMaxFormSockets &&
            handKick[sd.socket] > 0.0f) {
            angles.pitch[i] -= std::fmin(0.18f, 0.11f * handKick[sd.socket]);
        } else if (flinchPitch != 0.0f &&
                   (sd.partRole == FormRole::Rigid || sd.partRole == FormRole::Sense)) {
            angles.pitch[i] += sd.partRole == FormRole::Rigid ? flinchPitch : flinchPitch * 0.6f;
        }
    }
    const std::uint16_t n =
        form_drive_pose(form, in.scale, in.frame, tr.pos, in.gait, angles,
                        in.act.lookPitch, pose);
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
        const std::uint8_t socket = slot_seg(slot).socket;
        apply_reload_prop_frame(in, form, socket, at);
        const float kick = socket < kMaxFormSockets ? handKick[socket] : 0.0f;
        if (kick > 0.0f) {
            const float backM = std::fmin(0.055f, 0.038f * kick);
            const float halfPitch = -0.5f * std::fmin(0.22f, 0.14f * kick);
            at.pos = wrap_pos(at.pos + quat_rotate(at.q, vec3{-backM, 0.0f, 0.0f}), kWorldExtent);
            at.q = quat_normalize(
                quat_mul(at.q, quat{0.0f, std::sin(halfPitch), 0.0f, std::cos(halfPitch)}));
        }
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
        apply_reload_pose(form, in, target);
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
            vec3 at{d.at.pitch[i], d.at.yaw[i], 0.0f};
            vec3 rate{d.rate.pitch[i], d.rate.yaw[i], 0.0f};
            motor_reach(at, rate, vec3{target.pitch[i], target.yaw[i], 0.0f}, accel, vMax, dt);
            d.at.pitch[i] = at.x;
            d.at.yaw[i] = at.y;
            d.rate.pitch[i] = rate.x;
            d.rate.yaw[i] = rate.y;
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
