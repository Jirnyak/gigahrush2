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
        const float pitch = ja.pitch[i] + (sd.partRole == FormRole::Support ? seg_side(sd) * swing : 0.0f);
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
        if (sd.partRole == FormRole::Sense) {
            const float nod = 0.5f * (ja.pitch[i] - lookPitch);
            p.q = quat_normalize(quat_mul(qBody, quat{0.0f, std::sin(nod), 0.0f, std::cos(nod)}));
        }
        const vec3 joint = par.pos + quat_rotate(par.q, pj.inParent);
        p.pos = joint - quat_rotate(p.q, pj.inPart);
    }
    return def.count;
}

void aim_seg(FormId form, BodyScale s, const PartPose* pose, std::uint16_t i, std::uint8_t t,
             JointAngles& out) {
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
    out.pitch[i] = pitch;
    out.yaw[i] = v.x * v.x + v.y * v.y > 1e-8f && d.x * d.x + d.y * d.y > 1e-8f
                     ? std::remainder(std::atan2(d.y, d.x) - std::atan2(v.y, v.x), kPoseTwoPi)
                     : 0.0f;
}

}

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

static std::uint16_t form_rest_pose(FormId form, BodyScale s, const BodyFrame& f,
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

const PoseDef& carry_pose_def(PoseId p) {
    return p < PoseId::Count ? kPoseTable[static_cast<std::size_t>(p)] : kEmptyPose;
}

const PoseDef& verb_pose_def(VerbId v) {
    return v < kVerbCount ? kPoseTable[static_cast<std::size_t>(kVerbPose[v])] : kEmptyPose;
}

const PoseDef& action_pose_def(ActionId id) {
    return id < kActionCount ? kPoseTable[static_cast<std::size_t>(kActionPose[id])] : kEmptyPose;
}

void form_pose_targets(FormId form, BodyScale bs, const GaitState& g, const ActingPoseState& act,
                       JointAngles& out) {
    const FormDef& fd = form_def(form);
    const std::uint8_t sockets = form_sockets(fd);
    const std::uint32_t every = (1u << sockets) - 1u;
    out = JointAngles{};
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
                                   act.lookPitch, out, aim, posed);
    if (act.body.active) {
        std::uint8_t holder = 0;
        while (holder < sockets && (held & (1u << holder)) == 0u) ++holder;
        lay_pose(fd, sockets, action_pose_def(act.body.action), act.body.phaseE3,
                 holder < sockets ? holder : std::uint8_t{0}, every, act.lookPitch, out, aim, posed);
    }
    for (std::uint8_t s = 0; s < sockets; ++s)
        if (act.hand[s].active)
            lay_pose(fd, sockets, action_pose_def(act.hand[s].action), act.hand[s].phaseE3, s,
                     (1u << s) | holdLaid[s], act.lookPitch, out, aim, posed);
    const float swing = gait_swing(form, g);
    const float standBlend = std::fmax(0.0f, 1.0f - clamp01(finite_or_zero(g.amp)));
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        const FormSegDef& sd = kFormSegs[fd.first + i];
        if (sd.parent == kFormNoParent) continue;
        if (sd.partRole == FormRole::Support)
            out.pitch[i] *= standBlend;
        else if (sd.partRole == FormRole::Grasp && (posed & (1u << i)) == 0u)
            out.pitch[i] = -seg_side(sd) * swing;
    }
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        if (aim[i] == kNoAim) continue;
        PartPose pose[kMaxFormSegs];
        assemble_form_pose(form, bs, BodyFrame{}, vec3{0.0f, 0.0f, 0.0f}, g, out, act.lookPitch, pose);
        aim_seg(form, bs, pose, i, aim[i], out);
    }
}

std::uint16_t form_drive_pose(FormId form, BodyScale s, const BodyFrame& f, vec3 rootPos,
                              const GaitState& g, const JointAngles& at, float lookPitch,
                              PartPose* out) {
    return assemble_form_pose(form, s, f, rootPos, g, at, lookPitch, out);
}

static std::uint16_t form_action_pose(FormId form, BodyScale s, const BodyFrame& f,
                                      vec3 rootPos, const GaitState& g,
                                      const ActingPoseState& act, PartPose* out) {
    JointAngles target;
    form_pose_targets(form, s, g, act, target);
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
        reg.emplace<BodySegment>(seg, BodySegment{root, sd.matId});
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

std::uint8_t body_sense_node(const Registry& reg, Entity e) {
    const BodyPlan* plan = reg.try_get<const BodyPlan>(e);
    return plan != nullptr ? form_role_seg(plan->form, FormRole::Sense) : std::uint8_t{0};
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

}
