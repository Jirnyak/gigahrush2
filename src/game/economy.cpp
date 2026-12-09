#include "game/economy.h"

#include <cstdint>
#include <limits>

#include "game/item_table.h"

namespace giga::game {

std::int32_t teller_deposit_cash(Inventory& inv, std::int32_t& account) {
    std::int32_t moved = 0;
    constexpr std::int64_t kMax = std::numeric_limits<std::int32_t>::max();
    for (ItemSlot& s : inv.slots) {
        if (s.count == 0 || !item_valid(s.item)) continue;
        const ItemDef& d = item_def(s.item);
        if (d.value <= 0 || d.parPct == 0) continue;
        const std::int64_t worth =
            static_cast<std::int64_t>(d.value) * s.count * d.parPct / 100;
        if (worth <= 0) continue;
        const std::int64_t roomAcc = kMax - static_cast<std::int64_t>(account);
        const std::int64_t roomMoved = kMax - static_cast<std::int64_t>(moved);
        const std::int64_t room = roomAcc < roomMoved ? roomAcc : roomMoved;
        if (room <= 0) break;
        if (worth <= room) {
            account += static_cast<std::int32_t>(worth);
            moved += static_cast<std::int32_t>(worth);
            s = ItemSlot{};
            continue;
        }
        const std::int64_t unitNum = static_cast<std::int64_t>(d.value) * d.parPct;
        if (unitNum % 100 != 0) continue;
        const std::int64_t unit = unitNum / 100;
        if (unit <= 0) continue;
        const std::int64_t take = room / unit;
        if (take <= 0 || take >= s.count) continue;
        const std::int64_t add = take * unit;
        account += static_cast<std::int32_t>(add);
        moved += static_cast<std::int32_t>(add);
        s.count = static_cast<std::uint16_t>(s.count - take);
    }
    return moved;
}

std::int32_t teller_withdraw_cash(Inventory& inv, std::int32_t& account,
                                  std::int32_t amount) {
    const ItemId unit = money_unit();
    if (amount <= 0 || account <= 0 || unit == kInvalidItem) return 0;
    const std::int32_t face = item_def(unit).value;
    if (face <= 0) return 0;
    std::int32_t want = (amount < account ? amount : account) / face;
    std::int32_t landed = 0;
    while (want > 0) {
        const std::uint16_t chunk =
            static_cast<std::uint16_t>(want > 65535 ? 65535 : want);
        const std::uint16_t unplaced = inventory_give(inv, unit, chunk);
        landed += chunk - unplaced;
        want -= chunk;
        if (unplaced != 0) break;
    }
    const std::int32_t paid = static_cast<std::int32_t>(
        static_cast<std::int64_t>(landed) * face);
    account -= paid;
    return paid;
}

void record_floor(RunLedger& led, int floorZ) {
    const std::int64_t a = floorZ < 0 ? -static_cast<std::int64_t>(floorZ)
                                      : static_cast<std::int64_t>(floorZ);
    const std::int64_t best = led.deepestFloor < 0
                                  ? -static_cast<std::int64_t>(led.deepestFloor)
                                  : static_cast<std::int64_t>(led.deepestFloor);
    if (a > best) {
        led.deepestFloor = floorZ;
        const int safeFloor =
            floorZ == std::numeric_limits<int>::min()
                ? std::numeric_limits<int>::max()
                : floorZ;
        led.deepestBand = economy_band(safeFloor);
    }
}

} // namespace giga::game
