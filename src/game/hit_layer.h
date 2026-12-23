#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "world/los.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga {
class LevelStack;
}

namespace giga::game {

struct AtomRange {
    std::int32_t g0[3] = {0, 0, 0};
    std::int32_t g1[3] = {-1, -1, -1};
};

struct HitStamp {
    LayerId layer = kInvalidLayer;
    std::uint32_t head = AtomOwners::kNone;
    std::uint8_t count = 0;
    std::uint32_t seen = 0;
    AtomRange part[kMaxBodyParts];
};

struct StrikeHit {
    Entity owner = entt::null;
    Entity body = entt::null;
    std::uint8_t part = 0;
};

std::uint32_t hit_layer_step(Registry& reg, LevelStack& stack, LayerId layer,
                             std::uint64_t tick);

bool strike_march(const Registry& reg, const MacroGrid& grid, LayerId layer,
                  const vec3& a, const vec3& b, SubRayHit& out, Entity& pin,
                  StrikeHit& hit, Entity ignore = entt::null);

float shot_birth(const Registry& reg, const MacroGrid& grid, Entity shooter,
                 const vec3& eye, const vec3& dir);

}
