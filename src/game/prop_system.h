#pragma once
#include <cstdint>
#include <span>
#include <vector>
#include "core/math.h"
#include "ecs/registry.h"
#include "ecs/components.h"
#include "game/event_bus.h"
#include "game/interact_table.h"
#include "game/particles.h"
#include "game/prop_table.h"
#include "world/anchor.h"
#include "world/surface.h"
#include "world/world.h"
#include "world/level_stack.h"
#include "world/los.h"


namespace giga::game {

enum class PropFallMode : std::uint8_t {
    SimpleFall,  // 1. Падение AABB на CPU (тяжелые щитки, терминалы)
    RagdollRoll, // 2. Вращение/кувыркание на CPU (лампы, ведра, стулья)
    GpuHandoff   // 3. Уничтожить сущность, осколки — всплеск в GPU-пул частиц
};

using giga::SubVoxelAnchor;

struct Interactable {
    using Kind = InteractKind;
    Kind kind = Kind::Terminal;
    bool active = true;
    InteractId row = kNoInteract; // строка смысла data/interactables.csv (П4б)
};

inline Renderable prop_renderable(const PropDef& d) {
    return Renderable{prop_color(d), prop_mesh(d), prop_layer(d)};
}

using StaticPropTag  = giga::StaticPropTag;
using DynamicBodyTag = giga::DynamicBodyTag;
using PropMeshTag    = giga::PropMeshTag;


struct PropMesh {
    vec3         scale{1.0f, 1.0f, 1.0f}; // authored size (props.csv size_*_m)
    std::uint8_t matId     = 0;
    std::uint8_t flags     = 0;
};

struct AntourageBake;
struct DetachedPiece;

struct PendingDetachedProp {
    Entity entity;
    PropFallMode mode;
    vec3 pos;
    vec3 impulse;
};

struct PropOf {
    PropId id;
};

Entity put_prop(Registry& reg, LayerId layer, PropId id,
                const SubVoxelAnchor& anchor, const vec3& pos, const quat& q);

Entity spawn_prop_body(Registry& reg, LayerId layer, const vec3& pos,
                       const vec3& vel, const quat& q, PropId id, float massKg);

Entity attach_prop_interact(Registry& reg, Entity prop, InteractId id);

void prop_detach(Registry& reg, Entity prop, EventBus& bus,
                 ParticleBurstQueue* bursts = nullptr, std::uint32_t seed = 0);


std::uint32_t clear_layer_props(Registry& reg, LayerId layer);

bool interact_fits_room(InteractId id,
                        std::span<const std::int16_t, kVerbCount> declared);

void prop_make_dynamic(Registry& reg, Entity prop, EventBus& bus);

Entity link_attach_world(Registry& reg, Entity body, const vec3& anchorA,
                         const SubVoxelAnchor& a, float restLen, bool rope);
Entity link_attach(Registry& reg, Entity a, Entity b, const vec3& anchorA,
                   const vec3& anchorB, float restLen, bool rope);
void link_detach(Registry& reg, Entity link);

bool prop_shot(Registry& reg, Entity prop, const vec3& projVel, EventBus& bus,
               ParticleBurstQueue* bursts = nullptr, std::uint32_t seed = 0,
               World* world = nullptr,
               std::vector<std::uint32_t>* dirtyCells = nullptr,
               Entity* outBurstProp = nullptr);

void destroy_prop(Registry& reg, World* world, Entity prop,
                  const vec3& impulse, EventBus& bus,
                  ParticleBurstQueue* bursts,
                  std::vector<std::uint32_t>* dirtyCells,
                  std::uint32_t seed);

struct PropPin {
    vec3 pos{0.0f, 0.0f, 0.0f};
    quat q{};
    vec3 half{0.0f, 0.0f, 0.0f};
    LayerId layer = 0;
};

struct PinTally {
    std::uint32_t added = 0;
    std::uint32_t removed = 0;
    std::uint32_t props = 0;
    std::uint64_t atoms = 0;
};

PinTally prop_pins_sync(Registry& reg, LevelStack& stack, LayerId watch = kInvalidLayer,
                        std::vector<std::uint32_t>* cells = nullptr);

bool solid_march(const Registry& reg, const MacroGrid& grid, LayerId layer,
                 const vec3& a, const vec3& b, SubRayHit& out, Entity& prop,
                 Entity seeThrough = entt::null);

Entity pinned_prop_at(const Registry& reg, const MacroGrid& grid,
                      LayerId layer, const vec3& p);

std::uint32_t anchor_validate_step(Registry& reg, World& world,
                                   LayerId layer, EventBus& bus,
                                   const std::vector<std::uint32_t>& dirtyCells,
                                   ParticleBurstQueue* bursts = nullptr,
                                   std::uint32_t seed = 0,
                                   std::vector<std::uint32_t>* matterDirty = nullptr,
                                   AntourageBake* antourage = nullptr,
                                   std::vector<DetachedPiece>* fell = nullptr);

} // namespace giga::game

GIGA_ROW(giga::game::PropPin);
