#pragma once

#include <cstddef>
#include <cstdint>

#include "game/faction.h"
#include "game/npc_pool.h"
#include "game/prey.h"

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

    std::int8_t add_mutual(std::uint8_t a, std::uint8_t b, int delta);
};
static_assert(sizeof(FactionRelations) == kRelFactionCount * kRelFactionCount);

extern const FactionRelations kBaseFactionMatrix;

// Which matrix row a record occupies: the number of its faction, the player's
// record included («Свои») — no singleton, no flag.
std::uint8_t rel_row(const NpcPool& pool, NpcId id);

FoeMasks foe_masks(const FactionRelations& rel);

// «Свои» к жильцам +50: десятое убийство кладёт пару ровно на −50 — враждебно, граница включительна
inline constexpr int kKillRelationDelta = -10;

struct RelationTick {
    std::uint32_t kills = 0;
    std::uint32_t changes = 0;
    // the pair from the last change...
    std::uint8_t lastA = 0;
    std::uint8_t lastB = 0;
    // ...and its new relation value
    std::int8_t lastValue = 0;
    std::uint8_t pad_ = 0;
};

}
