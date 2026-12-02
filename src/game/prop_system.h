#pragma once
#include <cstdint>
#include <span>
#include <vector>
#include <unordered_set>
#include <cmath>
#include "core/math.h"
#include "ecs/registry.h"
#include "ecs/components.h"
#include "game/event_bus.h"
#include "game/floor_spec.h"
#include "game/interact_table.h"
#include "game/particles.h"
#include "game/prop_form_table.h"
#include "game/prop_table.h"
#include "world/anchor.h"
#include "world/surface.h"
#include "world/world.h"
#include "world/level_stack.h"
#include "world/gravity.h"


namespace giga::game {

enum class PropFallMode : std::uint8_t {
    SimpleFall,  // 1. Падение AABB на CPU (тяжелые щитки, терминалы)
    RagdollRoll, // 2. Вращение/кувыркание на CPU (лампы, ведра, стулья)
    GpuHandoff   // 3. Уничтожить сущность, осколки — всплеск в GPU-пул частиц
};

using giga::SubVoxelAnchor;

inline float prop_wall_yaw(std::uint8_t face) {
    return anchor_face_axis(face) == 0 ? 1.5707963267948966f : 0.0f;
}

struct Interactable {
    using Kind = InteractKind;
    Kind kind = Kind::Terminal;
    bool active = true;
    InteractId row = kNoInteract; // строка смысла data/interactables.csv (П4б)
};

using StaticPropTag  = giga::StaticPropTag;
using DynamicBodyTag = giga::DynamicBodyTag;
using PropMeshTag    = giga::PropMeshTag;


struct PropMesh {
    std::uint8_t shape     = 0;
    quat         q{};
    vec3         scale{1.0f, 1.0f, 1.0f}; // authored size (props.csv size_*_m)
    std::uint8_t matId     = 0;
    std::uint8_t emissive  = 0;
    std::uint8_t flags     = 0;
    std::uint8_t animPhase = 0;
};

struct FloorRooms;
struct Room;

// Headless POD mirror of gpu::PropInstance for tests / main upload.
// Collect only StaticPropTag entities (detached props go to the body collector).
struct PropMeshInstance {
    std::uint8_t shape     = 0;
    vec3         origin{0.0f, 0.0f, 0.0f};
    quat         rot{};
    vec3         color{0.8f, 0.8f, 0.8f};
    vec3         scale{1.0f, 1.0f, 1.0f}; // authored size (props.csv size_*_m)
    std::uint8_t matId     = 0;
    std::uint8_t emissive  = 0;
    std::uint8_t flags     = 0;
    std::uint8_t animPhase = 0;
};

struct PendingDetachedProp {
    Entity entity;
    PropFallMode mode;
    vec3 pos;
    vec3 impulse;
    vec3 color;
    std::uint32_t meshKind;
};

Entity spawn_prop(Registry& reg, const World& world, const vec3& worldPos,
                  const SubVoxelAnchor& anchor, Interactable::Kind kind,
                  PropFallMode fallMode, const vec3& color, std::uint32_t meshKind,
                  LayerId layer = 0, float yaw = 0.0f,
                  std::uint8_t emissive = 0, std::uint8_t matId = 0,
                  std::uint8_t animPhase = 0, std::uint8_t flags = 0,
                  bool gateAnchor = true);

struct PropOf {
    PropId id;
};

Entity spawn_prop_from_id(Registry& reg, const World& world, const vec3& worldPos,
                          const SubVoxelAnchor& anchor, PropId id,
                          LayerId layer = 0, float yaw = 0.0f,
                          std::uint8_t animPhase = 0, std::uint8_t flags = 0,
                          bool gateAnchor = true);

Entity spawn_anchor_carrier(Registry& reg, const World& world,
                            const vec3& worldPos, const SubVoxelAnchor& anchor,
                            LayerId layer = 0, bool gateAnchor = true);

Entity attach_prop_interact(Registry& reg, Entity prop, InteractId id);

void prop_detach(Registry& reg, Entity prop, EventBus& bus,
                 ParticleBurstQueue* bursts = nullptr, std::uint32_t seed = 0);


std::uint32_t clear_layer_props(Registry& reg, LayerId layer);

SubVoxelAnchor anchor_from_surface(const SurfaceFace& sf);

Entity place_prop_on_wall(Registry& reg, const World& world, LayerId layer,
                          int wallCx, int wallCy, int wallCz,
                          std::uint8_t wallFace, PropId id,
                          std::uint8_t animPhase = 0);

Entity place_prop_standing(Registry& reg, const World& world, LayerId layer,
                           int floorCx, int floorCy, int floorCz,
                           std::uint8_t floorFace, std::uint8_t backFace,
                           PropId id, std::uint8_t animPhase = 0);

Entity place_prop_hanging(Registry& reg, const World& world, LayerId layer,
                          int supCx, int supCy, int supCz,
                          std::uint8_t hangFace, PropId id, float dropM,
                          float yaw = 0.0f, std::uint8_t animPhase = 0);

struct PropPlace {
    int cx = 0, cy = 0, cz = 0;          // клетка опоры (НЕврапнутая)
    std::uint8_t face = 0;               // грань опоры: нормаль от опоры к вещи
    std::uint8_t su = 3, sv = 3;         // колонка атомов грани (0..7)
    quat q{};                            // ориентация вещи в мире
};

quat prop_orient_on_face(std::uint8_t face, float spin);
Entity place_prop_at(Registry& reg, const World& world, LayerId layer,
                     const PropPlace& at, PropId id,
                     std::uint8_t animPhase = 0);

struct StandSpot {
    std::int16_t cx = 0, cy = 0, cz = 0; // клетка ПОЛА, НЕврапнутая
    std::uint8_t floorFace = 0;          // её грань «вверх» (вещь — над ней)
    std::uint8_t backFace = 0;           // грань стены за спиной вещи
};

inline constexpr int kMaxStandSpots = 8;

// Места отбираются минимумом хеша, а не обходом: иначе мебель вставала бы в младший угол комнаты
int room_stand_spots(const World& world, const FloorRooms& rooms,
                     std::uint16_t id, std::uint32_t salt, StandSpot* out,
                     int max);

bool interact_fits_room(InteractId id,
                        std::span<const std::int16_t, kVerbCount> declared);
bool interact_fits_room(InteractId id, const Room& r);

struct SeedFace {
    int axis = 2;
    int sign = -1;
};

// Что объявленные фреймы РАЗРЕШАЮТ сеялкам этого слоя. Один осевой режим даёт
// по одной грани «пол»/«потолок» и две касательные оси; Zero — шесть и три.
struct SeedFaces {
    SeedFace down[kMaxGravityFrames]; // «пол» — грань ПРОТИВ направления «вверх»
    SeedFace up[kMaxGravityFrames];   // «потолок» — грань ПО направлению «вверх»
    int nDown = 0;
    int nUp = 0;
    bool tangent[3] = {false, false, false}; // оси касательных плоскостей
};

inline SeedFaces seed_faces(const GravityField& g) {
    GravityFrame frames[kMaxGravityFrames];
    const int n = gravity_frames(g, frames);
    SeedFaces s;
    for (int i = 0; i < n; ++i) {
        const GravityFrame& f = frames[i];
        s.down[s.nDown++] = SeedFace{f.axis, -f.upSign};
        s.up[s.nUp++] = SeedFace{f.axis, f.upSign};
        // Касательная плоскость — «горизонталь» фрейма; словарь тангенсов
        // живёт в движке (axis_frame), второй реализации раскладки здесь нет.
        s.tangent[f.tanA] = true;
        s.tangent[f.tanB] = true;
    }
    return s;
}

// Шаг без врапа: grid.cell()/mask() врапают сами, а метры у шва обязаны остаться смежными
struct SeedCell {
    int x, y, z;
};
inline SeedCell seed_step(int x, int y, int z, int axis, int d) {
    SeedCell c{x, y, z};
    if (axis == 0) c.x += d;
    else if (axis == 1) c.y += d;
    else c.z += d;
    return c;
}

inline bool is_solid_cell(CellType type) { return type != kCellAir; }

std::uint32_t collect_interactable_positions(const Registry& reg, LayerId layer,
                                             Interactable::Kind kind,
                                             std::vector<vec3>& out);


void prop_make_dynamic(Registry& reg, Entity prop, EventBus& bus);

Entity link_attach_world(Registry& reg, Entity body, const vec3& anchorA,
                         const SubVoxelAnchor& a, float restLen, bool rope);
Entity link_attach(Registry& reg, Entity a, Entity b, const vec3& anchorA,
                   const vec3& anchorB, float restLen, bool rope);
void link_detach(Registry& reg, Entity link);

std::uint32_t attachment_reaper_step(Registry& reg);

bool check_projectile_prop_hits(Registry& reg, LayerId layer, const vec3& projPos,
                                const vec3& projVel,
                                float projHitRadius, EventBus& bus,
                                ParticleBurstQueue* bursts = nullptr,
                                std::uint32_t seed = 0,
                                Entity source = entt::null,
                                World* world = nullptr,
                                std::vector<std::uint32_t>* dirtyCells = nullptr,
                                Entity* outBurstProp = nullptr);

void destroy_prop(Registry& reg, World* world, Entity prop,
                  const vec3& impulse, EventBus& bus,
                  ParticleBurstQueue* bursts,
                  std::vector<std::uint32_t>* dirtyCells,
                  std::uint32_t seed);

std::uint32_t anchor_validate_step(Registry& reg, World& world,
                                   LayerId layer, EventBus& bus,
                                   const std::vector<std::uint32_t>& dirtyCells,
                                   ParticleBurstQueue* bursts = nullptr,
                                   std::uint32_t seed = 0,
                                   std::vector<std::uint32_t>* matterDirty = nullptr);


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

Entity carry_nearest_body(Registry& reg, Entity carrier, const vec3& forward,
                          float reachM, std::uint8_t freeHands = 0x3);

std::uint32_t drop_carried(Registry& reg, Entity carrier, const vec3& forward,
                           float throwSpeed, int hand = -1);

} // namespace giga::game
