#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/tick.h"
#include "ecs/registry.h"
#include "game/event_bus.h"
#include "game/faction.h"
#include "game/npc_pool.h"
#include "sim/cell_bins.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga {
class MacroGrid;
} // namespace giga

namespace giga::game {

struct ZoneNav;

struct FactionRelations {
    std::int8_t v[kRelFactionCount * kRelFactionCount];

    std::int8_t& at(std::uint8_t a, std::uint8_t b) {
        return v[static_cast<std::size_t>(a) * kRelFactionCount + b];
    }
    std::int8_t at(std::uint8_t a, std::uint8_t b) const {
        return v[static_cast<std::size_t>(a) * kRelFactionCount + b];
    }
    bool hostile(std::uint8_t a, std::uint8_t b) const {
        return at(a, b) <= kHostileRelation;
    }

    // Shift a pair by `delta`, both ways, clamped. Returns the new value.
    std::int8_t add_mutual(std::uint8_t a, std::uint8_t b, int delta);

    // Restore the authored starting matrix.
    void reset();

};
static_assert(sizeof(FactionRelations) == 36);

extern const FactionRelations kBaseFactionMatrix;


// Which matrix row a record occupies: the number of its faction, the player's
// record included («Свои», row 5) — no singleton, no flag.
std::uint8_t rel_row(const NpcPool& pool, NpcId id);

// Строка ТЕЛА (`body_row`) и «добыча ли тело для монстра» (`mob_hostile_to`) —
// [prey.h], ступень тел: монстр судит тело, не зная ступени фракций.

bool bodies_hostile(const FactionRelations& rel, const NpcPool& pool, NpcId a,
                    NpcId b);

inline constexpr float kFeudRadius = 8.0f;
static_assert(kFeudRadius <= 2.0f * 4.0f,
              "8m CellBins cover kFeudRadius cleanly in 3x3x3 neighbourhood");

inline constexpr std::uint32_t kFeudPeriod = 8;

inline constexpr std::uint64_t kFeudEpochTicks =
    static_cast<std::uint64_t>(kSimHz) * 20u;

inline constexpr std::uint32_t kFeudShare = 64;

inline constexpr int kFeudMinHpPct = 50;

// «Свои» к жильцам +50: десятое убийство кладёт пару ровно на −50 — враждебно, граница включительна
inline constexpr int kKillRelationDelta = -10;

bool npc_seeks_fight(std::uint32_t bodyId, std::uint64_t tick);

// The nearest body this one would fight, or a null entity.
struct FactionFoe {
    Entity e = entt::null;
    NpcId id = kInvalidNpc;
    vec3 pos{0, 0, 0};
};

FactionFoe nearest_faction_foe(const Registry& reg, const NpcPool& pool,
                               const FactionRelations& rel, LayerId layer,
                               Entity self, NpcId selfId, const vec3& from,
                               float radius,
                               const CellBins* bins8m = nullptr);

std::uint32_t faction_feud_step(Registry& reg, NpcPool& pool,
                                const FactionRelations& rel, LayerId layer,
                                std::uint64_t tick,
                                const GravityField* gravity = nullptr,
                                const ZoneNav* zones = nullptr,
                                const MacroGrid* grid = nullptr);

// What one drain of the death events did to the matrix. Returned rather than only
// published, so a HUD can print it without the caller having to re-scan the ring.
struct RelationTick {
    std::uint32_t kills = 0;    // NpcDied events with a resolvable PERSON as killer
    std::uint32_t changes = 0;  // pairs actually shifted
    std::uint8_t lastA = 0;     // the pair from the last change...
    std::uint8_t lastB = 0;
    std::int8_t lastValue = 0;  // ...and its new relation value
    std::uint8_t pad_ = 0;
};

} // namespace giga::game
