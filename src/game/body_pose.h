#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "core/math.h"
#include "core/row_law.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/action.h"
#include "game/equip_slot.h"
#include "game/pose_table.h"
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

// Рысканье хранит поворот тела held: взгляд у полюса его не несёт, и взятое с вектора крутило бы тело
BodyFrame body_frame(const GravityFrame& g, vec3 look, const quat& held);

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

struct PartJoint {
    // в осях самой части (якорь a связи)
    vec3 inPart{0.0f, 0.0f, 0.0f};
    // в осях родителя (якорь b связи)
    vec3 inParent{0.0f, 0.0f, 0.0f};
    // м² — момент инерции части вокруг сустава на килограмм части, тот же, что у звена решателя
    float spin = 0.0f;
};
PartJoint form_part_joint(FormId form, BodyScale s, std::uint16_t seg);

inline constexpr std::uint8_t kNoSeg = 0xFFu;
inline std::uint8_t form_organ_seg(FormId form, FormOrgan organ, std::uint8_t nth) {
    const FormDef& def = form_def(form);
    for (std::uint16_t i = 0; i < def.count; ++i)
        if ((kFormSegs[def.first + i].organ & static_cast<std::uint8_t>(organ)) != 0u && nth-- == 0u)
            return static_cast<std::uint8_t>(i);
    return kNoSeg;
}

struct GaitState {
    // 0..1 — цикл из ДВУХ шагов (левая и правая нога)
    float phase = 0.0f;
    // 0..1 — доля пешей скорости; 0 = поза покоя ровно
    float amp = 0.0f;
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
const PoseDef& carry_pose_def(PoseId p);

struct FormWish {
    // поворот части в осях тела, каждый сустав внутри своего размаха
    quat q[kMaxFormSegs];
    // рад — наклон, которым часть ведут взгляд и шаг; он уже в q
    float lead[kMaxFormSegs]{};
};

void form_pose_targets(FormId form, BodyScale s, const GaitState& g, const ActingPoseState& act,
                       FormWish& out);

std::uint16_t form_drive_pose(FormId form, BodyScale s, const quat& body, vec3 rootPos,
                              const quat* q, PartPose* out);

struct Gait {
    float metres = 0.0f;
    // м/с шага в этот тик; толчок смертельного удара сюда не входит
    float mps = 0.0f;
    float stepAtMetres = 0.0f;
};

struct BodyPlan {
    FormId form = FormId::Humanoid;
};

struct BodySegment {
    BodyScale scale;
    // Масса целого тела, а не звена: взятая за массу звена, она утяжелит его в 1/massFrac раз
    float kg = 0.0f;
    FormId form = FormId::Humanoid;
    std::uint8_t seg = 0;
    std::uint8_t zero = 0;
};

struct FormBodyRow {
    BodyScale scale;
    // Масса целого тела: оторванная часть весит свою долю от неё, а не от суммы оставшихся звеньев
    float kg = 0.0f;
    vec3 colour{};
    std::uint32_t lookSeed = 0;
    FormId form = FormId::Humanoid;
    std::uint8_t top = 0;
    // строка kLookRows; без неё умерший сменил бы лицо
    std::uint8_t hair = 0;
    std::uint8_t silhouette = kNoSilhouette;
    std::uint8_t sex = 0;
    std::uint8_t age = 0;
    std::uint8_t faction = 0;
};

// Части встают по at[сегмент], nullptr — части нет; с root at не читается: форму берёт живое тело root
Entity spawn_form_segments(Registry& reg, LayerId layer, const FormBodyRow& body,
                           std::span<const BodyState* const> at, Entity root = entt::null);

bool root_take_segment(Registry& reg, Entity root);

BodyFrame carrier_frame(const Registry& reg, Entity carrier,
                        const GravityFrame& gf);

bool body_slot_frame(const Registry& reg, Entity e, const GravityFrame& gf, EquipSlot slot,
                     Frame& out);

std::uint8_t body_hand_node(const Registry& reg, Entity e, int hand);
// Кадр nth-го органа в мире: перёд — ось x сегмента, куда бы его ни повернуло; нет органа — false
bool body_organ(const Registry& reg, Entity e, FormOrgan organ, std::uint8_t nth, Frame& out);
Frame body_sight(const Registry& reg, Entity e);

Entity carry_nearest_body(Registry& reg, Entity carrier, const GravityFrame& gf,
                          float reachM, std::uint8_t freeHands, float forceN);

std::uint32_t drop_carried(Registry& reg, Entity carrier, const vec3& forward,
                           float throwSpeed, int hand = -1);


}

GIGA_ROW_BYTES(giga::game::BodySegment, 8 + 4 + 2 + 1 + 1);
GIGA_ROW_BYTES(giga::game::FormBodyRow, 8 + 4 + 12 + 4 + 2 + 1 + 1 + 4);
