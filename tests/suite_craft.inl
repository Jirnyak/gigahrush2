#include <cstdio>
#include <cstring>

#include "game/combat.h"
#include "game/craft.h"
#include "game/weapon_table.h"

namespace craft_detail {

// Total across the eight axes of a recipe's cost vector.
inline std::uint32_t vec_total(const CraftRecipe& r) {
    std::uint32_t t = 0;
    for (std::size_t i = 0; i < kCraftMaterials; ++i) t += r.comp[i];
    return t;
}

template <typename Pred>
inline ItemId only_item(Pred pred) {
    ItemId found = kInvalidItem;
    int n = 0;
    for (const ItemId id : item_rows()) {
        if (!pred(id)) continue;
        ++n;
        found = id;
    }
    return n == 1 ? found : kInvalidItem;
}

inline bool default_known(ItemId id) {
    return (craft_recipe(id).flags & kCraftKnownByDefault) != 0;
}

inline ItemCategory cat_of(ItemId id) {
    return static_cast<ItemCategory>(item_def(id).category);
}

inline InteractId station_of(ItemId id) {
    return craft_recipe(id).station;
}

// Fill the bank with exactly a recipe's cost — no more, so "spent" is provable by
// the bank being empty afterwards rather than by arithmetic on a large number.
inline void fund_exactly(CraftingState& st, ItemId id) {
    craft_cost(id, st.mat);
}

inline std::uint32_t bank_total(const CraftingState& st) {
    std::uint32_t t = 0;
    for (std::size_t i = 0; i < kCraftMaterials; ++i) t += st.mat[i];
    return t;
}

inline std::uint32_t held(const Inventory& inv, ItemId id) {
    std::uint32_t n = 0;
    for (const ItemSlot& s : inv.slots)
        if (s.item == id) n += s.count;
    return n;
}

inline std::size_t consuming_source() {
    for (std::size_t i = 0; i < kCraftSourceCount; ++i)
        if (kCraftSources[i].unlock != kInvalidItem && kCraftSources[i].consume != 0)
            return i;
    return kCraftSourceCount;
}

} // namespace craft_detail

static void test_craft_all() {
    using namespace craft_detail;

    // Work counters. Asserted as COUNTS, never as wall-clock — the machine's clock
    // is not a property of the code.
    std::uint32_t checksRun = 0, disassembliesRun = 0, craftsRun = 0;

    { // ---- 1. the premise, measured off the compiled table -------------------
        std::uint32_t total = 0, maxRow = 0, maxAxis = 0;
        std::uint32_t minRow = 0xffffffffu;
        int zeroRows = 0, defaults = 0, discoverable = 0, badRow = 0;

        for (const ItemId id : item_rows()) {
            const CraftRecipe& r = craft_recipe(id);
            const std::uint32_t t = vec_total(r);
            total += t;
            if (t == 0) ++zeroRows;
            if (t > maxRow) maxRow = t;
            if (t < minRow) minRow = t;
            for (std::size_t i = 0; i < kCraftMaterials; ++i)
                if (r.comp[i] > maxAxis) maxAxis = r.comp[i];
            CHECK_LOOP(badRow, r.station == kNoInteract || interact_craft_station(r.station) == r.station);
            std::uint32_t cost[kCraftMaterials];
            craft_cost(id, cost);
            std::uint64_t paid = 0, slack = 0;
            for (std::size_t i = 0; i < kCraftMaterials; ++i) {
                paid += static_cast<std::uint64_t>(cost[i]) * kCraftAxisPrice[i];
                if (r.comp[i] != 0) slack += kCraftAxisPrice[i];
            }
            const std::int32_t v = item_def(id).value;
            const std::uint64_t worth = static_cast<std::uint64_t>(v > 0 ? v : 0);
            CHECK_LOOP(badRow, paid >= worth && paid <= worth + slack);
            if (r.flags & kCraftKnownByDefault) ++defaults;
            if (r.flags & kCraftDiscoverable) ++discoverable;
        }
        CHECK(badRow == 0);

        CHECK(zeroRows == 0);           // craft_disassemble's modulo depends on this
        CHECK(defaults > 0);
        CHECK(discoverable == static_cast<int>(kCraftRecipeCount));

        std::fprintf(stderr,
                     "[craft] %zu recipes, %u material units (min %u / max %u / "
                     "max axis %u), %d known by default\n",
                     kCraftRecipeCount, total, minRow, maxRow, maxAxis, defaults);
    }

    { // ---- 2. a fresh run knows the starting set and can afford none of it --
        CraftingState st{};
        craft_init(st);
        CHECK(craft_known_count(st) > 0u);
        CHECK(bank_total(st) == 0u);

        Inventory inv{};
        int knownSeen = 0, badKnown = 0;
        for (const ItemId id : item_rows()) {
            if (!craft_known(st, id)) continue;
            ++knownSeen;
            const InteractId at = station_of(id);
            const CraftFail f = craft_check(st, inv, id, at);
            ++checksRun;
            CHECK_LOOP(badKnown, f == CraftFail::InsufficientMaterials);
        }
        CHECK(badKnown == 0);
        CHECK(knownSeen == static_cast<int>(craft_known_count(st)));
        // Nothing unknown reports anything but "not learned" at its own station.
        CHECK(craft_check(st, inv, kInvalidItem, kNoInteract) ==
              CraftFail::UnknownItem);
        CHECK(craft_check(st, inv, static_cast<ItemId>(kCraftRecipeCount + 1),
                          kNoInteract) == CraftFail::UnknownItem);
    }

    // Subjects, resolved by property and printed. `only_item` returns kInvalidItem
    // on ambiguity, so a content edit that breaks uniqueness fails here loudly.
    const ItemId knife = only_item([](ItemId id) {
        return default_known(id) && cat_of(id) == ItemCategory::Weapon &&
               station_of(id) == InteractId::Lathe;
    });
    const ItemId bandage = only_item([](ItemId id) {
        return default_known(id) && cat_of(id) == ItemCategory::Medicine;
    });
    const ItemId round9mm = only_item([](ItemId id) {
        return default_known(id) && cat_of(id) == ItemCategory::Ammo;
    });
    const ItemId chalk = only_item([](ItemId id) {
        return default_known(id) && cat_of(id) == ItemCategory::Tool;
    });
    CHECK(knife != kInvalidItem);
    CHECK(bandage != kInvalidItem);
    CHECK(round9mm != kInvalidItem);
    CHECK(chalk != kInvalidItem);
    std::fprintf(stderr,
                 "[craft] subjects: knife=%u bandage=%u ammo_9mm=%u chalk=%u\n",
                 static_cast<std::uint32_t>(knife), static_cast<std::uint32_t>(bandage),
                 static_cast<std::uint32_t>(round9mm), static_cast<std::uint32_t>(chalk));

    { // ---- 3. a real recipe crafts from real inputs --------------------------
        // The knife: 1 mechanics + 2 metal, at a lathe. Funded to the exact cost, so
        // "the bank was debited" is provable by it reaching zero.
        CraftingState st{};
        craft_init(st);
        fund_exactly(st, knife);
        const std::uint32_t cost = craft_cost_total(knife);
        CHECK(cost > 0u);
        CHECK(bank_total(st) == cost);

        Inventory inv{};
        // Wrong bench first, because a success that was never gated proves nothing.
        CHECK(craft_check(st, inv, knife, InteractId::LabBench) ==
              CraftFail::StationMismatch);
        CHECK(craft_check(st, inv, knife, kNoInteract) ==
              CraftFail::StationMismatch);
        checksRun += 2;
        CHECK(held(inv, knife) == 0u);
        CHECK(bank_total(st) == cost);       // a refusal spends nothing

        const CraftResult res = craft_item(st, inv, knife, InteractId::Lathe);
        ++craftsRun;
        CHECK(res.fail == CraftFail::None);
        CHECK(res.item == knife);
        CHECK(res.spent == cost);
        CHECK(held(inv, knife) == 1u);
        CHECK(bank_total(st) == 0u);         // spent to the last unit
        // ...and having spent it, the same craft now fails on materials rather than
        // succeeding a second time for free.
        CHECK(craft_check(st, inv, knife, InteractId::Lathe) ==
              CraftFail::InsufficientMaterials);
        ++checksRun;

        // A lab recipe at a lab, and an `Any` recipe anywhere: the station rule is
        // asymmetric and both directions need proving.
        fund_exactly(st, bandage);
        CHECK(craft_item(st, inv, bandage, station_of(bandage)).fail ==
              CraftFail::None);
        ++craftsRun;
        CHECK(held(inv, bandage) == 1u);
        CHECK(craft_station_ok(kNoInteract, kNoInteract));
        CHECK(craft_station_ok(kNoInteract, InteractId::Lathe));
        CHECK(!craft_station_ok(InteractId::Lathe, kNoInteract));
        CHECK(!craft_station_ok(InteractId::LabBench, InteractId::Workbench));
    }

    { // ---- 4. every failure reason has its own text -------------------------
        for (std::uint8_t a = 0; a < static_cast<std::uint8_t>(CraftFail::Count); ++a) {
            const char* ta = craft_fail_text(static_cast<CraftFail>(a));
            CHECK(ta != nullptr && ta[0] != '\0');
            for (std::uint8_t b = 0; b < a; ++b)
                CHECK(std::strcmp(ta, craft_fail_text(static_cast<CraftFail>(b))) != 0);
        }
    }

    { // ---- 5. disassembly returns half the value, in the item's own proportion
        double valueIn = 0.0, valueOut = 0.0;
        std::uint32_t offVector = 0, overCost = 0, badDisassemble = 0;
        const std::uint32_t kKeys = 7;
        for (const ItemId id : item_rows()) {
            const CraftRecipe& r = craft_recipe(id);
            std::uint32_t cost[kCraftMaterials];
            craft_cost(id, cost);
            for (std::uint32_t k = 0; k < kKeys; ++k) {
                CraftingState st{};
                craft_init(st);
                Inventory inv{};
                inv.slots[0] = ItemSlot{id, 1};
                const DisassembleResult d = craft_disassemble(
                    st, inv, 0, InteractId::Workbench, k * 2654435761u + item_bits(id));
                ++disassembliesRun;
                CHECK_LOOP(badDisassemble, d.fail == CraftFail::None);
                CHECK_LOOP(badDisassemble, d.item == id);
                CHECK_LOOP(badDisassemble, bank_total(st) == d.total);
                CHECK_LOOP(badDisassemble, inv.slots[0].item == kInvalidItem);
                for (std::size_t i = 0; i < kCraftMaterials; ++i) {
                    if (r.comp[i] == 0 && d.yield[i] != 0) ++offVector;
                    if (d.yield[i] > cost[i]) ++overCost;
                    valueOut += static_cast<double>(d.yield[i]) * kCraftAxisPrice[i];
                }
                valueIn += item_def(id).value;
            }
        }
        CHECK(badDisassemble == 0u);
        CHECK(offVector == 0u);
        CHECK(overCost == 0u);
        CHECK(valueOut > 0.45 * valueIn && valueOut < 0.55 * valueIn);
        std::fprintf(stderr,
                     "[craft] disassembly: %.0f of %.0f roubles recovered over %u rolls "
                     "(%.2f%%, law 50%%)\n",
                     valueOut, valueIn, disassembliesRun, 100.0 * valueOut / valueIn);
    }

    { // ---- 6. the fractional remainder is a fair lottery ---------------------
        const ItemId single = only_item([](ItemId id) {
            const CraftRecipe& r = craft_recipe(id);
            int nz = 0;
            for (std::size_t i = 0; i < kCraftMaterials; ++i) if (r.comp[i]) ++nz;
            return default_known(id) && nz == 1 && cat_of(id) == ItemCategory::Drink;
        });
        CHECK(single != kInvalidItem);
        if (single != kInvalidItem) {
            std::size_t ax = 0;
            for (std::size_t i = 0; i < kCraftMaterials; ++i)
                if (craft_recipe(single).comp[i]) ax = i;
            const std::uint32_t kDraws = 4000;
            std::uint32_t units = 0;
            for (std::uint32_t k = 0; k < kDraws; ++k) {
                CraftingState st{};
                Inventory inv{};
                inv.slots[0] = ItemSlot{single, 1};
                const DisassembleResult d = craft_disassemble(
                    st, inv, 0, InteractId::Workbench, k * 0x9e3779b9u + 17u);
                ++disassembliesRun;
                units += d.yield[ax];
            }
            const double expect =
                kDraws * item_def(single).value / (2.0 * kCraftAxisPrice[ax]);
            CHECK(units > 0.75 * expect && units < 1.25 * expect);
            std::fprintf(stderr,
                         "[craft] lottery: id %u axis %zu, %u units over %u rolls "
                         "(law %.1f)\n",
                         static_cast<std::uint32_t>(single), ax, units, kDraws, expect);
        }
    }

    { // ---- 7. disassembly refuses on every hang without the disassemble column
        int badRefuse = 0;
        for (std::uint16_t a = 0; a <= kInteractCount; ++a) {
            const InteractId at = a < kInteractCount ? static_cast<InteractId>(a) : kNoInteract;
            if (a < kInteractCount && interact_def(at).disassemble != 0) continue;
            CraftingState st{};
            craft_init(st);
            Inventory inv{};
            inv.slots[0] = ItemSlot{knife, 1};
            const DisassembleResult d = craft_disassemble(st, inv, 0, at, 99u);
            CHECK_LOOP(badRefuse, d.fail == CraftFail::DisassemblyStation);
            CHECK_LOOP(badRefuse, d.total == 0u);
            CHECK_LOOP(badRefuse, held(inv, knife) == 1u);     // refused, not eaten
            CHECK_LOOP(badRefuse, bank_total(st) == 0u);
        }
        CHECK(badRefuse == 0);
        // An empty slot and an out-of-range slot both say so, at a workbench, so
        // the station check cannot mask a bad index or vice versa.
        CraftingState st{};
        craft_init(st);
        Inventory inv{};
        CHECK(craft_disassemble(st, inv, 0, InteractId::Workbench, 1u).fail ==
              CraftFail::EmptySlot);
        CHECK(craft_disassemble(st, inv, -1, InteractId::Workbench, 1u).fail ==
              CraftFail::EmptySlot);
        CHECK(craft_disassemble(st, inv, kInvSlots, InteractId::Workbench, 1u)
                  .fail == CraftFail::EmptySlot);
    }

    { // ---- 8. craft -> disassemble is a LOSS, measured on one item ----------
        CraftingState st{};
        craft_init(st);
        fund_exactly(st, knife);
        Inventory inv{};
        const std::uint32_t before = bank_total(st);
        CHECK(craft_item(st, inv, knife, InteractId::Lathe).fail ==
              CraftFail::None);
        ++craftsRun;
        CHECK(bank_total(st) == 0u);
        const DisassembleResult d =
            craft_disassemble(st, inv, 0, InteractId::Workbench, 4242u);
        ++disassembliesRun;
        CHECK(d.fail == CraftFail::None);
        CHECK(bank_total(st) == d.total);
        CHECK(bank_total(st) < before);
        std::fprintf(stderr,
                     "[craft] round trip on id %u: %u units in, %u unit out\n",
                     static_cast<std::uint32_t>(knife), before, bank_total(st));
    }

    { // ---- 9. atomicity: a full bag cannot eat the materials ----------------
        CraftingState st{};
        craft_init(st);
        fund_exactly(st, knife);
        Inventory inv{};
        // Fill all 64 slots with something that will not stack with a knife, and
        // whose own stack is full, so no partial stack can absorb the output.
        ItemId filler = kInvalidItem;
        for (const ItemId id : item_rows())
            if (id != knife && item_def(id).stackMax == 1) { filler = id; break; }
        CHECK(filler != kInvalidItem);
        for (int i = 0; i < kInvSlots; ++i) inv.slots[i] = ItemSlot{filler, 1};
        CHECK(inv.first_free() < 0);

        const std::uint32_t funded = bank_total(st);
        const CraftResult res = craft_item(st, inv, knife, InteractId::Lathe);
        CHECK(res.fail == CraftFail::InventoryFull);
        CHECK(res.spent == 0u);
        CHECK(bank_total(st) == funded);     // NOT debited
        CHECK(held(inv, knife) == 0u);

        // Free one slot and the same call succeeds, which proves the refusal was
        // about room and not about anything else in the state.
        inv.slots[7] = ItemSlot{};
        const CraftResult ok = craft_item(st, inv, knife, InteractId::Lathe);
        ++craftsRun;
        CHECK(ok.fail == CraftFail::None);
        CHECK(inv.slots[7].item == knife);
        CHECK(bank_total(st) == 0u);
    }

    { // ---- 10. learning from a carried blueprint — THE WIRED PATH -----------
        int badSource = 0;
        for (std::size_t i = 0; i < kCraftSourceCount; ++i) {
            const CraftSource& s = kCraftSources[i];
            CHECK_LOOP(badSource, s.count > 0 && s.count <= kCraftSourceMaxRecipes);
            CHECK_LOOP(badSource, kCraftSourceIds[i] != nullptr && kCraftSourceIds[i][0] != '\0');
            CHECK_LOOP(badSource, kCraftSourceText[i] != nullptr && kCraftSourceText[i][0] != '\0');
            for (std::size_t k = 0; k < s.count; ++k) CHECK_LOOP(badSource, item_valid(s.recipe[k]));
            for (std::size_t k = s.count; k < kCraftSourceMaxRecipes; ++k)
                CHECK_LOOP(badSource, s.recipe[k] == kInvalidItem);      // zero-padded
            if (s.unlock != kInvalidItem) CHECK_LOOP(badSource, craft_source_for_item(s.unlock) == i);
        }
        CHECK(badSource == 0);
        const std::size_t si = consuming_source();
        CHECK(si != kCraftSourceCount);
        if (si != kCraftSourceCount) {
            const CraftSource& s = kCraftSources[si];
            CHECK(s.consume == 1);
            CraftingState st{};
            craft_init(st);
            Inventory inv{};
            inv.slots[3] = ItemSlot{s.unlock, 2};
            const std::uint32_t before = craft_known_count(st);
            const LearnResult lr = craft_learn_from_item(st, inv, s.unlock);
            CHECK(lr.learned == s.count);
            CHECK(craft_known(st, s.recipe[0]));
            CHECK(lr.source == si);
            CHECK(lr.consumed);
            CHECK(craft_known_count(st) == before + s.count);
            CHECK(held(inv, s.unlock) == 1u);          // one of two spent

            // Reading it again teaches nothing new and therefore does NOT spend the
            // second copy — the reference's rule for single-use papers, ported.
            const LearnResult again = craft_learn_from_item(st, inv, s.unlock);
            CHECK(again.learned == 0u);
            CHECK(!again.consumed);
            CHECK(held(inv, s.unlock) == 1u);
            CHECK(craft_known_count(st) == before + s.count);
            std::fprintf(stderr,
                         "[craft] source %s: taught %u recipes, consumed the paper; "
                         "re-read taught 0 and kept it\n",
                         kCraftSourceIds[si], lr.learned);

            std::uint32_t buildable = 0;
            for (std::size_t k = 0; k < s.count; ++k) {
                const ItemId id = s.recipe[k];
                CraftingState fs = st;
                fund_exactly(fs, id);
                Inventory bag{};
                if (craft_item(fs, bag, id, station_of(id)).fail ==
                    CraftFail::None) ++buildable;
                ++craftsRun;
            }
            CHECK(buildable == s.count);
        }

        // чертёж не в сумке — не учит: «Использовать» приходит со слотом, но дверь не верит вызывающему
        CraftingState st{};
        craft_init(st);
        Inventory inv{};
        const LearnResult none = craft_learn_from_item(
            st, inv, si < kCraftSourceCount ? kCraftSources[si].unlock : kInvalidItem);
        CHECK(none.learned == 0u);
        CHECK(none.source == kCraftSourceCount);
        CHECK(!none.consumed);
        CraftingState fresh{};
        craft_init(fresh);
        CHECK(craft_known_count(st) == craft_known_count(fresh));
        CHECK(craft_learn_from_source(st, kCraftSourceCount) == 0u);   // out of range
    }

    { // ---- 12. the state survives a save ------------------------------------
        CraftingState st{};
        craft_init(st);
        st.mat[0] = 1; st.mat[4] = 4321; st.mat[7] = 999999u;
        CHECK(craft_learn(st, static_cast<ItemId>(kCraftRecipeCount)));  // the LAST bit
        CHECK(craft_learn(st, item_of_row(1)));                                       // and the first
        const std::uint32_t knownBefore = craft_known_count(st);

        std::uint8_t buf[kCraftingWire + 4];
        std::memset(buf, 0xAB, sizeof buf);
        craft_write(st, buf);
        // Nothing was written past the declared wire length.
        for (std::size_t i = kCraftingWire; i < sizeof buf; ++i) CHECK(buf[i] == 0xAB);

        CraftingState back{};
        CHECK(craft_read(buf, kCraftingWire, back));
        CHECK(craft_known_count(back) == knownBefore);
        CHECK(craft_known(back, item_of_row(1)));
        CHECK(craft_known(back, static_cast<ItemId>(kCraftRecipeCount)));
        for (std::size_t i = 0; i < kCraftMaterials; ++i) CHECK(back.mat[i] == st.mat[i]);
        int badKnownWords = 0;
        for (std::size_t w = 0; w < kCraftKnownWords; ++w)
            CHECK_LOOP(badKnownWords, back.known[w] == st.known[w]);
        CHECK(badKnownWords == 0);
        // Byte-identical re-write, which is the property a checksummed save needs.
        std::uint8_t buf2[kCraftingWire];
        craft_write(back, buf2);
        CHECK(std::memcmp(buf, buf2, kCraftingWire) == 0);

        // A truncated payload is REFUSED and leaves the destination untouched —
        // [save.h]'s rule, so a short read cannot half-apply.
        CraftingState guard{};
        craft_init(guard);
        const CraftingState pristine = guard;
        CHECK(!craft_read(buf, kCraftingWire - 1, guard));
        CHECK(std::memcmp(&guard, &pristine, sizeof guard) == 0);
        CHECK(!craft_read(nullptr, kCraftingWire, guard));
        CHECK(std::memcmp(&guard, &pristine, sizeof guard) == 0);

        // мусор на проводе чистится, а не отвергается: счёт клампится, биты сверх таблицы падают
        std::uint8_t junk[kCraftingWire];
        std::memset(junk, 0xFF, sizeof junk);
        CraftingState wild{};
        CHECK(craft_read(junk, sizeof junk, wild));
        for (std::size_t i = 0; i < kCraftMaterials; ++i)
            CHECK(wild.mat[i] == kCraftMaterialMax);
        // Spare bits past kCraftRecipeCount are cleared.
        CHECK(craft_known_count(wild) == static_cast<std::uint32_t>(kCraftRecipeCount));
        int badWild = 0;
        for (const ItemId id : item_rows()) CHECK_LOOP(badWild, craft_known(wild, id));
        CHECK(badWild == 0);
        std::fprintf(stderr,
                     "[craft] save: %zu wire bytes round-trip %u known recipes and "
                     "%u banked units; all-0xFF sanitizes to %u known\n",
                     kCraftingWire, knownBefore, bank_total(st),
                     craft_known_count(wild));
    }

    { // ---- 13. the state is a byte-copy, which is what makes it save-able ----
        CraftingState a{};
        craft_init(a);
        a.mat[2] = 77;
        CHECK(craft_learn(a, knife) == false);        // already default-known
        CHECK(craft_learn(a, static_cast<ItemId>(kCraftRecipeCount)));
        CraftingState b{};
        std::memcpy(&b, &a, sizeof a);
        CHECK(std::memcmp(&a, &b, sizeof a) == 0);
        CHECK(craft_known_count(b) == craft_known_count(a));
    }

    { // ---- equip is a DECISION, and no one decides for you ([equip.h]) ------
        // Resolve fixtures by PROPERTY off the compiled table, never by id.
        ItemId knife2 = kInvalidItem, gun = kInvalidItem, vest = kInvalidItem;
        for (std::size_t i = 1; i <= kItemCount; ++i) {
            const ItemId id = static_cast<ItemId>(i);
            if (!item_valid(id)) continue;
            if (knife2 == kInvalidItem && melee_for_item(id)) knife2 = id;
            if (gun == kInvalidItem && ranged_for_item(id) && !ranged_is_thrown(id))
                gun = id;
            if (vest == kInvalidItem &&
                item_def(id).equipSlot == static_cast<std::uint8_t>(EquipSlot::Armor))
                vest = id;
        }
        CHECK(knife2 != kInvalidItem);
        CHECK(gun != kInvalidItem);
        CHECK(vest != kInvalidItem);

        Inventory bag2{};
        bag2.slots[3] = ItemSlot{knife2, 1};
        bag2.slots[5] = ItemSlot{gun, 1};
        bag2.slots[9] = ItemSlot{vest, 1};

        Equipped eq{};
        CHECK(equipped_melee(bag2, &eq) == kInvalidItem);
        CHECK(equipped_ranged(bag2, &eq) == kInvalidItem);
        CHECK(equipped_armour(bag2, &eq) == kInvalidItem);
        CHECK(equipped_melee(bag2) == knife2);

        // Record decisions; the ONE weapon cell answers to exactly one reader:
        // a decided knife is not a gun, a decided gun is not a club.
        CHECK(equip_item(bag2, eq, 3));
        CHECK(equipped_melee(bag2, &eq) == knife2);
        CHECK(equipped_ranged(bag2, &eq) == kInvalidItem);
        CHECK(equip_item(bag2, eq, 5));
        CHECK(equipped_ranged(bag2, &eq) == gun);
        CHECK(equipped_melee(bag2, &eq) == kInvalidItem);
        CHECK(equip_item(bag2, eq, 9));
        CHECK(equipped_armour(bag2, &eq) == vest);

        // A rotted index is "no decision", not garbage: empty the slot under
        // the recorded choice and the strict read returns to bare hands.
        bag2.slots[5] = ItemSlot{};
        CHECK(equipped_ranged(bag2, &eq) == kInvalidItem);
        // Un-wearable input is refused, the previous decision stands.
        CHECK(!equip_item(bag2, eq, 5));
        CHECK(!equip_item(bag2, eq, 63));
        CHECK(unequip_slot(eq, EquipSlot::Armor));
        CHECK(equipped_armour(bag2, &eq) == kInvalidItem);

        Inventory bag3{};
        bag3.slots[0] = ItemSlot{gun, 1};
        Equipped eh{};
        CHECK(equip_hand(bag3, eh, 0, false));
        CHECK(equip_hand(bag3, eh, 0, true));
        CHECK(eh.handR == 0 && eh.handL == kEquipNone);
        CHECK(equipped_hand(bag3, eh, true) == gun);
        CHECK(equipped_hand(bag3, eh, false) == kInvalidItem);
        const bool defRight =
            item_def(gun).equipSlot == static_cast<std::uint8_t>(EquipSlot::Tool);
        CHECK(equip_item(bag3, eh, 0));
        CHECK((defRight ? eh.handR : eh.handL) == 0);
        CHECK((defRight ? eh.handL : eh.handR) == kEquipNone);
    }

    { // ---- wear: the durability column IS the lifetime ([equip.h]) ----------
        ItemId eternal = kInvalidItem, oneUse = kInvalidItem,
               fracRow = kInvalidItem, bigRow = kInvalidItem;
        for (std::size_t i = 1; i <= kItemCount; ++i) {
            const ItemId id = static_cast<ItemId>(i);
            if (!item_valid(id)) continue;
            const ItemDef& d = item_def(id);
            const bool wearable =
                d.equipSlot != static_cast<std::uint8_t>(EquipSlot::None);
            // item_durability, NOT the raw column: melee rows carry their own
            // authored lifetime and the resolver is the law ([equip.h]).
            const std::uint16_t dur = item_durability(id);
            if (eternal == kInvalidItem && wearable && dur == 0)
                eternal = id;
            if (oneUse == kInvalidItem && wearable && dur == 1)
                oneUse = id;
            if (fracRow == kInvalidItem && wearable && dur > 1 &&
                dur <= 255 && 255 % dur != 0)
                fracRow = id;
            if (bigRow == kInvalidItem && wearable && dur > 255)
                bigRow = id;
        }
        CHECK(eternal != kInvalidItem);
        CHECK(oneUse != kInvalidItem);   // door_kit/block_kit, dur = 1
        CHECK(fracRow != kInvalidItem);  // chalk-class: износ не делит 255
        CHECK(bigRow != kInvalidItem);   // flashlight 300 > 255: в байт не влезал

        auto wear_out = [](ItemId id) -> int {
            // Uses until ruined; -1 = never.
            Inventory b{};
            b.slots[0] = ItemSlot{id, 1};
            Equipped e{};
            CHECK(equip_item(b, e, 0));
            const EquipSlot sl = static_cast<EquipSlot>(item_def(id).equipSlot);
            for (int u = 1; u <= 4000; ++u) {
                if (!wear_equipped(b, e, sl))
                    return -1;                       // refused: eternal row
                if (charge_of(b.slots[0]) == 0) return u;
            }
            return -2;                               // never ruined: broken math
        };
        CHECK(wear_out(eternal) == -1);
        CHECK(wear_out(oneUse) == 1);
        {   // Exact law: uses-to-ruin IS the column, no roll.
            const int fu = wear_out(fracRow);
            const int fd = static_cast<int>(item_durability(fracRow));
            CHECK(fu == fd);
            const int bu = wear_out(bigRow);
            const int bd = static_cast<int>(item_durability(bigRow));
            CHECK(bu == bd);
        }
        // Ruined stays ruined: at charge 0 wear is a refusal, not a wrap.
        {
            Inventory b{};
            b.slots[0] = ItemSlot{oneUse, 1};
            b.slots[0].charge = 0;
            Equipped e{};
            CHECK(equip_item(b, e, 0));
            const EquipSlot sl =
                static_cast<EquipSlot>(item_def(oneUse).equipSlot);
            CHECK(!wear_equipped(b, e, sl));
            CHECK(b.slots[0].charge == 0);
        }
        // The ONLY two effect formulas, endpoints pinned: mint is identity,
        // ruin is the floor (60% damage, 20% resist), midpoint is between.
        CHECK(wear_damage_scale(100, 255) == 100);
        CHECK(wear_damage_scale(100, 0) == 60);
        const std::int16_t mid = wear_damage_scale(100, 128);
        CHECK(mid > 60 && mid < 100);
        CHECK(wear_resist_scale(100, 255) == 100);
        CHECK(wear_resist_scale(100, 0) == 20);
    }

    { // ---- inventory_give: the stack law lives ONCE ([item_table.h]) --------
        // A stackable row by property (stackMax > 1), never by id.
        ItemId stk = kInvalidItem;
        for (std::size_t i = 1; i <= kItemCount; ++i) {
            const ItemId id = static_cast<ItemId>(i);
            if (item_valid(id) && item_def(id).stackMax > 4) { stk = id; break; }
        }
        CHECK(stk != kInvalidItem);
        const int cap = item_def(stk).stackMax;

        // Top-up before fresh slots, clamp at cap, remainder returned intact.
        Inventory g{};
        g.slots[2] = ItemSlot{stk, 1};
        CHECK(inventory_give(g, stk, static_cast<std::uint16_t>(cap)) == 0);
        CHECK(static_cast<int>(g.slots[2].count) == cap);  // topped up first
        CHECK(g.slots[0].item == stk && g.slots[0].count == 1);  // overflow -> fresh

        // Law 1: different wear is a different stack — a ruined batch must NOT
        // merge into the mint stack, and vice versa.
        Inventory h{};
        h.slots[0] = ItemSlot{stk, 1};            // mint (charge new)
        CHECK(inventory_give(h, stk, 1, 7) == 0); // battered batch
        CHECK(h.slots[0].count == 1);             // mint stack untouched
        CHECK(h.slots[1].item == stk && h.slots[1].charge == 7);

        // Law 2: a freed slot's stale wear byte must not infect a fresh give.
        // Emptiers zero item and count only — that is the trap this pins.
        Inventory j{};
        j.slots[0] = ItemSlot{stk, 3};
        j.slots[0].charge = 9;                    // battered stack...
        j.slots[0].item = kInvalidItem;           // ...sold/spilled: slot freed
        j.slots[0].count = 0;                     //    the stale 9 stays behind
        CHECK(inventory_give(j, stk, 1) == 0);
        CHECK(j.slots[0].charge == charge_of(stk, kChargeNew)); // fresh give is MINT

        // A full grid returns the whole remainder; nothing is deleted.
        Inventory full{};
        for (int i = 0; i < kInvSlots; ++i)
            full.slots[i] = ItemSlot{stk, static_cast<std::uint8_t>(cap)};
        CHECK(inventory_give(full, stk, 5) == 5);
    }

    { // ---- repair: the restored share of the item's own cost, axis by axis --
        ItemId rw = kInvalidItem;
        for (const ItemId id : item_rows()) {
            if (!item_valid(id)) continue;
            if (item_durability(id) == 0) continue;
            if (item_def(id).equipSlot ==
                static_cast<std::uint8_t>(EquipSlot::None)) continue;
            if (craft_recipe(id).station == kNoInteract) continue;
            rw = id;
            break;
        }
        CHECK(rw != kInvalidItem);
        const CraftRecipe& rr = craft_recipe(rw);
        const InteractId stn = rr.station;

        std::uint32_t full[kCraftMaterials];
        craft_cost(rw, full);

        Inventory ri{};
        ri.slots[0] = ItemSlot{rw, 1};
        ri.slots[0].charge = 0;   // ruined

        // Fund EXACTLY the full cost of ruin and repair: success is proven by the
        // bank being EMPTY after — the pricing is exact, not approximate.
        CraftingState rb{};
        for (std::size_t i = 0; i < kCraftMaterials; ++i)
            rb.mat[i] = full[i];
        const RepairResult ok1 = craft_repair_item(rb, ri, 0, stn);
        CHECK(ok1.ok);
        CHECK(ri.slots[0].charge == item_charge_max(rw));
        CHECK(bank_total(rb) == 0);

        // One short axis = whole refusal, bank untouched, charge untouched.
        ri.slots[0].charge = 0;
        std::size_t fatAxis = 0;
        for (std::size_t i = 0; i < kCraftMaterials; ++i)
            if (full[i] > full[fatAxis]) fatAxis = i;
        CHECK(full[fatAxis] > 0);   // or the underfund below funds fully
        for (std::size_t i = 0; i < kCraftMaterials; ++i)
            rb.mat[i] = full[i];
        rb.mat[fatAxis] -= 1;
        const std::uint32_t before = bank_total(rb);
        const RepairResult no1 = craft_repair_item(rb, ri, 0, stn);
        CHECK(!no1.ok);
        CHECK(no1.fail == CraftFail::InsufficientMaterials);
        CHECK(ri.slots[0].charge == 0);
        CHECK(bank_total(rb) == before);   // no partial spend, ever

        // Wrong bench refuses BEFORE money is looked at; bare hands is not a
        // station for a stationed recipe (craft_station_ok's asymmetry).
        const RepairResult no2 = craft_repair_item(rb, ri, 0, kNoInteract);
        CHECK(!no2.ok);
        CHECK(no2.fail == CraftFail::StationMismatch);

        // Mint is a free success (a repair-all button must not trip on it);
        // an eternal row is NotRepairable, not silently "fixed".
        ri.slots[0].charge = item_charge_max(rw);
        CHECK(craft_repair_item(rb, ri, 0, stn).ok);
        ItemId eternal2 = kInvalidItem;
        for (const ItemId id : item_rows())
            if (item_valid(id) && item_durability(id) == 0) { eternal2 = id; break; }
        CHECK(eternal2 != kInvalidItem);
        ri.slots[1] = ItemSlot{eternal2, 1};
        ri.slots[1].charge = 100;   // корозия на вечном — число есть, износа нет
        const RepairResult no3 = craft_repair_item(rb, ri, 1, stn);
        CHECK(!no3.ok);
        CHECK(no3.fail == CraftFail::NotRepairable);
    }

    {
        Registry qreg;
        NpcPool qpool;
        qpool.init();
        EventBus qbus;
        qbus.init();
        const NpcId playerNpc = qpool.spawn();
        const NpcId workerNpc = qpool.spawn();
        const Entity playerEnt = qreg.create();
        qreg.emplace<CameraTag>(playerEnt);
        const Entity workerEnt = qreg.create();
        auto poolInv = [](void* u, std::uint32_t id) -> Inventory* {
            NpcPool* p = static_cast<NpcPool*>(u);
            return p != nullptr && p->alive(id) ? &p->inventory(id) : nullptr;
        };

        CraftingState stP{}, stN{};
        craft_init(stP);
        craft_init(stN);
        std::uint32_t kcost[kCraftMaterials]{};
        craft_cost(knife, kcost);
        for (std::size_t i = 0; i < kCraftMaterials; ++i) {
            stP.mat[i] = kcost[i] * 2u;
            stN.mat[i] = kcost[i] * 2u;
        }
        CraftRequestQueue qP{}, qN{};
        CraftRequest reqP{};
        reqP.kind = CraftReqKind::Craft;
        reqP.count = 2;
        reqP.item = knife;
        reqP.station = InteractId::Lathe;
        reqP.actorId = playerNpc;
        reqP.actor = playerEnt;
        CraftRequest reqN = reqP;
        reqN.actorId = workerNpc;
        reqN.actor = workerEnt;
        CHECK(craft_request_push(qP, reqP));
        CHECK(craft_request_push(qN, reqN));
        CraftOutcome outP{}, outN{};
        (void)craft_queue_step(qP, stP, poolInv, &qpool, &qbus, 100u, &outP, 1);
        (void)craft_queue_step(qN, stN, poolInv, &qpool, &qbus, 100u, &outN, 1);
        CHECK(outP.ok == 1u && outP.doneCount == 2u && outP.fail == CraftFail::None);
        CHECK(outN.ok == 1u && outN.doneCount == 2u && outN.fail == CraftFail::None);
        CHECK(held(qpool.inventory(playerNpc), knife) == 2u);
        CHECK(held(qpool.inventory(workerNpc), knife) == 2u);
        CHECK(std::memcmp(&stP, &stN, sizeof(CraftingState)) == 0);
        CHECK(std::memcmp(&qpool.inventory(playerNpc), &qpool.inventory(workerNpc), sizeof(Inventory)) == 0);
        CHECK(qbus.cycle_count(EventType::Deed) == 2u);
        CHECK(deed_verb(qbus.events()[0].c) == kVerbCraft && deed_verb(qbus.events()[1].c) == kVerbCraft);

        qbus.clear();
        const CraftingState stN0 = stN;
        const Inventory invN0 = qpool.inventory(workerNpc);
        (void)craft_request_push(qN, reqN);
        CraftOutcome outFail{};
        (void)craft_queue_step(qN, stN, poolInv, &qpool, &qbus, 101u, &outFail, 1);
        CHECK(outFail.ok == 0u && outFail.fail == CraftFail::InsufficientMaterials);
        CHECK(std::memcmp(&stN, &stN0, sizeof(CraftingState)) == 0);
        CHECK(std::memcmp(&qpool.inventory(workerNpc), &invN0, sizeof(Inventory)) == 0);
        CHECK(qbus.size() == 0u);

        qpool.inventory(workerNpc).clear();
        qpool.inventory(workerNpc).slots[2] = ItemSlot{knife, 1};
        CraftRequest disReq{};
        disReq.kind = CraftReqKind::Disassemble;
        disReq.slot = 2;
        disReq.count = 1;
        disReq.station = InteractId::Workbench;
        disReq.actorId = workerNpc;
        disReq.actor = workerEnt;
        disReq.equippedMask = 1ull << 2;
        (void)craft_request_push(qN, disReq);
        CraftOutcome outEq{};
        (void)craft_queue_step(qN, stN, poolInv, &qpool, &qbus, 102u, &outEq, 1);
        CHECK(outEq.ok == 0u && outEq.fail == CraftFail::NoComposition);
        CHECK(held(qpool.inventory(workerNpc), knife) == 1u);
        CHECK(qbus.size() == 0u);

        disReq.equippedMask = 0;
        (void)craft_request_push(qN, disReq);
        CraftOutcome outDis{};
        (void)craft_queue_step(qN, stN, poolInv, &qpool, &qbus, 103u, &outDis, 1);
        CHECK(outDis.ok == 1u && outDis.doneCount == 1u);
        CHECK(held(qpool.inventory(workerNpc), knife) == 0u);
        CHECK(qbus.cycle_count(EventType::Deed) == 1u);

        const ItemId hJournal = item_by_string("hermodoor_journal");
        CHECK(hJournal != kInvalidItem);
        qpool.inventory(workerNpc).slots[4] = ItemSlot{hJournal, 1};
        CraftRequest learnReq{};
        learnReq.kind = CraftReqKind::Learn;
        learnReq.slot = 4;
        learnReq.actorId = workerNpc;
        learnReq.actor = workerEnt;
        (void)craft_request_push(qN, learnReq);
        CraftOutcome outLearn{};
        (void)craft_queue_step(qN, stN, poolInv, &qpool, &qbus, 104u, &outLearn, 1);
        CHECK(outLearn.ok == 1u && outLearn.learned >= 4u && outLearn.consumed == 0u);
        CHECK(craft_known(stN, item_by_string("hermo_gasket")));

        const ItemId crow = item_by_string("crowbar");
        qpool.inventory(workerNpc).slots[5] = ItemSlot{crow, 1, 0};
        fund_exactly(stN, crow);
        CraftRequest repReq{};
        repReq.kind = CraftReqKind::Repair;
        repReq.slot = 5;
        repReq.station = craft_recipe(crow).station;
        repReq.actorId = workerNpc;
        repReq.actor = workerEnt;
        (void)craft_request_push(qN, repReq);
        CraftOutcome outRep{};
        (void)craft_queue_step(qN, stN, poolInv, &qpool, &qbus, 105u, &outRep, 1);
        CHECK(outRep.ok == 1u && outRep.chargeBefore == 0u && outRep.chargeMax > 0u);
        CHECK(qpool.inventory(workerNpc).slots[5].charge == outRep.chargeMax);

        CraftRequestQueue qFull{};
        int pushOk = 0;
        for (std::size_t i = 0; i < kCraftQueueCap + 1; ++i)
            if (craft_request_push(qFull, reqN)) ++pushOk;
        CHECK(pushOk == static_cast<int>(kCraftQueueCap));
        CHECK(qFull.dropped == 1u);
        CHECK(!craft_request_push(qFull, CraftRequest{}));
    }

    // Work counts, printed. Counts and not seconds: the same run does the same
    // amount of work on every host, which a stopwatch cannot promise.
    CHECK(disassembliesRun > static_cast<std::uint32_t>(kCraftRecipeCount));
    CHECK(craftsRun >= 8u);
    std::fprintf(stderr,
                 "[craft] work: %u craft_check calls, %u craft_item calls, %u "
                 "craft_disassemble calls over %zu recipes and %zu sources\n",
                 checksRun, craftsRun, disassembliesRun, kCraftRecipeCount,
                 kCraftSourceCount);
}
