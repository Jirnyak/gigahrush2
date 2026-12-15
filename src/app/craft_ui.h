#pragma once

#include "game/craft.h"
#include "game/equip.h"
#include "game/inventory.h"
#include <cstdint>
#include <type_traits>

namespace giga {

struct CraftUiRequest {
    enum class Kind : std::uint8_t { None, Craft, Disassemble };
    Kind kind = Kind::None;
    std::uint16_t recipeId = 0;
    std::uint8_t slot = 0;
    std::uint8_t count = 1;
};
static_assert(std::is_trivially_copyable_v<CraftUiRequest>);

CraftUiRequest draw_crafting_panel_ui(const game::CraftingState& crafting,
                                      const game::Inventory& inv,
                                      const game::Equipped* eq,
                                      game::InteractId currentStation);

CraftUiRequest draw_crafting_window_ui(bool* p_open,
                                       const game::CraftingState& crafting,
                                       const game::Inventory& inv,
                                       const game::Equipped* eq,
                                       game::InteractId currentStation);

}
