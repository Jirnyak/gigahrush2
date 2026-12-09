#include <cstdio>
#include <cstring>
#include <limits>

#include "game/container.h"
#include "game/economy.h"
#include "game/item_table.h"
#include "game/loot_roll.h"
#include "game/ranged_table.h"

static void test_economy_all() {
    { // ---- the teller: account <-> coins, clamped by physics ----
        Inventory inv{};
        std::int32_t led = 0;
        CHECK(inventory_give(inv, money_unit(), 65535) == 0);
        CHECK(inventory_give(inv, money_unit(), 465) == 0);   // second stack
        CHECK(teller_deposit_cash(inv, led) == 66000);
        CHECK(led == 66000);
        CHECK(inv.empty());
        // Depositing an empty bag is a zero, not an error.
        CHECK(teller_deposit_cash(inv, led) == 0);

        // Withdraw a slice; the account shrinks by exactly what LANDED.
        CHECK(teller_withdraw_cash(inv, led, 1000) == 1000);
        CHECK(led == 65000);
        std::int64_t cash = 0;
        for (const ItemSlot& sl : inv.slots)
            if (sl.item == money_unit()) cash += sl.count;
        CHECK(cash == 1000);
        CHECK(led + cash == 66000);
        // Asking past the account clamps to it...
        CHECK(teller_withdraw_cash(inv, led, 90000) == 65000);
        CHECK(led == 0);
        // ...and a FULL bag under-withdraws, coins staying banked, none minted
        // into the void.
        led = 500;
        Inventory full{};
        ItemId one = kInvalidItem;
        for (const ItemId i : item_rows())
            if (item_def(i).parPct == 0 && item_def(i).stackMax == 1) { one = i; break; }
        CHECK(one != kInvalidItem);
        for (int i = 0; i < kInvSlots; ++i) full.slots[i] = ItemSlot{one, 1};
        CHECK(teller_withdraw_cash(full, led, 500) == 0);
        CHECK(led == 500);
        // Ноль и отрицательная сумма — no-op, а не перевод со сменой знака.
        CHECK(teller_withdraw_cash(inv, led, 0) == 0);
        CHECK(teller_withdraw_cash(inv, led, -500) == 0);
        CHECK(led == 500);
        std::fprintf(stderr,
                     "[economy] teller: 66,000 in two stacks banked whole; "
                     "withdraw clamps to account and to bag space\n");
    }
    {
        const ItemId rub = money_unit();
        ItemId goods = kInvalidItem;
        ItemId hi = kInvalidItem;
        ItemId gun = kInvalidItem;
        ItemId filler = kInvalidItem;
        for (const ItemId i : item_rows()) {
            const ItemDef& d = item_def(i);
            if (d.parPct == 0 && d.value > 0 && d.stackMax >= 5 &&
                d.stackMax <= 1000 && goods == kInvalidItem)
                goods = i;
            if (d.parPct == 0 &&
                (hi == kInvalidItem || d.value > item_def(hi).value))
                hi = i;
            if (gun == kInvalidItem && d.stackMax == 1 && d.value > 0 &&
                ranged_for_item(i) != nullptr && !ranged_is_thrown(i) &&
                ranged_for_item(i)->magazine >= 5)
                gun = i;
        }
        for (const ItemId i : item_rows()) {
            const ItemDef& d = item_def(i);
            if (i != gun && i != goods && d.parPct == 0 && d.stackMax == 1) {
                filler = i;
                break;
            }
        }
        CHECK(rub != kInvalidItem && goods != kInvalidItem && hi != kInvalidItem &&
              gun != kInvalidItem && filler != kInvalidItem);

        Inventory nearCap{};
        nearCap.slots[0] = ItemSlot{rub, 100};
        std::int32_t acc = std::numeric_limits<std::int32_t>::max() - 50;
        CHECK(teller_deposit_cash(nearCap, acc) == 50);
        CHECK(acc == std::numeric_limits<std::int32_t>::max());
        CHECK(inventory_money(nearCap) == 50);
        CHECK(teller_deposit_cash(nearCap, acc) == 0);
        CHECK(inventory_money(nearCap) == 50);

        Inventory mixed{};
        mixed.slots[0] = ItemSlot{ItemId{9999}, 5};
        mixed.slots[1] = ItemSlot{goods, 2};
        mixed.slots[2] = ItemSlot{rub, 300};
        std::int32_t negAcc = -100;
        CHECK(teller_deposit_cash(mixed, negAcc) == 300 && negAcc == 200);
        CHECK(mixed.slots[1].item == goods && mixed.slots[1].count == 2);

        RunLedger rl{};
        record_floor(rl, std::numeric_limits<int>::min());
        CHECK(rl.deepestFloor == std::numeric_limits<int>::min() && rl.deepestBand == 4);
        record_floor(rl, 12);
        CHECK(rl.deepestFloor == std::numeric_limits<int>::min() && rl.deepestBand == 4);

        const BarterTerms terms = barter_terms_for(Faction::Citizens);
        Inventory selfBag{};
        selfBag.slots[0] = ItemSlot{rub, 1000};
        selfBag.slots[1] = ItemSlot{rub, 10};
        const Inventory selfSnap = selfBag;
        BarterOffer selfOffer{};
        CHECK(barter_offer_step(selfOffer, BarterSide::Own, selfBag, nullptr, 0, 1000) == 1000);
        CHECK(barter_offer_step(selfOffer, BarterSide::Their, selfBag, nullptr, 1, 10) == 10);
        CHECK(!barter_preview(selfBag, nullptr, selfBag, nullptr, selfOffer, terms).ok);
        CHECK(!barter_commit(selfBag, nullptr, selfBag, nullptr, selfOffer, terms).ok);
        CHECK(std::memcmp(&selfBag, &selfSnap, sizeof(Inventory)) == 0);

        Inventory stepBag{};
        stepBag.slots[0] = ItemSlot{rub, 50};
        BarterOffer stepOffer{};
        CHECK(barter_offer_step(stepOffer, BarterSide::Own, stepBag, nullptr, 0, 10) == 10 &&
              barter_offer_step(stepOffer, BarterSide::Own, stepBag, nullptr, 0,
                                std::numeric_limits<std::int32_t>::max()) == 50);
        CHECK(barter_offer_step(stepOffer, BarterSide::Own, stepBag, nullptr, 0,
                                std::numeric_limits<std::int32_t>::min()) == 0);
        CHECK(barter_offered(stepOffer, static_cast<BarterSide>(99), stepBag, nullptr, 0) == 0 &&
              barter_offer_step(stepOffer, static_cast<BarterSide>(99), stepBag, nullptr, 0, 5) == 0);

        Inventory emptyBag{}, richBag{};
        BarterOffer bigOffer{};
        for (int i = 0; i < kInvSlots; ++i) {
            richBag.slots[i] = ItemSlot{hi, 65535};
            barter_offer_step(bigOffer, BarterSide::Their, richBag, nullptr, i, 65535);
        }
        const BarterPreview huge =
            barter_preview(emptyBag, nullptr, richBag, nullptr, bigOffer,
                           BarterTerms{65535, 65535});
        CHECK(huge.takeCost > 0 && huge.cash == huge.takeCost && !huge.covered && !huge.ok);

        Inventory buyer{}, seller{};
        for (int i = 0; i < kInvSlots - 1; ++i) buyer.slots[i] = ItemSlot{filler, 1};
        seller.slots[0] = ItemSlot{gun, 1, 3};
        seller.slots[1] = ItemSlot{gun, 1, 5};
        BarterOffer twoGuns{};
        barter_offer_step(twoGuns, BarterSide::Their, seller, nullptr, 0, 1);
        barter_offer_step(twoGuns, BarterSide::Their, seller, nullptr, 1, 1);
        const Inventory buyerSnap = buyer;
        const Inventory sellerSnap = seller;
        CHECK(barter_preview(buyer, nullptr, seller, nullptr, twoGuns, terms, 1000000000LL).ok);
        const BarterPreview failCommit =
            barter_commit(buyer, nullptr, seller, nullptr, twoGuns, terms, 1000000000LL);
        CHECK(!failCommit.ok && !failCommit.covered && failCommit.creditUsed == 0);
        CHECK(std::memcmp(&buyer, &buyerSnap, sizeof(Inventory)) == 0 &&
              std::memcmp(&seller, &sellerSnap, sizeof(Inventory)) == 0);
        buyer.slots[kInvSlots - 2] = ItemSlot{};
        const BarterPreview okCommit =
            barter_commit(buyer, nullptr, seller, nullptr, twoGuns, terms, 1000000000LL);
        CHECK(okCommit.ok && okCommit.creditUsed > 0);
        bool foundMag3 = false, foundMag5 = false;
        for (const ItemSlot& s : buyer.slots) {
            if (s.item == gun && s.count == 1 && s.charge == 3) foundMag3 = true;
            if (s.item == gun && s.count == 1 && s.charge == 5) foundMag5 = true;
        }
        CHECK(foundMag3 && foundMag5 && seller.empty());

        Registry reg;
        EventBus bus;
        bus.init();
        const Entity box = reg.create();
        reg.emplace<Transform>(box, Transform{});
        Container& boxC = reg.emplace<Container>(box, Container{});
        boxC.inv.slots[0] = ItemSlot{goods, 5};
        boxC.inv.slots[1] = ItemSlot{gun, 1, 4};
        CHECK(container_take_slot(reg, box, boxC.inv, 0, 5, &bus) == 0 &&
              boxC.inv.slots[0].count == 5 && bus.size() == 0);
        CHECK(container_put(reg, box, boxC.inv.slots[0], 5, &bus) == 0 &&
              boxC.inv.slots[0].count == 5 && bus.size() == 0);

        Inventory dst{};
        CHECK(container_take_slot(reg, box, dst, 0, 0, &bus) == 0 &&
              container_take_slot(reg, box, dst, -1, 1, &bus) == 0 &&
              container_take_slot(reg, box, dst, kInvSlots, 1, &bus) == 0);
        ItemSlot badSlot{ItemId{9999}, 3};
        publish_item_supply(reg, box, kInvalidItem, 5, &bus);
        CHECK(container_put(reg, box, badSlot, 3, &bus) == 0 &&
              badSlot.count == 3 && bus.size() == 0);

        Inventory fullDst{};
        for (int i = 0; i < kInvSlots; ++i) fullDst.slots[i] = ItemSlot{filler, 1};
        CHECK(container_take_slot(reg, box, fullDst, 0, 5, &bus) == 0 &&
              boxC.inv.slots[0].count == 5);

        Inventory partDst{};
        const std::uint16_t smax = item_def(goods).stackMax;
        for (int i = 0; i < kInvSlots - 1; ++i) partDst.slots[i] = ItemSlot{filler, 1};
        partDst.slots[kInvSlots - 1] =
            ItemSlot{goods, static_cast<std::uint16_t>(smax - 2)};
        const std::uint16_t movedPart = container_take_slot(reg, box, partDst, 0, 5, &bus);
        CHECK(movedPart == 2 && boxC.inv.slots[0].count == 3 &&
              partDst.slots[kInvSlots - 1].count == smax);

        Inventory gunBag{};
        CHECK(container_take_slot(reg, box, gunBag, 1, 65535, &bus) == 1 &&
              boxC.inv.slots[1].item == kInvalidItem &&
              gunBag.slots[0].item == gun && gunBag.slots[0].charge == 4);
        CHECK(container_put(reg, box, gunBag.slots[0], 65535, &bus) == 1 &&
              gunBag.empty() && boxC.inv.slots[1].item == gun &&
              boxC.inv.slots[1].charge == 4);

        const int sweepFloors[5] = {0, -5, -15, -26, -45};
        int badProfiles = 0;
        for (std::uint8_t p = 0; p < kLootProfileCount; ++p) {
            for (int fl : sweepFloors) {
                const std::uint32_t sd =
                    static_cast<std::uint32_t>(p * 97u) ^ static_cast<std::uint32_t>(fl * 131);
                Inventory invA{}, invB{};
                const LootOut outA = loot_by_profile(p, fl, sd, invA);
                const LootOut outB = loot_by_profile(p, fl, sd, invB);
                CHECK_LOOP(badProfiles, std::memcmp(&invA, &invB, sizeof(Inventory)) == 0);
                CHECK_LOOP(badProfiles, outA.spent == outB.spent && outA.items == outB.items &&
                                            outA.gun == outB.gun && outA.ammo == outB.ammo &&
                                            outA.cash == outB.cash && outA.bank == outB.bank);
                const std::int64_t cap =
                    2 * static_cast<std::int64_t>(loot_query_of(kLootProfiles[p], fl).budget);
                std::int64_t totalVal = 0;
                for (const ItemSlot& s : invA.slots) {
                    if (s.item == kInvalidItem && s.count == 0) continue;
                    CHECK_LOOP(badProfiles, item_valid(s.item) && s.count > 0 &&
                                                s.count <= item_def(s.item).stackMax);
                    if (item_valid(s.item))
                        totalVal += static_cast<std::int64_t>(item_def(s.item).value) * s.count;
                }
                CHECK_LOOP(badProfiles, totalVal == outA.spent && outA.spent >= 0 &&
                                            outA.spent <= cap && outA.cash >= 0 && outA.bank >= 0);
            }
        }
        CHECK(badProfiles == 0);

        Inventory edgeInv{};
        const LootOut oobProf = loot_by_profile(kLootProfileCount, -10, 1u, edgeInv);
        CHECK(oobProf.spent == 0 && oobProf.items == 0 && edgeInv.empty());

        LootQuery negQ{};
        negQ.budget = -500;
        negQ.itemsMin = 1;
        negQ.itemsMax = 3;
        negQ.catPct[0] = 100;
        negQ.cashPct = 50;
        negQ.cashItem = rub;
        negQ.bankPct = 50;
        const LootOut negOut = loot_roll(negQ, 7u, edgeInv);
        CHECK(negOut.spent == 0 && negOut.items == 0 && negOut.cash == 0 &&
              negOut.bank == 0 && edgeInv.empty());

        LootQuery zeroW{};
        zeroW.budget = 50000;
        zeroW.itemsMin = 2;
        zeroW.itemsMax = 4;
        const LootOut zeroWOut = loot_roll(zeroW, 9u, edgeInv);
        CHECK(zeroWOut.spent == 0 && zeroWOut.items == 0 && edgeInv.empty());

        LootQuery zeroMax{};
        zeroMax.budget = 50000;
        zeroMax.itemsMin = 3;
        zeroMax.itemsMax = 0;
        zeroMax.catPct[0] = 100;
        const LootOut zeroMaxOut = loot_roll(zeroMax, 11u, edgeInv);
        CHECK(zeroMaxOut.spent == 0 && zeroMaxOut.items == 0 && edgeInv.empty());

        CHECK(loot_query_of(kLootProfiles[0], std::numeric_limits<int>::min()).budget ==
              loot_query_of(kLootProfiles[0], -50).budget);
        CHECK(record_wealth(0, 1u) == 0 && record_wealth(-100, 1u) == 0 &&
              record_wealth(std::numeric_limits<std::int32_t>::max(), 42u) >= 0);
    }
}
