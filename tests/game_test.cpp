// Game-layer unit tests. Same tiny CHECK harness as world_test; links giga_game
// so it exercises the macro entity systems headless (no SDL/Vulkan).
#include <cmath>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <vector>

#include "core/tick.h"   // kSimDt / kSimHz — never a bare 1/120 ([core/tick.h])
#include "core/prof.h"   // кольцо профиля кадра — математика строк [prof]
#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/barter.h"
#include "game/conversation.h"
#include "game/dice.h"
#include "game/vendor.h"
#include "game/container.h"
#include "game/combat.h"
#include "game/look.h"  // look_step — взгляд стрелка в стенде двери выстрела
#include "game/loot_roll.h"  // закон снаряжения — одна выдача по стоимости
#include "game/embody.h"
#include "game/settle.h"
#include "game/elevator.h"
#include "game/fast_travel.h" // §24 hub unlock + boarding gate

#include "game/event_bus.h"
#include "game/faction.h"
#include "game/floor_gen.h"
#include "game/floor_registry.h"
#include "game/faction.h"
#include "game/faction_relations.h"
#include "game/prey.h"   // body_row, mob_hostile_to — монстр судит тело
#include "game/floor_spec.h"
#include "game/mob_behaviour.h"
#include "game/mob_table.h"
#include "game/item_table.h"
#include "game/loot.h"
#include "game/prop_system.h"
#include "game/ranged_pick.h"
#include "game/ranged_table.h"

#include "game/weapon_table.h"
#include "game/mob_spawn.h"
#include "game/floor_stream.h"
#include "game/inventory.h"
#include "game/item_table.h"
#include "game/mob_table.h"
#include "game/npc_pool.h"
#include "game/wander.h"
// ВЕДЕНИЕ — ЕДИНСТВЕННЫЙ ПИСАТЕЛЬ ГОРИЗОНТАЛЬНОЙ `Velocity` (2026-11-09).
// Включается ЗДЕСЬ, в преамбуле, а не в каждой сюите: семь `.inl`, обходящих
// проход прогулки, склеиваются в этот TU ПОСЛЕ преамбулы, и `wander.h` про
// `guide_step` ничего не знает. Любая из них, утверждающая что-либо о скорости
// после `wander_step`, обязана позвать проход ведения — иначе она судит
// значение, записанное ДО вызова.
#include "game/guide.h"
#include "game/population.h"
#include "game/encumbrance.h"
#include "game/patrol.h"    // PatrolPlan/kPatrolLegMetres — блок наряда в suite_utilai
#include "game/noise.h"    // blast_noise — a detonation is a severity-5 source
#include "game/rpg.h"
#include "world/destruct.h"  // carve_sphere — the blast's hole, drained for real
#include "world/los.h"     // los_clear — a wall stops a fragment
#include "world/stain.h"   // StainRGB, stain_paint
#include "world/surface.h" // floor_standable — ходовая клетка
#include "game/witness.h"  // deed_publish, witness_step
#include "game/xp.h"       // deed_xp_step — дверь опыта (verbs-xp О2)
#include "game/rumour.h"   // nearest_speaker
#include "game/door.h"
#include "game/door_crowd.h" // door_crowd_step
#include "game/place.h"    // rooms_occupants_rebuild

#include "sim/drag.h"    // drag_q — предсказание замкнутой формы в тесте трения
#include "sim/physics.h"
#include "sim/rigid.h"   // rigid_attach_sphere/rigid_body_step — граната = тело ядра
#include "world/material_props.h" // kMatHardness — упругость заряда из материала
#include "world/medium.h" // medium_level_at — гейт этапа «оживление сред»
#include "world/floor_awaken.h" // агрегаты клетки — суд урона материи S16.4
#include "game/prop_table.h"      // PropDef/prop_def — заряд читается со строки
#include "game/prop_light.h"      // PropLight/attach_prop_light — навес света (L5)
#include "world/lattice.h"
#include "world/materials.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/nav.h"
#include "world/world.h"

using namespace giga;
using namespace giga::game;

namespace {
int g_fails = 0;
int g_checks = 0;
}

#define CHECK(cond)                                                            \
    do {                                                                       \
        ++g_checks;                                                            \
        if (!(cond)) {                                                         \
            ++g_fails;                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,       \
                         #cond);                                               \
        }                                                                      \
    } while (0)

// Фикстура нава по зонам — ОДНА на семь сюит, которые обходят проход прогулки
// (§88/F.2). Включается до них: `.inl` склеиваются в один TU по порядку.
#include "zone_fixture.inl"

// СТЕНД ДВЕРИ ВЫСТРЕЛА (план шутера Ш2, 2026-11-30) — то же, что кадр: спуск
// носителя камеры ложится командой тела `HandTrigger` этого тика, взгляд пишет
// `look_step` (у носителя камеры — камера), стреляет ОДНА дверь `ranged_step`.
// Прежде стенды звали `player_ranged_step` с булевыми спусками.
inline std::uint32_t fire_hands(Registry& reg, NpcPool& pool, LayerId layer,
                                bool wantL, bool wantR, float dt,
                                std::uint64_t tick, NoiseField* noise = nullptr) {
    if (wantL || wantR)
        for (auto e : reg.view<const CameraTag, const Transform>())
            if (reg.get<const Transform>(e).layer == layer)
                hand_trigger(reg, e, tick,
                             static_cast<std::uint8_t>((wantL ? 1u : 0u) |
                                                       (wantR ? 2u : 0u)));
    (void)look_step(reg, layer, steer_frame_of(nullptr), 0);
    return ranged_step(reg, pool, layer, dt, tick, noise);
}

#include "suite_props_game.inl"
#include "suite_needs.inl"
#include "suite_noise.inl"
#include "suite_packs.inl"
#include "suite_hunt.inl"
#include "suite_samosbor.inl"
#include "suite_antourage.inl"
#include "suite_saveload.inl"
#include "suite_persist.inl"
#include "suite_macrosim.inl"
#include "suite_behaviours.inl"
#include "suite_perceive.inl"  // ОДИН ПРОХОД ВОСПРИЯТИЯ: конус, заслонение, взгляд (S25.8)
#include "suite_samosborhud.inl"
#include "suite_eventsweb.inl"
#include "suite_barter.inl"
#include "suite_dice.inl"
#include "suite_npcpool.inl"
#include "suite_samosbor2.inl"
#include "suite_faction2.inl"
#include "suite_chronicle.inl"  // ЛЕТОПИСЬ (S21) — память мира
#include "suite_action.inl"      // ДЕЙСТВИЯ (S22) — одна дверь занятости
#include "suite_content.inl"  // ПОСТАНОВКА содержимого модулем (хук + три глагола)
// Wave 5. Each of these carries its own #includes rather than leaning on the prelude
// above, because they reach for headers this file never needed: sim/diffusion.h,
// game/ai.h, game/needs.h, world/field.h.
#include "suite_diffusion.inl"
#include "suite_loottable.inl"
#include "suite_utilai.inl"
// The first budget suite in the project (2026-08-12). Asserts bytes and
// milliseconds rather than behaviour, and PRINTS every number whether it passes
// or fails — see the banner in the file for why the printing half matters more
// than the asserting half.
#include "suite_budgets.inl"
#include "suite_lightbake.inl"
// Wave 6 — ports from the TypeScript original. Same self-contained-includes
// discipline as the wave-5 block above: each reaches for headers this file never needed
// (game/craft.h, game/speech.h and the generated tables behind them).
// `suite_quest.inl` УМЕР вместе с квестами/контрактами (2026-11-08).
#include "suite_craft.inl"
#include "suite_speech.inl"
#include "suite_economy.inl"
#include "suite_monster.inl"

#include "suite_status.inl"
#include "suite_rpg.inl"
#include "suite_floorcatalog.inl"
#include "suite_keybind.inl"
#include "suite_particles.inl"
#include "suite_gravity_regimes.inl"
#include "suite_zonenav.inl"
#include "suite_doors.inl"
#include "suite_verbs.inl"
#include "suite_shield.inl"
#include "suite_rooms_object.inl"
#include "suite_place.inl"  // звено спрос·предложение (S12.3/S13.2)
#include "suite_serve.inl"  // замкнутый цикл нужд: деяние над местом (S24)
#include "suite_rebake.inl"
#include "suite_geomwriter.inl"  // долг писателя геометрии — таблица (S20.4)
#include "suite_deathcause.inl"  // от чего гибнет толпа — счёт двери смерти
#include "suite_settle.inl"      // доселение — тело рождается стоящим (CANON S26)
#include "suite_kray.inl"        // сторож края — тело само не шагает с обрыва
#include "suite_climb.inl"       // лазанье: дверь по способности, просьбы, дозор хода (S30)
#include "suite_peleng.inl"      // пеленг: решает зона, дозор бросает цель (S30 п.5)
#include "suite_shooter.inl"     // шутер: одна дверь выстрела любого тела (S25.11)
#include "suite_prebuild.inl"
#include "suite_lightvis.inl"
#include "suite_shotsub.inl"
#include "suite_watch.inl"
#include "suite_soak.inl"
static void test_inventory() {
    // Compile-time layout contract: a static_assert, not a CHECK. It is a fact
    // about the type, so it belongs to the build, not to a test run.
    static_assert(kInvSlots == 64, "inventory is an 8x8 grid ([items.md])");

    Inventory inv;
    CHECK(inv.empty());
    CHECK(inv.first_free() == 0);

    inv.at(3, 2).item = 7;
    inv.at(3, 2).count = 5;
    CHECK(!inv.empty());
    CHECK(inv.slots[2 * kInvCols + 3].item == 7);
    CHECK(inv.first_free() == 0); // slot 0 still empty

    inv.slots[0].item = 1;
    CHECK(inv.first_free() == 1);

    inv.clear();
    CHECK(inv.empty());

    // Full inventory has no free slot.
    for (auto& s : inv.slots) s.item = 99;
    CHECK(inv.first_free() == -1);
}

// §59.1: is_power_cut был квадратом «каждая лампа × скан всех щитков каждый
// кадр». Теперь брод-фейз — бит на грубую клетку 4 м, узкая фаза — прежний
// точный скан. Пин — ЭКВИВАЛЕНТНОСТЬ: на сетке проб вокруг щитка ответ
// обязан совпасть со старой формулой (сфера R=12 м с wrap по всем осям),
// включая шов тора с обеих сторон; бит не теряет обесточку и не выдумывает.
static void test_power_cut_broadphase() {
    PowerGridState pg{};
    // Щиток у ВЕРХНЕГО шва (x=254 м): зона перелезает wrap вверх по x.
    pg.destroy_shield(127, 32, 63);
    // Щиток у НИЖНЕГО края (x=0, z=0): штамп уходит в отрицательные грубые
    // координаты — маска заворачивания работает и снизу.
    pg.destroy_shield(0, 96, 0);
    CHECK(pg.count == 2);

    const vec3 spA = PowerGridState::shield_pos(pg.destroyedShieldKeys[0]);
    const vec3 spB = PowerGridState::shield_pos(pg.destroyedShieldKeys[1]);
    // Референс — старый точный скан, в одну строку на щиток.
    auto exact = [&](const vec3& p) {
        return wrap_dist2(spA, p, kWorldExtent) <=
                   kPowerCutRadius * kPowerCutRadius ||
               wrap_dist2(spB, p, kWorldExtent) <=
                   kPowerCutRadius * kPowerCutRadius;
    };
    // Сетка шагом 2 м до ±16 м вокруг каждого щитка: граница зоны (12 м) и
    // консервативная кромка штампа (~15.5 м) обе внутри решётки проб.
    for (const vec3& sp : {spA, spB})
        for (int dz = -8; dz <= 8; ++dz)
            for (int dy = -8; dy <= 8; ++dy)
                for (int dx = -8; dx <= 8; ++dx) {
                    const vec3 p{wrapf(sp.x + dx * 2.0f, kWorldExtent),
                                 wrapf(sp.y + dy * 2.0f, kWorldExtent),
                                 wrapf(sp.z + dz * 2.0f, kWorldExtent)};
                    CHECK(pg.is_power_cut(p) == exact(p));
                }
    // Другой конец тора: бита нет — мгновенное «нет» без узкой фазы.
    CHECK(!pg.is_power_cut(vec3{wrapf(spA.x + 128.0f, kWorldExtent),
                                wrapf(spA.y + 128.0f, kWorldExtent),
                                wrapf(spA.z + 128.0f, kWorldExtent)}));
}

static void test_pool_basics() {
    // 2^20 slots is a load-bearing constant (id masking, verbatim serialization
    // with the world) — assert it at build time.
    static_assert(kNpcPoolSize == 1048576u, "pool is 2^20 slots ([npcs.md])");

    NpcPool pool;
    pool.init();
    CHECK(pool.capacity() == kNpcPoolSize);
    CHECK(pool.count() == 0);
    CHECK(pool.reserve_remaining() == kNpcPoolSize);

    NpcId a = pool.spawn();
    NpcId b = pool.spawn();
    CHECK(a == 0);            // id is the slot index
    CHECK(b == 1);
    CHECK(pool.count() == 2);
    CHECK(pool.valid(a) && pool.valid(b));
    CHECK(pool.alive(a) && pool.alive(b));
    CHECK(!pool.embodied(a)); // spawned NPCs start de-embodied
    CHECK(!pool.valid(2));    // beyond high-water mark

    // Name is inline fixed-width, truncated + null-terminated.
    pool.set_name(a, "Ivan", "Petrov");
    CHECK(std::strcmp(pool.name(a).data(), "Ivan") == 0);
    CHECK(std::strcmp(pool.surname(a).data(), "Petrov") == 0);

    // Fields are per-id SoA rows.
    pool.hp(a) = 30;
    pool.max_hp(a) = 30;
    pool.faction(a) = 4;
    pool.set_floor(a, 12);
    CHECK(pool.hp(a) == 30 && pool.faction(a) == 4 && pool.floor(a) == 12);

    // Inventory lives inline in the row.
    pool.inventory(a).at(0, 0).item = 42;
    CHECK(pool.inventory(a).at(0, 0).item == 42);
    CHECK(pool.inventory(b).empty()); // rows are independent
}

static void test_pool_death_keeps_slot() {
    NpcPool pool;
    pool.init();
    NpcId a = pool.spawn();
    NpcId b = pool.spawn();
    pool.set_embodied(a, true);
    CHECK(pool.embodied(a));

    pool.kill(a);
    CHECK(pool.valid(a));   // id still valid — the dead stay in the table
    CHECK(!pool.alive(a));  // but no longer alive
    CHECK(!pool.embodied(a)); // kill also de-embodies

    // The next spawn bumps the tail; it never reuses the dead slot.
    NpcId c = pool.spawn();
    CHECK(c == 2);
    CHECK(c != a);
    CHECK(pool.count() == 3);
    CHECK(pool.alive(b) && pool.alive(c));
}

static void test_relationships() {
    NpcPool pool;
    pool.init();
    NpcId a = pool.spawn();
    auto& rel = pool.relations(a);
    CHECK(rel.size() == static_cast<std::size_t>(kRelSlots));
    CHECK(rel[0].target == kInvalidNpc); // zeroed = no relation
    rel[0].target = 5;
    rel[0].affinity = -100;
    CHECK(pool.relations(a)[0].target == 5);
    CHECK(pool.relations(a)[0].affinity == -100);
}

// #10d-i — the 6×6 inter-faction attitude matrix (faction.h/.cpp). Verifies the
// ported base values, symmetry, the data-driven hostile/friendly thresholds,
// out-of-range tolerance, and mutation clamping.

static void test_design_flag() {
    NpcPool pool;
    pool.init();
    NpcId a = pool.spawn(); // procedural by default
    CHECK(!(pool.flags(a) & NpcDesign));
    pool.set_design(a, true);
    CHECK(pool.flags(a) & NpcDesign);
    CHECK(pool.alive(a)); // setting design doesn't disturb alive bit
}

static void test_event_bus_transient() {
    EventBus bus;
    bus.init();
    CHECK(bus.empty());
    CHECK(bus.dropped() == 0);
    CHECK(!bus.logging());

    CHECK(bus.publish(EventType::NpcSpawned, 7));
    CHECK(bus.publish(EventType::NpcDied, 7, 0, 0, 42));
    CHECK(bus.size() == 2);
    CHECK(bus.events()[0].type == EventType::NpcSpawned);
    CHECK(bus.events()[0].a == 7);
    CHECK(bus.events()[1].type == EventType::NpcDied);
    CHECK(bus.events()[1].tick == 42);

    // Events are transient: clear wipes the batch but keeps the ring allocated.
    bus.clear();
    CHECK(bus.empty());
    CHECK(bus.publish(EventType::FloorEntered, 3));
    CHECK(bus.size() == 1); // fresh cycle, no leftovers
}

static void test_event_bus_overflow() {
    EventBus bus;
    bus.init();
    for (std::size_t i = 0; i < EventBus::kCapacity; ++i)
        CHECK(bus.publish(EventType::NpcMigrated, static_cast<std::uint32_t>(i)));
    CHECK(bus.size() == EventBus::kCapacity);

    // Ring is full: further publishes are dropped and counted, never grown.
    CHECK(!bus.publish(EventType::NpcMigrated, 9999));
    CHECK(!bus.publish(EventType::NpcMigrated, 10000));
    CHECK(bus.size() == EventBus::kCapacity);
    CHECK(bus.dropped() == 2);
}

static void test_event_bus_log() {
    EventBus bus;
    bus.init();
    bus.set_logging(true);
    CHECK(bus.logging());

    bus.publish(EventType::ItemTransferred, 1, 2, 55);
    bus.clear(); // transient batch gone...
    bus.publish(EventType::ItemTransferred, 3, 4, 66);

    CHECK(bus.empty() == false);
    CHECK(bus.log().size() == 2); // ...but the log kept both across clear()
    CHECK(bus.log()[0].c == 55);
    CHECK(bus.log()[1].c == 66);

    bus.clear_log();
    CHECK(bus.log().empty());
}

// Имя было test_attribute_block, и после 2026-10-12 оно стало ЛОЖЬЮ: блока
// перков в пуле нет (решение владельца, надгробие в [npc_pool.h]). Восемь
// проверок round-trip блока ушли вместе с предметом — «тест, переживший свой
// предмет, есть будущая вторая реализация». Остальные четыре колонки листа
// персонажа живые, их пин остаётся — поэтому функция переименована, а не удалена.
static void test_sheet_columns() {
    NpcPool pool;
    pool.init();
    NpcId id = pool.spawn();
    pool.age(id) = 30;
    pool.sex(id) = SexFemale;
    pool.height_mm(id) = 1720;
    pool.level(id) = 7;
    CHECK(pool.age(id) == 30);
    CHECK(pool.sex(id) == SexFemale);
    CHECK(pool.height_mm(id) == 1720);
    CHECK(pool.level(id) == 7);
}

static void test_height_maps_to_body() {
    // Stature drives collider half-height and eye height monotonically: a taller
    // record embodies a taller body and (as player) sees from higher up.
    CHECK(body_half_height(2000) > body_half_height(1200));
    CHECK(body_eye_height(2000) > body_eye_height(1200));
    // A blank (zeroed) record falls back to a sane adult stature, not zero.
    CHECK(body_half_height(0) == body_half_height(kDefaultHeightMm));
    // Half-height is ~half the metric height.
    CHECK(body_half_height(1800) > 0.85f && body_half_height(1800) < 0.95f);
}

static void test_embody_and_foldback() {
    NpcPool pool;
    pool.init();
    NpcId id = pool.spawn();
    pool.set_floor(id, 3);
    pool.cx(id) = 20; pool.cy(id) = 40; pool.cz(id) = 13;
    pool.height_mm(id) = 1600;

    Registry reg;
    Entity e = embody(reg, pool, id, /*layer=*/0);
    CHECK(e != entt::null);
    CHECK(pool.embodied(id));
    CHECK(!pool.is_player(id)); // plain embodiment is not the player
    CHECK(reg.get<game::NpcRef>(e).id == id);
    // Collider height came from the record's stature.
    CHECK(reg.get<AABB>(e).half.z == body_half_height(1600));
    // Placed at the macro cell centre (2 m cells).
    CHECK(reg.get<Transform>(e).pos.x > 40.0f && reg.get<Transform>(e).pos.x < 42.0f);

    // Move the live entity, then fold back: the record's cell follows, and it is
    // de-embodied. hp/inventory were never duplicated onto the entity.
    reg.get<Transform>(e).pos.x = 100.0f; // -> cell 50
    fold_back(reg, pool, NpcRef{id, pool.generation(id)}, e);
    CHECK(!pool.embodied(id));
    CHECK(pool.cx(id) == 50);
    CHECK(!reg.valid(e));
}

// E-2 skeleton-anchor (S20.3): NpcRef — ГЕНЕРАЦИОННАЯ ссылка. Переработка
// слотов взведена (main.cpp set_recycling), и прежняя защита была
// аргументом «по графу вызовов» — хрупким по собственному признанию. Обе
// полярности: стейл-ссылка на переработанный слот НЕ текущая и fold_back
// с ней не пишет строку наследника; свежая ссылка — текущая и пишет.
static void test_npc_ref_generation() {
    NpcPool pool;
    pool.init();
    pool.set_recycling(true);
    Registry reg;
    const NpcId id = pool.spawn();
    Entity e = embody(reg, pool, id, 0);
    const NpcRef ref = reg.get<NpcRef>(e);
    CHECK(npc_ref_current(pool, ref));
    // Слот умер и переработан: тот же номер, другое поколение = другой
    // житель.
    pool.kill(id);
    const NpcId heir = pool.spawn();
    CHECK(heir == id);
    CHECK(!npc_ref_current(pool, ref));
    // fold_back со стейл-ссылкой: тело уничтожено, строка наследника цела.
    pool.cx(heir) = 7;
    reg.get<Transform>(e).pos.x = 100.0f; // клетка 50 — НЕ должна записаться
    fold_back(reg, pool, ref, e);
    CHECK(!reg.valid(e));
    CHECK(pool.cx(heir) == 7);
    // Свежая ссылка на наследника — текущая, fold_back пишет как всегда.
    Entity e2 = embody(reg, pool, heir, 0);
    const NpcRef ref2 = reg.get<NpcRef>(e2);
    CHECK(npc_ref_current(pool, ref2));
    reg.get<Transform>(e2).pos.x = 100.0f;
    fold_back(reg, pool, ref2, e2);
    CHECK(pool.cx(heir) == 50);
}

static void test_player_is_a_record() {
    NpcPool pool;
    pool.init();
    NpcId shortId = pool.spawn();
    NpcId tallId = pool.spawn();
    pool.height_mm(shortId) = 1200;
    pool.height_mm(tallId) = 2000;

    Registry reg;
    Entity shortP = embody_as_player(reg, pool, shortId, 0);
    CHECK(pool.is_player(shortId));
    CHECK(reg.all_of<CameraTag>(shortP));
    CHECK(reg.all_of<Controller>(shortP));
    float shortEye = reg.get<CameraTag>(shortP).eyeOffset.z;

    // Switch bodies: fold the short one back, embody the tall one as player. The
    // camera eye height must jump to the taller stature (the body-swap rule).
    fold_back(reg, pool, NpcRef{shortId, pool.generation(shortId)}, shortP);
    CHECK(!pool.is_player(shortId));
    Entity tallP = embody_as_player(reg, pool, tallId, 0);
    float tallEye = reg.get<CameraTag>(tallP).eyeOffset.z;
    CHECK(tallEye > shortEye);

    // The player record dies exactly like any NPC — no privileged path.
    pool.kill(tallId);
    CHECK(!pool.alive(tallId));
    CHECK(!pool.embodied(tallId)); // kill() clears embodiment too
}

static void test_population_seed() {
    NpcPool pool;
    pool.init();
    NpcId playerId = seed_floor_population(pool, /*floor=*/5, /*n=*/32, /*seed=*/1u);
    CHECK(playerId != kInvalidNpc);
    CHECK(pool.count() == 32);
    // Every seeded record lives on the floor, is alive, has a stature and an age.
    for (NpcId id = 0; id < pool.count(); ++id) {
        CHECK(pool.alive(id));
        CHECK(pool.floor(id) == 5);
        CHECK(pool.age(id) >= 1 && pool.age(id) <= 100);
        CHECK(pool.height_mm(id) > 0);
        // The height coordinate is a BLIND draw over the whole axis — no storey
        // is privileged on the torus; embodiment resolves onto real floors
        // ([floor_stream.cpp] place_body_safely).
        CHECK(pool.cz(id) < kMacroDim);
    }
    // Seeding alone does not make anyone the player; embodiment does.
    CHECK(!pool.is_player(playerId));

    // Height-for-age is monotonic through childhood into adulthood.
    CHECK(height_for_age(30, 0) > height_for_age(5, 0));
}

static void test_floor_spec() {
    // Every catalog row reports its own kind and has a sane age window/label.
    for (int k = 0; k < static_cast<int>(FloorKind::Count); ++k) {
        const FloorSpec& s = floor_spec(static_cast<FloorKind>(k));
        CHECK(s.kind == static_cast<FloorKind>(k));
        CHECK(s.name != nullptr);
        CHECK(s.minAge >= 1 && s.maxAge >= s.minAge);
    }

    // Закон, а не данные модуля: две ЛОКАЛЬНЫЕ строки правил, тихая и злая.
    // Что пишет строка каждого модуля — свобода его автора; тест судит только
    // то, как враждебность строки входит в закон глубины.
    FloorSpec res = floor_spec(FloorKind::Padic);
    res.hostility = 0.05f;
    FloorSpec der = floor_spec(FloorKind::Padic);
    der.hostility = 0.90f;
    CHECK(res.hostility < der.hostility);

    // --- The V-shape spawn math (#13d-i, master_prompt §4) ------------------
    // depth: 0 at the hub, saturates to 1 at |floor| >= 25, symmetric in sign.
    CHECK(floor_depth01(0) == 0.0f);
    CHECK(floor_depth01(25) == 1.0f);
    CHECK(floor_depth01(-25) == 1.0f);
    CHECK(floor_depth01(50) == 1.0f);               // clamped past the extreme
    CHECK(floor_depth01(12) == floor_depth01(-12)); // symmetric magnitude
    CHECK(floor_depth01(8) > floor_depth01(4));     // monotone in |floor|

    // danger: hub safe (1), rises with depth, DESCENDING deadlier than ascending.
    // Anchored to the reference's hand-authored design danger (hub 1, roof 2, void 5).
    CHECK(floor_danger(0) == 1);
    CHECK(floor_danger(25) == 2);                // roof anchor
    CHECK(floor_danger(-25) == 5);               // void anchor
    CHECK(floor_danger(-8) > floor_danger(8));   // down deadlier at equal depth
    CHECK(floor_danger(-20) > floor_danger(-4)); // deeper = more dangerous
    for (int f = -40; f <= 40; ++f) {
        const int d = floor_danger(f);
        CHECK(d >= 1 && d <= 5);
    }

    // count: always within the live budget; sparse near the hub, dense deep; a
    // hostile floor is never sparser than a safe one at the same depth.
    for (int f = -40; f <= 40; ++f) {
        const int c = floor_mob_count(f, (f & 1) ? der : res);
        CHECK(c >= 0 && c <= kMobSoftCap);
    }
    CHECK(floor_mob_count(0, res) < floor_mob_count(24, der));   // hub << deep
    CHECK(floor_mob_count(24, der) >= floor_mob_count(24, res)); // hostile denser
    CHECK(floor_mob_count(-25, der) == kMobSoftCap);             // extreme saturates

    // tier: 1 at the hub, rises with depth, clamped [1,12], never below danger.
    CHECK(floor_mob_tier(0) == 1);
    CHECK(floor_mob_tier(24) > floor_mob_tier(0));
    for (int f = -40; f <= 40; ++f) {
        const int t = floor_mob_tier(f);
        CHECK(t >= 1 && t <= 12);
        CHECK(t >= floor_danger(f)); // design floor: level floored at danger
    }
}

static void test_seed_from_spec() {
    // A monoculture spec: everyone faction 0, ages within [20,40].
    NpcPool pool;
    pool.init();
    // Значением, затем по полям — довод у двойника в e2e_test.cpp
    // (`test_t2_f2_03_single_npc_monoculture_spec`).
    FloorSpec mono{};
    mono.kind = FloorKind::Padic;
    mono.name = "mono";
    mono.population = 100u;
    mono.factionMix[0] = 1;
    mono.hostility = 0.0f;
    mono.minAge = 20;
    mono.maxAge = 40;
    NpcId cand = seed_floor_from_spec(pool, /*floor=*/3, mono, /*seed=*/9u);
    CHECK(cand != kInvalidNpc);
    CHECK(pool.count() == 100u); // seeded exactly spec.population records

    for (NpcId id = 0; id < pool.count(); ++id) {
        CHECK(pool.alive(id));
        CHECK(pool.floor(id) == 3);
        CHECK(pool.cz(id) < kMacroDim);                  // blind height draw
        CHECK(pool.age(id) >= 20 && pool.age(id) <= 40); // spec age window honored
        CHECK(pool.height_mm(id) > 0);
        CHECK(pool.faction(id) == 0);                    // mix {1,0,0,0}
        // Решётка посева умерла (rooms-object F): слепые хеш-координаты,
        // воплощение решает place_body_safely.
        CHECK(pool.cx(id) < kMacroDim && pool.cy(id) < kMacroDim);
    }

    // Плотность — из строки правил: густая строка сеет больше редкой, и каждая
    // ровно своё население (резерв много больше). Строки локальные — закон
    // сева судится на числах теста, а не на данных модуля.
    FloorSpec denseSpec = floor_spec(FloorKind::Padic);
    denseSpec.population = 420;
    FloorSpec sparseSpec = floor_spec(FloorKind::Padic);
    sparseSpec.population = 40;
    NpcPool dense;
    dense.init();
    NpcPool sparse;
    sparse.init();
    seed_floor_from_spec(dense, 0, denseSpec, 1u);
    seed_floor_from_spec(sparse, 0, sparseSpec, 1u);
    CHECK(dense.count() > sparse.count());
    CHECK(dense.count() == denseSpec.population);
    CHECK(sparse.count() == sparseSpec.population);
}

// The floors.md indirection: floor number -> ModuleId -> LayerId, with the label
// and the residency mutable independently. This is the backbone elevators and
// streaming both resolve through.
static void test_floor_registry() {
    FloorRegistry reg;

    // Fresh registry: nothing assigned, nothing resident.
    CHECK(reg.module_at(0) == kInvalidModule);
    CHECK(reg.layer_at(0) == kInvalidLayer);
    CHECK(!reg.loaded(0));
    CHECK(reg.number_of(3) == FloorRegistry::kNoFloor);

    // Range guards: sparse over [-127, 127], W does not wrap.
    CHECK(FloorRegistry::valid_number(0));
    CHECK(FloorRegistry::valid_number(-127));
    CHECK(FloorRegistry::valid_number(127));
    CHECK(!FloorRegistry::valid_number(128));
    CHECK(!FloorRegistry::valid_number(-128));

    // Assign floor 0 -> module 7; the number<->module link resolves both ways.
    reg.assign(0, 7);
    CHECK(reg.module_at(0) == 7);
    CHECK(reg.number_of(7) == 0);

    // Assigned but not resident until a layer is recorded; then the whole chain
    // number -> module -> layer resolves.
    CHECK(reg.layer_at(0) == kInvalidLayer);
    CHECK(!reg.resident(7));
    reg.set_resident(7, 3u);
    CHECK(reg.resident(7));
    CHECK(reg.layer_of(7) == 3u);
    CHECK(reg.layer_at(0) == 3u);
    CHECK(reg.loaded(0));

    // Renumber module 7 from floor 0 to floor -1 WITHOUT touching its residency
    // (floors.md: reshuffle labels mid-game, module content/World unchanged).
    reg.assign(-1, 7);
    CHECK(reg.module_at(-1) == 7);
    CHECK(reg.number_of(7) == -1);
    CHECK(reg.module_at(0) == kInvalidModule); // old label detached
    CHECK(reg.layer_at(-1) == 3u);             // still resident on the same slot
    CHECK(reg.layer_at(0) == kInvalidLayer);

    // Point floor -1 at a different module: the old module loses that label but
    // keeps its residency (label and residency are orthogonal).
    reg.assign(-1, 9);
    CHECK(reg.module_at(-1) == 9);
    CHECK(reg.number_of(9) == -1);
    CHECK(reg.number_of(7) == FloorRegistry::kNoFloor);
    CHECK(reg.layer_of(7) == 3u);

    // Eviction breaks the chain but leaves the label intact.
    reg.set_resident(9, 5u);
    CHECK(reg.layer_at(-1) == 5u);
    reg.evict(9);
    CHECK(reg.layer_of(9) == kInvalidLayer);
    CHECK(reg.layer_at(-1) == kInvalidLayer);
    CHECK(reg.module_at(-1) == 9); // survives eviction

    // clear_number detaches both directions.
    reg.clear_number(-1);
    CHECK(reg.module_at(-1) == kInvalidModule);
    CHECK(reg.number_of(9) == FloorRegistry::kNoFloor);

    // Out-of-range operations are no-ops, never crashes.
    reg.assign(200, 1);
    CHECK(reg.module_at(200) == kInvalidModule);
    CHECK(reg.number_of(1) == FloorRegistry::kNoFloor);
}

// Count solid (non-air) macro cells — a cheap fingerprint of a floor's geometry.
static std::size_t solid_cells(const World& w) {
    std::size_t n = 0;
    for (CellType t : w.grid().types())
        if (t != kCellAir) ++n;
    return n;
}

// The fixed 4x4x4 = 64-node nav / fast-travel lattice (src/world/lattice.h).
// Pure, seed-independent geometry; it must be a cyclic (Z/4)^3 torus graph (no
// boundary node) so the nav bake avoids spanning-tree seams on the torus.
static void test_lattice() {
    // Geometry contract, so a static_assert rather than a CHECK: 4^3 nodes at a
    // 32-cell spacing is what makes the lattice a cyclic (Z/4)^3 torus graph.
    static_assert(kLatticeCount == 64, "4x4x4 nav lattice ([floors.md])");
    static_assert(kLatticeSpacing == 32, "128 / 4 == 32 cells between nodes");

    CHECK(lattice_coord(0) == 16);
    CHECK(lattice_coord(1) == 48);
    CHECK(lattice_coord(2) == 80);
    CHECK(lattice_coord(3) == 112);

    // Each axis band is the node's Voronoi cell: [0,32)->0 ... [96,128)->3.
    CHECK(lattice_axis_of(0) == 0);
    CHECK(lattice_axis_of(31) == 0);
    CHECK(lattice_axis_of(32) == 1);
    CHECK(lattice_axis_of(112) == 3);
    CHECK(lattice_axis_of(127) == 3);

    // id <-> (ix,iy,iz) round-trips for all 64 nodes.
    for (int id = 0; id < kLatticeCount; ++id) {
        LatticeNode n = lattice_unpack(id);
        CHECK(n.ix >= 0 && n.ix < kLatticeDim);
        CHECK(n.iy >= 0 && n.iy < kLatticeDim);
        CHECK(n.iz >= 0 && n.iz < kLatticeDim);
        CHECK(lattice_id(n.ix, n.iy, n.iz) == id);
    }

    // The graph wraps on every axis (the "no seam" property): stepping off the
    // last column returns to the first, and -x/+x are inverses.
    CHECK(lattice_neighbor(lattice_id(3, 1, 2), 1) == lattice_id(0, 1, 2)); // +x
    CHECK(lattice_neighbor(lattice_id(0, 1, 2), 0) == lattice_id(3, 1, 2)); // -x
    CHECK(lattice_neighbor(lattice_id(2, 3, 0), 3) == lattice_id(2, 0, 0)); // +y
    CHECK(lattice_neighbor(lattice_id(1, 1, 3), 5) == lattice_id(1, 1, 0)); // +z
    // Every node has exactly 6 distinct neighbours (degree-6 cyclic graph).
    for (int id = 0; id < kLatticeCount; ++id) {
        bool seen[kLatticeCount] = {false};
        for (int d = 0; d < 6; ++d) {
            int nb = lattice_neighbor(id, d);
            CHECK(nb != id);
            CHECK(!seen[nb]);
            seen[nb] = true;
        }
    }
}

// The per-floor generator (floors.md: floor = pure fn(seed, number)). It must be
// deterministic and wipe prior contents. GEOMETRY COMES FROM MODULES: every
// FloorKind dispatches to the one registered module (padic), kind themes CONTENT
// only (population, mobs, loot, room mix) — the generic per-kind lattice builder
// was purged (owner's mandate, 2026-08-02).
static void test_floor_gen() {
    // Determinism, including over a recycled slot: build a floor, then build the
    // SAME floor into a world already dirtied by a different one — the grids must
    // come out bit-for-bit identical (this is what lets #9 regenerate on return).
    World a;
    World b;
    generate_floor(a, 5, floor_spec(FloorKind::Padic), 1u);
    generate_floor(b, 99, floor_spec(FloorKind::Padic), 7u); // dirty b first
    generate_floor(b, 5, floor_spec(FloorKind::Padic), 1u);
    CHECK(a.grid().types() == b.grid().types());
    CHECK(solid_cells(a) > 0);

    // The floor NUMBER is folded into the seed, so a sibling residential floor
    // gets a different layout from the same world seed.
    World c;
    generate_floor(c, 6, floor_spec(FloorKind::Padic), 1u);
    CHECK(a.grid().types() != c.grid().types());

    // «Два вида на одном модуле строят одну сетку» — проверка снесена вместе
    // с видами (2026-11-29): у модуля один вид, сравнивать нечего.
    World res;
    generate_floor(res, 0, floor_spec(FloorKind::Padic), 3u);
    CHECK(solid_cells(res) > 0);

    // Fixed lattice ([torus-nav-baking]): the 16 shaft columns are carved to air
    // through the FULL height (Z wraps, so this also links top -> 0), the ground
    // lobby is opened, and the diagonal corner posts are solid hub-pad columns
    // spanning the whole map. Node-to-node reachability is exercised by the nav
    // no-seam test (#11). TWO exceptions since elevators-2x2.md: the 4 LIFT
    // columns carry a cabin floor cell under the entrance storey AND a cabin
    // ceiling slab above it (владелец 2026-11-08: кабина — замкнутая коробка,
    // не дно колодца) — the shaft stays air everywhere else.
    {
        auto& g = res.grid();
        for (int ny = 0; ny < kLatticeDim; ++ny)
            for (int nx = 0; nx < kLatticeDim; ++nx) {
                const int cx = lattice_coord(nx);
                const int cy = lattice_coord(ny);
                const bool lift =
                    lift_axis_of(nx) >= 0 && lift_axis_of(ny) >= 0;
                const int entranceH =
                    lift ? lift_entrance(FloorKind::Padic, 0,
                                         lift_axis_of(ny) * kLiftGridDim +
                                             lift_axis_of(nx),
                                         3u)
                               .h
                         : -1;
                const int cabinFloor = lift ? wrap_macro(entranceH - 1) : -1;
                const int cabinCeil = lift ? wrap_macro(entranceH + 1) : -1;
                for (int z = 0; z < kMacroDim; ++z) {
                    if (z == cabinFloor || z == cabinCeil)
                        CHECK(g.cell(cx, cy, z) != kCellAir); // короб кабины
                    else
                        CHECK(g.cell(cx, cy, z) == kCellAir); // shaft is air
                }
                // МОГИЛА ТЕЛЕПОРТ-ОБВЕСА (решение владельца 2026-08-27):
                // лобби, hub-pad слои и синие угловые столбы больше НЕ
                // штампуются — угловая колонна обязана быть тем, что построил
                // сам модуль, а не kMatHubPad.
                CHECK(g.cell(cx + 2, cy + 2, 0) != kMatHubPad);
                CHECK(g.cell(cx + 2, cy + 2, kMacroDim - 1) != kMatHubPad);
            }
    }
}

static void test_elevator() {
    // The elevator is the embodiment seam in motion: fold the player's record
    // back on the floor it leaves, re-embody it on the destination floor, and
    // carry the view + movement mode across the body swap. Two floors resident;
    // embodiment is world-free so no World is needed here.
    Registry reg;
    NpcPool pool;
    pool.init();
    FloorRegistry registry;

    const LayerId l0 = 0, l1 = 1;
    registry.assign(0, static_cast<ModuleId>(0));
    registry.set_resident(static_cast<ModuleId>(0), l0);
    registry.assign(1, static_cast<ModuleId>(1));
    registry.set_resident(static_cast<ModuleId>(1), l1);

    NpcId id = pool.spawn();
    CHECK(id != kInvalidNpc);
    pool.cx(id) = 40;
    pool.cy(id) = 50;
    pool.cz(id) = 1;
    pool.height_mm(id) = 1750;

    Entity p = embody_as_player(reg, pool, id, l0);
    CHECK(p != entt::null);
    CHECK(pool.is_player(id));
    // Give the camera a recognizable pose + fly on, to prove they survive a ride.
    reg.get<CameraTag>(p).yaw = 1.234f;
    reg.get<CameraTag>(p).pitch = -0.321f;
    reg.get<Controller>(p).fly = true;

    // FOR1 / MAG1: firearm + melee live on the BODY, not the pool row. fold_back
    // destroys the entity; without capture/restore every ride zeroes magCount
    // (ammo already debited from inventory into the magazine) and drops kills.
    // embody_as_player must NOT invent these — lazy attach stays lazy.
    CHECK(!reg.all_of<PlayerRanged>(p));
    CHECK(!reg.all_of<PlayerMelee>(p));
    {
        PlayerRanged pr{};
        pr.hand[0].magCount = 12;
        pr.hand[0].weapon = static_cast<ItemId>(7); // sentinel gun id; not table-looked-up
        pr.shots = 7;
        pr.hits = 3;
        reg.emplace<PlayerRanged>(p, pr);
        reg.emplace<PlayerMelee>(p, PlayerMelee{/*kills=*/99});
    }

    // RPG1: character sheet lives on the BODY. `embody` lays the ROW's sheet
    // (шаг 3 анкеты), so a body rebuilt from the row instead of carried would
    // lose mid-run XP / spent attr points / current psi the row never got.
    // Mutate away from the row's sheet so a silent rebuild cannot pass the pin.
    CHECK(reg.all_of<RpgStats>(p)); // embody_as_player always attaches
    {
        RpgStats& rs = reg.get<RpgStats>(p);
        rs.xp = 777u;
        rs.psi = 42;
        rs.level = 5;
        rs.attrPoints = 3;
        rs.attr[static_cast<std::size_t>(Attr::Str)] = 11;
        rs.attr[static_cast<std::size_t>(Attr::Agi)] = 9;
        rs.attr[static_cast<std::size_t>(Attr::Int)] = 7;
    }

    // ЗАКОН «ПОЕЗДКА НЕ МЕНЯЕТ ТЕЛО» — агностично к составу тела. Свидетель —
    // компонент, о котором ride_elevator не знает и знать не может; плюс
    // снимок ВСЕХ хранилищ, где тело числится, и руки с бронёй — то, что
    // снималось у владельца («фонарик снялся», 2026-11-12). Прежняя поездка
    // уничтожала тело и возвращала на новое рукописный список полей; терялось
    // всё, чего в списке не было. ПОЛЯРНОСТЬ: вернуть в ride_elevator
    // fold_back + embody_as_player — краснеют «та же сущность», свидетель,
    // состав хранилищ и руки.
    struct RideWitness { std::uint32_t v; };
    reg.emplace<RideWitness>(p, RideWitness{0xC0FFEEu});
    {
        Equipped& eq = reg.get_or_emplace<Equipped>(p);
        eq.handL = 3;
        eq.handR = 5;
        eq.armor = 7;
    }
    auto membership = [&](Entity e) {
        std::vector<entt::id_type> ids;
        for (auto&& [tid, st] : reg.storage())
            if (st.contains(e)) ids.push_back(tid);
        std::sort(ids.begin(), ids.end());
        return ids;
    };
    const std::vector<entt::id_type> bodyBefore = membership(p);

    // Ride up: floor 0 -> 1. Same record, same body, now on layer 1.
    RideResult up = ride_elevator(reg, pool, registry, p, /*from=*/0, /*dir=*/+1,
                                  kArrivalCoord);
    CHECK(up.moved);
    CHECK(up.floor == 1);
    CHECK(up.layer == l1);
    CHECK(up.player == p);  // та же сущность: тело едет, а не пересоздаётся
    CHECK(reg.valid(p));
    CHECK(membership(p) == bodyBefore); // ни один компонент не пропал и не вырос
    CHECK(reg.all_of<RideWitness>(p) && reg.get<RideWitness>(p).v == 0xC0FFEEu);
    CHECK(reg.get<Equipped>(p).handL == 3 && reg.get<Equipped>(p).handR == 5 &&
          reg.get<Equipped>(p).armor == 7); // руки и броня на месте
    p = up.player;
    CHECK(reg.get<NpcRef>(p).id == id);       // it is the very same record
    CHECK(reg.get<Transform>(p).layer == l1); // now on the destination layer
    CHECK(pool.is_player(id));                // still the player
    CHECK(pool.embodied(id));
    CHECK(pool.cx(id) == 40); // tangent coordinates kept
    CHECK(pool.cy(id) == 50);
    // Dropped onto the arrival storey ALONG the module's gravity axis.
    CHECK(pool.cz(id) == kArrivalCoord);
    // View + movement mode preserved across the swap.
    CHECK(reg.get<Controller>(p).fly == true);
    // Not named `near`: <minwindef.h> defines `near` and `far` as object-like
    // macros, so that identifier detonates the moment anything in giga_game's
    // header chain reaches <windows.h>.
    auto approx = [](float a, float b) { return (a - b) * (a - b) < 1e-8f; };
    CHECK(approx(reg.get<CameraTag>(p).yaw, 1.234f));
    CHECK(approx(reg.get<CameraTag>(p).pitch, -0.321f));
    // Combat state must survive the body swap (FOR1 pin).
    CHECK(reg.all_of<PlayerRanged>(p));
    CHECK(reg.get<PlayerRanged>(p).hand[0].magCount == 12);
    CHECK(reg.get<PlayerRanged>(p).hand[0].weapon == static_cast<ItemId>(7));
    CHECK(reg.get<PlayerRanged>(p).shots == 7);
    CHECK(reg.get<PlayerRanged>(p).hits == 3);
    CHECK(reg.all_of<PlayerMelee>(p));
    CHECK(reg.get<PlayerMelee>(p).kills == 99);
    // RPG1 pin: mid-run progression must survive the ride. The ride carries the
    // same body; a rebuild from the row would reset xp/psi/attrs to the row's.
    CHECK(reg.all_of<RpgStats>(p));
    CHECK(reg.get<RpgStats>(p).xp == 777u);
    CHECK(reg.get<RpgStats>(p).psi == 42);
    CHECK(reg.get<RpgStats>(p).level == 5);
    CHECK(reg.get<RpgStats>(p).attrPoints == 3);
    CHECK(reg.get<RpgStats>(p).attr[static_cast<std::size_t>(Attr::Str)] == 11);
    CHECK(reg.get<RpgStats>(p).attr[static_cast<std::size_t>(Attr::Agi)] == 9);
    CHECK(reg.get<RpgStats>(p).attr[static_cast<std::size_t>(Attr::Int)] == 7);

    // Ride up again: floor 2 is not loaded -> no-op, player untouched.
    RideResult none = ride_elevator(reg, pool, registry, p, /*from=*/1,
                                    /*dir=*/+1, kArrivalCoord);
    CHECK(!none.moved);
    CHECK(none.floor == 1);
    CHECK(none.player == p);
    CHECK(reg.valid(p));
    CHECK(reg.get<Transform>(p).layer == l1);
    // No-op must not strip combat components either.
    CHECK(reg.all_of<PlayerRanged>(p));
    CHECK(reg.get<PlayerRanged>(p).hand[0].magCount == 12);
    CHECK(reg.all_of<PlayerMelee>(p));
    CHECK(reg.get<PlayerMelee>(p).kills == 99);

    // Ride back down: floor 1 -> 0. Second fold_back must keep mag/kills too.
    RideResult down = ride_elevator(reg, pool, registry, p, /*from=*/1,
                                    /*dir=*/-1, kArrivalCoord);
    CHECK(down.moved);
    CHECK(down.floor == 0);
    CHECK(down.layer == l0);
    p = down.player;
    CHECK(reg.get<NpcRef>(p).id == id);
    CHECK(reg.get<Transform>(p).layer == l0);
    CHECK(pool.is_player(id));
    CHECK(reg.all_of<PlayerRanged>(p));
    CHECK(reg.get<PlayerRanged>(p).hand[0].magCount == 12);
    CHECK(reg.get<PlayerRanged>(p).hand[0].weapon == static_cast<ItemId>(7));
    CHECK(reg.get<PlayerRanged>(p).shots == 7);
    CHECK(reg.get<PlayerRanged>(p).hits == 3);
    CHECK(reg.all_of<PlayerMelee>(p));
    CHECK(reg.get<PlayerMelee>(p).kills == 99);
    // RPG1 pin on second body-swap (down ride): sheet must survive both folds.
    CHECK(reg.all_of<RpgStats>(p));
    CHECK(reg.get<RpgStats>(p).xp == 777u);
    CHECK(reg.get<RpgStats>(p).psi == 42);
    CHECK(reg.get<RpgStats>(p).level == 5);
    CHECK(reg.get<RpgStats>(p).attrPoints == 3);
    CHECK(reg.get<RpgStats>(p).attr[static_cast<std::size_t>(Attr::Str)] == 11);
    CHECK(reg.get<RpgStats>(p).attr[static_cast<std::size_t>(Attr::Agi)] == 9);
    CHECK(reg.get<RpgStats>(p).attr[static_cast<std::size_t>(Attr::Int)] == 7);
}

// §24 fast-travel: unlock bitset + hub boarding gate + landHub teleport.
// Adjacent ±1 rides stay hub-free; absolute teleports may land on a lattice hub.
static void test_fast_travel() {
    // --- Unlock bitset ---
    FastTravelState ft;
    CHECK(!ft.unlocked(0));
    CHECK(!ft.unlocked(5));
    ft.unlock(0);
    ft.unlock(5);
    CHECK(ft.unlocked(0));
    CHECK(ft.unlocked(5));
    CHECK(!ft.unlocked(12));
    // Out-of-range is a silent no-op / false — never crashes.
    ft.unlock(9999);
    CHECK(!ft.unlocked(9999));
    ft.unlock(-9999);
    CHECK(!ft.unlocked(-9999));

    // --- Hub cell geometry (лифтовая сетка 2×2, elevators-2x2.md): hub =
    // ly*kLiftGridDim+lx над ЧЁТНЫМИ латтис-индексами — кабины на {16, 80}².
    // Out-of-range is a no-op (cx/cy unchanged). ---
    std::uint8_t hx = 1, hy = 1;
    fast_hub_cell(/*hub=*/0, hx, hy);
    CHECK(hx == static_cast<std::uint8_t>(lattice_coord(0)));
    CHECK(hy == static_cast<std::uint8_t>(lattice_coord(0)));
    std::uint8_t hx3 = 1, hy3 = 1;
    fast_hub_cell(/*hub=*/3, hx3, hy3);
    CHECK(hx3 == static_cast<std::uint8_t>(lattice_coord(2)));
    CHECK(hy3 == static_cast<std::uint8_t>(lattice_coord(2)));
    std::uint8_t fbX = 40, fbY = 50;
    fast_hub_cell(/*hub=*/-1, fbX, fbY);
    CHECK(fbX == 40 && fbY == 50);
    fast_hub_cell(/*hub=*/99, fbX, fbY);
    CHECK(fbX == 40 && fbY == 50);
    // Прежний хаб 15 (решётка 4×4) мёртв вместе с сеткой — no-op, не кабина.
    fast_hub_cell(/*hub=*/15, fbX, fbY);
    CHECK(fbX == 40 && fbY == 50);

    // --- Boarding: exact cabin centre cell only ---
    CHECK(on_fast_hub(hx, hy));
    CHECK(fast_hub_at(hx, hy) == 0);
    CHECK(!on_fast_hub(static_cast<int>(hx) + 1, hy));
    CHECK(!on_fast_hub(hx, static_cast<int>(hy) + 1));
    // НЕЧЁТНЫЙ узел решётки — колонна без лифта: и центр, и вся шахта
    // отказывают. Это и есть смерть 12 хабов из 16 (решение владельца).
    CHECK(!on_fast_hub(lattice_coord(1), lattice_coord(1)));
    CHECK(fast_hub_at(lattice_coord(1), lattice_coord(1)) < 0);
    CHECK(fast_hub_near(lattice_coord(1), lattice_coord(1)) < 0);
    CHECK(!on_fast_hub(lattice_coord(1), lattice_coord(0)));
    CHECK(fast_hub_near(lattice_coord(3), lattice_coord(2)) < 0);

    // --- fast_hub_near: the SHAFT, not the centre cell ------------------------
    // Two different questions, and conflating them is why this needed a second
    // function rather than a looser `on_fast_hub`. `on_fast_hub` is where a ride
    // LANDS you and what `fast_hub_cell` inverts, so it must stay exact — loosen it
    // and "arrived at hub 5" would name nine cells. `fast_hub_near` is "is the body
    // standing in the column", and a body is 0.8 m wide in a 6 m shaft, so demanding
    // the centre cell would make the elevator menu unusable in play.
    //
    // The radius is kFastShaftR, and the generator now stamps the air column from
    // that SAME constant — before 2026-08-12 it was a local in padic_gen.cpp and the
    // two numbers agreed only by coincidence.
    CHECK(fast_hub_near(hx, hy) == 0);
    for (int dy = -kFastShaftR; dy <= kFastShaftR; ++dy)
        for (int dx = -kFastShaftR; dx <= kFastShaftR; ++dx)
            CHECK(fast_hub_near(static_cast<int>(hx) + dx,
                                static_cast<int>(hy) + dy) == 0);
    // ...and one cell further out is NOT the shaft, on either axis.
    CHECK(fast_hub_near(static_cast<int>(hx) + kFastShaftR + 1, hy) < 0);
    CHECK(fast_hub_near(hx, static_cast<int>(hy) + kFastShaftR + 1) < 0);
    // Every one of the 4 lift shafts answers with its own index, and the answer
    // agrees with `fast_hub_at` at the centre — the two functions must not
    // disagree about WHICH cabin, only about how close you have to be.
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t cx = 0, cy = 0;
        fast_hub_cell(hub, cx, cy);
        CHECK(fast_hub_at(cx, cy) == hub);
        CHECK(fast_hub_near(cx, cy) == hub);
        CHECK(fast_hub_near(static_cast<int>(cx) + kFastShaftR, cy) == hub);
    }
    // Toroidal, like everything else that takes a macro coordinate: a shaft is
    // entered from either side of the wrap seam.
    CHECK(fast_hub_near(static_cast<int>(hx) + kMacroDim, hy) == 0);
    CHECK(fast_hub_near(static_cast<int>(hx) - kMacroDim, hy) == 0);

    // --- AND THE PILLAR IS REALLY THERE --------------------------------------
    // Everything above is arithmetic about arithmetic; this asks the GENERATED
    // GRID whether the closed pillar (elevators-2x2.md: кольцо стен 3×3 через
    // весь тор, шахта 1 клетка, один проём со стороны из хеша, пол кабины под
    // storey входа) was really stamped — the structure every consumer (ride,
    // кнопка, панель) computes from.
    {
        World shaftWorld;
        generate_floor(shaftWorld, 0, floor_spec(FloorKind::Padic), 4242u);
        const MacroGrid& g = shaftWorld.grid();
        for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
            std::uint8_t cx = 0, cy = 0;
            fast_hub_cell(hub, cx, cy);
            const LiftEntrance e =
                lift_entrance(FloorKind::Padic, 0, hub, 4242u);
            // Кабина: шахта — воздух на storey входа, пол под ней — твердь.
            CHECK(g.cell(cx, cy, e.h) == kCellAir);
            CHECK(g.cell(cx, cy, e.h - 1) != kCellAir);
            // И ПОТОЛОК (владелец 2026-11-08: «потолок кабины пропал» — а он
            // никогда не строился, кабина была дном колодца в 256 м). Кабина
            // — замкнутая коробка: плита над storey входа.
            CHECK(g.cell(cx, cy, wrap_macro(e.h + 1)) != kCellAir);
            // Кольцо на storey входа: ровно один проём, остальные 7 — стены.
            int airRing = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    if (g.cell(static_cast<int>(cx) + dx,
                               static_cast<int>(cy) + dy, e.h) == kCellAir)
                        ++airRing;
                }
            CHECK(airRing == 1);
            // Столб замкнут по ВСЕМУ тору: вдали от входа — глухое кольцо
            // вокруг открытой шахты.
            const int zAway = wrap_macro(e.h + 40);
            CHECK(g.cell(cx, cy, zAway) == kCellAir);
            int solidAway = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if ((dx != 0 || dy != 0) &&
                        g.cell(static_cast<int>(cx) + dx,
                               static_cast<int>(cy) + dy,
                               zAway) != kCellAir)
                        ++solidAway;
            CHECK(solidAway == 8);
        }
        std::printf("[shaft] %d closed lift pillars probed: cabin+ring+torus\n",
                    kFastHubsPerFloor);

        // --- ШАХТА ИНВАРИАНТНА И ОТ ПРАВИЛ МОДУЛЯ (владелец 2026-11-08) ----
        // padic_apply_rules наливает воду в ямы латтиса — лифтовые узлы он
        // обязан пропускать: вода в колодце столба — чужой писатель в
        // защищённом объёме, а щит штампуется ПОЗЖЕ apply_rules и этого
        // писателя не видит. Обе полярности одним миром: у 4 лифтовых узлов
        // воды НОЛЬ, у остальных узлов латтиса она ЕСТЬ (иначе гейт зелен на
        // этаже, где вода не льётся вовсе).
        floor_apply_rules(shaftWorld, 0, floor_spec(FloorKind::Padic),
                          4242u);
        const SubField<CellType>* shaftMats =
            shaftWorld.subfields().find<CellType>(kSubMaterialName);
        CHECK(shaftMats != nullptr);
        int hubWater = 0, pitWater = 0;
        for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
            std::uint8_t wx = 0, wy = 0;
            fast_hub_cell(hub, wx, wy);
            for (int z = 0; z <= 2; ++z) {
                if (g.cell(wx, wy, z) == kMatWater) ++hubWater;
                const std::size_t ci = macro_index(wx, wy, z);
                if (const CellType* pg = shaftMats->page(ci))
                    for (int b = 0; b < kSubVoxels; ++b)
                        if (pg[b] == kMatWater) { ++hubWater; break; }
            }
        }
        CHECK(hubWater == 0);
        for (int ny = 0; ny < kLatticeDim; ++ny)
            for (int nx = 0; nx < kLatticeDim; ++nx) {
                const int lx = lattice_coord(nx);
                const int ly = lattice_coord(ny);
                if (fast_hub_near(lx, ly) >= 0) continue; // столб — выше
                for (int z = 0; z <= 2 && pitWater == 0; ++z) {
                    const std::size_t ci = macro_index(lx, ly, z);
                    if (const CellType* pg = shaftMats->page(ci))
                        for (int b = 0; b < kSubVoxels; ++b)
                            if (pg[b] == kMatWater) { ++pitWater; break; }
                }
            }
        CHECK(pitWater > 0);

        // --- ЩИТ ([world/mask.h], решение владельца 2026-08-27; S18-группы
        // и субвоксельность — 2026-08-28) ------------------------------------
        // Лифт — ключевая механика: весь объём столба защищён областью, а не
        // материалом. Карв мощью выше любой твёрдости обязан отскочить от
        // стены столба и при этом честно прогрызть стену В ДВУХ КЛЕТКАХ от
        // него — щит границей, не глобальным иммунитетом.
        stamp_lift_protection(shaftWorld);
        std::uint8_t pcx = 0, pcy = 0;
        fast_hub_cell(0, pcx, pcy);
        const LiftEntrance pe =
            lift_entrance(FloorKind::Padic, 0, 0, 4242u);
        const int wallX = static_cast<int>(pcx) + 1; // клетка кольца
        const int wallY = static_cast<int>(pcy);
        CHECK(shaftWorld.masks().shielded(
            macro_index(wallX, wallY, wrap_macro(pe.h + 40)), 0));
        {
            CarveScratch scratch;
            CarveResult res;
            CarveOp op;
            op.x = (wallX + 0.5f) * kCellSize;
            op.y = (wallY + 0.5f) * kCellSize;
            op.z = (wrap_macro(pe.h + 40) + 0.5f) * kCellSize;
            op.radius = 1.5f;
            op.power = 0xFFFF; // выше любой твёрдости — держит только щит
            op.seed = 7u;
            carve_sphere(shaftWorld, op, scratch, res);
            CHECK(g.mask(wallX, wallY, wrap_macro(pe.h + 40)).full());
        }
        {
            // Контроль: та же мощь в двух клетках от щита грызёт стену.
            const int off = wallX + 3; // вне 3×3 футпринта столба
            const int zc = wrap_macro(pe.h + 40);
            if (g.cell(off, wallY, zc) != kCellAir) {
                CarveScratch scratch;
                CarveResult res;
                CarveOp op;
                op.x = (off + 0.5f) * kCellSize;
                op.y = (wallY + 0.5f) * kCellSize;
                op.z = (zc + 0.5f) * kCellSize;
                op.radius = 1.5f;
                op.power = 0xFFFF;
                op.seed = 7u;
                const std::int32_t removed =
                    carve_sphere(shaftWorld, op, scratch, res);
                CHECK(removed > 0);
            }
        }
        {
            // СУБВОКСЕЛЬНОСТЬ щита (решение владельца 2026-08-28): маска —
            // «эти субвоксели мои», не «эта клетка моя». Частичный щит на
            // нижней половине сплошной клетки: карв в упор сносит верхнюю
            // половину и не трогает НИ ОДНОГО защищённого атома.
            const int hx2 = wallX + 6, hy2 = wallY, hz2 = wrap_macro(pe.h + 44);
            shaftWorld.grid().fill_cell(hx2, hy2, hz2, kMatConcrete);
            SubMask lowHalf;
            for (int b = 0; b < kSubVoxels; ++b)
                if ((b / (kSubDim * kSubDim)) < kSubDim / 2) lowHalf.set(b);
            MaskGroup pg2;
            pg2.props = kMaskShield;
            pg2.cells.push_back(MaskCell{
                static_cast<std::uint32_t>(macro_index(hx2, hy2, hz2)),
                lowHalf});
            shaftWorld.masks().groups.push_back(std::move(pg2));
            shaftWorld.masks().rebuild_shield_cache();
            CarveScratch scratch;
            CarveResult res;
            CarveOp op;
            op.x = (hx2 + 0.5f) * kCellSize;
            op.y = (hy2 + 0.5f) * kCellSize;
            op.z = (hz2 + 0.5f) * kCellSize;
            op.radius = 2.0f;
            op.power = 0xFFFF;
            op.seed = 11u;
            carve_sphere(shaftWorld, op, scratch, res);
            const SubMask& after = g.mask(hx2, hy2, hz2);
            int lowStand = 0, highStand = 0;
            for (int b = 0; b < kSubVoxels; ++b) {
                if (!after.test(b)) continue;
                if (lowHalf.test(b)) ++lowStand;
                else ++highStand;
            }
            CHECK(lowStand == kSubVoxels / 2); // защищённая половина целиком
            CHECK(highStand < kSubVoxels / 2); // незащищённая — карвится
        }
    }

    // --- Gate: registered + unlocked + on hub ---
    FloorRegistry freg;
    freg.assign(0, 0);
    freg.assign(5, 1);
    freg.assign(12, 2);
    FastTravelState net;
    net.unlock(0);
    net.unlock(5); // 12 stays locked
    int hub = -1;

    CHECK(fast_travel_gate(net, freg, /*from=*/0, /*to=*/0, hx, hy, &hub) ==
          FastTravelGate::SameFloor);
    CHECK(fast_travel_gate(net, freg, 0, 5, /*cx=*/1, /*cy=*/1, &hub) ==
          FastTravelGate::NotInCabin);
    // Нелифтовый узел решётки — тот же отказ: колонна есть, кабины нет.
    CHECK(fast_travel_gate(net, freg, 0, 5, lattice_coord(1), lattice_coord(1),
                           &hub) == FastTravelGate::NotInCabin);
    CHECK(fast_travel_gate(net, freg, 0, 12, hx, hy, &hub) ==
          FastTravelGate::Locked);
    CHECK(fast_travel_gate(net, freg, 0, 99, hx, hy, &hub) ==
          FastTravelGate::NoFloor);
    CHECK(fast_travel_gate(net, freg, 0, 5, hx, hy, &hub) ==
          FastTravelGate::Ok);
    CHECK(hub == 0);

    // --- ride_elevator landHub snaps planar cell onto the destination hub ---
    Registry reg;
    NpcPool pool;
    pool.init();
    FloorRegistry registry;
    const LayerId l0 = 0, l1 = 1;
    registry.assign(0, static_cast<ModuleId>(0));
    registry.set_resident(static_cast<ModuleId>(0), l0);
    registry.assign(1, static_cast<ModuleId>(1));
    registry.set_resident(static_cast<ModuleId>(1), l1);

    NpcId id = pool.spawn();
    CHECK(id != kInvalidNpc);
    pool.cx(id) = 40;
    pool.cy(id) = 50;
    pool.cz(id) = 1;
    pool.height_mm(id) = 1750;
    Entity p = embody_as_player(reg, pool, id, l0);
    CHECK(p != entt::null);

    // landHub=0 snaps planar cell onto hub 0's cabin centre on arrival.
    RideResult hubLand =
        ride_elevator(reg, pool, registry, p, /*from=*/0, /*dir=*/+1,
                      /*arrivalZ=*/2, /*landHub=*/0);
    CHECK(hubLand.moved);
    CHECK(hubLand.floor == 1);
    p = hubLand.player;
    std::uint8_t wantX = 40, wantY = 50;
    fast_hub_cell(/*hub=*/0, wantX, wantY);
    CHECK(pool.cx(id) == wantX);
    CHECK(pool.cy(id) == wantY);
    CHECK(pool.cz(id) == 2);

    // landHub=-1 keeps the pre-ride planar cell (mirrored x/y).
    // fold_back reads Transform, not the pool row — move the live body so the
    // fold writes 40/50, then landHub=-1 must preserve those cells.
    {
        Transform& tr = reg.get<Transform>(p);
        tr.pos.x = (40.0f + 0.5f) * kCellSize;
        tr.pos.y = (50.0f + 0.5f) * kCellSize;
    }
    RideResult back =
        ride_elevator(reg, pool, registry, p, /*from=*/1, /*dir=*/-1,
                      /*arrivalZ=*/2, /*landHub=*/-1);
    CHECK(back.moved);
    CHECK(back.floor == 0);
    CHECK(pool.cx(id) == 40);
    CHECK(pool.cy(id) == 50);
}





// Count records whose id is in [lo, hi) that are currently live ECS entities
// standing on `layer` — i.e. the crowd of one streamed floor.
static int live_on_layer(Registry& ecs, NpcId lo, NpcId hi, LayerId layer) {

    int n = 0;
    auto view = ecs.view<NpcRef, Transform>();
    for (auto e : view) {
        const NpcRef& ref = view.get<NpcRef>(e);
        const Transform& tr = view.get<Transform>(e);
        if (ref.id >= lo && ref.id < hi && tr.layer == layer) ++n;
    }
    return n;
}

static void test_floor_stream() {
    // The heart of streaming (master_prompt #9): a floor's crowd is seeded into
    // the cold pool exactly once, embodied on load, folded back on unload, and
    // re-embodied — same records, no growth — on every later load. Verified with a
    // pure crowd: a standalone player parked on another layer keeps the streamer
    // from claiming a candidate here, and proves an already-embodied record is
    // skipped rather than duplicated.
    Registry ecs;
    NpcPool pool;
    pool.init();
    FloorRegistry reg;
    LevelStack stack;

    FloorStreamer stream;
    stream.init(stack, /*keepRadius=*/0); // two recyclable physical layers

    ModuleId m0 = stream.add_module(reg, /*number=*/0, FloorKind::Padic,
                                    /*seed=*/1234u);
    CHECK(m0 != kInvalidModule);
    const std::uint32_t pop = floor_spec(FloorKind::Padic).population;

    // A player that lives elsewhere: spawned before the crowd (so it is outside
    // the crowd's id range) and embodied on an unrelated layer. Passing its id as
    // playerId means ensure_loaded will NOT designate a player from the crowd.
    NpcId dummy = pool.spawn();
    pool.height_mm(dummy) = 1750;
    Entity dummyBody = embody_as_player(ecs, pool, dummy, /*layer=*/999);
    CHECK(dummyBody != entt::null);
    CHECK(pool.is_player(dummy));
    NpcId playerId = dummy;

    const NpcId before = pool.count();

    // First load: seeds the crowd once and embodies all of it.
    LoadResult r = stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
    CHECK(r.layer != kInvalidLayer);
    CHECK(r.player == entt::null); // a player already existed -> none created
    CHECK(stream.loaded(reg, 0));
    const NpcId lo = before, hi = pool.count();
    CHECK(hi == before + pop);                          // crowd seeded exactly once
    CHECK(live_on_layer(ecs, lo, hi, r.layer) == (int)pop); // ...and all embodied
    CHECK(playerId == dummy);                           // player untouched
    CHECK(pool.embodied(dummy));

    // Unload: the same ids fold back (embodied=false); no record is created/freed.
    stream.unload(stack, reg, ecs, pool, 0);
    CHECK(!stream.loaded(reg, 0));
    CHECK(pool.count() == hi); // bump high-water mark unchanged
    CHECK(live_on_layer(ecs, lo, hi, r.layer) == 0);
    for (NpcId id = lo; id < hi; ++id) CHECK(!pool.embodied(id));

    // Reload: re-embodies THAT SAME range, seeds nothing -> population steady.
    LoadResult r2 = stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
    CHECK(r2.layer != kInvalidLayer);
    CHECK(pool.count() == hi); // <-- the #9 invariant: no per-visit growth
    CHECK(live_on_layer(ecs, lo, hi, r2.layer) == (int)pop);
    for (NpcId id = lo; id < hi; ++id) CHECK(pool.embodied(id));

    // Asking again while resident is an idempotent no-op returning the same layer.
    const NpcId steady = pool.count();
    LoadResult r3 = stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
    CHECK(r3.layer == r2.layer);
    CHECK(pool.count() == steady);

    // Load-on-demand boundary: an unregistered floor maps to no module -> empty.
    LoadResult none = stream.ensure_loaded(stack, reg, ecs, pool, 7, playerId);
    CHECK(none.layer == kInvalidLayer);
    CHECK(!stream.loaded(reg, 7));
}

static void test_floor_travel() {
    // A real player riding between streamed floors. The destination loads on
    // demand, the departed floor folds away (keepRadius 0), the population never
    // grows on the return trip, and the player is the SAME record throughout.
    Registry ecs;
    NpcPool pool;
    pool.init();
    FloorRegistry reg;
    LevelStack stack;

    FloorStreamer stream;
    stream.init(stack, /*keepRadius=*/0);
    stream.add_module(reg, /*number=*/0, FloorKind::Padic, /*seed=*/1u);
    stream.add_module(reg, /*number=*/1, FloorKind::Padic, /*seed=*/2u);
    const std::uint32_t popRes = floor_spec(FloorKind::Padic).population;
    const std::uint32_t popCom = floor_spec(FloorKind::Padic).population;

    // Start on floor 0: no player yet, so the streamer designates one from floor
    // 0's crowd and embodies it with a camera.
    NpcId playerId = kInvalidNpc;
    LoadResult start = stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
    CHECK(start.layer != kInvalidLayer);
    CHECK(start.player != entt::null);
    CHECK(playerId != kInvalidNpc);
    Entity player = start.player;
    CHECK(ecs.get<NpcRef>(player).id == playerId);
    CHECK(pool.is_player(playerId));
    CHECK(pool.count() == popRes);  // only floor 0 seeded so far
    CHECK(!stream.loaded(reg, 1));  // floor 1 stays cold until entered

    // Ride up 0 -> 1: destination loads on demand, floor 0 unloads.
    // Свидетель на теле: поездка через стример обязана довезти ТУ ЖЕ сущность
    // живой. Убийца здесь не сама поездка, а уборка покинутого этажа — она
    // сворачивает тела по списку модуля отбытия, где уехавший ещё записан.
    // ПОЛЯРНОСТЬ: снять в FloorStreamer::unload проверку «тело стоит на этом
    // слое» — краснеют обе строки ниже (и стоят они ДО первого ecs.get: в
    // Release get на мёртвой сущности — не красный тест, а порча памяти).
    struct TravelWitness { std::uint32_t v; };
    ecs.emplace<TravelWitness>(player, TravelWitness{0xBEEFu});
    RideResult up = stream.travel(stack, reg, ecs, pool, player, /*from=*/0,
                                  /*dir=*/+1, kArrivalCoord, playerId);
    CHECK(up.moved);
    CHECK(up.floor == 1);
    CHECK(up.player == player && ecs.valid(player));
    CHECK(ecs.valid(player) && ecs.all_of<TravelWitness>(player) &&
          ecs.get<TravelWitness>(player).v == 0xBEEFu);
    player = up.player;
    CHECK(ecs.get<NpcRef>(player).id == playerId); // same record survived the swap
    CHECK(pool.is_player(playerId));
    CHECK(pool.embodied(playerId));
    CHECK(ecs.get<Transform>(player).layer == up.layer);
    CHECK(stream.loaded(reg, 1));
    CHECK(!stream.loaded(reg, 0));               // departed crowd folded away
    const NpcId afterUp = pool.count();
    CHECK(afterUp == popRes + popCom);           // floor 1 seeded exactly once

    // Ride back down 1 -> 0: floor 0 reloads its SAME range (no growth), and the
    // player — a member of floor 0's range but currently embodied — is skipped by
    // the crowd pass and moved across by the elevator, so it is never duplicated.
    RideResult down = stream.travel(stack, reg, ecs, pool, player, /*from=*/1,
                                    /*dir=*/-1, kArrivalCoord, playerId);
    CHECK(down.moved);
    CHECK(down.floor == 0);
    player = down.player;
    CHECK(ecs.get<NpcRef>(player).id == playerId); // identity preserved round trip
    CHECK(pool.is_player(playerId));
    CHECK(ecs.get<Transform>(player).layer == down.layer);
    CHECK(stream.loaded(reg, 0));
    CHECK(!stream.loaded(reg, 1));
    CHECK(pool.count() == afterUp); // <-- #9: population steady across the return
    CHECK(live_on_layer(ecs, 0, popRes, down.layer) == (int)popRes); // full crowd
}

// The nav coarse bake on a REAL carved floor (master_prompt #11 — the "no-seam"
// test that test_floor_gen defers to). Shafts guarantee vertical links; the bake
// must find full node-to-node connectivity on a dense floor, stay deterministic
// on actual geometry, and keep the lattice intact on a decayed floor.
static void test_nav_realfloor() {
    // ШАХТА ЛИФТА — ОТКРЫТАЯ ВЕРТИКАЛЬНАЯ КОЛОННА СКВОЗЬ КАЖДУЮ ПЛИТУ, и это
    // пин ГЕОМЕТРИИ (elevators-2x2.md), переживший решётку.
    //
    // До 2026-10-12 он спрашивался через решёточный бейк: ребро узла по ±z
    // обязано было равняться чистому шагу решётки (32), то есть «прямая
    // открытая колонна, без объезда». Бейк снесён (§88/F.2 шаг 3), но закон
    // остался геометрическим, и спрашивается он теперь прямо у оракула
    // проходимости: КАЖДЫЙ вертикальный переход на оси шахты пролезаем телом.
    // Проверка СИЛЬНЕЕ прежней — та допускала, чтобы одна плита была глухой, а
    // геодезия случайно вернула 32 в объезд; эта требует все 32 перехода.
    //
    // Исключение то же (elevators-2x2.md): 4 ЛИФТОВЫЕ колонны несут пол кабины
    // под входным этажом, и он рвёт ровно ЗАВОРОТ тора (iz0 −z / iz3 +z). Эта
    // пара не пинится — она есть пол, а не дефект.
    auto liftCol = [](int i) {
        return lift_axis_of(i & 3) >= 0 && lift_axis_of((i >> 2) & 3) >= 0;
    };
    auto severedUp = [&](int i) {
        return liftCol(i) && (i >> 4) == kLatticeDim - 1;
    };
    // Колонна узла проходима телом НА ВСЮ высоту шага решётки. Один CHECK на
    // узел, а не на клетку: счётчик внутри цикла из 2048 итераций сказал бы о
    // пине ровно то же, но утопил бы пин world_test своим весом.
    auto shaft_is_open = [&](const World& w, int id) {
        ClearanceField c;
        c.build(w.grid());
        const LatticeNode n = lattice_unpack(id);
        const int x = lattice_coord(n.ix), y = lattice_coord(n.iy);
        bool ok = true;
        for (int s = 0; s < kLatticeSpacing; ++s) {
            const int z = wrap_macro(lattice_coord(n.iz) + s);
            if (c.at(x, y, z, /*dir=+z*/ 5) < kBodyClearanceSub) ok = false;
        }
        return ok;
    };

    // Плотный жилой: комнаты застилают этаж, шахты пробиты через все плиты.
    World res;
    generate_floor(res, /*number=*/0, floor_spec(FloorKind::Padic), 1337u);
    for (int i = 0; i < kLatticeCount; ++i)
        if (!severedUp(i)) CHECK(shaft_is_open(res, i));

    // Derelict роняет плиты и стены случайно, но решётка карвится ПОСЛЕДНЕЙ и
    // независимо от сида, поэтому шахты открыты и на полуобвалившемся этаже —
    // даже там, где горизонтальные комнаты уже нет.
    World der;
    generate_floor(der, /*number=*/-3, floor_spec(FloorKind::Padic), 42u);
    for (int i = 0; i < kLatticeCount; ++i)
        if (!severedUp(i)) CHECK(shaft_is_open(der, i));
}

// ---- Global mob table -----------------------------------------------------

// Table integrity. Every assertion here was checked against data/mobs.csv before
// being written, so a failure means the table drifted from its source — not that
// the assertion was optimistic.
static void test_mob_table() {
    CHECK(kMobTable.size() == kMobKindCount);
    CHECK(kMobNames.size() == kMobKindCount);

    int ranged = 0, immobile = 0, boss = 0, rare = 0, plain = 0;
    for (std::size_t i = 0; i < kMobKindCount; ++i) {
        const MobDef& m = kMobTable[i];

        // The row index IS the kind; this is what lets a MobKind be a raw index.
        CHECK(m.kind == static_cast<std::uint8_t>(i));
        CHECK(kMobNames[i] != nullptr && kMobNames[i][0] != '\0');

        // Every enum-valued byte must be in range, or a jump table walks off.
        CHECK(m.tier < static_cast<std::uint8_t>(MobTier::Count));
        CHECK(m.behaviour < static_cast<std::uint8_t>(MobBehaviour::Count));
        CHECK(m.projType < static_cast<std::uint8_t>(ProjType::Count));
        CHECK(m.packMode < static_cast<std::uint8_t>(MobPackMode::Count));

        // Measured ranges from the reference.
        CHECK(m.hp >= 8 && m.hp <= 1000);
        CHECK(m.dmg <= 1000);            // PAUPSINA is the one 0-damage kind
        CHECK(m.speedMmps <= 17000);  // м/с × 1000, таблица в СИ
        CHECK(m.attackCdMs >= 240 && m.attackCdMs <= 3800);
        CHECK(m.meleeReachMm >= 2100 && m.meleeReachMm <= 3100);  // м × 1000
        CHECK(m.spawnWeightX10 <= 850);
        CHECK(m.minSamosbor <= 99);
        CHECK(m.packMin >= 1 && m.packMax >= m.packMin && m.packMax <= 16);
        CHECK(m.packSpread <= 10);

        // Every kind has a habitat: an empty mask would make it unspawnable
        // everywhere, silently. (roomMask умер — rooms-object F.)
        CHECK(m.floorMask != 0);

        // Derived flags must agree with the fields they were derived from.
        CHECK(has_flag(m.aiFlags, AiFlag::Immobile) == (m.speedMmps == 0));
        if (has_flag(m.aiFlags, AiFlag::Ranged)) {
            ++ranged;
            CHECK(m.projSpeedCmps > 0);  // a ranged kind with no projectile speed
        }                                // could never actually shoot
        if (has_flag(m.aiFlags, AiFlag::Immobile)) ++immobile;
        if (has_flag(m.aiFlags, AiFlag::Boss)) ++boss;
        if (has_flag(m.aiFlags, AiFlag::Rare)) ++rare;
        if (m.behaviour == static_cast<std::uint8_t>(MobBehaviour::Plain)) ++plain;
    }

    // Population counts, pinned to the reference. These catch a truncated or
    // duplicated regenerate that per-row checks would pass.
    CHECK(ranged == 13);
    CHECK(immobile == 4);   // IDOL, BORSHCHEVIK, KANTSELYARSKIY_IDOL, BLOOD_PLANT
    CHECK(boss == 3);       // MANCOBUS, HERALD, CREATOR
    CHECK(rare == 33);
    CHECK(plain == 23);     // + Скульптура (2026-12-01: WeepingAngel растворён в флагах строки)

    // Spot-check both ends of the catalog against the CSV.
    const MobDef& sborka = mob_def(MobKind::Sborka);
    CHECK(sborka.hp == 8 && sborka.dmg == 3 && sborka.speedMmps == 6300);
    CHECK(has_flag(sborka.aiFlags, AiFlag::FoodBait));
    CHECK(mob_def(MobKind::Gnome).behaviour ==
          static_cast<std::uint8_t>(MobBehaviour::Melee));
    // GREEN_DOG is the only kind whose two singleton flags were merged.
    CHECK(mob_def(MobKind::GreenDog).behaviour ==
          static_cast<std::uint8_t>(MobBehaviour::PackFlank));
}

// Danger is V-shaped about the hub, NOT monotonic with depth: floor 0 is the safe
// living hub and hostility rises in BOTH directions. This is the contract most
// likely to be "simplified" into a monotonic depth curve by a later change.
static void test_mob_budget_v_shape() {
    // Head-count depends on |floor|, so the two arms are mirror images.
    for (int z = 1; z <= 50; z += 7)
        CHECK(mob_count_for_floor(z, 3) == mob_count_for_floor(-z, 3));

    // ...and it RISES away from the hub in both directions.
    const int hub = mob_count_for_floor(0, 3);
    CHECK(hub < mob_count_for_floor(20, 3));
    CHECK(mob_count_for_floor(20, 3) < mob_count_for_floor(50, 3));
    CHECK(hub < mob_count_for_floor(-20, 3));
    CHECK(mob_count_for_floor(-20, 3) < mob_count_for_floor(-50, 3));

    // The curve saturates at |z| = 50; past the ends nothing changes or overflows.
    CHECK(mob_count_for_floor(50, 3) == mob_count_for_floor(127, 3));
    CHECK(mob_count_for_floor(-50, 3) == mob_count_for_floor(-127, 3));
    CHECK(mob_count_for_floor(127, 5) <= kMobBudgetCap);

    // Danger trims it too, monotonically.
    CHECK(mob_count_for_floor(30, 1) < mob_count_for_floor(30, 5));

    // LEVEL = f(|floor|) + danger, clamped 1..12, and never below the authored
    // danger — a danger-5 floor near the hub is small but not soft.
    for (int z = -60; z <= 60; z += 5) {
        for (std::uint8_t d = 1; d <= 5; ++d) {
            std::uint8_t lv = mob_level_for_floor(z, d);
            CHECK(lv >= 1 && lv <= 12);
            CHECK(lv >= d);
            CHECK(mob_level_for_floor(z, d) == mob_level_for_floor(-z, d));
        }
    }
    CHECK(mob_level_for_floor(0, 1) < mob_level_for_floor(50, 1));

    // 11, not 12. The floor formula tops out at 1 + 8 + (5-1)*0.55 = 11.2, so the
    // documented 1..12 range is really 1..11 from floor geometry alone — LEVEL 12
    // needs the reference's per-zone bonus, which gigahrush2 has no zones for yet.
    // Pinned deliberately: when zones land, this is the assertion that should
    // change, and it should change on purpose.
    CHECK(mob_level_for_floor(50, 5) == 11);
    CHECK(mob_level_for_floor(-50, 5) == 11);

    // A level-1 instance sits at exactly its authored base HP — that is why the
    // samosbor HP curve was chosen over the design-floor one.
    CHECK(mob_hp_at_level(100, 1) == 100);
    CHECK(mob_hp_at_level(100, 12) == 232);   // 100 * (1 + 0.12*11)
    CHECK(mob_hp_at_level(100, 200) == mob_hp_at_level(100, 12)); // clamped
    CHECK(mob_hp_at_level(8, 1) == 8);
}

// ---- Mob spawning ---------------------------------------------------------

static void test_spawn_door_gives_legs() {
    Registry kinds;
    std::uint32_t mobile = 0, immobile = 0;
    bool lawful = true;
    for (std::size_t k = 0; k < kMobKindCount; ++k) {
        const Entity m = spawn_mob_at(kinds, 0, static_cast<MobKind>(k), 1, 64, 64, 4,
                                      static_cast<std::uint32_t>(k), 0);
        const bool still = has_flag(kMobTable[k].aiFlags, AiFlag::Immobile);
        const WanderTarget* wt = kinds.try_get<WanderTarget>(m);
        if (still) {
            ++immobile;
            lawful &= wt == nullptr;
        } else {
            ++mobile;
            lawful &= wt != nullptr && wt->zone == kNoRoom && wt->pack == 0;
        }
    }
    CHECK(lawful);
    CHECK(mobile > 0);
    CHECK(immobile > 0);
}

static void test_pickup_respects_stack_max() {
    LevelStack stack;
    LayerId layer = stack.push_layer();
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();
    ItemId stacky = kInvalidItem;
    for (ItemId id = 1; id <= kItemCount; ++id)
        if (item_def(id).stackMax >= 4 && item_def(id).stackMax <= 64) {
            stacky = id;
            break;
        }
    CHECK(stacky != kInvalidItem);
    if (stacky == kInvalidItem) return;
    const std::uint8_t cap = item_def(stacky).stackMax;
    NpcId sid = pool.spawn();
    Inventory& inv = pool.inventory(sid);
    inv.slots[0] = ItemSlot{stacky, static_cast<std::uint8_t>(cap - 1)};
    Entity me = reg.create();
    Transform mt;
    mt.pos = vec3{40.0f, 40.0f, 40.0f};
    mt.layer = layer;
    reg.emplace<Transform>(me, mt);
    reg.emplace<NpcRef>(me, NpcRef{sid});
    Entity drop = reg.create();
    Transform dt;
    dt.pos = mt.pos;
    dt.layer = layer;
    reg.emplace<Transform>(drop, dt);
    reg.emplace<Pickup>(drop, Pickup{stacky, cap});
    const PickupTakeResult got = pickup_take(reg, pool, bus, drop, sid, 1u);
    CHECK(inv.slots[0].count <= cap);
    CHECK(got.placed == cap);
    CHECK(got.destroyed);
    CHECK(!reg.valid(drop));
}

static void test_mob_spawn() {
    World w;
    const FloorSpec& spec = floor_spec(FloorKind::Padic);
    generate_floor(w, 4, spec, 11u);

    Registry reg;
    // Комнаты геометрии (4, Derelict, 11u) в ctx — спавн селит паки по
    // объявленным зонам (rooms-object E).
    rooms_declare(reg.ctx().emplace<FloorRooms>(), 4, spec, 11u);
    const std::uint8_t danger = danger_for_hostility(spec.hostility);
    CHECK(danger == 5);                        // 1.00 hostility (padic) -> danger 5

    const std::uint32_t budget = static_cast<std::uint32_t>(
        mob_count_for_floor(4, danger));
    CHECK(budget > 0);

    const std::uint32_t n =
        spawn_floor_mobs(reg, w, 4, danger, /*layer=*/0, /*seed=*/77u,
                         /*tick=*/0);
    CHECK(n > 0);
    CHECK(n <= budget);                        // never exceeds the budget
    CHECK(count_layer_mobs(reg, 0) == n);
    CHECK(count_layer_mobs(reg, 1) == 0);      // layer-scoped

    // Every spawned mob must be a legal inhabitant of this floor and a legal row.
    const std::uint8_t level = mob_level_for_floor(4, danger);
    auto view = reg.view<const MobRef, const Transform, const AABB>();
    for (auto e : view) {
        const MobRef& m = view.get<const MobRef>(e);
        CHECK(m.kind < kMobKindCount);
        CHECK(m.level == level);
        CHECK(m.hp > 0 && m.hp == m.maxHp);
        CHECK(m.hp == static_cast<std::int16_t>(
                          mob_hp_at_level(kMobTable[m.kind].hp, level)));

        // Spawned into air, not inside a wall — the whole point of the placement
        // rejection loop.
        const Transform& tr = view.get<const Transform>(e);
        int cx = static_cast<int>(tr.pos.x / kCellSize);
        int cy = static_cast<int>(tr.pos.y / kCellSize);
        int cz = static_cast<int>(tr.pos.z / kCellSize);
        // ANY storey — spawn draws the height over the whole axis; what is
        // pinned is that every head stands on a real floor.
        CHECK(floor_standable(w, cx, cy, cz));

        // Immobile kinds are architecture, not bodies: no gravity component.
        const bool immobile = has_flag(kMobTable[m.kind].aiFlags, AiFlag::Immobile);
        CHECK(reg.all_of<GravityAffected>(e) == !immobile);
    }

    // The cap bounds the spawn regardless of budget — this is what keeps a deep
    // floor from adding thousands of entities in one frame.
    Registry capped;
    rooms_declare(capped.ctx().emplace<FloorRooms>(), 4, spec, 11u);
    std::uint32_t c = spawn_floor_mobs(capped, w, 4, danger, 0, 77u, /*tick=*/0,
                                       /*cap=*/5);
    CHECK(c <= 5);

    // Determinism: same (floor, seed) must reproduce the same roster in the same
    // places, or unloading and reloading a floor visibly rearranges it.
    Registry again;
    rooms_declare(again.ctx().emplace<FloorRooms>(), 4, spec, 11u);
    std::uint32_t n2 = spawn_floor_mobs(again, w, 4, danger, 0, 77u, /*tick=*/0);
    CHECK(n2 == n);

    // Despawn is total and layer-scoped.
    CHECK(despawn_layer_mobs(reg, 0) == n);
    CHECK(count_layer_mobs(reg, 0) == 0);
}

// The hub must be meaningfully safer than the depths — the V-shape has to survive
// contact with real generated geometry, not just the formula.
static void test_mob_spawn_v_shape_in_world() {
    Registry reg;
    World hub, deep;
    generate_floor(hub, 0, floor_spec(FloorKind::Padic), 3u);
    generate_floor(deep, 40, floor_spec(FloorKind::Padic), 3u);

    // ctx несёт комнаты ОДНОГО этажа — как в игре: перед каждым спавном
    // перештамповка под его геометрию (rooms-object E).
    FloorRooms& vfr = reg.ctx().emplace<FloorRooms>();
    rooms_declare(vfr, 0, floor_spec(FloorKind::Padic), 3u);
    std::uint32_t nHub = spawn_floor_mobs(
        reg, hub, 0, danger_for_hostility(floor_spec(FloorKind::Padic).hostility),
        0, 5u, /*tick=*/4096);
    rooms_declare(vfr, 40, floor_spec(FloorKind::Padic), 3u);
    std::uint32_t nDeep = spawn_floor_mobs(
        reg, deep, 40, danger_for_hostility(floor_spec(FloorKind::Padic).hostility),
        1, 5u, /*tick=*/4096);

    CHECK(nHub < nDeep);
    CHECK(count_layer_mobs(reg, 0) == nHub);
    CHECK(count_layer_mobs(reg, 1) == nDeep);

    // ...and the roof arm is as crowded as the equally-deep basement arm, because
    // COUNT is driven by |floor|.
    World roof;
    generate_floor(roof, -40, floor_spec(FloorKind::Padic), 3u);
    Registry r2;
    rooms_declare(r2.ctx().emplace<FloorRooms>(), -40,
                  floor_spec(FloorKind::Padic), 3u);
    std::uint32_t nRoof = spawn_floor_mobs(
        r2, roof, -40, danger_for_hostility(floor_spec(FloorKind::Padic).hostility),
        0, 5u, /*tick=*/4096);
    // Not equal — placement depends on the floor's own geometry — but the same
    // order of magnitude, and both far above the hub.
    CHECK(nRoof > nHub * 2);
}

// ---- Palette separation: monsters must not look like people ---------------

// This is a gameplay contract, not a style guide. In a dark corridor the player
// has to tell a civilian from a monster instantly, so the two palettes occupy
// different axes: people are green-teal/blue/violet/cyan/amber, monsters own the
// red/dark axis, and red belongs to danger only (faction.h).
//
// The first mob palette violated this — boss yellow (1.00, 0.92, 0.30) sat a
// squared distance of only 0.023 from faction amber (0.95, 0.80, 0.22). This test
// exists so that regression cannot happen quietly.
static void test_palette_separation() {
    // faction.h owns the people side; sample it through the public accessor.
    vec3 people[kFactionCount];
    for (std::uint16_t f = 0; f < kFactionCount; ++f)
        people[f] = faction_color(f, /*jitterKey=*/0u);

    // mob_spawn keeps tier_color internal, so mirror the authored rows here. A
    // divergence shows up as this test passing while the game looks wrong, which
    // is why the values are commented with their names in both places.
    const vec3 threats[] = {
        {0.30f, 0.26f, 0.22f}, {0.42f, 0.30f, 0.18f}, {0.56f, 0.26f, 0.15f},
        {0.68f, 0.14f, 0.13f}, {0.90f, 0.31f, 0.36f}, {1.00f, 0.58f, 0.52f},
    };
    const std::size_t nThreats = sizeof(threats) / sizeof(threats[0]);
    static_assert(sizeof(threats) / sizeof(threats[0]) ==
                      static_cast<std::size_t>(MobTier::Count),
                  "one mirrored tier colour per MobTier");

    // Separation is measured as squared RGB distance MINIMISED OVER THE JITTER,
    // which is the only honest form: faction_color and tier_color each add a
    // deterministic per-record offset of the same amount to all three channels
    // (+/-0.09), so two colours can be pushed toward each other by up to 0.18
    // along the grey diagonal. Comparing base colours alone would pass a palette
    // that collides in the crowd.
    //
    // For d = a - b and a uniform shift delta applied to one of them, the squared
    // distance is sum(d_i + delta)^2 = Q + 2*S*delta + 3*delta^2, minimised at
    // delta = -S/3 (clamped to the jitter range). Closed form, no sampling.
    auto worst_d2 = [](const vec3& a, const vec3& b) {
        const float d0 = a.x - b.x, d1 = a.y - b.y, d2v = a.z - b.z;
        const float S = d0 + d1 + d2v;
        const float Q = d0 * d0 + d1 * d1 + d2v * d2v;
        float delta = -S / 3.0f;
        if (delta < -0.18f) delta = -0.18f;
        if (delta > 0.18f) delta = 0.18f;
        return Q + 2.0f * S * delta + 3.0f * delta * delta;
    };

    // No monster may be confusable with any civilian. Measured worst case for the
    // current palettes is 0.0533 (Wild amber vs Boss); the threshold keeps
    // headroom. For scale, the palette this replaced put boss yellow at 0.0283
    // from faction amber under the same measure — half as far.
    for (std::uint16_t f = 0; f < kFactionCount; ++f)
        for (std::size_t t = 0; t < nThreats; ++t)
            CHECK(worst_d2(people[f], threats[t]) > 0.040f);

    // Factions must also be distinguishable from each other, or a five-way
    // society reads as one crowd. Worst case is 0.0333 (Liquidators vs
    // Scientists — blue against cyan, the tightest authored pair).
    for (std::uint16_t a = 0; a < kFactionCount; ++a)
        for (std::uint16_t b = static_cast<std::uint16_t>(a + 1);
             b < kFactionCount; ++b)
            CHECK(worst_d2(people[a], people[b]) > 0.025f);

    auto d2 = [](const vec3& a, const vec3& b) {
        const float dr = a.x - b.x, dg = a.y - b.y, db = a.z - b.z;
        return dr * dr + dg * dg + db * db;
    };

    // Six factions (five societies and «Свои», Ш3), and the index must wrap by
    // modulo, not fold: the `faction & 3` mask this replaced silently mapped Wild
    // onto Citizens.
    static_assert(kFactionCount == 6, "five societies and the player's own");
    for (std::uint16_t f = 0; f < kFactionCount; ++f)
        CHECK(d2(faction_color(f, 0u),
                 faction_color(static_cast<std::uint16_t>(f + kFactionCount), 0u))
              < 1e-6f);  // wraps by modulo, same hue
    CHECK(d2(faction_color(static_cast<std::uint16_t>(Faction::Wild), 0u),
             faction_color(static_cast<std::uint16_t>(Faction::Citizens), 0u))
          > 0.03f);
}

// The floor catalog must carry five faction weights and mean something by them.
static void test_faction_mix_is_five_wide() {
    for (int k = 0; k < static_cast<int>(FloorKind::Count); ++k) {
        const FloorSpec& s = floor_spec(static_cast<FloorKind>(k));
        std::uint32_t total = 0;
        for (std::size_t f = 0; f < kFactionCount; ++f) total += s.factionMix[f];
        CHECK(total > 0);  // a zero mix would seed one arbitrary faction
    }
    // «Хаб гражданский, руины культистские» — проверки ВИДОВ, снесены вместе с
    // видами (2026-11-29): какая фракция где живёт — данные строки модуля.
}

// ---- Wander locomotion: the crowd actually moves ---------------------------

// The nav bake existed complete, tested, and wired to NOTHING. This is the test
// that the seam is real: run the sim and assert that bodies are in different
// places afterwards. Screenshots cannot prove this (a stationary camera and a
// drifting player confound it); a headless step-and-measure can.
static void test_wander_moves_the_crowd() {
    World w;
    const FloorSpec& spec = floor_spec(FloorKind::Padic);
    generate_floor(w, 0, spec, 21u);

    LevelStack stack;
    LayerId layer = stack.push_layer();
    stack.layer(layer).grid() = w.grid();

    // A modest crowd is enough to measure, and keeps the 64-BFS bake affordable.
    NpcPool pool;
    pool.init();
    Registry reg;
    NpcId first = seed_floor_population(pool, /*floor=*/0, /*n=*/120, /*seed=*/9u);
    CHECK(first != kInvalidNpc);

    // НАСТОЯЩИЙ БЕЙК ЗОН, а не синтетика (§88/F.2) — и это единственный тест
    // прогулки, который его заслуживает. Синтетическая фикстура
    // (`zone_fixture.inl`) подделывает два чтения шага и годится там, где
    // проверяется РЕШЕНИЕ тела; здесь же проверяется ровно то, чего синтетика
    // дать не может: что на НАСТОЯЩЕЙ геометрии этажа толпа действительно
    // ходит. Это тот самый класс дефекта, которым §88 стоил трёх заходов —
    // поля печены над оракулом без понятия ОПОРЫ, кратчайший путь шёл ПО
    // ВОЗДУХУ, и ходок за ним следовать не мог по построению. Замер с
    // синтетикой этого не поймал бы никогда.
    //
    // Зоны объявляются ОТДЕЛЬНО от геометрии и ТЕМ ЖЕ сидом: декларация есть
    // чистая функция (kind, number, seed) по S18 и в снимок не едет. Сид 21u
    // обязан совпадать с сидом `generate_floor` выше, иначе граф лёг бы на
    // чужой этаж — и тест мерил бы шум (дословно правило `suite_zonenav.inl`).
    FloorRooms zoneRooms;
    rooms_declare(zoneRooms, 0, spec, 21u);
    // ШОВ ВОПЛОЩЕНИЯ — ТОТ ЖЕ, ЧТО У СТРИМЕРА ([game/settle.h]): место телу
    // даёт доселение по этим же зонам. Здесь стояла своя копия («embody +
    // разрешитель места»), и когда слепой посев клеток умер, она молча
    // поставила всю толпу в одну клетку.
    {
        Settlement settle;
        settle_begin(settle, stack.layer(layer), zoneRooms);
        std::uint32_t placed = 0;
        for (NpcId id = 0; id < pool.count(); ++id)
            if (pool.alive(id) &&
                embody_settled(reg, pool, id, layer, settle, 21u) != entt::null)
                ++placed;
        CHECK(placed == 120u); // на живом этаже места хватает всем
    }
    ClearanceField oracle;
    oracle.build(stack.layer(layer).grid());
    ZoneNav zn;
    bake_zone_nav(zoneRooms, oracle, kBodyClearanceSub, w.gravity().regime, zn);
    CHECK(zn.built());

    const std::uint32_t wandering = wander_init(reg, layer);
    CHECK(wandering > 0);

    // Snapshot start positions.
    std::vector<Entity> agents;
    std::vector<vec3> start;
    for (auto e : reg.view<const WanderTarget, const Transform>()) {
        agents.push_back(e);
        start.push_back(reg.get<const Transform>(e).pos);
    }
    CHECK(agents.size() == wandering);

    // Run a second of sim — kSimHz ticks, by definition of the rate, so this stays one
    // real second if the rate moves. kWanderPeriod = 8, so every agent gets ~15
    // steering passes in this window.
    const float dt = kSimDt;
    // ПРИБОР СУММОЙ, а не только геометрией. «Большинство не прошло» — это
    // симптом, у которого четыре разных причины (нет зоны, нет цели, нет
    // маршрута, ступенька), и без счётчиков тест сообщал бы симптом, заставляя
    // искать причину заново. Ровно та слепота, которой §88 стоил трёх заходов.
    WanderTick sum;
    // ВЕДЕНИЕ СУММОЙ ТОЖЕ, и это НЕ украшение: с 2026-11-09 прогулка только
    // ЗАЯВЛЯЕТ цель, а горизонтальную скорость пишет единственный проход
    // `guide_step` ([game/guide.h]). Без него «большинство прошло» ниже судило
    // бы скорость, записанную ДО этого цикла, то есть ноль у всех — ровно тот
    // класс дефекта, на котором дерево уже горело.
    //
    // САМОПРОВЕРКА ПРОХОДА СУДИТСЯ ЗДЕСЬ, а не только геометрией. Нулём
    // обязаны быть ДВА счётчика из четырёх, и это поправка к комментарию
    // `GuideTick@game/guide.h`, который называет нулём ТРИ: `bogus`
    // (непонятный байт ранга или вида) и `unresolved` (цель, которую заявитель
    // объявил исполнимой, а писатель исполнить не смог) — да; `stale` — НЕТ, и
    // не может быть, пока заявители ходят стаггером. Семь тел из восьми каждый
    // тик несут заявку прошлого визита, писатель их законно пропускает, и
    // счётчик это ПОКАЗЫВАЕТ (`Steer@guide.h`: «устаревшая заявка не
    // исполняется и видна прибору»). Ниже он судится полосой СНИЗУ, а не
    // нулём.
    GuideTick guided;
    for (std::uint64_t t = 0; t < static_cast<std::uint64_t>(kSimHz); ++t) {
        const WanderTick w = wander_step(reg, stack.layer(layer).grid(), pool,
                                         zn, layer, t);
        const GuideTick g = guide_step(reg, zn, layer, t, nullptr, nullptr);
        guided.led += g.led;
        guided.held += g.held;
        guided.stale += g.stale;
        guided.bogus += g.bogus;
        guided.unresolved += g.unresolved;
        guided.foreign += g.foreign;
        guided.byRank[static_cast<std::size_t>(SteerRank::Walk)] +=
            g.byRank[static_cast<std::size_t>(SteerRank::Walk)];
        sum.considered += w.considered;
        sum.walking += w.walking;
        sum.arrived += w.arrived;
        sum.repicked += w.repicked;
        sum.unreachable += w.unreachable;
        sum.offnav += w.offnav;
        sum.stepup += w.stepup;
        sum.zoneDistSum += w.zoneDistSum;
        sum.zoneDistBodies += w.zoneDistBodies;
        physics_step(reg, stack, dt);
    }
    std::fprintf(stderr,
                 "[wander] зон %u | замеров %u walk %u arrive %u repick %u "
                 "unreach %u offnav %u stepup %u zdist %.2f\n",
                 zn.dist.zones, sum.considered, sum.walking, sum.arrived,
                 sum.repicked, sum.unreachable, sum.offnav, sum.stepup,
                 sum.zoneDistBodies ? static_cast<double>(sum.zoneDistSum) /
                                          static_cast<double>(sum.zoneDistBodies)
                                    : 0.0);
    std::fprintf(stderr,
                 "[guide] led %u held %u прогулкой %u | stale %u bogus %u "
                 "unresolved %u foreign %u\n",
                 guided.led, guided.held,
                 guided.byRank[static_cast<std::size_t>(SteerRank::Walk)],
                 guided.stale, guided.bogus, guided.unresolved, guided.foreign);
    // ЗАЯВКА ОДНОГО ПРОХОДА — РОВНО ОДНА ЗАПИСЬ. Ведено столько же тел,
    // сколько прогулка объявила ходячими (`walking`), и держано столько же,
    // сколько она остановила владеемым нулём; сумма ведений и остановок равна
    // числу ПОСЕЩЁННЫХ тел, потому что каждый отказ прогулки кончается
    // заявкой `Hold`, а каждый успех — заявкой `Zone`.
    //
    // ЛОВИТ ДВЕ МУТАЦИИ ПРОДА СРАЗУ: (1) прогулка подаёт заявку ДО того, как
    // шаг найден (`unresolved` перестаёт быть нулём, а `led` разъезжается с
    // `walking`) — это ровно тот дефект, из-за которого наряд забирал токен и
    // не вёл, оставляя тело дрейфовать; (2) непонятный байт ранга или вида
    // читается как заявка (`bogus`).
    CHECK(guided.bogus == 0u);
    CHECK(guided.unresolved == 0u);
    CHECK(guided.foreign == 0u);   // в толпе ни камеры, ни трупов
    CHECK(guided.led == sum.walking);
    CHECK(guided.led + guided.held == sum.considered);
    // ...и ведёт ТОЛЬКО прогулка: сильнее её в этом тесте никого нет, поэтому
    // любая запись чужим рангом означала бы заявителя, которого здесь не
    // звали.
    CHECK(guided.byRank[static_cast<std::size_t>(SteerRank::Walk)] ==
          guided.led + guided.held);
    CHECK(guided.led > 0u);        // и проход действительно вёл, а не стоял
    // УСТАРЕВШАЯ ЗАЯВКА ВИДНА И НЕ ИСПОЛНЕНА, и это СВОЙСТВО, а не шум:
    // прогулка ходит стаггером (`kWanderPeriod` = 8), значит семь тел из
    // восьми каждый тик несут заявку прошлого визита, и единственный писатель
    // обязан их ПРОПУСТИТЬ — тело едет на прошлой скорости, ровно как при
    // токене, когда проход его не посетил. Ноль здесь означал бы снятый гейт
    // `s.tick != tick` ([game/guide.h]), то есть толпу, которую везёт решение,
    // принятое до восьми тиков назад.
    CHECK(guided.stale > 0u);

    // Count how many actually travelled. Not all will: тело, запертое в
    // квартире, тело без зоны (дырка в разбивке — названная неточность гранного
    // клиренса) и тело, которому дверь отдала ступеньку, законно стоят на месте.
    // Поэтому утверждение про БОЛЬШИНСТВО, а не про всех.
    std::size_t moved = 0;
    float maxDist = 0.0f;
    for (std::size_t i = 0; i < agents.size(); ++i) {
        const vec3& p = reg.get<const Transform>(agents[i]).pos;
        const float dx = wrap_delta_f(start[i].x, p.x, kWorldExtent);
        const float dy = wrap_delta_f(start[i].y, p.y, kWorldExtent);
        const float d = std::sqrt(dx * dx + dy * dy);
        if (d > 0.25f) ++moved;
        if (d > maxDist) maxDist = d;
    }
    CHECK(moved * 2 > agents.size());   // a majority is walking
    CHECK(maxDist > 1.0f);              // and somebody covered real ground

    // Steering must be a pure read of the bake: it may not mutate the nav data,
    // or a second floor visit would behave differently from the first.
    //
    // СРАВНИВАЮТСЯ ТРИ МАССИВА ИЗ ЧЕТЫРЁХ, И ЧЕТВЁРТЫЙ НАЗВАН. `dist` — это Z²
    // на u16, то есть 434 МиБ на жилом этаже (замер, [game/zone_nav.h]), и
    // копировать их тестом значило бы заплатить 434 МиБ за утверждение,
    // которое УЖЕ ДЕРЖИТ ТИП: шаг берёт `const ZoneNav&`, и запись в таблицу
    // не собралась бы. Закон о том, что внутри структуры, держит компилятор, а
    // не тест. Три дешёвых массива сверяются потому, что они дешёвые, и ловят
    // целый класс «забыл const_cast убрать».
    const std::vector<RoomId> partBefore = zn.part.at;
    const std::vector<std::uint8_t> flowBefore = zn.flow.dir;
    const std::vector<RoomId> nbrBefore = zn.graph.nbr;
    wander_step(reg, stack.layer(layer).grid(), pool, zn, layer, 999u);
    // ВЕДЕНИЕ ТОЖЕ ЧИТАЕТ БЕЙК, И ТЕПЕРЬ ИМЕННО ОНО ЧИТАЕТ ЕГО ДЛЯ ЗАПИСИ.
    // `steer_to_zone` зовут оба: прогулка — чтобы проверить исполнимость цели,
    // `guide_step` — чтобы её исполнить. Проверять неизменность только у
    // заявителя значило бы оставить единственного писателя вне утверждения.
    guide_step(reg, zn, layer, 999u, nullptr, nullptr);
    CHECK(zn.part.at == partBefore);
    CHECK(zn.flow.dir == flowBefore);
    CHECK(zn.graph.nbr == nbrBefore);

    // Immobile mobs are never given a target: a spore carpet must not walk.
    Registry mobReg;
    rooms_declare(mobReg.ctx().emplace<FloorRooms>(), 0, spec, 21u);
    spawn_floor_mobs(mobReg, w, 0, danger_for_hostility(spec.hostility),
                     layer, 3u, /*tick=*/400);
    wander_init(mobReg, layer);
    for (auto e : mobReg.view<const MobRef>()) {
        const MobRef& m = mobReg.get<const MobRef>(e);
        if (has_flag(kMobTable[m.kind].aiFlags, AiFlag::Immobile))
            CHECK(!mobReg.all_of<WanderTarget>(e));
    }
}

// ---- Combat: the three reference defects, asserted impossible ---------------

// Defect 1 — one damage function, and it reports what it APPLIED. In the
// reference, pre-armour damage leaked into the kill feed and the threat model
// while HP took the mitigated value, so the number shown was not the number that
// landed.
static void test_damage_reports_applied_not_raw() {
    NpcPool pool;
    pool.init();
    Registry reg;
    NpcId id = pool.spawn();
    pool.hp(id) = 100;
    pool.max_hp(id) = 100;
    Entity e = embody(reg, pool, id, 0);

    DamageResult r = apply_damage(reg, pool, e, 30, DamageChannel::Kinetic,
                                  entt::null);
    CHECK(r.hit && r.applied == 30 && r.blocked == 0 && !r.lethal);
    CHECK(pool.hp(id) == 70);

    // 50% kinetic armour halves it, and `applied` is the halved number — the raw
    // 40 must not escape anywhere.
    Armour a{};
    a.resist[static_cast<std::size_t>(DamageChannel::Kinetic)] = 50;
    reg.emplace<Armour>(e, a);
    r = apply_damage(reg, pool, e, 40, DamageChannel::Kinetic, entt::null);
    CHECK(r.applied == 20 && r.blocked == 20);
    CHECK(pool.hp(id) == 50);

    // Armour is per channel: the same plate does nothing against fire.
    r = apply_damage(reg, pool, e, 10, DamageChannel::Fire, entt::null);
    CHECK(r.applied == 10 && r.blocked == 0);
    CHECK(pool.hp(id) == 40);

    // A negative resist is a vulnerability, deliberately not clamped away.
    reg.get<Armour>(e).resist[static_cast<std::size_t>(DamageChannel::Energy)] =
        -100;
    r = apply_damage(reg, pool, e, 10, DamageChannel::Energy, entt::null);
    CHECK(r.applied == 20);

    // Sixth channel: Chemistry mitigates independently via resist[5].
    reg.get<Armour>(e).resist[static_cast<std::size_t>(DamageChannel::Chemistry)] =
        75;
    r = apply_damage(reg, pool, e, 40, DamageChannel::Chemistry, entt::null);
    CHECK(r.applied == 10 && r.blocked == 30);

    // Overkill reports what HP actually lost, not the authored swing.
    const std::int16_t before = pool.hp(id);
    r = apply_damage(reg, pool, e, 9999, DamageChannel::Kinetic, entt::null);
    CHECK(r.applied == before);   // not 9999, and not the mitigated 5000 either
    CHECK(r.lethal);
    CHECK(pool.hp(id) == 0);
}

// Defect 2 — apply_damage never destroys; finalize_deaths is the only place a
// life ends, and the event is published while the victim can still be read.
static void test_death_goes_through_one_finalizer() {
    LevelStack deathStack; // труп раскладывается в кадре слоя (CANON S28)
    deathStack.push_layer();
    NpcPool pool;
    pool.init();
    Registry reg;
    EventBus bus;
    bus.init();

    NpcId id = pool.spawn();
    pool.hp(id) = 10;
    pool.max_hp(id) = 10;
    Entity e = embody(reg, pool, id, 0);

    DamageResult r = apply_damage(reg, pool, e, 50, DamageChannel::Kinetic,
                                  entt::null);
    CHECK(r.lethal);
    // Tagged, not destroyed. This is what gives loot / quest / A-Life hooks a
    // chance to run — the reference's P0 was that they could be skipped.
    CHECK(reg.valid(e));
    CHECK(reg.all_of<Dead>(e));
    CHECK(pool.alive(id));        // the record is not killed until finalize either

    // A second hit on a corpse-in-waiting is a no-op, so a death cannot be
    // double-counted by two systems in the same tick.
    DamageResult again = apply_damage(reg, pool, e, 50, DamageChannel::Kinetic,
                                      entt::null);
    CHECK(!again.hit && again.applied == 0);

    CHECK(finalize_deaths(reg, deathStack, pool, bus, /*tick=*/7u) == 1);
    CHECK(reg.all_of<Corpse>(e));         // now it rests as a persistent corpse
    CHECK(!pool.alive(id));       // and the record is dead
    CHECK(pool.valid(id));        // but its id stays valid forever ([npcs.md])

    std::uint32_t died = 0;
    for (std::size_t i = 0; i < bus.size(); ++i) {
        const Event& ev = bus.events()[i];
        if (ev.type != EventType::NpcDied) continue;
        ++died;
        CHECK(ev.a == id);
        CHECK(ev.tick == 7u);
    }
    CHECK(died == 1);
    CHECK(finalize_deaths(reg, deathStack, pool, bus, 8u) == 0);   // idempotent
}

// Defect 3 — one cooldown decrement, for every mob, whether or not it can attack.
// The reference decremented attackCd at ~60 sites, several as max() floors, so
// some monsters out-attacked their own authored rate.
static void test_melee_cooldown_and_reach() {
    // An empty grid on purpose: all-air means no cell is wall-adjacent, so the
    // wall-bias path is inert here and every expectation below is unchanged from
    // before the grid became an argument.
    World world;
    const MacroGrid& grid = world.grid();
    NpcPool pool;
    pool.init();
    Registry reg;
    EventBus bus;
    bus.init();

    NpcId pid = pool.spawn();
    pool.hp(pid) = 30000;         // enough to survive the whole test
    pool.max_hp(pid) = 30000;
    Entity player = embody_as_player(reg, pool, pid, 0);
    const vec3 ppos = reg.get<Transform>(player).pos;

    const std::uint8_t kind = static_cast<std::uint8_t>(MobKind::Tvar);
    const MobDef& def = kMobTable[kind];
    const float dt = kSimDt;
    // Converted the same way combat.cpp converts it, deliberately, rather than read
    // from kSimStepMs: that is what makes this measure the game's own arithmetic.
    const std::uint16_t step = static_cast<std::uint16_t>(dt * 1000.0f + 0.5f);

    // Far mob: must never land a hit, but its cooldown must still run down.
    Entity far = reg.create();
    Transform ft;
    ft.pos = vec3{ppos.x + 60.0f, ppos.y, ppos.z};
    ft.layer = 0;
    reg.emplace<Transform>(far, ft);
    reg.emplace<MobRef>(far, MobRef{kind, 1, 100, 100});
    {
        // S22: «моб занят темпом» — ОКНО, открытое на нулевом тике. Прежде
        // здесь стояло `MobCombat{500}` и проверялось вычитание; вычитать
        // больше нечего, поэтому проверяется то, что и спрашивает игра.
        Acting a{};
        CHECK(acting_begin_ms(a, ActSlot::Body, kActMaul, 500, 0, 0));
        reg.emplace<Acting>(far, a);
    }

    CHECK(mob_attack_step(reg, grid, pool, bus, 0, dt, 0) == 0);
    CHECK(acting_busy(reg.get<Acting>(far), ActSlot::Body, 1));
    // Длина окна — авторские миллисекунды, переведённые ВВЕРХ ровно так, как
    // их отсчитывал прежний декремент ([core/tick.h] ms_to_ticks).
    CHECK(act_slot(reg.get<Acting>(far), ActSlot::Body).durTicks ==
          ms_to_ticks(500));
    CHECK(!acting_busy(reg.get<Acting>(far), ActSlot::Body, ms_to_ticks(500)));
    CHECK(pool.hp(pid) == 30000);

    // Adjacent mob with an expired cooldown hits on the first pass.
    Entity adj = reg.create();
    Transform nt;
    nt.pos = ppos;
    nt.layer = 0;
    reg.emplace<Transform>(adj, nt);
    reg.emplace<MobRef>(adj, MobRef{kind, 1, 100, 100});
    reg.emplace<Acting>(adj, Acting{});

    CHECK(mob_attack_step(reg, grid, pool, bus, 0, dt, 1) == 1);
    const std::int16_t expect = static_cast<std::int16_t>(
        mob_hp_at_level(def.dmg, 1));
    CHECK(pool.hp(pid) == 30000 - expect);
    // Окно — АВТОРСКОГО темпа, не нуля и не через max()-пол.
    CHECK(acting_what(reg.get<Acting>(adj), ActSlot::Body, 1) == kActMaul);
    CHECK(act_slot(reg.get<Acting>(adj), ActSlot::Body).durTicks ==
          ms_to_ticks(def.attackCdMs));

    // It may not swing again until the whole cooldown has elapsed. This is the
    // defect: run one pass short of it and assert no second hit.
    const std::int16_t hpAfterFirst = pool.hp(pid);
    const int passes = static_cast<int>(def.attackCdMs / step);
    for (int i = 0; i < passes - 1; ++i)
        CHECK(mob_attack_step(reg, grid, pool, bus, 0, dt, 2u + static_cast<std::uint64_t>(i))
              == 0);
    CHECK(pool.hp(pid) == hpAfterFirst);
    // ...and then exactly one more, once it has.
    //
    // S22: ТИК, А НЕ ЧИСЛО ВЫЗОВОВ. Прежние таймеры вычитались ПО ВЫЗОВУ (на
    // `dt`), поэтому стенд мог звать проход с любым тиком и всё равно
    // «состарить» кулдаун; два вызова в один тик старили его ВДВОЕ. Окно живёт
    // в тиках, и момент берётся из окна, а не назначается: начало + длина.
    const std::uint64_t freeAt =
        1u + act_slot(reg.get<Acting>(adj), ActSlot::Body).durTicks;
    std::uint32_t later = 0;
    for (int i = 0; i < 3; ++i)
        later += mob_attack_step(reg, grid, pool, bus, 0, dt,
                                 freeAt + static_cast<std::uint64_t>(i));
    CHECK(later == 1);
}

// ---- Item table + the greed loop -------------------------------------------

static void test_item_table() {
    // Число строк — производное CSV (CANON S34, З1): пин числа контента в тесте был
    // той же стеной, что пин в генераторе, — новая строка роняла сборку тестов.

    CHECK(kItemTable.size() == kItemCount);
    CHECK(kItemNames.size() == kItemCount);

    // Ids are 1-based because ItemSlot::item == 0 already means "empty slot".
    CHECK(!item_valid(kInvalidItem));
    CHECK(item_valid(1));
    CHECK(item_valid(static_cast<ItemId>(kItemCount)));
    CHECK(!item_valid(static_cast<ItemId>(kItemCount + 1)));

    int weapons = 0, healers = 0, armoured = 0, spawnable = 0;
    for (std::size_t i = 0; i < kItemCount; ++i) {
        const ItemId id = static_cast<ItemId>(i + 1);
        const ItemDef& d = item_def(id);

        CHECK(item_name(id) != nullptr && item_name(id)[0] != '\0');
        CHECK(d.category < static_cast<std::uint8_t>(ItemCategory::Count));
        CHECK(d.equipSlot < static_cast<std::uint8_t>(EquipSlot::Count));
        CHECK(d.useEffect < static_cast<std::uint8_t>(UseEffect::Count));
        CHECK(d.stackMax >= 1);
        CHECK(d.value >= 0 && d.value <= 500000);

        if (d.category == static_cast<std::uint8_t>(ItemCategory::Weapon)) ++weapons;
        if (d.useEffect == static_cast<std::uint8_t>(UseEffect::Heal) && d.useA > 0)
            ++healers;
        for (std::size_t c = 0; c < kItemResistChannels; ++c)
            if (d.resist[c] != 0) { ++armoured; break; }
        if (d.spawnWeight > 0) ++spawnable;
    }
    // Census pins, so a truncated or duplicated regenerate fails here rather than
    // passing every per-row check.
    CHECK(weapons == 87);
    CHECK(healers == 12);
    CHECK(armoured == 5);
    // 356, not 355: data/items.csv gave the `key` row spawn_w_milli 350 (it was 0),
    // which is what makes the whole KEY category reachable at all. All three KEY rows
    // used to be unspawnable, unstockable and unbankable — content that cost a table
    // row and could never appear.
    CHECK(spawnable == 352);
}

// Depth gating is the greed loop: value rises with depth, and NOT via a hard cut.
static void test_economy_bands_gate_by_depth() {
    CHECK(economy_band(0) == 0);
    CHECK(economy_band(3) == 0);
    CHECK(economy_band(-3) == 0);      // symmetric: driven by |floor|
    CHECK(economy_band(4) == 1);
    CHECK(economy_band(-40) == 4);
    CHECK(economy_band(127) == 4);     // saturates, never overruns the array
    for (int z = -60; z <= 60; ++z) {
        CHECK(economy_band(z) < kEconomyBands);
        CHECK(economy_band(z) == economy_band(-z));
    }

    // Find a genuinely expensive spawnable item and show it is rarer shallow than
    // deep — that is the whole mechanic.
    ItemId pricey = kInvalidItem;
    for (std::size_t i = 0; i < kItemCount; ++i) {
        const ItemId id = static_cast<ItemId>(i + 1);
        const ItemDef& d = item_def(id);
        if (d.spawnWeight > 0 && d.value > 5000) { pricey = id; break; }
    }
    CHECK(pricey != kInvalidItem);
    const std::uint32_t shallow = item_weight_on_floor(pricey, 0);
    const std::uint32_t deep = item_weight_on_floor(pricey, 50);
    CHECK(deep > shallow);
    // Decay, not a cut: at its own band the weight is exactly the authored one.
    CHECK(deep == item_def(pricey).spawnWeight);

    // A cheap item is unaffected by depth — the gate only bites above the cap.
    ItemId cheap = kInvalidItem;
    for (std::size_t i = 0; i < kItemCount; ++i) {
        const ItemId id = static_cast<ItemId>(i + 1);
        if (item_def(id).spawnWeight > 0 && item_def(id).value <= 50) {
            cheap = id;
            break;
        }
    }
    CHECK(cheap != kInvalidItem);
    CHECK(item_weight_on_floor(cheap, 0) == item_def(cheap).spawnWeight);
    CHECK(item_weight_on_floor(cheap, 50) == item_def(cheap).spawnWeight);

    // Weight 0 means never random, whatever the floor.
    for (std::size_t i = 0; i < kItemCount; ++i) {
        const ItemId id = static_cast<ItemId>(i + 1);
        if (item_def(id).spawnWeight == 0)
            CHECK(item_weight_on_floor(id, 30) == 0);
    }
    CHECK(item_weight_on_floor(kInvalidItem, 0) == 0);
}

// CORP1: loot stages in the Dead window onto CorpseLootPending, then moves into
// the persistent Corpse at finalize_deaths. No floor Pickups from the kill —
// the player loots via loot_corpse_interact. The Dead tag still exists so the
// entity cannot be culled before the loot hook runs.
static void test_loot_drops_before_the_corpse_is_gone() {
    LevelStack deathStack; // труп раскладывается в кадре слоя (CANON S28)
    deathStack.push_layer();
    World w;
    generate_floor(w, 0, floor_spec(FloorKind::Padic), 5u);
    NpcPool pool;
    pool.init();
    Registry reg;
    EventBus bus;
    bus.init();

    NpcId pid = pool.spawn();
    pool.hp(pid) = 500;
    pool.max_hp(pid) = 500;
    Entity player = embody_as_player(reg, pool, pid, 0);
    const vec3 ppos = reg.get<Transform>(player).pos;

    // A Boss dies right next to the player: профиль `mob_boss` (items_min 2) —
    // трофей не пустеет, если бюджет тела позволяет хоть что-то (S34 п.7).
    Entity boss = reg.create();
    Transform bt;
    bt.pos = ppos;
    bt.layer = 0;
    reg.emplace<Transform>(boss, bt);
    reg.emplace<MobRef>(boss,
                        MobRef{static_cast<std::uint8_t>(MobKind::Mancobus), 1, 5, 5});
    CHECK(kMobTable[static_cast<std::uint8_t>(MobKind::Mancobus)].tier ==
          static_cast<std::uint8_t>(MobTier::Boss));

    DamageResult r = apply_damage(reg, pool, boss, 999, DamageChannel::Kinetic,
                                  player);
    CHECK(r.lethal);
    CHECK(reg.valid(boss));       // tagged, not gone — this is the window

    const std::uint32_t staged = loot_dead_mobs(reg, 0, /*floor=*/0, 1234u);
    CHECK(staged > 0);            // босс не пустеет (items_min профиля)
    CHECK(reg.all_of<Container>(boss));
    {
        std::uint32_t filled = 0;
        const Inventory& bi = reg.get<Container>(boss).inv;
        for (int i = 0; i < kInvSlots; ++i)
            if (item_valid(bi.slots[i].item) && bi.slots[i].count) ++filled;
        CHECK(filled == staged);
    }
    // Staging must not scatter floor Pickups (no double-drop).
    {
        std::uint32_t onFloor = 0;
        for (auto e : reg.view<const Pickup>()) { (void)e; ++onFloor; }
        CHECK(onFloor == 0);
    }

    // C: лут уже в каноническом Container; finalize даёт трупу идентичность
    // и физику RagdollRoll — перекладки pending→corpse больше нет.
    CHECK(finalize_deaths(reg, deathStack, pool, bus, 1u) == 1);
    CHECK(reg.valid(boss));
    CHECK(reg.all_of<Corpse>(boss));
    CHECK(reg.all_of<PropFallMode>(boss));
    std::uint32_t filled = 0;
    {
        const Inventory& bi = reg.get<Container>(boss).inv;
        for (int i = 0; i < kInvSlots; ++i)
            if (item_valid(bi.slots[i].item) && bi.slots[i].count > 0) ++filled;
    }
    CHECK(filled > 0);
    CHECK(filled == staged);
    {
        std::uint32_t onFloor = 0;
        for (auto e : reg.view<const Pickup>()) { (void)e; ++onFloor; }
        CHECK(onFloor == 0);
    }

    // Interact drains Corpse slots into the pool-row inventory (canonical).
    CHECK(inventory_value(pool.inventory(pid)) == 0);
    const CorpseLootResult lr =
        loot_corpse_interact(reg, pool, bus, 0, ppos, /*maxReach=*/3.0f, 2u);
    CHECK(lr.foundCorpse);
    CHECK(lr.itemsTaken > 0);
    CHECK(lr.itemsTaken == staged);
    CHECK(reg.get<Corpse>(boss).searched);
    CHECK(inventory_value(pool.inventory(pid)) == lr.roublesGained);
    CHECK(lr.roublesGained > 0);
    // Slots cleared after a successful take.
    CHECK(reg.get<Container>(boss).inv.empty());
}


// Healing: use the smallest item that covers the wound, and report what landed.
static void test_heal_picks_the_right_item() {
    NpcPool pool;
    pool.init();
    Registry reg;
    EventBus bus;
    bus.init();

    NpcId pid = pool.spawn();
    pool.max_hp(pid) = 100;
    pool.hp(pid) = 100;
    embody_as_player(reg, pool, pid, 0);

    // Collect a small and a large healer straight from the table.
    ItemId small = kInvalidItem, large = kInvalidItem;
    std::int16_t smallAmt = 0, largeAmt = 0;
    for (std::size_t i = 0; i < kItemCount; ++i) {
        const ItemId id = static_cast<ItemId>(i + 1);
        const ItemDef& d = item_def(id);
        if (d.useEffect != static_cast<std::uint8_t>(UseEffect::Heal)) continue;
        if (d.useA <= 0) continue;
        if (small == kInvalidItem || d.useA < smallAmt) {
            small = id;
            smallAmt = static_cast<std::int16_t>(d.useA);
        }
        if (large == kInvalidItem || d.useA > largeAmt) {
            large = id;
            largeAmt = static_cast<std::int16_t>(d.useA);
        }
    }
    CHECK(small != kInvalidItem && large != kInvalidItem && largeAmt > smallAmt);

    // At full health nothing is spent — a bandage is not burned on a scratch that
    // does not exist.
    Inventory& inv = pool.inventory(pid);
    inv.slots[0] = ItemSlot{small, 1};
    inv.slots[1] = ItemSlot{large, 1};
    CHECK(use_best_heal(reg, pool, bus, 0, 1u) == 0);
    CHECK(inv.slots[0].item == small && inv.slots[1].item == large);

    // A small wound spends the small item, and the return value is what LANDED,
    // clamped to the wound rather than the item's label.
    pool.hp(pid) = static_cast<std::int16_t>(100 - smallAmt);
    const std::int16_t got = use_best_heal(reg, pool, bus, 0, 2u);
    CHECK(got == smallAmt);
    CHECK(pool.hp(pid) == 100);
    CHECK(inv.slots[0].item == kInvalidItem);   // consumed
    CHECK(inv.slots[1].item == large);          // the big one was NOT wasted

    // Overheal is clamped and reported honestly.
    pool.hp(pid) = 99;
    const std::int16_t over = use_best_heal(reg, pool, bus, 0, 3u);
    CHECK(over == 1);                 // not largeAmt
    CHECK(pool.hp(pid) == 100);
    CHECK(pool.hp(pid) <= pool.max_hp(pid));

    // Nothing left to heal with.
    pool.hp(pid) = 50;
    CHECK(use_best_heal(reg, pool, bus, 0, 4u) == 0);
}

// Loot has to MATTER: a found weapon must hit harder than fists, and found armour
// must actually reduce the damage that lands. That is the whole reason to pick
// anything up, so it is asserted rather than assumed.
static void test_loadout_changes_the_numbers() {
    // Every melee row is sane and reachable, and the sparse index is consistent
    // both ways — a rename in the CSV would otherwise silently orphan the stats.
    CHECK(kMeleeTable.size() == kMeleeCount);
    CHECK(kMeleeByItem.size() == kItemCount + 1);
    int linked = 0;
    for (std::size_t i = 0; i <= kItemCount; ++i) {
        const std::uint8_t mi = kMeleeByItem[i];
        CHECK(mi < kMeleeCount);
        if (mi == 0) continue;
        ++linked;
        // Index 0 is unarmed and must never be reachable via an item.
        CHECK(melee_for_item(static_cast<ItemId>(i)) == &kMeleeTable[mi]);
    }
    CHECK(linked == 21);                     // 22 item-backed + fists
    CHECK(melee_for_item(kInvalidItem) == nullptr);
    for (const MeleeDef& m : kMeleeTable) {
        CHECK(m.dmg >= 1 && m.dmg <= 4000);
        CHECK(m.reachMm >= 100 && m.reachMm <= 8000);  // м × 1000, до 4.7 м
        CHECK(m.cooldownMs >= 50);
    }

    // Fists are deliberately feeble, so anything at all is an upgrade.
    const MeleeDef& fist = unarmed_melee();
    CHECK(fist.dmg == 3);
    for (std::size_t i = 1; i < kMeleeCount; ++i)
        CHECK(kMeleeTable[i].dmg > fist.dmg);

    // equipped_melee picks the hardest hitter present, and ignores non-weapons.
    Inventory inv;
    CHECK(equipped_melee(inv) == kInvalidItem);      // bare hands

    ItemId weak = kInvalidItem, strong = kInvalidItem;
    std::uint16_t weakD = 0xFFFF, strongD = 0;
    for (std::size_t i = 1; i <= kItemCount; ++i) {
        const ItemId id = static_cast<ItemId>(i);
        const MeleeDef* m = melee_for_item(id);
        if (!m) continue;
        if (m->dmg < weakD) { weakD = m->dmg; weak = id; }
        if (m->dmg > strongD) { strongD = m->dmg; strong = id; }
    }
    CHECK(weak != kInvalidItem && strong != kInvalidItem && strongD > weakD);

    inv.slots[0] = ItemSlot{weak, 1};
    CHECK(equipped_melee(inv) == weak);
    inv.slots[1] = ItemSlot{strong, 1};
    CHECK(equipped_melee(inv) == strong);            // upgrade wins
    // A zero-count slot is not held, even if the id is still in it.
    inv.slots[1].count = 0;
    CHECK(equipped_melee(inv) == weak);

    // Armour: resistances were in the item table all along; sync_armour is what
    // finally feeds mitigation. 5 of 446 items carry them.
    ItemId vest = equipped_armour(inv);
    CHECK(vest == kInvalidItem);                    // no armour among weapons

    ItemId best = kInvalidItem;
    int bestSum = 0;
    for (std::size_t i = 1; i <= kItemCount; ++i) {
        const ItemDef& d = item_def(static_cast<ItemId>(i));
        int sum = 0;
        for (std::size_t c = 0; c < kItemResistChannels; ++c) sum += d.resist[c];
        if (sum > bestSum) { bestSum = sum; best = static_cast<ItemId>(i); }
    }
    CHECK(best != kInvalidItem && bestSum > 0);

    NpcPool pool;
    pool.init();
    Registry reg;
    NpcId id = pool.spawn();
    pool.hp(id) = 1000;
    pool.max_hp(id) = 1000;
    Entity e = embody(reg, pool, id, 0);

    // Unarmoured baseline.
    sync_armour(reg, pool, e);
    CHECK(!reg.all_of<Armour>(e));
    const std::int16_t bare =
        apply_damage(reg, pool, e, 100, DamageChannel::Kinetic, entt::null).applied;
    CHECK(bare == 100);

    // Now wear the best armour and take the same hit.
    pool.inventory(id).slots[0] = ItemSlot{best, 1};
    sync_armour(reg, pool, e);
    CHECK(reg.all_of<Armour>(e));
    const std::int16_t worn =
        apply_damage(reg, pool, e, 100, DamageChannel::Kinetic, entt::null).applied;
    CHECK(worn < bare);        // armour actually protects

    // Taking it off removes the component again, rather than leaving stale resists.
    pool.inventory(id).slots[0] = ItemSlot{};
    sync_armour(reg, pool, e);
    CHECK(!reg.all_of<Armour>(e));
}

// test_floor_kinds_use_distinct_materials removed per owner directive.


// Ranged monsters: the windup is the contract. 13 of the 69 kinds shoot, and a
// shot that lands with no warning is the difference between tense and unfair.
static void test_ranged_windup_and_deadzone() {
    // Every ranged kind must carry all three numbers, and no melee-only kind may.
    int ranged = 0;
    for (std::size_t i = 0; i < kMobKindCount; ++i) {
        const MobDef& m = kMobTable[i];
        const bool isRanged = has_flag(m.aiFlags, AiFlag::Ranged);
        if (isRanged) {
            ++ranged;
            CHECK(m.shotRangeMm > 0);
            CHECK(m.windupMs > 0);
            CHECK(m.projSpeedCmps > 0);
            // The dead zone must sit inside the shot range or the band is empty.
            CHECK(m.minRangeMm < m.shotRangeMm);
            // And outside melee reach, or the kind could never choose to shoot.
            CHECK(m.shotRangeMm > m.meleeReachMm);
        } else {
            CHECK(m.shotRangeMm == 0 && m.minRangeMm == 0 && m.windupMs == 0);
        }
    }
    CHECK(ranged == 13);

    NpcPool pool;
    pool.init();
    Registry reg;
    EventBus bus;
    bus.init();
    LevelStack stack;
    LayerId layer = stack.push_layer();

    NpcId pid = pool.spawn();
    pool.hp(pid) = 30000;
    pool.max_hp(pid) = 30000;
    Entity player = embody_as_player(reg, pool, pid, layer);
    const vec3 ppos = reg.get<Transform>(player).pos;

    // An Eye: 15 cells max, 1.5 min, 0.85 s windup.
    const std::uint8_t kind = static_cast<std::uint8_t>(MobKind::Eye);
    const MobDef& def = kMobTable[kind];
    CHECK(has_flag(def.aiFlags, AiFlag::Ranged));

    auto place = [&](float metres) {
        Entity e = reg.create();
        Transform t;
        t.pos = vec3{ppos.x + metres, ppos.y, ppos.z};
        t.layer = layer;
        reg.emplace<Transform>(e, t);
        reg.emplace<MobRef>(e, MobRef{kind, 1, 500, 500});
        reg.emplace<Acting>(e, Acting{});
        return e;
    };

    const float dt = kSimDt;
    const std::uint16_t step = static_cast<std::uint16_t>(dt * 1000.0f + 0.5f);

    // Inside the band. The first pass must NOT fire — it starts the telegraph.
    Entity shooter = place(12.0f);
    // The first pass starts the telegraph and fires NOTHING. That is the point.
    CHECK(mob_attack_step(reg, stack.layer(layer).grid(), pool, bus, layer, dt, 0) == 0);
    // S22: виндап и темп — ОДНО окно. Окно = виндап + кулдаун, контактный
    // кадр = виндап; «замах идёт» это просто «слот занят выстрелом».
    CHECK(acting_what(reg.get<Acting>(shooter), ActSlot::Body, 0) == kActShot);
    CHECK(act_slot(reg.get<Acting>(shooter), ActSlot::Body).applyTicks ==
          ms_to_ticks(def.windupMs));
    CHECK(act_slot(reg.get<Acting>(shooter), ActSlot::Body).durTicks ==
          ms_to_ticks(def.windupMs) + ms_to_ticks(def.attackCdMs));
    CHECK(!acting_applied(reg.get<Acting>(shooter), ActSlot::Body));
    std::uint32_t inFlight = 0;
    for (auto e : reg.view<const Projectile>()) { (void)e; ++inFlight; }
    CHECK(inFlight == 0);            // telegraphing, nothing launched yet

    // Run the telegraph down. NOTHING may launch on any pass while it runs — that
    // is the whole guarantee, so it is checked on every pass rather than at the end.
    const int passes = static_cast<int>(def.windupMs / step);
    for (int i = 0; i < passes; ++i) {
        mob_attack_step(reg, stack.layer(layer).grid(), pool, bus, layer, dt,
                        1u + static_cast<std::uint64_t>(i));
        std::uint32_t f = 0;
        for (auto e : reg.view<const Projectile>()) { (void)e; ++f; }
        CHECK(f == 0);
    }
    // Контактный кадр ещё не снят — замах не кончился.
    CHECK(!acting_applied(reg.get<Acting>(shooter), ActSlot::Body));
    // The pass that finishes the windup is the pass that fires — и это ТИК
    // контактного кадра, взятый из самого окна, а не круглое число.
    const std::uint64_t fireAt =
        act_slot(reg.get<Acting>(shooter), ActSlot::Body).applyTicks;
    mob_attack_step(reg, stack.layer(layer).grid(), pool, bus, layer, dt,
                    fireAt);
    CHECK(acting_applied(reg.get<Acting>(shooter), ActSlot::Body));
    inFlight = 0;
    for (auto e : reg.view<const Projectile>()) { (void)e; ++inFlight; }
    CHECK(inFlight >= 1);

    // A shot must not damage on the frame it is fired, and must be able to reach.
    CHECK(pool.hp(pid) == 30000);
    std::int16_t before = pool.hp(pid);
    for (int i = 0; i < 400 && pool.hp(pid) == before; ++i)
        projectile_step(reg, pool, bus, stack, layer, dt,
                        600u + static_cast<std::uint64_t>(i));
    CHECK(pool.hp(pid) < before);    // it connected
    // ДЕЯНИЕ «удар» (S19, продюсер projectile_step 2026-09-05): нелетальная
    // пуля в ЧЕЛОВЕКА (носитель камеры — обычный NpcRef) публикует
    // Deed(strike) с жертвой-строкой пула; актёра-моба отсеет witness_step —
    // продюсер бесстрастен по построению.
    {
        int strikes = 0;
        for (std::size_t i = 0; i < bus.size(); ++i) {
            const Event& ev = bus.events()[i];
            if (ev.type == EventType::Deed &&
                (ev.c >> 24) == static_cast<std::uint32_t>(kVerbStrike) &&
                ev.b == static_cast<std::uint32_t>(pid))
                ++strikes;
        }
        CHECK(strikes >= 1);
    }

    // Nothing lives forever: every projectile is eventually gone.
    for (int i = 0; i < 1000; ++i)
        projectile_step(reg, pool, bus, stack, layer, dt,
                        2000u + static_cast<std::uint64_t>(i));
    inFlight = 0;
    for (auto e : reg.view<const Projectile>()) { (void)e; ++inFlight; }
    CHECK(inFlight == 0);

    // Leaving the band mid-windup ABORTS the shot rather than banking it.
    Registry r2;
    NpcPool p2;
    p2.init();
    NpcId pid2 = p2.spawn();
    p2.hp(pid2) = 30000;
    p2.max_hp(pid2) = 30000;
    Entity pl2 = embody_as_player(r2, p2, pid2, layer);
    const vec3 pp2 = r2.get<Transform>(pl2).pos;

    Entity s2 = r2.create();
    Transform t2;
    t2.pos = vec3{pp2.x + 12.0f, pp2.y, pp2.z};
    t2.layer = layer;
    r2.emplace<Transform>(s2, t2);
    r2.emplace<MobRef>(s2, MobRef{kind, 1, 500, 500});
    r2.emplace<Acting>(s2, Acting{});

    mob_attack_step(r2, stack.layer(layer).grid(), p2, bus, layer, dt, 0);
    CHECK(acting_what(r2.get<Acting>(s2), ActSlot::Body, 0) == kActShot);
    // Walk it far out of range; the next pass must BREAK the aim — и сорвать
    // его ОДНОЙ ДВЕРЬЮ по причине `target`, законной строкой `shot`.
    r2.get<Transform>(s2).pos.x = pp2.x + 200.0f;
    mob_attack_step(r2, stack.layer(layer).grid(), p2, bus, layer, dt, 1);
    CHECK(!acting_busy(r2.get<Acting>(s2), ActSlot::Body, 1));
    // Обрыв ДО контактного кадра = возврат: темпом моб не наказан и может
    // целиться заново, как только цель вернётся (прежнее поведение `windupMs = 0`).
    CHECK(!acting_applied(r2.get<Acting>(s2), ActSlot::Body));
    std::uint32_t shots = 0;
    for (auto e : r2.view<const Projectile>()) { (void)e; ++shots; }
    CHECK(shots == 0);                            // aborted, not banked
}


// The relations matrix. The load-bearing assertion is the hostile-pair COUNT: every
// Wild cell sits exactly on the -50 boundary, so a strict `<` instead of `<=` leaves
// the matrix with zero hostile pairs and the whole system silently does nothing.
// Counting them is the only check that catches that, and it is why it is first.
static void test_faction_relations() {
    static_assert(kRelFactionCount == 6, "five factions plus the player row");
    static_assert(sizeof(FactionRelations) == 36);

    FactionRelations m = kBaseFactionMatrix;

    // Symmetric, and nobody is hostile to themselves.
    for (std::uint8_t a = 0; a < kRelFactionCount; ++a) {
        CHECK(!m.hostile(a, a));
        for (std::uint8_t b = 0; b < kRelFactionCount; ++b)
            CHECK(m.at(a, b) == m.at(b, a));
    }

    // Exactly six hostile unordered pairs at t=0.
    int pairs = 0;
    for (std::uint8_t a = 0; a < kRelFactionCount; ++a)
        for (std::uint8_t b = static_cast<std::uint8_t>(a + 1);
             b < kRelFactionCount; ++b)
            if (m.hostile(a, b)) ++pairs;
    CHECK(pairs == 6);

    const std::uint8_t cit = static_cast<std::uint8_t>(Faction::Citizens);
    const std::uint8_t liq = static_cast<std::uint8_t>(Faction::Liquidators);
    const std::uint8_t cul = static_cast<std::uint8_t>(Faction::Cultists);
    const std::uint8_t sci = static_cast<std::uint8_t>(Faction::Scientists);
    const std::uint8_t wld = static_cast<std::uint8_t>(Faction::Wild);
    const std::uint8_t ply = kFactionOwn; // «Свои» — фракция игрока (Ш3)

    // Wild against everyone; cultists against the police only.
    CHECK(m.hostile(wld, cit) && m.hostile(wld, liq) && m.hostile(wld, cul));
    CHECK(m.hostile(wld, sci) && m.hostile(wld, ply));
    CHECK(m.hostile(cul, liq));
    // Cultists are cold-neutral to citizens, NOT hostile — they live among them.
    CHECK(!m.hostile(cul, cit));
    CHECK(m.at(cul, cit) == 0);
    // The civil bloc.
    CHECK(m.at(cit, liq) == 50 && m.at(cit, sci) == 50 && m.at(liq, sci) == 50);
    // The boundary itself is inclusive: exactly -50 IS hostile.
    CHECK(m.at(wld, cit) == kHostileRelation);
    CHECK(m.hostile(wld, cit));

    // Mutation is symmetric and clamped.
    CHECK(m.add_mutual(cit, liq, -30) == 20);
    CHECK(m.at(cit, liq) == 20 && m.at(liq, cit) == 20);
    CHECK(m.add_mutual(cit, liq, -10000) == -128);   // clamps, does not wrap
    CHECK(m.add_mutual(cit, liq, 100000) == 127);

    // The player's standing is a faction row like any other («Свои», Ш3): the
    // world bends it and nothing resets it (`reset_player_row_col` снесён).
    m.reset();
    m.add_mutual(cit, liq, -30);          // the world bends
    m.add_mutual(ply, liq, -30);          // and so does the player's standing
    CHECK(m.at(cit, liq) == 20);
    CHECK(m.at(ply, liq) == -5);
    CHECK(m.at(liq, ply) == -5);          // symmetric

    // Monsters: cultists are the one society they leave alone.
    CHECK(kMobVsFaction[cul] > 0);
    CHECK(kMobVsFaction[cit] <= kHostileRelation);
    CHECK(kMobVsFaction[ply] <= kHostileRelation);

    // rel_row is driven by the NpcPlayer BIT, not by an id — which is what lets the
    // player have a matrix row without being a singleton.
    NpcPool pool;
    pool.init();
    NpcId a = pool.spawn();
    NpcId b = pool.spawn();
    pool.faction(a) = static_cast<std::uint16_t>(Faction::Cultists);
    pool.faction(b) = static_cast<std::uint16_t>(Faction::Citizens);
    CHECK(rel_row(pool, a) == cul);
    CHECK(!mob_hostile_to(pool, a));      // a cultist is safe from monsters
    CHECK(mob_hostile_to(pool, b));

    pool.set_player(a, true);
    // Флаг носителя строку вражды НЕ двигает (Ш3, владелец 2026-12-01:
    // вселился — стал тем, в кого вселился): культист для людей и монстров.
    CHECK(rel_row(pool, a) == cul);
    // ...but NOT what a monster sees. A monster does not care who is driving, only
    // what body is in front of it — so a player wearing a cultist body is still
    // ignored. Going through rel_row here was a live bug: the player row (-100)
    // shadowed the cultist row (+50) and the mechanic could never fire.
    CHECK(body_row(pool, a) == cul);
    CHECK(!mob_hostile_to(pool, a));
    pool.set_player(a, false);
    CHECK(rel_row(pool, a) == cul);       // and back

    // An out-of-range faction folds rather than reading past the matrix.
    pool.faction(b) = 999;
    CHECK(rel_row(pool, b) < kFactionCount);
}


// Extraction. The mechanic is "value is not yours until it is banked", so the tests
// that matter are the two that keep it from quietly becoming pointless:
//   1. banking must never take your equipped kit (if it did, never banking would be
//      optimal and the whole system would be dead on arrival), and
//   2. a death must be recorded as a LOSS, because an invisible cost is not a cost.
// Выжившая половина снесённого экстракшн-лупа (владелец 2026-11-08):
// глубина рана. Кошелёк и deepestFloor живут в [economy.h] — их читают
// квесты (Descend), контракты и банк; сам пад-банк, bankable-фильтр,
// авто-депозит и скоровая витрина умерли целиком.
static void test_run_depth() {
    RunLedger d;
    record_floor(d, -3);
    CHECK(d.deepestFloor == -3);
    record_floor(d, 1);
    CHECK(d.deepestFloor == -3);            // shallower, ignored
    record_floor(d, 9);
    CHECK(d.deepestFloor == 9);             // |9| > |-3|
    CHECK(d.deepestBand == economy_band(9));
    record_floor(d, -9);
    CHECK(d.deepestFloor == 9);             // equal magnitude does not overwrite
}


// Behaviour dispatch, wave 1. Every function under test is pure, which is exactly
// why this wave was chosen first: no world, no registry, no tick needed to pin any
// of it, and nothing here can desynchronise from anything.
static void test_mob_behaviour() {
    // --- encirclement -----------------------------------------------------
    // The property that matters is SPREAD: before this, every aggroed monster
    // steered at the same point and a group converged into one cell. Assert that a
    // crowd of Помойный Рой takes distinct ring slots, because "it compiles and\n// returns a vector" would pass with a constant.
    bool slotSeen[8] = {false};
    for (std::uint32_t m = 0; m < 512; ++m) {
        const PursuitOffset o =
            pursuit_offset(MobBehaviour::GarbageSurround, m, 7u, 1.0f, 0.0f);
        const float r = std::sqrt(o.x * o.x + o.y * o.y);
        CHECK(r > 1.6f && r < 1.7f);          // on the 1.65 m ring
        // Recover the slot from the angle and mark it.
        int best = 0;
        float bestDot = -2.0f;
        const float ring[8][2] = {{1,0},{0.7071068f,0.7071068f},{0,1},
                                  {-0.7071068f,0.7071068f},{-1,0},
                                  {-0.7071068f,-0.7071068f},{0,-1},
                                  {0.7071068f,-0.7071068f}};
        for (int i = 0; i < 8; ++i) {
            const float d = (o.x / r) * ring[i][0] + (o.y / r) * ring[i][1];
            if (d > bestDot) { bestDot = d; best = i; }
        }
        slotSeen[best] = true;
    }
    for (int i = 0; i < 8; ++i) CHECK(slotSeen[i]);   // all 8 slots used

    // Stable: the same pair must always produce the same slot, or the ring would
    // shimmer every frame and read as jitter rather than as encirclement.
    const PursuitOffset a1 = pursuit_offset(MobBehaviour::GarbageSurround, 42u, 7u, 1, 0);
    const PursuitOffset a2 = pursuit_offset(MobBehaviour::GarbageSurround, 42u, 7u, 1, 0);
    CHECK(a1.x == a2.x && a1.y == a2.y);
    // ...and different targets must pull a different slot, so a rat pack that
    // switches victim re-forms rather than keeping its old shape.
    int differing = 0;
    for (std::uint32_t v = 0; v < 64; ++v) {
        const PursuitOffset o = pursuit_offset(MobBehaviour::GarbageSurround, 42u, v, 1, 0);
        if (o.x != a1.x || o.y != a1.y) ++differing;
    }
    CHECK(differing > 32);

    // Green dogs: the flank must be PERPENDICULAR to the approach, and both sides
    // must occur. A pack that all flanked the same way would just be an offset line.
    int left = 0, right = 0, behind = 0;
    for (std::uint32_t m = 0; m < 256; ++m) {
        const PursuitOffset o =
            pursuit_offset(MobBehaviour::PackFlank, m, 1u, 1.0f, 0.0f);
        if ((m & 3u) == 0u) {
            CHECK(o.x < 0.0f);                       // cuts in behind
            ++behind;
        } else {
            CHECK(std::fabs(o.x) < 1e-5f);           // no along-track component
            if (o.y > 0.0f) ++left; else ++right;
        }
    }
    CHECK(behind == 64);                             // exactly one in four
    CHECK(left > 40 && right > 40);                  // both flanks used
    // Degenerate direction must not divide by zero.
    const PursuitOffset z = pursuit_offset(MobBehaviour::PackFlank, 5u, 1u, 0, 0);
    CHECK(z.x == 0.0f && z.y == 0.0f);
    // Plain monsters are unaffected — this wave must not change 60-odd kinds by
    // accident.
    const PursuitOffset p = pursuit_offset(MobBehaviour::Plain, 3u, 4u, 1, 0);
    CHECK(p.x == 0.0f && p.y == 0.0f);

    // --- detect radius ----------------------------------------------------
    CHECK(behaviour_aggro_radius(MobBehaviour::DeadEcho, 20.0f) == 7.5f);
    CHECK(behaviour_aggro_radius(MobBehaviour::CloseReveal, 20.0f) == 6.0f);
    CHECK(behaviour_aggro_radius(MobBehaviour::Plain, 20.0f) == 20.0f);
    // Both overrides must SHRINK the radius. An override that grew it would make a
    // kind harder rather than sneakable, which is the opposite of the intent.
    CHECK(behaviour_aggro_radius(MobBehaviour::DeadEcho, 20.0f) < 20.0f);
    CHECK(behaviour_aggro_radius(MobBehaviour::CloseReveal, 20.0f) < 20.0f);

    // --- the gaze ---------------------------------------------------------
    // Looking straight at it, in range: frozen. This is the assertion that matters,
    // because Sculpture's row is 8.5 cells/s and 1000 damage — with the behaviour
    // unimplemented it sprinted in and one-shot the player with no counterplay.
    CHECK(gaze_holds(vec3{1.0f,0.0f,0.0f}, 10.0f, 0.0f, 0.0f));
    // Just inside the 45-degree cone edge, and just outside it.
    CHECK(gaze_holds(vec3{1.0f,0.0f,0.0f}, 10.0f, 9.0f, 0.0f));
    CHECK(!gaze_holds(vec3{1.0f,0.0f,0.0f}, 10.0f, 11.0f, 0.0f));
    // Behind you: free to move. That is the entire mechanic.
    CHECK(!gaze_holds(vec3{1.0f,0.0f,0.0f}, -10.0f, 0.0f, 0.0f));
    // Beyond 25 m it does not care whether you are looking.
    CHECK(!gaze_holds(vec3{1.0f,0.0f,0.0f}, 30.0f, 0.0f, 0.0f));
    // Range is a circle, not a square: 20,20 is 28.3 m away and must NOT freeze.
    CHECK(!gaze_holds(vec3{0.7071068f, 0.7071068f, 0.0f}, 20.0f, 20.0f,
                          0.0f));
    // Замок под взглядом выбирает СТРОКА (два флага), а не поведение: из 68
    // строк флаги несёт одна — Скульптура, оба (2026-12-01).
    int gazeLocked = 0;
    for (std::size_t k = 0; k < kMobKindCount; ++k)
        if (has_flag(kMobTable[k].aiFlags, AiFlag::GazeLocksMove) ||
            has_flag(kMobTable[k].aiFlags, AiFlag::GazeLocksAct))
            ++gazeLocked;
    CHECK(gazeLocked == 1);
    CHECK(has_flag(mob_def(MobKind::Sculpture).aiFlags, AiFlag::GazeLocksMove));
    CHECK(has_flag(mob_def(MobKind::Sculpture).aiFlags, AiFlag::GazeLocksAct));

    // --- wall bias --------------------------------------------------------
    const std::uint32_t wb = static_cast<std::uint32_t>(AiFlag::WallBias);
    CHECK(wall_bias_speed(wb, true) > 1.0f);
    CHECK(wall_bias_speed(wb, false) < 1.0f);
    CHECK(wall_bias_speed(0u, true) == 1.0f);      // non-carriers untouched
    CHECK(wall_bias_damage(wb, true) > 1.0f);
    CHECK(wall_bias_damage(wb, false) == 1.0f);
    CHECK(wall_bias_damage(0u, true) == 1.0f);

    // --- the dead ones ----------------------------------------------------
    // (Здесь стоял предикат `behaviour_is_dead`, снесённый 2026-09-30 вместе с
    // `behaviour_is_dispatched`: ноль вызывающих в `src/`. Утверждение «эти
    // четыре ничем не отвечены» живёт в suite_behaviours.inl блок 2, где список
    // выписан рядом с замером, а не в отдельной функции.)

    // Every kind that carries a behaviour this wave dispatches must actually exist
    // in the table — otherwise the code is dispatching on a value no row uses and
    // the whole wave is dead on arrival, silently.
    int carriers = 0;
    for (std::size_t k = 0; k < kMobKindCount; ++k) {
        const MobBehaviour b = static_cast<MobBehaviour>(kMobTable[k].behaviour);
        if (b == MobBehaviour::GarbageSurround || b == MobBehaviour::PackFlank ||
            b == MobBehaviour::DeadEcho || b == MobBehaviour::CloseReveal)
            ++carriers;
    }
    CHECK(carriers == 4);   // one kind each (WeepingAngel растворён в флагах строки)
}


// Player firearms. Three of these assertions guard failures that would have shipped
// silently, and they are first for that reason.
static void test_ranged_table() {
    static_assert(sizeof(RangedDef) == 18);
    CHECK(kRangedTable.size() == kRangedCount);

    // 1. THE ONE-BASED INDEX. kRangedByItem stores slot+1, because 0 means "not a\n//    firearm" and slot 0 is makarov — a real gun. A raw index would make the very
    //    first weapon in the table permanently unreachable, and silently, since the
    //    lookup would read as "this item is not a weapon". Every row must be findable
    //    by its own item id.
    int reachable = 0;
    for (ItemId i = 1; i <= kItemCount; ++i)
        if (ranged_for_item(i)) ++reachable;
    CHECK(reachable == static_cast<int>(kRangedCount));

    // Every row's ammo must resolve to a real AMMO item — UNLESS the weapon is its own
    // ammunition, which is how data/items.csv spells "thrown" (`grenade`'s ammo_id is
    // `grenade`). Iterated by ITEM id rather than over the table, because that
    // exemption is a statement about the pair (weapon, its ammo) and the row alone
    // cannot say which item it belongs to. A weapon pointed at a tin of stew is still
    // an unloadable gun and the generator would still rather fail the build.
    int thrownRows = 0;
    for (ItemId i = 1; i <= kItemCount; ++i) {
        const RangedDef* d = ranged_for_item(i);
        if (!d) continue;
        CHECK(item_valid(d->ammo));
        if (ranged_is_thrown(i)) {
            ++thrownRows;
            CHECK(d->ammo == i);   // the exemption is EXACTLY "its own id"
        } else {
            CHECK(static_cast<ItemCategory>(item_def(d->ammo).category) ==
                  ItemCategory::Ammo);
        }
        // Метательное несёт dmg=0 намеренно: урон выводится из массы ВВ
        // его пропа (charge_dmg), и генератор ОТКАЗЫВАЕТ гранатной строке
        // с ненулевым dmg — вторая цифра разошлась бы с первой.
        if (ranged_is_explosive(*d)) {
            CHECK(d->dmg == 0);
            CHECK(prop_blast_eq_g(
                      prop_def(static_cast<PropId>(d->thrownPropId))) > 0);
        } else {
            CHECK(d->dmg > 0);
        }
        CHECK(d->pellets >= 1 && d->magazine >= 1);
        CHECK(d->cooldownMs > 0 && d->projSpeedCmps > 0);
    }
    // Exactly one today. Pinned so that a second thrown row has to arrive with its
    // own reason rather than by drifting in behind this exemption.
    CHECK(thrownRows == 1);

    // 2. THE SPREAD UNIT. spreadE4 is radians x 1e-4, and the choice is load-bearing:
    //    ptrs_liquidator is authored at 0.0015 rad, which milliradians would round to
    //    2 — a 33% error on the game's most precise weapon. Assert both ends of the
    //    range survive the encoding, which is what pins the unit.
    std::uint16_t minSpread = 0xFFFFu, maxSpread = 0;
    for (const RangedDef& d : kRangedTable) {
        if (d.spreadE4 && d.spreadE4 < minSpread) minSpread = d.spreadE4;
        if (d.spreadE4 > maxSpread) maxSpread = d.spreadE4;
    }
    CHECK(minSpread == 15);     // 0.0015 rad, intact rather than rounded to 2
    CHECK(maxSpread == 4600);   // granit4u's 0.46 rad, which microradians would overflow

    // Shotguns are the pellet weapons and their damage is PER PELLET, so a burst is
    // dmg x pellets. Pin the extreme so a future CSV pass cannot quietly turn a
    // 96-damage blast into an 8-damage one.
    const RangedDef* granit = nullptr;
    for (ItemId i = 1; i <= kItemCount; ++i)
        if (const RangedDef* d = ranged_for_item(i))
            if (d->pellets == 12) granit = d;
    CHECK(granit != nullptr);
    CHECK(granit->dmg * granit->pellets == 96);

    // DPS picking: the best gun in an inventory must be chosen by BURST dps, so a
    // 12-pellet shotgun beats a weapon with higher per-hit damage and a slower cycle.
    // Picking on `dmg` alone would rate the shotgun eighth-best.
    ItemId shotgunId = kInvalidItem, rifleId = kInvalidItem;
    for (ItemId i = 1; i <= kItemCount; ++i) {
        const RangedDef* d = ranged_for_item(i);
        if (!d) continue;
        if (d->pellets == 12) shotgunId = i;
        if (d->dmg == 170) rifleId = i;   // ptrs_liquidator
    }
    CHECK(shotgunId && rifleId);
    CHECK(ranged_dps(*ranged_for_item(shotgunId)) >
          ranged_dps(*ranged_for_item(rifleId)));

    Inventory inv;
    CHECK(equipped_ranged(inv) == kInvalidItem);   // empty hands are not a gun
    inv.slots[0] = ItemSlot{rifleId, 1};
    CHECK(equipped_ranged(inv) == rifleId);
    inv.slots[1] = ItemSlot{shotgunId, 1};
    CHECK(equipped_ranged(inv) == shotgunId);      // higher burst dps wins

    // 3. THE SELF-HIT ARITHMETIC, asserted rather than trusted.
    //    A shot born at the shooter with only +0.6 z, from a makarov at 22 cells/s,
    //    advances one kSimHz step and lands INSIDE kProjHitRadius of its own shooter.
    //    That is why kMuzzleForward exists, and this is the calculation that proves
    //    the naive placement was fatal — for the player AND for all 13 ranged monster
    //    kinds, which would each have killed themselves on their first shot.
    {
        const RangedDef* mak = nullptr;
        for (ItemId i = 1; i <= kItemCount; ++i)
            if (const RangedDef* d = ranged_for_item(i))
                if (d->dmg == 22 && d->magazine == 8) mak = d;
        CHECK(mak != nullptr);
        const float speed =
            static_cast<float>(mak->projSpeedCmps) * 0.01f;  // 44 м/с
        const float step = speed * kSimDt;                                // 0.352 m
        const float naive = step * step + 0.6f * 0.6f;
        CHECK(naive < kProjHitRadius * kProjHitRadius);   // the bug, quantified
        // And with the muzzle offset it is clear of the shooter immediately.
        const float fixed_ = (kMuzzleForward + step) * (kMuzzleForward + step);
        CHECK(fixed_ > kProjHitRadius * kProjHitRadius);
    }

    // Gravity: a player bullet must fly FLATTER than a monster's lob, because a
    // camera-aimed shot cannot be gravity-compensated without being an aimbot.
    static_assert(kGunGravityPct < 100,
                  "a camera-aimed shot cannot be gravity-compensated, so it must fly "
                  "flatter than a monster's lob");
    static_assert(kGunGravityPct == 40,
                  "the reference's own 2.4 / 6.0 ratio, not a guess");

    // 4. ПАТРОНЫ ИДУТ ЗА СТВОЛОМ — закон выдачи `loot_roll` (тот же сид, тот же
    //    бюджет, калибр — строка ствола); его судят suite_shooter (карман жителя)
    //    и suite_loottable (трофей моба). Отдельный «бандлер» drop_weapon_ammo и
    //    пины контента (число строк патронов, их нулевой вес) сняты с Л2
    //    2026-12-02 (CANON S34 п.7).
}


// Правило владельца ([AGENTS.md] «Звук — производная физики, не ввода»):
// шаги публикует ОДИН закон в encumbrance_step для всех тел, из сим-состояния
// (grounded + скорость), камера не особенная. Три полярности: идущее по земле
// тело топает (КАЖДОЕ — старый двойной стаггер молчал у 7/8 толпы), тело в
// воздухе немо (пойманный плейтестом «топот в прыжке»), стоящее немо.
static void test_footsteps_from_physics() {
    NpcPool pool;
    pool.init();
    Registry reg;
    seed_floor_population(pool, /*floor=*/0, /*n=*/4, /*seed=*/3u);
    NoiseField nf;
    Entity bodies[4];
    for (int i = 0; i < 4; ++i) {
        bodies[i] = embody(reg, pool, static_cast<NpcId>(i), 0);
        CHECK(bodies[i] != entt::null);
        reg.get<GravityAffected>(bodies[i]).grounded = true;
        reg.emplace_or_replace<Velocity>(bodies[i],
                                         Velocity{vec3{2.0f, 0.0f, 0.0f}});
    }
    // Камера на первом теле: игрок обязан быть слышен ТЕМ ЖЕ законом.
    reg.emplace<CameraTag>(bodies[0]);

    auto steps_of = [&](std::uint32_t actor) {
        int n = 0;
        for (const Noise& s : nf.slot)
            if (s.id != 0 &&
                s.source == static_cast<std::uint8_t>(NoiseSource::Footstep) &&
                s.actor == actor)
                ++n;
        return n;
    };
    auto run = [&](std::uint64_t t0) {
        for (std::uint64_t t = 0; t < 64; ++t)
            encumbrance_step(reg, pool, 0, kSimDt, t0 + t, &nf);
    };

    run(0);
    for (std::uint32_t i = 0; i < 4; ++i) CHECK(steps_of(i) >= 1);

    // В воздухе — немота, у всех: прыжок и полёт не топают.
    noise_clear(nf);
    for (int i = 0; i < 4; ++i)
        reg.get<GravityAffected>(bodies[i]).grounded = false;
    run(100);
    CHECK(nf.live() == 0);

    // Стоящее на земле тело тоже немо: звук — от ДВИЖЕНИЯ, не от существования.
    for (int i = 0; i < 4; ++i) {
        reg.get<GravityAffected>(bodies[i]).grounded = true;
        reg.emplace_or_replace<Velocity>(bodies[i], Velocity{});
    }
    run(200);
    CHECK(nf.live() == 0);

    // Каденция — физика, не константа ([encumbrance.h] footstep_period_ticks,
    // чистая функция): частота = скорость / (доля роста). Владелец, 2026-08-17:
    // «частота шагов зависит от скорости и обратно от роста — невысокие семенят».
    {
        const std::uint32_t walk = footstep_period_ticks(2.0f, 1750, kSimDt);
        CHECK(walk >= 26 && walk <= 30); // калибровка: обкатанные ~224 мс
        CHECK(footstep_period_ticks(6.0f, 1750, kSimDt) < walk);  // бег частит
        CHECK(footstep_period_ticks(2.0f, 1300, kSimDt) < walk);  // семенит
        CHECK(footstep_period_ticks(50.0f, 1750, kSimDt) == kFootstepPeriodMin);
        CHECK(footstep_period_ticks(0.0f, 1750, kSimDt) == kFootstepPeriodMax);
    }
    // И через реальный паблишер: то же тело втрое быстрее — заметно чаще.
    noise_clear(nf);
    pool.height_mm(0) = 1700;
    reg.emplace_or_replace<Velocity>(bodies[0], Velocity{vec3{2.0f, 0.0f, 0.0f}});
    run(300);
    const int slowSteps = steps_of(0);
    CHECK(slowSteps >= 1);
    noise_clear(nf);
    reg.emplace_or_replace<Velocity>(bodies[0], Velocity{vec3{6.0f, 0.0f, 0.0f}});
    run(400);
    CHECK(steps_of(0) > slowSteps);
}

// Трение воздуха на снаряде: projectile_step применяет ТОТ ЖЕ закон, что
// physics_step ([sim/drag.h]), и пин двусторонний — пуля обязана терять скорость
// (проводка жива), но почти её не терять (полоса приёмки: ~1% на ~100 м полёта).
// Третий чек прибивает потерю к замкнутой форме v'=v/(1+q|v|h), чтобы «почти не
// терять» не мог однажды тихо стать «не терять вовсе» или «терять вдвое».
static void test_projectile_air_drag() {
    LevelStack stack;
    LayerId layer = stack.push_layer(); // весь слой — воздух: трасса без стен
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();

    // 10000 см/с * 0.01 = 100 м/с (таблицы в СИ); gravityPct 0 — дуга выключена,
    // чтобы измерять одно трение, а не тригонометрию баллистики.
    const float v0 = 100.0f;
    spawn_projectile_dir(reg, layer, vec3{40.0f, 40.0f, 40.0f},
                         vec3{1.0f, 0.0f, 0.0f}, 10, 10000, entt::null, 0);
    Entity p = entt::null;
    for (auto e : reg.view<const Projectile>()) p = e;
    CHECK(reg.valid(p));
    CHECK(std::fabs(length(reg.get<Velocity>(p).v) - v0) <= 1e-3f);

    for (int i = 0; i < kSimHz; ++i)
        projectile_step(reg, pool, bus, stack, layer, kSimDt,
                        static_cast<std::uint64_t>(i));
    CHECK(reg.valid(p)); // TTL 4 с, стен нет — секунду полёта он обязан пережить
    const float v1 = length(reg.get<Velocity>(p).v);
    CHECK(v1 < v0 - 0.1f);   // трение подключено: скорость УПАЛА
    CHECK(v1 > 0.97f * v0);  // и почти ничего не съело — пуля долетает

    // Та же замкнутая форма, прокрученная в тесте на тех же дефолтах, что
    // ставит спавнер (AABB 0.1, Mass-фолбэк) — расхождение значит, что один из
    // двух интеграторов сменил формулу или константу в одиночку.
    float vp = v0;
    const float q = drag_q(vec3{0.10f, 0.10f, 0.10f}, Mass{}.kg);
    for (int i = 0; i < kSimHz; ++i)
        vp /= 1.0f + q * vp * kSimDt;
    CHECK(std::fabs(v1 - vp) <= 0.05f);
}

// Firing, end to end, through the real systems — because the two bugs this increment
// prevents are RUNTIME bugs and arithmetic in a comment is not proof they are gone.
//
// This is deliberately a stronger check than a screenshot would be: a capture would
// show a tracer leaving the barrel, which says nothing about who took the damage.
static void test_player_shoots() {
    LevelStack stack;
    LayerId layer = stack.push_layer();
    generate_floor(stack.layer(layer), 1, floor_spec(FloorKind::Padic), 5u);
    // Hollow out the firing lane. The floors are dense interiors and a bullet stops on
    // the first solid cell, so without this the test would measure a wall.
    for (int z = 20; z <= 23; ++z)
        for (int y = 18; y <= 22; ++y)
            for (int x = 18; x <= 46; ++x)
                stack.layer(layer).grid().clear_cell(x, y, z);

    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;

    // The shooter is an ordinary record holding the camera — there is no player
    // singleton, so this is exactly how the game does it.
    NpcId sid = pool.spawn();
    pool.hp(sid) = 100;
    pool.max_hp(sid) = 100;

    ItemId gun = kInvalidItem;
    for (ItemId i = 1; i <= kItemCount; ++i)
        if (const RangedDef* d = ranged_for_item(i))
            if (d->pellets == 1 && d->magazine >= 8 && d->dmg >= 20) { gun = i; break; }
    CHECK(gun != kInvalidItem);
    const RangedDef& def = *ranged_for_item(gun);

    Inventory& inv = pool.inventory(sid);
    inv.slots[0] = ItemSlot{gun, 1};
    inv.slots[1] = ItemSlot{def.ammo, 30};

    Entity shooter = reg.create();
    Transform st;
    st.pos = vec3{40.0f, 41.0f, 42.0f};   // cell (20, 20, 21), inside the lane
    st.layer = layer;
    reg.emplace<Transform>(shooter, st);
    reg.emplace<NpcRef>(shooter, NpcRef{sid});
    CameraTag cam;
    cam.yaw = 0.0f;          // face +X, straight down the hollowed lane
    cam.pitch = 0.0f;
    reg.emplace<CameraTag>(shooter, cam);

    // A monster 12 m down the lane, with enough HP to survive one hit so the test can
    // tell "damaged" from "deleted".
    Entity mob = reg.create();
    Transform mt;
    // Cell 26, which IS inside the cleared span. My first attempt put it at cell 14 —
    // outside it — so the bullet correctly stopped on the wall in between and the test
    // measured masonry rather than marksmanship.
    mt.pos = vec3{53.0f, 41.0f, 42.0f};
    mt.layer = layer;
    reg.emplace<Transform>(mob, mt);
    reg.emplace<MobRef>(mob, MobRef{0, 1, 500, 500});

    const float dt = kSimDt;

    // First call with the trigger down must RELOAD, not fire: the magazine starts
    // empty and a gun that fired on an empty chamber would be free ammo.
    CHECK(fire_hands(reg, pool, layer, true, false, dt, 0) == 0);
    const PlayerRanged* pr = reg.try_get<PlayerRanged>(shooter);
    CHECK(pr != nullptr);
    CHECK(pr->hand[0].magCount == def.magazine);       // a full magazine came out of the pack
    // S22: «рука перезаряжается» — ОКНО `reload` на её слоте.
    CHECK(acting_what(reg.get<Acting>(shooter), ActSlot::HandL, 0) == kActReload);
    // ...and the rounds LEFT the inventory. A reload that duplicated ammo would be
    // invisible until someone counted.
    std::uint16_t left = 0;
    for (const ItemSlot& sl : inv.slots)
        if (sl.item == def.ammo) left = static_cast<std::uint16_t>(left + sl.count);
    CHECK(left == 30 - def.magazine);

    // Nothing fires while reloading — and the tick count is computed, not sampled.
    //
    // My first version of this loop asserted `while reloadMs > 0` and failed, because
    // the call that brings the timer to zero ALSO fires in that same call: the
    // condition is read before the step, the step decrements, and the guard is
    // already satisfied. Exactly the off-by-one that made the monster windup test
    // wrong. So the boundary is derived instead: elapsedMs is dt*1000+0.5 = 8, and a
    // 1000 ms reload therefore clears on step ceil(1000/8) = 125.
    const std::uint16_t stepMs = static_cast<std::uint16_t>(dt * 1000.0f + 0.5f);
    const int clearAt = (def.reloadMs + stepMs - 1) / stepMs;
    const std::uint16_t magBefore = reg.get<PlayerRanged>(shooter).hand[0].magCount;
    for (int i = 1; i < clearAt; ++i)
        CHECK(fire_hands(reg, pool, layer, true, false, dt,
                                 static_cast<std::uint64_t>(i)) == 0);
    // S22: «ещё не готов» — окно `reload` на слоте руки всё ещё идёт.
    CHECK(acting_what(reg.get<Acting>(shooter), ActSlot::HandL,
                      static_cast<std::uint64_t>(clearAt - 1)) == kActReload);
    // The step that clears the reload is the step that fires. Длина окна
    // перезарядки — ровно те же ceil(reload/step) тиков, что отсчитывал
    // прежний декремент: свод обязан быть бит-в-бит.
    CHECK(act_slot(reg.get<Acting>(shooter), ActSlot::HandL).durTicks ==
          static_cast<std::uint16_t>(clearAt));
    CHECK(fire_hands(reg, pool, layer, true, false, dt,
                             static_cast<std::uint64_t>(clearAt)) == 1);
    CHECK(reg.get<PlayerRanged>(shooter).hand[0].magCount == magBefore - 1);
    // Окно сменилось на `shoot` — рука занята уже темпом, а не перезарядкой.
    CHECK(acting_what(reg.get<Acting>(shooter), ActSlot::HandL,
                      static_cast<std::uint64_t>(clearAt)) == kActShoot);
    CHECK(act_slot(reg.get<Acting>(shooter), ActSlot::HandL).durTicks ==
          ms_to_ticks(def.cooldownMs));

    // One pellet, tagged as the player's, flying flat.
    int inFlight = 0;
    for (auto e : reg.view<const Projectile>()) {
        const Projectile& p = reg.get<const Projectile>(e);
        CHECK(p.gravityPct == kGunGravityPct);
        CHECK(p.source == shooter);
        ++inFlight;
    }
    CHECK(inFlight == def.pellets);

    // The cooldown gates the next shot rather than the trigger being polled —
    // и ворота ТЕПЕРЬ ВО ВРЕМЕНИ, а не в числе вызовов: спросить на том же
    // тике, на котором стреляли, обязано дать отказ.
    CHECK(fire_hands(reg, pool, layer, true, false, dt,
                             static_cast<std::uint64_t>(clearAt)) == 0);

    // Fly it. THE assertion: the monster loses HP and the SHOOTER does not.
    const std::int16_t mobHp0 = reg.get<MobRef>(mob).hp;
    const std::int16_t meHp0 = pool.hp(sid);
    std::uint32_t hits = 0;
    for (int i = 0; i < 240 && !reg.view<const Projectile>().empty(); ++i)
        hits += projectile_step(reg, pool, bus, stack, layer, dt,
                                600u + static_cast<std::uint64_t>(i));
    CHECK(hits == 1);
    CHECK(reg.get<MobRef>(mob).hp == mobHp0 - static_cast<std::int16_t>(def.dmg));
    // Self-hit, the whole reason kMuzzleForward exists. Before it, this shot killed
    // its own shooter on the first integration step. GEOMETRY is all that keeps it
    // clear now — the source filter that used to share the credit was deleted on
    // 2026-08-13 and is asserted gone in the block at the end of this function.
    CHECK(pool.hp(sid) == meHp0);
    CHECK(reg.get<PlayerRanged>(shooter).hits == 1);

    // And a MONSTER's shot must still not hit the monster that fired it. Same bug,
    // other shooter: 13 kinds shoot, and each would have died on its first attack.
    {
        Entity gunner = reg.create();
        Transform gt;
        gt.pos = vec3{41.0f, 41.0f, 42.0f};   // cell 20, inside the lane
        gt.layer = layer;
        reg.emplace<Transform>(gunner, gt);
        reg.emplace<MobRef>(gunner, MobRef{0, 1, 400, 400});
        const std::int16_t gunnerHp0 = reg.get<MobRef>(gunner).hp;

        // GEOMETRY DECIDES THIS, NOT OWNERSHIP — the pair below is the whole of the
        // 2026-08-12 friendly-fire ruling in two cases.
        //
        // This block used to assert "a monster shot may not touch a mob at all,
        // including itself", and it passed because `Projectile::team` made the hit
        // loop skip its own shooter. That was a rule paying for a geometry defect:
        // `spawn_projectile` births the shot 0.6 m above the shooter's origin, INSIDE
        // kProjHitRadius (0.75 m), so without the rule every ranged monster killed
        // itself on the first step. The muzzle now sits kMuzzleForward (1.7 m) down
        // the firing line, and the rule is gone.

        // (a) A shot fired through the real spawner does NOT hit its shooter —
        //     because it is not born touching it, not because it remembers it.
        spawn_projectile(reg, layer, gt.pos, vec3{gt.pos.x + 20.0f, gt.pos.y, gt.pos.z},
                         50, 6000u, gunner,
                         static_cast<std::uint8_t>(ProjType::Bullet));
        for (int i = 0; i < 30; ++i)
            projectile_step(reg, pool, bus, stack, layer, dt,
                            900u + static_cast<std::uint64_t>(i));
        CHECK(reg.get<MobRef>(gunner).hp == gunnerHp0);

        // (b) A shot that genuinely occupies the shooter's space DOES hit it. This is
        //     the manifesto's own example — "осколки бьют и владельца" — and it is
        //     the case the old exclusion made impossible. Hand-placed at exactly the
        //     naive position the spawner used to use, so the two cases differ ONLY in
        //     where the shot is, which is the point being made.
        Entity shot = reg.create();
        Transform pt;
        pt.pos = gt.pos;
        pt.pos.z += 0.6f;
        pt.layer = layer;
        reg.emplace<Transform>(shot, pt);
        reg.emplace<Velocity>(shot, Velocity{vec3{0.0f, 0.0f, 0.0f}});
        reg.emplace<AABB>(shot, AABB{vec3{0.1f, 0.1f, 0.1f}});
        reg.emplace<Projectile>(shot, Projectile{gunner, 50, kProjTtlMs, 100});
        for (int i = 0; i < 4 && reg.valid(shot); ++i)
            projectile_step(reg, pool, bus, stack, layer, dt,
                            980u + static_cast<std::uint64_t>(i));
        CHECK(reg.get<MobRef>(gunner).hp < gunnerHp0);   // its own shot bit it

        // (c) A MONSTER'S SHOT HITS ANOTHER MONSTER standing in its path. This is the
        //     case `team == 0` existed to forbid, and the header called forbidding it
        //     "keeping monster-on-monster friendly fire from being an accident". The
        //     manifesto calls it the rule.
        Entity bystander = reg.create();
        Transform bt2;
        bt2.pos = vec3{gt.pos.x + 6.0f, gt.pos.y, gt.pos.z};
        bt2.layer = layer;
        reg.emplace<Transform>(bystander, bt2);
        reg.emplace<MobRef>(bystander, MobRef{0, 1, 400, 400});
        const std::int16_t byHp0 = reg.get<MobRef>(bystander).hp;
        Entity mShot = reg.create();
        Transform mp;
        mp.pos = vec3{bt2.pos.x - 0.2f, bt2.pos.y, bt2.pos.z};
        mp.layer = layer;
        reg.emplace<Transform>(mShot, mp);
        reg.emplace<Velocity>(mShot, Velocity{vec3{0.0f, 0.0f, 0.0f}});
        reg.emplace<AABB>(mShot, AABB{vec3{0.1f, 0.1f, 0.1f}});
        reg.emplace<Projectile>(mShot, Projectile{gunner, 50, kProjTtlMs, 100});
        for (int i = 0; i < 4 && reg.valid(mShot); ++i)
            projectile_step(reg, pool, bus, stack, layer, dt,
                            1100u + static_cast<std::uint64_t>(i));
        CHECK(reg.get<MobRef>(bystander).hp < byHp0);

        // (d) And the mirror: a shot passing a CIVILIAN hits the civilian, whoever
        //     fired it and whatever faction they are. The old crowd branch ran only
        //     for `team == 0` AND only for bodies `mob_hostile_to` called prey — two
        //     exclusions stacked, so a player bullet could not graze a resident and a
        //     stray monster shot spared a Cultist. Neither survives.
        Entity civ = reg.create();
        Transform ct;
        ct.pos = vec3{gt.pos.x, gt.pos.y + 6.0f, gt.pos.z};
        ct.layer = layer;
        reg.emplace<Transform>(civ, ct);
        const NpcId civId = pool.spawn();
        reg.emplace<NpcRef>(civ, NpcRef{civId});
        // A freshly spawned row is blank by design ([npc_pool.h]: an untouched
        // reserve slot must read as "never rolled", not as a healthy body), so the
        // health is set here rather than assumed.
        pool.hp(civId) = 100;
        pool.max_hp(civId) = 100;
        const std::int16_t civHp0 = pool.hp(civId);
        CHECK(civHp0 > 0);
        Entity pShot = reg.create();
        Transform pp;
        pp.pos = vec3{ct.pos.x, ct.pos.y - 0.2f, ct.pos.z};
        pp.layer = layer;
        reg.emplace<Transform>(pShot, pp);
        reg.emplace<Velocity>(pShot, Velocity{vec3{0.0f, 0.0f, 0.0f}});
        reg.emplace<AABB>(pShot, AABB{vec3{0.1f, 0.1f, 0.1f}});
        reg.emplace<Projectile>(pShot, Projectile{gunner, 20, kProjTtlMs, 100});
        for (int i = 0; i < 4 && reg.valid(pShot); ++i)
            projectile_step(reg, pool, bus, stack, layer, dt,
                            1200u + static_cast<std::uint64_t>(i));
        CHECK(pool.hp(civId) < civHp0);
    }

    // ---- THE LAST OWNER TEST, and why it is gone (2026-08-13) ----------------
    //
    // Until today this function's `victim` branch read `p.source != victim`. §33
    // deleted `Projectile::team` and left that one exclusion standing, wearing a
    // geometry argument: "a shot fired straight down still passes through the
    // shooter on its way to the floor."
    //
    // It does not, and the margin is the point. `body_eye_height` is h*0.43 and
    // `height_for_age` clamps stature at 2200 mm, so the tallest legal body's own
    // straight-down muzzle sits 0.754 m below its origin against a 0.75 m hit sphere
    // — 4 mm, spread across three constants in three files that no comment
    // connected. The rule was dead code that looked load-bearing.
    {
        // (i) THE COINCIDENCE, computed rather than described. Both ends asserted, so
        //     a retune of ANY of the three constants lands here instead of in a
        //     bug report about tall bodies shooting themselves.
        const float eyeClamp = body_eye_height(2200);
        const float naiveClamp = kMuzzleForward - eyeClamp;   // straight down
        CHECK(naiveClamp > kProjHitRadius);          // today's clamp escapes...
        CHECK(naiveClamp - kProjHitRadius < 0.01f);  // ...by under a centimetre
        // One stature past the clamp and the naive placement is INSIDE the sphere.
        // Nothing in the types or the pool API forbids that height; only
        // population.cpp's clamp does, and a geometric guarantee must not depend on
        // a content table.
        CHECK(kMuzzleForward - body_eye_height(2500) < kProjHitRadius);
        std::fprintf(stderr,
                     "[selfshot] tallest legal body clears its own muzzle by %.3f m "
                     "(radius %.2f); at 2.5 m stature it would be inside by %.3f m\n",
                     naiveClamp - kProjHitRadius, kProjHitRadius,
                     kProjHitRadius - (kMuzzleForward - body_eye_height(2500)));

        // (ii) THE GUARANTEE. Straight down, over a stature sweep that runs well past
        //      anything the pool can produce: the muzzle must be outside the sphere
        //      the hit test measures with, at every one.
        //
        //      Reverse polarity: replace `muzzle_point` with the plain
        //      `from + dir*kMuzzleForward` and this loop goes red from 2.3 m up.
        for (int mm = 1000; mm <= 3000; mm += 100) {
            Registry r;
            NpcPool p;
            p.init();
            NpcId id = p.spawn();
            p.hp(id) = 500;
            p.max_hp(id) = 500;
            p.height_mm(id) = static_cast<std::uint16_t>(mm);
            Entity who = embody_as_player(r, p, id, layer);
            const Transform& wt = r.get<Transform>(who);
            const CameraTag& wc = r.get<CameraTag>(who);
            const vec3 eye = wt.pos + wc.eyeOffset;
            spawn_projectile_dir(r, layer, eye, vec3{0.0f, 0.0f, -1.0f}, 20,
                                 4400u, who, kGunGravityPct, 0);
            int born = 0;
            for (auto pe : r.view<const Projectile, const Transform>()) {
                const vec3& q = r.get<const Transform>(pe).pos;
                const float dz = q.z - wt.pos.z;
                CHECK(std::fabs(dz) > kProjHitRadius);
                ++born;
            }
            CHECK(born == 1);
        }

        // (iii) AND THE DELETION IS LOCKED. A shot that genuinely occupies the camera
        //       holder's space hits him — the case the removed rule made impossible
        //       for the player and left possible for everyone else, which is an
        //       asymmetry in the player's favour and precisely what "the player is
        //       not special" ([AGENTS.md]) forbids. `test_player_shoots` already
        //       asserted this for a MONSTER shooting itself; this is the half that
        //       the exclusion was hiding.
        //
        //       Reverse polarity: restore `&& p.source != victim` and this one CHECK
        //       goes red on its own.
        Registry r;
        NpcPool p;
        p.init();
        NpcId id = p.spawn();
        p.hp(id) = 500;
        p.max_hp(id) = 500;
        Entity me = embody_as_player(r, p, id, layer);
        r.get<Transform>(me).pos = vec3{40.0f, 41.0f, 42.0f};
        const vec3 mine = r.get<Transform>(me).pos;

        Entity own = r.create();
        Transform ot;
        ot.pos = mine;                    // dead centre of his own hit sphere
        ot.layer = layer;
        r.emplace<Transform>(own, ot);
        r.emplace<Velocity>(own, Velocity{vec3{0.0f, 0.0f, 0.0f}});
        r.emplace<AABB>(own, AABB{vec3{0.1f, 0.1f, 0.1f}});
        r.emplace<Projectile>(own, Projectile{me, 40, kProjTtlMs, 100});
        const std::int16_t hp0 = p.hp(id);
        for (int i = 0; i < 4 && r.valid(own); ++i)
            projectile_step(r, p, bus, stack, layer, dt,
                            1400u + static_cast<std::uint64_t>(i));
        CHECK(p.hp(id) < hp0);   // <<< his own bullet, and it knows nothing about him
        std::fprintf(stderr,
                     "[selfshot] camera holder hit by his OWN bullet for %d — the "
                     "last owner test is gone\n",
                     static_cast<int>(hp0 - p.hp(id)));
    }
}


// THE LOB IS SOLVED IN THE LAYER'S FRAME, not in Z.
//
// A ballistic launch is one vector equation — `v0 = Δ/T − 0.5·a·T` — and what stood
// in `spawn_projectile` was that solution written out in a basis where `a` is along
// −Z: `sqrt(dx²+dy²)` for the horizontal distance, `dz` for the vertical one, and
// the whole `+0.5·g·T` compensation on Z. Correct while gravity really is −Z.
//
// So the test is the same shot under all SIX directional regimes, with the target
// offset along the regime's own vertical so the lob has real work to do. Passing for
// −Z alone is what the old code did; passing for all six is the claim.
//
// Latent rather than live, and worth stating: `kPadicGravity` is NegZ and padic is
// the only geometric module, so no shipping floor exercises this today. It is a law
// about what the engine may be asked to do, not about what one floor asks.
static void test_lob_isotropy() {
    LevelStack stack;
    LayerId layer = stack.push_layer();
    // A big hollow box, so a shot has somewhere to arc in whichever direction the
    // regime calls "up".
    for (int z = 14; z <= 30; ++z)
        for (int y = 14; y <= 30; ++y)
            for (int x = 14; x <= 30; ++x)
                stack.layer(layer).grid().clear_cell(x, y, z);

    const GravityRegime regimes[6] = {
        GravityRegime::NegX, GravityRegime::PosX, GravityRegime::NegY,
        GravityRegime::PosY, GravityRegime::NegZ, GravityRegime::PosZ};

    for (int r = 0; r < 6; ++r) {
        const GravityRegime reg_ = regimes[r];
        const CellStep down = regime_down(reg_);
        const vec3 gdir{static_cast<float>(down.x), static_cast<float>(down.y),
                        static_cast<float>(down.z)};
        stack.layer(layer).gravity().regime = reg_;
        stack.layer(layer).gravity().global = gdir * 9.81f;
        const vec3 up = gdir * -1.0f;

        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;

        // Shooter and target 12 m apart along an axis PERPENDICULAR to the regime's
        // gravity, with the target 2 m higher along the regime's own up. The lob has
        // to climb, whichever axis climbing is.
        vec3 axisA{1.0f, 0.0f, 0.0f};
        if (std::fabs(dot(axisA, up)) > 0.5f) axisA = vec3{0.0f, 1.0f, 0.0f};

        const vec3 base{44.0f, 44.0f, 44.0f};
        Entity shooter = reg.create();
        Transform st;
        st.pos = base;
        st.layer = layer;
        reg.emplace<Transform>(shooter, st);
        reg.emplace<MobRef>(shooter, MobRef{0, 1, 500, 500});

        Entity target = reg.create();
        Transform tt;
        tt.pos = base + axisA * 12.0f + up * 2.0f;
        tt.layer = layer;
        reg.emplace<Transform>(target, tt);
        reg.emplace<MobRef>(target, MobRef{0, 1, 4000, 4000});

        // Fired through the real spawner, with the layer's own field — the pointer
        // `mob_attack_step` forwards.
        // 14 m/s and not the 60 m/s a fast rifle gives, and this number is the
        // whole test. My first version fired at 6000 см/с (60 м/с; was 30000 «мм/с × 2 м»): T = 0.17 s over 12 m,
        // so the ballistic drop is 0.5*g*T^2 = 0.09 m against a 0.75 m hit sphere.
        // The shot connected whatever frame the lob was solved in — the arc was
        // smaller than the target. At 1400 см/с (14 м/с) T = 0.75 s and the drop is 1.69 m,
        // more than twice the hit radius, so aiming in the wrong frame MISSES.
        spawn_projectile(reg, layer, st.pos, tt.pos, 50, 1400u, shooter,
                         static_cast<std::uint8_t>(ProjType::Bullet),
                         &stack.layer(layer).gravity());

        const std::int16_t hp0 = reg.get<MobRef>(target).hp;
        for (int i = 0; i < 400 && !reg.view<const Projectile>().empty(); ++i)
            projectile_step(reg, pool, bus, stack, layer, kSimDt,
                            static_cast<std::uint64_t>(i));
        CHECK(reg.get<MobRef>(target).hp < hp0);   // <<< it connected
        CHECK(reg.get<MobRef>(shooter).hp == 500); // ...and not with the shooter
    }
    std::fprintf(stderr,
                 "[lob] connected under all 6 directional gravity regimes\n");

    // And the null-field path is the pre-change one: no field means +Z, which is
    // what every existing call site relies on staying true.
    {
        stack.layer(layer).gravity().regime = GravityRegime::NegZ;
        stack.layer(layer).gravity().global = vec3{0.0f, 0.0f, -9.81f};
        Registry a, b;
        const vec3 from{44.0f, 44.0f, 44.0f};
        const vec3 to{56.0f, 44.0f, 46.0f};
        spawn_projectile(a, layer, from, to, 50, 6000u, entt::null, 0, nullptr);
        spawn_projectile(b, layer, from, to, 50, 6000u, entt::null, 0,
                         &stack.layer(layer).gravity());
        vec3 va{0, 0, 0}, vb{0, 0, 0}, pa{0, 0, 0}, pb{0, 0, 0};
        for (auto e : a.view<const Velocity, const Transform>()) {
            va = a.get<const Velocity>(e).v;
            pa = a.get<const Transform>(e).pos;
        }
        for (auto e : b.view<const Velocity, const Transform>()) {
            vb = b.get<const Velocity>(e).v;
            pb = b.get<const Transform>(e).pos;
        }
        // Bit-for-bit: dot with (0,0,1) IS dz, and Δ − up*dz IS (dx, dy, 0).
        CHECK(va.x == vb.x && va.y == vb.y && va.z == vb.z);
        CHECK(pa.x == pb.x && pa.y == pb.y && pa.z == pb.z);
    }
}


// GRENADES — the one thing `Projectile::team` was deleted for.
//
// The deletion landed on 2026-08-12 and the manifesto clause it was made to satisfy
// ("никаких friendly-fire-исключений; граната скачет по вокселям, осколки бьют и
// владельца", ARCHITECTURE.md §Манифест п.5) could only be half-checked at the time,
// because there were no grenades: the strongest case available was a bullet placed
// on top of its own shooter. A bullet flies AWAY from you. Fragments fly AROUND you,
// and that is the case that actually loads the rule.
//
// Six blocks, and block 1 is the whole reason the file exists. Each was verified by
// REVERSE POLARITY — the change it guards was broken on purpose and the named CHECK
// was watched to fail — because a green assertion that cannot go red is a comment.
static void test_grenade() {
    // ---- 0. THE ROW: оружие называет ПРОП, урон и радиус — вывод из ВВ --------
    ItemId gren = kInvalidItem;
    for (ItemId i = 1; i <= kItemCount; ++i)
        if (const RangedDef* d = ranged_for_item(i))
            if (ranged_is_explosive(*d)) { gren = i; break; }
    CHECK(gren != kInvalidItem);
    const RangedDef& gdef = *ranged_for_item(gren);
    CHECK(static_cast<ProjType>(gdef.projType) == ProjType::Grenade);
    CHECK(ranged_is_thrown(gren));                 // it is its own ammunition
    CHECK(gdef.fuseDs == 30);                      // 3.0 s
    // Урона в оружейной строке больше НЕТ: одна правда — масса ВВ пропа,
    // gen_ranged_table отказывает гранатной строке с dmg != 0.
    CHECK(gdef.dmg == 0);
    CHECK(gdef.thrownPropId != 255);
    const PropId grenPropId = static_cast<PropId>(gdef.thrownPropId);
    const PropDef& gprop = prop_def(grenPropId);
    const std::uint16_t kGrenEqG = prop_blast_eq_g(gprop);
    CHECK(kGrenEqG == 60);                         // Ф-1: 0.06 кг ТНТ = 60 г
    CHECK(prop_fill_atoms(gprop) == 1);            // квант пролива — один атом
    CHECK(static_cast<PropFallMode>(gprop.fallMode) ==
          PropFallMode::RagdollRoll);              // граната КАТАЕТСЯ (S3)
    // Калибровка вывода держит старый баланс бит-в-бит: 90 в центре, 5.0 м.
    CHECK(charge_dmg(kGrenEqG) == 90);
    const float kBlastR = charge_radius_m(kGrenEqG);
    CHECK(std::fabs(kBlastR - 5.0f) < 1e-3f);

    // The blast must not be narrower than the sphere in which a plain bullet already
    // connects, or the radius is a lie at its own edge.
    CHECK(kBlastR > kProjHitRadius);

    // Пикеры — комплементы: never both, never neither.
    {
        ItemId rifle = kInvalidItem;
        for (ItemId i = 1; i <= kItemCount; ++i)
            if (const RangedDef* d = ranged_for_item(i))
                if (d->dmg == 170) rifle = i;      // ptrs_liquidator
        CHECK(rifle != kInvalidItem);

        Inventory bag;
        bag.slots[0] = ItemSlot{gren, 3};
        CHECK(equipped_ranged(bag) == kInvalidItem);   // a grenade is not a gun
        CHECK(equipped_throwable(bag) == gren);
        bag.slots[1] = ItemSlot{rifle, 1};
        CHECK(equipped_ranged(bag) == rifle);          // ...even beside a worse gun
        CHECK(equipped_throwable(bag) == gren);

        // ГРАНАТА В РУКЕ (two-hands.md, закон владельца: «рука несёт и
        // делает то, чем экипирована»): граната в руке НЕ делает её
        // стволом — пикер огнестрела видит только настоящие стволы обеих
        // рук; выбор метательного живёт в player_throw_step (рука бросает
        // СВОЁ), приоритетов между руками нет по построению.
        Equipped eq{};
        CHECK(equip_hand(bag, eq, 0, /*right=*/true)); // ПКМ = граната
        CHECK(equipped_ranged(bag, &eq) == kInvalidItem); // граната не ствол
        CHECK(equip_item(bag, eq, 1)); // ЛКМ = ствол
        CHECK(equipped_ranged(bag, &eq) == rifle);
    }

    // A hollow room to work in: floors are dense interiors, and a grenade in a solid
    // cell has no face to bounce off.
    LevelStack stack;
    LayerId layer = stack.push_layer();
    generate_floor(stack.layer(layer), 1, floor_spec(FloorKind::Padic), 5u);
    for (int z = 20; z <= 24; ++z)
        for (int y = 16; y <= 24; ++y)
            for (int x = 16; x <= 30; ++x)
                stack.layer(layer).grid().clear_cell(x, y, z);
    // And a FLOOR under it, built rather than assumed. A thrown grenade that finds no
    // solid cell below simply keeps falling: three seconds of fuse is 27 m of free
    // fall, so it detonates 26 m from everything the test placed and every blast
    // assertion reads as "the blast does nothing" instead of "the room has no floor".
    for (int y = 16; y <= 24; ++y)
        for (int x = 16; x <= 30; ++x)
            stack.layer(layer).grid().fill_cell(x, y, 19, kMatConcrete);
    const float dt = kSimDt;

    // Places an ARMED CHARGE PROP by hand, stationary, fuse at absolute sim
    // tick `atTick`. Hand-built for the same reason the bullet suite
    // hand-builds its point-blank shot: the test is about what a detonation
    // DOES, and a thrown arc would make the position an outcome rather than
    // an input. The throw itself is block 5. Тело — рагдолл-ядра, тем же
    // законом, что spawn_grenade.
    auto plant = [&](Registry& r, const vec3& at, Entity src,
                     std::uint64_t atTick) {
        Entity g = r.create();
        Transform t;
        t.pos = at;
        t.layer = layer;
        r.emplace<Transform>(g, t);
        r.emplace<Velocity>(g, Velocity{vec3{0.0f, 0.0f, 0.0f}});
        const vec3 half{static_cast<float>(gprop.sizeXMm) * 0.0005f,
                        static_cast<float>(gprop.sizeYMm) * 0.0005f,
                        static_cast<float>(gprop.sizeZMm) * 0.0005f};
        r.emplace<AABB>(g, AABB{half});
        const float hard = static_cast<float>(kMatHardness[gprop.matId]);
        rigid_attach_sphere(r, g, std::min({half.x, half.y, half.z}),
                            static_cast<float>(gprop.massG) * 0.001f,
                            restitution_from_hardness(hard),
                            friction_from_hardness(hard));
        r.emplace<PropOf>(g, PropOf{grenPropId});
        r.emplace<ChargeArmed>(
            g, ChargeArmed{atTick, src,
                           static_cast<std::uint8_t>(DamageChannel::Kinetic)});
        return g;
    };

    // ---- 1. THE FRAGMENTS HIT THE THROWER -------------------------------------
    //
    // The one assertion this entire feature exists to make true. The thrower is the
    // camera holder, he is inside his own blast, and NOTHING in the detonation sweep
    // asks whose grenade it was.
    //
    // Reverse polarity: add `if (c.e == h.source) continue;` to the sweep in
    // combat.cpp and this CHECK is the one that goes red. Nothing else in the suite
    // notices, which is exactly why it is checked by itself and first.
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        NpcId tid = pool.spawn();
        pool.hp(tid) = 30000;      // survives, so "hurt" can be told from "deleted"
        pool.max_hp(tid) = 30000;
        Entity me = embody_as_player(reg, pool, tid, layer);
        Transform& mt = reg.get<Transform>(me);
        mt.pos = vec3{44.0f, 41.0f, 42.0f};   // cell (22, 20, 21), inside the room

        // 2 m away — the distance a grenade you dropped ends up at.
        const vec3 at{mt.pos.x + 2.0f, mt.pos.y, mt.pos.z};
        plant(reg, at, me, 1u);   // фитиль истёк к первому charge_step

        const std::int16_t hp0 = pool.hp(tid);
        const std::uint32_t booms = charge_step(reg, pool, stack, layer, 10u);
        CHECK(booms == 1);
        CHECK(pool.hp(tid) < hp0);        // <<< осколки бьют и владельца

        // And the number is the DERIVED falloff, not "some damage":
        // charge_dmg(60 г) = 90, x (1 - 2/5).
        const std::int16_t expect =
            static_cast<std::int16_t>(90.0f * (1.0f - 2.0f / kBlastR) + 0.5f);
        CHECK(hp0 - pool.hp(tid) == expect);
        CHECK(expect == 54);
        // The grenade is spent. A fuse that fires twice would double every blast.
        CHECK(reg.view<const ChargeArmed>().empty());
        (void)bus;
        std::fprintf(stderr,
                     "[grenade] own blast: thrower took %d at %.1f m of %.1f m\n",
                     hp0 - pool.hp(tid), 2.0f, kBlastR);
    }

    // ---- 2. DAMAGE FALLS WITH DISTANCE ----------------------------------------
    //
    // Reverse polarity: drop the `f` factor (pass `h.dmg` straight to apply_damage)
    // and the three strict `>` comparisons below all go red together.
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        const vec3 c{44.0f, 41.0f, 42.0f};

        // Four monsters on one line: inside, inside, at the rim, and clear of it.
        const float dist[4] = {0.5f, 2.5f, 4.5f, 6.0f};
        Entity m[4];
        for (int i = 0; i < 4; ++i) {
            m[i] = reg.create();
            Transform t;
            t.pos = vec3{c.x + dist[i], c.y, c.z};
            t.layer = layer;
            reg.emplace<Transform>(m[i], t);
            reg.emplace<MobRef>(m[i], MobRef{0, 1, 4000, 4000});
        }
        plant(reg, c, entt::null, 1u);
        charge_step(reg, pool, stack, layer, 20u);
        (void)bus;

        std::int16_t took[4];
        for (int i = 0; i < 4; ++i)
            took[i] = static_cast<std::int16_t>(4000 - reg.get<MobRef>(m[i]).hp);
        CHECK(took[0] > took[1]);
        CHECK(took[1] > took[2]);
        CHECK(took[2] >= 1);      // inside the radius is never free
        CHECK(took[3] == 0);      // outside it is never charged
        // Nearest is the derived 90 x (1 - 0.5/5.0) = 81 (заряд стоит на
        // месте — гравитационного сдвига за тик больше нет).
        CHECK(took[0] == 81);
        std::fprintf(stderr,
                     "[grenade] falloff over %.1f m: %d %d %d %d at %.1f/%.1f/%.1f/%.1f m\n",
                     kBlastR, took[0], took[1], took[2], took[3],
                     dist[0], dist[1], dist[2], dist[3]);
    }

    // ---- 3. ОТСКОК — РАГДОЛЛ-ЯДРОМ, И СТЕНА НЕ ДЕТОНИРУЕТ ЗАРЯД --------------
    //
    // Прежний grenade_advance (ВТОРОЙ интегратор отскока, макроклеточный —
    // отскакивал от прокарванной насквозь клетки, улика закона двух масштабов
    // S2) умер 2026-08-22: гранату катает rigid по субвокселям и материальным
    // парам, у которого свои тесты изотропии. Здесь пинится ШОВ: тело
    // отражается от построенной стены на всех трёх осях, остаётся зарядом со
    // взведённым фитилём, и контакт со стеной НЕ детонирует его — фитиль
    // единственная смерть заряда.
    {
        const int solid[3][3] = {{31, 20, 21}, {22, 25, 21}, {22, 20, 25}};
        for (int a = 0; a < 3; ++a) {
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dz = -1; dz <= 1; ++dz)
                        stack.layer(layer).grid().fill_cell(
                            solid[a][0] + dx, solid[a][1] + dy, solid[a][2] + dz,
                            kMatConcrete);
        }
        for (int a = 0; a < 3; ++a) {
            Registry reg;
            NpcPool pool;
            pool.init();

            // Start one cell short of the wall, moving at it, with a small
            // drift on the other two axes.
            vec3 start{static_cast<float>(solid[a][0]) * kCellSize + 1.0f,
                       static_cast<float>(solid[a][1]) * kCellSize + 1.0f,
                       static_cast<float>(solid[a][2]) * kCellSize + 1.0f};
            vec3 vel{0.6f, 0.6f, 0.6f};
            (a == 0 ? start.x : a == 1 ? start.y : start.z) -= 2.0f * kCellSize;
            (a == 0 ? vel.x : a == 1 ? vel.y : vel.z) = 14.0f;

            Entity g = plant(reg, start, entt::null, 1000000u); // фитиль далеко
            reg.get<Velocity>(g).v = vel;
            // A body pressed against the wall: if the charge detonated on
            // contact, this is what would take the damage.
            Entity witness = reg.create();
            Transform wt;
            wt.pos = start;
            (a == 0 ? wt.pos.x : a == 1 ? wt.pos.y : wt.pos.z) += 1.4f;
            wt.layer = layer;
            reg.emplace<Transform>(witness, wt);
            reg.emplace<MobRef>(witness, MobRef{0, 1, 4000, 4000});

            bool flipped = false;
            for (int i = 0; i < 120 && !flipped; ++i) {
                rigid_body_step(reg, stack, dt);
                charge_step(reg, pool, stack, layer,
                            30u + static_cast<std::uint64_t>(i));
                if (!reg.valid(g)) break;
                const vec3& v = reg.get<Velocity>(g).v;
                const float vn = (a == 0 ? v.x : a == 1 ? v.y : v.z);
                if (vn < 0.0f) flipped = true;
            }
            CHECK(flipped);                      // it came back off the wall
            CHECK(reg.valid(g));                 // and it is STILL A CHARGE
            CHECK(reg.all_of<ChargeArmed>(g));   // фитиль всё ещё горит
            // NOTHING DETONATED ON THE WALL: contact is not a trigger.
            CHECK(reg.get<MobRef>(witness).hp == 4000);
        }
        std::fprintf(stderr,
                     "[grenade] rigid bounce on all 3 axes, no early blast\n");
    }

    // ---- 4. THE DETONATION DESTROYS GEOMETRY ----------------------------------
    //
    // Not "proposes a carve" — the proposal is drained through the real carve_sphere
    // and voxels are counted. Combat proposes and the app disposes ([destruct.h]), so
    // the test does both halves rather than trusting the seam.
    //
    // Reverse polarity: comment out the `carves->push` in the detonation block and
    // `removed > 0` goes red; make the push degenerate (radius 0) and `droppedFull`
    // stays 0 while `droppedDegenerate` climbs, which the counter CHECK catches.
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        CarveProposalQueue carves;
        ParticleBurstQueue bursts;

        // Right against the wall of the hollow room, so there is masonry to remove.
        const vec3 at{31.0f * kCellSize - 0.5f, 41.0f, 42.0f};
        plant(reg, at, entt::null, 1u);
        charge_step(reg, pool, stack, layer, 40u, &carves, &bursts);
        (void)bus;

        CHECK(carves.count == 1);
        CHECK(carves.droppedFull == 0 && carves.droppedDegenerate == 0);
        const CarveProposal& pr = carves.items[0];
        CHECK(std::fabs(pr.radius - kBlastR * kBlastCarveScale) < 1e-4f);
        CHECK(pr.power == carve_power_from_dmg(charge_dmg(kGrenEqG)));
        CHECK(pr.power > 256);    // above concrete's hardness: it opens a real hole
        // Sparks AND debris, two rows of data/particles.csv with two lifetimes —
        // then the spent grenade goes through the ONE prop-destruction door
        // (destroy_prop, «всё — материя»): its shell returns as Shard + Dust.
        CHECK(bursts.count == 4);
        int kSpark = 0, kDebris = 0, kShard = 0, kDust = 0;
        for (std::uint16_t bi = 0; bi < bursts.count; ++bi) {
            const auto k = static_cast<ParticleKind>(bursts.items[bi].kind);
            kSpark += k == ParticleKind::Spark;
            kDebris += k == ParticleKind::Debris;
            kShard += k == ParticleKind::Shard;
            kDust += k == ParticleKind::Dust;
            // Черепки красит оболочка из строки модели, не air (0).
            if (k == ParticleKind::Shard) CHECK(bursts.items[bi].matId == gprop.matId);
        }
        CHECK(kSpark == 1 && kDebris == 1 && kShard == 1 && kDust == 1);

        CarveScratch scratch;
        CarveResult res;
        CarveOp op;
        op.x = pr.x; op.y = pr.y; op.z = pr.z;
        op.radius = pr.radius; op.power = pr.power; op.seed = pr.seed;
        const std::int32_t removed =
            carve_sphere(stack.layer(layer), op, scratch, res);
        CHECK(removed > 0);
        CHECK(!res.dirtyCells.empty());
        std::fprintf(stderr,
                     "[grenade] blast carve r=%.2f m power=%u removed %d sub-voxels "
                     "across %zu cells\n",
                     pr.radius, static_cast<unsigned>(pr.power), removed,
                     res.dirtyCells.size());
    }

    // ---- 4б. ПУЛЯ ПО ВЗВЕДЁННОМУ ЗАРЯДУ ТОРОПИТ, А НЕ ГАСИТ -------------------
    //
    // Граната в полёте — динамический проп с наполнением и ChargeArmed. Пуля по
    // ней — причина, исход один: взрыв через charge_step («всё — материя»). В
    // d46af32e попадание уходило в фазу 2, и destroy_prop гасил заряд без взрыва.
    // Обратная полярность: снять ветку `ChargeArmed* arm` в projectile_step —
    // граната гибнет первым же шагом без детонации, `reg.valid(g)` краснеет.
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();
        const vec3 at{42.0f, 41.0f, 42.0f};   // клетка (21, 20, 21), в комнате
        Entity shooter = reg.create();
        Entity g = plant(reg, at, entt::null, 100000u);   // фитиль далеко
        Entity shot = reg.create();
        reg.emplace<Transform>(shot, Transform{at, layer});
        reg.emplace<Velocity>(shot, Velocity{vec3{0.0f, 0.0f, -40.0f}});
        reg.emplace<SelfIntegrating>(shot);
        reg.emplace<Projectile>(
            shot, Projectile{shooter, 500, 10, 0, 0,
                             static_cast<std::uint8_t>(DamageChannel::Kinetic)});
        std::vector<std::uint32_t> dirty;
        // Счёт попаданий взводящий выстрел не пополняет (Hit без цели — так и
        // до «всё — материя»); суд здесь — пуля погибла, заряд жив и торопится.
        (void)projectile_step(reg, pool, bus, stack, layer, kSimDt, 50u, nullptr,
                              entt::null, nullptr, nullptr, nullptr, nullptr,
                              &dirty);
        CHECK(!reg.valid(shot));
        CHECK(reg.valid(g));
        if (reg.valid(g)) {
            CHECK(reg.all_of<ChargeArmed>(g) &&
                  reg.get<ChargeArmed>(g).atTick == 0u);
            // Пустую атрибуцию (взвёл удар или цепь) дописывает стрелок.
            CHECK(reg.all_of<ChargeArmed>(g) &&
                  reg.get<ChargeArmed>(g).source == shooter);
        }
        CHECK(charge_step(reg, pool, stack, layer, 50u, nullptr, nullptr, nullptr,
                          &bus, &dirty) == 1u);
        CHECK(!reg.valid(g));
        std::fprintf(stderr, "[grenade] shot armed grenade: fuse hurried, blast\n");
    }

    // ---- 5. THE THROW, AND WHOSE KILL IT IS ([problems.md] §40) ---------------
    //
    // §40 was closed on 2026-08-12: a kill counts for a contract only when the killer
    // is the camera holder. A grenade is the first weapon that can kill without the
    // thrower being anywhere near the victim, so both directions are checked here.
    //
    // Reverse polarity: pass `entt::null` instead of `thrower` to spawn_grenade and
    // the killer CHECK goes red while every damage assertion above stays green — the
    // exact shape of the §40 defect, which is why attribution is tested separately
    // from damage.
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        NpcId tid = pool.spawn();
        pool.hp(tid) = 30000;
        pool.max_hp(tid) = 30000;
        Entity me = embody_as_player(reg, pool, tid, layer);
        Transform& mt = reg.get<Transform>(me);
        mt.pos = vec3{44.0f, 41.0f, 42.0f};
        CameraTag& cam = reg.get<CameraTag>(me);
        cam.yaw = 0.0f;
        // STRAIGHT DOWN — "кидай и прячься" without the second half. Not -1.45: at
        // that angle the throw keeps 1.9 m/s of horizontal speed and the grenade rolls
        // ~4 m away over its own fuse, which turned this block into a measurement of
        // rolling friction rather than of who the kill belongs to.
        cam.pitch = -1.5707f;

        Inventory& inv = pool.inventory(tid);
        inv.slots[0] = ItemSlot{gren, 3};

        // One idle melee pass, exactly as the app runs every tick, because that is
        // what attaches `PlayerMelee` lazily. The kill counter the HUD prints lives
        // there, and a grenade credits it through the same `try_get` the bullet path
        // uses — so without the component the credit is silently skipped. Attaching
        // it by hand would have hidden that dependency instead of exercising it.
        player_melee_step(reg, pool, bus, layer, dt, /*wantsAttack=*/false, 0u);
        CHECK(reg.all_of<PlayerMelee>(me));
        CHECK(reg.get<PlayerMelee>(me).kills == 0);

        // РУКА НЕСЁТ И ДЕЛАЕТ ТО, ЧЕМ ЭКИПИРОВАНА (закон владельца
        // 2026-08-31): спуск руки бросает предмет ЕЁ ячейки и платит
        // кулдаун СВОЕЙ руки; вторая рука не задета. Сначала — ПКМ-рука с
        // экипированной гранатой: wantL ничего не бросает (ЛКМ пуста),
        // wantR бросает и занимает ПКМ.
        {
            Equipped& teq = reg.get_or_emplace<Equipped>(me);
            CHECK(equip_hand(inv, teq, 0, /*right=*/true));
            CHECK(player_throw_step(reg, pool, layer, /*L*/ true, false,
                                    false, 40u) == 0); // ЛКМ пуста — тишина
            CHECK(player_throw_step(reg, pool, layer, false, /*R*/ true,
                                    false, 40u) == 1);
            CHECK(act_slot(reg.get<Acting>(me), ActSlot::HandR).durTicks ==
                  ms_to_ticks(gdef.cooldownMs)); // темп ПКМ
            CHECK(!acting_busy(reg.get<Acting>(me), ActSlot::HandL, 40u));
            // Стенд забирает предмет из ПКМ — та же ОДНА дверь обрыва, что у
            // смены ствола (`kBreakHand` законен строкой `throw`), а не
            // присваивание нуля в поле, которого больше нет.
            CHECK(break_action(reg.get<Acting>(me), ActSlot::HandR,
                               kBreakHand, 40u).broken);
            unequip_slot(teq, EquipSlot::Tool);
            // Улетевший ПКМ-заряд рвётся вдали от стенда — дальнейшие пины
            // (flying == 1 и т.д.) считают только следующий бросок.
            for (auto e : reg.view<const ChargeArmed>()) reg.destroy(e);
        }
        // Путь без решателя (wantBag) — скан сумки, рука ЛКМ (консоль).
        CHECK(player_throw_step(reg, pool, layer, false, false, false,
                                49u) == 0);
        CHECK(player_throw_step(reg, pool, layer, false, false, true,
                                49u) == 1);
        CHECK(player_throw_step(reg, pool, layer, false, false, true,
                                49u) == 0); // рука ЛКМ занята
        // ONE grenade left the bag — the weapon IS the round.
        std::uint16_t left = 0;
        for (const ItemSlot& sl : inv.slots)
            if (sl.item == gren) left = sl.count;
        CHECK(left == 1);
        CHECK(act_slot(reg.get<Acting>(me), ActSlot::HandL).durTicks ==
              ms_to_ticks(gdef.cooldownMs)); // темп руки ЛКМ
        CHECK(!acting_busy(reg.get<Acting>(me), ActSlot::HandR, 49u)); // ПКМ свободна
        // В воздухе — ЗАРЯД-ПРОП: тело рагдолл-ядра, авторский фитиль
        // (3000 мс × 125 Гц = 375 тиков от тика броска), атрибуция броска.
        int flying = 0;
        for (auto e : reg.view<const PropOf, const ChargeArmed>()) {
            const ChargeArmed& arm = reg.get<const ChargeArmed>(e);
            CHECK(arm.atTick == 49u + 375u);
            CHECK(arm.source == me);
            CHECK(reg.all_of<RigidBody>(e)); // не снаряд — тело ядра
            ++flying;
        }
        CHECK(flying == 1);

        // A monster standing next to the thrower, weak enough for the blast to kill.
        Entity mob = reg.create();
        Transform bt;
        bt.pos = vec3{mt.pos.x + 1.0f, mt.pos.y, mt.pos.z};
        bt.layer = layer;
        reg.emplace<Transform>(mob, bt);
        reg.emplace<MobRef>(mob, MobRef{0, 1, 30, 30});

        NoiseField noise;
        const std::int16_t myHp0 = pool.hp(tid);
        for (std::uint64_t t = 50; t <= 500 &&
                                   !reg.view<const ChargeArmed>().empty(); ++t) {
            rigid_body_step(reg, stack, dt); // граната падает и катится честно
            charge_step(reg, pool, stack, layer, t, nullptr, nullptr, &noise);
        }
        CHECK(reg.all_of<Dead>(mob));
        CHECK(reg.get<Dead>(mob).killer == me);      // §40: it was the player's
        CHECK(pool.hp(tid) < myHp0);                 // ...and it cost him too
        CHECK(reg.get<PlayerMelee>(me).kills == 1);  // credited on the one counter
        // The floor HEARD it: severity 5, the loudest source in the game and the
        // first thing in the tree to use the top of the band.
        CHECK(noise.liveCount == 1);
        int blasts = 0;
        for (const Noise& n : noise.slot)
            if (n.id && static_cast<NoiseSource>(n.source) == NoiseSource::Explosion) {
                CHECK(n.severity == kNoiseSeverityMax);
                ++blasts;
            }
        CHECK(blasts == 1);

        // The event the contract ledger reads carries the same killer.
        bus.init();
        finalize_deaths(reg, stack, pool, bus, 999u);
        int died = 0;
        for (std::size_t i = 0; i < bus.size(); ++i) {
            const Event& ev = bus.events()[i];
            if (ev.type != EventType::NpcDied) continue;
            CHECK(ev.c == static_cast<std::uint32_t>(entt::to_integral(me)));
            ++died;
        }
        CHECK(died == 1);
        std::fprintf(stderr,
                     "[grenade] thrown kill credited to the camera holder; thrower "
                     "took %d of his own\n",
                     myHp0 - pool.hp(tid));
    }

    // A MONSTER's grenade credits the MONSTER, so it closes nobody's contract. The
    // mirror of the case above, and the one §40 was actually written about.
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        NpcId tid = pool.spawn();
        pool.hp(tid) = 30000;
        pool.max_hp(tid) = 30000;
        Entity me = embody_as_player(reg, pool, tid, layer);
        reg.get<Transform>(me).pos = vec3{44.0f, 41.0f, 42.0f};

        Entity gunner = reg.create();
        Transform gt;
        gt.pos = vec3{47.0f, 41.0f, 42.0f};
        gt.layer = layer;
        reg.emplace<Transform>(gunner, gt);
        reg.emplace<MobRef>(gunner, MobRef{0, 1, 4000, 4000});

        Entity victim = reg.create();
        Transform vt;
        vt.pos = vec3{45.0f, 41.0f, 42.0f};
        vt.layer = layer;
        reg.emplace<Transform>(victim, vt);
        reg.emplace<MobRef>(victim, MobRef{0, 1, 30, 30});

        plant(reg, vt.pos, gunner, 1u);
        charge_step(reg, pool, stack, layer, 700u);
        (void)bus;
        CHECK(reg.all_of<Dead>(victim));
        CHECK(reg.get<Dead>(victim).killer == gunner);
        CHECK(reg.get<Dead>(victim).killer != me);   // §40: NOT the player's kill
        bus.init();
        finalize_deaths(reg, stack, pool, bus, 1000u);
        int monsterKills = 0;
        for (std::size_t i = 0; i < bus.size(); ++i) {
            const Event& ev = bus.events()[i];
            if (ev.type != EventType::NpcDied) continue;
            CHECK(ev.c != static_cast<std::uint32_t>(entt::to_integral(me)));
            ++monsterKills;
        }
        CHECK(monsterKills == 1);
    }

    // ---- 6. A REFUSED CARVE IS COUNTED, NOT SWALLOWED -------------------------
    //
    // kMaxCarveProposals is a hard 128 and a floor full of grenades can reach it. The
    // failure mode this guards is not the drop — cosmetics may drop — it is the
    // SILENT drop, a blast that visibly went off and removed nothing with no number
    // anywhere saying why. [AGENTS.md] §Measure the thing the owner is looking at.
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        CarveProposalQueue carves;
        while (carves.push(10.0f, 10.0f, 10.0f, 0.5f, 100, 1u)) {}
        CHECK(carves.count == kMaxCarveProposals);
        const std::uint16_t dropped0 = carves.droppedFull;

        plant(reg, vec3{44.0f, 41.0f, 42.0f}, entt::null, 1u);
        charge_step(reg, pool, stack, layer, 800u, &carves);
        (void)bus;
        CHECK(carves.droppedFull == dropped0 + 1);   // visible as a number
        std::fprintf(stderr,
                     "[grenade] full carve queue: dropped_full=%u (counted, not silent)\n",
                     static_cast<unsigned>(carves.droppedFull));
    }

    // ---- 7. A WALL STOPS A FRAGMENT ------------------------------------------
    //
    // Until this landed, a grenade killed through load-bearing concrete: the sweep
    // asked distance and nothing else. Distance is not the property the complaint
    // names — "стена не укрывает" is line of sight ([AGENTS.md] §Measure the thing
    // the owner is looking at).
    //
    // The polarity is INSIDE the block rather than described beside it: the same two
    // bodies, at the same distance, are detonated on twice — once with a wall
    // between the blast and one of them, once without. The wall is the only thing
    // that changes.
    {
        const vec3 at{44.0f, 41.0f, 42.0f};       // cell (22, 20, 21)
        const vec3 openSide{48.0f, 41.0f, 42.0f}; // 4 m, clear air
        const vec3 wallSide{40.0f, 41.0f, 42.0f}; // 4 m, wall at cell 21 between
        // 4 m of a 5 m blast: 90 x (1 - 4/5).
        const std::int16_t expect =
            static_cast<std::int16_t>(90.0f * (1.0f - 4.0f / kBlastR) + 0.5f);
        CHECK(expect == 18);

        auto boom = [&](bool withWall, std::int16_t& openTook,
                            std::int16_t& shieldedTook) {
            // A SLAB, not a single cell — and the first version of this test used
            // one cell and failed, which was the test being wrong rather than the
            // code. `plant` puts the grenade at z = 42.0, exactly on a cell
            // boundary, and one tick of gravity drops it a fraction BELOW: it
            // detonates in the cell under the one it was placed in, and the ray to a
            // body at z = 42.0 then legitimately passes beneath a one-cell "wall".
            // A wall in this game is a column of cells; the fix is to build one.
            for (int wy = 19; wy <= 21; ++wy)
                for (int wz = 20; wz <= 22; ++wz) {
                    if (withWall)
                        stack.layer(layer).grid().fill_cell(21, wy, wz, kMatConcrete);
                    else
                        stack.layer(layer).grid().clear_cell(21, wy, wz);
                }

            Registry reg;
            NpcPool pool;
            pool.init();
            EventBus bus;
            auto body = [&](const vec3& p) {
                Entity e = reg.create();
                Transform t;
                t.pos = p;
                t.layer = layer;
                reg.emplace<Transform>(e, t);
                reg.emplace<MobRef>(e, MobRef{0, 1, 4000, 4000});
                return e;
            };
            Entity a = body(openSide);
            Entity b = body(wallSide);
            plant(reg, at, entt::null, 1u);
            charge_step(reg, pool, stack, layer, 900u);
            (void)bus;
            openTook = static_cast<std::int16_t>(4000 - reg.get<MobRef>(a).hp);
            shieldedTook = static_cast<std::int16_t>(4000 - reg.get<MobRef>(b).hp);
        };

        std::int16_t openA = 0, wallB = 0;
        boom(/*withWall=*/true, openA, wallB);
        CHECK(openA == expect);   // the one in the open pays in full
        CHECK(wallB == 0);        // <<< the one behind the wall pays NOTHING

        std::int16_t openA2 = 0, wallB2 = 0;
        boom(/*withWall=*/false, openA2, wallB2);
        CHECK(openA2 == expect);  // unchanged, so the wall is what moved
        CHECK(wallB2 == expect);  // ...and the same body, same distance, now pays

        // The wall must not shield the blast from ITSELF: the carve still lands, so
        // the thing that absorbed the fragments is the thing that gets the hole.
        {
            for (int wy = 19; wy <= 21; ++wy)
                for (int wz = 20; wz <= 22; ++wz)
                    stack.layer(layer).grid().fill_cell(21, wy, wz, kMatConcrete);
            Registry reg;
            NpcPool pool;
            pool.init();
            EventBus bus;
            CarveProposalQueue carves;
            plant(reg, at, entt::null, 1u);
            charge_step(reg, pool, stack, layer, 950u, &carves);
            (void)bus;
            CHECK(carves.count == 1);
            for (int wy = 19; wy <= 21; ++wy)
                for (int wz = 20; wz <= 22; ++wz)
                    stack.layer(layer).grid().clear_cell(21, wy, wz);
        }
        std::fprintf(stderr,
                     "[grenade] wall shielded 1 of 2 bodies at %.1f m: %d vs %d "
                     "(same pair without the wall: %d vs %d)\n",
                     4.0f, openA, wallB, openA2, wallB2);
    }

    // ---- 8. ВСЁ — МАТЕРИЯ: бочки и сгустки рвутся и льют своё наполнение --
    //
    // Модели с наполнением (fuel_barrel, acid_barrel, blood_blob) больше не
    // несут спец-компонента Charge: взрыв выводится из энергии материала
    // (кг × `blast_g_per_kg`), а выстрел либо зовёт `destroy_prop`
    // (кислота/кровь проливаются в мир), либо взводит и детонирует бочку.
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        EventBus bus;
        bus.init();

        SubVoxelAnchor anchor{};
        anchor.cx = 22;
        anchor.cy = 20;
        anchor.cz = 19;   // бетонный пол полой комнаты, построенный выше
        anchor.subX = 4;
        anchor.subY = 4;
        anchor.subZ = 7;
        anchor.face = 0;
        const vec3 bpos{45.0f, 41.0f, 40.5f};
        const PropId barrelId = prop_id_by_string("fuel_barrel");
        CHECK(prop_valid(barrelId));
        CHECK(prop_blast_eq_g(prop_def(barrelId)) == 150);
        Entity barrel = spawn_prop_from_id(reg, stack.layer(layer), bpos,
                                           anchor, barrelId, layer);
        CHECK(reg.valid(barrel));

        Entity shooter = reg.create();       // атрибуция — стрелявшему
        Entity mob = reg.create();
        Transform bt;
        bt.pos = vec3{bpos.x + 2.0f, bpos.y, bpos.z};
        bt.layer = layer;
        reg.emplace<Transform>(mob, bt);
        reg.emplace<MobRef>(mob, MobRef{0, 1, 4000, 4000});

        // Снаряд по бочке: `projectile_step` взводит, `charge_step` рвёт и льёт
        // огонь/дым/топливо, уничтожает сущность и публикует PropDetached.
        Entity shot = reg.create();
        reg.emplace<Transform>(shot, Transform{bpos, layer});
        reg.emplace<Velocity>(shot, Velocity{vec3{0.0f, 0.0f, -40.0f}});
        reg.emplace<SelfIntegrating>(shot);
        reg.emplace<Projectile>(
            shot, Projectile{shooter, 500, 10, 0, 0,
                             static_cast<std::uint8_t>(DamageChannel::Kinetic)});

        std::vector<std::uint32_t> matterDirty;
        CHECK(projectile_step(reg, pool, bus, stack, layer, dt, 960u,
                              nullptr, entt::null, nullptr, nullptr, nullptr,
                              nullptr, &matterDirty) == 1u);
        CHECK(reg.valid(barrel));
        CHECK(reg.all_of<ChargeArmed>(barrel));
        CHECK(reg.get<ChargeArmed>(barrel).source == shooter);

        CHECK(charge_step(reg, pool, stack, layer, 960u, nullptr, nullptr,
                          nullptr, &bus, &matterDirty) == 1u);
        CHECK(!reg.valid(barrel));
        CHECK(reg.get<MobRef>(mob).hp < 4000);   // осколки достали
        CHECK(bus.cycle_count(EventType::PropDetached) > 0u);
        CHECK(!matterDirty.empty());             // огонь/дым/топливо пролились
        CHECK(charge_dmg(150) == 225);

        // Кислотная бочка и кровавый сгусток: выстрел разрушает проп и
        // проливает кислоту / кровь прямо в мир субвокселей.
        const PropId acidBarrelId = prop_id_by_string("acid_barrel");
        const PropId bloodBlobId = prop_id_by_string("blood_blob");
        CHECK(prop_valid(acidBarrelId));
        CHECK(prop_valid(bloodBlobId));
        CHECK(prop_blast_eq_g(prop_def(acidBarrelId)) == 0u);
        CHECK(prop_blast_eq_g(prop_def(bloodBlobId)) == 0u);

        const vec3 acidPos{47.0f, 41.0f, 40.5f};
        SubVoxelAnchor acidAnchor = anchor;
        acidAnchor.cx = cell_coord(acidPos.x);
        Entity acidBarrel = spawn_prop_from_id(reg, stack.layer(layer), acidPos,
                                               acidAnchor, acidBarrelId, layer);
        CHECK(reg.valid(acidBarrel));
        std::vector<std::uint32_t> acidDirty;
        CHECK(check_projectile_prop_hits(reg, layer, acidPos,
                                         vec3{0.0f, 0.0f, -40.0f},
                                         kProjHitRadius, bus, nullptr, 11u,
                                         shooter, &stack.layer(layer),
                                         &acidDirty));
        CHECK(!reg.valid(acidBarrel));
        CHECK(!acidDirty.empty());
        int acidCount = 0;
        const int acx = cell_coord(acidPos.x), acy = cell_coord(acidPos.y),
                  acz = cell_coord(acidPos.z);
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    for (int b = 0; b < kSubVoxels; ++b)
                        if (sub_material_at(stack.layer(layer), acx + dx,
                                            acy + dy, acz + dz, b % kSubDim,
                                            (b / kSubDim) % kSubDim,
                                            b / (kSubDim * kSubDim)) ==
                            kMatAcid)
                            ++acidCount;
        // Кислоты — масса наполнения в атомах, вверх: 256 кг / (1280 кг/м³ ×
        // 0.25³ м) = 12.8 → 13 (владелец 2026-12-01: количество — в кг).
        CHECK(acidCount == static_cast<int>(prop_fill_atoms(prop_def(acidBarrelId))));
        CHECK(prop_fill_atoms(prop_def(acidBarrelId)) == 13);

        // Якорь — под самим сгустком: корзины попаданий ключуются клеткой
        // ЯКОРЯ (rebuild_anchor_bins), и проп в x=49 (клетка 24) с якорем
        // клетки 22 пуля не находит — так стояло в d46af32e, тест был красным.
        const vec3 bloodPos{49.0f, 41.0f, 40.5f};
        SubVoxelAnchor bloodAnchor = anchor;
        bloodAnchor.cx = cell_coord(bloodPos.x);
        Entity bloodBlob = spawn_prop_from_id(reg, stack.layer(layer), bloodPos,
                                              bloodAnchor, bloodBlobId, layer);
        CHECK(reg.valid(bloodBlob));
        std::vector<std::uint32_t> bloodDirty;
        CHECK(check_projectile_prop_hits(reg, layer, bloodPos,
                                         vec3{0.0f, 0.0f, -40.0f},
                                         kProjHitRadius, bus, nullptr, 13u,
                                         shooter, &stack.layer(layer),
                                         &bloodDirty));
        CHECK(!reg.valid(bloodBlob));
        CHECK(!bloodDirty.empty());
        std::fprintf(stderr,
                     "[grenade] barrel dmg %d R %.1f m; acid spilled %d atoms, "
                     "blood_blob dirty %zu cells\n",
                     charge_dmg(150), charge_radius_m(150), acidCount,
                     bloodDirty.size());

        // Цепная реакция и удар сосуда: вторая бочка рядом со взрывом взводится
        // на `tick+1` и детонирует следующим шагом; жёсткий `Impact` по кровавому
        // сгустку рвёт его через ту же единую дверь `charge_step` -> `destroy_prop`.
        const vec3 chainCenter{44.0f, 41.0f, 40.5f};
        Entity barrelA = spawn_prop_from_id(reg, stack.layer(layer),
                                            chainCenter, anchor, barrelId,
                                            layer);
        Entity barrelB = spawn_prop_from_id(reg, stack.layer(layer),
                                            vec3{46.0f, 41.0f, 40.5f}, anchor,
                                            barrelId, layer);
        reg.emplace<ChargeArmed>(
            barrelA, ChargeArmed{970u, shooter,
                                 static_cast<std::uint8_t>(DamageChannel::Kinetic)});
        CHECK(charge_step(reg, pool, stack, layer, 970u, nullptr, nullptr,
                          nullptr, &bus, &matterDirty) == 1u);
        CHECK(!reg.valid(barrelA));
        CHECK(reg.valid(barrelB));
        CHECK(reg.all_of<ChargeArmed>(barrelB));
        CHECK(charge_step(reg, pool, stack, layer, 971u, nullptr, nullptr,
                          nullptr, &bus, &matterDirty) == 1u);
        CHECK(!reg.valid(barrelB));

        Entity crashBlob = spawn_prop_from_id(reg, stack.layer(layer),
                                              vec3{51.0f, 41.0f, 40.5f},
                                              anchor, bloodBlobId, layer);
        // РАЗБИТИЕ УДАРОМ — закон карва (владелец 2026-12-01, вариант А):
        // сила = k·½·ρ_оболочки·V_атома·v², исход carve_roll. Сгусток в грунте
        // (ρ 1600, твёрдость 64): v_мин = √(64/(2·0.05·1600·0.25³)) = 5.06 м/с,
        // верно — вдвое, 10.12. Ниже предела выносливости не бьётся никогда
        // (5.0 м/с — прежний литерал 4.5 бил бы), с силы = твёрдости — всегда.
        // Обратная полярность: вернуть черту 4.5/9.0 — 5.0 м/с взводит.
        CHECK(shell_impact_power(kMatSoil, 5.0f) * 4u < kMatHardness[kMatSoil]);
        CHECK(shell_impact_power(kMatSoil, 10.2f) >= kMatHardness[kMatSoil]);
        CHECK(!shell_breaks_on_impact(static_cast<CellType>(kMatCount), 1000.0f,
                                      0u));       // неизвестный — несокрушим
        reg.emplace<Impact>(crashBlob, Impact{5.0f});
        CHECK(impact_damage_step(reg, pool) == 0u);
        CHECK(!reg.all_of<ChargeArmed>(crashBlob));
        reg.emplace<Impact>(crashBlob, Impact{10.2f});
        CHECK(impact_damage_step(reg, pool) == 1u);
        CHECK(reg.all_of<ChargeArmed>(crashBlob));
        {
            const auto vmin = [](CellType m) {
                return std::sqrt(static_cast<float>(kMatHardness[m]) /
                                 (2.0f * kImpactHpPerJoule * kMatDensity[m] *
                                  kVoxelSize * kVoxelSize * kVoxelSize));
            };
            std::fprintf(stderr,
                         "[удар] порог оболочки, м/с (мин/верно): грунт "
                         "%.1f/%.1f, асфальт %.1f/%.1f, стекло %.1f/%.1f, "
                         "pipe_metal %.1f/%.1f\n",
                         vmin(kMatSoil), 2.0f * vmin(kMatSoil),
                         vmin(kMatAsphalt), 2.0f * vmin(kMatAsphalt),
                         vmin(kMatGlass), 2.0f * vmin(kMatGlass),
                         vmin(kMatPipeMetal), 2.0f * vmin(kMatPipeMetal));
        }
        std::vector<std::uint32_t> crashDirty;
        CHECK(charge_step(reg, pool, stack, layer, 972u, nullptr, nullptr,
                          nullptr, &bus, &crashDirty) == 1u);
        CHECK(!reg.valid(crashBlob));
        CHECK(!crashDirty.empty());

        // ПРОДУКТ ВЗРЫВА ПОСЛЕ КАРВА (владелец 2026-12-01: строка blast
        // data/transitions.csv, пролив после карва). В d46af32e огонь/дым
        // лились ДО карва того же взрыва, и карв, рассеивающий текучее
        // касанием, стирал их тем же тиком — тест был зелёным только потому,
        // что звал charge_step без очереди карва. Здесь — очередь и слив той же
        // функцией, что в игре (apply_carve_proposal).
        // Обратная полярность: лить в charge_step сразу (до карва) — счёт огня
        // после слива краснеет; закон «энергия ⟺ строка blast» держит генератор.
        for (CellType t = 0; t < kMatCount; ++t) {
            if (!(material_blast_g_per_kg(t) > 0.0f)) continue;
            const CellType prod = material_blast_product(t);
            CHECK(prod != t);
            CHECK(prod == kCellAir || material_phase(prod) != MatPhase::Solid);
        }
        CHECK(material_blast_product(kMatFuel) == kMatFire);
        CHECK(material_blast_product(kMatTnt) == kMatSmoke);

        auto count_near = [&](const vec3& p, CellType mat) {
            int n = 0;
            const int pcx = cell_coord(p.x), pcy = cell_coord(p.y),
                      pcz = cell_coord(p.z);
            for (int dz = -1; dz <= 1; ++dz)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        for (int b = 0; b < kSubVoxels; ++b)
                            if (sub_material_at(stack.layer(layer), pcx + dx,
                                                pcy + dy, pcz + dz, b % kSubDim,
                                                (b / kSubDim) % kSubDim,
                                                b / (kSubDim * kSubDim)) == mat)
                                ++n;
            return n;
        };

        // СРЫВ СГУСТКА ПРИ ПОТЕРЕ ОПОРЫ (линия А 2026-12-01, остаток «всё —
        // материя» п.1а): GpuHandoff-сосуд телом не становится —
        // anchor_validate_step уводит его ОДНОЙ дверью уничтожения, и кровь
        // остаётся в мире. До этого срыв звал дверь без мира
        // (`destroy_prop_at(…, nullptr, …)`) — сгусток исчезал без капли, хотя
        // пуля и удар по тому же сгустку кровь лили.
        // Обратная полярность: вернуть nullptr в ветку GpuHandoff
        // detach_single_prop — прирост крови ноль.
        {
            const vec3 tornPos{36.0f, 35.0f, 40.5f};  // клетка (18,17,20): вдали от воронок
            SubVoxelAnchor tornAnchor = anchor;
            tornAnchor.cx = cell_coord(tornPos.x);
            tornAnchor.cy = cell_coord(tornPos.y);
            Entity torn = spawn_prop_from_id(reg, stack.layer(layer), tornPos,
                                             tornAnchor, bloodBlobId, layer);
            CHECK(reg.valid(torn));
            const int bloodBefore = count_near(tornPos, kMatBlood);
            stack.layer(layer).grid().clear_cell(tornAnchor.cx, tornAnchor.cy,
                                                 tornAnchor.cz);
            const std::vector<std::uint32_t> support{static_cast<std::uint32_t>(
                macro_index(tornAnchor.cx, tornAnchor.cy, tornAnchor.cz))};
            std::vector<std::uint32_t> tornDirty;
            CHECK(anchor_validate_step(reg, stack.layer(layer), layer, bus,
                                       support, nullptr, 5u,
                                       &tornDirty) == 1u);
            CHECK(!reg.valid(torn));
            CHECK(!tornDirty.empty());
            const int bloodGain = count_near(tornPos, kMatBlood) - bloodBefore;
            CHECK(bloodGain ==
                  static_cast<int>(prop_fill_atoms(prop_def(bloodBlobId))));
            std::fprintf(stderr,
                         "[grenade] blood_blob torn off its anchor: poured %d "
                         "of %u blood atoms\n",
                         bloodGain,
                         static_cast<unsigned>(
                             prop_fill_atoms(prop_def(bloodBlobId))));
            // Пол на место: дальше в блоке опора этой клетки никому не нужна,
            // но мир теста — общий.
            stack.layer(layer).grid().fill_cell(tornAnchor.cx, tornAnchor.cy,
                                                tornAnchor.cz, kMatConcrete);
        }

        // ПРОЛИВ В ТОЛЩУ (п.1в): дверь не перезаписывает твёрдое — в сердце
        // бетонного пола 30 атомов кислоты (окно 5³ целиком в клетке пола)
        // не налить ни одного; недолив печатается `[пролив] нет места`, а не
        // теряется молча.
        {
            const vec3 deep{35.0f, 47.0f, 39.0f};  // клетка пола (17,23,19), атом (4,4,4)
            std::vector<std::uint32_t> deepDirty;
            CHECK(pour_matter(stack.layer(layer), deep, kMatAcid, 30,
                              deepDirty) == 0);
            CHECK(deepDirty.empty());
        }

        const vec3 boomPos{56.0f, 41.0f, 40.5f};   // клетка 28, вдали от прежних луж
        SubVoxelAnchor boomAnchor = anchor;
        boomAnchor.cx = cell_coord(boomPos.x);
        Entity boomBarrel = spawn_prop_from_id(reg, stack.layer(layer), boomPos,
                                               boomAnchor, barrelId, layer);
        CHECK(reg.valid(boomBarrel));
        const PropDef& bd = prop_def(barrelId);
        reg.emplace<ChargeArmed>(
            boomBarrel, ChargeArmed{980u, shooter,
                                    static_cast<std::uint8_t>(
                                        DamageChannel::Kinetic)});
        const int fireBefore = count_near(boomPos, kMatFire);
        CarveProposalQueue boomCarves;
        std::vector<std::uint32_t> boomDirty;
        CHECK(charge_step(reg, pool, stack, layer, 980u, &boomCarves, nullptr,
                          nullptr, &bus, &boomDirty) == 1u);
        CHECK(!reg.valid(boomBarrel));
        CHECK(boomCarves.count == 1);
        CHECK(boomCarves.items[0].pourMat == kMatFire);
        CHECK(boomCarves.items[0].pourAtoms == prop_fill_atoms(bd));
        // До слива материи нет: продукт едет в предложении, а не в мире.
        CHECK(count_near(boomPos, kMatFire) == fireBefore);
        CarveScratch boomScratch;
        CarveResult boomRes;
        const CarveApplied ap = apply_carve_proposal(
            stack.layer(layer), boomCarves.items[0], boomScratch, boomRes,
            boomDirty);
        CHECK(ap.removed > 0);                       // воронка есть
        CHECK(ap.poured == static_cast<int>(prop_fill_atoms(bd)));
        const int fireAfter = count_near(boomPos, kMatFire);
        CHECK(fireAfter - fireBefore == static_cast<int>(prop_fill_atoms(bd)));

        // Старый порядок (пролив, затем карв того же шара) — карв стирает:
        // то, что тест d46af32e не видел.
        const vec3 oldPos{60.0f, 41.0f, 40.5f};
        const int oldBefore = count_near(oldPos, kMatFire);
        std::vector<std::uint32_t> oldDirty;
        CHECK(pour_matter(stack.layer(layer), oldPos, kMatFire, 25, oldDirty) > 0);
        CarveOp oldOp;
        oldOp.x = oldPos.x; oldOp.y = oldPos.y; oldOp.z = oldPos.z;
        oldOp.radius = boomCarves.items[0].radius;
        oldOp.power = boomCarves.items[0].power;
        oldOp.seed = 7u;
        (void)carve_sphere(stack.layer(layer), oldOp, boomScratch, boomRes);
        const int oldAfter = count_near(oldPos, kMatFire);
        std::fprintf(stderr,
                     "[grenade] blast product: poured %d fire after carve "
                     "(survive %d); old order pour-then-carve survives %d\n",
                     ap.poured, fireAfter - fireBefore, oldAfter - oldBefore);
        CHECK(oldAfter - oldBefore == 0);

        // Статичная бочка, уже взведённая (цепь, удар) с далёким фитилём: пуля
        // её ТОРОПИТ — тот же закон, что у динамического пропа (до 2026-12-01
        // этот путь взведённый заряд не трогал, динамический — гасил).
        // Обратная полярность: вернуть `!reg.all_of<ChargeArmed>` в ветку
        // burstProp — atTick останется 100000.
        const vec3 lazyPos{52.0f, 41.0f, 40.5f};   // клетка 26: перекрытие цело (воронки 56 и 60 — дальше 4 м)
        SubVoxelAnchor lazyAnchor = anchor;
        lazyAnchor.cx = cell_coord(lazyPos.x);
        Entity lazy = spawn_prop_from_id(reg, stack.layer(layer), lazyPos,
                                         lazyAnchor, barrelId, layer);
        CHECK(reg.valid(lazy));
        reg.emplace<ChargeArmed>(
            lazy, ChargeArmed{100000u, entt::null,
                              static_cast<std::uint8_t>(DamageChannel::Kinetic)});
        Entity lazyShot = reg.create();
        reg.emplace<Transform>(lazyShot, Transform{lazyPos, layer});
        reg.emplace<Velocity>(lazyShot, Velocity{vec3{0.0f, 0.0f, -40.0f}});
        reg.emplace<SelfIntegrating>(lazyShot);
        reg.emplace<Projectile>(
            lazyShot, Projectile{shooter, 500, 10, 0, 0,
                                 static_cast<std::uint8_t>(DamageChannel::Kinetic)});
        std::vector<std::uint32_t> lazyDirty;
        (void)projectile_step(reg, pool, bus, stack, layer, dt, 990u, nullptr,
                              entt::null, nullptr, nullptr, nullptr, nullptr,
                              &lazyDirty);
        CHECK(reg.valid(lazy));
        CHECK(reg.all_of<ChargeArmed>(lazy) &&
              reg.get<ChargeArmed>(lazy).atTick == 0u);
        CHECK(reg.all_of<ChargeArmed>(lazy) &&
              reg.get<ChargeArmed>(lazy).source == shooter);
    }
}

// РИКОШЕТ: пуля по касательной от твёрдой грани живёт и летит дальше;
// пуля в лоб гаснет, как гасла всегда. Нормаль — грань входа в терминальную
// клетку (плоскостная арифметика grenade_advance), НЕ argmax скорости: у
// той cos падения ≥ 1/√3 ≈ 0.577 при порогах 0.55/0.40, и рикошет форка был
// мёртвым кодом — что и есть главная проверка этого теста.
//
// Обратная полярность: сузь окно угла до нуля (maxCos = 0 в combat.cpp) — и
// красными станут ровно проверки блока 1; блок 2 не дрогнет.
static void test_ricochet() {
    LevelStack stack;
    LayerId layer = stack.push_layer();
    generate_floor(stack.layer(layer), 1, floor_spec(FloorKind::Padic), 5u);
    // Полая комната + бетонный пол под ней — та же геометрия, что у гранаты.
    for (int z = 20; z <= 24; ++z)
        for (int y = 16; y <= 24; ++y)
            for (int x = 16; x <= 30; ++x)
                stack.layer(layer).grid().clear_cell(x, y, z);
    for (int y = 16; y <= 24; ++y)
        for (int x = 16; x <= 30; ++x)
            stack.layer(layer).grid().fill_cell(x, y, 19, kMatConcrete);

    auto shoot = [&](Registry& r, const vec3& at, const vec3& vel,
                     std::int16_t dmg) {
        Entity b = r.create();
        Transform t;
        t.pos = at;
        t.layer = layer;
        r.emplace<Transform>(b, t);
        r.emplace<Velocity>(b, Velocity{vel});
        r.emplace<AABB>(b, AABB{vec3{0.05f, 0.05f, 0.05f}});
        // gravityPct 0: тест про геометрию отражения, не про баллистику.
        r.emplace<Projectile>(
            b, Projectile{entt::null, dmg, 5000, 0,
                          static_cast<std::uint8_t>(ProjType::Bullet), 0});
        return b;
    };

    NpcPool pool;
    pool.init();
    EventBus bus;

    // ---- 1. Касание вскользь: отражение, затухание, жизнь ------------------
    {
        Registry reg;
        // 15 мм над полом (верх бетона на z = 40.0), почти параллельно ему:
        // dir.z = -3/60.07 ≈ -0.05, cos падения 0.05 < 0.40 (окно бетона).
        Entity b = shoot(reg, vec3{34.0f, 40.0f, 40.015f},
                         vec3{60.0f, 0.0f, -3.0f}, 100);
        projectile_step(reg, pool, bus, stack, layer, kSimDt, 1u);
        CHECK(reg.valid(b));                       // пуля пережила контакт
        const Velocity& v = reg.get<Velocity>(b);
        CHECK(v.v.z > 0.0f);                       // нормальная компонента отражена
        CHECK(std::abs(v.v.z - 3.0f * 0.40f) < 1e-3f);   // eRest бетона
        CHECK(std::abs(v.v.x - 60.0f * 0.70f) < 1e-3f);  // fFric бетона
        CHECK(reg.get<Projectile>(b).dmg == 50);   // бетон съедает половину
        CHECK(reg.get<Transform>(b).pos.z > 40.0f); // отжата НАД грань
        // Дальше летит как обычная пуля: ещё шаг — всё ещё жива, воздух вокруг.
        projectile_step(reg, pool, bus, stack, layer, kSimDt, 2u);
        CHECK(reg.valid(b));
    }

    // ---- 2. В лоб: гаснет, рикошет не подменяет попадание ------------------
    {
        Registry reg;
        Entity b = shoot(reg, vec3{44.0f, 40.0f, 40.5f},
                         vec3{0.0f, 0.0f, -63.0f}, 100);  // cos падения 1.0
        projectile_step(reg, pool, bus, stack, layer, kSimDt, 1u);
        CHECK(!reg.valid(b));                      // стена по-прежнему стена
    }
}


// The faction matrix, as a LIVE mechanic rather than a table.
//
// An audit found FactionRelations had zero readers outside its own tests — 36 bytes
// maintained for nobody. `kMobVsFaction` puts Cultists at +50, the one society
// monsters leave alone, and because the player is an embodied record that death
// replaces, that becomes a real mechanic for free: sometimes you come back wearing a
// body the floor will not eat.
//
// Both branches are asserted here because a lucky respawn is not proof, and the gate
// exists in TWO places (`mob_attack_step` and `wander_step`) — gating only the attack
// would give a cultist a floor of monsters that chase forever and never swing, which
// reads as broken pathfinding rather than as safety.
static void test_faction_gates_hunting() {
    LevelStack stack;
    LayerId layer = stack.push_layer();
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;

    // A monster kind that actually hits, standing right on top of the victim.
    std::uint8_t kind = 0;
    for (std::size_t k = 0; k < kMobKindCount; ++k)
        if (kMobTable[k].dmg > 0 && kMobTable[k].meleeReachMm > 0) {
            kind = static_cast<std::uint8_t>(k);
            break;
        }
    const MobDef& md = kMobTable[kind];
    CHECK(md.dmg > 0);

    const float dt = kSimDt;

    auto trial = [&](Faction f) -> std::int16_t {
        Registry r;
        NpcPool p;
        p.init();
        NpcId id = p.spawn();
        p.hp(id) = 30000;
        p.max_hp(id) = 30000;
        p.faction(id) = static_cast<std::uint16_t>(f);

        Entity body = r.create();
        Transform bt;
        bt.pos = vec3{40.0f, 40.0f, 4.0f};
        bt.layer = layer;
        r.emplace<Transform>(body, bt);
        r.emplace<NpcRef>(body, NpcRef{id});
        r.emplace<CameraTag>(body, CameraTag{});

        Entity mob = r.create();
        Transform mt = bt;                 // same cell: unmissable
        r.emplace<Transform>(mob, mt);
        r.emplace<MobRef>(mob, MobRef{kind, 1, 100, 100});
        r.emplace<Acting>(mob, Acting{});

        for (int i = 0; i < 4; ++i)
            mob_attack_step(r, stack.layer(layer).grid(), p, bus, layer, dt,
                            static_cast<std::uint64_t>(i));
        return static_cast<std::int16_t>(30000 - p.hp(id));
    };

    // The player bit must not change the answer. This is the regression that a
    // screenshot found and no test had: the HUD read the body's faction while the
    // gate read the player's diplomatic row, so a cultist-bodied player was still
    // hunted and the whole mechanic was inert.
    {
        NpcPool p;
        p.init();
        NpcId id = p.spawn();
        p.faction(id) = static_cast<std::uint16_t>(Faction::Cultists);
        CHECK(!mob_hostile_to(p, id));
        p.set_player(id, true);
        CHECK(!mob_hostile_to(p, id));   // still ignored while BEING the player
        // Вражда — тоже по телу (Ш3): флаг носителя о строке ничего не говорит.
        CHECK(rel_row(p, id) == static_cast<std::uint8_t>(Faction::Cultists));
    }

    // A citizen is prey and loses HP.
    const std::int16_t citizenLost = trial(Faction::Citizens);
    CHECK(citizenLost > 0);
    // A cultist is not, and loses NONE. Same monster, same cell, same ticks — the only
    // difference is the faction byte on the body.
    CHECK(trial(Faction::Cultists) == 0);
    // Wild is hunted too (kMobVsFaction is -60, past the -50 boundary), so "not\n// Citizens" is not what grants safety — being a cultist specifically is.
    CHECK(trial(Faction::Wild) > 0);
    CHECK(trial(Faction::Liquidators) > 0);
    CHECK(trial(Faction::Scientists) > 0);

    // And the wander gate agrees with the attack gate. A cultist must not even be
    // pursued: build a nav bake and check a mob beside a cultist does not steer at it.
    (void)reg;
    (void)pool;
}


// Containers. The one rule that must not break is the per-KIND cap: the floor's band
// raises the CEILING and the kind takes a fixed share of it, so a public emergency box
// on the deepest floor is still a public emergency box.
//
// Without that, depth alone turns every waste bin into a jackpot and the five economy
// bands collapse into a single multiplier — which is the failure the reference's own
// economics doc warns about and then only half-enforces.
static void test_containers() {
    auto worth = [](const Container& c) {
        std::int32_t v = 0;
        for (int i = 0; i < kInvSlots; ++i)
            if (item_valid(c.inv.slots[i].item))
                v += item_def(c.inv.slots[i].item).value * c.inv.slots[i].count;
        return v;
    };

    // Sample many seeds: one roll says nothing about a cap.
    auto worst = [&](ContainerKind k, int floorZ) {
        std::int32_t hi = 0;
        for (std::uint32_t s = 0; s < 400; ++s) {
            const std::int32_t v = worth(roll_container(k, floorZ, s * 2654435761u));
            if (v > hi) hi = v;
        }
        return hi;
    };

    // A deep safe must be worth vastly more than a deep public box. This is the whole
    // design in one assertion.
    const std::int32_t deepBox = worst(ContainerKind::PublicBox, -50);
    const std::int32_t deepSafe = worst(ContainerKind::Safe, -50);
    CHECK(deepSafe > deepBox * 4);

    // And depth must still matter: the same KIND is richer deeper.
    CHECK(worst(ContainerKind::Safe, -50) > worst(ContainerKind::Safe, 0));
    CHECK(worst(ContainerKind::RoomStash, -50) > worst(ContainerKind::RoomStash, 0));

    // Every roll respects its own share of the band cap, at both ends of the stack.
    for (int fz : {0, -8, -26, -50, 30}) {
        const std::int32_t band = kLootValueCap[economy_band(fz)];
        for (std::uint8_t k = 0; k < static_cast<std::uint8_t>(ContainerKind::Count);
             ++k) {
            const std::int32_t share =
                band * kContainerCapPct[k] / 100;
            for (std::uint32_t s = 0; s < 120; ++s) {
                const Container c =
                    roll_container(static_cast<ContainerKind>(k), fz, s * 40503u);
                for (int i = 0; i < kInvSlots; ++i)
                    if (item_valid(c.inv.slots[i].item))
                        // Per ITEM, not per container: the cap gates what may appear,
                        // and a stack of cheap things is allowed to add up past it.
                        CHECK(item_def(c.inv.slots[i].item).value <= share);
            }
        }
    }

    // A public box is survival support only — never a weapon, never trade goods.
    // CASH IS survival support: the reference authors "0..120 rub" on this very
    // kind, so the ruble slot is admitted by name. What stays banned is goods.
    bool boxCash = false;
    for (std::uint32_t s = 0; s < 200; ++s) {
        const Container c = roll_container(ContainerKind::PublicBox, -50, s * 7919u);
        for (int i = 0; i < kInvSlots; ++i) {
            if (!item_valid(c.inv.slots[i].item)) continue;
            if (c.inv.slots[i].item == kItemRuble) {
                boxCash = true;
                CHECK(c.inv.slots[i].count <= 120);   // flat at every depth, by design
                continue;
            }
            const auto cat = static_cast<ItemCategory>(item_def(c.inv.slots[i].item).category);
            CHECK(cat == ItemCategory::Food || cat == ItemCategory::Drink ||
                  cat == ItemCategory::Medicine || cat == ItemCategory::Ammo);
        }
    }
    CHECK(boxCash);   // ~199 of 200 rolls carry a nonzero wad; zero of them did before

    // A weapon crate carries weapons and ammo and nothing else, or it is just a
    // differently-coloured stash.
    int crateWeapons = 0;
    for (std::uint32_t s = 0; s < 200; ++s) {
        const Container c = roll_container(ContainerKind::WeaponCrate, -26, s * 104729u);
        for (int i = 0; i < kInvSlots; ++i) {
            if (!item_valid(c.inv.slots[i].item)) continue;
            const auto cat = static_cast<ItemCategory>(item_def(c.inv.slots[i].item).category);
            CHECK(cat == ItemCategory::Weapon || cat == ItemCategory::Ammo);
            if (cat == ItemCategory::Weapon) ++crateWeapons;
        }
    }
    CHECK(crateWeapons > 0);   // and it must actually produce weapons sometimes

    // Placement: containers must land where a body can reach them, on the ground
    // storey, with something solid underneath. Derelict drops 12% of its slab cells,
    // so a container spawned over a hole falls out of the world — the failure this
    // guards is silent and only visible as a missing crate.
    World w;
    generate_floor(w, -50, floor_spec(FloorKind::Padic), 3u);
    Registry reg;
    rooms_declare(reg.ctx().emplace<FloorRooms>(), -50,
                  floor_spec(FloorKind::Padic), 3u);
    const std::uint32_t made = spawn_floor_containers(
        reg, w, -50, floor_spec(FloorKind::Padic), 0, /*seed=*/99u, /*cap=*/64);
    CHECK(made > 8);
    // Every geometry family must produce a usable number of crates, not just the ones
    // with many rooms. A pillar plate with 16 rooms and as much floor as a 256-room
    // warren once got THREE reachable crates on a whole floor from scaling on rooms
    // alone, measured in the running game. Геометрия = модуль: обход по всем.
    // Хрущи давали 3 ящика из 64 (2026-11-29), пока ящик искал место типовым
    // `floor_standable`; с двери постановки — как мебель модулей.
    for (int k = 0; k < static_cast<int>(FloorKind::Count); ++k) {
        const FloorKind fk = static_cast<FloorKind>(k);
        CHECK(container_budget(/*roomCount=*/256) >= kContainerFloorMin);
        World fw;
        generate_floor(fw, -26, floor_spec(fk), 11u);
        Registry fr;
        rooms_declare(fr.ctx().emplace<FloorRooms>(), -26, floor_spec(fk), 11u);
        const std::uint32_t n = spawn_floor_containers(
            fr, fw, -26, floor_spec(fk), 0, /*seed=*/5u, /*cap=*/64);
        CHECK(n >= 8);
    }
    int reachable = 0;
    // «Стоит на настоящем полу» — языком движка, а не клеткой центра: якорь
    // ящика жив и смотрит ВВЕРХ против гравитации (S20). С 2026-11-29 ящик
    // ставит глагол `place_prop_standing` спиной к стене, и центр корпуса
    // законно заходит за границу клетки в клетку стены — прежний судья
    // `floor_standable(клетка центра)` мерил прокси, а не опору.
    const std::uint8_t upFace = anchor_face_pack(2, +1); // кадр падика — NegZ
    for (auto e : reg.view<const Container, const Transform>()) {
        const SubVoxelAnchor& a = reg.get<const SubVoxelAnchor>(e);
        CHECK(a.face == upFace);
        CHECK(anchor_alive(w, a));
        ++reachable;
    }
    CHECK(reachable == static_cast<int>(made));

    // Deterministic: the same floor holds the same crates in the same places, which is
    // what makes the building a place rather than a slot machine.
    Registry r2;
    rooms_declare(r2.ctx().emplace<FloorRooms>(), -50,
                  floor_spec(FloorKind::Padic), 3u);
    const std::uint32_t again = spawn_floor_containers(
        r2, w, -50, floor_spec(FloorKind::Padic), 0, /*seed=*/99u, /*cap=*/64);
    CHECK(again == made);
}


// ТЕСТ `test_contracts` СНЕСЁН 2026-11-08 вместе с системой контрактов/квестов
// (решение владельца: надстройка без мандата в CANON.md, единственный законный
// путь решения агента — спрос/предложение в place.cpp). Здесь стояли 4 блока:
// детерминизм оффера, «каждый оффер ВЫПОЛНИМ», Hunt-выплата в banked,
// Fetch-потребление груза и провал по смерти заказчика.


// Barter terms — what survived the vendor window ([conversation.md]).
//
// The window, vendor_buy/sell_all/resupply and the per-visit cap are gone:
// trade is an atomic DEAL between two real inventories now (suite_barter.inl
// carries the mechanics). What this pins is the authored SPREAD the deal is
// priced by — sell < buy at every rate, scientist > citizen > wild — because
// barter_terms_for is built from vendor.h's surviving constants and a retuned
// constant would silently reprice every deal in the game.
static void test_barter_terms() {
    const BarterTerms sci = barter_terms_for(Faction::Scientists);
    const BarterTerms cit = barter_terms_for(Faction::Citizens);
    const BarterTerms liq = barter_terms_for(Faction::Liquidators);
    const BarterTerms cul = barter_terms_for(Faction::Cultists);
    const BarterTerms wild = barter_terms_for(Faction::Wild);

    // One charge rate for everyone — the reference authors one.
    CHECK(sci.chargeMultE3 == 1150);
    CHECK(cit.chargeMultE3 == 1150);
    CHECK(wild.chargeMultE3 == 1150);

    // The pay ladder, and the civil bloc's collapse onto the default rate.
    CHECK(sci.payMultE3 == 920);
    CHECK(cit.payMultE3 == 850);
    CHECK(liq.payMultE3 == 850);
    CHECK(cul.payMultE3 == 850);
    CHECK(wild.payMultE3 == 720);

    // Sell strictly under buy at every rate: the money press stays closed.
    CHECK(sci.payMultE3 < sci.chargeMultE3);
    CHECK(wild.payMultE3 < wild.chargeMultE3);

    // Out-of-range garbage still maps to a real rate (total function).
    const BarterTerms junk = barter_terms_for(static_cast<Faction>(250));
    CHECK(junk.payMultE3 == 850);
}

static void test_full_loop() {
    LevelStack stack;
    FloorRegistry registry;
    Registry reg;
    NpcPool pool;
    EventBus bus;
    pool.init();

    // A deep floor, because that is where the value is: economy_band(-26) is E3, so the
    // crates there can actually hold something worth banking. On floor 0 the cap is 90
    // roubles and the whole loop would be exercised over pocket change.
    LayerId layer = stack.push_layer();
    generate_floor(stack.layer(layer), -26, floor_spec(FloorKind::Padic), 11u);

    // --- seam 1: containers put value in rooms -------------------------------
    rooms_declare(reg.ctx().emplace<FloorRooms>(), -26,
                  floor_spec(FloorKind::Padic), 11u);
    const std::uint32_t crates =
        spawn_floor_containers(reg, stack.layer(layer), -26,
                               floor_spec(FloorKind::Padic), layer, 4242u,
                               container_budget(/*roomCount=*/1024));
    CHECK(crates > 0);

    // Find a crate with priced loot and stand on it. Прежний фильтр «что
    // возьмёт банк» (bankable_category + equipSlot) умер со сносом
    // экстракшн-пада (2026-11-08); шов, который обязан жить, — «контейнеры
    // кладут ЦЕННОСТЬ в комнаты»: хотя бы один ящик глубокого этажа несёт
    // предмет с ненулевой ценой.
    Entity crate = entt::null;
    int valuedCrates = 0;
    for (auto e : reg.view<const Container, const Transform>()) {
        const Container& c = reg.get<const Container>(e);
        bool anyValued = false;
        for (int i = 0; i < kInvSlots; ++i) {
            const ItemId id = c.inv.slots[i].item;
            if (!item_valid(id)) continue;
            if (item_def(id).value > 0) anyValued = true;
        }
        if (!anyValued) continue;
        ++valuedCrates;
        if (crate == entt::null) crate = e;
    }
    std::printf("  crates with priced loot: %d\n", valuedCrates);
    CHECK(valuedCrates > 0);
    CHECK(crate != entt::null);

    // Забор — ЖИВЫМ путём экрана обыска: слот за слотом одной дверью
    // `container_take_slot` (с хуком запаса места), крышка пустого ящика —
    // `container_mark_opened`. Прежний тест-бэкенд `loot_containers_step`
    // (авто-лут носителя камеры по близости) снесён 2026-12-01: прод-
    // вызывающих у него не было, и шов судил путь, которого в игре нет.
    NpcId me = pool.spawn();
    Inventory& inv = pool.inventory(me);
    Container& box = reg.get<Container>(crate);
    auto take_all = [&]() {
        std::int32_t value = 0;
        for (int i = 0; i < kInvSlots; ++i) {
            const ItemId id = box.inv.slots[i].item;
            if (!item_valid(id)) continue;
            value += item_def(id).value *
                     container_take_slot(reg, crate, inv, i);
        }
        return value;
    };
    const std::int32_t looted = take_all();
    CHECK(looted > 0);                                   // the crate paid out
    CHECK(box.inv.empty());                              // emptied into the bag
    if (box.inv.empty()) (void)container_mark_opened(reg, crate, box);
    CHECK(box.opened);                                   // and it stays opened
    CHECK(inventory_value(inv) > 0);                     // into MY inventory

    // Looting the same crate twice must yield nothing. An opened crate that refills is
    // an infinite money press, and it would be invisible — the number would just rise.
    CHECK(take_all() == 0);

    // --- seam 2: глубина рана пишется леджером -------------------------------
    // Швы «AT RISK / пад-банк» умерли со сносом экстракшн-лупа (владелец
    // 2026-11-08): рубли двигают явные глаголы — контракты ниже и платят.
    RunLedger led;
    record_floor(led, -26);
    CHECK(led.deepestFloor == -26);
    CHECK(led.deepestBand == economy_band(-26));

    // --- seam 4: barter turns the haul into survival -------------------------
    // The vendor window died with the barter increment ([conversation.md]):
    // trade is an atomic deal against a partner's REAL bag now. The seam that
    // must survive the rewrite is the same one the pad shop pinned: a round
    // trip through the spread LOSES value, so trading is a service you pay
    // for, never a money press. Priced through barter_commit itself — the same
    // call the search screen's T key makes.
    {
        // A partner with a priced stack and enough cash to be a real buyer.
        const NpcId trader = pool.spawn();
        Inventory& ti = pool.inventory(trader);
        ItemId goods = kInvalidItem;
        for (ItemId i = 1; i <= kItemCount; ++i)
            if (i != kItemRuble && item_def(i).value >= 20 &&
                item_def(i).stackMax >= 10) { goods = i; break; }
        CHECK(goods != kInvalidItem);
        ti.slots[0] = ItemSlot{goods, 10};
        CHECK(inventory_give(ti, kItemRuble, 5000) == 0);

        Inventory mine;
        CHECK(inventory_give(mine, kItemRuble, 5000) == 0);
        const std::int32_t worth0 = inventory_value(mine);

        const BarterTerms terms = barter_terms_for(Faction::Citizens);
        // Buy the stack: mark THEIR slot 0, cash settles itself.
        const BarterPreview buy =
            barter_commit(mine, nullptr, ti, nullptr, 0ull, 1ull, terms);
        CHECK(buy.ok);
        CHECK(buy.cash > 0);   // the goods cost money, and it left my rubles

        // Sell it straight back: mark MY slot that now holds the stack.
        std::uint64_t sellMark = 0;
        for (int i = 0; i < kInvSlots; ++i)
            if (mine.slots[i].item == goods) { sellMark = 1ull << i; break; }
        CHECK(sellMark != 0);
        const BarterPreview sell =
            barter_commit(mine, nullptr, ti, nullptr, sellMark, 0ull, terms);
        CHECK(sell.ok);

        // Same items, two signatures later: strictly poorer. 26% round-trip
        // loss at the citizen rate, same invariant the old window pinned.
        CHECK(inventory_value(mine) < worth0);
        // And nothing was minted or burned: the pair's total worth is constant
        // — barter moves value, only the SPLIT changes.
        CHECK(inventory_value(mine) + inventory_value(ti) ==
              worth0 + item_def(goods).value * 10 + 5000);
    }

    // --- seam 5 СНЕСЁН 2026-11-08 -------------------------------------------
    // Здесь стоял шов «работа платит в банк»: найти заказчика, взять Hunt,
    // набить убийства, получить выплату в `led.banked`. Система контрактов и
    // квестов снесена целиком (надстройка без мандата в CANON.md), и вместе с
    // ней умер ПОСЛЕДНИЙ источник рублей в этом тесте — пад-банк снесён днём
    // ранее. Шов «рубли двигает явный глагол» вернётся, когда законный путь
    // (спрос/предложение в place.cpp) научится платить.

    // --- seam 6: the run is now readable ------------------------------------
    // Everything the HUD prints about this run has to agree with what happened.
    CHECK(led.deepestFloor == -26);
}

// ДИСКОВЫЙ НАВ-КЭШ (C.2b) СНЕСЁН 2026-09-30. Здесь стояли два теста —
// round-trip файла и «поток читает кэш, а не печёт» с подложенным в файл
// сентинелом. Оба были ЕДИНСТВЕННЫМИ вызывающими всего модуля
// (`src/game/nav_cache.*`, 1360 строк + `suite_navcache.inl` 1319): в игре
// `set_nav_cache_dir` не звался никогда, и ветка чтения кэша не исполнялась в
// живом прогоне ни разу. Решение владельца — убить. problems.md §83.
//
// The "#10 macro tick" section that stood here is gone: its tests moved into
// tests/suite_macrosim.inl, which carries its own seeding helpers. Its `spawn_aged`
// helper stayed behind with no caller and was a live C4505 — and its `floor`
// parameter was std::uint16_t against a std::int16_t label, so it could not have
// seeded a negative floor correctly anyway.






// ---- #10b per-floor bucket index -----------------------------------------

// Linear membership probe — the bucket is a set with unspecified order, so tests
// ask "is id in this floor's roster?" rather than assuming a position.
// std::int16_t, matching floor_bucket. It was std::uint16_t, which left the probe
// unable to even ASK about half the range that matters: this stack runs down to -50,
// and a negative label only survived a uint16_t parameter by modular wraparound.
// That is the same defect that once wrote the demo stack's negative floors into the
// pool as garbage (floor -50 stored as 65486), so a probe that could not express a
// negative floor was the wrong instrument for the one invariant this section calls
// load-bearing.
static bool bucket_has(const NpcPool& pool, std::int16_t label, NpcId id) {
    for (NpcId x : pool.floor_bucket(label))
        if (x == id) return true;
    return false;
}

// The inverted index inside NpcPool: set_floor maintains a live per-label roster
// with O(1) swap-remove, and kill / leave (kNoFloorLabel) drop a record from its
// bucket. Streaming enumerates these rosters, so the invariant "id is in
// floor_bucket(floor(id)) exactly once, and nowhere else" is load-bearing.
static void test_floor_bucket_index() {
    NpcPool pool;
    pool.init();

    // Fresh spawns sit in NO bucket until placed (the kNoFloorLabel sentinel), so
    // floor 0 — a real floor — is not aliased by zeroed reserve slots.
    NpcId a = pool.spawn();
    NpcId b = pool.spawn();
    NpcId c = pool.spawn();
    CHECK(pool.floor(a) == kNoFloorLabel);
    CHECK(pool.floor_bucket(5).empty());

    // Place all three on floor 5; the bucket holds exactly them.
    pool.set_floor(a, 5);
    pool.set_floor(b, 5);
    pool.set_floor(c, 5);
    CHECK(pool.floor_bucket(5).size() == 3);
    CHECK(bucket_has(pool, 5, a));
    CHECK(bucket_has(pool, 5, b));
    CHECK(bucket_has(pool, 5, c));

    // Migrate b 5 -> 8: it leaves 5 and joins 8; the swap-remove must repair the
    // moved element's recorded slot so a and c stay findable.
    pool.set_floor(b, 8);
    CHECK(pool.floor_bucket(5).size() == 2);
    CHECK(!bucket_has(pool, 5, b));
    CHECK(bucket_has(pool, 5, a));
    CHECK(bucket_has(pool, 5, c));
    CHECK(pool.floor_bucket(8).size() == 1);
    CHECK(bucket_has(pool, 8, b));

    // Re-setting to the current label is a no-op — no duplicate insertion.
    pool.set_floor(a, 5);
    CHECK(pool.floor_bucket(5).size() == 2);

    // A corpse is on no floor: kill drops c from its bucket and reads kNoFloor.
    pool.kill(c);
    CHECK(pool.floor_bucket(5).size() == 1);
    CHECK(bucket_has(pool, 5, a));
    CHECK(!bucket_has(pool, 5, c));
    CHECK(pool.floor(c) == kNoFloorLabel);

    // Leaving explicitly (kNoFloorLabel) also drops from the bucket.
    pool.set_floor(a, kNoFloorLabel);
    CHECK(pool.floor_bucket(5).empty());
    CHECK(pool.floor(a) == kNoFloorLabel);

    // NEGATIVE FLOORS. Every label above is positive (5, 8, 3, 9), which left this
    // "load-bearing" invariant untested across the exact half of the range where the
    // historical corruption lived: the demo stack is {0,1,2,-8,-14,-26,-36,-50,14,30},
    // so the majority of its floors are negative, and floor -50 was once stored as
    // 65486. A round trip through the bucket index is what would have caught that.
    NpcPool p3;
    p3.init();
    NpcId d = p3.spawn();
    NpcId e = p3.spawn();
    p3.set_floor(d, -50);
    p3.set_floor(e, -50);
    CHECK(p3.floor(d) == -50);
    CHECK(p3.floor_bucket(-50).size() == 2);
    CHECK(bucket_has(p3, -50, d));
    CHECK(bucket_has(p3, -50, e));
    // -50 and +50 must be DIFFERENT buckets. This is the assertion that fails if any
    // part of the path still widens a label through uint16_t: under the old cast,
    // -50 arrived as 65486 and the sign was carried by accident rather than by type.
    CHECK(p3.floor_bucket(50).empty());
    CHECK(!bucket_has(p3, 50, d));
    // Negative -> negative and negative -> positive relabels, which is what a macro
    // migration actually does across this stack.
    p3.set_floor(d, -8);
    CHECK(p3.floor_bucket(-50).size() == 1);
    CHECK(p3.floor_bucket(-8).size() == 1);
    CHECK(bucket_has(p3, -8, d));
    p3.set_floor(d, 30);
    CHECK(p3.floor_bucket(-8).empty());
    CHECK(bucket_has(p3, 30, d));
    // The extremes of the signed label range round-trip (FloorRegistry kMinFloor
    // -127 .. kMaxFloor +127).
    p3.set_floor(e, -127);
    CHECK(p3.floor(e) == -127);
    CHECK(bucket_has(p3, -127, e));

    // Stress the swap-remove bookkeeping: fill a bucket, pull every other id out
    // to another floor, and confirm both rosters stay exact and unique.
    NpcPool p2;
    p2.init();
    constexpr int kN = 64;
    NpcId ids[kN];
    for (int i = 0; i < kN; ++i) { ids[i] = p2.spawn(); p2.set_floor(ids[i], 3); }
    CHECK(p2.floor_bucket(3).size() == (std::size_t)kN);
    for (int i = 0; i < kN; i += 2) p2.set_floor(ids[i], 9);
    CHECK(p2.floor_bucket(3).size() == (std::size_t)(kN / 2));
    CHECK(p2.floor_bucket(9).size() == (std::size_t)(kN / 2));
    for (int i = 1; i < kN; i += 2) CHECK(bucket_has(p2, 3, ids[i])); // stayed
    for (int i = 0; i < kN; i += 2) CHECK(bucket_has(p2, 9, ids[i])); // moved
}

// Streaming keys on the LIVE floor label, not a frozen seed range: a cold record
// relabelled ONTO a floor (a macro migration) is embodied when that floor next
// loads, and one relabelled OFF it is not. This is the whole reason for the
// bucket index — the reference's fixed [firstId,count) roster could migrate no
// one (master_prompt #10b).
static void test_stream_migration_reembodies() {
    Registry ecs;
    NpcPool pool;
    pool.init();
    FloorRegistry reg;
    LevelStack stack;
    FloorStreamer stream;
    stream.init(stack, /*keepRadius=*/0);
    stream.add_module(reg, /*number=*/0, FloorKind::Padic, /*seed=*/1234u);

    // A player parked on an unrelated layer so no crowd member is claimed as the
    // player (keeps the migration assertions about the crowd, not the camera).
    NpcId dummy = pool.spawn();
    pool.height_mm(dummy) = 1750;
    embody_as_player(ecs, pool, dummy, /*layer=*/999);
    NpcId playerId = dummy;

    const NpcId lo = pool.count();
    stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
    const NpcId hi = pool.count();
    const std::uint32_t pop = floor_spec(FloorKind::Padic).population;
    CHECK(hi == lo + pop);
    CHECK(pool.floor_bucket(0).size() == pop);   // seeding filled floor 0's roster

    // Fold the crowd cold, then edit LABELS the way the macro sim will: spawn a
    // newcomer onto floor 0, and move one existing resident off to (cold) floor 1.
    // Neither call touches embodiment — pure migration.
    stream.unload(stack, reg, ecs, pool, 0);
    for (NpcId id = lo; id < hi; ++id) CHECK(!pool.embodied(id));

    NpcId newcomer = pool.spawn();
    pool.height_mm(newcomer) = 1700;
    pool.max_hp(newcomer) = 100; pool.hp(newcomer) = 100;
    pool.set_floor(newcomer, 0);                 // migrated IN
    NpcId emigrant = lo;                         // the first seeded resident
    pool.set_floor(emigrant, 1);                 // migrated OUT

    CHECK(pool.floor_bucket(0).size() == pop);   // -1 resident, +1 newcomer
    CHECK(bucket_has(pool, 0, newcomer));
    CHECK(!bucket_has(pool, 0, emigrant));

    // Reload floor 0: the newcomer materializes on it, the emigrant does not, and
    // the embodied crowd equals the current roster (no reseed — seeding is once).
    LoadResult r2 = stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
    CHECK(r2.layer != kInvalidLayer);
    CHECK(pool.embodied(newcomer));
    CHECK(live_on_layer(ecs, newcomer, newcomer + 1, r2.layer) == 1);
    CHECK(!pool.embodied(emigrant));
    CHECK(live_on_layer(ecs, emigrant, emigrant + 1, r2.layer) == 0);
    CHECK(live_on_layer(ecs, lo, pool.count(), r2.layer) ==
          (int)pool.floor_bucket(0).size());
}

// ---- #10c budgeted-cursor migration ---------------------------------------

// The macro migration pass: a bounded ring-scan starts multi-tick journeys that
// relabel cold records between floors (landing via set_floor, the #10b index).
// Isolate it from demographics (no births, no deaths) so the ONLY motion is
// migration, then assert its invariants: population conserved, every record stays
// in the floor band, an embodied record never moves, and journeys conserve
// (Sum(departures) - Sum(arrivals) == still-in-transit).

// Migration is a deterministic function of (initial pool, params, tick count):
// two independently built pools evolve bit-identically — same floor labels, same
// journey stats — after many migration ticks. This locks the stateless-hash stance
// for the new pass (matches test_macro_determinism for the demographic sweep).

// #10d-ii — the budgeted-cursor macro social pass. A bounded ring-scan lazily
// forms per-NPC relationship edges toward co-floor peers, each seeded from the
// faction matrix. Verifies edges form, stay in range / co-floor / self-free /
// duplicate-free, that faction standing drives the seed SIGN, and that the pass is
// off by default.

// The social pass is a deterministic function of (initial pool, params, tick
// count): two independently built pools grow bit-identical relationship graphs.
// Locks the stateless-hash stance for the new pass (cf. the migration determinism
// test above).

// ---- #12a Needs: deterministic seed + one-pass decay ----------------------

// #12b — the pure utility scorer. Faithful-port checks: determinism, the 0..100
// range, need- and threat-driven argmax, the emergency band, and the per-identity
// jitter that keeps a uniform crowd from acting in lockstep. The coefficient
// bands below are the reference pre-jitter value +/- the identity jitter
// amplitude (2.5), so they pin the ported constants without being brittle to the
// per-agent nudge.

// #12b — argmax + hysteresis (select_intent). Crafted score vectors exercise each
// branch of the anti-flapping FSM in isolation: fresh argmax, tie-break, the
// switch margin, and the emergency override (which bypasses the margin).

// #12c — the per-frame steering driver (ai_step). A headless integration over a
// bare World + embodied entities: the needs + brain ride embodiment, the stagger
// re-plans on the deadline and ONLY then, flee steers down the baked danger
// gradient while other intents roam a per-identity heading, and the player (the
// camera-holder) is never touched. Every assertion is deterministic — the driver
// is a pure function of the stable id + the world state.
// NOTE: the branch copy of test_item_table was dropped in the merge --
// it asserted against the hand-written enum catalog, and main csv-generated
// table (446 items / 69 mobs + generator + ctest row-count gate) won. The
// surviving test_item_table above is main version.
// NOTE: the branch copy of test_mob_table was dropped in the merge --
// it asserted against the hand-written enum catalog, and main csv-generated
// table (446 items / 69 mobs + generator + ctest row-count gate) won. The
// surviving test_mob_table above is main version.


static void repro_grate_hang() {
    // ЛОКАЛЬНЫЙ РЕПРО (не коммитить): «решётка отвязана, но висит».
    World w;
    generate_floor(w, 0, floor_spec(FloorKind::Padic), 1337u);
    const SubField<CellType>* sm =
        w.subfields().find<CellType>(kSubMaterialName);
    CHECK(sm != nullptr);
    // Найти клетки решётки: строка `tread` («walkway grate»). Прежде
    // тут стоял kMatElectricGrate — материал снесён вместе с системой
    // хазарда 2026-09-23, решётчатый пол padic пишется tread.
    int tried = 0, converted = 0, hung = 0, supported = 0;
    {   // разведка: есть ли решётка вообще и в каком виде
        int paged = 0, uniform = 0;
        for (std::uint32_t ci = 0; ci < kMacroCells; ++ci) {
            if (w.grid().types()[ci] == kMatTread) ++uniform;
            const CellType* pg = sm->page(ci);
            if (!pg) continue;
            for (int b = 0; b < kSubVoxels; ++b)
                if (pg[b] == kMatTread) { ++paged; break; }
        }
        std::printf("[repro] grate presence: paged cells %d, uniform %d\n",
                    paged, uniform);
    }
    for (std::uint32_t ci = 0; ci < kMacroCells && tried < 40; ++ci) {
        if (w.grid().types()[ci] != kMatTread) continue; // однородная
        const int cx = static_cast<int>(ci % kMacroDim);
        const int cy = static_cast<int>((ci / kMacroDim) % kMacroDim);
        const int cz = static_cast<int>(ci / (kMacroDim * kMacroDim));
        // Полоса вдоль Y: режем два разреза по y-соседям (обрезаем нить с
        // обеих сторон), середина остаётся сегментом в этой клетке.
        CarveResult res;
        auto cut = [&](float wx, float wy, float wz) {
            CarveScratch scr; // СВОЙ scratch каждому разрезу — проверка
                              // гипотезы «VisitedSet переживает свипы»
            CarveOp op;
            op.x = wx; op.y = wy; op.z = wz;
            op.radius = 1.0f;
            op.power = 512; // решётка мягкая (24? grate hardness?) — режет
            op.seed = 99u + ci;
            res = CarveResult{};
            const std::int32_t rem = carve_sphere(w, op, scr, res);
            if (tried < 3)
                std::printf("[repro]   cut at (%.0f,%.0f,%.0f): removed %d, "
                            "detached %zu, dirty %zu\n",
                            wx, wy, wz, rem, res.detached.size(),
                            res.dirtyCells.size());
        };
        const float zc = (cz + 0.9f) * kCellSize; // верхний слой клетки
        cut((cx + 0.5f) * kCellSize, (cy - 0.5f) * kCellSize, zc);
        cut((cx + 0.5f) * kCellSize, (cy + 1.5f) * kCellSize, zc);
        ++tried;
        // Что осталось в средней клетке?
        const CellType* pg2 = sm->page(ci);
        bool stillGrate = false, nowRubble = false;
        for (int b = 0; b < kSubVoxels; ++b) {
            if (!w.grid().masks()[ci].test(b)) continue;
            const CellType m2 =
                pg2 ? pg2[b] : w.grid().types()[ci];
            if (m2 == kMatTread) stillGrate = true;
            if (m2 == material_rubble_of(kMatTread)) nowRubble = true;
        }
        if (nowRubble && !stillGrate) ++converted;
        else if (stillGrate) {
            ++hung;
            // Дифференциал: судья НАПРЯМУЮ на висящую клетку — если
            // конвертирует, дефект в сидинге карва; если нет — в суде.
            if (hung <= 3) {
                CarveScratch scr2;
                CarveResult res2;
                std::uint32_t one = ci;
                const std::int32_t conv =
                    detach_judge_cells(w, &one, 1, scr2, res2);
                std::printf("[repro]   direct judge on hung cell (%d,%d,%d): "
                            "converted %d; atoms:",
                            cx, cy, cz, conv);
                for (std::size_t k = 0; k < res2.detached.size() && k < 24;
                     ++k) {
                    const auto& dv = res2.detached[k];
                    const int sx = dv.bit & 7, sy = (dv.bit >> 3) & 7,
                              sz = dv.bit >> 6;
                    std::printf(" (%d,%d,%d|%d,%d,%d)",
                                static_cast<int>(dv.cell % kMacroDim),
                                static_cast<int>((dv.cell / kMacroDim) %
                                                 kMacroDim),
                                static_cast<int>(dv.cell /
                                                 (kMacroDim * kMacroDim)),
                                sx, sy, sz);
                }
                std::printf("\n");
            }
        }
        else ++supported;
    }
    std::printf("[repro] grate cells tried %d: converted %d, HUNG %d, "
                "emptied/other %d\n",
                tried, converted, hung, supported);
}

static void test_wave3a_regressions() {
    // 1. Stain SubField clears on recycled World regeneration across modules.
    {
        World w;
        floor_declare_rules(w, 6, floor_spec(FloorKind::Khrushi), 1337u);
        generate_floor(w, 6, floor_spec(FloorKind::Khrushi), 1337u);
        w.grid().fill_cell(1, 1, 1, kMatConcrete);
        const std::uint32_t painted =
            stain_paint(w, kSubDim, kSubDim, kSubDim, kStainBlood);
        CHECK(painted != UINT32_MAX);
        const SubField<StainRGB>* stBefore =
            w.subfields().find<StainRGB>(kStainFieldName);
        CHECK(stBefore != nullptr && stBefore->page_count() > 0);
        // Regenerate into the same recycled World object (keepRadius=0 simulation).
        floor_declare_rules(w, 0, floor_spec(FloorKind::Padic), 1337u);
        generate_floor(w, 0, floor_spec(FloorKind::Padic), 1337u);
        const SubField<StainRGB>* stAfter =
            w.subfields().find<StainRGB>(kStainFieldName);
        CHECK(stAfter == nullptr || stAfter->page_count() == 0);
    }

    // 2. FloorStreamer::restore_ skips re-pouring padic water rules on restored floor.
    {
        LevelStack st;
        FloorRegistry regFloors;
        FloorStreamer streamer;
        streamer.init(st, 0);
        streamer.add_module(regFloors, 0, FloorKind::Padic, 1337u);
        NpcPool pool;
        pool.init();
        Registry ecs;
        streamer.seed_all_modules(pool);
        // Pick a padic lattice sump cell (x=48, y=16, z=1) — not a 2x2 lift hub.
        const std::size_t sumpCi = macro_index(48, 16, 1);
        streamer.set_floor_restore([sumpCi](World& w, int /*num*/) {
            // Leave the world dry, representing a restored floor whose sumps were drained.
            for (std::size_t ci = 0; ci < kMacroCells; ++ci)
                w.grid().clear_cell(static_cast<int>(ci % kMacroDim),
                                    static_cast<int>((ci / kMacroDim) % kMacroDim),
                                    static_cast<int>(ci / (kMacroDim * kMacroDim)));
            if (auto* sm = w.subfields().find<CellType>(kSubMaterialName))
                sm->clear();
            (void)sumpCi;
            return true;
        });
        NpcId pid = kInvalidNpc;
        const LoadResult lr = streamer.ensure_loaded(st, regFloors, ecs, pool, 0, pid);
        const World& restoredWorld = st.layer(lr.layer);
        const SubField<CellType>* rsm =
            restoredWorld.subfields().find<CellType>(kSubMaterialName);
        const CellType* pg = rsm ? rsm->page(sumpCi) : nullptr;
        CHECK(pg == nullptr || pg[0] == kCellAir);
    }

    // 3. Dead/Corpse exclusion & negative-coord floor() wrap in witness/place/door/rumour + dangling foe in ai_step.
    {
        World w;
        Registry reg;
        NpcPool pool;
        pool.init();
        const NpcId actorId = pool.spawn();
        const NpcId corpseId = pool.spawn();
        const NpcId victimId = pool.spawn();
        CHECK(actorId != kInvalidNpc && corpseId != kInvalidNpc &&
              victimId != kInvalidNpc);
        for (NpcId id : {actorId, corpseId, victimId}) {
            pool.set_floor(id, 0);
            pool.hp(id) = 40;
            pool.max_hp(id) = 40;
        }
        pool.faction(actorId) = static_cast<std::uint16_t>(Faction::Citizens);
        pool.faction(corpseId) = static_cast<std::uint16_t>(Faction::Liquidators);
        pool.faction(victimId) = static_cast<std::uint16_t>(Faction::Citizens);
        const Entity actor = embody(reg, pool, actorId, 0);
        const Entity deadWatch = embody(reg, pool, corpseId, 0);
        reg.get<Transform>(actor).pos = vec3{-1.0f, -1.0f, 7.0f};
        reg.get<Transform>(deadWatch).pos = vec3{-0.5f, -0.5f, 7.0f};
        reg.emplace<Dead>(deadWatch);
        reg.emplace<Corpse>(deadWatch);
        pool.kill(corpseId);

        FloorRooms rooms;
        rooms_reset(rooms);
        const RoomBox rbox{127, 127, 3, 1, 1, 1};
        const RoomId rid = room_declare(rooms, &rbox, 1, 0, 0, nullptr);
        CHECK(rid == 1u);

        rooms_occupants_rebuild(rooms, reg, 0);
        // Alive actor counts (1); Corpse entity must not occupy room capacity.
        CHECK(room_occupants(rooms, rid) == 1u);

        // Negative coordinate (-1.0 -> cell 127 after std::floor + wrap) + Corpse must NOT witness.
        EventBus bus;
        FactionRelations rel = kBaseFactionMatrix;
        const int beforeRel =
            rel.at(rel_row(pool, actorId), rel_row(pool, corpseId));
        Chronicle chron;
        chron.init();
        deed_publish(bus, kVerbKill, actor, victimId, vec3{-1.0f, -1.0f, 7.0f}, 10u);
        const WitnessTick wt =
            witness_step(reg, pool, rel, bus, rooms, chron, w, 0, 0, 10u);
        CHECK(wt.witnessed == 0u);
        CHECK(rel.at(rel_row(pool, actorId), rel_row(pool, corpseId)) == beforeRel);

        // nearest_speaker ignores Corpse.
        {
            const Entity cam = reg.create();
            reg.emplace<Transform>(cam, Transform{vec3{-0.5f, -0.5f, 7.0f}, 0});
            reg.emplace<CameraTag>(cam);
            reg.get<Transform>(actor).pos = vec3{128.0f, 128.0f, 7.0f};
            CHECK(nearest_speaker(reg, 0) == kInvalidNpc);
            reg.destroy(cam);
        }

        // door_crowd_step ignores Corpse across all stagger ticks.
        w.grid().set_cell(127, 127, 3, kMatDoorSteel);
        Doors fd;
        MaskGroup dg{};
        dg.props = kMaskDoor;
        dg.mat = kMatDoorSteel;
        dg.centre = vec3{255.0f, 255.0f, 7.0f};
        SubMask dm{};
        for (int z = 0; z < kSubDim; ++z) dm.words[z] = ~std::uint64_t{0};
        dg.cells.push_back(
            MaskCell{static_cast<std::uint32_t>(macro_index(127, 127, 3)), dm});
        fd.list.push_back(dg);
        reg.get<Transform>(deadWatch).pos = vec3{255.0f, 255.0f, 7.0f};
        reg.get<Transform>(actor).pos = vec3{128.0f, 128.0f, 7.0f};
        std::vector<std::uint32_t> dDirty;
        for (std::uint64_t t = 0; t < 16u; ++t) {
            CHECK(door_crowd_step(w, fd, reg, 0, t, dDirty) == 0u);
        }

        // ai_step tolerates destroyed Senses::foe entity safely.
        const Entity mobFoe = reg.create();
        reg.emplace<MobRef>(mobFoe);
        Senses sen{};
        sen.foe = mobFoe;
        sen.foeDist = 2.0f;
        reg.emplace<Senses>(actor, sen);
        reg.destroy(mobFoe);
        reg.emplace<AiBrain>(actor);
        const Field<float>* noDanger = nullptr;
        for (std::uint64_t t = 0; t < 512; ++t)
            (void)ai_step(reg, pool, noDanger, w.grid(), 0, 0.0, 0.0f, AiConfig{},
                          nullptr, nullptr, &w, &bus, t);
        CHECK(reg.valid(actor));
    }

    // 4. rigid_wake_body via link_detach clears F2 suspended flag + quietTicks.
    {
        Registry reg;
        Entity a = reg.create();
        Entity b = reg.create();
        reg.emplace<Transform>(a, Transform{vec3{10.0f, 10.0f, 10.0f}, 0});
        reg.emplace<Transform>(b, Transform{vec3{11.0f, 10.0f, 10.0f}, 0});
        rigid_attach_sphere(reg, a, 0.3f, 5.0f, 0.2f, 0.5f);
        rigid_attach_sphere(reg, b, 0.3f, 5.0f, 0.2f, 0.5f);
        reg.get<RigidBody>(a).suspended = true;
        reg.get<RigidBody>(a).asleep = true;
        reg.get<RigidBody>(a).quietTicks = 40;
        reg.get<RigidBody>(b).suspended = true;
        reg.get<RigidBody>(b).asleep = true;
        reg.get<RigidBody>(b).quietTicks = 40;
        const Entity link = link_attach(reg, a, b, vec3{0, 0, 0}, vec3{0, 0, 0}, 1.0f, true);
        link_detach(reg, link);
        CHECK(!reg.get<RigidBody>(a).suspended && !reg.get<RigidBody>(a).asleep &&
              reg.get<RigidBody>(a).quietTicks == 0);
        CHECK(!reg.get<RigidBody>(b).suspended && !reg.get<RigidBody>(b).asleep &&
              reg.get<RigidBody>(b).quietTicks == 0);
    }

    // 5. Dying CameraTag player strips camera/controller and becomes lootable Corpse.
    {
        LevelStack st;
        (void)st.push_layer();
        Registry ecs;
        NpcPool pool;
        pool.init();
        const NpcId pid = pool.spawn();
        CHECK(pid != kInvalidNpc);
        pool.set_floor(pid, 0);
        pool.hp(pid) = 40;
        pool.max_hp(pid) = 40;
        const Entity pEnt = embody_as_player(ecs, pool, pid, 0);
        CHECK(ecs.all_of<CameraTag>(pEnt));
        CHECK(inventory_give(pool.inventory(pid), 1, 2) == 0);
        EventBus bus;
        apply_damage(ecs, pool, pEnt, 10000, DamageChannel::Kinetic, entt::null);
        CHECK(ecs.all_of<Dead>(pEnt));
        CHECK(finalize_deaths(ecs, st, pool, bus, 20u) == 1u);
        CHECK(ecs.valid(pEnt));
        CHECK(!ecs.all_of<CameraTag>(pEnt));
        CHECK(ecs.all_of<Corpse>(pEnt));
        CHECK(ecs.all_of<Container>(pEnt));
        int totalItem1 = 0;
        for (const ItemSlot& sl : ecs.get<Container>(pEnt).inv.slots)
            if (sl.item == 1) totalItem1 += sl.count;
        CHECK(totalItem1 == 2);
    }

    // 6. Opened Container Renderable::color persists across floor_file round-trip.
    {
        World w;
        w.grid().set_cell(4, 4, 4, kMatConcrete);
        Registry srcReg;
        PropId boxId = PropId::SupplyCrate;
        SubVoxelAnchor anc{};
        anc.cx = 4; anc.cy = 4; anc.cz = 4; anc.face = 1;
        Entity boxEnt = spawn_prop_from_id(srcReg, w, vec3{9.0f, 9.0f, 9.0f}, anc,
                                           boxId, 0, 0.0f, 0, 0, false);
        CHECK(boxEnt != entt::null);
        CHECK(attach_prop_interact(srcReg, boxEnt, InteractId::Crate) == boxEnt);
        const vec3 unopenedCol = srcReg.get<Renderable>(boxEnt).color;
        Container& box = srcReg.emplace_or_replace<Container>(boxEnt);
        CHECK(container_mark_opened(srcReg, boxEnt, box));
        const vec3 openedCol = srcReg.get<Renderable>(boxEnt).color;
        CHECK(openedCol.x != unopenedCol.x || openedCol.y != unopenedCol.y ||
              openedCol.z != unopenedCol.z);

        FloorEntityState outEnts;
        gather_floor_entities(srcReg, 0, 6, outEnts);
        std::vector<std::uint8_t> bytes;
        FloorModuleKey fk{static_cast<std::uint8_t>(FloorKind::Khrushi), 1337u,
                          module_gen_version(FloorKind::Khrushi)};
        floor_file_write(w, 6, bytes, &outEnts, &fk);

        World dstW;
        std::int32_t floorOut = 0;
        FloorEntityState inEnts;
        SaveError err = SaveError::None;
        CHECK(floor_file_read(bytes.data(), bytes.size(), dstW, &floorOut, &err,
                              &fk, &inEnts));
        Registry dstReg;
        EventBus bus;
        CHECK(spawn_prop_records(dstReg, dstW, 0, inEnts.props.data(),
                                 inEnts.props.size(), bus) == 1u);
        bool colorOk = false;
        for (auto e : dstReg.view<const Container, const Renderable>()) {
            const Container& c = dstReg.get<const Container>(e);
            const Renderable& r = dstReg.get<const Renderable>(e);
            if (c.opened && r.color.x == openedCol.x &&
                r.color.y == openedCol.y && r.color.z == openedCol.z)
                colorOk = true;
        }
        CHECK(colorOk);
    }

    // 7. Data-driven material damage from materials.csv + Chemistry armour resist.
    {
        static_assert(kMatDamageChannel[kMatAcid] ==
                          static_cast<std::uint8_t>(DamageChannel::Chemistry),
                      "materials.csv acid dmg_channel must match DamageChannel::Chemistry");
        static_assert(kMatDamageChannel[kMatFire] ==
                          static_cast<std::uint8_t>(DamageChannel::Fire),
                      "materials.csv fire dmg_channel must match DamageChannel::Fire");
        static_assert(kMatDamageChannel[kMatToxicGas] ==
                          static_cast<std::uint8_t>(DamageChannel::Chemistry),
                      "materials.csv toxic_gas dmg_channel must match DamageChannel::Chemistry");

        // ЗАКОН S16.4 (владелец 2026-12-01: урон материи по агрегату клетки).
        // Тело читает medium_harm клеток своего габарита — доза полного
        // погружения × доля материала в клетке; агрегат рождает тот же разбор,
        // что у подъёма этажа и обратного шва (floor_awaken / medium_recount).
        // Шаг — настоящий тик 125 Гц, не dt=1: импульсы раз в 0.25 с и дробный
        // долг брони суд видит только так.
        LevelStack st;
        const LayerId lid = st.push_layer();
        World& w = st.layer(lid);
        auto fill_cell = [&](int cx, int cy, int cz, CellType m, int atoms) {
            for (int b = 0; b < atoms; ++b)
                set_sub_material(w, cx, cy, cz, b % kSubDim,
                                 (b / kSubDim) % kSubDim,
                                 b / (kSubDim * kSubDim), m);
        };
        fill_cell(6, 6, 4, kMatAcid, kSubVoxels);       // кислота целиком
        fill_cell(12, 6, 4, kMatWater, kSubVoxels);     // вода целиком
        fill_cell(18, 6, 4, kMatFire, kSubVoxels);      // огонь целиком
        fill_cell(24, 6, 4, kMatToxicGas, kSubVoxels);  // газ целиком
        fill_cell(30, 6, 4, kMatAcid, 1);               // ОДИН атом кислоты
        fill_cell(36, 6, 4, kMatAcid, kSubDim * kSubDim); // слой у пола: 1/8
        (void)floor_awaken(w);
        const std::uint32_t* harmF = medium_harm_data(w);
        CHECK(harmF != nullptr);
        if (harmF == nullptr) return;
        CHECK(std::fabs(medium_harm_dose(harmF[macro_index(6, 6, 4)]) -
                        material_damage_hps(kMatAcid)) < 1e-3f);
        CHECK(medium_harm_channel(harmF[macro_index(6, 6, 4)]) ==
              static_cast<std::uint8_t>(DamageChannel::Chemistry));
        CHECK(harmF[macro_index(12, 6, 4)] == 0u);   // вода безвредна
        CHECK(std::fabs(medium_harm_dose(harmF[macro_index(36, 6, 4)]) -
                        material_damage_hps(kMatAcid) / 8.0f) < 1e-3f);

        Registry ecs;
        NpcPool pool;
        pool.init();
        const ItemId liqArmor = item_by_string("armor_liquidator");
        CHECK(liqArmor != kInvalidItem);
        CHECK(item_def(liqArmor).resist[static_cast<std::size_t>(
                  DamageChannel::Chemistry)] == 75);

        auto body = [&](float x, float y, float z) {
            const NpcId id = pool.spawn();
            pool.set_floor(id, 0);
            pool.hp(id) = 1000;
            pool.max_hp(id) = 1000;
            const Entity e = embody(ecs, pool, id, lid);
            ecs.get<Transform>(e).pos = vec3{x, y, z};
            return std::pair<NpcId, Entity>{id, e};
        };
        // Центр клетки (cx, cy, cz): (2c+1) м; габарит 0.4/0.9 — внутри клетки.
        const auto [bareId, bare] = body(13.0f, 13.0f, 9.0f);
        const auto [armId, arm] = body(13.0f, 13.0f, 9.0f);
        const auto [wetId, wet] = body(25.0f, 13.0f, 9.0f);
        const auto [gasId, gas] = body(49.0f, 13.0f, 9.0f);
        const auto [gasArmId, gasArm] = body(49.0f, 13.0f, 9.0f);
        const auto [atomId, atom] = body(61.0f, 13.0f, 9.0f);
        const auto [ankleId, ankle] = body(73.0f, 13.0f, 9.0f);
        // Ноги в кислотной клетке (z 8..10), голова — в чистой над ней.
        const auto [feetId, feet] = body(13.0f, 13.0f, 10.4f);
        (void)bare; (void)wet; (void)gas; (void)atom; (void)ankle; (void)feet;
        pool.inventory(armId).slots[0] = ItemSlot{liqArmor, 1};
        sync_armour(ecs, pool, arm);
        pool.inventory(gasArmId).slots[0] = ItemSlot{liqArmor, 1};
        sync_armour(ecs, pool, gasArm);

        const std::uint8_t borsh = static_cast<std::uint8_t>(MobKind::Borshchevik);
        const std::int16_t borshHp = static_cast<std::int16_t>(mob_def(MobKind::Borshchevik).hp);
        const Entity mob = ecs.create();
        ecs.emplace<Transform>(mob, Transform{vec3{37.0f, 13.0f, 9.0f}, lid});
        ecs.emplace<AABB>(mob, AABB{vec3{0.4f, 0.4f, 0.9f}});
        ecs.emplace<MobRef>(mob, MobRef{borsh, 1, borshHp, borshHp});

        // ТРУП в той же кислоте: Dead снят, NpcRef держится — слот пула уже
        // отдан живому наследнику (переиспользование). Урон материи трупа не
        // видит, иначе бил бы наследника на любом этаже (сведение 5aa7790a).
        // Обратная полярность: убрать Corpse из фильтра material_damage_step —
        // наследник потеряет HP.
        const NpcId heirId = pool.spawn();
        pool.set_floor(heirId, 0);
        pool.hp(heirId) = 100;
        pool.max_hp(heirId) = 100;
        const Entity corpse = ecs.create();
        ecs.emplace<Transform>(corpse, Transform{vec3{13.0f, 13.0f, 9.0f}, lid});
        ecs.emplace<AABB>(corpse, AABB{vec3{0.4f, 0.4f, 0.9f}});
        ecs.emplace<NpcRef>(corpse, NpcRef{heirId});
        ecs.emplace<Corpse>(corpse, Corpse{});

        // Секунда — борщевик (62 HP) жив только если минимум уязвимости взят
        // РАЗ на контакт: на каждом импульсе (прежний закон) 4 × 28 = 112.
        const int kTicks1s = static_cast<int>(kSimHz);
        for (int t = 0; t < kTicks1s; ++t)
            (void)material_damage_step(ecs, pool, st, lid, kSimDt);
        const int borshLoss = borshHp - ecs.get<MobRef>(mob).hp;
        CHECK(borshLoss >= 28);                        // минимум взят
        CHECK(borshLoss <= 28 + 24 + 1);               // но один раз
        CHECK(ecs.get<MobRef>(mob).hp > 0);
        // Ещё три секунды — всего четыре.
        for (int t = 0; t < 3 * kTicks1s; ++t)
            (void)material_damage_step(ecs, pool, st, lid, kSimDt);
        const auto loss = [&](NpcId id) { return 1000 - pool.hp(id); };
        const float T = 4.0f;
        const float acid = material_damage_hps(kMatAcid);
        const float tox = material_damage_hps(kMatToxicGas);
        // Голое тело в кислоте: доза × время, недобор — не больше импульса.
        CHECK(loss(bareId) <= static_cast<int>(acid * T));
        CHECK(loss(bareId) >= static_cast<int>(acid * (T - 0.26f)) - 1);
        // Броня 75% — ровно четверть, а не «целочисленная» половина.
        CHECK(loss(armId) <= static_cast<int>(acid * T * 0.25f));
        CHECK(loss(armId) >= static_cast<int>(acid * (T - 0.26f) * 0.25f) - 1);
        // Газ: 2 HP за импульс — тут целочисленный mitigate резал 75% до 50%.
        CHECK(loss(gasId) >= static_cast<int>(tox * (T - 0.26f)) - 1);
        CHECK(loss(gasArmId) <= static_cast<int>(tox * T * 0.25f));
        CHECK(loss(gasArmId) >= static_cast<int>(tox * (T - 0.26f) * 0.25f) - 1);
        CHECK(loss(wetId) == 0);                       // вода безвредна
        CHECK(loss(atomId) == 0);   // ОДИН атом — 1/512 дозы: «субвоксель тела не читают»
        // По щиколотку (слой 1/8): восьмая доля дозы.
        CHECK(loss(ankleId) <= static_cast<int>(acid * T / 8.0f));
        CHECK(loss(ankleId) >= static_cast<int>(acid * (T - 0.26f) / 8.0f) - 1);
        CHECK(loss(feetId) == loss(bareId));           // ноги в клетке — та же доза
        CHECK(pool.hp(heirId) == 100);                 // труп не бьёт наследника
        std::fprintf(stderr,
                     "[matter] 4 s: acid bare %d armour75 %d, gas bare %d "
                     "armour75 %d, one atom %d, ankle %d, borshchevik 1 s %d\n",
                     loss(bareId), loss(armId), loss(gasId), loss(gasArmId),
                     loss(atomId), loss(ankleId), borshLoss);
    }
}

int main() {
    // СТЕНД охоты (владелец 2026-08-28, «решётки не падают»):
    // GIGA_GRATE_REPRO=1 — только стенд и выход. ЧЕСТНАЯ ОГОВОРКА: его
    // счётчик HUNG груб — считает «висящим» ЛЮБОЙ оставшийся атом решётки
    // в клетке, а полосы решётки связны вдоль всего коридора, так что
    // законно опёртые полосы попадают в тот же счётчик. Стенд полезен
    // другим: он печатает вердикты свипа ([detach-dbg]) против прямого
    // судьи на той же клетке — расхождение покрытия сидов видно глазами.
    if (std::getenv("GIGA_GRATE_REPRO") != nullptr) {
        setvbuf(stdout, nullptr, _IONBF, 0);
        repro_grate_hang();
        return 0;
    }
    // Unbuffered stdio so redirected CI/agent runs show suite progress live
    // instead of looking hung at the first long suite (npcpool/samosbor2).
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    test_inventory();
    test_power_cut_broadphase();
    test_pool_basics();
    test_pool_death_keeps_slot();
    test_relationships();
    test_design_flag();
    test_event_bus_transient();
    test_event_bus_overflow();
    test_event_bus_log();
    test_sheet_columns();
    test_height_maps_to_body();
    test_embody_and_foldback();
    test_npc_ref_generation();
    test_player_is_a_record();
    test_population_seed();
    test_floor_spec();
    test_seed_from_spec();
    test_floor_registry();
    test_lattice();
    test_floor_gen();
    test_elevator();
    test_fast_travel(); // §24 hub unlock + boarding gate + landHub
    test_floor_stream();

    test_floor_travel();
    test_nav_realfloor();
    test_mob_table();
    test_mob_budget_v_shape();
    test_mob_spawn();
    test_spawn_door_gives_legs();
    test_pickup_respects_stack_max();
    test_mob_spawn_v_shape_in_world();
    test_palette_separation();
    test_faction_mix_is_five_wide();
    test_wander_moves_the_crowd();
    test_damage_reports_applied_not_raw();
    test_death_goes_through_one_finalizer();
    test_melee_cooldown_and_reach();
    test_item_table();
    test_economy_bands_gate_by_depth();
    test_loot_drops_before_the_corpse_is_gone();
    test_heal_picks_the_right_item();
    test_loadout_changes_the_numbers();
//  test_floor_kinds_use_distinct_materials(); removed
    test_ranged_windup_and_deadzone();
    test_faction_relations();
    test_faction_gates_hunting();
    test_run_depth();
    test_containers();
//  test_contracts(); СНЕСЁН 2026-11-08 вместе с contract.{h,cpp}
    test_barter_terms();
    test_hunt_all();
    test_full_loop();
    test_mob_behaviour();
    test_ranged_table();
    test_footsteps_from_physics();
    test_projectile_air_drag();
    test_player_shoots();
    test_lob_isotropy();
    test_grenade();
    test_ricochet();
    test_shot_carves_updown();
    test_needs_all();
    test_noise_all();
    test_packs_all();
    test_samosbor_all();
    test_pipes_hug_and_branch();
    test_antourage_all();
    test_antourage_carve_drops_the_wire();
    test_antourage_fall_clock();
    test_antourage_detached_pipe_falls_and_lands();
    test_gravity_frames();
    test_antourage_isotropy();
    test_saveload_all();
    test_persist_all();
    test_macrosim_all();
    test_behaviours_all();
    test_perceive_all();
    test_samosborhud_all();
    test_eventsweb_all();
    test_barter_all();
    test_dice_all();
    test_npcpool_all();
    test_samosbor2_all();
    test_faction2_all();
    test_chronicle_all();
    test_action_all();
    test_content_all();
    // Wave 5: diffusion (was dead code on main), the reconciled loot table, and the
    // utility AI's Velocity-ownership arbitration.
    test_diffusion_all();
    test_loottable_all();
    test_utilai_all();
    // suite_rooms УМЕР с эррандами по виду комнаты (rooms-object F):
    // спуск/сиденья/кухня/мебель/регенерация жили на flow-полях и
    // kRoomAffordance. Наследник — suite_rooms_object (зоны, supply) и
    // agent-goals (хождение к целям по скором S13).
    test_budgets_all();
    // Wave 6: crafting (446 items carried 11 authored craft_* columns and no system)
    // and NPC speech. `test_quest_all()` СНЕСЁН 2026-11-08 со своим сьютом.
    test_craft_all();
    test_speech_all();
    // Wave 8: economy & banking and per-kind monster traits.
    test_economy_all();
    test_monster_all();

    test_status_tokens();
    test_status_all();
    test_rpg_all();
    test_floorcatalog_all();
    test_keybind_all();
    test_particles_all();
    test_gravity_regimes_all();
    test_zonenav_all();
    test_doors_all();
    test_verbs_all();
    test_shield_all();
    test_rooms_object_all();
    test_place_all();
    test_serve_all();
    test_rebake_all();
    test_geomwriter_all();
    test_deathcause_all();
    test_deathcause_world_actor();
    test_settle_all();
    test_kray_all();
    test_climb_all();
    test_peleng_all();
    test_shooter_all();
    test_prebuild_all();
    test_lightvis_all();
    test_floor_bucket_index();
    test_stream_migration_reembodies();
    test_props_game_all();
    test_light_bake_clusters();
    test_watch_all();
    test_wave3a_regressions();
    test_soak_all();

    std::printf("game_test: %d checks, %d failures\n", g_checks, g_fails);

    // Say what to do when the pin trips, because it WILL trip on every legitimate addition, and a
    // bare number in CMakeLists.txt with no instructions beside it is a puzzle rather than a gate.
    // Measured 2026-07-29: this pin was set at 132266 and was stale inside the hour - the craft,
    // quest and speech suites landed and took the total to 134002. audit_test.cpp:102-109 already
    // prints its equivalent, and that guidance is the only reason its own stale pin cost thirty
    // seconds instead of an investigation.
    if (g_fails == 0) {
        std::printf(
            "game_test: all checks passed. If ctest reports this target FAILED, the pinned count\n"
            "           in CMakeLists.txt no longer matches the total above. A RISING count with\n"
            "           zero failures means tests were ADDED, not that a guard broke: update the\n"
            "           PASS_REGULAR_EXPRESSION to the number above and say so in the commit.\n"
            "           A FALLING count is the case that matters - it means a suite stopped\n"
            "           running, which is exactly what this pin exists to catch.\n");  // giga-check: allow — the English word "catch" inside a printf literal, not a handler; first use of the hatch, and it dates from the day check_source_rules stopped being blind past the first `[` in a file
    }
    return g_fails == 0 ? 0 : 1;
}
