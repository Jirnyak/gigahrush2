#include "game/craft.h"

#include <bit>

#include "core/rng.h"
#include "game/item_charge.h"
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
AxisShare axis_share(ItemId id, const CraftRecipe& r, std::uint32_t sum, std::size_t i) {
    const std::int32_t v = item_def(id).value;
    return {static_cast<std::uint64_t>(v > 0 ? v : 0) * r.comp[i],
            static_cast<std::uint64_t>(sum) * kCraftAxisPrice[i]};
}

} // namespace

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
    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        if (r.comp[i] == 0) continue;
        const AxisShare a = axis_share(id, r, sum, i);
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

void craft_missing(const CraftingState& st, ItemId id, std::uint32_t* out) {
    if (!out) return;
    for (std::size_t i = 0; i < kCraftMaterials; ++i) out[i] = 0;
    std::uint32_t cost[kCraftMaterials];
    craft_cost(id, cost);
    for (std::size_t i = 0; i < kCraftMaterials; ++i)
        if (st.mat[i] < cost[i]) out[i] = cost[i] - st.mat[i];
}

CraftFail craft_check(const CraftingState& st, const Inventory& inv, ItemId id,
                      InteractId at) {
    if (!item_valid(id)) return CraftFail::UnknownItem;
    const CraftRecipe& r = craft_recipe(id);
    if (!craft_known(st, id))
        return (r.flags & kCraftDiscoverable) ? CraftFail::NotLearned
                                              : CraftFail::NotDiscoverable;
    if (!craft_station_ok(r.station, at)) return CraftFail::StationMismatch;
    std::uint32_t cost[kCraftMaterials];
    craft_cost(id, cost);
    for (std::size_t i = 0; i < kCraftMaterials; ++i)
        if (st.mat[i] < cost[i]) return CraftFail::InsufficientMaterials;
    Inventory probe = inv;
    if (inventory_give(probe, id, 1) != 0) return CraftFail::InventoryFull;
    return CraftFail::None;
}

CraftResult craft_item(CraftingState& st, Inventory& inv, ItemId id,
                       InteractId at) {
    CraftResult out{};
    out.fail = craft_check(st, inv, id, at);
    if (out.fail != CraftFail::None) return out;

    (void)inventory_give(inv, id, 1);

    std::uint32_t cost[kCraftMaterials];
    craft_cost(id, cost);
    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        st.mat[i] -= cost[i];
        out.spent += cost[i];
    }
    out.item = id;
    return out;
}

DisassembleResult craft_disassemble(CraftingState& st, Inventory& inv, int slot,
                                    InteractId at, std::uint32_t rollKey) {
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

    ItemSlot& live = inv.slots[slot];
    live.count = static_cast<std::uint16_t>(live.count - 1);
    if (live.count == 0) live = ItemSlot{};

    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        if (r.comp[i] == 0) continue;
        const AxisShare a = axis_share(id, r, sum, i);
        if (a.den == 0) continue;
        const std::uint64_t den = 2u * a.den;
        std::uint64_t y = a.num / den;
        const std::uint64_t rem = a.num % den;
        const std::uint32_t h =
            hash3(rollKey, kMaterialSalt ^ item_bits(id), static_cast<std::uint32_t>(i));
        // h · den < rem · 2^32 — жребий rem/den без смещения модуля: den доходит до 4·10^9
        if (static_cast<std::uint64_t>(h) * den < (rem << 32)) ++y;
        const std::uint64_t banked = static_cast<std::uint64_t>(st.mat[i]) + y;
        st.mat[i] = banked > kCraftMaterialMax ? kCraftMaterialMax
                                               : static_cast<std::uint32_t>(banked);
        out.yield[i] = static_cast<std::uint32_t>(y);
        out.total += static_cast<std::uint32_t>(y);
    }
    out.fail = CraftFail::None;
    out.item = id;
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
        s.count = static_cast<std::uint16_t>(s.count - 1);
        if (s.count == 0) s = ItemSlot{};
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

} // namespace

void craft_write(const CraftingState& st, std::uint8_t* out) {
    if (!out) return;
    std::uint8_t* p = out;
    for (std::size_t w = 0; w < kCraftKnownWords; ++w) {
        put_u32(p, static_cast<std::uint32_t>(st.known[w] & 0xffffffffull));
        put_u32(p, static_cast<std::uint32_t>(st.known[w] >> 32));
    }
    for (std::size_t i = 0; i < kCraftMaterials; ++i) put_u32(p, st.mat[i]);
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

    // if constexpr: обычный if над константой — C4127 под MSVC /W4, а предупреждений ноль
    constexpr std::size_t kSpareBits = kCraftKnownWords * 64 - kCraftRecipeCount;
    if constexpr (kSpareBits > 0)
        tmp.known[kCraftKnownWords - 1] &= (~0ull >> kSpareBits);

    st = tmp;
    return true;
}

RepairResult craft_repair_item(CraftingState& st, Inventory& inv, int slot,
                               InteractId at) {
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
    out.chargeBefore = charge_of(s);
    out.chargeMax = item_charge_max(s.item);
    if (item_durability(s.item) == 0 || item_charge_capacity(s.item)) {
        out.fail = CraftFail::NotRepairable;  // вечный предмет — чинить нечего
        return out;
    }
    if (out.chargeBefore >= out.chargeMax) {   // минт: успех даром, не отказ — кнопка «починить
        out.ok = true;          // всё» не должна спотыкаться о целые предметы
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
            (static_cast<std::uint64_t>(need[i]) * damage * s.count + out.chargeMax - 1u) /
            out.chargeMax;
        if (q > st.mat[i]) {
            out.fail = CraftFail::InsufficientMaterials;
            return out;
        }
        need[i] = static_cast<std::uint32_t>(q);
    }
    for (std::size_t i = 0; i < kCraftMaterials; ++i) {
        st.mat[i] -= need[i];
        out.costTotal += need[i];
    }
    s.charge = out.chargeMax;
    out.ok = true;
    return out;
}

bool craft_request_push(CraftRequestQueue& q, const CraftRequest& req) {
    if (req.kind == CraftReqKind::None || req.kind >= CraftReqKind::Count)
        return false;
    if (q.count >= kCraftQueueCap) {
        ++q.dropped;
        return false;
    }
    q.items[q.count++] = req;
    return true;
}

std::uint32_t craft_queue_step(CraftRequestQueue& q, CraftingState& st,
                               CraftInvLookup lookup, void* user,
                               EventBus* bus, std::uint64_t tick,
                               CraftOutcome* out, std::uint32_t outCap) {
    const std::uint32_t n = q.count < kCraftQueueCap ? q.count : static_cast<std::uint32_t>(kCraftQueueCap);
    for (std::uint32_t i = 0; i < n; ++i) {
        const CraftRequest& req = q.items[i];
        CraftOutcome res{};
        res.actorId = req.actorId;
        res.actor = req.actor;
        res.kind = req.kind;
        res.item = req.item;

        Inventory* inv = lookup != nullptr ? lookup(user, req.actorId) : nullptr;
        if (inv == nullptr) {
            res.fail = CraftFail::EmptySlot;
            if (out != nullptr && i < outCap) out[i] = res;
            continue;
        }

        switch (req.kind) {
            case CraftReqKind::Craft: {
                const std::uint8_t want = req.count == 0 ? 1u : req.count;
                for (std::uint8_t k = 0; k < want; ++k) {
                    const CraftResult cr = craft_item(st, *inv, req.item, req.station);
                    if (cr.fail != CraftFail::None) {
                        if (res.doneCount == 0) res.fail = cr.fail;
                        break;
                    }
                    ++res.doneCount;
                    res.spentOrYield += cr.spent;
                    res.item = cr.item;
                }
                if (res.doneCount > 0) {
                    res.ok = 1;
                    res.fail = CraftFail::None;
                    if (bus != nullptr)
                        deed_publish(*bus, kVerbCraft, req.actor, kDeedNotPerson, req.pos, tick);
                }
                break;
            }
            case CraftReqKind::Disassemble: {
                if (req.slot < 0 || req.slot >= kInvSlots) {
                    res.fail = CraftFail::EmptySlot;
                    break;
                }
                if (((req.equippedMask >> static_cast<std::uint32_t>(req.slot)) & 1ull) != 0) {
                    res.fail = CraftFail::NoComposition;
                    break;
                }
                const std::uint8_t want = req.count == 0 ? 1u : req.count;
                const std::uint32_t baseKey =
                    static_cast<std::uint32_t>(tick) ^
                    (req.actorId * 2654435761u) ^
                    (static_cast<std::uint32_t>(req.slot) << 8);
                for (std::uint8_t k = 0; k < want; ++k) {
                    const DisassembleResult dr = craft_disassemble(
                        st, *inv, static_cast<int>(req.slot), req.station,
                        baseKey ^ static_cast<std::uint32_t>(k));
                    if (dr.fail != CraftFail::None) {
                        if (res.doneCount == 0) res.fail = dr.fail;
                        break;
                    }
                    ++res.doneCount;
                    res.spentOrYield += dr.total;
                    res.item = dr.item;
                    for (std::size_t m = 0; m < kCraftMaterials; ++m)
                        res.yield[m] += dr.yield[m];
                }
                if (res.doneCount > 0) {
                    res.ok = 1;
                    res.fail = CraftFail::None;
                    if (bus != nullptr)
                        deed_publish(*bus, kVerbCraft, req.actor, kDeedNotPerson, req.pos, tick);
                }
                break;
            }
            case CraftReqKind::Repair: {
                if (req.slot >= 0 && req.slot < kInvSlots)
                    res.item = inv->slots[req.slot].item;
                const RepairResult rr = craft_repair_item(
                    st, *inv, static_cast<int>(req.slot), req.station);
                res.ok = rr.ok ? 1u : 0u;
                res.fail = rr.fail;
                res.chargeBefore = rr.chargeBefore;
                res.chargeMax = rr.chargeMax;
                res.spentOrYield = rr.costTotal;
                res.doneCount = rr.ok ? 1u : 0u;
                if (rr.ok && rr.costTotal > 0 && bus != nullptr)
                    deed_publish(*bus, kVerbCraft, req.actor, kDeedNotPerson, req.pos, tick);
                break;
            }
            case CraftReqKind::Learn: {
                ItemId carrier = req.item;
                if (carrier == kInvalidItem && req.slot >= 0 && req.slot < kInvSlots)
                    carrier = inv->slots[req.slot].item;
                res.item = carrier;
                const LearnResult lr = craft_learn_from_item(st, *inv, carrier);
                res.learned = lr.learned;
                res.consumed = lr.consumed ? 1u : 0u;
                res.source = lr.source < kCraftSourceCount
                                 ? static_cast<std::uint16_t>(lr.source)
                                 : static_cast<std::uint16_t>(0xFFFFu);
                if (lr.learned > 0) {
                    res.ok = 1;
                    res.doneCount = 1;
                    res.fail = CraftFail::None;
                    if (bus != nullptr)
                        deed_publish(*bus, kVerbCraft, req.actor, kDeedNotPerson, req.pos, tick);
                } else {
                    res.fail = CraftFail::NotLearned;
                }
                break;
            }
            case CraftReqKind::None:
            case CraftReqKind::Count:
                res.fail = CraftFail::UnknownItem;
                break;
        }
        if (out != nullptr && i < outCap) out[i] = res;
    }
    q.count = 0;
    return n;
}

} // namespace giga::game
