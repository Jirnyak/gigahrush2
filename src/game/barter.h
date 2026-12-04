#pragma once

#include <cstdint>

#include "game/equip.h"
#include "game/faction.h"
#include "game/inventory.h"
#include "game/item_table.h"

namespace giga::game {

// The deal's pricing policy. E3 fixed-point, no floats in money math.
struct BarterTerms {
    std::uint16_t chargeMultE3 = 1150;  // what taking the partner's goods costs
    std::uint16_t payMultE3 = 850;      // what the partner pays for yours
};

BarterTerms barter_terms_for(Faction who);

struct BarterPreview {
    std::int64_t takeCost = 0;   // marked partner slots, at charge rate
    std::int64_t givePay = 0;    // marked own slots, at pay rate
    std::int64_t cash = 0;       // takeCost - givePay: >0 player owes, <0 partner owes
    std::int64_t debtorRub = 0;  // rubles the debtor actually holds (unmarked)
    bool covered = false;        // the debtor can pay `|cash|` in physical rubles
    bool equippedBlocked = false;  // a marked slot is currently worn
    bool anyMarked = false;      // at least one slot marked on either side
    bool ok = false;             // anyMarked && covered && !equippedBlocked
    std::int64_t creditUsed = 0;
};

BarterPreview barter_preview(const Inventory& own, const Equipped* ownEq,
                             const Inventory& their, const Equipped* theirEq,
                             std::uint64_t ownMarks, std::uint64_t theirMarks,
                             const BarterTerms& terms, std::int64_t credit = 0);

BarterPreview barter_commit(Inventory& own, const Equipped* ownEq,
                            Inventory& their, const Equipped* theirEq,
                            std::uint64_t ownMarks, std::uint64_t theirMarks,
                            const BarterTerms& terms, std::int64_t credit = 0);

} // namespace giga::game
