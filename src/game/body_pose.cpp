#include "game/body_pose.h"

#include <cmath>
#include <iterator>

#include "core/table_guard.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/action_table.h"
#include "game/body_const.h"
#include "game/body_look.h"
#include "game/body_mesh_table.h"
#include "game/look.h"
#include "game/prop_system.h"
#include "game/verb_table.h"
#include "sim/anchor.h"
#include "sim/rigid.h"
#include "world/types.h"

namespace giga::game {

namespace {

inline constexpr float kPosePi = 3.14159265f;
inline constexpr float kPoseTwoPi = 6.28318530f;

vec3 axis_unit(int axis, float sign) {
    vec3 v{0.0f, 0.0f, 0.0f};
    if (axis == 0) v.x = sign;
    else if (axis == 1) v.y = sign;
    else v.z = sign;
    return v;
}

float axis_of(vec3 v, int axis) {
    return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
}

static_assert(std::size(kVerbPose) == kVerbCount,
              "kVerbPose: число поз глаголов разъехалось с data/verbs.csv — перегенерируй pose_table.h");

inline constexpr PoseDef kEmptyPose{};

struct PoseAngles {
    float torsoPitch = 0.0f;
    float headPitch = 0.0f;
    float armPitchL = 0.0f;
    float armYawL = 0.0f;
    float armPitchR = 0.0f;
    float armYawR = 0.0f;
    float legPitch = 0.0f;
    float lookPitch = 0.0f;
    bool posedL = false;
    bool posedR = false;
};

struct DefSample {
    float torso = 0.0f;
    float head = 0.0f;
    float arm = 0.0f;
    float inward = 0.0f;
    float leg = 0.0f;
};

DefSample eval_def_at(const PoseDef& def, std::uint16_t phaseE3) {
    DefSample s;
    const std::uint16_t clamped = phaseE3 > 1000u ? 1000u : phaseE3;
    const float u = static_cast<float>(clamped) * 0.001f;
    float wave = 1.0f;
    float osc = 0.0f;
    if (def.motion == PoseMotion::Cycle)
        osc = std::sin(kPoseTwoPi * def.cycleFreq * u);
    else if (def.motion == PoseMotion::Strike)
        wave = 0.65f * std::sin(kPosePi * u) - 0.30f * std::sin(kPoseTwoPi * u);
    s.torso = def.torsoPitch * wave + 0.20f * def.cycleAmp * osc;
    s.head = def.headPitch * wave;
    s.arm = def.armPitch * wave + def.cycleAmp * osc;
    s.inward = def.armInward;
    s.leg = def.legPitch * wave;
    return s;
}

float aim_pitch(float sample, const PoseDef& def, float lookPitch) {
    return sample - (def.aim != 0 ? lookPitch : 0.0f);
}

struct ArmAngles {
    float pitch[2]{};
    float yaw[2]{};
    bool posed[2]{};
};

float arm_side(int arm) { return arm == 0 ? -1.0f : 1.0f; }

void put_arm(ArmAngles& a, int arm, const PoseDef& def, const DefSample& s, float lookPitch) {
    a.pitch[arm] = aim_pitch(s.arm, def, lookPitch);
    a.yaw[arm] = arm_side(arm) * s.inward;
    a.posed[arm] = true;
}

PoseAngles eval_acting_angles(const ActingPoseState& act) {
    PoseAngles out;
    out.lookPitch = act.lookPitch;
    const PoseDef* carry[2] = {act.carryL, act.carryR};
    const SlotPoseInput* hand[2] = {&act.handL, &act.handR};
    ArmAngles arms;
    for (int arm = 0; arm < 2; ++arm)
        if (carry[arm] != nullptr) put_arm(arms, arm, *carry[arm], eval_def_at(*carry[arm], 0u), act.lookPitch);
    if (act.body.active) {
        const PoseDef& def = action_pose_def(act.body.action);
        const DefSample s = eval_def_at(def, act.body.phaseE3);
        out.torsoPitch = s.torso;
        out.headPitch = s.head;
        out.legPitch = s.leg;
        put_arm(arms, 1, def, s, act.lookPitch);
        if (def.bothArms != 0) {
            put_arm(arms, 0, def, s, act.lookPitch);
        } else {
            arms.pitch[0] = -0.25f * s.arm;
            arms.posed[0] = true;
        }
    }
    for (int arm = 0; arm < 2; ++arm) {
        if (!hand[arm]->active) continue;
        const PoseDef& def = action_pose_def(hand[arm]->action);
        const DefSample s = eval_def_at(def, hand[arm]->phaseE3);
        put_arm(arms, arm, def, s, act.lookPitch);
        if (!act.body.active) {
            out.torsoPitch += 0.5f * s.torso;
            out.headPitch += 0.5f * s.head;
        }
    }
    out.armPitchL = arms.pitch[0];
    out.armYawL = arms.yaw[0];
    out.armPitchR = arms.pitch[1];
    out.armYawR = arms.yaw[1];
    out.posedL = arms.posed[0];
    out.posedR = arms.posed[1];
    return out;
}

float finite_or_zero(float v) { return std::isfinite(v) ? v : 0.0f; }

float gait_swing(FormId form, const GaitState& g) {
    return finite_or_zero(g.amp) * gait_swing_max(form) *
           std::sin(kPoseTwoPi * finite_or_zero(g.phase));
}

float seg_side(const FormSegDef& sd) {
    return sd.jy > 0.0f ? 1.0f : (sd.jy < 0.0f ? -1.0f : 0.0f);
}

void joint_targets(FormId form, const GaitState& g, const PoseAngles& pa, bool hasArmL,
                   bool hasArmR, JointAngles& out) {
    const FormDef& def = form_def(form);
    const float swing = gait_swing(form, g);
    const float standBlend = std::fmax(0.0f, 1.0f - clamp01(finite_or_zero(g.amp)));
    for (std::uint16_t i = 0; i < def.count; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        float pitch = 0.0f;
        float yaw = 0.0f;
        switch (sd.parent == kFormNoParent ? FormRole::Root : sd.partRole) {
            case FormRole::Torso:
                pitch = pa.torsoPitch;
                break;
            case FormRole::Head:
                pitch = pa.headPitch;
                break;
            case FormRole::Leg:
                pitch = pa.legPitch * standBlend;
                break;
            case FormRole::Arm: {
                const bool armL = sd.socket == 0u;
                const bool armR = sd.socket == 1u;
                if (armL && hasArmL) {
                    pitch = pa.armPitchL;
                    yaw = pa.armYawL;
                } else if (armR && hasArmR) {
                    pitch = pa.armPitchR;
                    yaw = pa.armYawR;
                } else if (armL || armR) {
                    pitch = -seg_side(sd) * swing;
                } else {
                    pitch = pa.armPitchR;
                    yaw = pa.armYawR;
                }
                break;
            }
            case FormRole::Root:
            case FormRole::Chain:
            case FormRole::Count:
                break;
        }
        out.pitch[i] = pitch;
        out.yaw[i] = yaw;
    }
}

std::uint16_t assemble_form_pose(FormId form, BodyScale s, const BodyFrame& f, vec3 rootPos,
                                 const GaitState& g, const JointAngles& ja, float lookPitch,
                                 PartPose* out) {
    const FormDef& def = form_def(form);
    const quat qBody = body_frame_quat(f);
    const float swing = gait_swing(form, g);
    for (std::uint16_t i = 0; i < def.count; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        PartPose& p = out[i];
        if (sd.prim == FormPrim::Sphere) {
            const float r = sd.sx * s.H;
            p.half = vec3{r, r, r};
        } else {
            p.half = vec3{sd.sx * s.W, sd.sy * s.W, sd.sz * s.H};
        }
        if (sd.parent == kFormNoParent) {
            p.q = qBody;
            p.pos = rootPos + f.fwd * (sd.ox * s.W) + f.left * (sd.oy * s.W) +
                    f.up * (sd.oz * s.H);
            continue;
        }
        const float pitch = ja.pitch[i] + (sd.partRole == FormRole::Leg ? seg_side(sd) * swing : 0.0f);
        const float yaw = ja.yaw[i];
        quat local{0.0f, std::sin(0.5f * pitch), 0.0f, std::cos(0.5f * pitch)};
        if (yaw != 0.0f) {
            const quat qYaw{0.0f, 0.0f, std::sin(0.5f * yaw),
                            std::cos(0.5f * yaw)};
            local = quat_mul(qYaw, local);
        }
        const PartPose& par = out[sd.parent];
        const PartJoint pj = form_part_joint(form, s, i);
        p.q = quat_normalize(quat_mul(par.q, local));
        // Голова смотрит по взгляду тела: наклон корпуса двигает шею, но не уводит взгляд
        if (sd.partRole == FormRole::Head) {
            const float nod = 0.5f * (ja.pitch[i] - lookPitch);
            p.q = quat_normalize(quat_mul(qBody, quat{0.0f, std::sin(nod), 0.0f, std::cos(nod)}));
        }
        const vec3 joint = par.pos + quat_rotate(par.q, pj.inParent);
        p.pos = joint - quat_rotate(p.q, pj.inPart);
    }
    return def.count;
}

} // namespace

BodyFrame body_frame(const GravityFrame& g, vec3 look) {
    BodyFrame f;
    f.up = axis_unit(g.axis, static_cast<float>(g.upSign));
    // Проекция взгляда на плоскость ходьбы: вертикальная доля взгляда (игрок
    // смотрит под ноги) не наклоняет тело.
    const vec3 flat = look - f.up * dot(look, f.up);
    const float len = length(flat);
    f.fwd = len > 1e-3f ? flat * (1.0f / len) : axis_unit(g.tanA, 1.0f);
    f.left = cross(f.up, f.fwd);
    return f;
}

quat body_frame_quat(const BodyFrame& f) {
    return quat_from_basis(f.fwd, f.left, f.up);
}

BodyScale body_scale(const GravityFrame& g, vec3 bodyHalf) {
    BodyScale s;
    s.H = 2.0f * axis_of(bodyHalf, g.axis);
    s.W = 2.0f * std::fmax(axis_of(bodyHalf, g.tanA),
                           axis_of(bodyHalf, g.tanB));
    return s;
}

std::uint16_t form_rest_pose(FormId form, BodyScale s, const BodyFrame& f,
                             vec3 rootPos, PartPose* out) {
    const FormDef& def = form_def(form);
    const quat q = body_frame_quat(f);
    for (std::uint16_t i = 0; i < def.count; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        PartPose& p = out[i];
        p.pos = rootPos + f.fwd * (sd.ox * s.W) + f.left * (sd.oy * s.W) +
                f.up * (sd.oz * s.H);
        p.q = q;
        if (sd.prim == FormPrim::Sphere) {
            const float r = sd.sx * s.H;
            p.half = vec3{r, r, r};
        } else {
            p.half = vec3{sd.sx * s.W, sd.sy * s.W, sd.sz * s.H};
        }
    }
    return def.count;
}

// Ядро таблицу форм не видит: договор ёмкости держится здесь, где видны оба числа
static_assert(kMaxFormSegs + kMaxFormSockets <= kMaxBodyParts,
              "форма с вещами в гнёздах длиннее ёмкости BodyParts — подними "
              "kMaxBodyParts в ecs/components.h");

PartJoint form_part_joint(FormId form, BodyScale s, std::uint16_t seg) {
    const FormDef& def = form_def(form);
    PartJoint out;
    if (seg >= def.count) return out;
    const FormSegDef& sd = kFormSegs[def.first + seg];
    if (sd.parent == kFormNoParent) return out;
    const FormSegDef& pd = kFormSegs[def.first + sd.parent];
    out.inPart = vec3{(sd.jx - sd.ox) * s.W, (sd.jy - sd.oy) * s.W,
                      (sd.jz - sd.oz) * s.H};
    out.inParent = vec3{(sd.jx - pd.ox) * s.W, (sd.jy - pd.oy) * s.W,
                        (sd.jz - pd.oz) * s.H};
    return out;
}

float gait_swing_max(FormId form) {
    const FormDef& def = form_def(form);
    for (std::uint16_t i = 0; i < def.count; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        if (sd.partRole != FormRole::Leg) continue;
        // Длина ноги — от сустава до подошвы: полный габарит части вдоль
        // роста (сустав стоит на её верхней грани — закон силуэта таблицы).
        const float leg = 2.0f * sd.sz;
        const float half = 0.5f * kStepStrideOfHeight;
        if (leg <= half) return 0.0f;
        return std::asin(half / leg);
    }
    return 0.0f;
}

const PoseDef* carry_pose_def(PoseId p) {
    return p < PoseId::Count ? &kPoseTable[static_cast<std::size_t>(p)] : nullptr;
}

const PoseDef& verb_pose_def(VerbId v) {
    return v < kVerbCount ? kPoseTable[static_cast<std::size_t>(kVerbPose[v])] : kEmptyPose;
}

const PoseDef& action_pose_def(ActionId id) {
    return id < kActionCount ? kPoseTable[static_cast<std::size_t>(kActionPose[id])] : kEmptyPose;
}

void form_pose_targets(FormId form, const GaitState& g, const ActingPoseState& act,
                       JointAngles& out) {
    const PoseAngles pa = eval_acting_angles(act);
    joint_targets(form, g, pa, pa.posedL, pa.posedR, out);
}

std::uint16_t form_drive_pose(FormId form, BodyScale s, const BodyFrame& f, vec3 rootPos,
                              const GaitState& g, const JointAngles& at, float lookPitch,
                              PartPose* out) {
    return assemble_form_pose(form, s, f, rootPos, g, at, lookPitch, out);
}

std::uint16_t form_action_pose(FormId form, BodyScale s, const BodyFrame& f,
                               vec3 rootPos, const GaitState& g,
                               const ActingPoseState& act, PartPose* out) {
    JointAngles target;
    form_pose_targets(form, g, act, target);
    return assemble_form_pose(form, s, f, rootPos, g, target, act.lookPitch, out);
}

std::uint32_t attachment_reaper_step(Registry& reg) {
    static thread_local std::vector<Entity> doomed;
    doomed.clear();
    auto links = reg.view<JointLink>();
    for (auto le : links) {
        const JointLink& jl = links.get<JointLink>(le);
        const bool aDead = jl.a != entt::null && !reg.valid(jl.a);
        const bool bDead = jl.b != entt::null && !reg.valid(jl.b);
        const bool empty = jl.a == entt::null && jl.b == entt::null;
        if (aDead || bDead || empty) doomed.push_back(le);
    }
    for (Entity le : doomed) link_detach(reg, le);
    const std::uint32_t linksReaped =
        static_cast<std::uint32_t>(doomed.size());
    doomed.clear();
    auto segs = reg.view<BodySegment>();
    for (auto se : segs) {
        const Entity root = segs.get<BodySegment>(se).root;
        if (root == entt::null || !reg.valid(root)) doomed.push_back(se);
    }
    for (Entity se : doomed) {
        if (reg.valid(se)) reg.destroy(se);
    }
    return linksReaped + static_cast<std::uint32_t>(doomed.size());
}

std::uint32_t spawn_form_segments(Registry& reg, Entity root, FormId form,
                                  vec3 bodyHalf, float totalKg,
                                  float restitution, float friction,
                                  const GravityFrame& gf, vec3 look) {
    if (!reg.valid(root) || !reg.all_of<Transform>(root)) return 0;
    const FormDef& def = form_def(form);
    if (def.count == 0) return 0;
    reg.remove<BodyParts>(root);

    const Transform& rootTr = reg.get<Transform>(root);
    const vec3 basePos = rootTr.pos;
    const LayerId layer = rootTr.layer;
    const vec3 vel0 = reg.all_of<Velocity>(root)
                          ? reg.get<Velocity>(root).v
                          : vec3{0.0f, 0.0f, 0.0f};
    const vec3 tint = reg.all_of<Renderable>(root)
                          ? reg.get<Renderable>(root).color
                          : vec3{0.5f, 0.5f, 0.5f};
    std::uint16_t silFirst = kMeshNone;
    if (const Appearance* ap = reg.try_get<const Appearance>(root);
        ap != nullptr && ap->silhouette < kSilhouetteCount &&
        kSilhouettes[ap->silhouette].planForm == form &&
        kSilhouettes[ap->silhouette].segCount == def.count)
        silFirst = kSilhouettes[ap->silhouette].firstMesh;
    const Appearance bodyLook = silFirst != kMeshNone
                                    ? reg.get<const Appearance>(root)
                                    : Appearance{};
    auto seg_mesh = [&](std::uint16_t i) {
        return silFirst != kMeshNone ? body_part_mesh(bodyLook, i) : kMeshNone;
    };
    auto seg_layer = [&](std::uint16_t i) {
        return silFirst != kMeshNone ? body_part_layer(bodyLook, i)
                                     : static_cast<std::uint16_t>(0);
    };
    if (Renderable* rr = reg.try_get<Renderable>(root)) {
        rr->mesh = seg_mesh(0);
        rr->layer = seg_layer(0);
    }

    PartPose pose[kMaxFormSegs];
    const BodyScale scale = body_scale(gf, bodyHalf);
    form_rest_pose(form, scale, body_frame(gf, look), basePos, pose);
    auto attach = [&](Entity e, const FormSegDef& sd, const PartPose& pp,
                      float kg) {
        reg.emplace_or_replace<AABB>(e, AABB{pp.half});
        if (sd.prim == FormPrim::Sphere)
            rigid_attach_sphere(reg, e, pp.half.x, kg, restitution, friction);
        else
            rigid_attach_box(reg, e, pp.half, kg, restitution, friction);
        reg.get<Transform>(e).q = pp.q;
    };

    // Сегмент 0 — САМ корень: на нём лут, интеракция и сейв-идентичность.
    // Корень остаётся на месте живого тела (поза кладёт его в rootPos).
    Entity made[kMaxFormSegs];
    attach(root, kFormSegs[def.first], pose[0],
           totalKg * kFormSegs[def.first].massFrac);
    made[0] = root;

    std::uint32_t n = 0;
    for (std::uint16_t i = 1; i < def.count; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        Entity seg = reg.create();
        reg.emplace<Transform>(seg, Transform{pose[i].pos, layer, pose[i].q});
        reg.emplace<Velocity>(seg, Velocity{vel0});
        reg.emplace<Renderable>(seg, Renderable{tint, seg_mesh(i), seg_layer(i)});
        // Вид корня — каждой части: сборщик тел берёт из него зерно, фракцию
        // и возраст палитры (рендер связи сегмента с корнем не видит).
        if (silFirst != kMeshNone) reg.emplace<Appearance>(seg, bodyLook);
        reg.emplace<DynamicBodyTag>(seg);
        reg.emplace<BodySegment>(seg, BodySegment{root});
        attach(seg, sd, pose[i], totalKg * sd.massFrac);
        made[i] = seg;
        ++n;

        const Entity parent =
            (sd.parent == kFormNoParent) ? root : made[sd.parent];
        const PartJoint pj = form_part_joint(form, scale, i);
        Entity link = reg.create();
        JointLink jl;
        jl.a = seg;
        jl.b = parent;
        jl.anchorA = pj.inPart;
        jl.anchorB = pj.inParent;
        jl.restLen = 0.0f;
        jl.rope = sd.rope != 0;
        reg.emplace<JointLink>(link, jl);
        reg.emplace<BodySegment>(link, BodySegment{root});
        ++n;
    }
    // Узел стал телом: что на нём висело, держится теперь за это тело
    for (auto [held, a] : reg.view<Anchor>().each())
        if (a.to == root && a.node != 0u && a.node < def.count) {
            a.to = made[a.node];
            a.node = 0;
        }
    return n;
}

BodyFrame carrier_frame(const Registry& reg, Entity carrier,
                        const GravityFrame& gf) {
    const Look* lk = reg.try_get<const Look>(carrier);
    return body_frame(gf, lk ? lk->dir : vec3{0.0f, 0.0f, 0.0f});
}

// Перёд вещи — от сустава к гнезду, верх — перёд сегмента: поднятая рука держит ствол мушкой вверх
static quat socket_basis(vec3 toJoint) {
    const float len = length(toJoint);
    if (len <= 1e-6f) return quat{};
    const vec3 fwd = toJoint * (-1.0f / len);
    vec3 up = vec3{1.0f, 0.0f, 0.0f} - fwd * fwd.x;
    if (dot(up, up) < 1e-6f) up = vec3{0.0f, 0.0f, 1.0f} - fwd * fwd.z;
    up = normalize(up);
    return quat_from_basis(fwd, cross(up, fwd), up);
}

Frame form_socket_frame(FormId form, BodyScale s, std::uint16_t seg) {
    const vec3 toJoint = form_part_joint(form, s, seg).inPart;
    return Frame{toJoint * -1.0f, socket_basis(toJoint)};
}

bool body_slot_frame(const Registry& reg, Entity e, const GravityFrame& gf, EquipSlot slot,
                     Frame& out) {
    if (!equip_slot_valid(slot)) return false;
    const FormSegDef& want = slot_seg(slot);
    const BodyPlan* plan = reg.try_get<const BodyPlan>(e);
    const BodyParts* parts = reg.try_get<const BodyParts>(e);
    const AABB* box = reg.try_get<const AABB>(e);
    if (plan == nullptr || parts == nullptr || box == nullptr) return false;
    const FormDef& def = form_def(plan->form);
    const BodyScale scale = body_scale(gf, box->half);
    const std::uint16_t n = def.count < parts->count ? def.count : parts->count;
    for (std::uint16_t i = 0; i < n; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        if (sd.partRole != want.partRole || sd.socket != want.socket) continue;
        const BodyPart& p = parts->part[i];
        out = frame_mul(Frame{p.pos, p.q}, form_socket_frame(plan->form, scale, i));
        out.pos = wrap_pos(out.pos, kWorldExtent);
        return true;
    }
    return false;
}

std::uint8_t body_hand_node(const Registry& reg, Entity e, int hand) {
    const BodyPlan* plan = reg.try_get<const BodyPlan>(e);
    if (plan == nullptr || !reg.all_of<AABB>(e)) return 0;
    const FormDef& def = form_def(plan->form);
    for (std::uint16_t i = 0; i < def.count; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        if (sd.partRole == FormRole::Arm && sd.socket == static_cast<std::uint8_t>(hand))
            return static_cast<std::uint8_t>(i);
    }
    return 0;
}

std::uint8_t body_sense_node(const Registry& reg, Entity e) {
    const BodyPlan* plan = reg.try_get<const BodyPlan>(e);
    return plan != nullptr ? form_role_seg(plan->form, FormRole::Head) : std::uint8_t{0};
}

// Вылет тела от центра в сторону dir: ноша касается гнезда поверхностью, а не центром
static float body_reach(const Registry& reg, Entity e, vec3 dir) {
    const RigidBody& rb = reg.get<const RigidBody>(e);
    const ContactForm* cf = reg.try_get<const ContactForm>(e);
    if (cf == nullptr || cf->count == 0) return rb.radius;
    const quat q = reg.get<const Transform>(e).q;
    float reach = 0.0f;
    for (int i = 0; i < cf->count; ++i)
        reach = std::fmax(reach, dot(quat_rotate(q, cf->off[i]), dir) + cf->r[i]);
    return reach;
}

Entity carry_nearest_body(Registry& reg, Entity carrier, const GravityFrame& gf,
                          float reachM, std::uint8_t freeHands, float forceN) {
    if ((freeHands & 0x3u) == 0) return entt::null; // обе руки заняты
    if (!reg.valid(carrier) || !reg.all_of<Transform>(carrier))
        return entt::null;
    const Transform& ctr = reg.get<Transform>(carrier);
    const float reachSq = reachM * reachM;

    Entity best = entt::null;
    float bestD2 = reachSq;
    auto view = reg.view<RigidBody, Transform>();
    for (auto e : view) {
        if (e == carrier) continue;
        if (reg.all_of<Anchor>(e)) continue; // уже в чьих-то руках
        // Сегмент чужого тела не берётся сам — берётся его КОРЕНЬ, иначе
        // игрок таскал бы труп за голову, а таз оставался на полу.
        if (reg.all_of<BodySegment>(e)) continue;
        const Transform& tr = view.get<Transform>(e);
        if (tr.layer != ctr.layer) continue;
        const float d2 = wrap_dist2(ctr.pos, tr.pos, kWorldExtent);
        if (d2 < bestD2) {
            bestD2 = d2;
            best = e;
        }
    }
    if (best == entt::null) return entt::null;

    const int hand = (freeHands & 0x1u) != 0 ? 0 : 1; // младшая свободная рука
    const std::uint8_t node = body_hand_node(reg, carrier, hand);
    const BodyFrame bf = carrier_frame(reg, carrier, gf);
    const quat bestQ = reg.get<Transform>(best).q;
    Frame local;
    if (node == 0u) {
        const quat fq = body_frame_quat(bf);
        const float carrierR = reg.all_of<AABB>(carrier)
                                   ? 0.5f * body_scale(gf, reg.get<AABB>(carrier).half).W
                                   : 0.4f;
        local.pos = vec3{carrierR + reg.get<RigidBody>(best).radius + 0.1f, 0.0f, 0.2f};
        local.q = quat_normalize(quat_mul(quat_conj(fq), bestQ));
    } else {
        const FormId form = reg.get<const BodyPlan>(carrier).form;
        const BodyScale scale = body_scale(gf, reg.get<const AABB>(carrier).half);
        ActingPoseState hold;
        (hand == 0 ? hold.carryL : hold.carryR) = &verb_pose_def(kVerbHaul);
        PartPose pose[kMaxFormSegs];
        form_action_pose(form, scale, bf, ctr.pos, GaitState{}, hold, pose);
        const Frame socket = form_socket_frame(form, scale, node);
        const Frame grip = frame_mul(Frame{pose[node].pos, pose[node].q}, socket);
        const vec3 toHand = quat_rotate(grip.q, vec3{-1.0f, 0.0f, 0.0f});
        local = frame_mul(socket, Frame{vec3{body_reach(reg, best, toHand), 0.0f, 0.0f},
                                        quat_normalize(quat_mul(quat_conj(grip.q), bestQ))});
    }
    anchor_attach(reg, best, carrier, node, local, forceN);
    return best;
}

std::uint32_t drop_carried(Registry& reg, Entity carrier, const vec3& forward,
                           float throwSpeed, int hand) {
    static thread_local std::vector<Entity> dropped;
    dropped.clear();
    const std::uint8_t node = hand >= 0 ? body_hand_node(reg, carrier, hand) : 0u;
    auto view = reg.view<const Anchor, RigidBody>();
    for (auto e : view) {
        const Anchor& a = view.get<const Anchor>(e);
        if (a.to != carrier) continue;
        if (hand >= 0 && a.node != node) continue;
        dropped.push_back(e);
    }
    const vec3 fwd = normalize(forward);
    for (Entity e : dropped) {
        anchor_release(reg, e);
        // Скорость носителя уже в теле (кинематический follow её зеркалит) —
        // бросок добавляется поверх, поэтому на бегу летит дальше.
        if (auto* vel = reg.try_get<Velocity>(e)) vel->v += fwd * throwSpeed;
        RigidBody& rb = view.get<RigidBody>(e);
        rb.asleep = false;
        rb.sleepTicks = 0;
    }
    return static_cast<std::uint32_t>(dropped.size());
}

void destroy_body_segments(Registry& reg, const std::vector<Entity>& roots) {
    if (roots.empty()) return;
    static thread_local std::vector<Entity> doomed;
    doomed.clear();
    auto view = reg.view<BodySegment>();
    for (auto e : view) {
        const Entity root = view.get<BodySegment>(e).root;
        for (Entity r : roots) {
            if (r == root) {
                doomed.push_back(e);
                break;
            }
        }
    }
    for (Entity e : doomed) reg.destroy(e);
}

} // namespace giga::game
