#include "game/loot_probe.h"

#include <cstdio>

#include "core/rng.h"
#include "game/container.h"
#include "game/loot.h"
#include "game/loot_roll.h"
#include "game/population.h"
#include "game/ranged_table.h"

namespace giga::game {

namespace {

struct LootTally {
    double rub = 0.0;
    double cash = 0.0;
    std::uint32_t rolls = 0;
    std::uint32_t empty = 0;
    std::uint32_t guns = 0;
    std::uint32_t loaded = 0;
};

void tally(LootTally& t, const Inventory& inv) {
    ++t.rolls;
    const std::int32_t v = inventory_value(inv);
    t.rub += v;
    t.cash += static_cast<double>(inventory_count(inv, kItemRuble)) *
              item_def(kItemRuble).value;
    if (v == 0) ++t.empty;
    bool gun = false, ammo = false;
    for (const ItemSlot& s : inv.slots) {
        if (!item_valid(s.item)) continue;
        const RangedDef* rd = ranged_for_item(s.item);
        if (rd == nullptr || ranged_is_thrown(s.item)) continue;
        gun = true;
        if (item_valid(rd->ammo) && inventory_count(inv, rd->ammo) > 0) ammo = true;
    }
    t.guns += gun ? 1u : 0u;
    t.loaded += ammo ? 1u : 0u;
}

void print(int floor, const char* what, const char* name, const LootTally& t) {
    const double n = t.rolls != 0 ? static_cast<double>(t.rolls) : 1.0;
    std::fprintf(stderr,
                 "[лут] этаж %d %s %s: ₽ ср %.0f, наличные ср %.0f, пусто %.1f%%, "
                 "ствол %.1f%%, с патронами %.1f%%\n",
                 floor, what, name, t.rub / n, t.cash / n, 100.0 * t.empty / n,
                 100.0 * t.guns / n, 100.0 * t.loaded / n);
}

std::uint32_t probe_seed(std::uint32_t s, std::uint32_t salt) {
    return hash_u32(s * 0x9E3779B9u ^ salt);
}

} // namespace

void loot_probe_print(std::uint32_t rolls) {
    constexpr int kFloors[] = {6, 0, -26, -50};
    char name[8];
    for (const int f : kFloors) {
        for (std::size_t k = 0; k < static_cast<std::size_t>(ContainerKind::Count); ++k) {
            LootTally t;
            for (std::uint32_t s = 0; s < rolls; ++s)
                tally(t, roll_container(static_cast<ContainerKind>(k), f,
                                        probe_seed(s, 0xC0FFEEu))
                             .inv);
            std::snprintf(name, sizeof name, "%zu", k);
            print(f, "ящик", name, t);
        }
        for (std::size_t p = 0; p < kLootProfileCount; ++p) {
            LootTally t;
            for (std::uint32_t s = 0; s < rolls; ++s) {
                Inventory inv{};
                if (kLootProfiles[p].faction == Faction::Count) {
                    LootQuery q = loot_query_of(kLootProfiles[p], f);
                    const std::uint32_t seed = probe_seed(s, 0x7E0F1u);
                    q.budget = record_wealth(q.budget, seed);
                    (void)loot_roll(q, seed, inv);
                } else {
                    pocket_fill(static_cast<std::uint16_t>(kLootProfiles[p].faction),
                                30, f, kLootProfiles[p].module, probe_seed(s, 0x90C4E7u),
                                inv);
                }
                tally(t, inv);
            }
            print(f, kLootProfiles[p].faction == Faction::Count ? "профиль" : "карман",
                  kLootProfiles[p].id, t);
        }
    }
}

} // namespace giga::game
