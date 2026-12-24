#pragma once
#include <cstdint>

#include "core/math.h"
#include "ecs/mesh_catalog.h"
#include "ecs/registry.h"
#include "world/level_stack.h"

namespace giga {

struct Transform {
    vec3 pos{0, 0, 0};
    LayerId layer = 0;
    quat q{};
};

struct Velocity {
    vec3 v{0, 0, 0};
};

// Axis-aligned bounding box, expressed as half-extents around Transform::pos.
struct AABB {
    vec3 half{0.4f, 0.4f, 0.9f};
};

// kg = тело + ноша: encumbrance_step переписывает его, ставить руками бесполезно
struct Mass {
    float kg = 70.0f;
    float load = 0.0f;
};

struct Impact {
    float speed = 0.0f;
    float kg = 0.0f;
    float matSpeed = 0.0f;
    float matKg = 0.0f;
    vec3 at{0, 0, 0};
    CellType mat = kCellAir;
};

struct Motor {
    vec3 want{0.0f, 0.0f, 0.0f};
    float accel = 0.0f;
    // м/с — предел мотора: до этой скорости он разгоняет тело и гасит касание; пишет ведение
    float top = 0.0f;
    // м — рост тела: с этой высоты оно гасит падение своим весом; пишет ведение
    float stroke = 0.0f;
    // м/с — предел хода вверх по грани выше ступеньки; 0 — тело не лазает; пишет ведение
    float climb = 0.0f;
};

struct GravityAffected {
    float scale = 1.0f;
    bool grounded = false;
};

struct Look {
    vec3 dir{1.0f, 0.0f, 0.0f};
};

struct SelfIntegrating {};

struct NoClip {};

struct Renderable {
    vec3 color{0.80f, 0.80f, 0.82f};
    std::uint16_t mesh = kMeshNone;
    // слой атласа вида (И5в: часть трупа), 0 — `color`
    std::uint16_t layer = 0;
};

struct RigidBody {
    // угловая скорость, рад/с, мировой фрейм
    vec3 w{0.0f, 0.0f, 0.0f};
    // коллизионная сфера БЕЗ ContactForm; с ней — радиус ограничивающей сферы
    float radius = 0.3f;
    // 1/кг
    float invMass = 1.0f;
    // 1/(кг·м²), скаляр
    float invInertia = 1.0f;
    // отскок 0..1 (порог в ядре гасит дребезг)
    float restitution = 0.3f;
    // Кулон μ — он же раскручивает качение
    float friction = 0.5f;
    // подряд тихих тиков с контактом
    std::uint8_t sleepTicks = 0;
    // спит: v=w=0, интегратор пропускает; будит запись Velocity извне и линк
    bool asleep = false;
    // ТРАНЗИТ: был контакт с миром в этом тике
    bool touchedTick = false;
    // ТРАНЗИТ: не хватило очереди в этом тике — решатель звено пропускает, скорость остаётся при нём
    bool waits = false;
    // Корень цепи суставов + 1, 0 — вне цепей; тела одной цепи друг с другом не сталкиваются
    std::uint32_t chain = 0;
};

// 12 w + 5×4 чисел = 32; флаги 32..35, chain 36..39 = 40 Б
static_assert(sizeof(RigidBody) == 40,
              "раскладка RigidBody поехала: вывод выше (32 Б чисел + 4 Б "
              "флагов + 4 Б метки цепи) стал ложью. Если "
              "поле добавлено сознательно — перепиши ВЫВОД вместе с числом, а "
              "не число вместо вывода");
inline Entity chain_top(Entity e, const RigidBody& rb) {
    return rb.chain != 0u ? static_cast<Entity>(rb.chain - 1u) : e;
}

static_assert(alignof(RigidBody) == 4,
              "в RigidBody нет ни одного 8-байтного члена — выравнивание 4; "
              "появился double/указатель — цена структуры выросла на padding, "
              "и это надо увидеть здесь, а не в профиле памяти");

struct BodyState {
    vec3 pos{0.0f, 0.0f, 0.0f};
    quat q{};
    vec3 v{0.0f, 0.0f, 0.0f};
    vec3 w{0.0f, 0.0f, 0.0f};
};

// 8 углов + 6 центров граней бокса (form_from_box) — самый жирный примитив словаря
inline constexpr int kMaxContactSpheres = 14;

struct ContactForm {
    std::uint8_t count = 0;
    // офсеты в ФРЕЙМЕ ТЕЛА
    vec3 off[kMaxContactSpheres]{};
    float r[kMaxContactSpheres]{};
};

struct Anchor {
    Entity to = entt::null;
    // часть BodyParts носителя; 0 — сам носитель
    std::uint8_t node = 0;
    // кадр объекта в кадре узла
    Frame local;
    // цель в мире, пишет anchor_step
    Frame at;
    // Н — предел силы мотора; 0 — объект стоит в цели жёстко
    float force = 0.0f;
    // м — дальше этой дальности от центра носителя мотор ношу не держит; пишет берущий
    float reach = 0.0f;
};

struct AnchorLoad {
    // бит узла носителя, на котором что-то висит
    std::uint32_t nodes = 0;
};

struct JointLink {
    Entity a = entt::null;
    Entity b = entt::null;
    // фрейм тела a
    vec3 anchorA{0.0f, 0.0f, 0.0f};
    // фрейм тела b
    vec3 anchorB{0.0f, 0.0f, 0.0f};
    // середина размаха: поворот a в осях b
    quat rest{};
    // край размаха от середины, рад
    float bend = 0.0f;
    // Н·м — мотор гасит вращение звеньев друг против друга моментом не больше этого
    float hold = 0.0f;
};

// Ёмкость ≥ сегменты самой длинной формы + её гнёзда; сверка — static_assert в game/body_pose.cpp
inline constexpr std::uint8_t kMaxBodyParts = 32;
struct BodyPart {
    vec3 pos{0.0f, 0.0f, 0.0f};
    quat q{};
    // в осях части; у сферы (r, r, r)
    vec3 half{0.0f, 0.0f, 0.0f};
    std::uint16_t mesh = kMeshBox;
    // слой атласа вида (И5в), 0 — цвет Renderable
    std::uint16_t layer = 0;
    std::uint8_t matId = 0;
    std::uint8_t held = 0;
};
struct BodyParts {
    std::uint8_t count = 0;
    BodyPart part[kMaxBodyParts]{};
};

// Ёмкость ≥ сегменты самой длинной формы; сверка — static_assert в game/body_pose.cpp
inline constexpr std::uint8_t kMaxPoseParts = 8;
struct PoseDrive {
    // поворот части в осях тела, кадре части 0
    quat q[kMaxPoseParts]{};
    // рад/с в осях тела — отклонение от ведения: мах ноги и взгляд сюда не входят
    vec3 w[kMaxPoseParts]{};
    // сустав в осях части
    vec3 pivot[kMaxPoseParts]{};
    // 1/(кг·м²) вокруг сустава
    float invInertia[kMaxPoseParts]{};
    // рад — наклон, которым часть ведут взгляд и шаг
    float lead[kMaxPoseParts]{};
    // м — поперечник и рост, на которые растянута форма
    float wide = 0.0f;
    float tall = 0.0f;
    std::uint8_t count = 0;
};

inline constexpr std::uint8_t kNoSilhouette = 0xFFu;
struct Appearance {
    // нет — части рисуются примитивами плана
    std::uint8_t silhouette = kNoSilhouette;
    // ВХОДЫ записи (их же везёт сейв трупа).
    // NpcSex
    std::uint8_t sex = 0;
    // лет
    std::uint8_t age = 0;
    // номер Faction
    std::uint8_t faction = 0;
    // id записи — зерно выбора и палитры
    std::uint32_t seed = 0;
    // ПРОИЗВОДНЫЕ (строки look_rules.csv): слои атласа вида, 1.., 0 — нет.
    std::uint16_t outfitLayer = 0;
    std::uint16_t hairLayer = 0;
    // вариант головы; нет — меш сегмента
    std::uint16_t headMesh = kMeshNone;
};

struct MoveLock {
    // не ходит, пока tick < until
    std::uint64_t until = 0;
};
struct ActLock {
    // не действует, пока tick < until
    std::uint64_t until = 0;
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

}

#include "core/row_law.h"

GIGA_ROW(giga::Transform);
GIGA_ROW(giga::Velocity);
GIGA_ROW(giga::AABB);
GIGA_ROW(giga::Mass);
GIGA_ROW(giga::Impact);
GIGA_ROW(giga::Motor);
GIGA_ROW(giga::GravityAffected);
GIGA_ROW(giga::Look);
GIGA_ROW_BYTES(giga::Look, 12);
GIGA_ROW(giga::SelfIntegrating);
GIGA_ROW(giga::NoClip);
GIGA_ROW(giga::Renderable);
GIGA_ROW(giga::RigidBody);
// 12 pos + 16 q + 12 v + 12 w
GIGA_ROW_BYTES(giga::BodyState, 52);
GIGA_ROW(giga::ContactForm);
GIGA_ROW(giga::Anchor);
GIGA_ROW(giga::AnchorLoad);
GIGA_ROW(giga::JointLink);
GIGA_ROW(giga::BodyPart);
GIGA_ROW(giga::BodyParts);
GIGA_ROW(giga::PoseDrive);
GIGA_ROW(giga::Appearance);
GIGA_ROW(giga::MoveLock);
GIGA_ROW(giga::ActLock);
GIGA_ROW(giga::StaticPropTag);
GIGA_ROW(giga::DynamicBodyTag);
