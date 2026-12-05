#pragma once

#include <cstddef>
#include <cstdint>

#include "game/faction.h"
#include "game/npc_pool.h"

namespace giga::game {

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

// «Свои» к жильцам +50: десятое убийство кладёт пару ровно на −50 — враждебно, граница включительна
inline constexpr int kKillRelationDelta = -10;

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
