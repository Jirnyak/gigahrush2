#pragma once

#include <cstdint>
#include <limits>

#include "game/equip.h"
#include "game/inventory.h"
#include "game/item_instance.h"

namespace giga {

inline constexpr std::int32_t kWholeStack = std::numeric_limits<std::uint16_t>::max();

struct InvUiRequest {
    enum class Kind : std::uint8_t {
        None, Equip, Unequip, Use, Drop, Repair, Take, Give, TakeAll,
        Offer, Commit
    };
    Kind kind = Kind::None;
    std::uint8_t slot = 0;               // индекс клетки 0..63
    game::EquipSlot eqSlot = game::EquipSlot::None;  // для Unequip
    bool other = false;
    std::int32_t n = 0;
};

struct InvUiState {
    int sel = 0;       // выбранная клетка своей сетки 0..63
    int selOther = 0;  // выбранная клетка чужой стороны
    bool focusOther = false;  // Tab: чья сетка держит курсор
};

struct InvUiSide {
    const char* title = "";
    const game::ItemSlot* slots = nullptr;
    int count = 0;
};

// Режим = политика, не второе окно ([inventory.md]). Self-режим: всё можно.
// Контейнер/торговля добавят вторую сетку и цену — сюда же, не копией виджета.
struct InvUiPolicy {
    const char* title = "ИНВЕНТАРЬ";
    bool allowEquip = true;
    bool allowUse = true;
    bool allowDrop = true;
    bool allowRepair = true;  // починка у станции рецепта ([craft.h])
    bool deal = false;
    const std::uint16_t* ownQty = nullptr;
    const std::uint16_t* otherQty = nullptr;
    const std::uint16_t* ownCap = nullptr;
    const std::uint16_t* otherCap = nullptr;
    const char* dealLine = nullptr;  // строка баланса; амбер при dealOk
    bool dealOk = false;             // сделка подписуема (красит строку/T)
    const game::ItemInstances* instances = nullptr;
};

InvUiRequest inventory_ui_draw(InvUiState& st, const InvUiPolicy& policy,
                               const game::Inventory& inv,
                               const game::Equipped* eq,
                               std::uint32_t carriedG,
                               std::uint32_t capacityG = 0,
                               const InvUiSide* other = nullptr);

} // namespace giga
