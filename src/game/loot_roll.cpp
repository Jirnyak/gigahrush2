#include "game/loot_roll.h"

#include <cstring>
#include <limits>

#include "core/rng.h"
#include "game/ranged_table.h"

namespace giga::game {

namespace {

std::int64_t bundle_cost(const LootQuery& q, ItemId id) {
    if (!item_valid(id)) return 0;
    const std::int64_t v = item_def(id).value;
    const RangedDef* rd = ranged_for_item(id);
    if (rd == nullptr || ranged_is_thrown(id) || !item_valid(rd->ammo) ||
        q.magsPerGun == 0)
        return v;
    const std::int64_t av = item_def(rd->ammo).value;
    if (av <= 0) return v;
    return v + static_cast<std::int64_t>(rd->magazine) * q.magsPerGun * av;
}

std::uint64_t roll_weight(const LootQuery& q, ItemId id, std::int32_t left) {
    if (!item_valid(id)) return 0;
    const ItemDef& d = item_def(id);
    if (d.value < 0 || bundle_cost(q, id) > left) return 0;
    const std::size_t cat = d.category < static_cast<std::uint8_t>(ItemCategory::Count)
                                ? d.category
                                : 0u;
    std::uint64_t w = static_cast<std::uint64_t>(d.spawnWeight) * q.catPct[cat];
    if (static_cast<EquipSlot>(d.equipSlot) != EquipSlot::None &&
        static_cast<ItemCategory>(d.category) != ItemCategory::Weapon)
        w = w * q.wearPct / 100u;
    return w;
}

} // namespace

LootOut loot_roll(const LootQuery& q, std::uint32_t seed, Inventory& into) {
    LootOut out;
    if (q.budget < 0) return out;
    std::int32_t left = q.budget;
    const std::uint8_t cashPct = q.cashPct > 100u ? 100u : q.cashPct;
    const std::uint8_t bankPct = q.bankPct > 100u ? 100u : q.bankPct;
    if (left > 0 && cashPct != 0 && item_valid(q.cashItem) &&
        item_def(q.cashItem).value > 0) {
        const std::int32_t unit = item_def(q.cashItem).value;
        std::int64_t want =
            static_cast<std::int64_t>(left) * cashPct / 100 / unit;
        while (want > 0) {
            const std::uint16_t chunk =
                static_cast<std::uint16_t>(want > 0xFFFF ? 0xFFFF : want);
            const std::uint16_t got = static_cast<std::uint16_t>(
                chunk - inventory_give(into, q.cashItem, chunk));
            if (got == 0) break;
            const std::int64_t add = static_cast<std::int64_t>(unit) * got;
            left -= static_cast<std::int32_t>(add);
            out.cash += static_cast<std::int32_t>(add);
            out.spent += static_cast<std::int32_t>(add);
            want -= got;
        }
    }
    const std::uint32_t pr = hash_u32(seed ^ 0xB0CCA700u);
    const std::uint32_t lo = q.itemsMin <= q.itemsMax ? q.itemsMin : q.itemsMax;
    const std::uint32_t n =
        q.itemsMax == 0
            ? 0u
            : lo + pr % (static_cast<std::uint32_t>(q.itemsMax) - lo + 1u);
    for (std::uint32_t k = 0; k < n; ++k) {
        const std::uint32_t h = hash_u32(pr ^ ((k + 1u) * 0x9E3779B9u));
        std::uint64_t total = 0;
        for (const ItemId id : item_rows()) total += roll_weight(q, id, left);
        if (total == 0) break;  // в остаток не влезает ничего
        const std::uint64_t pick =
            ((static_cast<std::uint64_t>(h) << 32) | hash_u32(h ^ 0x5EEDu)) % total;
        std::uint64_t acc = 0;
        ItemId it = kInvalidItem;
        for (const ItemId id : item_rows()) {
            acc += roll_weight(q, id, left);
            if (pick < acc) {
                it = id;
                break;
            }
        }
        if (it == kInvalidItem) break;
        const ItemDef& d = item_def(it);
        const RangedDef* rd = ranged_for_item(it);
        const bool gunWithAmmo = rd != nullptr && !ranged_is_thrown(it) &&
                                 item_valid(rd->ammo) && q.magsPerGun > 0;
        std::uint16_t cnt = 1;
        if (d.stackMax > 1 && !gunWithAmmo) {
            cnt = static_cast<std::uint16_t>(1u + ((h >> 8) % 3u));
            if (d.value > 0) {
                const std::int32_t fit = left / d.value;
                if (fit < cnt) cnt = static_cast<std::uint16_t>(fit < 1 ? 1 : fit);
            }
        }
        // `inventory_give` возвращает НЕУЛОЖЕННЫЙ ОСТАТОК ([item_table.h]).
        const std::uint16_t got =
            static_cast<std::uint16_t>(cnt - inventory_give(into, it, cnt));
        if (got == 0) break;  // сумка полна
        const std::int64_t cost = static_cast<std::int64_t>(d.value) * got;
        left -= static_cast<std::int32_t>(cost);
        out.spent += static_cast<std::int32_t>(cost);
        ++out.items;

        if (gunWithAmmo) {
            const bool firstGun = (out.gun == kInvalidItem);
            if (firstGun) out.gun = it;
            std::uint32_t want = static_cast<std::uint32_t>(rd->magazine) * q.magsPerGun;
            const std::int32_t av = item_def(rd->ammo).value;
            if (av > 0) {
                const std::int32_t fit = left / av;
                if (static_cast<std::int32_t>(want) > fit)
                    want = fit > 0 ? static_cast<std::uint32_t>(fit) : 0u;
            }
            if (want > 0xFFFFu) want = 0xFFFFu;
            if (want > 0) {
                const std::uint16_t ag = static_cast<std::uint16_t>(
                    want - inventory_give(into, rd->ammo,
                                          static_cast<std::uint16_t>(want)));
                const std::int64_t ammoCost =
                    av > 0 ? static_cast<std::int64_t>(av) * ag : 0;
                left -= static_cast<std::int32_t>(ammoCost);
                out.spent += static_cast<std::int32_t>(ammoCost);
                if (firstGun) out.ammo = ag;   // прибор: патроны первого ствола
            }
        }
    }
    if (bankPct != 0 && left > 0)
        out.bank = static_cast<std::int32_t>(static_cast<std::int64_t>(left) *
                                             bankPct / 100);
    return out;
}

const LootProfile* loot_profile_pick(const LootProfile* table, std::size_t n,
                               std::uint16_t faction, const char* module) {
    if (table == nullptr) return nullptr;
    const LootProfile* fallback = nullptr;
    for (std::size_t i = 0; i < n; ++i) {
        const LootProfile& d = table[i];
        if (static_cast<std::uint16_t>(d.faction) != faction) continue;
        if (d.module == nullptr || d.module[0] == '\0') {
            if (fallback == nullptr) fallback = &d;
            continue;
        }
        if (module != nullptr && std::strcmp(d.module, module) == 0) return &d;
    }
    return fallback;
}

std::int32_t record_wealth(std::int32_t mean, std::uint32_t r) {
    if (mean <= 0) return 0;
    const std::uint64_t span = 2u * static_cast<std::uint64_t>(mean) + 1u;
    const std::uint64_t v = hash_u32(r ^ 0x5EA1D00Du) % span;
    const std::uint64_t cap =
        static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max());
    return static_cast<std::int32_t>(v > cap ? cap : v);
}

LootQuery loot_query_of(const LootProfile& def, int floor) {
    LootQuery q;
    const int safeFloor =
        floor == std::numeric_limits<int>::min()
            ? std::numeric_limits<int>::max()
            : floor;
    const std::int64_t rawBudget =
        static_cast<std::int64_t>(kLootValueCap[economy_band(safeFloor)]) *
        def.budgetPct / 100;
    const std::int64_t maxBudget = std::numeric_limits<std::int32_t>::max();
    q.budget = static_cast<std::int32_t>(
        rawBudget > maxBudget ? maxBudget : rawBudget);
    q.floor = floor;
    q.itemsMin = def.itemsMin;
    q.itemsMax = def.itemsMax;
    q.magsPerGun = def.magsPerGun;
    for (std::size_t c = 0; c < static_cast<std::size_t>(ItemCategory::Count); ++c)
        q.catPct[c] = def.catPct[c];
    q.wearPct = def.wearPct;
    q.cashPct = def.cashPct;
    q.cashItem = def.cashItem;
    q.bankPct = def.bankPct;
    return q;
}

LootOut loot_by_profile(std::uint8_t profile, int floor, std::uint32_t seed,
                        Inventory& into) {
    if (profile >= kLootProfileCount) return {};
    LootQuery q = loot_query_of(kLootProfiles[profile], floor);
    q.budget = record_wealth(q.budget, seed);
    return loot_roll(q, seed, into);
}

} // namespace giga::game
