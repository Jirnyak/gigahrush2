#include <cstdio>

#include "game/economy.h"
#include "game/item_table.h"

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
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();
        const NpcId n1 = pool.spawn();
        const NpcId n2 = pool.spawn();
        const Entity e1 = reg.create();
        const Entity e2 = reg.create();
        pool.faction(n1) = static_cast<std::uint16_t>(Faction::Citizens);
        pool.account(n1) = 300;
        pool.account(n2) = 2000;
        (void)inventory_give(pool.inventory(n1), money_unit(), 1200);
        const ItemId band = item_by_string("bandage");
        pool.inventory(n1).slots[5] = ItemSlot{band, 1};
        (void)inventory_give(pool.inventory(n2), money_unit(), 500);

        CraftingState st{};
        craft_init(st);
        const ItemId kn = item_by_string("knife");
        craft_cost(kn, st.mat);

        CraftRequestQueue cq{};
        CraftRequest creq{};
        creq.kind = CraftReqKind::Craft;
        creq.count = 1;
        creq.item = kn;
        creq.station = craft_recipe(kn).station;
        creq.actorId = n1;
        creq.actor = e1;

        BarterRequestQueue bq{};
        BarterRequest breq{};
        breq.ownId = n2;
        breq.theirId = n1;
        breq.actor = e2;
        breq.partner = e1;
        barter_offer_step(breq.offer, BarterSide::Own, pool.inventory(n2), nullptr, 0, 20);
        barter_offer_step(breq.offer, BarterSide::Their, pool.inventory(n1), nullptr, 5, 1);

        TellerRequestQueue tq{};
        TellerRequest treq1{};
        treq1.kind = TellerReqKind::DepositAll;
        treq1.npcId = n1;
        treq1.actor = e1;
        TellerRequest treq2{};
        treq2.kind = TellerReqKind::Withdraw;
        treq2.npcId = n2;
        treq2.actor = e2;
        treq2.amount = 750;

        CHECK(craft_request_push(cq, creq));
        CHECK(barter_request_push(bq, breq));
        CHECK(teller_request_push(tq, treq1) && teller_request_push(tq, treq2));

        CraftOutcome co{};
        BarterOutcome bo{};
        TellerOutcome to[2]{};
        const EconomyDrainCounts dc = economy_drain_queues(
            &cq, &st, &bq, &tq, pool, &reg, &bus, 120u,
            &co, 1, &bo, 1, to, 2);
        CHECK(dc.craft == 1u && dc.barter == 1u && dc.teller == 2u);
        CHECK(co.ok == 1u && bo.preview.ok && to[0].ok == 1u && to[1].ok == 1u);
        CHECK(pool.account(n1) == 1520 && inventory_money(pool.inventory(n1)) == 0);
        CHECK(pool.account(n2) == 1250 && inventory_money(pool.inventory(n2)) == 1230);
        CHECK(pool.account(n1) + inventory_money(pool.inventory(n1)) +
              pool.account(n2) + inventory_money(pool.inventory(n2)) == 4000);
        CHECK(bus.cycle_count(EventType::ItemTransferred) == 3u);
        CHECK(bus.cycle_count(EventType::Deed) == 4u);

        pool.kill(n2);
        (void)teller_request_push(tq, treq2);
        TellerOutcome deadOut{};
        CHECK(teller_drain_requests(tq, pool, &bus, 200u, &deadOut, 1) == 1u);
        CHECK(deadOut.ok == 0u && deadOut.moved == 0 && pool.account(n2) == 1250);
    }
}
