#pragma once

#include <array>
#include <cstdint>
#include <limits>

#include "game/equip.h"
#include "game/inventory.h"
#include "game/item_instance.h"
#include "game/rpg.h"

namespace giga {

inline constexpr std::int32_t kWholeStack = std::numeric_limits<std::uint16_t>::max();

struct InvUiRequest {
    enum class Kind : std::uint8_t {
        None, Equip, Unequip, Use, Drop, DropStack, Take, Give, TakeAll,
        AddAttr, TakePerk, MoveSlot, Sort
    };
    Kind kind = Kind::None;
    // индекс клетки 0..63 или attr/perk индекс
    std::uint16_t slot = 0;
    // для Unequip/Equip
    game::EquipSlot eqSlot = game::EquipSlot::None;
    bool other = false;
    std::int32_t n = 0;
    // целевая клетка для MoveSlot
    std::uint8_t dstSlot = 0;
    // 0=Категория, 1=Вес, 2=Цена
    std::uint8_t sortMode = 0;
};

struct InvUiState {
    // выбранная клетка своей сетки 0..63
    int sel = 0;
    // выбранная клетка чужой стороны
    int selOther = 0;
    // Tab: чья сетка держит курсор
    bool focusOther = false;
    // 0 = Рюкзак, 1 = Лист и навыки
    int activeTab = 0;
    bool perksOnlyAvailable = true;
    char perkFilter[48] = "";
    // 0=Категория, 1=Вес, 2=Цена
    int sortMode = 0;
};

struct InvUiSide {
    const char* title = "";
    const game::ItemSlot* slots = nullptr;
    int count = 0;
};

// Режим = политика, не второе окно: чужая сетка — сюда же, не копией виджета.
struct InvUiPolicy {
    const char* title = "ИНВЕНТАРЬ";
    const game::RpgStats* rpg = nullptr;
    const game::MobDef* body = nullptr;
    const float* quantity = nullptr;
    const game::PerkMask* perksAllowed = nullptr;
    std::uint16_t maxHp = 0;
    std::uint16_t maxPsi = 0;
    const char* keyInventory = "I";
    const char* keyMenu = "Esc";
};

InvUiRequest inventory_ui_draw(InvUiState& st, const InvUiPolicy& policy,
                               const game::Inventory& inv,
                               const game::Equipped* eq,
                               std::uint32_t carriedG,
                               std::uint32_t capacityG = 0,
                               const InvUiSide* other = nullptr);

}
