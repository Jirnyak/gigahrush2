#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/light_table.h"
#include "game/light_vis_bake.h"
#include "game/network.h"
#include "game/prop_system.h"
#include "world/level_stack.h"

namespace giga::game {

inline constexpr std::uint32_t kNoLightSlot = 0xFFFFFFFFu;

struct PropLight {
    vec3  color{1.0f, 1.0f, 1.0f};
    float radiusM   = 0.0f;
    float intensity = 0.0f;
    float dropM     = 0.0f;
    // Слот в статик-таблице света этажа (= id для бейка видимости
    // light_vis_bake); назначается при постройке таблицы в app.
    std::uint32_t slot = kNoLightSlot;
    std::uint8_t coneDeg = 0; // полуугол, 0 = омни
    std::uint8_t flicker = 0; // FlickerProfile ordinal
    std::uint16_t lightId = kNoLightId;
    std::uint8_t networkDomain = kNoNetworkDomain;
};

struct LightCensus {
    std::uint32_t lights = 0; // навесов света на слое
    std::uint32_t mains = 0;  // из них с профилем мерцания сети
    std::uint32_t glowing = 0;
    std::uint32_t maxSlot = 0;
    std::uint64_t print = 0;  // отпечаток
};
LightCensus light_census(const Registry& reg, LayerId layer);

struct PropMeshInstance {
    std::uint16_t mesh     = kMeshNone;
    std::uint16_t layer    = 0;
    vec3         origin{0.0f, 0.0f, 0.0f};
    quat         rot{};
    vec3         color{0.8f, 0.8f, 0.8f};
    vec3         scale{1.0f, 1.0f, 1.0f};
    std::uint8_t matId     = 0;
    std::uint8_t flags     = 0;
    std::uint32_t lightSlot = kNoLightSlot;
};

Entity attach_prop_light(Registry& reg, Entity prop, LightId id);

vec3 lamp_point(const Registry& reg, Entity e, const vec3& pos, const PropLight& pl);

void lamp_levels_step(const Registry& reg, LayerId layer, LampTable& t,
                      const NetworkField* network = nullptr,
                      std::uint64_t simTick = 0u);

std::uint32_t collect_static_prop_mesh_instances(const Registry& reg, LayerId layer,
                                                 std::vector<PropMeshInstance>& out);

} // namespace giga::game
