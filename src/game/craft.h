#pragma once

#include "game/craft_count.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "game/interact_table.h"
#include "game/inventory.h"
#include "game/item_table.h"

namespace giga::game {

// порядок осей ниже — контракт сейва и столбцов craft_* items.csv: перестановка молча переоценит всё
inline constexpr std::size_t kCraftMaterials = 8;

enum class CraftMaterial : std::uint8_t {
    Mechanics = 0,   // tools, repair, moving parts        896 units over 191 rows
    Electronics,     // wiring, boards, batteries, NET      456 over  66
    Consumables,     // paper, fabric, tape, packaging     1103 over 315
    Bio,             // tissue, slime, fungi, samples       388 over 112
    Chemical,        // medicine, fuel, reagents            794 over 196
    Metal,           // metal, ammo bodies, weapons         958 over 132
    PsiMatter,       // PSI clots, cult / void matter       749 over  32
    MetaMatter,      // endgame anomaly / VOID material     245 over  10
    Count
};
static_assert(static_cast<std::size_t>(CraftMaterial::Count) == kCraftMaterials,
              "the enum and the column count are one fact");

enum class CraftStation : std::uint8_t {
    Any = 0,      //  22 recipes: trivial survival / document work
    Workbench,    // 235, and the only station disassembly works at
    Lathe,        //  90: mechanical, weapon, ammo, metal, tools
    Lab,          //  77: medical, PSI, samples, reagents
    NetTerminal,  //  18: NET, high-energy electronics, metamatter
    Count
};

// Tiers run 0..4 (228 / 135 / 51 / 17 / 11 recipes). A fresh run is tier 0.
inline constexpr std::uint8_t kCraftMaxTier = 4;

inline CraftStation interact_craft_station(InteractId id) {
    const std::uint8_t v = interact_valid(id)
        ? kInteractCraftStations[static_cast<std::size_t>(id)]
        : kNoCraftStation;
    return v < static_cast<std::uint8_t>(CraftStation::Count)
        ? static_cast<CraftStation>(v)
        : CraftStation::Count;
}

// u8 на ось: наибольшая авторская ось в items.csv — 70, запас почти вчетверо
struct CraftRecipe {
    std::uint8_t comp[kCraftMaterials];  //  0..7  cost AND disassembly yield vector
    std::uint8_t station;                //  8     CraftStation
    std::uint8_t tier;                   //  9     0..kCraftMaxTier
    std::uint8_t flags;                  // 10     kCraftKnownByDefault etc.
};
static_assert(sizeof(CraftRecipe) == 11, "CraftRecipe must stay a tight 11-byte row");
static_assert(std::is_trivially_copyable_v<CraftRecipe>);

// `flags` bits.
inline constexpr std::uint8_t kCraftKnownByDefault = 1u << 0;  // in the starting set
inline constexpr std::uint8_t kCraftDiscoverable   = 1u << 1;  // learnable at all

// One recipe per item, and that equality is the anti-drift invariant: adding an
// item row adds its recipe, and there is no second count to forget to update.
inline constexpr std::size_t kCraftRecipeCount = kItemCount;   // 442

// Generated from data/items.csv + data/craft_recipes.csv by
// tools/gen_craft_table.py. Row N is item id N+1.
extern const std::array<CraftRecipe, kCraftRecipeCount> kCraftTable;

inline const CraftRecipe& craft_recipe(ItemId id) {
    return kCraftTable[static_cast<std::size_t>(item_row(id)) - 1];
}

// Total material units a recipe costs — which is also what one unit of the item
// is worth in raw material, since it is one vector read twice.
std::uint32_t craft_cost_total(ItemId id);

enum class CraftSourceKind : std::uint8_t {
    Default = 0,  // known from the first frame
    Item,         // a blueprint / instruction the player is carrying
    Note,         // note data
    Quest,        // quest completion
    Terminal,     // a generated computer
    Npc,          // an NPC lesson
    Floor,        // a floor interactable
    Count
};

inline constexpr std::size_t kCraftSourceMaxRecipes = 9;  // the default row is the widest

// One knowledge source. Fixed-width recipe list, zero-padded — `count` says how
// much of it is real, so there is no vector and no allocation.
struct CraftSource {
    ItemId recipe[kCraftSourceMaxRecipes];  //  0..35
    ItemId unlock;             // 36  the item that carries it, or kInvalidItem
    std::uint8_t count;        // 40  live entries in `recipe`
    std::uint8_t kind;         // 41  CraftSourceKind
    std::uint8_t grantsTier;   // 42  max tier among `recipe` — see the header note
    std::uint8_t consume;      // 43  spend the carrier, but only if something was learned
};
static_assert(sizeof(CraftSource) == 44);
static_assert(std::is_trivially_copyable_v<CraftSource>);

extern const std::array<CraftSource, kCraftSourceCount> kCraftSources;
// Stable ids, parallel to kCraftSources. Kept out of the row so it stays POD.
extern const std::array<const char*, kCraftSourceCount> kCraftSourceIds;
// Russian flavour text, same order. This is what makes /utf-8 load-bearing for
// this file's generated sibling as well ([AGENTS.md] §Build).
extern const std::array<const char*, kCraftSourceCount> kCraftSourceText;

inline constexpr std::size_t kCraftKnownWords = (kCraftRecipeCount + 63) / 64;  // 7
inline constexpr std::uint32_t kCraftMaterialMax = 999999u;

// Field order is chosen so there is no interior padding on either host: the
// 8-byte-aligned bitset first, then the material bank, then the byte fields.
struct CraftingState {
    std::uint64_t known[kCraftKnownWords]{};  //  0..55  one bit per item id
    std::uint32_t mat[kCraftMaterials]{};     // 56..87  the bank, 0..kCraftMaterialMax
    std::uint8_t tier = 0;                    // 88      highest craftable tier
    std::uint8_t pad_[7]{};                   // 89..95
};
static_assert(sizeof(CraftingState) == 96, "CraftingState must stay a 96-byte POD");
static_assert(std::is_trivially_copyable_v<CraftingState>);

enum class CraftFail : std::uint8_t {
    None = 0,
    UnknownItem,            // id 0, or past the end of the table
    NotLearned,             // the recipe exists and you do not know it
    NotDiscoverable,        // ...and you never can (nothing sets this today)
    StationMismatch,        // right recipe, wrong bench
    TierTooHigh,            // known but not certified — the disassembly path
    InsufficientMaterials,  // the bank is short on at least one axis
    InventoryFull,          // no slot and no stack with room
    EmptySlot,              // disassembly: nothing in that slot
    DisassemblyStation,     // disassembly: not at a workbench
    NoComposition,          // an all-zero vector; see craft_disassemble
    NotRepairable,          // repair: the item does not wear (durability 0)
    Count
};
const char* craft_fail_text(CraftFail e);

struct RepairResult {
    bool ok = false;
    CraftFail fail = CraftFail::None;
    std::uint8_t conditionBefore = 0;
    std::uint32_t costTotal = 0;  // units debited across all axes
};
RepairResult craft_repair_item(CraftingState& st, Inventory& inv, int slot,
                               CraftStation at);

// A fresh run: empty bank, tier 0, the eight `kCraftKnownByDefault` recipes known.
void craft_init(CraftingState& st);

bool craft_known(const CraftingState& st, ItemId id);
std::uint32_t craft_known_count(const CraftingState& st);

bool craft_station_ok(CraftStation want, CraftStation at);

CraftFail craft_check(const CraftingState& st, const Inventory& inv, ItemId id,
                      CraftStation at);

// Per-axis shortfall for a recipe, into `out[kCraftMaterials]`. Zero where the
// bank covers the cost. What a craft menu draws in red.
void craft_missing(const CraftingState& st, ItemId id, std::uint32_t* out);

struct CraftResult {
    CraftFail fail = CraftFail::None;
    ItemId item = kInvalidItem;   // what was built
    int slot = -1;                // where it landed, -1 on failure
    std::uint32_t spent = 0;      // total material units debited
};
CraftResult craft_item(CraftingState& st, Inventory& inv, ItemId id, CraftStation at);

struct DisassembleResult {
    CraftFail fail = CraftFail::None;
    ItemId item = kInvalidItem;
    CraftMaterial material = CraftMaterial::Count;  // Count on failure
    std::uint32_t yield = 0;                        // 1 on success — see above
    bool learned = false;                           // the 50% schematic roll hit
};
DisassembleResult craft_disassemble(CraftingState& st, Inventory& inv, int slot,
                                    CraftStation at, std::uint32_t rollKey);

// The reference's 50% chance that stripping something teaches its recipe.
inline constexpr std::uint32_t kCraftLearnPerMille = 500u;

// Learn one recipe. Returns false when it was already known or is not
// discoverable. Grants no tier — see the header note.
bool craft_learn(CraftingState& st, ItemId id);

std::uint32_t craft_learn_from_source(CraftingState& st, std::size_t index);

// The source a given item teaches, or kCraftSourceCount if it teaches nothing.
std::size_t craft_source_for_item(ItemId id);

struct LearnResult {
    std::uint32_t learned = 0;         // recipes newly known
    ItemId from = kInvalidItem;        // the carrier that taught them
    std::size_t source = kCraftSourceCount;
    bool consumed = false;
    std::uint8_t tier = 0;             // the tier afterwards
};
LearnResult craft_learn_from_carried(CraftingState& st, Inventory& inv);

// The most valuable thing craftable right now at `at`, or kInvalidItem. Ties
// break on the lower item id, so two runs of the same state craft the same thing.
ItemId craft_best_available(const CraftingState& st, const Inventory& inv,
                            CraftStation at);

int craft_scrap_slot(const Inventory& inv, std::uint64_t keep);

inline constexpr std::size_t kCraftingWire =
    kCraftKnownWords * 8 + kCraftMaterials * 4 + 1;   // 89
static_assert(kCraftingWire == 89);

// Writes exactly kCraftingWire bytes. Cannot fail.
void craft_write(const CraftingState& st, std::uint8_t* out);

bool craft_read(const std::uint8_t* in, std::size_t n, CraftingState& st);

} // namespace giga::game
