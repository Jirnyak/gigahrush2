#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/tick.h"
#include "ecs/registry.h"
#include "game/floor_spec.h"
#include "game/mob_ref.h"
#include "game/mob_table.h"
#include "game/samosbor.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga {
class World;
}

namespace giga::game {

struct FloorRooms;
class NpcPool;

// id стаи — байт по кругу: совпадение безвредно, общий id даёт лишь общую цель прогулки
inline constexpr std::uint32_t kPackIdSpan = 255;

// Легаси-заселение снесено (Б14/З11): exclusion-радиусы, FloorBit, V-бюджет ушли.
// Жителей выдаёт макропоп (embody_crowd), фог — мостик из пула (В1а).

// FloorSpec stores hostility as 0..1; the pressure gates want danger 1..5.
std::uint8_t danger_for_hostility(float hostility);

Entity spawn_mob_at(Registry& reg, LayerId layer, MobKind kind,
                    std::uint8_t level, int cx, int cy, int cz,
                    std::uint32_t salt, std::uint64_t tick);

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

// What one fog tick did. Every field is an observation, so a HUD or a test can see
// why nothing arrived without re-deriving the decision.
struct FogTickReport {
    ThreatCensus census{};        // the sweep around the anchor; withLos is still 0
    std::uint32_t arrived = 0;    // cold records embodied from the pool
    std::uint32_t folded = 0;     // tagged records folded back (activeEnded / warningBegan)
    std::uint8_t target = 0;      // samosbor_threat_target for this floor + variant
    std::uint8_t headroom = 0;    // samosbor_threat_headroom at entry
    std::uint8_t wanted = 0;      // min(target - withinOuter, headroom)
    bool censused = false;        // the O(n) sweep ran (i.e. this tick was on cadence)
};

FogTickReport samosbor_fog_tick(Registry& reg, NpcPool& pool, const World& world,
                                const FloorRooms& rooms, const SamosborState& st,
                                const SamosborTransition& tr, LayerId layer,
                                Entity anchor, int floorNumber,
                                std::uint8_t danger, std::uint64_t simTick);

// Same, with the pressure anchor given as a world position instead of an entity.
// This is the form the tests drive; the entity form is a Transform lookup on top.
FogTickReport samosbor_fog_tick_at(Registry& reg, NpcPool& pool, const World& world,
                                   const FloorRooms& rooms, const SamosborState& st,
                                   const SamosborTransition& tr, LayerId layer,
                                   vec3 around, int floorNumber,
                                   std::uint8_t danger, std::uint64_t simTick);

// Fold every fog-embodied record on `layer` back into the cold pool (A-life exit:
// the module's residents leave the active floor). Returns how many went.
std::uint32_t fold_layer_fog_records(Registry& reg, NpcPool& pool, LayerId layer);

// How many fog-embodied records are live on a layer (HUD / tests).
std::uint32_t count_layer_fog_records(const Registry& reg, LayerId layer);

ThreatCensus samosbor_census(const Registry& reg, LayerId layer, vec3 around,
                             const MacroGrid* grid = nullptr);

} // namespace giga::game
