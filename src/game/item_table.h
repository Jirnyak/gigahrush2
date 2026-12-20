#pragma once

#include "game/item_count.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>

#include "game/action_table.h"
#include "game/effect_table.h"
#include "game/equip_slot.h"
#include "game/inventory.h"
#include "game/prop_table.h"
#include "game/verb_table.h"

namespace giga::game {

enum class ItemCategory : std::uint8_t {
    Misc = 0,   // 268
    Weapon,     //  88
    Food,       //  22
    Medicine,   //  20
    Ammo,       //  17
    Tool,       //  17
    Drink,      //   9
    Key,        //   3
    Note,       //   2
    Count
};

inline constexpr std::size_t kItemResistChannels = 6;

struct ItemDef {
    std::int32_t value;
    std::uint32_t massG;
    std::uint16_t spawnWeight;
    // u16 ради рубля: деньги лежат стопкой до потолка u16 (65535)
    std::uint16_t stackMax;
    std::uint16_t durability;
    std::uint16_t light;
    std::uint8_t category;
    FormRole equipRole;
    ActionId useAction;
    std::int8_t resist[kItemResistChannels];
    std::uint8_t parPct;
    std::uint8_t tier;
    PropId prop;
};
static_assert(sizeof(ItemDef) == 32);
static_assert(alignof(ItemDef) == 4);
static_assert(std::is_trivially_copyable_v<ItemDef>);

// Generated from data/items.csv by tools/gen_item_table.py. Row N is item id N+1.
extern const std::array<ItemDef, kItemCount> kItemTable;
static_assert(kItemCount <= 0xFFFFu);

// Russian display names, parallel to kItemTable. Kept out of ItemDef so the row
// stays pointer-free and trivially serializable.
extern const std::array<const char*, kItemCount> kItemNames;
extern const std::array<const char*, kItemCount> kItemIdStrs;

extern const std::array<std::array<std::int16_t, kVerbCount>, kItemCount>
    kItemVerbs;

extern const std::array<std::uint32_t, kItemCount> kItemUseMs;
extern const std::array<std::uint16_t, kItemCount> kItemFlightLight;
extern const std::array<PoseId, kItemCount> kItemCarry;

inline constexpr std::size_t kItemEffectsMax = 3;
extern const std::array<std::array<EffectId, kItemEffectsMax>, kItemCount> kItemEffects;

// Item ids are 1-based; these are the only sanctioned way to index the table.
inline bool item_valid(ItemId id) {
    return item_row(id) != 0 && item_row(id) <= kItemCount;
}
inline const ItemDef& item_def(ItemId id) {
    return kItemTable[static_cast<std::size_t>(item_row(id)) - 1];
}
inline const char* item_name(ItemId id) {
    return kItemNames[static_cast<std::size_t>(item_row(id)) - 1];
}
struct ItemRowRange {
    struct It {
        std::uint32_t r;
        ItemId operator*() const { return item_of_row(r); }
        It& operator++() {
            ++r;
            return *this;
        }
        bool operator!=(const It& o) const { return r != o.r; }
    };
    It begin() const { return It{1}; }
    It end() const { return It{static_cast<std::uint32_t>(kItemCount) + 1}; }
};
inline constexpr ItemRowRange item_rows() { return {}; }

inline const std::array<std::int16_t, kVerbCount>& item_verbs(ItemId id) {
    return kItemVerbs[static_cast<std::size_t>(item_row(id)) - 1];
}
inline std::uint32_t item_use_ms(ItemId id) {
    return kItemUseMs[static_cast<std::size_t>(item_row(id)) - 1];
}
inline std::uint16_t item_flight_light(ItemId id) {
    return item_valid(id) ? kItemFlightLight[static_cast<std::size_t>(item_row(id)) - 1] : 0xFFFFu;
}
inline PoseId item_carry(ItemId id) {
    return item_valid(id) ? kItemCarry[static_cast<std::size_t>(item_row(id)) - 1] : PoseId::Count;
}
inline ActionId item_action(ItemId id) {
    return item_valid(id) ? item_def(id).useAction : static_cast<ActionId>(kActionCount);
}
inline std::span<const EffectId> item_effects(ItemId id) {
    if (!item_valid(id)) return {};
    const auto& fx = kItemEffects[static_cast<std::size_t>(item_row(id)) - 1];
    std::size_t n = 0;
    while (n < kItemEffectsMax && fx[n] != kNoEffect) ++n;
    return {fx.data(), n};
}
// O(n) поиск по CSV-строке id (для консоли `give`) — не для горячего тика.
// kInvalidItem, если такого id нет.
inline ItemId item_by_string(const char* id) {
    if (!id || !*id) return kInvalidItem;
    for (std::size_t i = 0; i < kItemCount; ++i) {
        if (std::strcmp(kItemIdStrs[i], id) == 0)
            return item_of_row(static_cast<std::uint32_t>(i + 1));
    }
    return kInvalidItem;
}

// Authored flavour text (desc_ru), one per row by generator law — the
// inventory card's line ([inventory.md]); nothing in the sim reads it.
extern const std::array<const char*, kItemCount> kItemDescs;
inline const char* item_desc(ItemId id) {
    return kItemDescs[static_cast<std::size_t>(item_row(id)) - 1];
}

// Документ — тег `document` столбца tags_all (генерируется). Карточка инвентаря
// рисует такой предмет архивной рамкой; признак из данных, не из формы текста.
extern const std::array<std::uint8_t, kItemCount> kItemIsDocument;
inline bool item_is_document(ItemId id) {
    return kItemIsDocument[static_cast<std::size_t>(item_row(id)) - 1] != 0;
}

std::uint16_t inventory_give(Inventory& inv, ItemId id, std::uint16_t count,
                             std::uint16_t charge = kChargeNew);

std::int64_t inventory_move(Inventory& from, Inventory& to, ItemId item,
                            std::int64_t n, std::uint64_t skip = 0);

inline std::int64_t inventory_money(const Inventory& inv, std::uint64_t skip = 0) {
    std::int64_t v = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        const ItemSlot& s = inv.slots[i];
        if ((skip >> i) & 1u || s.count == 0 || !item_valid(s.item)) continue;
        const ItemDef& d = item_def(s.item);
        v += static_cast<std::int64_t>(d.value) * s.count * d.parPct / 100;
    }
    return v;
}

ItemId money_unit();

std::int64_t money_move(Inventory& from, Inventory& to, std::int64_t value,
                        std::uint64_t skip = 0);

inline std::uint32_t inventory_mass_g(const Inventory& inv) {
    std::uint32_t g = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        const ItemSlot& s = inv.slots[i];
        if (s.count == 0 || !item_valid(s.item)) continue;
        g += item_def(s.item).massG * static_cast<std::uint32_t>(s.count);
    }
    return g;
}

// A dropped item lying on the floor. Carries Transform + AABB + Renderable too, so
// it renders through the existing body pass with no new render code.
struct Pickup {
    ItemId item = kInvalidItem;
    // u16 like every other count ([inventory.h]): a dropped ruble stack is a
    // pickup too, and money outgrew the byte.
    std::uint16_t count = 1;
    std::uint16_t charge = kChargeNew;
};

inline constexpr std::size_t kEconomyBands = 5;   // E0..E4
inline constexpr std::int32_t kLootValueCap[kEconomyBands] = {
    90, 450, 4000, 80000, 250000
};

// Economy band for a floor: driven by |floor|, like every other depth budget.
std::uint8_t economy_band(int floorZ);

// Spawn weight of `id` on a floor, after depth gating. Returns 0 when the item
// cannot appear there at all (weight 0, or wrong room).
std::uint32_t item_weight_on_floor(ItemId id, int floorZ);

} // namespace giga::game
