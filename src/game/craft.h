#pragma once

#include "game/craft_count.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "game/deed.h"
#include "game/interact_table.h"
#include "game/inventory.h"
#include "game/item_table.h"

namespace giga::game {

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
    std::uint8_t comp[kCraftMaterials];  //  0..7  пропорция осей; количество — craft_cost
    InteractId station;                  //  8..9  строка навеса; kNoInteract — голыми руками
    std::uint8_t flags;                  // 10     kCraftKnownByDefault etc.
};
static_assert(sizeof(CraftRecipe) == 12, "CraftRecipe must stay a tight 12-byte row");
static_assert(std::is_trivially_copyable_v<CraftRecipe>);

inline constexpr std::uint8_t kCraftKnownByDefault = 1u << 0;  // in the starting set
inline constexpr std::uint8_t kCraftDiscoverable   = 1u << 1;  // learnable at all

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
    std::uint64_t known[kCraftKnownWords]{};  // one bit per item id
    std::uint32_t mat[kCraftMaterials]{};     // the bank, 0..kCraftMaterialMax
};
static_assert(sizeof(CraftingState) == kCraftKnownWords * 8 + kCraftMaterials * 4,
              "без внутренней набивки: memcmp двух равных состояний не врёт");
static_assert(std::is_trivially_copyable_v<CraftingState>);

enum class CraftFail : std::uint8_t {
    None = 0,
    UnknownItem,            // id 0, or past the end of the table
    NotLearned,             // the recipe exists and you do not know it
    NotDiscoverable,        // ...and you never can (nothing sets this today)
    StationMismatch,        // right recipe, wrong bench
    InsufficientMaterials,  // the bank is short on at least one axis
    InventoryFull,          // no slot and no stack with room
    EmptySlot,              // disassembly: nothing in that slot
    DisassemblyStation,     // disassembly: this station does not take things apart
    NoComposition,          // an all-zero vector; see craft_disassemble
    NotRepairable,          // repair: the item does not wear (durability 0)
    Count
};
const char* craft_fail_text(CraftFail e);

struct RepairResult {
    bool ok = false;
    CraftFail fail = CraftFail::None;
    std::uint16_t chargeBefore = 0;
    std::uint16_t chargeMax = 0;
    std::uint32_t costTotal = 0;  // units debited across all axes
};
RepairResult craft_repair_item(CraftingState& st, Inventory& inv, int slot,
                               InteractId at);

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
    ItemId item = kInvalidItem;   // what was built
    std::uint32_t spent = 0;      // total material units debited
};
CraftResult craft_item(CraftingState& st, Inventory& inv, ItemId id, InteractId at);

// Разбор по оси i — половина стоимости той же пропорцией, дробный остаток — жребием
struct DisassembleResult {
    CraftFail fail = CraftFail::None;
    ItemId item = kInvalidItem;
    std::uint32_t yield[kCraftMaterials]{};
    std::uint32_t total = 0;
};
DisassembleResult craft_disassemble(CraftingState& st, Inventory& inv, int slot,
                                    InteractId at, std::uint32_t rollKey);

// Learn one recipe. Returns false when it was already known or is not
// discoverable.
bool craft_learn(CraftingState& st, ItemId id);

std::uint32_t craft_learn_from_source(CraftingState& st, std::size_t index);

// The source a given item teaches, or kCraftSourceCount if it teaches nothing.
std::size_t craft_source_for_item(ItemId id);

struct LearnResult {
    std::uint32_t learned = 0;         // recipes newly known
    std::size_t source = kCraftSourceCount;
    bool consumed = false;
};
LearnResult craft_learn_from_item(CraftingState& st, Inventory& inv, ItemId item);

inline constexpr std::size_t kCraftingWire = kCraftKnownWords * 8 + kCraftMaterials * 4;

void craft_write(const CraftingState& st, std::uint8_t* out);

bool craft_read(const std::uint8_t* in, std::size_t n, CraftingState& st);

enum class CraftReqKind : std::uint8_t {
    None = 0,
    Craft,
    Disassemble,
    Repair,
    Learn,
    Count
};

struct CraftRequest {
    std::uint64_t equippedMask = 0;
    vec3 pos{};
    Entity actor = entt::null;
    std::uint32_t actorId = 0xFFFFFFFFu;
    ItemId item = kInvalidItem;
    InteractId station = kNoInteract;
    std::int16_t slot = -1;
    CraftReqKind kind = CraftReqKind::None;
    std::uint8_t count = 1;
    std::uint8_t pad_[2]{};
};
static_assert(sizeof(CraftRequest) == 40);
static_assert(std::is_trivially_copyable_v<CraftRequest>);

inline constexpr std::size_t kCraftQueueCap = 32;

struct CraftRequestQueue {
    CraftRequest items[kCraftQueueCap]{};
    std::uint32_t count = 0;
    std::uint32_t dropped = 0;
};
static_assert(std::is_trivially_copyable_v<CraftRequestQueue>);

struct CraftOutcome {
    std::uint32_t actorId = 0xFFFFFFFFu;
    Entity actor = entt::null;
    ItemId item = kInvalidItem;
    std::uint32_t spentOrYield = 0;
    std::uint32_t learned = 0;
    std::uint32_t yield[kCraftMaterials]{};
    std::uint16_t chargeBefore = 0;
    std::uint16_t chargeMax = 0;
    std::uint16_t source = 0xFFFFu;
    CraftReqKind kind = CraftReqKind::None;
    CraftFail fail = CraftFail::None;
    std::uint8_t doneCount = 0;
    std::uint8_t consumed = 0;
    std::uint8_t ok = 0;
    std::uint8_t pad_ = 0;
};
static_assert(std::is_trivially_copyable_v<CraftOutcome>);

using CraftInvLookup = Inventory* (*)(void* user, std::uint32_t actorId);

bool craft_request_push(CraftRequestQueue& q, const CraftRequest& req);

std::uint32_t craft_queue_step(CraftRequestQueue& q, CraftingState& st,
                               CraftInvLookup lookup, void* user,
                               EventBus* bus, std::uint64_t tick,
                               CraftOutcome* out = nullptr,
                               std::uint32_t outCap = 0);

} // namespace giga::game
