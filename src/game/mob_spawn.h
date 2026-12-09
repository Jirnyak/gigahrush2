#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/tick.h"
#include "ecs/registry.h"
#include "game/floor_spec.h"
#include "game/mob_table.h"
#include "game/samosbor.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga {
class World;
}

namespace giga::game {

// A live monster instance. Small and POD: the table row holds everything
// static, so an instance only carries what differs per spawn.
struct MobRef {
    std::uint8_t kind;   // MobKind — index into kMobTable
    std::uint8_t level;  // 1..12, from mob_level_for_floor
    std::int16_t hp;     // current, level-scaled
    std::int16_t maxHp;  // level-scaled base
    std::uint8_t pack = 0;   // spawn group, 1..255; 0 = never grouped
};

// pack последним: вызовы MobRef{kind, level, hp, maxHp} полагаются на нулевой хвост
static_assert(offsetof(MobRef, hp) == 2,
              "MobRef{kind,level,hp,maxHp} call sites would shift");

// id стаи — байт по кругу: совпадение безвредно, общий id даёт лишь общую цель прогулки
inline constexpr std::uint32_t kPackIdSpan = 255;

// FloorSpec stores hostility as 0..1; the budgets want danger 1..5.
std::uint8_t danger_for_hostility(float hostility);

std::uint32_t spawn_floor_mobs(Registry& reg, const World& world,
                               int floorNumber, std::uint8_t danger,
                               LayerId layer, std::uint32_t seed,
                               std::uint64_t tick, std::uint32_t cap = 0);

Entity spawn_mob_at(Registry& reg, LayerId layer, MobKind kind,
                    std::uint8_t level, int cx, int cy, int cz,
                    std::uint32_t salt, std::uint64_t tick);

// Destroy every mob on `layer`. Called when a floor is unloaded — mobs do not
// fold back into anything, they simply cease to exist ([monsters.md]).
std::uint32_t despawn_layer_mobs(Registry& reg, LayerId layer);

// How many mobs are currently live on a layer (HUD / tests).
std::uint32_t count_layer_mobs(const Registry& reg, LayerId layer);

struct FogSpawn {};

inline constexpr std::uint64_t kFogSpawnPeriodTicks =
    2u * static_cast<std::uint64_t>(kSimHz);
// The INVARIANT, not the value: 2 s of sim time, whatever the tick rate becomes. A
// `== 250` here would be the same hardcoded-tick-rate mistake one line lower down.
static_assert(kFogSpawnPeriodTicks * static_cast<std::uint64_t>(kSimStepMs) == 2000u,
              "the fog cadence must be exactly 2 s of sim time");

inline constexpr std::uint8_t kFogHighRiskDanger = 4;

struct FogRoster {
    std::uint8_t kind[kMobKindCount] = {};        // MobKind ids, in table order
    std::uint32_t cumWeight[kMobKindCount] = {};  // running spawnWeightX10, parallel to kind
    std::uint32_t n = 0;                          // rows used
    std::uint32_t total = 0;                      // cumWeight[n-1]; 0 when n == 0
    std::uint16_t effCount = 0;                   // the count the gate was evaluated at
    bool relaxed = false;                         // effCount != the count asked for
};

FogRoster samosbor_fog_roster(int floorNumber, std::uint16_t samosborCount);

// What one fog tick did. Every field is an observation, so a HUD or a test can see
// why nothing spawned without re-deriving the decision.
struct FogTickReport {
    ThreatCensus census{};        // the sweep around the anchor; withLos is still 0
    std::uint32_t spawned = 0;    // heads added
    std::uint32_t despawned = 0;  // tagged heads removed (activeEnded / warningBegan)
    std::uint8_t target = 0;      // samosbor_threat_target for this floor + variant
    std::uint8_t headroom = 0;    // samosbor_threat_headroom at entry
    std::uint8_t wanted = 0;      // min(target - withinOuter, headroom)
    std::uint8_t rosterN = 0;     // kinds the unlock left available
    std::uint16_t effCount = 0;   // FogRoster::effCount
    bool relaxed = false;         // FogRoster::relaxed
    bool censused = false;        // the O(n) sweep ran (i.e. this tick was on cadence)
};

FogTickReport samosbor_fog_tick(Registry& reg, const World& world,
                                const SamosborState& st,
                                const SamosborTransition& tr, LayerId layer,
                                Entity anchor, int floorNumber,
                                std::uint8_t danger, std::uint64_t simTick);

// Same, with the pressure anchor given as a world position instead of an entity.
// This is the form the tests drive; the entity form is a Transform lookup on top.
FogTickReport samosbor_fog_tick_at(Registry& reg, const World& world,
                                   const SamosborState& st,
                                   const SamosborTransition& tr, LayerId layer,
                                   vec3 around, int floorNumber,
                                   std::uint8_t danger, std::uint64_t simTick);

// Destroy every FOG-spawned mob on `layer`, leaving the floor's authored population
// alone. Returns how many went.
std::uint32_t despawn_layer_fog_mobs(Registry& reg, LayerId layer);

// How many fog-spawned mobs are live on a layer (HUD / tests).
std::uint32_t count_layer_fog_mobs(const Registry& reg, LayerId layer);

ThreatCensus samosbor_census(const Registry& reg, LayerId layer, vec3 around,
                             const MacroGrid* grid = nullptr);

} // namespace giga::game
