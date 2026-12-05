namespace barter_detail {

// A goods row with a real price and a stack: barter math is exercised on it.
inline ItemId priced_goods(std::int32_t minValue, std::uint16_t minStack) {
    for (const ItemId i : item_rows()) {
        const ItemDef& d = item_def(i);
        if (d.parPct != 0) continue;
        if (d.value >= minValue && d.stackMax >= minStack) return i;
    }
    return kInvalidItem;
}

inline BarterOffer whole(const Inventory& own, std::uint64_t ownMask, const Inventory& their,
                         std::uint64_t theirMask) {
    BarterOffer o{};
    for (int i = 0; i < kInvSlots; ++i) {
        if ((ownMask >> i) & 1u) barter_offer_step(o, BarterSide::Own, own, nullptr, i, 0xFFFF);
        if ((theirMask >> i) & 1u) barter_offer_step(o, BarterSide::Their, their, nullptr, i, 0xFFFF);
    }
    return o;
}

inline bool same_inventory(const Inventory& a, const Inventory& b) {
    return std::memcmp(&a, &b, sizeof(Inventory)) == 0;
}

} // namespace barter_detail

static void barter_marked_money_covers() {
    using namespace barter_detail;
    const BarterTerms t = barter_terms_for(Faction::Citizens);
    const ItemId goods = priced_goods(100, 4);
    const ItemId rub = money_unit();
    CHECK(goods != kInvalidItem && rub != kInvalidItem);
    const std::int64_t face = item_def(goods).value;
    const std::int64_t cost = face * 4 * 1150 / 1000;

    Inventory mine, theirs;
    mine.slots[0] = ItemSlot{rub, static_cast<std::uint16_t>(cost)};
    mine.slots[1] = ItemSlot{rub, 1000};
    theirs.slots[0] = ItemSlot{goods, 4};

    BarterPreview p = barter_preview(mine, nullptr, theirs, nullptr, barter_detail::whole(mine, 0ull, theirs, 1ull), t);
    CHECK(p.takeCost == cost);
    CHECK(p.cash == cost);
    CHECK(!p.covered);
    CHECK(!p.ok);

    p = barter_preview(mine, nullptr, theirs, nullptr, barter_detail::whole(mine, 1ull, theirs, 1ull), t);
    CHECK(p.givePay == cost);
    CHECK(p.cash == 0);
    CHECK(p.ok);

    const BarterPreview done = barter_commit(mine, nullptr, theirs, nullptr, barter_detail::whole(mine, 1ull, theirs, 1ull), t);
    CHECK(done.ok);
    std::int64_t myGoods = 0;
    for (const ItemSlot& sl : mine.slots)
        if (sl.item == goods) myGoods += sl.count;
    CHECK(myGoods == 4);
    CHECK(inventory_money(mine) == 1000);
    CHECK(inventory_money(theirs) == cost);
}

static void barter_no_change() {
    using namespace barter_detail;
    const BarterTerms t = barter_terms_for(Faction::Citizens);
    const ItemId goods = priced_goods(1000, 1);
    const ItemId rub = money_unit();
    CHECK(goods != kInvalidItem && rub != kInvalidItem);
    const std::int64_t pay = item_def(goods).value * 850 / 1000;

    Inventory mine, theirs;
    mine.slots[0] = ItemSlot{goods, 1};
    theirs.slots[0] = ItemSlot{rub, static_cast<std::uint16_t>(pay + 1)};
    const Inventory mine0 = mine, theirs0 = theirs;

    BarterPreview p = barter_commit(mine, nullptr, theirs, nullptr, barter_detail::whole(mine, 1ull, theirs, 1ull), t);
    CHECK(p.cash == 1);
    CHECK(!p.ok);
    CHECK(same_inventory(mine, mine0));
    CHECK(same_inventory(theirs, theirs0));

    theirs.slots[0] = ItemSlot{rub, static_cast<std::uint16_t>(pay - 1)};
    p = barter_commit(mine, nullptr, theirs, nullptr, barter_detail::whole(mine, 1ull, theirs, 1ull), t);
    CHECK(p.ok);
    CHECK(p.cash == -1);
    CHECK(inventory_money(mine) == pay - 1);
    CHECK(inventory_money(theirs) == 0);
}

static void barter_money_at_par() {
    const BarterTerms t = barter_terms_for(Faction::Wild);  // worst payer
    Inventory mine, theirs;
    // Marking a ruble stack IS legal and counts at par — otherwise making
    // change would tax itself and two marked rubles would buy one of goods.
    mine.slots[0] = ItemSlot{money_unit(), 100};
    theirs.slots[0] = ItemSlot{money_unit(), 100};
    const BarterPreview p =
        barter_preview(mine, nullptr, theirs, nullptr, barter_detail::whole(mine, 1ull, theirs, 1ull), t);
    CHECK(p.takeCost == 100);   // not 115
    CHECK(p.givePay == 100);    // not 72
    CHECK(p.cash == 0);
    CHECK(p.ok);
}

static void barter_worn_gear_is_blocked() {
    using namespace barter_detail;
    const BarterTerms t = barter_terms_for(Faction::Citizens);
    ItemId wpn = kInvalidItem;
    for (const ItemId i : item_rows())
        if (static_cast<EquipSlot>(item_def(i).equipSlot) == EquipSlot::Weapon) {
            wpn = i;
            break;
        }
    CHECK(wpn != kInvalidItem);

    Inventory mine, theirs;
    mine.slots[3] = ItemSlot{wpn, 1};
    CHECK(inventory_give(theirs, money_unit(), 60000) == 0);
    Equipped eq{};
    CHECK(equip_item(mine, eq, 3));

    const Inventory mine0 = mine, theirs0 = theirs;
    BarterPreview p = barter_preview(mine, &eq, theirs, nullptr, barter_detail::whole(mine, 1ull << 3, theirs, 0ull), t);
    CHECK(!p.anyMarked);
    CHECK(!p.ok);
    p = barter_commit(mine, &eq, theirs, nullptr, barter_detail::whole(mine, 1ull << 3, theirs, 0ull), t);
    CHECK(!p.ok);
    CHECK(same_inventory(mine, mine0));
    CHECK(same_inventory(theirs, theirs0));

    // Take it off and the same slot trades. Selling your weapon is a choice,
    // never a trap — the block is on the DECISION, not the item.
    CHECK(unequip_slot(eq, EquipSlot::Weapon));
    p = barter_commit(mine, &eq, theirs, nullptr, barter_detail::whole(mine, 1ull << 3, theirs, 0ull), t);
    CHECK(p.ok);
}

static void barter_full_bag_aborts_whole() {
    using namespace barter_detail;
    const BarterTerms t = barter_terms_for(Faction::Citizens);
    const ItemId goods = priced_goods(30, 1);
    ItemId filler = kInvalidItem;
    for (const ItemId i : item_rows())
        if (i != goods && item_def(i).parPct == 0 && item_def(i).stackMax == 1) {
            filler = i;
            break;
        }
    CHECK(goods != kInvalidItem && filler != kInvalidItem);

    Inventory mine, theirs;
    for (int i = 0; i < kInvSlots - 1; ++i) mine.slots[i] = ItemSlot{filler, 1};
    mine.slots[kInvSlots - 1] = ItemSlot{money_unit(), 60000};
    theirs.slots[0] = ItemSlot{goods, 1};
    theirs.slots[1] = ItemSlot{goods, 1};

    const Inventory mine0 = mine, theirs0 = theirs;
    const BarterPreview p =
        barter_commit(mine, nullptr, theirs, nullptr,
                      barter_detail::whole(mine, 1ull << (kInvSlots - 1), theirs, 3ull), t);
    CHECK(!p.ok);
    CHECK(same_inventory(mine, mine0));
    CHECK(same_inventory(theirs, theirs0));
}

static void barter_condition_travels() {
    using namespace barter_detail;
    const BarterTerms t = barter_terms_for(Faction::Citizens);
    const ItemId goods = priced_goods(10, 1);
    CHECK(goods != kInvalidItem);
    Inventory mine, theirs;
    theirs.slots[0] = ItemSlot{goods, 1, 77};   // a worn instance
    CHECK(inventory_give(mine, money_unit(), 60000) == 0);

    const BarterPreview p =
        barter_commit(mine, nullptr, theirs, nullptr, barter_detail::whole(mine, 1ull, theirs, 1ull), t);
    CHECK(p.ok);
    bool found = false;
    for (const ItemSlot& s : mine.slots)
        if (s.item == goods) {
            found = true;
            CHECK(s.condition == 77);   // still worn: no dup-repair via trade
        }
    CHECK(found);
}

// --- the pockets that make the market real ([population.cpp] seed_pocket) ---
static void barter_crowd_has_pockets() {
    NpcPool pool;
    pool.init();
    seed_floor_population(pool, /*floor=*/-26, /*n=*/200, /*seed=*/77u);

    std::uint32_t withGoods = 0, withCash = 0, armedOrWearable = 0;
    std::int64_t cashTotal = 0;
    for (NpcId id = 0; id < 200; ++id) {
        const Inventory& inv = pool.inventory(id);
        bool goods = false;
        for (const ItemSlot& sl : inv.slots) {
            if (!item_valid(sl.item) || sl.count == 0) continue;
            if (item_def(sl.item).parPct != 0) {
                ++withCash;
                cashTotal += sl.count;
                continue;
            }
            goods = true;
            const ItemDef& d = item_def(sl.item);
            const LootProfile* lo = loot_profile_pick(kLootProfiles, kLootProfileCount,
                                                pool.faction(id), nullptr);
            const bool weapon =
                static_cast<ItemCategory>(d.category) == ItemCategory::Weapon;
            const bool wearable =
                !weapon && static_cast<EquipSlot>(d.equipSlot) != EquipSlot::None;
            const std::size_t wc = static_cast<std::size_t>(ItemCategory::Weapon);
            if ((weapon && (lo == nullptr || lo->catPct[wc] == 0)) ||
                (wearable && (lo == nullptr || lo->wearPct == 0)))
                ++armedOrWearable;
        }
        if (goods) ++withGoods;
        CHECK(inventory_mass_g(inv) <= carry_capacity_g(pool.rpg(id)));
    }
    // A market, not a jackpot: most people carry SOMETHING; arms only where the
    // faction's profile puts them.
    CHECK(withGoods > 100);          // ~3/4 draw at least one possession
    CHECK(withCash > 150);           // cash is near-universal at depth
    CHECK(armedOrWearable == 0);
    CHECK(cashTotal > 0);
    // Deterministic: the same seed builds the same pockets, coin for coin.
    NpcPool again;
    again.init();
    seed_floor_population(again, -26, 200, 77u);
    bool identical = true;
    for (NpcId id = 0; id < 200; ++id)
        if (std::memcmp(&pool.inventory(id), &again.inventory(id),
                        sizeof(Inventory)) != 0)
            identical = false;
    CHECK(identical);
    std::fprintf(stderr,
                 "[barter] pockets at -26: %u/200 carry goods, %u/200 carry "
                 "cash (%lld rub total), 0 armed\n",
                 withGoods, withCash, static_cast<long long>(cashTotal));
}

static void barter_round_trip_conserves_value() {
    Inventory ti;
    ItemId goods = kInvalidItem;
    for (const ItemId i : item_rows())
        if (item_def(i).parPct == 0 && item_def(i).value >= 20 && item_def(i).stackMax >= 10) {
            goods = i;
            break;
        }
    CHECK(goods != kInvalidItem);
    if (goods == kInvalidItem) return;
    ti.slots[0] = ItemSlot{goods, 10};
    CHECK(inventory_give(ti, money_unit(), 5000) == 0);
    Inventory mine;
    CHECK(inventory_give(mine, money_unit(), 5000) == 0);
    const std::int32_t worth0 = inventory_value(mine);
    const BarterTerms terms = barter_terms_for(Faction::Citizens);
    const BarterPreview buy = barter_commit(mine, nullptr, ti, nullptr, barter_detail::whole(mine, 1ull, ti, 1ull), terms);
    CHECK(buy.ok);
    CHECK(buy.cash < 0);
    std::uint64_t sellMark = 0;
    for (int i = 0; i < kInvSlots; ++i)
        if (mine.slots[i].item == goods) {
            sellMark = 1ull << i;
            break;
        }
    CHECK(sellMark != 0);
    const BarterPreview sell = barter_commit(mine, nullptr, ti, nullptr, barter_detail::whole(mine, sellMark, ti, 0ull), terms);
    CHECK(sell.ok);
    CHECK(inventory_value(mine) < worth0);
    CHECK(inventory_value(mine) + inventory_value(ti) == worth0 + item_def(goods).value * 10 + 5000);
}

static void test_barter_all() {
    barter_round_trip_conserves_value();
    barter_crowd_has_pockets();
    barter_marked_money_covers();
    barter_no_change();
    barter_money_at_par();
    barter_worn_gear_is_blocked();
    barter_full_bag_aborts_whole();
    barter_condition_travels();
    std::fprintf(stderr,
                 "[barter] deal laws hold: marked money covers, no change, "
                 "par money, worn-gear block, atomicity, wear rides\n");
}
