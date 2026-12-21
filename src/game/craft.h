#pragma once

#include "game/craft_count.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/math.h"
#include "game/deed.h"
#include "game/interact_table.h"
#include "game/inventory.h"
#include "game/item_table.h"
#include "world/level_stack.h"

namespace giga::game {

struct NoiseField;

// ось — строка data/craft_axes.csv; генератор отказывает таблице не из 8 строк
inline constexpr std::size_t kCraftMaterials = 8;

extern const std::array<const char*, kCraftMaterials> kCraftAxisIds;
extern const std::array<const char*, kCraftMaterials> kCraftAxisNames;
extern const std::array<std::uint32_t, kCraftMaterials> kCraftAxisPrice;

inline InteractId interact_craft_station(InteractId id) {
    return interact_valid(id) &&
                   kInteractVerbs[static_cast<std::size_t>(id)][kVerbCraft] > 0
               ? id
               : kNoInteract;
}

inline bool interact_disassembles(InteractId id) {
    return interact_valid(id) && interact_def(id).disassemble != 0;
}

// u8 на ось: наибольшая авторская ось в items.csv — 70, запас почти вчетверо
struct CraftRecipe {
    //  0..7  пропорция осей; количество — craft_cost
    std::uint8_t comp[kCraftMaterials];
    //  8..9  строка навеса; kNoInteract — голыми руками
    InteractId station;
    // 10     kCraftKnownByDefault etc.
    std::uint8_t flags;
};
static_assert(sizeof(CraftRecipe) == 12, "CraftRecipe must stay a tight 12-byte row");
static_assert(std::is_trivially_copyable_v<CraftRecipe>);

// in the starting set
inline constexpr std::uint8_t kCraftKnownByDefault = 1u << 0;
// learnable at all
inline constexpr std::uint8_t kCraftDiscoverable   = 1u << 1;

inline constexpr std::size_t kCraftRecipeCount = kItemCount;

extern const std::array<CraftRecipe, kCraftRecipeCount> kCraftTable;

inline const CraftRecipe& craft_recipe(ItemId id) {
    return kCraftTable[static_cast<std::size_t>(item_row(id)) - 1];
}

// Сборка по оси i — ⌈стоимость · comp_i / Σcomp / цена_i⌉, не меньше 1 у ненулевой оси
void craft_cost(ItemId id, std::uint32_t* out);
std::uint32_t craft_cost_total(ItemId id);

inline constexpr std::size_t kCraftSourceMaxRecipes = 9;

struct CraftSource {
    ItemId recipe[kCraftSourceMaxRecipes];
    ItemId unlock;
    std::uint8_t count;
    std::uint8_t consume;
};
static_assert(sizeof(CraftSource) == 44);
static_assert(std::is_trivially_copyable_v<CraftSource>);

extern const std::array<CraftSource, kCraftSourceCount> kCraftSources;
extern const std::array<const char*, kCraftSourceCount> kCraftSourceIds;
extern const std::array<const char*, kCraftSourceCount> kCraftSourceText;

inline constexpr std::size_t kCraftKnownWords = (kCraftRecipeCount + 63) / 64;
inline constexpr std::uint32_t kCraftMaterialMax = 999999u;

struct CraftingState {
    // one bit per item id
    std::uint64_t known[kCraftKnownWords]{};
    // the bank, 0..kCraftMaterialMax
    std::uint32_t mat[kCraftMaterials]{};
};
static_assert(sizeof(CraftingState) == kCraftKnownWords * 8 + kCraftMaterials * 4,
              "без внутренней набивки: memcmp двух равных состояний не врёт");
static_assert(std::is_trivially_copyable_v<CraftingState>);

enum class CraftFail : std::uint8_t {
    None = 0,
    // id 0, or past the end of the table
    UnknownItem,
    // the recipe exists and you do not know it
    NotLearned,
    // ...and you never can (nothing sets this today)
    NotDiscoverable,
    // right recipe, wrong bench
    StationMismatch,
    // the bank is short on at least one axis
    InsufficientMaterials,
    // no slot and no stack with room
    InventoryFull,
    // disassembly: nothing in that slot
    EmptySlot,
    // disassembly: this station does not take things apart
    DisassemblyStation,
    // an all-zero vector; see craft_disassemble
    NoComposition,
    // repair: the item does not wear (durability 0)
    NotRepairable,
    Count
};
const char* craft_fail_text(CraftFail e);

struct RepairResult {
    bool ok = false;
    CraftFail fail = CraftFail::None;
    std::uint16_t chargeBefore = 0;
    std::uint16_t chargeMax = 0;
    // units debited across all axes
    std::uint32_t costTotal = 0;
};
RepairResult craft_repair_item(CraftingState& st, Inventory& inv, int slot,
                               InteractId at, NoiseField* noise = nullptr,
                               LayerId layer = 0u, vec3 pos = {},
                               std::uint32_t actor = 0u);

// A fresh run: empty bank, kCraftKnownByDefault recipes known.
void craft_init(CraftingState& st);

bool craft_known(const CraftingState& st, ItemId id);
std::uint32_t craft_known_count(const CraftingState& st);

bool craft_station_ok(InteractId want, InteractId at);

CraftFail craft_check(const CraftingState& st, const Inventory& inv, ItemId id,
                      InteractId at);

// Per-axis shortfall for a recipe, into `out[kCraftMaterials]`. Zero where the
// bank covers the cost. What a craft menu draws in red.
void craft_missing(const CraftingState& st, ItemId id, std::uint32_t* out);

struct CraftResult {
    CraftFail fail = CraftFail::None;
    // what was built
    ItemId item = kInvalidItem;
    // total material units debited
    std::uint32_t spent = 0;
};
CraftResult craft_item(CraftingState& st, Inventory& inv, ItemId id, InteractId at,
                       NoiseField* noise = nullptr, LayerId layer = 0u,
                       vec3 pos = {}, std::uint32_t actor = 0u);

// Разбор по оси i — половина стоимости той же пропорцией, дробный остаток — жребием
struct DisassembleResult {
    CraftFail fail = CraftFail::None;
    ItemId item = kInvalidItem;
    std::uint32_t yield[kCraftMaterials]{};
    std::uint32_t total = 0;
};
DisassembleResult craft_disassemble(CraftingState& st, Inventory& inv, int slot,
                                    InteractId at, std::uint32_t rollKey,
                                    NoiseField* noise = nullptr,
                                    LayerId layer = 0u, vec3 pos = {},
                                    std::uint32_t actor = 0u);

// The source a given item teaches, or kCraftSourceCount if it teaches nothing.
std::size_t craft_source_for_item(ItemId id);

struct LearnResult {
    // recipes newly known
    std::uint32_t learned = 0;
    std::size_t source = kCraftSourceCount;
    bool consumed = false;
};
LearnResult craft_learn_from_item(CraftingState& st, Inventory& inv, ItemId item);

inline constexpr std::size_t kCraftingWire = kCraftKnownWords * 8 + kCraftMaterials * 4;

void craft_write(const CraftingState& st, std::uint8_t* out);

bool craft_read(const std::uint8_t* in, std::size_t n, CraftingState& st);

}
