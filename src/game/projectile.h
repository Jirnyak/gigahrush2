#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/action_table.h"
#include "game/event_bus.h"
#include "game/light_table.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/particles.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"

namespace giga::game {

enum class PropId : std::uint16_t;
struct CarveProposalQueue;

struct Projectile {
    // for the kill feed; may already be dead
    Entity source = entt::null;
    // hard bound, so a stray shot cannot live forever
    std::uint16_t ttlMs = 0;
    std::uint8_t proj = 0;
    ActionId action = static_cast<ActionId>(kActionCount);
    LightId light = kNoLight;
};

inline constexpr std::uint16_t kProjTtlMs = 4000;

void spawn_projectile(Registry& reg, const MacroGrid& grid, LayerId layer,
                      const vec3& from, const vec3& to, float kg,
                      float speedMps, Entity source, ActionId action,
                      std::uint8_t projType, const GravityField* gravity);

void spawn_projectile_dir(Registry& reg, const MacroGrid& grid, LayerId layer,
                          const vec3& from, const vec3& dir, float kg,
                          float speedMps, Entity source, ActionId action,
                          LightId light);

Entity spawn_grenade(Registry& reg, LayerId layer, const Frame& at, PropId prop,
                     const vec3& vel, Entity source, std::uint16_t fuseMs,
                     std::uint64_t tick, std::uint8_t channel);

void projectile_step(Registry& reg, NpcPool& pool, EventBus& bus, LevelStack& stack,
                     LayerId layer, float dt, std::uint64_t tick, CarveProposalQueue* carves,
                     ParticleBurstQueue* particles, NoiseField* noise,
                     std::vector<std::uint32_t>* dirtyCells);

}
