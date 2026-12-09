#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "game/barter.h"
#include "game/craft.h"
#include "game/deed.h"
#include "game/item_table.h"
#include "game/npc_pool.h"

namespace giga::game {

struct RunLedger {
    std::int32_t deepestFloor = 0; // подписанный: подвал [-127, +127] — та половина, что важна
    std::uint8_t deepestBand = 0;
};
static_assert(sizeof(RunLedger) == 8,
              "RunLedger — глубина рана, сейв пинит его размер; рост — руками "
              "вместе с kSaveVersion в той же правке");
static_assert(alignof(RunLedger) == 4);

void record_floor(RunLedger& led, int floorZ);

std::int32_t teller_deposit_cash(Inventory& inv, std::int32_t& account);

std::int32_t teller_withdraw_cash(Inventory& inv, std::int32_t& account,
                                  std::int32_t amount);

} // namespace giga::game
