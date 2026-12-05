#include "game/barter.h"

#include "game/vendor.h"

namespace giga::game {

namespace {

constexpr std::uint16_t e3(float mult) {
    return static_cast<std::uint16_t>(mult * 1000.0f + 0.5f);
}

constexpr std::size_t side_ix(BarterSide s) { return static_cast<std::size_t>(s); }

std::int64_t lot_value(ItemId item, std::uint16_t n, std::uint16_t multE3) {
    if (!item_valid(item) || n == 0) return 0;
    const ItemDef& d = item_def(item);
    const std::int64_t face = static_cast<std::int64_t>(d.value) * static_cast<std::int64_t>(n);
    const std::int64_t par = d.parPct;
    return face * (par * 1000 + (100 - par) * multE3) / 100000;
}

bool slot_equipped(const Equipped* eq, int idx) {
    if (!eq) return false;
    return eq->handL == idx || eq->armor == idx || eq->handR == idx;
}

int take_offered(Inventory& from, const Equipped* eq, const BarterOffer& o, BarterSide side,
                 ItemSlot (&out)[kInvSlots]) {
    int k = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        const std::uint16_t n = barter_offered(o, side, from, eq, i);
        if (n == 0) continue;
        ItemSlot& s = from.slots[i];
        out[k++] = ItemSlot{s.item, n, s.condition};
        s.count = static_cast<std::uint16_t>(s.count - n);
        if (s.count == 0) s = ItemSlot{};
    }
    return k;
}

bool place_taken(Inventory& to, const ItemSlot* items, int n) {
    for (int i = 0; i < n; ++i) {
        const std::uint16_t unplaced =
            inventory_give(to, items[i].item, items[i].count, items[i].condition);
        if (unplaced != 0) return false;
    }
    return true;
}

} // namespace

BarterTerms barter_terms_for(Faction who) {
    const VendorKind kind = vendor_kind_for(who);
    BarterTerms t;
    t.chargeMultE3 = e3(kBuyMult);
    t.payMultE3 = e3(kSellMult[static_cast<std::size_t>(kind)]);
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
    if (slot < 0 || slot >= kInvSlots || side == BarterSide::Count) return 0;
    const BarterLine& l = o.line[side_ix(side)][slot];
    const ItemSlot& s = inv.slots[slot];
    if (l.n == 0 || l.item != s.item || !item_valid(s.item)) return 0;
    const std::uint16_t cap = barter_cap(inv, eq, slot);
    return l.n < cap ? l.n : cap;
}

std::uint16_t barter_offer_step(BarterOffer& o, BarterSide side, const Inventory& inv,
                                const Equipped* eq, int slot, std::int32_t delta) {
    if (slot < 0 || slot >= kInvSlots || side == BarterSide::Count) return 0;
    BarterLine& l = o.line[side_ix(side)][slot];
    const ItemSlot& s = inv.slots[slot];
    if (!item_valid(s.item) || s.count == 0) {
        l = BarterLine{};
        return 0;
    }
    const std::int32_t cap = barter_cap(inv, eq, slot);
    std::int32_t n = static_cast<std::int32_t>(barter_offered(o, side, inv, eq, slot)) + delta;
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
            p.takeCost += lot_value(their.slots[i].item, n, terms.chargeMultE3);
        }
        if (const std::uint16_t n = barter_offered(offer, BarterSide::Own, own, ownEq, i)) {
            p.anyMarked = true;
            p.givePay += lot_value(own.slots[i].item, n, terms.payMultE3);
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

    Inventory ownStage = own;
    Inventory theirStage = their;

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
        return p;
    }

    own = ownStage;
    their = theirStage;
    return p;
}

} // namespace giga::game
