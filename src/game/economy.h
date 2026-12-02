#pragma once

#include <cstdint>

#include "game/item_table.h"

namespace giga::game {

struct RunLedger {
    std::int64_t banked = 0;
    std::int32_t deepestFloor = 0; // подписанный: подвал [-127, +127] — та половина, что важна
    std::uint8_t deepestBand = 0;  // economy_band(deepestFloor)
};
static_assert(sizeof(RunLedger) == 16,
              "RunLedger — счёт рана, сейв пинит его размер; рост — руками "
              "вместе с kSaveVersion в той же правке");
static_assert(alignof(RunLedger) == 8);

// Отметить достигнутую глубину. |z|: глубина двунаправленная — крыша на +50
// так же далека от безопасности, как подвал на -50.
void record_floor(RunLedger& led, int floorZ);

// Вся наличка из карманов -> banked. Возвращает сдвинутую сумму.
std::int32_t teller_deposit_cash(Inventory& inv, RunLedger& led);

// banked -> монеты в сумку, не больше `amount`. Возвращает то, что легло.
std::int32_t teller_withdraw_cash(Inventory& inv, RunLedger& led,
                                  std::int32_t amount);

} // namespace giga::game
