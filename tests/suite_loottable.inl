// Трофей моба — ОДНА выдача по стоимости (CANON S34 п.7, Л2 2026-12-02), и доказательство,
// что её ДОСТИГАЕТ живой путь: блок 1 гоняет настоящий `loot_dead_mobs` (окно между уроном и
// finalize_deaths), а не функцию в изоляции. Рукописная таблица редкого дропа по видам и её
// тесты снесены вместе с ней; закон выдачи (бюджет, ствол с патронами, профиль по имени)
// судится здесь на теле моба так же, как suite_shooter судит его на кармане жителя.
//
// Ниже — масса предметов и закон ноши: к луту они попали исторически (одна сводка «что
// тело несёт»), их предмет жив, и они остаются.
//
// This is a .inl and not a .cpp for the reason suite_packs.inl states: game_test.cpp owns
// the CHECK macro, so the include has to land after it, and the suite carries its own
// includes of the systems under test to keep that diff two lines.

#include <cstdio>

#include "game/combat.h"      // Dead — the window loot_dead_mobs walks
#include "game/container.h"   // Container — canonical staged corpse loot (C)
#include "game/item_table.h"
#include "game/loot.h"        // loot_dead_mobs, mob_trophy
#include "game/loot_profile_table.h"
#include "game/mob_spawn.h"   // MobRef
#include "game/mob_table.h"
#include "game/ranged_table.h"


namespace loottable_detail {

// A corpse in the window `loot_dead_mobs` walks: Dead + MobRef + Transform, not yet
// finalized. Built directly rather than through apply_damage because the loot path reads
// none of the combat state — and a test that has to kill something to look at its pockets
// is a test that fails for combat's reasons.
Entity corpse(Registry& reg, std::uint8_t kind, LayerId layer, const vec3& at) {
    Entity e = reg.create();
    Transform tr;
    tr.pos = at;
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<MobRef>(e, MobRef{kind, 1, 0, 10});
    reg.emplace<Dead>(e, Dead{});
    return e;
}

} // namespace loottable_detail

static void test_loottable_all() {
    using namespace loottable_detail;

    { // ---- 0. каждая строка моба называет живой профиль (ссылка по имени) -----
        for (std::size_t k = 0; k < kMobKindCount; ++k)
            CHECK(kMobTable[k].lootProfile < kLootProfileCount);
    }

    { // ---- 1. ЖИВОЙ ПУТЬ: каждый мёртвый моб получает контейнер, на полу пусто ----
        Registry reg;
        const LayerId layer = 0;
        const int floorZ = -26;   // глубокая полоса — стволы в каталоге по карману
        const std::uint8_t boss = static_cast<std::uint8_t>(MobKind::Mancobus);
        CHECK(kMobTable[boss].tier == static_cast<std::uint8_t>(MobTier::Boss));
        const std::uint32_t kCorpses = 600u;
        for (std::uint32_t i = 0; i < kCorpses; ++i)
            corpse(reg, boss, layer,
                   vec3{static_cast<float>(i % 100u) * 2.0f,
                        static_cast<float>(i / 100u) * 2.0f, 4.0f});

        const std::uint32_t staged = loot_dead_mobs(reg, layer, floorZ, 0xB0071EEDu);
        CHECK(staged > 0);
        {
            std::uint32_t onFloor = 0;
            for (auto e : reg.view<const Pickup>()) { (void)e; ++onFloor; }
            CHECK(onFloor == 0);   // CORP1: трофей в теле, не золотые кубы на полу
        }

        // ЗАКОН БЮДЖЕТА: богатство тела — record_wealth на [0, 2·среднее профиля];
        // выдача не тратит больше бюджета, значит стоимость трупа <= 2·среднее.
        const LootProfile& prof = kLootProfiles[kMobTable[boss].lootProfile];
        const std::int64_t mean = loot_query_of(prof, floorZ).budget;
        std::uint32_t bodies = 0, total = 0, empty = 0, overBudget = 0, guns = 0,
                      gunsLoaded = 0;
        double value = 0.0;
        for (auto e : reg.view<const Container>()) {
            const Container& p = reg.get<const Container>(e);
            ++bodies;
            std::int64_t v = 0;
            std::uint8_t filled = 0;
            ItemId gun = kInvalidItem;
            for (int i = 0; i < kInvSlots; ++i) {
                const ItemSlot& s = p.inv.slots[i];
                if (!item_valid(s.item) || s.count == 0) continue;
                ++filled;
                ++total;
                v += static_cast<std::int64_t>(item_def(s.item).value) * s.count;
                if (ranged_for_item(s.item) != nullptr && !ranged_is_thrown(s.item))
                    gun = s.item;
            }
            if (filled == 0) ++empty;
            if (v > 2 * mean) ++overBudget;
            if (gun != kInvalidItem) {
                ++guns;
                // СТВОЛ ТЯНЕТ СВОИ ПАТРОНЫ (закон выдачи): калибр — его строки.
                const ItemId ammo = ranged_for_item(gun)->ammo;
                for (int i = 0; i < kInvSlots; ++i)
                    if (p.inv.slots[i].item == ammo && p.inv.slots[i].count > 0) {
                        ++gunsLoaded;
                        break;
                    }
            }
            value += static_cast<double>(v);
        }
        CHECK(bodies == kCorpses);   // каждый Dead+MobRef получил контейнер
        CHECK(total == staged);
        CHECK(overBudget == 0);
        CHECK(gunsLoaded == guns);   // ни одного ствола-палки
        // Босс не пустеет (items_min профиля), если бюджет позволяет хоть что-то.
        CHECK(empty * 20u < kCorpses);
        std::fprintf(stderr,
                     "[лут] трофей босса этаж %d: трупов %u, клеток %u, ₽/труп %.1f "
                     "(среднее бюджета %lld), пусто %u, стволов %u (с патронами %u)\n",
                     floorZ, bodies, staged, value / static_cast<double>(bodies),
                     static_cast<long long>(mean), empty, guns, gunsLoaded);
    }

    // --- EVERY ITEM HAS A MASS, and the rule table is not lying ---------------
    // `massG` is resolved from data/item_mass.csv by rule, so the risk is not a
    // missing value — the generator refuses those — but a rule that answers
    // ABSURDLY for a family nobody re-read. So this asserts the SHAPE of the
    // result: physical things weigh something, only the psi techniques weigh
    // nothing, and the spread is a real spread rather than one default wearing
    // 442 hats.
    {
        std::uint32_t weightless = 0, heaviest = 0, lightest = 0xFFFFFFFFu;
        ItemId heaviestId = kInvalidItem, lightestId = kInvalidItem;
        std::uint32_t distinct[16] = {};
        for (ItemId id = 1; id <= static_cast<ItemId>(kItemCount); ++id) {
            const std::uint32_t g = item_def(id).massG;
            if (g == 0) {
                ++weightless;
                continue;
            }
            if (g > heaviest) { heaviest = g; heaviestId = id; }
            if (g < lightest) { lightest = g; lightestId = id; }
            // Decade histogram: 1..9 g, 10..99 g, 100..999 g, ...
            std::uint32_t d = 0, v = g;
            while (v >= 10 && d < 15) { v /= 10; ++d; }
            ++distinct[d];
        }
        std::printf("[items] mass: %u weightless, lightest %u g, heaviest %u g (%s)\n",
                    weightless, lightest, heaviest,
                    heaviestId != kInvalidItem ? item_name(heaviestId) : "-");

        // The 20 psi techniques are the ONLY weightless rows. A weightless rifle
        // would mean a rule stopped matching and the category default took over.
        CHECK(weightless == 20u);
        // A gram is the finest the unit can express and 26 kg the heaviest thing a
        // person carries here; both must be REACHED, or the range is decorative.
        CHECK(lightest <= 10u);
        CHECK(heaviest > 20000u);
        // Spread across at least four decades — 6 g nails, 45 g shells, 400 g food,
        // 4 kg rifles, 26 kg flamers. One default applied 442 times would collapse
        // this to one bucket, which is the failure mode a rule table invites.
        int decades = 0;
        for (std::uint32_t n : distinct)
            if (n > 0) ++decades;
        CHECK(decades >= 4);

        // The READER, on a real load-out. Picked by SCAN rather than by string id,
        // because the item table has no id->ItemId lookup and inventing one for a
        // test would be a worse trade than losing the readable name.
        CHECK(item_valid(heaviestId) && item_valid(lightestId));
        Inventory inv{};
        inv.slots[0] = ItemSlot{heaviestId, 1};
        inv.slots[1] = ItemSlot{lightestId, 60};
        const std::uint32_t carried = inventory_mass_g(inv);
        // STACK COUNT MULTIPLIES — this is what a per-item weight is FOR, and
        // dropping the multiply is what would make sixty rounds weigh one round.
        CHECK(carried == item_def(heaviestId).massG +
                             60u * item_def(lightestId).massG);
        CHECK(carried > item_def(heaviestId).massG); // the 60 actually counted
        // THE BUDGET IS THE BODY'S: 64 kg + 4 kg per Strength ([rpg.h]). Both are
        // powers of two in kilogrammes, so a capacity is always even — asserted,
        // because that is the property the owner asked for and a stray odd
        // constant would break it silently.
        RpgStats weak{};   // Str 0
        RpgStats strong{};
        strong.attr[static_cast<std::size_t>(Attr::Str)] = 8;
        CHECK(carry_capacity_g(weak) == 64000u);
        CHECK(carry_capacity_g(strong) == 64000u + 8u * 4000u); // 96 kg
        CHECK(carry_capacity_g(weak) % 2000u == 0u);
        CHECK(carry_capacity_g(strong) % 2000u == 0u);
        CHECK(carry_capacity_g(strong) > carry_capacity_g(weak));
        std::printf("[items] %s + 60 x %s = %.2f kg | budget %.0f kg at STR 0, "
                    "%.0f kg at STR 8\n",
                    item_name(heaviestId), item_name(lightestId),
                    static_cast<double>(carried) / 1000.0,
                    static_cast<double>(carry_capacity_g(weak)) / 1000.0,
                    static_cast<double>(carry_capacity_g(strong)) / 1000.0);
        CHECK(carried > 0u && carried < carry_capacity_g(weak));
        // An empty grid weighs nothing, and a zero-count slot is not a phantom kilo.
        Inventory none{};
        CHECK(inventory_mass_g(none) == 0u);
        none.slots[3] = ItemSlot{heaviestId, 0};
        CHECK(inventory_mass_g(none) == 0u);
    }

    // --- ENCUMBRANCE: what the weight COSTS ------------------------------------
    // The pure half first ([encumbrance.h] encumbrance_of), because every property
    // that matters is a property of the curve and needs no registry to state.
    {
        const std::uint32_t cap = 64000;

        // NO CLIFF AT THE THRESHOLD. Exactly at capacity the pace is untouched, and
        // a gram over must not teleport it downward — a step you can feel at the
        // edge is what makes an encumbrance rule read as arbitrary.
        const EncumbranceEffect atLimit = encumbrance_of(cap, cap);
        const EncumbranceEffect justOver = encumbrance_of(cap + 1, cap);
        CHECK(atLimit.speedScale == 1.0f);
        CHECK(!atLimit.overloaded);
        CHECK(justOver.overloaded);
        CHECK(justOver.speedScale < 1.0f);
        CHECK(1.0f - justOver.speedScale < 0.001f); // continuous across the edge

        // THE FREE BAND IS REALLY FREE: under capacity nothing is charged but the
        // noise, which is not a penalty — it is what carrying things sounds like.
        const EncumbranceEffect half = encumbrance_of(cap / 2, cap);
        CHECK(half.speedScale == 1.0f);
        CHECK(half.extraSleepPerSec == 0.0f);
        CHECK(half.noiseMult > 1.0f && half.noiseMult < 1.0f + kNoiseLoadGain);
        CHECK(encumbrance_of(0, cap).noiseMult == 1.0f); // empty is silent-as-before

        // Double the budget is half the pace, and the fatigue is exactly the
        // authored rate — both are the numbers [encumbrance.h] states in prose.
        const EncumbranceEffect twice = encumbrance_of(cap * 2, cap);
        CHECK(std::fabs(twice.speedScale - 0.5f) < 1e-5f);
        CHECK(std::fabs(twice.extraSleepPerSec - kOverloadSleepDrainPerSec) < 1e-5f);

        // FLOORED, never frozen: an absurd load slows you to the floor and no
        // further, because a scale approaching zero is a soft lock and not a cost.
        CHECK(encumbrance_of(cap * 1000, cap).speedScale == kEncumbranceMinScale);
        // A body with no character sheet has no budget, and must not be crushed by
        // a division rather than left alone.
        CHECK(encumbrance_of(50000, 0).speedScale == 1.0f);
        CHECK(!encumbrance_of(50000, 0).overloaded);

        // STRENGTH IS THE THRESHOLD. The same load that overloads a weak body is
        // inside a strong one's band — which is the point of spending the points.
        RpgStats str8{};
        str8.attr[static_cast<std::size_t>(Attr::Str)] = 8;
        const std::uint32_t load = 80000; // 80 kg
        CHECK(encumbrance_of(load, carry_capacity_g(RpgStats{})).overloaded);
        CHECK(!encumbrance_of(load, carry_capacity_g(str8)).overloaded);
    }

    // The DRIVER half: the load must actually reach the `Mass` component, because
    // that is the whole "no new mechanic" claim — fall damage and knockback read
    // Mass and nothing else.
    {
        NpcPool pool;
        pool.init();
        Registry reg;
        seed_floor_population(pool, /*floor=*/0, /*n=*/4, /*seed=*/3u);
        const NpcId id = 0;
        Entity e = embody(reg, pool, id, 0);
        CHECK(e != entt::null);
        // The seeder fills POCKETS now ([population.cpp] seed_pocket) — empty
        // the bag first, or "bare + exactly two rifles" meets somebody's lunch.
        pool.inventory(id).clear();
        const float bare = reg.get<Mass>(e).kg;
        CHECK(bare > 10.0f); // stature alone, m = 22*h^2

        // Load 40 kg of the heaviest thing in the catalogue.
        std::uint32_t heaviest = 0;
        ItemId hid = kInvalidItem;
        for (ItemId i = 1; i <= static_cast<ItemId>(kItemCount); ++i)
            if (item_def(i).massG > heaviest) { heaviest = item_def(i).massG; hid = i; }
        pool.inventory(id).slots[0] = ItemSlot{hid, 2};
        const EncumbranceTick t = encumbrance_step(reg, pool, 0, kSimDt, 0);
        CHECK(t.visited >= 1u);
        const float loaded = reg.get<Mass>(e).kg;
        std::printf("[items] mass: bare %.1f kg -> carrying 2 x %s = %.1f kg\n",
                    static_cast<double>(bare), item_name(hid),
                    static_cast<double>(loaded));
        // The two rifles are IN the mass, to the gram.
        CHECK(std::fabs(loaded - (bare + 2.0f * heaviest * 0.001f)) < 0.01f);
        // And dropping them takes it back off: the sweep recomputes, it does not
        // accumulate — a system that only ever added would make a looter immortal
        // in reverse, growing heavier every visit.
        pool.inventory(id).slots[0] = ItemSlot{};
        encumbrance_step(reg, pool, 0, kSimDt, 0);
        CHECK(std::fabs(reg.get<Mass>(e).kg - bare) < 0.01f);
    }
}
