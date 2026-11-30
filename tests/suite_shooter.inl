// ШУТЕР — ОДНА ДВЕРЬ НАПАДЕНИЯ (CANON S25.11, план markoaudit/plans/shooter.md).
//
// Ш2 (2026-11-30): ОДНА дверь выстрела `ranged_step` для любого тела. Судится
// свойство, которого прежде не было вовсе: стреляет ЖИТЕЛЬ без камеры, той же
// дверью, что игрок, —
//   * патроны честные: магазин набивается только из сумки, пустая сумка — не
//     стреляет никогда;
//   * тело со стволом в руке перезаряжает пустой магазин само, без спуска;
//   * спуск — команда `HandTrigger` ЭТОГО тика: команда прошлого тика не
//     стреляет (вселённое тело не наследует зажатый спуск);
//   * глаз — рост тела по оси «вверх» своего фрейма, ствол — взгляд `Look`;
//   * вражда своих пуль больше не рождает (вторая реализация снесена).
#include <cstdint>

#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/action.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/faction_relations.h"
#include "game/look.h"
#include "game/npc_pool.h"
#include "game/ranged_table.h"

namespace shooter_test {

using namespace giga;
using namespace giga::game;

// Первый ствол таблицы с одной пулей и обычным магазином (как у АК).
ItemId pick_rifle(const RangedDef*& def) {
    for (ItemId i = 1; i <= kItemCount; ++i) {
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
    reg.emplace<NpcRef>(e, NpcRef{id, pool.generation(id)});
    Equipped eq;
    CHECK(equip_hand(inv, eq, 0u, /*right=*/false));
    reg.emplace<Equipped>(e, eq);
    reg.emplace<Look>(e, Look{vec3{1.0f, 0.0f, 0.0f}});
    return e;
}

std::uint16_t bag_ammo(const NpcPool& pool, NpcId id, ItemId ammo) {
    std::uint16_t n = 0;
    for (const ItemSlot& sl : pool.inventory(id).slots)
        if (sl.item == ammo) n = static_cast<std::uint16_t>(n + sl.count);
    return n;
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

    // Тик 1, спуска нет: ствол в руке — пустой магазин перезаряжается сам, и
    // патроны УШЛИ из сумки (честно), а выстрела нет.
    CHECK(ranged_step(reg, pool, 0u, kSimDt, 1u) == 0u);
    CHECK(reg.get<PlayerRanged>(e).hand[0].magCount == def->magazine);
    CHECK(bag_ammo(pool, id, def->ammo) == def->magazine);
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
    CHECK(reg.get<PlayerRanged>(e).hand[0].magCount == def->magazine - 1);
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

// Вооружённый драчун в пределе прежней «дальности ствола» вражды: прежде он
// стоял и рождал пули без патронов; теперь вражда пуль не рождает вовсе.
void feud_spawns_no_bullets() {
    const RangedDef* def = nullptr;
    const ItemId gun = pick_rifle(def);
    if (def == nullptr) return;
    Registry reg;
    NpcPool pool;
    pool.init();
    const FactionRelations base = kBaseFactionMatrix;
    NpcId a = 0, b = 0;
    const vec3 home{40.0f, 40.0f, 4.0f};
    const Entity wld = faction2::make_body(reg, pool, Faction::Wild, home, 100, a);
    faction2::make_body(reg, pool, Faction::Citizens,
                        vec3{home.x + 5.0f, home.y, home.z}, 100, b);
    Inventory& inv = pool.inventory(a);
    inv.slots[0] = ItemSlot{gun, 1};
    Equipped eq;
    CHECK(equip_hand(inv, eq, 0u, /*right=*/false));
    reg.emplace_or_replace<Equipped>(wld, eq);
    const std::uint64_t open = faction2::first_licensed_window(
        static_cast<std::uint32_t>(entt::to_integral(wld)));
    CHECK(open != 0);
    for (std::uint64_t t = open; t < open + 400u; ++t)
        faction_feud_step(reg, pool, base, faction2::kLayer, t);
    CHECK(reg.view<const Projectile>().empty());
}

} // namespace shooter_test

static void test_shooter_all() {
    shooter_test::resident_fires_through_the_one_door();
    shooter_test::empty_bag_never_fires();
    shooter_test::feud_spawns_no_bullets();
}
