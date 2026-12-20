#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/action.h"
#include "game/equip_slot.h"
#include "game/pose_table.h"
#include "game/prop_form_table.h"
#include "sim/anchor.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga::game {

struct BodyFrame {
    vec3 fwd{1.0f, 0.0f, 0.0f};
    vec3 left{0.0f, 1.0f, 0.0f};
    vec3 up{0.0f, 0.0f, 1.0f};
};

BodyFrame body_frame(const GravityFrame& g, vec3 look);

quat body_frame_quat(const BodyFrame& f);

struct BodyScale {
    float W = 0.0f;
    float H = 0.0f;
};
BodyScale body_scale(const GravityFrame& g, vec3 bodyHalf);

struct PartPose {
    vec3 pos{0.0f, 0.0f, 0.0f};
    quat q{};
    vec3 half{0.0f, 0.0f, 0.0f};
};

struct PartJoint {
    vec3 inPart{0.0f, 0.0f, 0.0f};
    vec3 inParent{0.0f, 0.0f, 0.0f};
};
PartJoint form_part_joint(FormId form, BodyScale s, std::uint16_t seg);

inline constexpr std::uint8_t form_role_seg(FormId form, FormRole role) {
    const FormDef& def = kFormTable[static_cast<std::size_t>(form) < kFormCount
                                        ? static_cast<std::size_t>(form) : 0u];
    for (std::uint16_t i = 0; i < def.count; ++i)
        if (kFormSegs[def.first + i].partRole == role) return static_cast<std::uint8_t>(i);
    return 0;
}

struct GaitState {
    float phase = 0.0f;
    float amp = 0.0f;
    float legScaleL = 1.0f;
    float legScaleR = 1.0f;
    float pelvisLift = 0.0f;
    float footLiftL = 0.0f;
    float footLiftR = 0.0f;
    bool headFree = false;
};

struct SlotPoseInput {
    bool active = false;
    ActionId action = 0;
    std::uint16_t phaseE3 = 1000u;
};

struct ActingPoseState {
    SlotPoseInput hand[kMaxFormSockets];
    SlotPoseInput body;
    const PoseDef* hold[kMaxFormSockets] = {};
    float lookPitch = 0.0f;
};

const PoseDef& action_pose_def(ActionId id);
const PoseDef& verb_pose_def(VerbId v);
const PoseDef& carry_pose_def(PoseId p);

struct JointAngles {
    float pitch[kMaxFormSegs]{};
    float yaw[kMaxFormSegs]{};
    float roll[kMaxFormSegs]{};
};

void form_pose_targets(FormId form, BodyScale s, const GaitState& g, const ActingPoseState& act,
                       JointAngles& out);

struct PoseDrive {
    JointAngles at;
    JointAngles rate;
    vec3 lastRootPos{0.0f, 0.0f, 0.0f};
    vec3 lastVel{0.0f, 0.0f, 0.0f};
    float lastYaw = 0.0f;
    float smoothAmp = 0.0f;
    float smoothRoll = 0.0f;
    float smoothLean = 0.0f;
    float smoothClimb = 0.0f;
    std::uint8_t count = 0;
    std::uint8_t lod = 0;
    std::uint8_t partsLod = 0;
    std::uint8_t hasHistory = 0;
};

std::uint16_t form_drive_pose(FormId form, BodyScale s, const BodyFrame& f, vec3 rootPos,
                              const GaitState& g, const JointAngles& at, float lookPitch,
                              PartPose* out);

struct Gait {
    float metres = 0.0f;
    float stepAtMetres = 0.0f;
};

struct BodyPlan {
    FormId form = FormId::Humanoid;
};

inline constexpr float kFleshRestitution = 0.05f;
inline constexpr float kFleshFriction = 0.8f;

struct BodySegment {
    Entity root = entt::null;
};

std::uint32_t spawn_form_segments(Registry& reg, Entity root, FormId form,
                                  vec3 bodyHalf, float totalKg,
                                  float restitution, float friction,
                                  const GravityFrame& gf, vec3 look);

void destroy_body_segments(Registry& reg, const std::vector<Entity>& roots);

BodyFrame carrier_frame(const Registry& reg, Entity carrier,
                        const GravityFrame& gf);

bool body_slot_frame(const Registry& reg, Entity e, const GravityFrame& gf, EquipSlot slot,
                     Frame& out);

std::uint8_t body_hand_node(const Registry& reg, Entity e, int hand);
std::uint8_t body_sense_node(const Registry& reg, Entity e);

Entity carry_nearest_body(Registry& reg, Entity carrier, const GravityFrame& gf,
                          float reachM, std::uint8_t freeHands = 0x3, float forceN = 0.0f);

std::uint32_t drop_carried(Registry& reg, Entity carrier, const vec3& forward,
                           float throwSpeed, int hand = -1);

std::uint32_t attachment_reaper_step(Registry& reg);

}
