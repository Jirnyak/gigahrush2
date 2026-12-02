#pragma once
#include <cstdint>

#include "core/math.h"
#include "ecs/mesh_catalog.h"
#include "ecs/registry.h"
#include "world/level_stack.h"

namespace giga {

// Position in world units, plus which level-stack layer (W) the entity is on.
struct Transform {
    vec3 pos{0, 0, 0};
    LayerId layer = 0;
};

struct Velocity {
    vec3 v{0, 0, 0};
};

// Axis-aligned bounding box, expressed as half-extents around Transform::pos.
struct AABB {
    vec3 half{0.4f, 0.4f, 0.9f};
};

struct Mass {
    float kg = 70.0f;
};

struct Impact {
    float speed = 0.0f;
};

// Marks an entity as subject to the layer's gravity field.
struct GravityAffected {
    float scale = 1.0f;   // multiplier on the gravity vector
    bool grounded = false; // set by the physics system each step
};

// Jump parameters + request. Set `wants_jump` from input; the physics system
// consumes it when grounded and applies `impulse` along -gravity.
struct Jump {
    float impulse = 5.0f;
    bool wants_jump = false;
};

struct Climb {
    float legs = 0.0f;       // Н — сила ног против веса
    float grip = 0.0f;       // Н — сила хвата против веса
    float drive = 0.0f;      // м/с — своя скорость замысла на тик; 0 — замысла нет
    float rate = 0.0f;       // ФИЗИКА: м/с подъёма в этом тике; 0 — не поднималось
    bool up = false;         // замысел — шаг нава вдоль «вверх»
    bool hit = false;        // ФИЗИКА: прошлый подшаг ударился в мир по касательной
    bool pressed = false;    // ФИЗИКА: удар — упор (мир съел больше половины хода)
    bool rising = false;     // ФИЗИКА: прошлый подшаг поднимался
    std::uint8_t ledge = 0;  // ФИЗИКА: атомов подъёма до края у этого удара; 0 — края нет
    float pace = 1.0f;
    float run = 1.0f;
};

// Attach to the entity that should drive the view. Only one is expected to be
// active; the camera system picks the first it finds.
struct CameraTag {
    float yaw = 0.0f;    // radians, around world +Z (up)
    float pitch = 0.0f;  // radians, clamped to +/- ~89 deg
    float fovY = 1.2f;   // radians
    vec3 eyeOffset{0, 0, 0.7f}; // eye relative to Transform::pos
};

// Attach to make an entity respond to input. The input layer writes movement
// intent here; the controller system turns it into velocity.
struct Controller {
    float moveSpeed = 0.0f;
    // Movement intent in the entity's local frame (forward/right/up), each in
    // [-1, 1]. Populated by the input layer every frame.
    vec3 wishDir{0, 0, 0};
    bool fly = false; // true = 6DoF free-cam; false = walk + gravity
    bool run = false; // замысел бега от ввода (Shift); шаг — по умолчанию
};

struct SelfIntegrating {};

struct NoClip {};

struct Renderable {
    vec3 color{0.80f, 0.80f, 0.82f};
    std::uint16_t mesh = kMeshNone;
    std::uint16_t layer = 0; // слой атласа вида (И5в: часть трупа), 0 — `color`
};

struct RigidBody {
    quat q{};                    // ориентация (единичный кватернион)
    vec3 w{0.0f, 0.0f, 0.0f};    // угловая скорость, рад/с, мировой фрейм
    float radius = 0.3f;         // коллизионная сфера БЕЗ ContactForm; с ней —
                                 // радиус ограничивающей сферы (брод-фаза)
    float invMass = 1.0f;        // 1/кг
    float invInertia = 1.0f;     // 1/(кг·м²), скаляр (диагональный тензор —
    float restitution = 0.3f;    // отскок 0..1 (порог в ядре гасит дребезг)
    float friction = 0.5f;       // Кулон μ — он же раскручивает качение
    std::uint8_t sleepTicks = 0; // подряд тихих тиков с контактом
    bool asleep = false;         // спит: v=w=0, интегратор пропускает;
                                 // будится записью Velocity извне и линком
    bool touchedTick = false;    // ТРАНЗИТ: был контакт с миром в этом тике
    bool suspended = false;
    std::uint8_t quietTicks = 0;
    bool suspendVote = false;
    std::uint32_t chain = 0;
};

static_assert(sizeof(RigidBody) == 60,
              "раскладка RigidBody поехала: вывод выше (48 Б чисел + 4 Б "
              "флагов + 4 Б метки цепи = 56, из них один байт был "
              "выравниванием) стал ложью. Если поле добавлено сознательно — "
              "перепиши ВЫВОД вместе с числом, а не число вместо вывода");
static_assert(alignof(RigidBody) == 4,
              "в RigidBody нет ни одного 8-байтного члена — выравнивание 4; "
              "появился double/указатель — цена структуры выросла на padding, "
              "и это надо увидеть здесь, а не в профиле памяти");

inline constexpr int kMaxContactSpheres = 14;

struct ContactForm {
    std::uint8_t count = 0;
    vec3 off[kMaxContactSpheres]{};  // офсеты в ФРЕЙМЕ ТЕЛА
    float r[kMaxContactSpheres]{};   // радиусы контактных сфер
};

struct CarriedBy {
    Entity carrier = entt::null;
    vec3 offset{0.0f, 0.0f, 0.0f};
    std::uint8_t hand = 0;
};

struct JointLink {
    Entity a = entt::null;
    Entity b = entt::null;            // entt::null = мировой якорь
    vec3 anchorA{0.0f, 0.0f, 0.0f};   // фрейм тела a
    vec3 anchorB{0.0f, 0.0f, 0.0f};   // фрейм тела b, либо мировая точка
    float restLen = 0.0f;             // покойная длина, м; 0 = ШАРНИР —
    bool rope = false;                // true: только тянет
};

inline constexpr std::uint8_t kMaxBodyParts = 8;
struct BodyPart {
    vec3 pos{0.0f, 0.0f, 0.0f};
    quat q{};
    vec3 half{0.0f, 0.0f, 0.0f}; // в осях части; у сферы (r, r, r)
    std::uint16_t mesh = kMeshBox;
    std::uint16_t layer = 0;      // слой атласа вида (И5в), 0 — цвет Renderable
};
struct BodyParts {
    std::uint8_t count = 0;
    BodyPart part[kMaxBodyParts]{};
};

inline constexpr std::uint8_t kNoSilhouette = 0xFFu;
struct Appearance {
    std::uint8_t silhouette = kNoSilhouette; // нет — части рисуются примитивами плана
    // ВХОДЫ записи (их же везёт сейв трупа).
    std::uint8_t sex = 0;       // NpcSex
    std::uint8_t age = 0;       // лет
    std::uint8_t faction = 0;   // номер Faction
    std::uint32_t seed = 0;     // id записи — зерно выбора и палитры
    // ПРОИЗВОДНЫЕ (строки look_rules.csv): слои атласа вида, 1.., 0 — нет.
    std::uint16_t outfitLayer = 0;
    std::uint16_t hairLayer = 0;
    std::uint16_t headMesh = kMeshNone; // вариант головы; нет — меш сегмента
};

struct MoveLock {
    std::uint64_t until = 0; // не ходит, пока tick < until
};
struct ActLock {
    std::uint64_t until = 0; // не действует, пока tick < until
};
template <class Lock>
inline void lock_until(Registry& reg, Entity e, std::uint64_t until) {
    Lock& l = reg.get_or_emplace<Lock>(e);
    if (until > l.until) l.until = until;
}
template <class Lock>
inline bool locked_now(const Registry& reg, Entity e, std::uint64_t tick) {
    const Lock* l = reg.try_get<const Lock>(e);
    return l != nullptr && tick < l->until;
}

struct StaticPropTag {};
struct DynamicBodyTag {};
struct PropMeshTag {};

} // namespace giga

#include "core/row_law.h"

GIGA_ROW(giga::Transform);
GIGA_ROW(giga::Velocity);
GIGA_ROW(giga::AABB);
GIGA_ROW(giga::Mass);
GIGA_ROW(giga::Impact);
GIGA_ROW(giga::GravityAffected);
GIGA_ROW(giga::Jump);
GIGA_ROW(giga::Climb);
GIGA_ROW(giga::CameraTag);
GIGA_ROW(giga::Controller);
GIGA_ROW(giga::SelfIntegrating);
GIGA_ROW(giga::NoClip);
GIGA_ROW(giga::Renderable);
GIGA_ROW(giga::RigidBody);
GIGA_ROW(giga::ContactForm);
GIGA_ROW(giga::CarriedBy);
GIGA_ROW(giga::JointLink);
GIGA_ROW(giga::BodyPart);
GIGA_ROW(giga::BodyParts);
GIGA_ROW(giga::Appearance);
GIGA_ROW(giga::MoveLock);
GIGA_ROW(giga::ActLock);
GIGA_ROW(giga::StaticPropTag);
GIGA_ROW(giga::DynamicBodyTag);
GIGA_ROW(giga::PropMeshTag);
