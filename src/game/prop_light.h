#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "core/watch.h"
#include "ecs/registry.h"
#include "game/light_table.h"
#include "game/prop_system.h"
#include "world/level_stack.h"

namespace giga::game {

struct FloorRooms;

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
    std::uint8_t phaseLevels[4] = {100, 100, 100, 100};
    std::uint8_t phaseOffset = 0; // сдвиг в фазах 0..3
    std::uint16_t lightId = kNoLightId;
};

struct ShieldProgram {
    std::uint8_t levels[4]   = {100, 100, 100, 100}; // % по фазам цикла
    std::uint8_t phaseOffset = 0;                    // сдвиг в фазах 0..3
};

// Уровень фазы на данном тике — ЧИСТАЯ функция (headless-тестируема).
inline float shield_phase_level(const std::uint8_t levels[4],
                                std::uint8_t phaseOffset,
                                std::uint64_t tick) {
    const int ph = (watch_light_phase(tick) + phaseOffset) & (kLightPhases - 1);
    return static_cast<float>(levels[ph]) * 0.01f;
}

struct LightCensus {
    std::uint32_t lights = 0; // навесов света на слое
    std::uint32_t mains = 0;  // из них на общей сети (гаснут от щитка)
    std::uint64_t print = 0;  // отпечаток
};
LightCensus light_census(const Registry& reg, LayerId layer);

Entity attach_prop_light(Registry& reg, Entity prop, LightId id);

std::uint32_t stamp_shield_programs(Registry& reg, const FloorRooms* rooms,
                                    LayerId layer);

std::uint32_t assign_lamp_shields(Registry& reg, LayerId layer);

std::uint32_t collect_static_prop_mesh_instances(const Registry& reg, LayerId layer,
                                                 std::uint64_t tick,
                                                 std::vector<PropMeshInstance>& out);

} // namespace giga::game
