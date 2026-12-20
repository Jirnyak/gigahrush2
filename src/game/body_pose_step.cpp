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
#include "game/faction.h"
#include "game/item_table.h"
#include "game/look.h"
#include "game/mob_ref.h"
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

inline constexpr float kTwoPi = 6.28318530f;
inline constexpr float kAnimLod0Dist2 = 18.0f * 18.0f;
inline constexpr float kAnimLod1Dist2 = 45.0f * 45.0f;
inline constexpr std::uint64_t kFlinchTicks = 36u;

struct CameraFocus {
    vec3 pos{0.0f, 0.0f, 0.0f};
    Entity host = entt::null;
    bool valid = false;
};

struct FactionGaitStyle {
    float torsoPitch = 0.08f;
    float torsoTwist = 0.14f;
    float swayScale = 1.0f;
    float armSwingScale = 0.90f;
    float armPitchBias = 0.0f;
    float armYawInward = 0.06f;
    float armRollFlare = 0.0f;
    float legSwingScale = 1.0f;
    float legAsym = 0.0f;
    float crouchFrac = 0.0f;
    float bankScale = 1.0f;
    float headScanAmp = 0.18f;
    float headScanFreq = 0.55f;
    float headPitchBias = 0.0f;
    float headSideTilt = 0.0f;
    bool leftInstrumentHold = false;
    bool panicRunFlail = false;
};

struct BodyTraits {
    std::uint32_t seed = 0;
    Faction faction = Faction::Citizens;
    float hpFrac = 1.0f;
    float limp = 0.0f;
    float limpSide = 1.0f;
    float heavy = 0.0f;
    float cadenceJitter = 1.0f;
    float slouchJitter = 0.0f;
    float ageSlouch = 0.0f;
    float idlePhase = 0.0f;
    float tiltSign = 1.0f;
    float speed = 0.0f;
    float runBlend = 0.0f;
    float rawAmp = 0.0f;
    float climbRate = 0.0f;
    bool grounded = false;
    bool aimFresh = false;
    bool isCamHost = false;
};

struct PoseInput {
    BodyScale scale;
    BodyFrame frame;
    GaitState gait;
    ActingPoseState act;
    BodyTraits traits;
    ItemId held[kPersonSlots];
};

float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

std::uint32_t mix_u32(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float hash_signed(std::uint32_t h) {
    return static_cast<float>(h & 0xFFFFu) * (2.0f / 65535.0f) - 1.0f;
}

float smooth_exp(float cur, float target, float tau, float dt) {
    if (!(tau > 1e-5f) || !(dt > 0.0f)) return target;
    const float a = 1.0f - std::exp(-dt / tau);
    return cur + (target - cur) * a;
}

float frame_yaw_of(const BodyFrame& f, const GravityFrame& gf) {
    const float parity = static_cast<float>((gf.axis == 1 ? -1 : 1) * gf.upSign);
    return std::atan2(vec_axis(f.fwd, gf.tanB) * parity, vec_axis(f.fwd, gf.tanA));
}

CameraFocus find_camera_focus(const Registry& reg, LayerId layer) {
    CameraFocus out;
    auto camView = reg.view<const Transform, const Camera>();
    for (auto cam : camView) {
        const Transform& tr = camView.get<const Transform>(cam);
        if (tr.layer != layer) continue;
        out.pos = tr.pos;
        out.valid = true;
        if (const Anchor* a = reg.try_get<const Anchor>(cam);
            a != nullptr && a->to != entt::null && reg.valid(a->to)) {
            out.host = a->to;
            if (const Transform* htr = reg.try_get<const Transform>(a->to);
                htr != nullptr && htr->layer == layer)
                out.pos = htr->pos;
        }
        return out;
    }
    auto ctlView = reg.view<const Transform, const Controller>();
    for (auto e : ctlView) {
        const Transform& tr = ctlView.get<const Transform>(e);
        if (tr.layer != layer) continue;
        out.pos = tr.pos;
        out.host = e;
        out.valid = true;
        return out;
    }
    return out;
}

bool body_combat_active(const Registry& reg, Entity e, std::uint64_t tick) {
    if (const Offence* off = reg.try_get<const Offence>(e);
        off != nullptr && tick >= off->tick && tick - off->tick < kFlinchTicks + 4u)
        return true;
    if (const Aim* aim = reg.try_get<const Aim>(e);
        aim != nullptr && static_cast<std::uint32_t>(tick) - aim->tick < kAimFreshTicks)
        return true;
    if (const Acting* act = reg.try_get<const Acting>(e)) {
        if (act_busy(act_slot(*act, ActSlot::HandL), tick) ||
            act_busy(act_slot(*act, ActSlot::HandR), tick) ||
            act_busy(act_slot(*act, ActSlot::Body), tick))
            return true;
    }
    return false;
}

std::uint8_t classify_lod(const Registry& reg, const CameraFocus& focus, Entity e,
                          const vec3& pos, std::uint64_t tick, bool hasParts) {
    if (!focus.valid || !hasParts || e == focus.host || reg.all_of<Dead>(e)) return 0u;
    if (const AnchorLoad* load = reg.try_get<const AnchorLoad>(e);
        load != nullptr && load->nodes != 0u)
        return 0u;
    const float d2 = wrap_dist2(focus.pos, pos, kWorldExtent);
    if (d2 < kAnimLod0Dist2) return 0u;
    if (d2 < kAnimLod1Dist2) return body_combat_active(reg, e, tick) ? 0u : 1u;
    return 2u;
}

FactionGaitStyle faction_gait_style(Faction f) {
    FactionGaitStyle s;
    switch (f) {
        case Faction::Liquidators:
            s.torsoPitch = 0.03f;
            s.torsoTwist = 0.08f;
            s.swayScale = 0.45f;
            s.armSwingScale = 0.52f;
            s.armPitchBias = -0.22f;
            s.armYawInward = 0.14f;
            s.armRollFlare = -0.08f;
            s.legSwingScale = 0.96f;
            s.bankScale = 0.72f;
            s.headScanAmp = 0.15f;
            s.headScanFreq = 0.42f;
            break;
        case Faction::Citizens:
            s.torsoPitch = 0.14f;
            s.torsoTwist = 0.15f;
            s.swayScale = 1.05f;
            s.armSwingScale = 0.85f;
            s.armPitchBias = 0.04f;
            s.armYawInward = 0.04f;
            s.armRollFlare = 0.02f;
            s.legSwingScale = 0.94f;
            s.legAsym = 0.08f;
            s.bankScale = 0.95f;
            s.headScanAmp = 0.24f;
            s.headScanFreq = 0.58f;
            s.headPitchBias = 0.04f;
            break;
        case Faction::Wild:
            s.torsoPitch = 0.22f;
            s.torsoTwist = 0.22f;
            s.swayScale = 1.25f;
            s.armSwingScale = 1.38f;
            s.armPitchBias = -0.18f;
            s.armYawInward = 0.02f;
            s.armRollFlare = 0.13f;
            s.legSwingScale = 1.12f;
            s.crouchFrac = 0.042f;
            s.bankScale = 1.32f;
            s.headScanAmp = 0.26f;
            s.headScanFreq = 0.92f;
            s.headPitchBias = -0.09f;
            break;
        case Faction::Scientists:
            s.torsoPitch = 0.025f;
            s.torsoTwist = 0.09f;
            s.swayScale = 0.65f;
            s.armSwingScale = 0.58f;
            s.armPitchBias = -0.08f;
            s.armYawInward = 0.10f;
            s.armRollFlare = -0.04f;
            s.legSwingScale = 0.86f;
            s.bankScale = 0.85f;
            s.headScanAmp = 0.20f;
            s.headScanFreq = 0.50f;
            s.headPitchBias = 0.05f;
            s.leftInstrumentHold = true;
            s.panicRunFlail = true;
            break;
        case Faction::Cultists:
            s.torsoPitch = 0.05f;
            s.torsoTwist = 0.04f;
            s.swayScale = 0.30f;
            s.armSwingScale = 0.22f;
            s.armPitchBias = 0.03f;
            s.armYawInward = 0.08f;
            s.armRollFlare = -0.05f;
            s.legSwingScale = 0.82f;
            s.bankScale = 0.42f;
            s.headScanAmp = 0.04f;
            s.headScanFreq = 0.24f;
            s.headPitchBias = 0.06f;
            s.headSideTilt = 0.17f;
            break;
        case Faction::Own:
        case Faction::Count:
        default:
            s.torsoPitch = 0.06f;
            s.torsoTwist = 0.12f;
            s.swayScale = 0.80f;
            s.armSwingScale = 0.85f;
            s.armPitchBias = -0.06f;
            s.armYawInward = 0.08f;
            s.armRollFlare = -0.02f;
            s.legSwingScale = 1.00f;
            s.bankScale = 0.95f;
            s.headScanAmp = 0.18f;
            s.headScanFreq = 0.50f;
            break;
    }
    return s;
}

float weapon_recoil_impulse(ItemId item) {
    const RangedDef* def = ranged_for_item(item);
    if (def == nullptr) return 0.0f;
    const float pellets = static_cast<float>(def->pellets > 0u ? def->pellets : 1u);
    const float energy = static_cast<float>(def->dmg) * pellets;
    const float v = proj_speed_mps(def->projSpeedDmps);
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
    if (!(elapsedSec > 0.0f) || elapsedSec >= 0.28f) return 0.0f;
    const float u = elapsedSec / 0.026f;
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

bool voxel_solid_at(const MacroGrid& grid, const vec3& p) {
    const int ax = atom_of_metres(p.x);
    const int ay = atom_of_metres(p.y);
    const int az = atom_of_metres(p.z);
    return grid.solid(ax >> 3, ay >> 3, az >> 3, ax & 7, ay & 7, az & 7);
}

float probe_foot_dh(const MacroGrid& grid, const GravityFrame& gf, const vec3& up,
                    const vec3& solePos) {
    const float baseCoord = vec_axis(solePos, gf.axis) * static_cast<float>(gf.upSign);
    bool aboveSolid = voxel_solid_at(grid, solePos + up * (2.5f * kVoxelSize));
    for (int step = 2; step >= -2; --step) {
        const vec3 sample = solePos + up * ((static_cast<float>(step) - 0.5f) * kVoxelSize);
        const bool curSolid = voxel_solid_at(grid, sample);
        if (curSolid && !aboveSolid) {
            const float sampleCoord =
                vec_axis(sample, gf.axis) * static_cast<float>(gf.upSign);
            const float cellTop = (std::floor(sampleCoord / kVoxelSize) + 1.0f) * kVoxelSize;
            return clampf(cellTop - baseCoord, -0.32f, 0.40f);
        }
        aboveSolid = curSolid;
    }
    return 0.0f;
}

void solve_two_bone_leg_ik(float legLen, float dx, float dh, float& outPitchDelta,
                           float& outFootLift) {
    outPitchDelta = 0.0f;
    outFootLift = 0.0f;
    if (!(legLen > 0.1f) || std::fabs(dh) <= 0.015f) return;
    const float l1 = 0.5f * legLen;
    const float l2 = 0.5f * legLen;
    const float dz = -(legLen - dh);
    const float distRaw = std::sqrt(dx * dx + dz * dz);
    const float d = clampf(distRaw, 0.35f * legLen, 0.998f * (l1 + l2));
    const float cosAlpha = clampf((l1 * l1 + d * d - l2 * l2) / (2.0f * l1 * d), -1.0f, 1.0f);
    const float alpha = std::acos(cosAlpha);
    const float baseBeta = std::atan2(dx, legLen);
    const float targetBeta = std::atan2(dx, std::fmax(0.15f * legLen, -dz));
    const float ikWeight = clamp01((std::fabs(dh) - 0.015f) / 0.08f);
    outPitchDelta = clampf((-(targetBeta + 0.55f * alpha) - (-baseBeta)) * ikWeight, -0.55f, 0.30f);
    if (dh > 0.015f)
        outFootLift = clampf((legLen - d) * ikWeight, 0.0f, 0.34f * legLen);
}

void fill_body_traits(const Registry& reg, const NpcPool& pool, const GravityFrame& gf, Entity e,
                      const BodyScale& scale, std::uint64_t tick, bool isCamHost,
                      BodyTraits& tr) {
    tr = BodyTraits{};
    tr.isCamHost = isCamHost;
    std::uint32_t seed = static_cast<std::uint32_t>(entt::to_integral(e));
    std::uint8_t facRaw = static_cast<std::uint8_t>(Faction::Citizens);
    std::uint8_t age = 32u;
    if (const Appearance* ap = reg.try_get<const Appearance>(e)) {
        facRaw = ap->faction;
        seed = ap->seed != 0u ? ap->seed : seed;
        age = ap->age;
    }
    const NpcRef* nr = reg.try_get<const NpcRef>(e);
    if (nr != nullptr && npc_ref_current(pool, *nr)) {
        facRaw = static_cast<std::uint8_t>(pool.faction(nr->id));
        if (seed == static_cast<std::uint32_t>(entt::to_integral(e))) seed = nr->id;
        const std::int16_t maxHp = pool.max_hp(nr->id);
        if (maxHp > 0) tr.hpFrac = clamp01(static_cast<float>(pool.hp(nr->id)) / maxHp);
    } else if (const MobRef* mob = reg.try_get<const MobRef>(e); mob != nullptr && mob->maxHp > 0) {
        tr.hpFrac = clamp01(static_cast<float>(mob->hp) / static_cast<float>(mob->maxHp));
    }
    tr.faction = facRaw < kFactionCount ? static_cast<Faction>(facRaw) : Faction::Citizens;
    tr.seed = seed;
    const std::uint32_t h0 = mix_u32(seed ^ 0x243f6a88u);
    const std::uint32_t h1 = mix_u32(h0 ^ 0x9e3779b9u);
    const std::uint32_t h2 = mix_u32(h1 ^ 0x85ebca6bu);
    tr.cadenceJitter = 1.0f + 0.08f * hash_signed(h0);
    tr.slouchJitter = 0.032f * hash_signed(h1);
    tr.idlePhase = static_cast<float>(h2 & 0xFFFFu) * (kTwoPi / 65535.0f);
    tr.limpSide = (h0 & 1u) != 0u ? 1.0f : -1.0f;
    tr.tiltSign = (h1 & 1u) != 0u ? 1.0f : -1.0f;
    tr.ageSlouch = age > 45u ? clamp01(static_cast<float>(age - 45u) / 35.0f) * 0.065f : 0.0f;
    tr.limp = tr.hpFrac < 0.45f ? clamp01((0.45f - tr.hpFrac) / 0.35f) : 0.0f;

    const float bodyKg = 22.0f * scale.H * scale.H;
    float carriedKg = 0.0f;
    if (const Mass* mass = reg.try_get<const Mass>(e); mass != nullptr && mass->kg > bodyKg)
        carriedKg = mass->kg - bodyKg;
    float overload = 0.0f;
    const Climb* climb = reg.try_get<const Climb>(e);
    if (climb != nullptr && climb->pace < 0.99f)
        overload = clamp01((1.0f - climb->pace) / 0.65f);
    tr.heavy = clamp01(std::fmax(carriedKg / 35.0f, overload));

    const GravityAffected* ga = reg.try_get<const GravityAffected>(e);
    const Velocity* vel = reg.try_get<const Velocity>(e);
    tr.grounded = ga != nullptr && ga->grounded;
    if (vel != nullptr) {
        const vec3 t = steer_tangent(gf, vel->v.x, vel->v.y, vel->v.z);
        tr.speed = length(t);
        if (tr.grounded) {
            tr.rawAmp = clamp01(tr.speed / kWalkSpeedMps);
            tr.runBlend = clamp01((tr.speed - kWalkSpeedMps) / (kRunSpeedMps - kWalkSpeedMps));
        }
        const float vUp = vec_axis(vel->v, gf.axis) * static_cast<float>(gf.upSign);
        tr.climbRate = (climb != nullptr && climb->rising) ? std::fmax(vUp, climb->rate) : vUp;
    }
    if (const Aim* aim = reg.try_get<const Aim>(e))
        tr.aimFresh = static_cast<std::uint32_t>(tick) - aim->tick < kAimFreshTicks;
}

void pose_input(const Registry& reg, const NpcPool& pool, const GravityFrame& gf, Entity e,
                FormId form, const vec3& half, std::uint64_t tick, bool isCamHost,
                const PoseDrive* drive, PoseInput& in) {
    const Look* lk = reg.try_get<const Look>(e);
    const BodyScale scale = body_scale(gf, half);
    in.scale = scale;
    fill_body_traits(reg, pool, gf, e, scale, tick, isCamHost, in.traits);
    GaitState& gs = in.gait;
    gs = GaitState{};
    gs.headFree = !isCamHost;
    if (const Gait* gt = reg.try_get<const Gait>(e)) {
        const float stride = kStepStrideOfHeight * scale.H * in.traits.cadenceJitter;
        if (stride > 0.0f) {
            const float cycles = gt->metres / (2.0f * stride);
            gs.phase = cycles - std::floor(cycles);
        }
    }
    gs.amp = (drive != nullptr && drive->hasHistory != 0u) ? drive->smoothAmp : in.traits.rawAmp;

    ActingPoseState& aps = in.act;
    if (const Acting* act = reg.try_get<const Acting>(e)) {
        auto read_slot = [&](ActSlot s) -> SlotPoseInput {
            SlotPoseInput slotIn;
            const ActWindow& w = act_slot(*act, s);
            if (tick >= w.startTick && act_busy(w, tick) &&
                w.action < kActionCount) {
                slotIn.active = true;
                slotIn.action = w.action;
                slotIn.phaseE3 = acting_phase_e3(*act, s, tick);
            }
            return slotIn;
        };
        static_assert(kMaxFormSockets <= 2,
                      "окно руки на гнездо хвата: гнездо 0 — ЛКМ, гнездо 1 — ПКМ");
        for (std::uint8_t s = 0; s < kMaxFormSockets; ++s)
            aps.hand[s] = read_slot(s == 1u ? ActSlot::HandR : ActSlot::HandL);
        aps.body = read_slot(ActSlot::Body);
    }
    in.frame = body_frame(gf, lk ? lk->dir : vec3{0.0f, 0.0f, 0.0f});
    if (lk != nullptr && dot(lk->dir, lk->dir) > 1e-8f)
        aps.lookPitch = std::asin(
            clampf(dot(normalize(lk->dir), in.frame.up), -1.0f, 1.0f));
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
            if (socket < kMaxFormSockets) {
                const bool reloading = aps.hand[socket].active &&
                                       aps.hand[socket].action == kActReload;
                if (in.traits.aimFresh && !reloading && hand_verb(held[r]) == HandVerb::Shoot)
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
    const float t = clampf((x - a) / (b - a), 0.0f, 1.0f);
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

    const float u = clampf(static_cast<float>(in.act.hand[reloadSock].phaseE3) * 0.001f, 0.0f, 1.0f);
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
    const float lpClamped = clampf(lp, -0.55f, 0.65f);

    const float stripDip = bell_f(0.11f, 0.06f, u);
    const float seatJolt = bell_f(0.64f, 0.06f, u);
    const float boltTug = bell_f(0.84f, 0.055f, u);
    const float magCheck = smoothstep_f(0.06f, 0.16f, u) * (1.0f - smoothstep_f(0.76f, 0.90f, u));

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
            const float wantPitch = -1.28f - lp - 0.16f * cantRaise + 0.075f * stripDip -
                                    0.13f * seatJolt + 0.10f * boltTug + sway;
            const float wantYaw =
                inward * (0.34f * cantRaise + 0.05f * seatJolt - 0.11f * boltTug);
            const float wantRoll = reloadSide * (0.24f * cantRaise - 0.06f * seatJolt + 0.07f * boltTug);
            angles.pitch[i] = angles.pitch[i] + (wantPitch - angles.pitch[i]) * env;
            angles.yaw[i] = angles.yaw[i] + (wantYaw - angles.yaw[i]) * env;
            angles.roll[i] = angles.roll[i] + (wantRoll - angles.roll[i]) * env;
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
                const float pDrop = -0.66f - 0.35f * lpClamped;
                const float yMag = inward * 0.46f;
                const float yDrop = inward * 0.16f;
                const float pMid = angles.pitch[i] + (pMag - angles.pitch[i]) * tReach;
                const float yMid = angles.yaw[i] + (yMag - angles.yaw[i]) * tReach;
                wantPitch = pMid + (pDrop - pMid) * tPull;
                wantYaw = yMid + (yDrop - yMid) * tPull;
            } else if (u < 0.55f) {
                const float tDown = smoothstep_f(0.22f, 0.35f, u);
                const float tUp = smoothstep_f(0.41f, 0.55f, u);
                const float pDrop = -0.66f - 0.35f * lpClamped;
                const float pPouch = -0.36f - 0.18f * lpClamped;
                const float pBring = -1.34f - lpClamped;
                const float yDrop = inward * 0.16f;
                const float yPouch = -inward * 0.16f;
                const float yBring = inward * 0.44f;
                const float p1 = pDrop + (pPouch - pDrop) * tDown;
                const float y1 = yDrop + (yPouch - yDrop) * tDown;
                wantPitch = p1 + (pBring - p1) * tUp;
                wantYaw = y1 + (yBring - y1) * tUp;
            } else if (u < 0.78f) {
                const float tSeat = smoothstep_f(0.55f, 0.64f, u);
                const float tShift = smoothstep_f(0.70f, 0.78f, u);
                const float pBring = -1.34f - lpClamped;
                const float pSeat = -1.56f - lpClamped;
                const float pBoltPrep = -1.44f - lpClamped;
                const float yBring = inward * 0.44f;
                const float ySeat = inward * 0.48f;
                const float yBoltPrep = inward * 0.36f;
                const float p1 = pBring + (pSeat - pBring) * tSeat;
                const float y1 = yBring + (ySeat - yBring) * tSeat;
                wantPitch = p1 + (pBoltPrep - p1) * tShift;
                wantYaw = y1 + (yBoltPrep - y1) * tShift;
            } else {
                const float tRack = smoothstep_f(0.78f, 0.85f, u);
                const float tRet = smoothstep_f(0.87f, 1.00f, u);
                const float pBoltPrep = -1.44f - lpClamped;
                const float pRack = -1.04f - lpClamped;
                const float yBoltPrep = inward * 0.36f;
                const float yRack = inward * 0.08f;
                const float p1 = pBoltPrep + (pRack - pBoltPrep) * tRack;
                const float y1 = yBoltPrep + (yRack - yBoltPrep) * tRack;
                wantPitch = p1 + (angles.pitch[i] - p1) * tRet;
                wantYaw = y1 + (angles.yaw[i] - y1) * tRet;
            }
            angles.pitch[i] = wantPitch;
            angles.yaw[i] = wantYaw;
            angles.roll[i] += side * (0.10f * seatJolt + 0.14f * boltTug);
        } else if (sd.partRole == FormRole::Rigid) {
            angles.pitch[i] = 0.07f * env + 0.03f * seatJolt;
            angles.yaw[i] = -reloadSide * (0.09f * env + 0.05f * boltTug);
            angles.roll[i] = -reloadSide * 0.085f * env;
        } else if (sd.partRole == FormRole::Sense) {
            angles.pitch[i] = 0.11f * magCheck + 0.03f * env;
            if (!in.traits.isCamHost) angles.yaw[i] = -reloadSide * 0.15f * magCheck;
        }
    }
}

void apply_reload_prop_frame(const PoseInput& in, FormId form, std::uint8_t socket, Frame& at) {
    if (socket >= kMaxFormSockets || !in.act.hand[socket].active ||
        in.act.hand[socket].action != kActReload)
        return;
    const float u = clampf(static_cast<float>(in.act.hand[socket].phaseE3) * 0.001f, 0.0f, 1.0f);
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

    const float roll = side * (0.72f * cantEnv - 0.12f * seatJolt + 0.09f * boltTug);
    const float pitch = -0.16f * cantEnv - 0.08f * seatJolt + 0.09f * boltTug;
    const vec3 localShift{-0.032f * boltTug, 0.0f, 0.025f * seatJolt - 0.015f * stripDip};
    if (dot(localShift, localShift) > 1e-10f)
        at.pos = wrap_pos(at.pos + quat_rotate(at.q, localShift), kWorldExtent);
    const quat qRoll{std::sin(0.5f * roll), 0.0f, 0.0f, std::cos(0.5f * roll)};
    const quat qPitch{0.0f, std::sin(0.5f * pitch), 0.0f, std::cos(0.5f * pitch)};
    at.q = quat_normalize(quat_mul(at.q, quat_mul(qRoll, qPitch)));
}

void apply_humanoid_motion_style(FormId form, PoseInput& in, const PoseDrive* drive,
                                 std::uint64_t tick, std::uint8_t lod, JointAngles& angles) {
    if (form != FormId::Humanoid) return;
    const BodyTraits& tr = in.traits;
    const FactionGaitStyle st = faction_gait_style(tr.faction);
    const float amp = clamp01(in.gait.amp);
    const float phaseRad = kTwoPi * in.gait.phase;
    const float cosP = std::cos(phaseRad);
    const float sinP = std::sin(phaseRad);
    const float tSec = static_cast<float>(tick) * kSimDt;
    const float bodyWeight = in.act.body.active ? 0.25f : 1.0f;

    const float bankRoll = (drive != nullptr && drive->hasHistory != 0u) ? drive->smoothRoll : 0.0f;
    const float accelLean = (drive != nullptr && drive->hasHistory != 0u) ? drive->smoothLean : 0.0f;
    const float climbVel = (drive != nullptr && drive->hasHistory != 0u) ? drive->smoothClimb : 0.0f;
    const float climbUp = clamp01((climbVel - 0.16f) / 1.1f);
    const float climbDown = clamp01((-climbVel - 0.16f) / 1.1f);

    const float limp = tr.limp;
    const float stanceInj = std::fmax(0.0f, -tr.limpSide * cosP) * amp;

    float legScaleL = st.legSwingScale * tr.cadenceJitter * (1.0f + st.legAsym);
    float legScaleR = st.legSwingScale * tr.cadenceJitter * (1.0f - st.legAsym);
    if (limp > 0.0f) {
        if (tr.limpSide > 0.0f) {
            legScaleL *= (1.0f - 0.48f * limp);
            legScaleR *= (1.0f + 0.10f * limp);
        } else {
            legScaleR *= (1.0f - 0.48f * limp);
            legScaleL *= (1.0f + 0.10f * limp);
        }
    }
    if (climbDown > 0.0f) {
        const float descScale = 1.0f - 0.22f * climbDown;
        legScaleL *= descScale;
        legScaleR *= descScale;
    }
    in.gait.legScaleL = legScaleL;
    in.gait.legScaleR = legScaleR;

    const float bobSin2 = sinP * sinP;
    float pelvisLift = bobSin2 * (0.018f + 0.014f * tr.runBlend) * in.scale.H * amp * st.swayScale;
    pelvisLift -= st.crouchFrac * in.scale.H * (0.45f + 0.55f * amp) * bodyWeight;
    pelvisLift -= 0.018f * in.scale.H * tr.heavy * bodyWeight;
    pelvisLift -= 0.048f * in.scale.H * limp * (0.25f + 0.75f * stanceInj);
    pelvisLift -= 0.022f * in.scale.H * climbDown;
    if (tr.isCamHost) pelvisLift = clampf(pelvisLift * 0.40f, -0.028f, 0.014f);
    in.gait.pelvisLift = pelvisLift;

    const float breathFreq = 1.65f + 1.55f * limp + 0.85f * tr.heavy + 1.10f * tr.runBlend;
    const float breath = lod == 0u ? std::sin(tSec * breathFreq + tr.idlePhase) : 0.0f;
    const float breathAmp = (0.015f + 0.022f * limp + 0.012f * tr.heavy) * bodyWeight;

    bool anyReload = false;
    for (std::uint8_t s = 0; s < kMaxFormSockets; ++s) {
        if (in.act.hand[s].active && in.act.hand[s].action == kActReload) anyReload = true;
    }
    bool armBusy[kMaxFormSockets]{};
    for (std::uint8_t s = 0; s < kMaxFormSockets; ++s) {
        armBusy[s] = anyReload || in.act.hold[s] != nullptr || in.act.hand[s].active ||
                     in.act.body.active;
    }

    const FormDef& fd = form_def(form);
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        const FormSegDef& sd = kFormSegs[fd.first + i];
        const float side = sd.jy > 0.0f ? 1.0f : (sd.jy < 0.0f ? -1.0f : 0.0f);
        if (sd.parent == kFormNoParent) {
            angles.roll[i] += 0.35f * bankRoll - tr.limpSide * 0.095f * limp * stanceInj;
            angles.yaw[i] += 0.045f * cosP * amp * st.swayScale;
            continue;
        }
        if (sd.partRole == FormRole::Rigid) {
            const float sprintLean = 0.11f * tr.runBlend;
            const float panicTorso = st.panicRunFlail ? 0.13f * tr.runBlend : 0.0f;
            const float slouch =
                (st.torsoPitch + tr.slouchJitter + tr.ageSlouch + 0.11f * tr.heavy +
                 0.13f * limp + sprintLean + panicTorso + 0.13f * climbUp - 0.10f * climbDown) *
                bodyWeight;
            angles.pitch[i] = clampf(angles.pitch[i] + slouch + accelLean - breath * breathAmp,
                                     -0.35f, 0.44f);
            angles.yaw[i] += -st.torsoTwist * cosP * amp * bodyWeight;
            const float walkRoll = 0.026f * sinP * amp * st.swayScale;
            const float panicWobble =
                st.panicRunFlail ? 0.045f * std::sin(2.0f * phaseRad) * tr.runBlend : 0.0f;
            angles.roll[i] +=
                0.65f * bankRoll + walkRoll + panicWobble - tr.limpSide * 0.11f * limp * bodyWeight;
        } else if (sd.partRole == FormRole::Sense) {
            if (!tr.isCamHost) {
                const bool lockedFocus = tr.aimFresh || in.act.body.active || anyReload;
                float headPitch = st.headPitchBias * bodyWeight - 0.04f * climbUp + 0.05f * climbDown;
                float headYaw = 0.0f;
                float headRoll = st.headSideTilt * tr.tiltSign * bodyWeight;
                if (lod == 0u && !lockedFocus) {
                    const float scanWave =
                        0.65f * std::sin(tSec * st.headScanFreq + tr.idlePhase) +
                        0.35f * std::sin(tSec * (st.headScanFreq * 2.17f) + tr.idlePhase * 1.7f);
                    headYaw += st.headScanAmp * scanWave * (1.0f - 0.55f * tr.runBlend);
                    headRoll += 0.022f * std::sin(tSec * 0.72f + tr.idlePhase) *
                                (st.headSideTilt > 0.0f ? 1.0f : 0.4f);
                }
                headRoll += -tr.limpSide * 0.06f * limp;
                angles.pitch[i] += headPitch;
                angles.yaw[i] += headYaw;
                angles.roll[i] += headRoll;
            }
        } else if (sd.partRole == FormRole::Grasp && sd.socket < kMaxFormSockets) {
            if (!armBusy[sd.socket]) {
                const bool isGuarding = limp > 0.20f && side * tr.limpSide > 0.0f;
                const bool isSciInstrument =
                    st.leftInstrumentHold && sd.socket == 0u && tr.runBlend < 0.25f;
                if (isGuarding) {
                    const float gBlend = clamp01((limp - 0.20f) / 0.50f);
                    angles.pitch[i] = angles.pitch[i] * (1.0f - 0.85f * gBlend) - 0.44f * gBlend;
                    angles.yaw[i] += -side * 0.46f * gBlend;
                    angles.roll[i] += -side * 0.14f * gBlend;
                } else if (isSciInstrument) {
                    const float holdW = 1.0f - smoothstep_f(0.05f, 0.25f, tr.runBlend);
                    angles.pitch[i] = angles.pitch[i] * (1.0f - 0.75f * holdW) - 0.64f * holdW;
                    angles.yaw[i] += -side * 0.28f * holdW;
                    angles.roll[i] += -side * 0.07f * holdW;
                } else {
                    const float loadDamp = 1.0f - 0.40f * tr.heavy;
                    float swingMult = st.armSwingScale * loadDamp;
                    if (st.panicRunFlail && tr.runBlend > 0.10f)
                        swingMult *= (1.0f + 0.85f * tr.runBlend);
                    angles.pitch[i] *= swingMult;
                    angles.pitch[i] += st.armPitchBias - 0.14f * climbUp;
                    if (st.panicRunFlail && tr.runBlend > 0.15f)
                        angles.pitch[i] -=
                            0.28f * tr.runBlend * (0.5f + 0.5f * std::sin(2.0f * phaseRad + side));
                    angles.yaw[i] += -side * st.armYawInward;
                    const float flare =
                        st.armRollFlare - 0.05f * tr.heavy +
                        (st.panicRunFlail ? 0.16f * tr.runBlend : 0.0f) + 0.012f * breath;
                    angles.roll[i] += side * flare;
                }
            } else if (tr.faction == Faction::Liquidators && !in.act.hand[sd.socket].active) {
                angles.roll[i] += -side * 0.05f;
            }
        } else if (sd.partRole == FormRole::Support) {
            if (climbUp > 0.0f) {
                const float forwardSwing = std::fmax(0.0f, -side * cosP);
                const float liftKick = climbUp * (0.28f * forwardSwing + 0.08f) * amp;
                angles.pitch[i] -= liftKick;
                const float clearM = 0.055f * in.scale.H * climbUp * forwardSwing * amp;
                if (side > 0.0f) in.gait.footLiftL += clearM;
                else if (side < 0.0f) in.gait.footLiftR += clearM;
            }
        }
    }
}

void apply_lod0_leg_ik(const MacroGrid& grid, const GravityFrame& gf, FormId form,
                       const vec3& rootPos, PoseInput& in, JointAngles& angles) {
    if (form != FormId::Humanoid || !in.traits.grounded || in.act.body.active) return;
    const FormDef& fd = form_def(form);
    const float swing = clamp01(in.gait.amp) * 0.5f * kStepStrideOfHeight * in.scale.H *
                        std::cos(kTwoPi * in.gait.phase);
    const vec3 soleCenter = rootPos - in.frame.up * (0.5f * in.scale.H);

    float dhL = 0.0f;
    float dhR = 0.0f;
    float legLen = 0.45f * in.scale.H;
    std::uint16_t legIdxL = fd.count;
    std::uint16_t legIdxR = fd.count;

    for (std::uint16_t i = 0; i < fd.count; ++i) {
        const FormSegDef& sd = kFormSegs[fd.first + i];
        if (sd.partRole != FormRole::Support) continue;
        legLen = 2.0f * sd.sz * in.scale.H;
        const float side = sd.jy > 0.0f ? 1.0f : -1.0f;
        const float legScale = side > 0.0f ? in.gait.legScaleL : in.gait.legScaleR;
        const float footFwd = -side * swing * legScale;
        const vec3 footPos =
            soleCenter + in.frame.left * (sd.jy * in.scale.W) + in.frame.fwd * footFwd;
        const float dh = probe_foot_dh(grid, gf, in.frame.up, footPos);
        if (side > 0.0f) {
            dhL = dh;
            legIdxL = i;
        } else {
            dhR = dh;
            legIdxR = i;
        }
    }

    const float minDh = std::fmin(dhL, dhR);
    float pelvisDrop = 0.0f;
    if (minDh < -0.02f) {
        pelvisDrop = clampf(minDh * 0.65f, -0.16f, 0.0f);
        if (in.traits.isCamHost) pelvisDrop *= 0.25f;
        in.gait.pelvisLift += pelvisDrop;
    }

    if (legIdxL < fd.count) {
        float pitchDelta = 0.0f;
        float footLift = 0.0f;
        const float dxL = -swing * in.gait.legScaleL;
        solve_two_bone_leg_ik(legLen, dxL, dhL - pelvisDrop, pitchDelta, footLift);
        angles.pitch[legIdxL] += pitchDelta;
        in.gait.footLiftL = clampf(in.gait.footLiftL + footLift, 0.0f, 0.16f * in.scale.H);
    }
    if (legIdxR < fd.count) {
        float pitchDelta = 0.0f;
        float footLift = 0.0f;
        const float dxR = swing * in.gait.legScaleR;
        solve_two_bone_leg_ik(legLen, dxR, dhR - pelvisDrop, pitchDelta, footLift);
        angles.pitch[legIdxR] += pitchDelta;
        in.gait.footLiftR = clampf(in.gait.footLiftR + footLift, 0.0f, 0.16f * in.scale.H);
    }
}

void write_body_parts(Registry& reg, Entity e, FormId form, const PartPose* pose,
                      std::uint16_t n, BodyParts& bp) {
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
}

void pose_body_lod2(Registry& reg, const GravityFrame& gf, Entity e, const Transform& tr,
                    FormId form, const vec3& half, BodyPoseTick& out) {
    const Look* lk = reg.try_get<const Look>(e);
    const BodyScale scale = body_scale(gf, half);
    const BodyFrame frame = body_frame(gf, lk ? lk->dir : vec3{0.0f, 0.0f, 0.0f});
    GaitState gs{};
    if (const Gait* gt = reg.try_get<const Gait>(e)) {
        const float stride = kStepStrideOfHeight * scale.H;
        if (stride > 0.0f) {
            const float cycles = gt->metres / (2.0f * stride);
            gs.phase = cycles - std::floor(cycles);
        }
    }
    const GravityAffected* ga = reg.try_get<const GravityAffected>(e);
    const Velocity* vel = reg.try_get<const Velocity>(e);
    if (ga != nullptr && ga->grounded && vel != nullptr) {
        const float sp = length(steer_tangent(gf, vel->v.x, vel->v.y, vel->v.z));
        gs.amp = clamp01(sp / kWalkSpeedMps);
    }
    JointAngles zero{};
    PartPose pose[kMaxFormSegs];
    const std::uint16_t n = form_drive_pose(form, scale, frame, tr.pos, gs, zero, 0.0f, pose);
    BodyParts& bp = reg.get_or_emplace<BodyParts>(e);
    write_body_parts(reg, e, form, pose, n, bp);
    if (PoseDrive* dr = reg.try_get<PoseDrive>(e)) {
        dr->lastRootPos = tr.pos;
        dr->partsLod = 2u;
    }
    ++out.posed;
    out.parts += n;
}

void pose_body(Registry& reg, const NpcPool& pool, const MacroGrid& grid, const GravityFrame& gf,
               Entity e, const Transform& tr, FormId form, const vec3& half, std::uint64_t tick,
               bool isCamHost, std::uint8_t lod, BodyPoseTick& out) {
    PoseDrive* drive = reg.try_get<PoseDrive>(e);
    PoseInput in;
    pose_input(reg, pool, gf, e, form, half, tick, isCamHost, drive, in);
    const ItemId* held = in.held;
    PartPose pose[kMaxFormSegs];
    const FormDef& def = form_def(form);
    JointAngles angles{};
    if (drive != nullptr && drive->count == def.count) {
        angles = drive->at;
        apply_humanoid_motion_style(form, in, drive, tick, lod, angles);
    } else {
        form_pose_targets(form, in.scale, in.gait, in.act, angles);
        apply_reload_pose(form, in, angles);
        apply_humanoid_motion_style(form, in, drive, tick, lod, angles);
    }
    if (lod == 0u) apply_lod0_leg_ik(grid, gf, form, tr.pos, in, angles);

    float handKick[kMaxFormSockets]{};
    for (std::size_t r = 0; r < kPersonSlots; ++r) {
        if (held[r] == kInvalidItem) continue;
        const std::uint8_t socket = slot_seg(slot_of_row(r)).socket;
        if (socket < kMaxFormSockets)
            handKick[socket] = hand_recoil_kick(reg, e, socket, held[r], tick);
    }

    float flinchPitch = 0.0f;
    float flinchRoll = 0.0f;
    float flinchYaw = 0.0f;
    float headFlinchScale = 0.0f;
    if (const Offence* off = reg.try_get<const Offence>(e);
        off != nullptr && tick >= off->tick && tick - off->tick < kFlinchTicks) {
        const float elapsed = static_cast<float>(tick - off->tick) * kSimDt;
        const float env = flinch_envelope(elapsed);
        const float headEnv = elapsed > 0.016f ? flinch_envelope(elapsed - 0.016f) : env * 0.5f;
        if (env > 0.0f || headEnv > 0.0f) {
            const vec3 away = wrap_delta3(off->from, tr.pos, kWorldExtent);
            const vec3 flat = away - in.frame.up * dot(away, in.frame.up);
            const float fLen = length(flat);
            const vec3 dir = fLen > 1e-4f ? flat * (1.0f / fLen) : (in.frame.fwd * -1.0f);
            const float fwdDot = dot(dir, in.frame.fwd);
            const float leftDot = dot(dir, in.frame.left);
            flinchPitch = fwdDot * 0.30f * env;
            flinchRoll = -leftDot * 0.25f * env;
            flinchYaw = -leftDot * 0.24f * env;
            headFlinchScale = env > 1e-4f ? (headEnv / env) : 0.0f;
        }
    }

    for (std::uint16_t i = 0; i < def.count; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        const float side = sd.jy > 0.0f ? 1.0f : (sd.jy < 0.0f ? -1.0f : 0.0f);
        if (sd.partRole == FormRole::Grasp && sd.socket < kMaxFormSockets) {
            if (handKick[sd.socket] > 0.0f)
                angles.pitch[i] -= std::fmin(0.18f, 0.11f * handKick[sd.socket]);
            if (flinchRoll != 0.0f && side * flinchRoll < 0.0f) {
                angles.roll[i] += side * std::fabs(flinchRoll) * 0.85f;
                angles.pitch[i] -= std::fabs(flinchPitch) * 0.45f;
            }
        } else if (flinchPitch != 0.0f || flinchRoll != 0.0f) {
            if (sd.partRole == FormRole::Rigid) {
                angles.pitch[i] += flinchPitch;
                angles.roll[i] += flinchRoll;
                angles.yaw[i] += flinchYaw;
            } else if (sd.partRole == FormRole::Sense) {
                if (isCamHost) {
                    angles.pitch[i] += flinchPitch * 0.38f;
                } else {
                    angles.pitch[i] += flinchPitch * 0.85f * headFlinchScale;
                    angles.roll[i] += flinchRoll * 0.75f * headFlinchScale;
                    angles.yaw[i] += flinchYaw * 0.65f * headFlinchScale;
                }
            }
        }
    }

    const std::uint16_t n =
        form_drive_pose(form, in.scale, in.frame, tr.pos, in.gait, angles,
                        in.act.lookPitch, pose);
    BodyParts& bp = reg.get_or_emplace<BodyParts>(e);
    write_body_parts(reg, e, form, pose, n, bp);
    if (drive != nullptr) {
        drive->lastRootPos = tr.pos;
        drive->partsLod = lod;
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
        ++out.things;
    }
}

void update_drive_kinematics(PoseDrive& d, const PoseInput& in, const GravityFrame& gf,
                             const vec3& pos, const Velocity* vel, float stepDt) {
    const float yaw = frame_yaw_of(in.frame, gf);
    const vec3 vTan = vel != nullptr ? steer_tangent(gf, vel->v.x, vel->v.y, vel->v.z)
                                     : vec3{0.0f, 0.0f, 0.0f};
    if (d.hasHistory == 0u) {
        d.lastRootPos = pos;
        d.lastVel = vTan;
        d.lastYaw = yaw;
        d.smoothAmp = in.traits.rawAmp;
        d.smoothRoll = 0.0f;
        d.smoothLean = 0.0f;
        d.smoothClimb = in.traits.climbRate;
        d.hasHistory = 1u;
        return;
    }
    const float safeDt = std::fmax(stepDt, 1e-4f);
    const float dYaw = std::remainder(yaw - d.lastYaw, kTwoPi);
    const float yawRate = clampf(dYaw / safeDt, -7.5f, 7.5f);
    const vec3 accel = (vTan - d.lastVel) * (1.0f / safeDt);
    const float aFwd = clampf(dot(accel, in.frame.fwd), -10.0f, 10.0f);
    const float vLat = clampf(dot(vTan, in.frame.left), -6.0f, 6.0f);
    const FactionGaitStyle st = faction_gait_style(in.traits.faction);
    const float speedFrac = clamp01(in.traits.speed / kWalkSpeedMps);
    const float bankTarget =
        clampf((-0.052f * yawRate * (0.25f + 0.75f * speedFrac) - 0.028f * vLat) * st.bankScale,
               -0.22f, 0.22f);
    const float leanTarget = clampf(0.011f * aFwd, -0.11f, 0.14f);

    const float ampTau = in.traits.rawAmp > d.smoothAmp ? 0.085f : 0.135f;
    d.smoothAmp = smooth_exp(d.smoothAmp, in.traits.rawAmp, ampTau, safeDt);
    if (d.smoothAmp < 0.002f && in.traits.rawAmp == 0.0f) d.smoothAmp = 0.0f;
    d.smoothRoll = smooth_exp(d.smoothRoll, bankTarget, 0.10f, safeDt);
    d.smoothLean = smooth_exp(d.smoothLean, leanTarget, 0.11f, safeDt);
    d.smoothClimb = smooth_exp(d.smoothClimb, in.traits.climbRate, 0.085f, safeDt);
    d.lastVel = vTan;
    d.lastYaw = yaw;
}

bool drive_still(const PoseDrive& d, const JointAngles& target) {
    for (std::uint8_t i = 0; i < d.count; ++i)
        if (d.at.pitch[i] != target.pitch[i] || d.at.yaw[i] != target.yaw[i] ||
            d.at.roll[i] != target.roll[i] || d.rate.pitch[i] != 0.0f ||
            d.rate.yaw[i] != 0.0f || d.rate.roll[i] != 0.0f)
            return false;
    return true;
}

}

PoseDriveTick pose_drive_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                              LayerId layer, std::uint64_t tick, float dt) {
    PoseDriveTick out;
    if (!stack.valid(layer) || !(dt > 0.0f)) return out;
    const GravityFrame gf = steer_frame_of(&stack.layer(layer).gravity());
    const CameraFocus focus = find_camera_focus(reg, layer);
    (void)reg.storage<PoseDrive>();
    auto view = reg.view<const BodyPlan, const Transform, const AABB>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer || reg.all_of<Corpse>(e)) continue;
        const bool hasParts = reg.all_of<BodyParts>(e);
        const std::uint8_t lod = classify_lod(reg, focus, e, tr.pos, tick, hasParts);
        PoseDrive* existing = reg.try_get<PoseDrive>(e);
        const bool lodPromoted = existing != nullptr && lod < existing->lod;
        if (lod == 2u && existing != nullptr) {
            existing->lod = 2u;
            continue;
        }
        const std::uint32_t entKey = static_cast<std::uint32_t>(entt::to_integral(e));
        float stepDt = dt;
        if (lod == 1u && existing != nullptr && !lodPromoted) {
            if (((entKey + static_cast<std::uint32_t>(tick)) & 3u) != 0u) continue;
            stepDt = dt * 4.0f;
        }

        const FormId form = view.get<const BodyPlan>(e).form;
        const FormDef& def = form_def(form);
        PoseDrive& d = existing != nullptr ? *existing : reg.get_or_emplace<PoseDrive>(e);
        PoseInput in;
        pose_input(reg, pool, gf, e, form, view.get<const AABB>(e).half, tick,
                   e == focus.host, &d, in);
        update_drive_kinematics(d, in, gf, tr.pos, reg.try_get<const Velocity>(e), stepDt);
        in.gait.amp = d.smoothAmp;

        JointAngles target;
        form_pose_targets(form, in.scale, in.gait, in.act, target);
        apply_reload_pose(form, in, target);
        if (d.count != def.count) {
            d.at = target;
            d.rate = JointAngles{};
            d.count = static_cast<std::uint8_t>(def.count);
            d.lod = lod;
            continue;
        }
        if (drive_still(d, target)) {
            d.lod = lod;
            continue;
        }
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
                d.at.roll[i] = target.roll[i];
                d.rate.pitch[i] = 0.0f;
                d.rate.yaw[i] = 0.0f;
                d.rate.roll[i] = 0.0f;
                continue;
            }
            const float accel = force / inertiaOverLever;
            const float vMax = kMotorSpeedMps / lever;
            motor_follow(target.pitch[i], accel, vMax, stepDt, d.at.pitch[i], d.rate.pitch[i]);
            motor_follow(target.yaw[i], accel, vMax, stepDt, d.at.yaw[i], d.rate.yaw[i]);
            motor_follow(target.roll[i], accel, vMax, stepDt, d.at.roll[i], d.rate.roll[i]);
        }
        d.lod = lod;
    }
    return out;
}

BodyPoseTick body_parts_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                             LayerId layer, std::uint64_t tick) {
    BodyPoseTick out;
    if (!stack.valid(layer)) return out;
    const World& world = stack.layer(layer);
    const GravityFrame gf = steer_frame_of(&world.gravity());
    const MacroGrid& grid = world.grid();
    const CameraFocus focus = find_camera_focus(reg, layer);
    (void)reg.storage<BodyParts>();
    auto view = reg.view<const BodyPlan, const Transform, const AABB>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer || reg.all_of<Corpse>(e)) continue;
        const bool hasParts = reg.all_of<BodyParts>(e);
        const std::uint8_t lod = classify_lod(reg, focus, e, tr.pos, tick, hasParts);
        const std::uint32_t entKey = static_cast<std::uint32_t>(entt::to_integral(e));
        PoseDrive* dr = reg.try_get<PoseDrive>(e);
        const bool lodPromoted = dr != nullptr && lod < dr->partsLod;

        if (lod == 2u) {
            if (((entKey + static_cast<std::uint32_t>(tick)) & 15u) != 0u) continue;
            pose_body_lod2(reg, gf, e, tr, view.get<const BodyPlan>(e).form,
                           view.get<const AABB>(e).half, out);
            continue;
        }
        if (lod == 1u && !lodPromoted &&
            ((entKey + static_cast<std::uint32_t>(tick)) & 3u) != 0u) {
            if (dr != nullptr) {
                const vec3 delta = tr.pos - dr->lastRootPos;
                if (dot(delta, delta) > 1e-10f) {
                    BodyParts& bp = reg.get<BodyParts>(e);
                    for (std::uint8_t i = 0; i < bp.count; ++i) bp.part[i].pos += delta;
                    dr->lastRootPos = tr.pos;
                }
            }
            continue;
        }
        pose_body(reg, pool, grid, gf, e, tr, view.get<const BodyPlan>(e).form,
                  view.get<const AABB>(e).half, tick, e == focus.host, lod, out);
    }
    return out;
}

BodyPoseTick body_carriers_step(Registry& reg, const NpcPool& pool, const LevelStack& stack,
                                LayerId layer, std::uint64_t tick) {
    BodyPoseTick out;
    if (!stack.valid(layer)) return out;
    const World& world = stack.layer(layer);
    const GravityFrame gf = steer_frame_of(&world.gravity());
    const MacroGrid& grid = world.grid();
    const CameraFocus focus = find_camera_focus(reg, layer);
    (void)reg.storage<BodyParts>();
    auto view = reg.view<const AnchorLoad, const BodyPlan, const Transform, const AABB>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer || view.get<const AnchorLoad>(e).nodes == 0u ||
            reg.all_of<Corpse>(e))
            continue;
        pose_body(reg, pool, grid, gf, e, tr, view.get<const BodyPlan>(e).form,
                  view.get<const AABB>(e).half, tick, e == focus.host, 0u, out);
    }
    return out;
}

}
