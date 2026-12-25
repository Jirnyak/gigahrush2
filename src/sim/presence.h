#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"

namespace giga {

inline constexpr std::uint32_t kMaxPresenceCenters = 8;

void presence_set_centers(const vec3* centers, std::uint32_t n);
std::uint32_t presence_center_count();

struct PresenceNear {
    // квадрат расстояния по тору до ближайшего центра
    float d2;
    Entity e;
};

std::uint32_t presence_query(const Entity* items, std::uint32_t n, const Registry& reg,
                             PresenceNear* out, std::uint32_t cap);

}
