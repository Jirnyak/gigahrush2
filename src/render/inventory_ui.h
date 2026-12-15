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
        None, Equip, Unequip, Use, Drop, DropStack, Repair, Take, Give, TakeAll,
        Offer, Commit, AddAttr, TakePerk, BalanceRubles, MoveSlot, Sort
    };
    Kind kind = Kind::None;
    std::uint8_t slot = 0;               // индекс клетки 0..63 или attr/perk индекс
    game::EquipSlot eqSlot = game::EquipSlot::None;  // для Unequip/Equip
    bool other = false;
    std::int32_t n = 0;
    std::uint8_t dstSlot = 0;            // целевая клетка для MoveSlot
    std::uint8_t sortMode = 0;           // 0=Категория, 1=Вес, 2=Цена
};

struct InvUiState {
    int sel = 0;       // выбранная клетка своей сетки 0..63
    int selOther = 0;  // выбранная клетка чужой стороны
    bool focusOther = false;  // Tab: чья сетка держит курсор
    int activeTab = 0;        // 0 = Рюкзак, 1 = Лист и навыки
    bool perksOnlyAvailable = true;
    int perkCategory = 0;
    char perkFilter[48] = "";
    int sortMode = 0;         // 0=Категория, 1=Вес, 2=Цена
    std::array<std::int8_t, 5> hotbar{-1, -1, -1, -1, -1};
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
    const game::RpgStats* rpg = nullptr;
    const game::PerkMask* perksAllowed = nullptr;
    std::uint16_t maxHp = 0;
    std::uint16_t maxPsi = 0;
    const char* dealRateLine = nullptr;
    bool dealCanBalance = false;
    const char* keyInventory = "I";
    const char* keyMenu = "Esc";
};

InvUiRequest inventory_ui_draw(InvUiState& st, const InvUiPolicy& policy,
                               const game::Inventory& inv,
                               const game::Equipped* eq,
                               std::uint32_t carriedG,
                               std::uint32_t capacityG = 0,
                               const InvUiSide* other = nullptr);

} // namespace giga
