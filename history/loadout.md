# Loadout — руки, оружие, инструменты, броня (статус HEAD `799597b5`)

> **Статус: ПОСТРОЕНО.** Единая система экипировки в обе руки и на тело для
> игрока и NPC живёт в [src/game/equip.h](src/game/equip.h) /
> [.cpp](src/game/equip.cpp), [src/game/ranged_pick.h](src/game/ranged_pick.h),
> [src/game/weapon_table.h](src/game/weapon_table.h) и
> [src/game/combat.cpp](src/game/combat.cpp).

Единая система «что на теле и что в руках» для ВСЕХ предметов: оружие,
инструменты, фонари, метательное, броня. Прежний раздельный `Tool`-слот удалён;
запись [Equipped](src/game/equip.h) (4 байта POD) хранит:
`handL`, `armor`, `handR` (индексы 0..63 или `kEquipNone = 0xFF`), и `off`
(битовая маска выключателя рук: бит 0 — левая, бит 1 — правая).

## Реализованная модель

1. **Два универсальных слота рук: ЛКМ (`handL`) и ПКМ (`handR`).** В любую руку
   кладётся любой `hand_accepts` предмет (`EquipSlot::Weapon` или `EquipSlot::Tool`)
   через `equip_hand(inv, eq, slot, right)` (`equip_item` по умолчанию кладёт в
   `handL`). Валидированное чтение — `equipped_hand(inv, eq, right)`.
   `equip_forget_stale` / `equip_forget_step` обнуляют протухшие ячейки, чтобы
   подбор нового предмета в освободившийся слот сумки не автоэкипировал его.
2. **Одна система активации.** `HandTrigger` (`hand_trigger` / `hand_triggered`
   в [combat.h](src/game/combat.h)) передаёт нажатия обеих рук. Что делает
   рука, решает таблицами `hand_verb(ItemId)` (`HandVerb`: `Swing`, `Shoot`,
   `Throw`, `Switch`):
   - `Shoot` — `ranged_step` (`combat.cpp`, единый проход для ЛЮБОГО тела с
     `Decider != None`, заряжает патроны из сумки и стреляет по `Look::dir`);
   - `Throw` — `player_throw_step` (`combat.cpp`) бросает гранату/заряд
     (`ranged_is_thrown` + `ranged_is_explosive`) из нажатой руки или сумки
     (`equipped_throwable` из [ranged_pick.h](src/game/ranged_pick.h));
   - `Switch` — `hand_switch_step` (`combat.cpp`) щёлкает бит `off` для
     светящих предметов (`item_lights`), а `hand_lit` отвечает рендеру
     (`collect_scene_lights` в `src/app/main.cpp`), горит ли луч в руке.
3. **Универсальный износ.** Скорость износа задаётся единым резолвером
   `item_durability(id)` ([weapon_table.h](src/game/weapon_table.h): `durability`
   из `weapons_melee.csv` для ближнего боя или из `items.csv` для остального;
   `0` = вечный). Списание по вероятностному хэш-роллу — `wear_equipped`
   (`equip.cpp`), формулы влияния `condition` — `wear_damage_scale` (60%..100%)
   и `wear_resist_scale` (20%..100%, используется в `sync_armour`).
4. **Броня — на тело.** Слот `armor` остаётся отдельным; `equipped_armour` и
   `sync_armour` (`combat.cpp`) читают только записанное решение при наличии
   `Equipped`.
5. **NPC = игрок.** Оба живут на одном `Equipped`: за NPC решает `ai_equip_step`
   ([ai.cpp](src/game/ai.cpp) — ставит лучший ствол/ближнее в `handL`, броню в
   `armor`, гранату в `handR` через `equip_hand(..., true)`), за игрока —
   консоль `equip <slot|item> [rmb]` / `unequip <lmb|rmb|armor>` (легаси-алиасы
   `weapon`/`tool` сохранены в `console.cpp`) и инвентарное меню.
6. **Выбор стволов и защита скрапа.** Подбор лучшего ствола и метательного по
   сумке — `equipped_ranged` и `equipped_throwable` в
   [src/game/ranged_pick.h](src/game/ranged_pick.h); маска удерживаемых слотов
   для `craft_scrap_slot` — `held_slots_mask` (`combat.cpp`).
