#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/action.h"
#include "game/equip_slot.h"
#include "game/prop_form_table.h"
#include "sim/anchor.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga::game {

// Три ортонормальные оси тела в мировых координатах.
struct BodyFrame {
    vec3 fwd{1.0f, 0.0f, 0.0f};
    vec3 left{0.0f, 1.0f, 0.0f};
    vec3 up{0.0f, 0.0f, 1.0f};
};

BodyFrame body_frame(const GravityFrame& g, vec3 look);

// Поворот, кладущий оси части (x, y, z) на оси кадра (перёд, лево, верх).
quat body_frame_quat(const BodyFrame& f);

// Масштаб долей формы: H — рост вдоль оси гравитации, W — поперечник
// (большая из двух касательных полуосей силуэта, ×2).
struct BodyScale {
    float W = 0.0f;
    float H = 0.0f;
};
BodyScale body_scale(const GravityFrame& g, vec3 bodyHalf);

// Поза одной части. `half` — в осях самой части; у сферы (r, r, r).
struct PartPose {
    vec3 pos{0.0f, 0.0f, 0.0f};
    quat q{};
    vec3 half{0.0f, 0.0f, 0.0f};
};

std::uint16_t form_rest_pose(FormId form, BodyScale s, const BodyFrame& f,
                             vec3 rootPos, PartPose* out);

struct PartJoint {
    vec3 inPart{0.0f, 0.0f, 0.0f};    // в осях самой части (якорь a связи)
    vec3 inParent{0.0f, 0.0f, 0.0f};  // в осях родителя (якорь b связи)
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
    float phase = 0.0f; // 0..1 — цикл из ДВУХ шагов (левая и правая нога)
    float amp = 0.0f;   // 0..1 — доля пешей скорости; 0 = поза покоя ровно
};

// Угол размаха (рад) формы: asin(½·kStepStrideOfHeight / длина ноги в долях
// роста). Ноги в форме нет — ноль: размахивать нечем.
float gait_swing_max(FormId form);

std::uint16_t form_gait_pose(FormId form, BodyScale s, const BodyFrame& f,
                             vec3 rootPos, const GaitState& g, PartPose* out);

enum class PoseMotion : std::uint8_t {
    Hold = 0, // плавный вход на ключевую позу и возврат к покою/походке
    Cycle,    // огибающая + периодическое движение (еда, питьё, работа, сон)
    Strike,   // замах назад -> удар/бросок вперёд -> плавный возврат
};

struct ActionPoseDef {
    float torsoPitch = 0.0f; // рад, + наклон вперёд вокруг оси left
    float headPitch = 0.0f;  // рад, + кивок вниз вокруг оси left
    float armPitch = 0.0f;   // рад, - подъём руки вперёд/вверх вокруг left
    float armInward = 0.0f;  // рад, сведение кистей к центру тела вокруг up
    float legPitch = 0.0f;   // рад, - подгиб вперёд / + отвод ноги назад
    float cycleAmp = 0.0f;   // амплитуда колебания руки (рад) для Cycle
    float cycleFreq = 0.0f;  // число колебаний за окно
    PoseMotion motion = PoseMotion::Hold;
    std::uint8_t bothArms = 1; // 1 = обе руки, 0 = ведущая рука + противовес
    std::uint8_t aim = 0;
};

struct SlotPoseInput {
    bool active = false;
    ActionId action = 0;
    std::uint16_t phaseE3 = 1000u;
};

struct ActingPoseState {
    SlotPoseInput handL;
    SlotPoseInput handR;
    SlotPoseInput body;
    const ActionPoseDef* carryL = nullptr;
    const ActionPoseDef* carryR = nullptr;
    float lookPitch = 0.0f;
};

// Табличное описание позы действия и глагола (O(1) чтение).
const ActionPoseDef& action_pose_def(ActionId id);
const ActionPoseDef& verb_pose_def(VerbId v);
const ActionPoseDef* carry_pose_def(ActPose p);

// Поза с наложением активных окон `Acting` поверх походки/покоя; сохраняет
// точное замыкание всех шарниров формы (`form_part_joint`).
std::uint16_t form_action_pose(FormId form, BodyScale s, const BodyFrame& f,
                               vec3 rootPos, const GaitState& g,
                               const ActingPoseState& act, PartPose* out);

// Поза для произвольного глагола словаря (`work`, `craft`, `heal` и т.д.)
// при фазе окна `phaseE3` (`0..1000`).
std::uint16_t form_verb_pose(FormId form, BodyScale s, const BodyFrame& f,
                             vec3 rootPos, const GaitState& g, VerbId verb,
                             std::uint16_t phaseE3, PartPose* out);

struct Gait {
    float metres = 0.0f;
    float stepAtMetres = 0.0f;
};

struct BodyPlan {
    FormId form = FormId::Humanoid;
};

inline constexpr float kFleshRestitution = 0.05f;
inline constexpr float kFleshFriction = 0.8f;

// Сегмент чужого корня: сущность-сегмент И сущность-линк несут этот маркер,
// чтобы уборка корня (ребилд трупов при загрузке этажа) забирала всё тело.
struct BodySegment {
    Entity root = entt::null;
};

std::uint32_t spawn_form_segments(Registry& reg, Entity root, FormId form,
                                  vec3 bodyHalf, float totalKg,
                                  float restitution, float friction,
                                  const GravityFrame& gf, vec3 look);

// Убрать сегменты и линки, чьи корни в списке (вызвать ДО destroy корней).
void destroy_body_segments(Registry& reg, const std::vector<Entity>& roots);

BodyFrame carrier_frame(const Registry& reg, Entity carrier,
                        const GravityFrame& gf);

Frame form_socket_frame(FormId form, BodyScale s, std::uint16_t seg);

bool body_slot_frame(const Registry& reg, Entity e, const GravityFrame& gf, EquipSlot slot,
                     Frame& out);

std::uint8_t body_hand_node(const Registry& reg, Entity e, int hand);
std::uint8_t body_sense_node(const Registry& reg, Entity e);

Entity carry_nearest_body(Registry& reg, Entity carrier, const GravityFrame& gf,
                          float reachM, std::uint8_t freeHands = 0x3, float forceN = 0.0f);

std::uint32_t drop_carried(Registry& reg, Entity carrier, const vec3& forward,
                           float throwSpeed, int hand = -1);

std::uint32_t attachment_reaper_step(Registry& reg);

} // namespace giga::game
