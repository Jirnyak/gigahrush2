#include "game/economy.h"

#include <cstdint>

#include "game/item_table.h"

namespace giga::game {

std::int32_t teller_deposit_cash(Inventory& inv, std::int32_t& account) {
    std::int32_t moved = 0;
    for (ItemSlot& s : inv.slots) {
        if (s.item != kItemRuble || s.count == 0) continue;
        if (account > INT32_MAX - static_cast<std::int32_t>(s.count)) break;
        account += s.count;
        moved += s.count;
        s = ItemSlot{};
    }
    return moved;
}

std::int32_t teller_withdraw_cash(Inventory& inv, std::int32_t& account,
                                  std::int32_t amount) {
    if (amount <= 0 || account <= 0) return 0;
    std::int32_t want = amount < account ? amount : account;
    std::int32_t landed = 0;
    while (want > 0) {
        const std::uint16_t chunk =
            static_cast<std::uint16_t>(want > 65535 ? 65535 : want);
        const std::uint16_t unplaced = inventory_give(inv, kItemRuble, chunk);
        landed += chunk - unplaced;
        want -= chunk;
        if (unplaced != 0) break;
    }
    account -= landed;
    return landed;
}

void record_floor(RunLedger& led, int floorZ) {
    const int a = floorZ < 0 ? -floorZ : floorZ;
    const int best = led.deepestFloor < 0 ? -led.deepestFloor : led.deepestFloor;
    if (a > best) {
        led.deepestFloor = floorZ;
        led.deepestBand = economy_band(floorZ);
    }
}

} // namespace giga::game
