#include "game/craft.h"

#include <bit>

#include "core/rng.h"
#include "game/weapon_table.h"

namespace giga::game {

namespace {

int slot_for_one(const Inventory& inv, ItemId id) {
    const std::uint16_t cap = item_def(id).stackMax;
    if (cap > 1) {
        for (int i = 0; i < kInvSlots; ++i)
            if (inv.slots[i].item == id && inv.slots[i].count < cap) return i;
    }
    return inv.first_free();
}

constexpr std::uint16_t kKeepAlive = 2;

bool survival_category(ItemCategory cat) {
    return cat == ItemCategory::Food || cat == ItemCategory::Drink ||
           cat == ItemCategory::Medicine;
}

// две соли на один rollKey: иначе выбор материала и выучка рецепта коррелировали бы
constexpr std::uint32_t kMaterialSalt = 0x0C7AF7u;
constexpr std::uint32_t kLearnSalt    = 0x1EA711u;

} // namespace

const char* craft_fail_text(CraftFail e) {
    switch (e) {
        case CraftFail::None:                  return "ok";
        case CraftFail::UnknownItem:           return "no such item";
        case CraftFail::NotLearned:            return "recipe not learned";
        case CraftFail::NotDiscoverable:       return "recipe cannot be learned";
        case CraftFail::StationMismatch:       return "wrong station";
        case CraftFail::TierTooHigh:           return "not certified for this tier";
        case CraftFail::InsufficientMaterials: return "not enough material";
        case CraftFail::InventoryFull:         return "no room in the bag";
        case CraftFail::EmptySlot:             return "nothing in that slot";
        case CraftFail::DisassemblyStation:    return "need a workbench";
        case CraftFail::NoComposition:         return "item has no composition";
        case CraftFail::NotRepairable:         return "item does not wear";
        case CraftFail::Count:                 break;
    }
    return "unknown";
}

std::uint32_t craft_cost_total(ItemId id) {
    if (!item_valid(id)) return 0;
    const CraftRecipe& r = craft_recipe(id);
    std::uint32_t t = 0;
    for (std::size_t i = 0; i < kCraftMaterials; ++i) t += r.comp[i];
    return t;
}

void craft_init(CraftingState& st) {
    st = CraftingState{};
    for (const ItemId id : item_rows()) {
        if ((craft_recipe(id).flags & kCraftKnownByDefault) == 0) continue;
        const std::size_t bit = static_cast<std::size_t>(item_row(id)) - 1;
        st.known[bit >> 6] |= (1ull << (bit & 63));
    }
}

bool craft_known(const CraftingState& st, ItemId id) {
    if (!item_valid(id)) return false;
    const std::size_t bit = static_cast<std::size_t>(item_row(id)) - 1;
    return (st.known[bit >> 6] & (1ull << (bit & 63))) != 0;
}

std::uint32_t craft_known_count(const CraftingState& st) {
    // The 448-bit set covers 446 recipes, so the top 2 bits are structurally 0 and
    // there is nothing to mask off before counting.
    std::uint32_t n = 0;
    for (std::size_t w = 0; w < kCraftKnownWords; ++w)
        n += static_cast<std::uint32_t>(std::popcount(st.known[w]));
    return n;
}

bool craft_station_ok(CraftStation want, CraftStation at) {
    if (want >= CraftStation::Count || at >= CraftStation::Count) return false;
    return want == CraftStation::Any || want == at;
}

void craft_missing(const CraftingState& st, ItemId id, std::uint32_t* out) {
    if (!out) return;
    for (std::size_t i = 0; i < kCraftMaterials; ++i) out[i] = 0;
    if (!item_valid(id)) return;
    const CraftRecipe& r = craft_recipe(id);
    for (std::size_t i = 0; i < kCraftMaterials; ++i)
        if (st.mat[i] < r.comp[i]) out[i] = r.comp[i] - st.mat[i];
}

CraftFail craft_check(const CraftingState& st, const Inventory& inv, ItemId id,
                      CraftStation at) {
    if (!item_valid(id)) return CraftFail::UnknownItem;
    const CraftRecipe& r = craft_recipe(id);
    if (!craft_known(st, id))
        return (r.flags & kCraftDiscoverable) ? CraftFail::NotLearned
                                              : CraftFail::NotDiscoverable;
    if (!craft_station_ok(static_cast<CraftStation>(r.station), at))
        return CraftFail::StationMismatch;
    if (r.tier > st.tier) return CraftFail::TierTooHigh;
    for (std::size_t i = 0; i < kCraftMaterials; ++i)
        if (st.mat[i] < r.comp[i]) return CraftFail::InsufficientMaterials;
    if (slot_for_one(inv, id) < 0) return CraftFail::InventoryFull;
    return CraftFail::None;
}

CraftResult craft_item(CraftingState& st, Inventory& inv, ItemId id,
                       CraftStation at) {
    CraftResult out{};
    out.fail = craft_check(st, inv, id, at);
    if (out.fail != CraftFail::None) return out;

    const int slot = slot_for_one(inv, id);
    if (slot < 0) {                       // unreachable: craft_check just tested it
        out.fail = CraftFail::InventoryFull;
        return out;
    }
    if (inv.slots[slot].item == id)
        inv.slots[slot].count = static_cast<std::uint16_t>(inv.slots[slot].count + 1);
    else
        inv.slots[slot] = ItemSlot{id, 1};

    const CraftRecipe& r = craft_recipe(id);
    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        st.mat[i] -= r.comp[i];
        out.spent += r.comp[i];
    }
    out.item = id;
    out.slot = slot;
    return out;
}

DisassembleResult craft_disassemble(CraftingState& st, Inventory& inv, int slot,
                                    CraftStation at, std::uint32_t rollKey) {
    DisassembleResult out{};
    if (slot < 0 || slot >= kInvSlots) { out.fail = CraftFail::EmptySlot; return out; }
    if (at != CraftStation::Workbench) {
        out.fail = CraftFail::DisassemblyStation;
        return out;
    }
    const ItemSlot& s = inv.slots[slot];
    if (!item_valid(s.item) || s.count == 0) { out.fail = CraftFail::EmptySlot; return out; }

    const ItemId id = s.item;
    const CraftRecipe& r = craft_recipe(id);
    std::uint32_t total = 0;
    for (std::size_t i = 0; i < kCraftMaterials; ++i) total += r.comp[i];
    if (total == 0) { out.fail = CraftFail::NoComposition; return out; }

    // Weighted pick over the composition: the axes are the buckets and their counts
    // are the weights, so a 30-metal 1-bio item hands back metal 30 times as often.
    const std::uint32_t roll =
        rand_below(hash2(rollKey, kMaterialSalt ^ item_bits(id)), total);
    std::uint32_t acc = 0;
    std::size_t pick = kCraftMaterials - 1;
    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        acc += r.comp[i];
        if (roll < acc) { pick = i; break; }
    }

    // Consume the unit only now that the yield is decided, so no path removes an
    // item and then fails.
    ItemSlot& live = inv.slots[slot];
    live.count = static_cast<std::uint16_t>(live.count - 1);
    if (live.count == 0) live = ItemSlot{};

    // ONE unit, whatever the vector totals. See the ratio note in craft.h.
    st.mat[pick] = st.mat[pick] + 1u;
    if (st.mat[pick] > kCraftMaterialMax) st.mat[pick] = kCraftMaterialMax;

    out.fail = CraftFail::None;
    out.item = id;
    out.material = static_cast<CraftMaterial>(pick);
    out.yield = 1;

    // The reference's 50% schematic roll. Teaches, never certifies — so a tier-3
    // recipe learned this way answers TierTooHigh until a source raises the tier.
    if (rand_below(hash2(rollKey, kLearnSalt ^ item_bits(id)), 1000u) < kCraftLearnPerMille)
        out.learned = craft_learn(st, id);
    return out;
}

bool craft_learn(CraftingState& st, ItemId id) {
    if (!item_valid(id)) return false;
    if ((craft_recipe(id).flags & kCraftDiscoverable) == 0) return false;
    if (craft_known(st, id)) return false;
    const std::size_t bit = static_cast<std::size_t>(item_row(id)) - 1;
    st.known[bit >> 6] |= (1ull << (bit & 63));
    return true;
}

std::uint32_t craft_learn_from_source(CraftingState& st, std::size_t index) {
    if (index >= kCraftSourceCount) return 0;
    const CraftSource& src = kCraftSources[index];
    std::uint32_t learned = 0;
    for (std::size_t i = 0; i < src.count && i < kCraftSourceMaxRecipes; ++i)
        if (craft_learn(st, src.recipe[i])) ++learned;
    // Raised even when nothing was new: certification is not knowledge, and a
    // player who disassembled their way to a recipe still needs the paper.
    if (src.grantsTier > st.tier)
        st.tier = src.grantsTier > kCraftMaxTier ? kCraftMaxTier : src.grantsTier;
    return learned;
}

std::size_t craft_source_for_item(ItemId id) {
    if (!item_valid(id)) return kCraftSourceCount;
    for (std::size_t i = 0; i < kCraftSourceCount; ++i)
        if (kCraftSources[i].unlock == id) return i;
    return kCraftSourceCount;
}

LearnResult craft_learn_from_carried(CraftingState& st, Inventory& inv) {
    LearnResult out{};
    out.tier = st.tier;
    for (int i = 0; i < kInvSlots; ++i) {
        ItemSlot& s = inv.slots[i];
        if (!item_valid(s.item) || s.count == 0) continue;
        const std::size_t src = craft_source_for_item(s.item);
        if (src == kCraftSourceCount) continue;

        const std::uint8_t tierBefore = st.tier;
        const std::uint32_t learned = craft_learn_from_source(st, src);
        // Nothing new AND no new certification: leave the paper alone and keep
        // looking, so one exhausted folder does not mask a second unread one.
        if (learned == 0 && st.tier == tierBefore) continue;

        out.learned = learned;
        out.from = s.item;
        out.source = src;
        out.tier = st.tier;
        if (kCraftSources[src].consume != 0 && learned > 0) {
            s.count = static_cast<std::uint16_t>(s.count - 1);
            if (s.count == 0) s = ItemSlot{};
            out.consumed = true;
        }
        return out;
    }
    return out;
}

ItemId craft_best_available(const CraftingState& st, const Inventory& inv,
                            CraftStation at) {
    ItemId best = kInvalidItem;
    std::int32_t bestValue = -1;
    for (const ItemId id : item_rows()) {
        if (craft_check(st, inv, id, at) != CraftFail::None) continue;
        const std::int32_t v = item_def(id).value;
        // Strictly greater, so the first (lowest) id wins a tie and the pick is
        // reproducible across runs.
        if (v > bestValue) { bestValue = v; best = id; }
    }
    return best;
}

int craft_scrap_slot(const Inventory& inv, std::uint64_t keep) {
    std::uint16_t have[static_cast<std::size_t>(ItemCategory::Count)] = {};
    for (const ItemSlot& s : inv.slots) {
        if (!item_valid(s.item) || s.count == 0) continue;
        const auto cat = static_cast<ItemCategory>(item_def(s.item).category);
        have[static_cast<std::size_t>(cat)] =
            static_cast<std::uint16_t>(have[static_cast<std::size_t>(cat)] + s.count);
    }

    int best = -1;
    std::int32_t bestValue = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        const ItemSlot& s = inv.slots[i];
        if (!item_valid(s.item) || s.count == 0) continue;
        if (s.item == kItemRuble) continue;
        if ((keep >> i) & 1ull) continue;   // держит тело — не лом
        const auto cat = static_cast<ItemCategory>(item_def(s.item).category);
        if (survival_category(cat) &&
            have[static_cast<std::size_t>(cat)] <= kKeepAlive) continue;
        const std::int32_t v = item_def(s.item).value;
        if (best < 0 || v < bestValue) { best = i; bestValue = v; }
    }
    return best;
}

namespace {

void put_u32(std::uint8_t*& p, std::uint32_t v) {
    *p++ = static_cast<std::uint8_t>(v & 0xffu);
    *p++ = static_cast<std::uint8_t>((v >> 8) & 0xffu);
    *p++ = static_cast<std::uint8_t>((v >> 16) & 0xffu);
    *p++ = static_cast<std::uint8_t>((v >> 24) & 0xffu);
}

std::uint32_t get_u32(const std::uint8_t*& p) {
    const std::uint32_t v = static_cast<std::uint32_t>(p[0]) |
                            (static_cast<std::uint32_t>(p[1]) << 8) |
                            (static_cast<std::uint32_t>(p[2]) << 16) |
                            (static_cast<std::uint32_t>(p[3]) << 24);
    p += 4;
    return v;
}

} // namespace

void craft_write(const CraftingState& st, std::uint8_t* out) {
    if (!out) return;
    std::uint8_t* p = out;
    for (std::size_t w = 0; w < kCraftKnownWords; ++w) {
        put_u32(p, static_cast<std::uint32_t>(st.known[w] & 0xffffffffull));
        put_u32(p, static_cast<std::uint32_t>(st.known[w] >> 32));
    }
    for (std::size_t i = 0; i < kCraftMaterials; ++i) put_u32(p, st.mat[i]);
    *p++ = st.tier;
}

bool craft_read(const std::uint8_t* in, std::size_t n, CraftingState& st) {
    if (!in || n < kCraftingWire) return false;   // untouched on refusal
    CraftingState tmp{};
    const std::uint8_t* p = in;
    for (std::size_t w = 0; w < kCraftKnownWords; ++w) {
        const std::uint32_t lo = get_u32(p);
        const std::uint32_t hi = get_u32(p);
        tmp.known[w] = static_cast<std::uint64_t>(lo) |
                       (static_cast<std::uint64_t>(hi) << 32);
    }
    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        const std::uint32_t v = get_u32(p);
        tmp.mat[i] = v > kCraftMaterialMax ? kCraftMaterialMax : v;
    }
    const std::uint8_t tier = *p++;
    tmp.tier = tier > kCraftMaxTier ? kCraftMaxTier : tier;

    // if constexpr: обычный if над константой — C4127 под MSVC /W4, а предупреждений ноль
    constexpr std::size_t kSpareBits = kCraftKnownWords * 64 - kCraftRecipeCount;
    if constexpr (kSpareBits > 0)
        tmp.known[kCraftKnownWords - 1] &= (~0ull >> kSpareBits);

    st = tmp;
    return true;
}

RepairResult craft_repair_item(CraftingState& st, Inventory& inv, int slot,
                               CraftStation at) {
    RepairResult out{};
    if (slot < 0 || slot >= kInvSlots) {
        out.fail = CraftFail::EmptySlot;
        return out;
    }
    ItemSlot& s = inv.slots[slot];
    if (!item_valid(s.item) || s.count == 0) {
        out.fail = CraftFail::EmptySlot;
        return out;
    }
    out.conditionBefore = s.condition;
    if (item_durability(s.item) == 0) {
        out.fail = CraftFail::NotRepairable;  // вечный предмет — чинить нечего
        return out;
    }
    if (s.condition == 255) {   // минт: успех даром, не отказ — кнопка «починить
        out.ok = true;          // всё» не должна спотыкаться о целые предметы
        return out;
    }

    const CraftRecipe& r = craft_recipe(s.item);
    if (!craft_station_ok(static_cast<CraftStation>(r.station), at)) {
        out.fail = CraftFail::StationMismatch;
        return out;
    }

    const std::uint32_t damage = 255u - s.condition;
    std::uint32_t need[kCraftMaterials];
    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        need[i] = (static_cast<std::uint32_t>(r.comp[i]) * damage + 509u) / 510u;
        if (need[i] > st.mat[i]) {
            out.fail = CraftFail::InsufficientMaterials;
            return out;
        }
    }
    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        st.mat[i] -= need[i];
        out.costTotal += need[i];
    }
    s.condition = 255;
    out.ok = true;
    return out;
}

} // namespace giga::game
