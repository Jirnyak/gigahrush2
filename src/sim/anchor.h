#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/components.h"
#include "ecs/registry.h"

namespace giga {

Frame anchor_node_frame(const Registry& reg, Entity to, std::uint8_t node);

// Рука ведёт ношу не быстрее, чем бросает её
inline constexpr float kMotorSpeedMps = 6.0f;

void anchor_attach(Registry& reg, Entity e, Entity to, std::uint8_t node, const Frame& local,
                   float force = 0.0f);
void anchor_release(Registry& reg, Entity e);

inline bool anchor_loaded(const Registry& reg, Entity to, std::uint8_t node) {
    const AnchorLoad* l = reg.try_get<const AnchorLoad>(to);
    return l != nullptr && (l->nodes & (1u << node)) != 0u;
}

struct AnchorTick {
    std::uint32_t held = 0;
    std::uint32_t released = 0;
};

AnchorTick anchor_step(Registry& reg);

}
