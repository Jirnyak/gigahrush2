#include "game/body_pose.h"

#include <cmath>
#include <iterator>

#include "core/table_guard.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/action_table.h"
#include "game/appearance.h"
#include "game/body_const.h"
#include "game/body_look.h"
#include "game/body_mesh_table.h"
#include "game/look.h"
#include "game/prop_system.h"
#include "game/verb_table.h"
#include "sim/anchor.h"
#include "sim/joint.h"
#include "sim/rigid.h"
#include "world/material_props.h"
#include "world/types.h"

namespace giga::game {

namespace {

inline constexpr float kPosePi = 3.14159265f;
inline constexpr float kPoseTwoPi = 6.28318530f;

vec3 axis_unit(int axis, float sign) {
    vec3 v{0.0f, 0.0f, 0.0f};
    vec_axis(v, axis) = sign;
    return v;
}

static_assert(std::size(kVerbPose) == kVerbCount,
              "kVerbPose: число поз глаголов разъехалось с data/verbs.csv — перегенерируй pose_table.h");

inline constexpr PoseDef kEmptyPose{};

static_assert(kMaxFormSegs <= 32 && kMaxFormSockets <= 32, "сегменты и гнёзда формы — биты маски uint32");

struct PoseWave {
    float wave = 1.0f;
    float osc = 0.0f;
};

PoseWave wave_at(const PoseDef& def, std::uint16_t phaseE3) {
    PoseWave w;
    const std::uint16_t clamped = phaseE3 > 1000u ? 1000u : phaseE3;
    const float u = static_cast<float>(clamped) * 0.001f;
    if (def.motion == PoseMotion::Cycle)
        w.osc = std::sin(kPoseTwoPi * def.cycleFreq * u);
    else if (def.motion == PoseMotion::Strike)
        w.wave = 0.65f * std::sin(kPosePi * u) - 0.30f * std::sin(kPoseTwoPi * u);
    return w;
}

float finite_or_zero(float v) { return std::isfinite(v) ? v : 0.0f; }

float gait_swing_max(FormId form) {
    const FormDef& def = form_def(form);
    for (std::uint16_t i = 0; i < def.count; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        if (sd.partRole != FormRole::Support) continue;
        // Длина ноги — от сустава до подошвы: полный габарит части вдоль
        // роста (сустав стоит на её верхней грани — закон силуэта таблицы).
        const float leg = 2.0f * sd.sz;
        const float half = 0.5f * kStepStrideOfHeight;
        if (leg <= half) return 0.0f;
        return std::asin(half / leg);
    }
    return 0.0f;
}

float gait_swing(FormId form, const GaitState& g) {
    return finite_or_zero(g.amp) * gait_swing_max(form) *
           std::sin(kPoseTwoPi * finite_or_zero(g.phase));
}

float gait_swing_rate(FormId form, BodyScale s, const Gait& g) {
    const float cycle = 2.0f * kStepStrideOfHeight * s.H;
    if (!(cycle > 0.0f)) return 0.0f;
    const float amp = std::fmin(1.0f, g.mps / kWalkSpeedMps);
    return amp * gait_swing_max(form) * std::cos(kPoseTwoPi * (g.metres / cycle)) * kPoseTwoPi * g.mps / cycle;
}

float seg_side(const FormSegDef& sd) {
    return sd.jy > 0.0f ? 1.0f : (sd.jy < 0.0f ? -1.0f : 0.0f);
}

std::uint8_t form_sockets(const FormDef& def) {
    std::uint8_t n = 0;
    for (std::uint16_t i = 0; i < def.count; ++i) {
        const std::uint8_t s = kFormSegs[def.first + i].socket;
        if (s != kFormNoSocket && s >= n) n = static_cast<std::uint8_t>(s + 1u);
    }
    return n < kMaxFormSockets ? n : static_cast<std::uint8_t>(kMaxFormSockets);
}

struct JointAngles {
    float pitch[kMaxFormSegs]{};
    float yaw[kMaxFormSegs]{};
};

quat pitch_turn(float a) { return {0.0f, std::sin(0.5f * a), 0.0f, std::cos(0.5f * a)}; }

quat angles_turn(float pitch, float yaw) {
    if (pitch == 0.0f && yaw == 0.0f) return quat{};
    return yaw != 0.0f ? quat_mul(quat_about_z(yaw), pitch_turn(pitch)) : pitch_turn(pitch);
}

inline constexpr std::uint8_t kNoAim = 0xFFu;

bool seg_matches(const FormSegDef& sd, FormRole driver, std::uint8_t socket,
                 std::uint8_t sockets, std::uint8_t holder) {
    if (sd.partRole != driver) return false;
    if (socket == kPoseEverySocket) return true;
    return sd.socket != kFormNoSocket && sockets != 0u &&
           sd.socket == static_cast<std::uint8_t>((holder + socket) % sockets);
}

std::uint8_t aim_target(const FormDef& fd, const PoseSeg& ps, std::uint8_t sockets,
                        std::uint8_t holder, std::uint16_t self) {
    for (std::uint16_t i = 0; i < fd.count; ++i)
        if (i != self && seg_matches(kFormSegs[fd.first + i], ps.aim, ps.aimSocket, sockets, holder))
            return static_cast<std::uint8_t>(i);
    return kNoAim;
}

std::uint32_t lay_pose(const FormDef& fd, std::uint8_t sockets, const PoseDef& def,
                       std::uint16_t phaseE3, std::uint8_t holder, std::uint32_t reach,
                       float lookPitch, JointAngles& out, std::uint8_t* aim, std::uint32_t& posed) {
    const PoseWave w = wave_at(def, phaseE3);
    std::uint32_t laid = 0;
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        const FormSegDef& sd = kFormSegs[fd.first + i];
        if (sd.parent == kFormNoParent) continue;
        for (std::uint8_t k = 0; k < def.segCount && k < kPoseMaxSegs; ++k) {
            const PoseSeg& ps = def.seg[k];
            if (ps.driver != sd.partRole) continue;
            if (sd.socket != kFormNoSocket) {
                if (sd.socket >= sockets || (reach & (1u << sd.socket)) == 0u) continue;
                if (ps.socket != kPoseEverySocket &&
                    sd.socket != static_cast<std::uint8_t>((holder + ps.socket) % sockets))
                    continue;
                laid |= 1u << sd.socket;
            }
            const float side = seg_side(sd);
            out.pitch[i] = ps.pitch * w.wave + ps.swing * w.osc - ps.look * lookPitch;
            out.yaw[i] = (side != 0.0f ? -side : 1.0f) * ps.yaw;
            aim[i] = ps.aim == FormRole::Count ? kNoAim : aim_target(fd, ps, sockets, holder, i);
            posed |= 1u << i;
        }
    }
    return laid;
}

vec3 part_half(const FormSegDef& sd, BodyScale s) {
    if (sd.prim == FormPrim::Sphere) return vec3{sd.sx * s.H, sd.sx * s.H, sd.sx * s.H};
    return vec3{sd.sx * s.W, sd.sy * s.W, sd.sz * s.H};
}

void lay_wish(const FormDef& fd, const quat* at, FormWish& out) {
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        const FormSegDef& sd = kFormSegs[fd.first + i];
        if (sd.parent == kFormNoParent) continue;
        // Взгляд задан телу: наклон корпуса двигает шею, но не уводит взгляд
        out.q[i] = sd.partRole == FormRole::Sense ? at[i] : quat_mul(out.q[sd.parent], at[i]);
        if (out.lead[i] != 0.0f) out.q[i] = quat_mul(out.q[i], pitch_turn(out.lead[i]));
    }
}

quat seg_mid(const FormSegDef& sd, const quat* q) { return joint_mid(q[sd.parent], sd.rest); }

// Чего сустав не добрал у края, добирает сустав родителя: снизу цепи вверх, потом край — сверху вниз
void keep_edges(const FormDef& fd, quat* q) {
    bool over = false;
    for (std::uint16_t i = fd.count; i-- > 0;) {
        const FormSegDef& sd = kFormSegs[fd.first + i];
        if (sd.parent == kFormNoParent) continue;
        const quat mid = seg_mid(sd, q);
        if (joint_inside(q[i], mid, sd.edge)) continue;
        over = true;
        if (kFormSegs[fd.first + sd.parent].parent == kFormNoParent) continue;
        const JointTurn t = joint_turn(q[i], mid, sd.bend);
        q[sd.parent] = quat_normalize(quat_mul(quat_about(t.axis, -t.left), q[sd.parent]));
    }
    if (!over) return;
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        const FormSegDef& sd = kFormSegs[fd.first + i];
        if (sd.parent != kFormNoParent) q[i] = joint_to_edge(q[i], seg_mid(sd, q), sd.bend, sd.edge);
    }
}

void aim_seg(FormId form, BodyScale s, const PartPose* pose, std::uint16_t i, std::uint8_t t,
             quat& out) {
    const FormSegDef& sd = kFormSegs[form_def(form).first + i];
    const PartPose& par = pose[sd.parent];
    const PartJoint pj = form_part_joint(form, s, i);
    const vec3 target = pose[t].pos - quat_rotate(pose[t].q, form_part_joint(form, s, t).inPart);
    const vec3 to = target - (par.pos + quat_rotate(par.q, pj.inParent));
    const float len = length(to);
    const float arm = length(pj.inPart);
    if (!(len > 1e-4f) || !(arm > 1e-4f)) return;
    const vec3 d = quat_rotate(quat_conj(par.q), to * (1.0f / len));
    const vec3 a = pj.inPart * (-1.0f / arm);
    const float r = std::sqrt(a.x * a.x + a.z * a.z);
    if (!(r > 1e-4f)) return;
    // Ветвь +acos — «вперёд»: вторая даёт ту же ось через рыскание на π, и мотор выворачивал бы руку назад
    const float pitch = std::remainder(
        std::acos(std::fmax(-1.0f, std::fmin(1.0f, d.z / r))) - std::atan2(a.x, a.z), kPoseTwoPi);
    const float c = std::cos(pitch);
    const float sn = std::sin(pitch);
    const vec3 v{a.x * c + a.z * sn, a.y, a.z * c - a.x * sn};
    const float yaw = v.x * v.x + v.y * v.y > 1e-8f && d.x * d.x + d.y * d.y > 1e-8f
                          ? std::remainder(std::atan2(d.y, d.x) - std::atan2(v.y, v.x), kPoseTwoPi)
                          : 0.0f;
    out = angles_turn(pitch, yaw);
}

}

static_assert(kMaxFormSegs <= kMaxPoseParts, "форма длиннее ёмкости PoseDrive — подними kMaxPoseParts");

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
    s.H = 2.0f * vec_axis(bodyHalf, g.axis);
    s.W = 2.0f * std::fmax(vec_axis(bodyHalf, g.tanA),
                           vec_axis(bodyHalf, g.tanB));
    return s;
}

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
    const vec3 half = part_half(sd, s);
    out.spin = (sd.prim == FormPrim::Sphere ? sphere_spin(half.x) : box_spin(half)) +
               dot(out.inPart, out.inPart);
    return out;
}

const PoseDef& carry_pose_def(PoseId p) {
    return p < PoseId::Count ? kPoseTable[static_cast<std::size_t>(p)] : kEmptyPose;
}

const PoseDef& verb_pose_def(VerbId v) {
    return v < kVerbCount ? kPoseTable[static_cast<std::size_t>(kVerbPose[v])] : kEmptyPose;
}

const PoseDef& action_pose_def(ActionId id) {
    return id < kActionCount ? kPoseTable[static_cast<std::size_t>(kActionPose[id])] : kEmptyPose;
}

std::uint16_t form_drive_pose(FormId form, BodyScale s, const BodyFrame& f, vec3 rootPos,
                              const quat* q, PartPose* out) {
    const FormDef& def = form_def(form);
    const quat qBody = body_frame_quat(f);
    for (std::uint16_t i = 0; i < def.count; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        PartPose& p = out[i];
        p.half = part_half(sd, s);
        if (sd.parent == kFormNoParent) {
            p.q = qBody;
            p.pos = rootPos + f.fwd * (sd.ox * s.W) + f.left * (sd.oy * s.W) +
                    f.up * (sd.oz * s.H);
            continue;
        }
        const PartPose& par = out[sd.parent];
        const PartJoint pj = form_part_joint(form, s, i);
        p.q = quat_normalize(quat_mul(qBody, q[i]));
        p.pos = par.pos + quat_rotate(par.q, pj.inParent) - quat_rotate(p.q, pj.inPart);
    }
    return def.count;
}

void form_pose_targets(FormId form, BodyScale bs, const GaitState& g, const ActingPoseState& act,
                       FormWish& out) {
    const FormDef& fd = form_def(form);
    const std::uint8_t sockets = form_sockets(fd);
    const std::uint32_t every = (1u << sockets) - 1u;
    JointAngles ja;
    std::uint8_t aim[kMaxFormSegs];
    for (std::uint8_t& a : aim) a = kNoAim;
    std::uint32_t posed = 0;
    std::uint32_t held = 0;
    for (std::uint8_t s = 0; s < sockets; ++s)
        if (act.hold[s] != nullptr) held |= 1u << s;
    std::uint32_t holdLaid[kMaxFormSockets] = {};
    for (std::uint8_t s = 0; s < sockets; ++s)
        if (act.hold[s] != nullptr)
            holdLaid[s] = lay_pose(fd, sockets, *act.hold[s], 0u, s, (every & ~held) | (1u << s),
                                   act.lookPitch, ja, aim, posed);
    if (act.body.active) {
        std::uint8_t holder = 0;
        while (holder < sockets && (held & (1u << holder)) == 0u) ++holder;
        lay_pose(fd, sockets, action_pose_def(act.body.action), act.body.phaseE3,
                 holder < sockets ? holder : std::uint8_t{0}, every, act.lookPitch, ja, aim, posed);
    }
    for (std::uint8_t s = 0; s < sockets; ++s)
        if (act.hand[s].active)
            lay_pose(fd, sockets, action_pose_def(act.hand[s].action), act.hand[s].phaseE3, s,
                     (1u << s) | holdLaid[s], act.lookPitch, ja, aim, posed);
    const float swing = gait_swing(form, g);
    const float standBlend = std::fmax(0.0f, 1.0f - clamp01(finite_or_zero(g.amp)));
    quat at[kMaxFormSegs];
    out = FormWish{};
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        const FormSegDef& sd = kFormSegs[fd.first + i];
        if (sd.partRole == FormRole::Support) {
            ja.pitch[i] *= standBlend;
            out.lead[i] = seg_side(sd) * swing;
        } else if (sd.partRole == FormRole::Sense) {
            out.lead[i] = -act.lookPitch;
        } else if (sd.partRole == FormRole::Grasp && (posed & (1u << i)) == 0u) {
            ja.pitch[i] = -seg_side(sd) * swing;
        }
        at[i] = angles_turn(ja.pitch[i], ja.yaw[i]);
    }
    lay_wish(fd, at, out);
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        if (aim[i] == kNoAim) continue;
        PartPose pose[kMaxFormSegs];
        form_drive_pose(form, bs, BodyFrame{}, vec3{0.0f, 0.0f, 0.0f}, out.q, pose);
        aim_seg(form, bs, pose, i, aim[i], at[i]);
        lay_wish(fd, at, out);
    }
    keep_edges(fd, out.q);
}

static std::uint16_t form_action_pose(FormId form, BodyScale s, const BodyFrame& f,
                                      vec3 rootPos, const GaitState& g,
                                      const ActingPoseState& act, PartPose* out) {
    FormWish wish;
    form_pose_targets(form, s, g, act, wish);
    return form_drive_pose(form, s, f, rootPos, wish.q, out);
}

static void live_states(const Registry& reg, Entity e, const FormBodyRow& body, BodyState* out) {
    const FormDef& def = form_def(body.form);
    const Transform& tr = reg.get<const Transform>(e);
    const Velocity* vel = reg.try_get<const Velocity>(e);
    const PoseDrive* drive = reg.try_get<const PoseDrive>(e);
    const Gait* gait = reg.try_get<const Gait>(e);
    const BodyParts* shown = reg.try_get<const BodyParts>(e);
    const bool posed = shown != nullptr && shown->count >= def.count;
    const bool driven = drive != nullptr && drive->count == def.count;
    const float swing = gait != nullptr ? gait_swing_rate(body.form, body.scale, *gait) : 0.0f;
    for (std::uint16_t i = 0; i < def.count; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        BodyState& st = out[i];
        st.q = posed ? shown->part[i].q : tr.q;
        if (sd.parent == kFormNoParent) {
            st.v = vel != nullptr ? vel->v : vec3{};
            st.w = vec3{};
            st.pos = wrap_pos(tr.pos + quat_rotate(st.q, vec3{sd.ox * body.scale.W, sd.oy * body.scale.W,
                                                              sd.oz * body.scale.H}),
                              kWorldExtent);
            continue;
        }
        const BodyState& par = out[sd.parent];
        const PartJoint pj = form_part_joint(body.form, body.scale, i);
        const vec3 toJoint = quat_rotate(par.q, pj.inParent);
        const vec3 toPart = quat_rotate(st.q, pj.inPart) * -1.0f;
        // Место — по суставам, а не из показа: показ отстаёт на тик и мог быть собран в другом росте
        st.pos = wrap_pos(par.pos + toJoint + toPart, kWorldExtent);
        st.w = driven ? quat_rotate(out[0].q, drive->w[i]) : vec3{};
        if (sd.partRole == FormRole::Support)
            st.w += quat_rotate(st.q, vec3{0.0f, seg_side(sd) * swing, 0.0f});
        st.v = par.v + cross(par.w, toJoint) + cross(st.w, toPart);
    }
    // Скорость живого — скорость его центра масс: закрученная часть не дарит телу лишнего импульса
    float kg = 0.0f;
    vec3 p{0.0f, 0.0f, 0.0f};
    for (std::uint16_t i = 0; i < def.count; ++i) {
        kg += kFormSegs[def.first + i].massFrac;
        p += out[i].v * kFormSegs[def.first + i].massFrac;
    }
    const vec3 lag = kg > 0.0f ? out[0].v - p * (1.0f / kg) : vec3{};
    for (std::uint16_t i = 0; i < def.count; ++i) out[i].v += lag;
}

Entity spawn_form_segments(Registry& reg, LayerId layer, const FormBodyRow& body,
                           std::span<const BodyState* const> at, Entity root) {
    const FormDef& def = form_def(body.form);
    const bool dying = root != entt::null;
    BodyState live[kMaxFormSegs];
    const BodyState* of[kMaxFormSegs];
    if (dying) {
        if (!reg.valid(root) || !reg.all_of<Transform>(root)) return entt::null;
        live_states(reg, root, body, live);
        for (std::uint16_t i = 0; i < def.count; ++i) of[i] = &live[i];
        at = std::span<const BodyState* const>(of, def.count);
        reg.remove<BodyParts>(root);
    }

    const Appearance look =
        appearance_of(body.sex, body.age, body.faction, body.lookSeed, body.silhouette,
                      body.hair);
    const bool drawn = look.silhouette < kSilhouetteCount &&
                       kSilhouettes[look.silhouette].planForm == body.form &&
                       kSilhouettes[look.silhouette].segCount == def.count;

    Entity made[kMaxFormSegs];
    for (Entity& m : made) m = entt::null;
    std::uint32_t n = 0;
    for (std::uint16_t i = 0; i < def.count; ++i) {
        if (i >= at.size() || at[i] == nullptr) continue;
        const FormSegDef& sd = kFormSegs[def.first + i];
        const bool top = i == body.top;
        const BodyState& st = *at[i];
        const vec3 half = part_half(sd, body.scale);
        const Entity e = dying && top ? root : reg.create();
        made[i] = e;
        ++n;
        reg.emplace_or_replace<Transform>(e, st.pos, layer, st.q);
        reg.emplace_or_replace<Velocity>(e, Velocity{st.v});
        reg.emplace_or_replace<Renderable>(
            e, Renderable{body.colour, drawn ? body_part_mesh(look, i) : kMeshNone,
                          drawn ? body_part_layer(look, i) : std::uint16_t{0}});
        // Вид корня — каждой части: сборщик тел берёт из него зерно, фракцию
        // и возраст палитры (рендер связи сегмента с корнем не видит).
        if (drawn || top) reg.emplace_or_replace<Appearance>(e, look);
        reg.emplace_or_replace<DynamicBodyTag>(e);
        reg.emplace_or_replace<BodySegment>(
            e, BodySegment{body.scale, body.kg, body.form, static_cast<std::uint8_t>(i), 0u});
        reg.emplace_or_replace<AABB>(e, AABB{half});
        const float hardness = static_cast<float>(material_hardness(sd.matId));
        const float restitution = restitution_from_hardness(hardness);
        const float friction = friction_from_hardness(hardness);
        const float kg = body.kg * sd.massFrac;
        if (sd.prim == FormPrim::Sphere)
            rigid_attach_sphere(reg, e, half.x, kg, restitution, friction);
        else
            rigid_attach_box(reg, e, half, kg, restitution, friction);
        reg.get<RigidBody>(e).w = st.w;

        if (sd.parent == kFormNoParent || made[sd.parent] == entt::null) continue;
        const PartJoint pj = form_part_joint(body.form, body.scale, i);
        Entity link = reg.create();
        JointLink jl;
        jl.a = e;
        jl.b = made[sd.parent];
        jl.anchorA = pj.inPart;
        jl.anchorB = pj.inParent;
        jl.rest = sd.rest;
        jl.bend = sd.bend;
        jl.hold = sd.tone * kg * kStdGravityMps2 * length(pj.inPart);
        reg.emplace<JointLink>(link, jl);
    }
    const Entity top = made[body.top];
    if (top == entt::null) return entt::null;
    // Тело рождается вне шага решателя: до его пересчёта метку цепи уже читают лифт, удар и запись
    if (n > 1)
        for (const Entity e : made)
            if (e != entt::null)
                reg.get<RigidBody>(e).chain = static_cast<std::uint32_t>(top) + 1u;
    if (!dying) return top;
    // Узел стал телом: что на нём висело, держится теперь за это тело
    for (auto [held, a] : reg.view<Anchor>().each())
        if (a.to == root && a.node != 0u && a.node < def.count) {
            a.to = made[a.node];
            a.node = 0;
        }
    return top;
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

static Frame form_socket_frame(FormId form, BodyScale s, std::uint16_t seg) {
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
        if (sd.partRole == FormRole::Grasp && sd.socket == static_cast<std::uint8_t>(hand))
            return static_cast<std::uint8_t>(i);
    }
    return 0;
}

static Frame part_frame(FormId form, BodyScale s, const Transform& tr, const quat* q, std::uint8_t seg) {
    const FormSegDef& sd = kFormSegs[form_def(form).first + seg];
    if (sd.parent == kFormNoParent)
        return Frame{tr.pos + quat_rotate(tr.q, vec3{sd.ox * s.W, sd.oy * s.W, sd.oz * s.H}), tr.q};
    const Frame par = part_frame(form, s, tr, q, sd.parent);
    const PartJoint pj = form_part_joint(form, s, seg);
    const quat own = quat_normalize(quat_mul(tr.q, q[seg]));
    return Frame{par.pos + quat_rotate(par.q, pj.inParent) - quat_rotate(own, pj.inPart), own};
}

// По мотору позы, а не по BodyParts: показ отстаёт на тик, и повернувшийся на цель бил бы туда, где стоял
bool body_organ(const Registry& reg, Entity e, FormOrgan organ, std::uint8_t nth, Frame& out) {
    const BodyPlan* plan = reg.try_get<const BodyPlan>(e);
    const Transform* tr = reg.try_get<const Transform>(e);
    const PoseDrive* drive = reg.try_get<const PoseDrive>(e);
    if (plan == nullptr || tr == nullptr || drive == nullptr) return false;
    const std::uint8_t seg = form_organ_seg(plan->form, organ, nth);
    if (seg == kNoSeg || seg >= drive->count) return false;
    out = part_frame(plan->form, BodyScale{drive->wide, drive->tall}, *tr, drive->q, seg);
    out.pos = wrap_pos(out.pos, kWorldExtent);
    return true;
}

Frame body_sight(const Registry& reg, Entity e) {
    Frame at;
    if (body_organ(reg, e, FormOrgan::Eye, 0, at)) return at;
    const Transform& tr = reg.get<const Transform>(e);
    return Frame{tr.pos, tr.q};
}

// Вылет тела от центра в сторону dir: ноша касается гнезда поверхностью, а не центром
static float body_extent(const Registry& reg, Entity e, vec3 dir) {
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
    if ((freeHands & 0x3u) == 0) return entt::null;
    if (!reg.valid(carrier) || !reg.all_of<Transform>(carrier))
        return entt::null;
    const Transform& ctr = reg.get<Transform>(carrier);
    const float reachSq = reachM * reachM;

    Entity best = entt::null;
    float bestD2 = reachSq;
    auto view = reg.view<const RigidBody, Transform>();
    for (auto e : view) {
        if (e == carrier) continue;
        if (reg.all_of<Anchor>(e)) continue;
        // Звено чужой цепи само не берётся — берётся её верх, иначе труп таскали бы за голову
        if (chain_top(e, view.get<const RigidBody>(e)) != e) continue;
        const Transform& tr = view.get<Transform>(e);
        if (tr.layer != ctr.layer) continue;
        const float d2 = wrap_dist2(ctr.pos, tr.pos, kWorldExtent);
        if (d2 < bestD2) {
            bestD2 = d2;
            best = e;
        }
    }
    if (best == entt::null) return entt::null;

    const int hand = (freeHands & 0x1u) != 0 ? 0 : 1;
    const std::uint8_t node = body_hand_node(reg, carrier, hand);
    const BodyFrame bf = carrier_frame(reg, carrier, gf);
    const quat bestQ = reg.get<Transform>(best).q;
    Frame local;
    if (node == 0u) {
        const quat fq = body_frame_quat(bf);
        const float carrierR = reg.all_of<AABB>(carrier)
                                   ? 0.5f * body_scale(gf, reg.get<AABB>(carrier).half).W
                                   : 0.4f;
        local.pos = vec3{carrierR + reg.get<const RigidBody>(best).radius + 0.1f, 0.0f, 0.2f};
        local.q = quat_normalize(quat_mul(quat_conj(fq), bestQ));
    } else {
        const FormId form = reg.get<const BodyPlan>(carrier).form;
        const BodyScale scale = body_scale(gf, reg.get<const AABB>(carrier).half);
        ActingPoseState hold;
        if (hand < static_cast<int>(kMaxFormSockets)) hold.hold[hand] = &verb_pose_def(kVerbHaul);
        PartPose pose[kMaxFormSegs];
        form_action_pose(form, scale, bf, ctr.pos, GaitState{}, hold, pose);
        const Frame socket = form_socket_frame(form, scale, node);
        const Frame grip = frame_mul(Frame{pose[node].pos, pose[node].q}, socket);
        const vec3 toHand = quat_rotate(grip.q, vec3{-1.0f, 0.0f, 0.0f});
        local = frame_mul(socket, Frame{vec3{body_extent(reg, best, toHand), 0.0f, 0.0f},
                                        quat_normalize(quat_mul(quat_conj(grip.q), bestQ))});
    }
    anchor_attach(reg, best, carrier, node, local, forceN, reachM);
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

bool root_take_segment(Registry& reg, Entity root) {
    Entity own[kMaxBodyParts];
    std::uint32_t ownN = 0;
    Entity heir = entt::null;
    for (auto [l, jl] : reg.view<const JointLink>().each()) {
        if (jl.a != root && jl.b != root) continue;
        if (ownN < kMaxBodyParts) own[ownN++] = l;
        const Entity other = jl.a == root ? jl.b : jl.a;
        if (heir == entt::null && other != root && reg.valid(other) &&
            reg.all_of<RigidBody, Transform, Velocity, AABB>(other))
            heir = other;
    }
    if (heir == entt::null) return false;
    // Сумка и обыск висят на корне: корень берёт тело соседнего звена, сосед уходит вместо него
    for (std::uint32_t i = 0; i < ownN; ++i) link_detach(reg, own[i]);
    reg.get<Transform>(root) = reg.get<Transform>(heir);
    reg.get<Velocity>(root) = reg.get<Velocity>(heir);
    reg.get<RigidBody>(root) = reg.get<RigidBody>(heir);
    reg.get<AABB>(root) = reg.get<AABB>(heir);
    if (const ContactForm* form = reg.try_get<const ContactForm>(heir))
        reg.emplace_or_replace<ContactForm>(root, *form);
    else
        reg.remove<ContactForm>(root);
    if (const BodySegment* seg = reg.try_get<const BodySegment>(heir))
        reg.emplace_or_replace<BodySegment>(root, *seg);
    else
        reg.remove<BodySegment>(root);
    if (const Renderable* look = reg.try_get<const Renderable>(heir))
        reg.emplace_or_replace<Renderable>(root, *look);
    for (auto [l, jl] : reg.view<JointLink>().each()) {
        if (jl.a == heir) jl.a = root;
        if (jl.b == heir) jl.b = root;
    }
    for (auto [held, a] : reg.view<Anchor>().each())
        if (a.to == heir) a.to = root;
    rigid_wake_body(reg, root);
    reg.destroy(heir);
    return true;
}

}
