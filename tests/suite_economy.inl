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
}
