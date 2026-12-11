#include <cstdint>

#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/action.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/faction_relations.h"
#include "game/look.h"
#include "game/loot.h"
#include "game/loot_roll.h"
#include "game/npc_pool.h"
#include "game/ranged_table.h"

namespace shooter_test {

using namespace giga;
using namespace giga::game;

// Первый ствол таблицы с одной пулей и обычным магазином (как у АК).
ItemId pick_rifle(const RangedDef*& def) {
    for (const ItemId i : item_rows()) {
        const RangedDef* d = ranged_for_item(i);
        if (d != nullptr && !ranged_is_thrown(i) && d->pellets == 1 &&
            d->magazine >= 8 && item_valid(d->ammo)) {
            def = d;
            return i;
        }
    }
    def = nullptr;
    return kInvalidItem;
}

// Житель без камеры со стволом в руке ЛКМ, смотрящий по +x.
Entity armed_resident(Registry& reg, NpcPool& pool, ItemId gun,
                      const RangedDef& def, std::uint16_t ammo) {
    const NpcId id = pool.spawn();
    pool.hp(id) = 100;
    pool.max_hp(id) = 100;
    pool.height_mm(id) = 1750;
    Inventory& inv = pool.inventory(id);
    inv.slots[0] = ItemSlot{gun, 1};
    if (ammo > 0) inv.slots[1] = ItemSlot{def.ammo, ammo};
    const Entity e = reg.create();
    reg.emplace<Transform>(e, Transform{vec3{40.0f, 40.0f, 40.0f}, 0u});
    reg.emplace<Velocity>(e);
    reg.emplace<AABB>(e, AABB{vec3{kBodyHalfWidth, kBodyHalfWidth, body_half_height(1750)}});
    reg.emplace<NpcRef>(e, NpcRef{id, pool.generation(id)});
    Equipped eq;
    CHECK(equip_hand(inv, eq, 0u, /*right=*/false));
    reg.emplace<Equipped>(e, eq);
    reg.emplace<Look>(e, Look{vec3{1.0f, 0.0f, 0.0f}});
    return e;
}

std::uint16_t bag_ammo_of(const Inventory& inv, ItemId ammo) {
    std::uint16_t n = 0;
    for (const ItemSlot& sl : inv.slots)
        if (sl.item == ammo) n = static_cast<std::uint16_t>(n + sl.count);
    return n;
}

std::uint16_t bag_ammo(const NpcPool& pool, NpcId id, ItemId ammo) {
    std::uint16_t n = 0;
    for (const ItemSlot& sl : pool.inventory(id).slots)
        if (sl.item == ammo) n = static_cast<std::uint16_t>(n + sl.count);
    return n;
}

std::uint16_t gun_mag(const NpcPool& pool, NpcId id, ItemId gun) {
    for (const ItemSlot& sl : pool.inventory(id).slots)
        if (sl.item == gun) return charge_of(sl);
    return 0;
}

void resident_fires_through_the_one_door() {
    const RangedDef* def = nullptr;
    const ItemId gun = pick_rifle(def);
    CHECK(def != nullptr);
    if (def == nullptr) return;
    Registry reg;
    NpcPool pool;
    pool.init();
    const Entity e = armed_resident(reg, pool, gun, *def, 2 * def->magazine);
    const NpcId id = reg.get<NpcRef>(e).id;
    CHECK(decider_of(reg, e) == Decider::Resident);

    // Тик 1, спуска нет: пустой магазин встаёт на перезарядку сам; патроны лягут
    // в ствол контактом в конце окна — до него они в сумке, а выстрела нет.
    CHECK(ranged_step(reg, pool, 0u, kSimDt, 1u) == 0u);
    CHECK(gun_mag(pool, id, gun) == 0u);
    CHECK(bag_ammo(pool, id, def->ammo) == 2 * def->magazine);
    CHECK(acting_what(reg.get<Acting>(e), ActSlot::HandL, 1u) == kActReload);

    // Окно перезарядки кончилось. Команда ПРОШЛОГО тика не стреляет.
    const std::uint64_t ready = 1u + ms_to_ticks(def->reloadMs);
    hand_trigger(reg, e, ready - 1u, 1u);
    CHECK(ranged_step(reg, pool, 0u, kSimDt, ready) == 0u);
    CHECK(reg.view<const Projectile>().empty());
    // Команда ЭТОГО тика — выстрел: одна пуля, от тела, из ГЛАЗА — рост по
    // оси «вверх» (NegZ — +z), ствол — взгляд.
    hand_trigger(reg, e, ready, 1u);
    CHECK(ranged_step(reg, pool, 0u, kSimDt, ready) == 1u);
    CHECK(gun_mag(pool, id, gun) == def->magazine - 1);
    std::uint32_t bullets = 0;
    const float eyeZ = 40.0f + body_eye_height(1750);
    for (auto p : reg.view<const Projectile, const Transform>()) {
        CHECK(reg.get<const Projectile>(p).source == e);
        const Transform& pt = reg.get<const Transform>(p);
        CHECK(pt.pos.x > 40.0f);                        // ушла по взгляду +x
        CHECK(pt.pos.z > eyeZ - 0.5f && pt.pos.z < eyeZ + 0.5f);
        ++bullets;
    }
    CHECK(bullets == def->pellets);
}

void empty_bag_never_fires() {
    const RangedDef* def = nullptr;
    const ItemId gun = pick_rifle(def);
    if (def == nullptr) return;
    Registry reg;
    NpcPool pool;
    pool.init();
    const Entity e = armed_resident(reg, pool, gun, *def, 0);
    std::uint32_t fired = 0;
    for (std::uint64_t t = 1; t < 400u; ++t) {
        hand_trigger(reg, e, t, 1u);
        fired += ranged_step(reg, pool, 0u, kSimDt, t);
    }
    CHECK(fired == 0u);
    CHECK(reg.view<const Projectile>().empty());
}

std::int32_t bag_value(const Inventory& inv) {
    std::int32_t v = 0;
    for (const ItemSlot& sl : inv.slots)
        if (item_valid(sl.item) && sl.count > 0 && item_def(sl.item).parPct == 0)
            v += item_def(sl.item).value * sl.count;
    return v;
}

LootQuery armed_query(std::int32_t budget) {
    LootQuery q;
    q.budget = budget;
    q.floor = 5;
    q.itemsMax = 3;
    q.magsPerGun = 2;
    for (auto& c : q.catPct) c = 100;
    q.catPct[static_cast<std::size_t>(ItemCategory::Weapon)] = 400;
    q.wearPct = 0;
    return q;
}

void loot_law_spends_honestly() {
    const LootQuery q = armed_query(1350);
    std::uint32_t guns = 0, overBudget = 0, mismatch = 0, gunWithoutAmmo = 0,
                  wrongAmmo = 0, wearable = 0;
    for (std::uint32_t seed = 1; seed <= 2000u; ++seed) {
        Inventory inv{};
        const LootOut out = loot_roll(q, seed, inv);
        if (out.spent > q.budget) ++overBudget;
        if (bag_value(inv) != out.spent) ++mismatch;
        for (const ItemSlot& sl : inv.slots) {
            if (!item_valid(sl.item) || sl.count == 0) continue;
            const ItemDef& d = item_def(sl.item);
            if (static_cast<EquipSlot>(d.equipSlot) != EquipSlot::None &&
                static_cast<ItemCategory>(d.category) != ItemCategory::Weapon)
                ++wearable;
        }
        if (out.gun == kInvalidItem) continue;
        ++guns;
        const RangedDef* rd = ranged_for_item(out.gun);
        if (out.ammo == 0) { ++gunWithoutAmmo; continue; }
        if (bag_ammo_of(inv, rd->ammo) < out.ammo) ++wrongAmmo;
    }
    CHECK(overBudget == 0u);      // бюджет — потолок суммы
    CHECK(mismatch == 0u);        // потрачено = стоимость сумки, копейка в копейку
    CHECK(wearable == 0u);        // вес носимого 0 — носимого нет
    CHECK(guns > 0u);             // стволы в бюджет влезают и выпадают
    CHECK(gunWithoutAmmo == 0u);  // ствол тянет свои патроны
    CHECK(wrongAmmo == 0u);       // и именно свои, а не самые дешёвые
}

void loot_law_zero_means_never() {
    LootQuery q = armed_query(1350);
    q.catPct[static_cast<std::size_t>(ItemCategory::Weapon)] = 0;
    std::uint32_t weapons = 0, tooDear = 0;
    for (std::uint32_t seed = 1; seed <= 2000u; ++seed) {
        Inventory inv{};
        (void)loot_roll(q, seed, inv);
        for (const ItemSlot& sl : inv.slots)
            if (item_valid(sl.item) && sl.count > 0 &&
                static_cast<ItemCategory>(item_def(sl.item).category) ==
                    ItemCategory::Weapon)
                ++weapons;
    }
    CHECK(weapons == 0u);
    // Порог, а не предпочтение: при бюджете 100 ₽ дороже ста не выпадает
    // НИЧЕГО (урок v1 — взвешенный выбор сам порогом не является).
    q.budget = 100;
    for (std::uint32_t seed = 1; seed <= 2000u; ++seed) {
        Inventory inv{};
        (void)loot_roll(q, seed, inv);
        for (const ItemSlot& sl : inv.slots)
            if (item_valid(sl.item) && sl.count > 0 && item_def(sl.item).value > 100)
                ++tooDear;
    }
    CHECK(tooDear == 0u);
    q.itemsMax = 0;
    Inventory empty{};
    CHECK(loot_roll(q, 7u, empty).items == 0u && bag_value(empty) == 0);
}

void loot_law_is_deterministic() {
    const LootQuery q = armed_query(1350);
    for (std::uint32_t seed = 1; seed <= 64u; ++seed) {
        Inventory a{}, b{};
        (void)loot_roll(q, seed, a);
        (void)loot_roll(q, seed, b);
        bool same = true;
        for (std::size_t i = 0; i < sizeof(a.slots) / sizeof(a.slots[0]); ++i)
            same = same && a.slots[i].item == b.slots[i].item &&
                   a.slots[i].count == b.slots[i].count;
        CHECK(same);
    }
}

void loadout_module_overrides_faction() {
    const LootProfile table[] = {
        {"a", Faction::Wild, "", 300, 0, 3, 2, {}, 0, 0, kInvalidItem, 0},
        {"b", Faction::Wild, "Blame", 900, 0, 4, 3, {}, 0, 0, kInvalidItem, 0},
        {"c", Faction::Citizens, "", 90, 0, 3, 0, {}, 0, 0, kInvalidItem, 0},
    };
    const std::uint16_t wild = static_cast<std::uint16_t>(Faction::Wild);
    const std::uint16_t cit = static_cast<std::uint16_t>(Faction::Citizens);
    const std::uint16_t liq = static_cast<std::uint16_t>(Faction::Liquidators);
    CHECK(loot_profile_pick(table, 3, wild, "Blame") == &table[1]);
    CHECK(loot_profile_pick(table, 3, wild, "Khrushi") == &table[0]);
    CHECK(loot_profile_pick(table, 3, wild, nullptr) == &table[0]);
    CHECK(loot_profile_pick(table, 3, cit, "Blame") == &table[2]);
    CHECK(loot_profile_pick(table, 3, liq, "Blame") == nullptr);
    for (std::uint16_t f = 0; f < kSocietyCount; ++f)
        CHECK(loot_profile_pick(kLootProfiles, kLootProfileCount, f, nullptr) != nullptr);
    CHECK(loot_profile_pick(kLootProfiles, kLootProfileCount, kFactionOwn, nullptr) == nullptr);
    // Бюджет профиля — доля капа полосы ЭТОГО этажа.
    const LootQuery q = loot_query_of(table[1], 5);
    CHECK(q.budget == kLootValueCap[economy_band(5)] * 900 / 100);
    CHECK(q.itemsMax == 4 && q.magsPerGun == 3);
}

void hand_switch_flips_on_the_press_edge() {
    ItemId lamp = kInvalidItem;
    for (const ItemId i : item_rows())
        if (item_lights(i)) {
            lamp = i;
            break;
        }
    CHECK(lamp != kInvalidItem);
    if (lamp == kInvalidItem) return;
    // Верб — ответ таблиц, один на все виды: свет щёлкает, ствол стреляет,
    // метательное бросается, пустая рука бьёт.
    CHECK(hand_verb(lamp) == HandVerb::Switch);
    CHECK(hand_verb(kInvalidItem) == HandVerb::Swing);
    const RangedDef* rdef = nullptr;
    const ItemId rifle = pick_rifle(rdef);
    CHECK(rifle == kInvalidItem || hand_verb(rifle) == HandVerb::Shoot);
    std::uint32_t verbs[4] = {};
    for (const ItemId i : item_rows())
        ++verbs[static_cast<int>(hand_verb(i))];
    CHECK(verbs[static_cast<int>(HandVerb::Shoot)] > 0u);
    CHECK(verbs[static_cast<int>(HandVerb::Throw)] > 0u);
    CHECK(verbs[static_cast<int>(HandVerb::Switch)] > 0u);
    Registry reg;
    NpcPool pool;
    pool.init();
    const NpcId id = pool.spawn();
    Inventory& inv = pool.inventory(id);
    inv.slots[0] = ItemSlot{lamp, 1};
    inv.slots[1] = ItemSlot{lamp, 1};
    const Entity e = reg.create();
    reg.emplace<NpcRef>(e, NpcRef{id, pool.generation(id)});
    Equipped eq;
    CHECK(equip_hand(inv, eq, 0u, /*right=*/true));
    reg.emplace<Equipped>(e, eq);
    const auto lit = [&] { return hand_lit(inv, reg.get<Equipped>(e), true); };
    CHECK(lit() == lamp);  // взятое в руку — горит

    hand_trigger(reg, e, 10u, 2u);
    CHECK(hand_switch_step(reg, pool, 10u) == 1u);
    CHECK(lit() == kInvalidItem);
    for (std::uint64_t t = 11; t <= 20; ++t) {
        hand_trigger(reg, e, t, 2u);
        CHECK(hand_switch_step(reg, pool, t) == 0u);
    }
    CHECK(lit() == kInvalidItem);
    // Тик 21 — кнопка отпущена (команды нет), тик 22 — нажата снова.
    CHECK(hand_switch_step(reg, pool, 21u) == 0u);
    hand_trigger(reg, e, 22u, 2u);
    CHECK(hand_switch_step(reg, pool, 22u) == 1u);
    CHECK(lit() == lamp);
    // Кнопка пустой ЛЕВОЙ руки фонарь правой не трогает.
    hand_trigger(reg, e, 30u, 1u);
    CHECK(hand_switch_step(reg, pool, 30u) == 0u);
    CHECK(lit() == lamp);

    hand_trigger(reg, e, 40u, 2u);
    CHECK(hand_switch_step(reg, pool, 40u) == 1u);
    Equipped& q = reg.get<Equipped>(e);
    CHECK(equip_hand(inv, q, 0u, true));  // тот же слот — решение подтверждено
    CHECK(lit() == kInvalidItem);
    CHECK(equip_hand(inv, q, 1u, true));  // другой фонарь в руке — горит
    CHECK(lit() == lamp);
}

void picked_up_item_lands_in_the_bag_not_the_hand() {
    ItemId lamp = kInvalidItem, vest = kInvalidItem;
    for (const ItemId i : item_rows()) {
        if (lamp == kInvalidItem && item_lights(i)) lamp = i;
        if (vest == kInvalidItem &&
            item_def(i).equipSlot == static_cast<std::uint8_t>(EquipSlot::Armor))
            vest = i;
    }
    CHECK(lamp != kInvalidItem && vest != kInvalidItem);
    if (lamp == kInvalidItem || vest == kInvalidItem) return;

    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();
    const LayerId layer = 0;
    const NpcId id = pool.spawn();
    Inventory& inv = pool.inventory(id);
    inv.slots[0] = ItemSlot{lamp, 1};
    inv.slots[1] = ItemSlot{vest, 1};
    const Entity e = reg.create();
    reg.emplace<NpcRef>(e, NpcRef{id, pool.generation(id)});
    Equipped& eq = reg.emplace<Equipped>(e);
    CHECK(equip_hand(inv, eq, 0u, /*right=*/true));
    CHECK(equip_item(inv, eq, 1u));

    // Живое решение проход не трогает — ни руку, ни броню.
    CHECK(equip_forget_step(reg, pool) == 0u);
    CHECK(equipped_hand(inv, eq, true) == lamp);
    CHECK(equipped_item(inv, eq, EquipSlot::Armor) == vest);

    // Бросить фонарь и отдать броню: клетки 0 и 1 пустеют.
    const Entity drop = spawn_pickup(reg, layer, vec3{40.0f, 40.0f, 40.0f},
                                     lamp, 1);
    inv.slots[0] = ItemSlot{};
    inv.slots[1] = ItemSlot{};
    CHECK(equip_forget_step(reg, pool) == 1u);  // тик: одно тело забыло
    CHECK(equip_cell(eq, hand_slot(true)) == kEquipNone &&
          equip_cell(eq, EquipSlot::Armor) == kEquipNone);

    const PickupTakeResult got = pickup_take(reg, pool, bus, drop, id, 2u);
    CHECK(got.placed == 1u);
    CHECK(inv.slots[0].item == lamp);
    CHECK(equipped_hand(inv, eq, true) == kInvalidItem);
    CHECK(equipped_hand(inv, eq, false) == kInvalidItem);
    CHECK(inventory_give(inv, vest, 1) == 0u);
    CHECK(inv.slots[1].item == vest);
    CHECK(equipped_item(inv, eq, EquipSlot::Armor) == kInvalidItem);
}

void thing_census_counts_floor_and_hands() {
    const RangedDef* def = nullptr;
    const ItemId gun = pick_rifle(def);
    CHECK(gun != kInvalidItem && def != nullptr);
    if (def == nullptr) return;
    Registry reg;
    NpcPool pool;
    pool.init();
    const LayerId layer = 0;

    // Два лежащих на слое 0 (3 и 1 предмет) и один на чужом слое.
    (void)spawn_pickup(reg, layer, vec3{10.0f, 10.0f, 10.0f}, def->ammo, 3);
    (void)spawn_pickup(reg, layer, vec3{12.0f, 10.0f, 10.0f}, gun, 1);
    (void)spawn_pickup(reg, 1u, vec3{12.0f, 10.0f, 10.0f}, gun, 1);

    // Вооружённый, безоружный, протухшая рука, мёртвый с оружием.
    (void)armed_resident(reg, pool, gun, *def, 0);
    {
        const NpcId id = pool.spawn();
        const Entity e = reg.create();
        reg.emplace<Transform>(e, Transform{vec3{20.0f, 20.0f, 20.0f}, layer});
        reg.emplace<NpcRef>(e, NpcRef{id, pool.generation(id)});
        reg.emplace<Equipped>(e);
    }
    const Entity stale = armed_resident(reg, pool, gun, *def, 0);
    pool.inventory(reg.get<NpcRef>(stale).id).slots[0] = ItemSlot{};
    const Entity dead = armed_resident(reg, pool, gun, *def, 0);
    reg.emplace<Dead>(dead);

    // Проп в руках.
    const Entity crate = reg.create();
    reg.emplace<Transform>(crate, Transform{vec3{30.0f, 30.0f, 30.0f}, layer});
    reg.emplace<CarriedBy>(crate, CarriedBy{.carrier = stale});

    const ThingCensus c = thing_census(reg, pool, layer);
    CHECK(c.lying == 2u);
    CHECK(c.lyingItems == 4u);
    CHECK(c.bodies == 3u);   // мёртвый не тело переписи
    CHECK(c.armed == 1u);    // протухшая рука — не рука
    CHECK(c.hands == 1u);
    CHECK(c.carried == 1u);
}

std::uint32_t count_projectiles(const Registry& reg) {
    std::uint32_t n = 0u;
    for (auto p : reg.view<const Projectile>()) {
        (void)p;
        ++n;
    }
    return n;
}

void ranged_multi_round_magazines() {
    struct Expect {
        const char* id;
        std::uint8_t mag;
        std::uint8_t pellets;
    };
    const Expect want[4] = {
        {"ppsh", 35u, 1u},
        {"machinegun", 50u, 1u},
        {"shotgun", 2u, 7u},
        {"nailgun", 16u, 1u},
    };
    for (const Expect& w : want) {
        const ItemId item = item_by_string(w.id);
        const RangedDef* rd = ranged_for_item(item);
        CHECK(rd != nullptr);
        if (rd == nullptr) continue;
        CHECK(rd->magazine == w.mag);
        CHECK(rd->pellets == w.pellets);
        CHECK(item_valid(rd->ammo));
    }

    const ItemId sg = item_by_string("shotgun");
    const RangedDef* sgDef = ranged_for_item(sg);
    if (sgDef != nullptr) {
        Registry reg;
        NpcPool pool;
        pool.init();
        const Entity e = armed_resident(
            reg, pool, sg, *sgDef,
            static_cast<std::uint16_t>(sgDef->magazine + 1u));
        const NpcId id = reg.get<NpcRef>(e).id;
        std::uint64_t t = 1u;
        CHECK(ranged_step(reg, pool, 0u, kSimDt, t) == 0u);
        CHECK(gun_mag(pool, id, sg) == 0u);
        CHECK(bag_ammo(pool, id, sgDef->ammo) == sgDef->magazine + 1u);
        CHECK(acting_what(reg.get<Acting>(e), ActSlot::HandL, t) == kActReload);

        t += ms_to_ticks(sgDef->reloadMs);
        hand_trigger(reg, e, t, 1u);
        CHECK(ranged_step(reg, pool, 0u, kSimDt, t) == 1u);
        CHECK(gun_mag(pool, id, sg) == 1u);
        CHECK(count_projectiles(reg) == sgDef->pellets);
        CHECK(acting_what(reg.get<Acting>(e), ActSlot::HandL, t) == kActShoot);

        hand_trigger(reg, e, t + 1u, 1u);
        CHECK(ranged_step(reg, pool, 0u, kSimDt, t + 1u) == 0u);

        t += ms_to_ticks(sgDef->cooldownMs);
        hand_trigger(reg, e, t, 1u);
        CHECK(ranged_step(reg, pool, 0u, kSimDt, t) == 1u);
        CHECK(gun_mag(pool, id, sg) == 0u);
        CHECK(count_projectiles(reg) == 2u * sgDef->pellets);
        CHECK(acting_what(reg.get<Acting>(e), ActSlot::HandL, t) == kActShoot);

        t += ms_to_ticks(sgDef->cooldownMs);
        hand_trigger(reg, e, t, 1u);
        CHECK(ranged_step(reg, pool, 0u, kSimDt, t) == 0u);
        CHECK(gun_mag(pool, id, sg) == 0u);
        CHECK(bag_ammo(pool, id, sgDef->ammo) == 1u);
        CHECK(acting_what(reg.get<Acting>(e), ActSlot::HandL, t) == kActReload);

        t += ms_to_ticks(sgDef->reloadMs);
        hand_trigger(reg, e, t, 1u);
        CHECK(ranged_step(reg, pool, 0u, kSimDt, t) == 1u);
        CHECK(gun_mag(pool, id, sg) == 0u);
        CHECK(count_projectiles(reg) == 3u * sgDef->pellets);

        t += ms_to_ticks(sgDef->cooldownMs);
        hand_trigger(reg, e, t, 1u);
        CHECK(ranged_step(reg, pool, 0u, kSimDt, t) == 0u);
        CHECK(reg.get<PlayerRanged>(e).shots == 3u);
    }

    const ItemId ppsh = item_by_string("ppsh");
    const RangedDef* ppshDef = ranged_for_item(ppsh);
    if (ppshDef != nullptr) {
        Registry reg;
        NpcPool pool;
        pool.init();
        const Entity e = armed_resident(reg, pool, ppsh, *ppshDef, ppshDef->magazine);
        const NpcId id = reg.get<NpcRef>(e).id;
        std::uint64_t t = 1u;
        CHECK(ranged_step(reg, pool, 0u, kSimDt, t) == 0u);
        CHECK(gun_mag(pool, id, ppsh) == 0u);
        CHECK(bag_ammo(pool, id, ppshDef->ammo) == ppshDef->magazine);

        t += ms_to_ticks(ppshDef->reloadMs);
        for (std::uint32_t s = 0u; s < 5u; ++s) {
            hand_trigger(reg, e, t, 1u);
            CHECK(ranged_step(reg, pool, 0u, kSimDt, t) == 1u);
            CHECK(acting_what(reg.get<Acting>(e), ActSlot::HandL, t) == kActShoot);
            t += ms_to_ticks(ppshDef->cooldownMs);
        }
        CHECK(gun_mag(pool, id, ppsh) == ppshDef->magazine - 5u);
        CHECK(reg.get<PlayerRanged>(e).shots == 5u);
        CHECK(count_projectiles(reg) == 5u);
    }
}

} // namespace shooter_test

static void test_projectile_one_integrator() {
    LevelStack stack;
    const LayerId layer = stack.push_layer();
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();
    const float speed = 30.0f;
    const int ticks = 12;
    const float want = speed * static_cast<float>(ticks) * kSimDt;
    auto shoot = [&]() {
        spawn_projectile_dir(reg, layer, vec3{40.0f, 40.0f, 40.0f}, vec3{1.0f, 0.0f, 0.0f},
                             10, speed, entt::null, kActShoot);
        Entity p = entt::null;
        for (const Entity e : reg.view<Projectile>()) p = e;
        return p;
    };
    {
        const Entity p = shoot();
        CHECK(reg.valid(p) && reg.all_of<SelfIntegrating>(p));
        const float x0 = reg.get<Transform>(p).pos.x;
        physics_step(reg, stack, kSimDt);
        CHECK(reg.get<Transform>(p).pos.x == x0);
        reg.destroy(p);
    }
    // без тега тот же снаряд обязан лететь вдвое дальше: иначе равенство выше — не исключение физики, а случай
    for (int tagged = 1; tagged >= 0; --tagged) {
        const Entity p = shoot();
        if (!tagged) reg.remove<SelfIntegrating>(p);
        const float x0 = reg.get<Transform>(p).pos.x;
        for (int i = 0; i < ticks; ++i) {
            physics_step(reg, stack, kSimDt);
            projectile_step(reg, pool, bus, stack, layer, kSimDt, static_cast<std::uint64_t>(i));
        }
        CHECK(reg.valid(p));
        if (!reg.valid(p)) continue;
        const float moved = reg.get<Transform>(p).pos.x - x0;
        CHECK(std::fabs(moved - (tagged ? 1.0f : 2.0f) * want) < 0.02f);
        reg.destroy(p);
    }
}

static void test_shooter_all() {
    test_projectile_one_integrator();
    shooter_test::resident_fires_through_the_one_door();
    shooter_test::empty_bag_never_fires();
    shooter_test::loot_law_spends_honestly();
    shooter_test::loot_law_zero_means_never();
    shooter_test::loot_law_is_deterministic();
    shooter_test::loadout_module_overrides_faction();
    shooter_test::hand_switch_flips_on_the_press_edge();
    shooter_test::picked_up_item_lands_in_the_bag_not_the_hand();
    shooter_test::thing_census_counts_floor_and_hands();
    shooter_test::ranged_multi_round_magazines();
}
