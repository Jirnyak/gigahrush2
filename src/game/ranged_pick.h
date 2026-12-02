#pragma once

#include "game/equip.h"
#include "game/inventory.h"
#include "game/item_table.h"

namespace giga::game {

ItemId equipped_ranged(const Inventory& inv, const Equipped* eq = nullptr);

ItemId equipped_throwable(const Inventory& inv);

} // namespace giga::game
