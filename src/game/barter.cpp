#include "game/barter.h"

#include <limits>

#include "game/item_charge.h"

namespace giga::game {

namespace {

constexpr float kBuyMult = 1.15f;

constexpr std::uint16_t e3(float mult) {
    if (!(mult > 0.0f)) return 0u;
    const float scaled = mult * 1000.0f + 0.5f;
    if (!(scaled < 65535.0f)) return 65535u;
    return static_cast<std::uint16_t>(scaled);
}

constexpr std::size_t side_ix(BarterSide s) { return static_cast<std::size_t>(s); }

std::int64_t sat_add_i64(std::int64_t a, std::int64_t b) {
    constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
    if (b > 0 && a > kMax - b) return kMax;
    return a + b;
}

std::int64_t lot_value(const ItemSlot& s, std::uint16_t n, std::uint16_t multE3) {
    if (!item_valid(s.item) || n == 0) return 0;
    const ItemDef& d = item_def(s.item);
    if (d.value <= 0) return 0;
    const std::int64_t face = worn_value(
        s.item, s.charge, static_cast<std::int64_t>(d.value) * static_cast<std::int64_t>(n));
    const std::int64_t par = d.parPct > 100u ? 100 : static_cast<std::int64_t>(d.parPct);
    const std::int64_t w = par * 1000 + (100 - par) * static_cast<std::int64_t>(multE3);
    return (face / 100000) * w + ((face % 100000) * w) / 100000;
}

bool slot_equipped(const Equipped* eq, int idx) {
    if (!eq) return false;
    return idx >= 0 && equip_holds(*eq, static_cast<std::size_t>(idx));
}

int take_offered(Inventory& from, const Equipped* eq, const BarterOffer& o, BarterSide side,
                 ItemSlot (&out)[kInvSlots]) {
    int k = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        const std::uint16_t n = barter_offered(o, side, from, eq, i);
        if (n == 0) continue;
        ItemSlot& s = from.slots[i];
        out[k++] = ItemSlot{s.item, n, s.charge};
        s.count = static_cast<std::uint16_t>(s.count - n);
        if (s.count == 0) s = ItemSlot{};
    }
    return k;
}

bool place_taken(Inventory& to, const ItemSlot* items, int n) {
    for (int i = 0; i < n; ++i) {
        const std::uint16_t unplaced =
            inventory_give(to, items[i].item, items[i].count, items[i].charge);
        if (unplaced != 0) return false;
    }
    return true;
}

} // namespace

BarterTerms barter_terms_for(Faction who) {
    const std::size_t f = static_cast<std::size_t>(who);
    BarterTerms t;
    t.chargeMultE3 = e3(kBuyMult);
    t.payMultE3 = kFactionSellMultE3[f < kFactionCount ? f : static_cast<std::size_t>(Faction::Citizens)];
    return t;
}

std::uint16_t barter_cap(const Inventory& inv, const Equipped* eq, int slot) {
    if (slot < 0 || slot >= kInvSlots) return 0;
    const ItemSlot& s = inv.slots[slot];
    if (!item_valid(s.item) || s.count == 0) return 0;
    return static_cast<std::uint16_t>(s.count - (slot_equipped(eq, slot) ? 1 : 0));
}

std::uint16_t barter_offered(const BarterOffer& o, BarterSide side, const Inventory& inv,
                             const Equipped* eq, int slot) {
    if (slot < 0 || slot >= kInvSlots || side_ix(side) >= side_ix(BarterSide::Count)) return 0;
    const BarterLine& l = o.line[side_ix(side)][slot];
    const ItemSlot& s = inv.slots[slot];
    if (l.n == 0 || l.item != s.item || !item_valid(s.item)) return 0;
    const std::uint16_t cap = barter_cap(inv, eq, slot);
    return l.n < cap ? l.n : cap;
}

std::uint16_t barter_offer_step(BarterOffer& o, BarterSide side, const Inventory& inv,
                                const Equipped* eq, int slot, std::int32_t delta) {
    if (slot < 0 || slot >= kInvSlots || side_ix(side) >= side_ix(BarterSide::Count)) return 0;
    BarterLine& l = o.line[side_ix(side)][slot];
    const ItemSlot& s = inv.slots[slot];
    if (!item_valid(s.item) || s.count == 0) {
        l = BarterLine{};
        return 0;
    }
    const std::int64_t cap = static_cast<std::int64_t>(barter_cap(inv, eq, slot));
    std::int64_t n = static_cast<std::int64_t>(barter_offered(o, side, inv, eq, slot)) +
                     static_cast<std::int64_t>(delta);
    if (n < 0) n = 0;
    if (n > cap) n = cap;
    l = n > 0 ? BarterLine{s.item, static_cast<std::uint16_t>(n)} : BarterLine{};
    return static_cast<std::uint16_t>(n);
}

BarterPreview barter_preview(const Inventory& own, const Equipped* ownEq,
                             const Inventory& their, const Equipped* theirEq,
                             const BarterOffer& offer, const BarterTerms& terms,
                             std::int64_t credit) {
    BarterPreview p;
    for (int i = 0; i < kInvSlots; ++i) {
        if (const std::uint16_t n = barter_offered(offer, BarterSide::Their, their, theirEq, i)) {
            p.anyMarked = true;
            p.takeCost =
                sat_add_i64(p.takeCost, lot_value(their.slots[i], n, terms.chargeMultE3));
        }
        if (const std::uint16_t n = barter_offered(offer, BarterSide::Own, own, ownEq, i)) {
            p.anyMarked = true;
            p.givePay =
                sat_add_i64(p.givePay, lot_value(own.slots[i], n, terms.payMultE3));
        }
    }
    p.cash = p.takeCost - p.givePay;
    if (p.cash > 0 && credit > 0) {
        p.creditUsed = p.cash < credit ? p.cash : credit;
        p.cash -= p.creditUsed;
    }
    p.covered = p.cash <= 0;
    p.ok = p.anyMarked && p.covered;
    return p;
}

BarterPreview barter_commit(Inventory& own, const Equipped* ownEq,
                            Inventory& their, const Equipped* theirEq,
                            const BarterOffer& offer, const BarterTerms& terms,
                            std::int64_t credit) {
    BarterPreview p = barter_preview(own, ownEq, their, theirEq, offer, terms, credit);
    if (!p.ok) return p;

    // копия на держателя: одна сумка по обе стороны весов — одна копия, две копии удваивали вещи
    const bool oneHolder = &own == &their;
    Inventory ownStage = own;
    Inventory theirCopy;
    if (!oneHolder) theirCopy = their;
    Inventory& theirStage = oneHolder ? ownStage : theirCopy;

    // обе стороны сперва вынимаются, потом кладутся: на полной сумке 64/64 обмен освобождает место встречному
    ItemSlot ownOffer[kInvSlots]{};
    ItemSlot theirOffer[kInvSlots]{};
    const int nOwn = take_offered(ownStage, ownEq, offer, BarterSide::Own, ownOffer);
    const int nTheir = take_offered(theirStage, theirEq, offer, BarterSide::Their, theirOffer);
    const bool good = place_taken(theirStage, ownOffer, nOwn) &&
                      place_taken(ownStage, theirOffer, nTheir);
    if (!good) {
        p.ok = false;
        p.covered = false;
        p.creditUsed = 0;
        return p;
    }

    own = ownStage;
    if (!oneHolder) their = theirCopy;
    return p;
}

} // namespace giga::game
