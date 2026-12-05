#pragma once

#include <cstddef>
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

enum class BarterSide : std::uint8_t { Own = 0, Their, Count };

struct BarterLine {
    ItemId item = kInvalidItem;
    std::uint16_t n = 0;
};

struct BarterOffer {
    BarterLine line[static_cast<std::size_t>(BarterSide::Count)][kInvSlots]{};
};

std::uint16_t barter_cap(const Inventory& inv, const Equipped* eq, int slot);

// строка весов помнит предмет, а не только клетку: клетку могли перезанять, пока окно открыто — тогда на весах ноль
std::uint16_t barter_offered(const BarterOffer& o, BarterSide side, const Inventory& inv,
                             const Equipped* eq, int slot);

std::uint16_t barter_offer_step(BarterOffer& o, BarterSide side, const Inventory& inv,
                                const Equipped* eq, int slot, std::int32_t delta);

struct BarterPreview {
    std::int64_t takeCost = 0;   // partner lots on the scales, at charge rate
    std::int64_t givePay = 0;    // own lots on the scales, at pay rate
    std::int64_t cash = 0;       // takeCost - givePay - creditUsed: >0 не хватает, <0 переплата
    bool covered = false;        // cash <= 0: отдано (с кредитом) не меньше взятого
    bool anyMarked = false;      // at least one lot on either side
    bool ok = false;             // anyMarked && covered
    std::int64_t creditUsed = 0;
};

BarterPreview barter_preview(const Inventory& own, const Equipped* ownEq,
                             const Inventory& their, const Equipped* theirEq,
                             const BarterOffer& offer, const BarterTerms& terms,
                             std::int64_t credit = 0);

BarterPreview barter_commit(Inventory& own, const Equipped* ownEq,
                            Inventory& their, const Equipped* theirEq,
                            const BarterOffer& offer, const BarterTerms& terms,
                            std::int64_t credit = 0);

} // namespace giga::game
