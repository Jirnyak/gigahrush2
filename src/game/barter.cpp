#include "game/barter.h"

#include "game/item_charge.h"
#include "game/vendor.h"

namespace giga::game {

namespace {

constexpr std::uint16_t e3(float mult) {
    return static_cast<std::uint16_t>(mult * 1000.0f + 0.5f);
}

constexpr std::size_t side_ix(BarterSide s) { return static_cast<std::size_t>(s); }

std::int64_t lot_value(ItemId item, std::uint16_t n, std::uint16_t charge, std::uint16_t multE3) {
    if (!item_valid(item) || n == 0) return 0;
    const ItemDef& d = item_def(item);
    const std::int64_t face = static_cast<std::int64_t>(d.value) * static_cast<std::int64_t>(n);
    const std::uint8_t w = d.parPct == 100 ? static_cast<std::uint8_t>(255) : wear255(item, charge);
    // 25%..100% номинала по износу: сломанная вещь не продаётся по заводской цене
    const std::int64_t wearE3 = w == 255 ? 1000 : (250 + static_cast<std::int64_t>(w) * 750 / 255);
    const std::int64_t adjFace = w == 255 ? face : (face * wearE3 / 1000);
    const std::int64_t par = d.parPct;
    return adjFace * (par * 1000 + (100 - par) * multE3) / 100000;
}

std::int16_t partner_affinity(const NpcPool& pool, NpcId partnerId, NpcId actorId) {
    const auto* rels = pool.relations_if_present(partnerId);
    if (rels == nullptr) return 0;
    for (const Relationship& r : *rels)
        if (r.target == actorId) return r.affinity;
    return 0;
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
    const VendorKind kind = vendor_kind_for(who);
    BarterTerms t;
    t.chargeMultE3 = e3(kBuyMult);
    t.payMultE3 = e3(kSellMult[static_cast<std::size_t>(kind)]);
    return t;
}

BarterTerms barter_terms_adjusted(Faction who, std::int16_t affinity,
                                  std::uint16_t demandE3) {
    BarterTerms t = barter_terms_for(who);
    if (affinity == 0 && demandE3 == 1000) return t;
    std::int32_t aff = affinity;
    if (aff < kRelAffinityMin) aff = kRelAffinityMin;
    if (aff > kRelAffinityMax) aff = kRelAffinityMax;
    std::int32_t dem = demandE3;
    if (dem < 500) dem = 500;
    if (dem > 2000) dem = 2000;
    const std::int32_t shift = aff * 50 / kRelAffinityMax;
    std::int32_t charge = (static_cast<std::int32_t>(t.chargeMultE3) - shift) * dem / 1000;
    std::int32_t pay = (static_cast<std::int32_t>(t.payMultE3) + shift) * dem / 1000;
    if (pay < 100) pay = 100;
    if (charge < pay + 100) charge = pay + 100;
    if (charge > 5000) charge = 5000;
    if (pay > charge - 100) pay = charge - 100;
    t.chargeMultE3 = static_cast<std::uint16_t>(charge);
    t.payMultE3 = static_cast<std::uint16_t>(pay);
    return t;
}

std::uint16_t barter_cap(const Inventory& inv, const Equipped* eq, int slot) {
    if (slot < 0 || slot >= kInvSlots) return 0;
    const ItemSlot& s = inv.slots[slot];
    if (!item_valid(s.item) || s.count == 0) return 0;
    std::uint16_t cap = static_cast<std::uint16_t>(s.count - (slot_equipped(eq, slot) ? 1 : 0));
    if (item_inst(s.item) != 0 && cap > 1) cap = 1;
    return cap;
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
            p.takeCost += lot_value(their.slots[i].item, n, their.slots[i].charge, terms.chargeMultE3);
        }
        if (const std::uint16_t n = barter_offered(offer, BarterSide::Own, own, ownEq, i)) {
            p.anyMarked = true;
            p.givePay += lot_value(own.slots[i].item, n, own.slots[i].charge, terms.payMultE3);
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
    if (&own == &their) return BarterPreview{};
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

bool barter_request_push(BarterRequestQueue& q, const BarterRequest& req) {
    if (req.ownId == kInvalidNpc || req.theirId == kInvalidNpc || req.ownId == req.theirId)
        return false;
    if (q.count >= kBarterQueueCap) {
        ++q.dropped;
        return false;
    }
    q.items[q.count++] = req;
    return true;
}

std::uint32_t barter_queue_step(BarterRequestQueue& q, NpcPool& pool,
                                const Registry* reg, EventBus* bus,
                                std::uint64_t tick,
                                BarterOutcome* out, std::uint32_t outCap) {
    const std::uint32_t n = q.count < kBarterQueueCap ? q.count : static_cast<std::uint32_t>(kBarterQueueCap);
    for (std::uint32_t i = 0; i < n; ++i) {
        const BarterRequest& req = q.items[i];
        BarterOutcome res{};
        res.actor = req.actor;
        res.partner = req.partner;
        res.ownId = req.ownId;
        res.theirId = req.theirId;

        if (req.ownId != req.theirId && pool.alive(req.ownId) && pool.alive(req.theirId)) {
            res.validActors = 1;
            const Equipped* ownEq =
                (reg != nullptr && reg->valid(req.actor)) ? reg->try_get<Equipped>(req.actor) : nullptr;
            const Equipped* theirEq =
                (reg != nullptr && reg->valid(req.partner)) ? reg->try_get<Equipped>(req.partner) : nullptr;
            const BarterTerms terms =
                req.useCustomTerms != 0
                    ? req.terms
                    : barter_terms_adjusted(
                          static_cast<Faction>(pool.faction(req.theirId)),
                          partner_affinity(pool, req.theirId, req.ownId),
                          req.demandE3);
            res.preview = barter_commit(pool.inventory(req.ownId), ownEq,
                                        pool.inventory(req.theirId), theirEq,
                                        req.offer, terms, req.credit);
            if (res.preview.ok && bus != nullptr) {
                const std::int64_t vol =
                    res.preview.takeCost > res.preview.givePay ? res.preview.takeCost : res.preview.givePay;
                const std::uint32_t packedVol =
                    vol <= 0 ? 0u : (vol > 0xFFFFFFFFll ? 0xFFFFFFFFu : static_cast<std::uint32_t>(vol));
                bus->publish(EventType::ItemTransferred, req.ownId, req.theirId, packedVol, tick);
                deed_publish(*bus, kVerbTrade, req.actor, pool.handle(req.theirId), req.pos, tick);
            }
        }
        if (out != nullptr && i < outCap) out[i] = res;
    }
    q.count = 0;
    return n;
}

} // namespace giga::game
