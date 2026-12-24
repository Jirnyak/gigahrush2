#include "game/craft.h"

#include <bit>

#include "core/rng.h"
#include "game/item_charge.h"
#include "game/noise.h"
#include "game/weapon_table.h"

namespace giga::game {

namespace {

constexpr std::uint32_t kMaterialSalt = 0x0C7AF7u;

std::uint32_t comp_sum(const CraftRecipe& r) {
    std::uint32_t t = 0;
    for (std::size_t i = 0; i < kCraftMaterials; ++i) t += r.comp[i];
    return t;
}

struct AxisShare {
    std::uint64_t num;
    std::uint64_t den;
};

// стоимость · comp_i доходит до 500 000 · 255 — шире u32
AxisShare axis_share(std::int64_t value, const CraftRecipe& r, std::uint32_t sum, std::size_t i) {
    return {static_cast<std::uint64_t>(value > 0 ? value : 0) * r.comp[i],
            sum * static_cast<std::uint64_t>(item_def(kCraftAxisItem[i]).value)};
}

bool take_materials(Inventory& bag, const std::uint32_t* cost) {
    Inventory spent{};
    for (std::size_t i = 0; i < kCraftMaterials; ++i)
        if (inventory_move(bag, spent, kCraftAxisItem[i], cost[i]) != cost[i]) return false;
    return true;
}

// u32, а не счёт ячейки: разбор вещи в 500 000 даёт до 125 000 единиц оси ценой 2
bool put_material(Inventory& bag, std::size_t axis, std::uint32_t n) {
    while (n > 0) {
        const std::uint16_t chunk = static_cast<std::uint16_t>(n < 0xFFFFu ? n : 0xFFFFu);
        if (inventory_give(bag, kCraftAxisItem[axis], chunk) != 0) return false;
        n -= chunk;
    }
    return true;
}

// При отказе сумка остаётся начатой: сюда дают только копию
CraftFail craft_into(const CraftingState& st, Inventory& copy, ItemId id, InteractId at) {
    if (!item_valid(id)) return CraftFail::UnknownItem;
    const CraftRecipe& r = craft_recipe(id);
    if (!craft_known(st, id))
        return (r.flags & kCraftDiscoverable) ? CraftFail::NotLearned
                                              : CraftFail::NotDiscoverable;
    if (!craft_station_ok(r.station, at)) return CraftFail::StationMismatch;
    std::uint32_t cost[kCraftMaterials];
    craft_cost(id, cost);
    if (!take_materials(copy, cost)) return CraftFail::InsufficientMaterials;
    if (inventory_give(copy, id, 1) != 0) return CraftFail::InventoryFull;
    return CraftFail::None;
}

void craft_publish_sound(InteractId at, NoiseField* noise, LayerId layer,
                         const vec3& pos, std::uint32_t actor) {
    if (noise == nullptr) return;
    SoundRow row = SoundRow::WorkbenchCraft;
    if (interact_valid(at)) {
        const InteractKind k = interact_def(at).kind;
        if (k == InteractKind::Lathe)
            row = SoundRow::LatheCraft;
        else if (k == InteractKind::Terminal)
            row = SoundRow::TerminalKey;
    }
    noise_publish(*noise, layer, pos, sound_noise(row), actor);
}

}

const char* craft_fail_text(CraftFail e) {
    switch (e) {
        case CraftFail::None:                  return "ok";
        case CraftFail::UnknownItem:           return "no such item";
        case CraftFail::NotLearned:            return "recipe not learned";
        case CraftFail::NotDiscoverable:       return "recipe cannot be learned";
        case CraftFail::StationMismatch:       return "wrong station";
        case CraftFail::InsufficientMaterials: return "not enough material";
        case CraftFail::InventoryFull:         return "no room in the bag";
        case CraftFail::EmptySlot:             return "nothing in that slot";
        case CraftFail::DisassemblyStation:    return "station does not disassemble";
        case CraftFail::NoComposition:         return "item has no composition";
        case CraftFail::NotRepairable:         return "item does not wear";
        case CraftFail::Count:                 break;
    }
    return "unknown";
}

void craft_cost(ItemId id, std::uint32_t* out) {
    if (!out) return;
    for (std::size_t i = 0; i < kCraftMaterials; ++i) out[i] = 0;
    if (!item_valid(id)) return;
    const CraftRecipe& r = craft_recipe(id);
    const std::uint32_t sum = comp_sum(r);
    if (sum == 0) return;
    const std::int64_t faceValue = item_def(id).value;
    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        if (r.comp[i] == 0) continue;
        const AxisShare a = axis_share(faceValue, r, sum, i);
        if (a.den == 0) continue;
        const std::uint64_t c = (a.num + a.den - 1) / a.den;
        out[i] = c < 1 ? 1u : static_cast<std::uint32_t>(c);
    }
}

std::uint32_t craft_cost_total(ItemId id) {
    std::uint32_t cost[kCraftMaterials];
    craft_cost(id, cost);
    std::uint32_t t = 0;
    for (std::size_t i = 0; i < kCraftMaterials; ++i) t += cost[i];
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
    std::uint32_t n = 0;
    for (std::size_t w = 0; w < kCraftKnownWords; ++w)
        n += static_cast<std::uint32_t>(std::popcount(st.known[w]));
    return n;
}

bool craft_station_ok(InteractId want, InteractId at) {
    return want == kNoInteract || (interact_valid(want) && want == at);
}

void craft_missing(const Inventory& inv, ItemId id, std::uint32_t* out) {
    if (!out) return;
    for (std::size_t i = 0; i < kCraftMaterials; ++i) out[i] = 0;
    std::uint32_t cost[kCraftMaterials];
    craft_cost(id, cost);
    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        const std::int64_t have = inventory_count(inv, kCraftAxisItem[i]);
        if (have < cost[i]) out[i] = static_cast<std::uint32_t>(cost[i] - have);
    }
}

CraftFail craft_check(const CraftingState& st, const Inventory& inv, ItemId id,
                      InteractId at) {
    Inventory copy = inv;
    return craft_into(st, copy, id, at);
}

CraftResult craft_item(const CraftingState& st, Inventory& inv, ItemId id,
                       InteractId at, NoiseField* noise, LayerId layer,
                       vec3 pos, std::uint32_t actor) {
    CraftResult out{};
    Inventory copy = inv;
    out.fail = craft_into(st, copy, id, at);
    if (out.fail != CraftFail::None) return out;
    inv = copy;
    out.spent = craft_cost_total(id);
    out.item = id;
    craft_publish_sound(at, noise, layer, pos, actor);
    return out;
}

DisassembleResult craft_disassemble(const CraftingState&, Inventory& inv, int slot,
                                    InteractId at, std::uint32_t rollKey,
                                    NoiseField* noise, LayerId layer,
                                    vec3 pos, std::uint32_t actor) {
    DisassembleResult out{};
    if (slot < 0 || slot >= kInvSlots) { out.fail = CraftFail::EmptySlot; return out; }
    if (!interact_disassembles(at)) {
        out.fail = CraftFail::DisassemblyStation;
        return out;
    }
    const ItemSlot& s = inv.slots[slot];
    if (!item_valid(s.item) || s.count == 0) { out.fail = CraftFail::EmptySlot; return out; }

    const ItemId id = s.item;
    const CraftRecipe& r = craft_recipe(id);
    const std::uint32_t sum = comp_sum(r);
    if (sum == 0) { out.fail = CraftFail::NoComposition; return out; }

    const std::int64_t effValue = stack_value(stack_part(s, 1));
    Inventory copy = inv;
    stack_drop(copy.slots[slot], 1);

    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        if (r.comp[i] == 0) continue;
        const AxisShare a = axis_share(effValue, r, sum, i);
        if (a.den == 0) continue;
        const std::uint64_t den = 2u * a.den;
        std::uint64_t y = a.num / den;
        const std::uint64_t rem = a.num % den;
        const std::uint32_t h =
            hash3(rollKey, kMaterialSalt ^ item_bits(id), static_cast<std::uint32_t>(i));
        // h · den < rem · 2^32 — жребий rem/den без смещения модуля: den доходит до 4·10^9
        if (static_cast<std::uint64_t>(h) * den < (rem << 32)) ++y;
        if (!put_material(copy, i, static_cast<std::uint32_t>(y)))
            return DisassembleResult{.fail = CraftFail::InventoryFull};
        out.yield[i] = static_cast<std::uint32_t>(y);
        out.total += static_cast<std::uint32_t>(y);
    }
    inv = copy;
    out.item = id;
    craft_publish_sound(at, noise, layer, pos, actor);
    return out;
}

static bool craft_learn(CraftingState& st, ItemId id) {
    if (!item_valid(id)) return false;
    if ((craft_recipe(id).flags & kCraftDiscoverable) == 0) return false;
    if (craft_known(st, id)) return false;
    const std::size_t bit = static_cast<std::size_t>(item_row(id)) - 1;
    st.known[bit >> 6] |= (1ull << (bit & 63));
    return true;
}

static std::uint32_t craft_learn_from_source(CraftingState& st, std::size_t index) {
    if (index >= kCraftSourceCount) return 0;
    const CraftSource& src = kCraftSources[index];
    std::uint32_t learned = 0;
    for (std::size_t i = 0; i < src.count && i < kCraftSourceMaxRecipes; ++i)
        if (craft_learn(st, src.recipe[i])) ++learned;
    return learned;
}

std::size_t craft_source_for_item(ItemId id) {
    if (!item_valid(id)) return kCraftSourceCount;
    for (std::size_t i = 0; i < kCraftSourceCount; ++i)
        if (item_row(kCraftSources[i].unlock) == item_row(id)) return i;
    return kCraftSourceCount;
}

LearnResult craft_learn_from_item(CraftingState& st, Inventory& inv, ItemId item) {
    LearnResult out{};
    const std::size_t src = craft_source_for_item(item);
    if (src == kCraftSourceCount) return out;
    for (ItemSlot& s : inv.slots) {
        if (s.item != item || s.count == 0) continue;
        out.source = src;
        out.learned = craft_learn_from_source(st, src);
        if (out.learned == 0 || kCraftSources[src].consume == 0) return out;
        stack_drop(s, 1);
        out.consumed = true;
        return out;
    }
    return out;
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

}

void craft_write(const CraftingState& st, std::uint8_t* out) {
    if (!out) return;
    std::uint8_t* p = out;
    for (std::size_t w = 0; w < kCraftKnownWords; ++w) {
        put_u32(p, static_cast<std::uint32_t>(st.known[w] & 0xffffffffull));
        put_u32(p, static_cast<std::uint32_t>(st.known[w] >> 32));
    }
}

bool craft_read(const std::uint8_t* in, std::size_t n, CraftingState& st) {
    // untouched on refusal
    if (!in || n < kCraftingWire) return false;
    CraftingState tmp{};
    const std::uint8_t* p = in;
    for (std::size_t w = 0; w < kCraftKnownWords; ++w) {
        const std::uint32_t lo = get_u32(p);
        const std::uint32_t hi = get_u32(p);
        tmp.known[w] = static_cast<std::uint64_t>(lo) |
                       (static_cast<std::uint64_t>(hi) << 32);
    }

    // if constexpr: обычный if над константой — C4127 под MSVC /W4, а предупреждений ноль
    constexpr std::size_t kSpareBits = kCraftKnownWords * 64 - kCraftRecipeCount;
    if constexpr (kSpareBits > 0)
        tmp.known[kCraftKnownWords - 1] &= (~0ull >> kSpareBits);

    st = tmp;
    return true;
}

RepairResult craft_repair_item(const CraftingState&, Inventory& inv, int slot,
                               InteractId at, NoiseField* noise,
                               LayerId layer, vec3 pos,
                               std::uint32_t actor) {
    RepairResult out{};
    if (slot < 0 || slot >= kInvSlots) {
        out.fail = CraftFail::EmptySlot;
        return out;
    }
    const ItemSlot& s = inv.slots[slot];
    if (!item_valid(s.item) || s.count == 0) {
        out.fail = CraftFail::EmptySlot;
        return out;
    }
    out.chargeBefore = charge_of(s);
    out.chargeMax = item_charge_max(s.item);
    if (item_durability(s.item) == 0 || item_charge_capacity(s.item)) {
        out.fail = CraftFail::NotRepairable;
        return out;
    }
    // минт: успех даром, не отказ — кнопка «починить
    if (out.chargeBefore >= out.chargeMax) {
        // всё» не должна спотыкаться о целые предметы
        out.ok = true;
        return out;
    }

    const CraftRecipe& r = craft_recipe(s.item);
    if (!craft_station_ok(r.station, at)) {
        out.fail = CraftFail::StationMismatch;
        return out;
    }

    const std::uint32_t damage = out.chargeMax - out.chargeBefore;
    std::uint32_t need[kCraftMaterials];
    craft_cost(s.item, need);
    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        const std::uint64_t q =
            (static_cast<std::uint64_t>(need[i]) * damage + out.chargeMax - 1u) /
            out.chargeMax;
        need[i] = static_cast<std::uint32_t>(q);
    }
    Inventory copy = inv;
    if (!take_materials(copy, need)) {
        out.fail = CraftFail::InsufficientMaterials;
        return out;
    }
    copy.slots[slot].charge = out.chargeMax;
    inv = copy;
    for (const std::uint32_t n : need) out.costTotal += n;
    out.ok = true;
    craft_publish_sound(at, noise, layer, pos, actor);
    return out;
}

}
