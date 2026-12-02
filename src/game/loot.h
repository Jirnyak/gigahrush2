// Loot — the greed loop, made real.
//
// The game is called *Спуск и Экстракция* — Descent & Extraction — and the whole
// tension is supposed to be "one more floor down is worth more and might kill you".
// That needs three things this file provides: monsters that leave something behind,
// something you have to walk into to take, and value that rises with depth.
//
// Depth is the interesting part and it is NOT a hard gate. `item_table.h` maps
// |floor| to an economy band, each band to a value cap, and then decays an item's
// spawn weight exponentially past that cap — so a shallow floor *can* cough up
// something absurd, just rarely. That rare payout is the loop.
//
// ТРОФЕЙ — ОДНА ВЫДАЧА ПО СТОИМОСТИ (владелец 2026-12-02: «лут — через систему
// стоимости, одну, максимально агностично»; CANON S34 п.7, core-closure.md Б18).
// Тело моба несёт то, что выдала ему та же `loot_roll` ([loot_roll.h]), что
// кладёт карман жителя: запрос = строка профиля `data/loot_profiles.csv`, которую
// строка моба называет колонкой `loot` ПО ИМЕНИ, бюджет — богатство тела тем же
// законом `record_wealth` от среднего профиля (доля денежной полосы этажа — «глубже
// богаче» выходит само), ствол тянет свои патроны из того же бюджета. Трофей =
// содержимое тела (timaert: «у павшего нет величин — его имущество берут»): лут
// ложится в контейнер трупа, на пол ничего не падает.
//
// СНЕСЕНО Л2 (2026-12-02), а не перенесено: рукописная таблица редкого дропа по
// видам (`loot_table.*`, 136 строк, номера предметов литералами), литералы по
// тиру (сколько бросков и с каким шансом), две копии броска (`drop_mob_loot`,
// `roll_mob_loot_slots`) и две копии «патроны к стволу». Вкус вида («с
// арматурщика — арматура») — строка профиля с весами категорий, не строка на моба.
// Замер до/после — core-closure.md §Б18.
#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/event_bus.h"
#include "game/item_table.h"
#include "game/inventory.h"
#include "game/loot_roll.h"   // LootOut — трофей моба той же выдачей
#include "game/npc_pool.h"
#include "world/level_stack.h"

namespace giga::game {

// A dropped item lying on the floor. Carries Transform + AABB + Renderable too, so
// it renders through the existing body pass with no new render code.
struct Pickup {
    ItemId item = kInvalidItem;
    // u16 like every other count ([inventory.h]): a dropped ruble stack is a
    // pickup too, and money outgrew the byte.
    std::uint16_t count = 1;
    // The instance's wear rides the floor with it ([inventory.h] condition):
    // a dropped ruined tool is still ruined when swept back up. 255 default
    // keeps every existing aggregate-init spawner minting fresh.
    std::uint8_t condition = 255;
};

// Досягаемость подбора — СТРОКА ТАБЛИЦЫ (interactables.csv `loot`), не
// литерал здесь: пикап несёт Interactable::Kind::Loot, и его reach судит
// та же таблица, что судит промпт (закон focus.h). Бывший kPickupReach
// 1.8f умер вместе с авто-пылесосом pickup_step (владелец 2026-11-07:
// «лут — тело с навесом интерактора, дающего предмет»).

// Положить трофей в КАЖДОГО моба слоя, помеченного Dead, но ещё не
// финализированного (окно между «hp дошёл до нуля» и «сущности нет», [combat.h]):
// контейнер на теле — канонический носитель (CORP1), `finalize_deaths` даёт трупу
// идентичность и физику. На пол ничего не падает. Звать между уроном и
// `finalize_deaths`. Возвращает число заполненных клеток (0 — обычный исход).
std::uint32_t loot_dead_mobs(Registry& reg, LayerId layer, int floorNumber,
                             std::uint32_t seed);

// Трофей ОДНОГО моба вида `mobKind` в контейнер `into` — чистая функция без
// сущностей (стенд, прибор `[лут]`). Профиль — `kMobTable[mobKind].lootProfile`.
LootOut mob_trophy(std::uint8_t mobKind, int floorNumber, std::uint32_t seed,
                   Inventory& into);


// ПОДБОР — ГЛАГОЛ ПРИЦЕЛА (владелец 2026-11-07: «лут — тело с навесом
// интерактора, дающего предмет; единая система»). E забирает РОВНО
// сфокусированный пикап в pool-row инвентарь `to` (canonical, folds back
// on floor exit — [npcs.md]); стыкует стеки через THE transfer primitive
// (inventory_give — кламп прежде записи, без тихого сброса остатка).
// Полный инвентарь — остаток ЛЕЖИТ меньшим пикапом, сущность жива и
// табличка не врёт. Авто-пылесос по близости (pickup_step каждый тик)
// умер — подбор решают руки, тем же решением, что сняло авто-лут трупов.
// Publishes ItemTransferred on success.
struct PickupTakeResult {
    std::int32_t gained = 0;    // рубли ценности подобранного (HUD)
    std::uint16_t placed = 0;   // сколько единиц легло в инвентарь
    bool destroyed = false;     // пикап забран целиком и уничтожен
};
PickupTakeResult pickup_take(Registry& reg, NpcPool& pool, EventBus& bus,
                             Entity pickup, NpcId to, std::uint64_t tick);

// Consume the best healing item in the camera holder's inventory, if any and if it
// would help. Returns the HP restored, 0 if nothing was used.
//
// "Best" means the smallest heal that still covers the missing HP, falling back to
// the largest available — so a bandage is not wasted on a scratch and a full medkit
// is not saved for a corpse.
std::int16_t use_best_heal(Registry& reg, NpcPool& pool, EventBus& bus,
                           LayerId layer, std::uint64_t tick);

// Consume one unit of `item` (must be UseEffect::Heal with useA > 0) from the
// camera holder's bag when injured. Returns HP restored, 0 if full or absent.
std::int16_t use_heal_item(Registry& reg, NpcPool& pool, EventBus& bus,
                           LayerId layer, ItemId item, std::uint64_t tick);

// ЕДИНСТВЕННЫЙ писатель сущности-пикапа: Transform/Velocity/AABB/гравитация/
// скин/Pickup/Mass/Interactable + живой хук supply — одним глаголом. Выдача
// (`loot_roll`) считает ЧТО и СКОЛЬКО, этот глагол — КАК вещь лежит; restore снимка (S20.6) пересоздаёт лут им же, поэтому
// восстановленный пикап неотличим от живого дропа по построению.
Entity spawn_pickup(Registry& reg, LayerId layer, const vec3& pos, ItemId id,
                    std::uint16_t count, std::uint8_t condition = 255);

// ПЕРЕПИСЬ ВЕЩЕЙ (items-as-props П0): сколько вещей лежит ТЕЛОМ на слое и
// сколько тел держат ЗАПИСЬ в руке. Без этих чисел цену «лежащее = твердотело»
// (П1) и «вещь в гнезде руки» (П2) не назвать. Печатает оболочка раз в окно
// (`[вещь]`), судит тест. Рука — валидированным чтением (`equipped_hand`):
// протухший индекс рукой не считается. Мёртвые не держат.
struct ThingCensus {
    std::uint32_t lying = 0;       // тел-вещей (Pickup) на слое
    std::uint32_t lyingItems = 0;  // предметов в них (Σ count)
    std::uint32_t bodies = 0;      // живых тел с записью (NpcRef) на слое
    std::uint32_t armed = 0;       // из них с непустой рукой (хотя бы одной)
    std::uint32_t hands = 0;       // непустых рук всего (0..2 на тело)
    std::uint32_t carried = 0;     // пропов в руках (CarriedBy) на слое
};
ThingCensus thing_census(const Registry& reg, NpcPool& pool, LayerId layer);

// Total rouble value of an inventory. For the HUD and the extraction score.
std::int32_t inventory_value(const Inventory& inv);

// Inspect and manually loot items from a nearby persistent corpse on interaction.
struct CorpseLootResult {
    bool foundCorpse = false;
    std::int32_t roublesGained = 0;
    std::uint32_t itemsTaken = 0;
};

CorpseLootResult loot_corpse_interact(Registry& reg, NpcPool& pool, EventBus& bus,
                                       LayerId layer, const vec3& playerPos,
                                       float maxReach, std::uint64_t tick);

} // namespace giga::game
