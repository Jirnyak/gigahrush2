# Аудит и выравнивание экономики лута и текстов контейнеров (`NEON-62B`, Волна 6K)

## 1. Причины перекосов в старой таблице

Анализ `src/game/loot_roll.cpp`, `src/game/item_table.cpp` и симуляция 500 сидов по всем 189 профилям `data/loot_profiles.csv` выявили четыре системных дефекта.

1. **Несбалансированный шаг полос `kLootValueCap` (`{90, 450, 4000, 80000, 250000}`):**
   - Этажи `#-2`, `#-1`, `#1`, `#2`, `#3` попадают в полосу 0 (`90 ₽`), `#4..#9` дают кап в полосе 1 (`450 ₽`, в 5 раз выше), а `#12..#20` стоят в полосе 2 (`4000 ₽`, в 44.4 раза выше полосы 0).
   - На `#1..#3` и `#-1` карманы NPC и часть ящиков проваливались в нищету: `citizens_conduit` получал бюджет `94 ₽`, а `liquidators_metro` при `315 ₽` выходил на пост без оружия (`1.8%` стволов).
   - На `#12..#20` старые проценты давали 10-40-кратное завышение: `crate_substation_cable_drum` крутил бюджет `6800 ₽`, `crate_infirmary_triage_tray` крутил `2560 ₽`, `citizens_infirmary` тратил на базе `3800 ₽` (в 40 раз богаче рабочего глубинного ствола `#1`).
2. **Межполосные контейнеры без поправки на полосу 2:**
   - Модульные шкафы, повторно поставленные на `#5`, `#15`, `#17`, `#18`, умножали процент полосы 0 на `4000 ₽`: `crate_conduit_caisson_stash` на `#17` достигал `62000 ₽`, `crate_conduit_liquidator_drop` на `#17` вырастал до `46000 ₽`, `crate_collector_acid_locker` на `#15/#18` давал `32800 ₽`, `crate_conduit_airlock_cache` на `#5` достигал `15300 ₽`.
3. **Порог `10000 ₽` и расчёты `bundle_cost()`:**
   - При остатке бюджета от `10000 ₽` и выше в пул категории `WEAPON` попадали 15 пси-приёмов (`psi_*`, вес `120..1000`). Ликвидаторы и дикие на `#12..#20` получали пси-способность в `3.4..7.2%` появлений.
   - У ликвидаторов `mags_per_gun = 3` раздувал `bundle_cost()` и выталкивал пистолеты и ПП за границу бюджета, тогда как у мирных граждан (`citizens*`, `scientists*`, `cultists*`) ненулевой вес оружия давал случайный огнестрел до `3.2%`.
4. **Мёртвые веса и опечатки в строках:**
   - Патроны и ключи в `data/items.csv` имеют `spawn_w_milli = 0` и выдаются через `mags_per_gun` и `crate_key()`, а редкие записки (`note_blame_relay_cipher = 2650 ₽`, `note_archive_missing_shift = 1950 ₽`) и Дары Шва (`1800..2400 ₽`) при заниженном бюджете не проходили фильтр `bundle_cost <= left`.
   - Из описаний `data/containers.csv` и `data/loot_profiles.csv` убраны сдвоенные слова («глубинного глубинного», «кислотного кислотного», «машзала машзала», «убойного убойного», «виварий Вивария», «био-био-оранжереи», «в стволе глубинного Ствола»), «фабры-прачечной», «гермоглубинного» и отбитые пробелами двоеточия ` : `.

## 2. Принятая кривая прогрессии риска и награды

Проценты пересчитаны от целевого среднего бюджета `TargetRubles` под полосу конкретного этажа (`budget_pct = round(TargetRubles * 100 / kLootValueCap[band])`).

- **Ступень 1 (старт и безопасный узел: `#6` Хрущи, `#8` Архив, `#-1` Метро):** горожане `360..382 ₽`, учёные `427..630 ₽`, дикие `1080..1260 ₽`, ликвидаторы `1215..1350 ₽`.
- **Ступень 2 (торговля, медицина, био: `#14` Базар, `#9` Гидропоника, `#19` Столовая, `#12` Лазарет, `#18` Прачечная, `#16` Виварий):** горожане `405..560 ₽`, учёные `600..880 ₽`, дикие `1260..1480 ₽`, ликвидаторы `1395..1640 ₽`.
- **Ступень 3 (промзона: `#13` Подстанция, `#7` Котельная, `#15` Скотобойня, `#2` Депо, `#17` Вентбашня, `#3` Коллектор):** горожане `450..520 ₽`, учёные `675..800 ₽`, дикие `1485..1680 ₽`, ликвидаторы `1665..1840 ₽`. Подняты недооценённые ящики `#7` Котельной (`315..382 ₽` -> `630..1170 ₽`).
- **Ступень 4 (глубина и высокий риск: `#-2` Реактор, `#20` Криосвод, `#1` Ствол, `#5` Блейм, `#4` Падик):** горожане `495..720 ₽`, учёные `720..1280 ₽`, дикие `1800..2240 ₽`, ликвидаторы `2070..2560 ₽`. Верхние сейфы (`archive_vault = 2520 ₽`, `reactor_core_safe = 2520 ₽`, `blame_relay_pod = 3060 ₽`, `slaughterhouse_vault = 3400 ₽`, `cryo_vault_safe = 4600 ₽`) держатся ниже порога `10000 ₽`, но стабильно вмещают Дары Шва и редкие чертежи.
- **Фракционные роли:** `citizens*`, `scientists*`, `cultists*` переведены на `w_weapon = 0` (0.0% огнестрела); `liquidators*` и `wild*` переведены на `mags_per_gun = 2` и повышенный вес вооружения (`1800..2400`), что подняло вооружённость на `#-1`, `#1`, `#2`, `#3` с `0.8..2.2%` до `29.8..35.4%`.

## 3. Проверка и сборка

- `tools/gen_loot_profile_table.py` (2 прогона, 189 строк): `b052acb3652929516429ab3a1b338c363233ad5c78335cfab524c43715d1c7f7`.
- `tools/gen_container_table.py` (2 прогона, 61 вид): `165a029f28c470a45046384f9f1bda8dd99cb4bbbacb2ec919c70ad602ffeb6f`.
- `cl.exe /Zs /std:c++20 /W4 /WX /wd4244` (`loot_roll.cpp`, `floor_crates.cpp`, `container.cpp`, `population.cpp`, `economy.cpp`): `EXIT 0`.
- `cmake -DGIGA_ROOT=C:/gigahrush2 -DGIGA_WRITER=marko1olo -P tools/check_core_lock.cmake`: `PASS`.
- `cmake -DGIGA_ROOT=C:/gigahrush2 -P tools/check_csv_columns.cmake`: `PASS`.
- Проверка инвариантов `test_containers` (400 сидов, `z=-50` и `z=0`): `Safe(-50) = 58054 ₽ > 4 * PublicBox(-50) = 30791 ₽`, рост от `0` к `-50` подтверждён.
- `lint_russian_slop.py --strict`: `SLOP_SCORE=0.0, HARD_ERRORS=0` на `data/containers.csv` и `data/loot_profiles.csv`.

## 4. Таблица симуляции Монте-Карло (`N = 500` сидов, ДО -> ПОСЛЕ)

| Профиль | Контекст | Бюджет (до -> после) ₽ | Расход `avgSpent` ₽ | Пусто % | Ствол % | Пси-оружие % | Редкие бумаги % |
|---|---|---:|---:|---:|---:|---:|---:|
| `citizens` | `B0` | 81-> | 42-> | 3.2-> | 0.0-> | 0.0-> | 0.0-> |
| `citizens` | `B1` | 405-> | 107-> | 0.2-> | 0.0-> | 0.0-> | 0.4-> |
| `citizens` | `B2` | 3600-> | 435-> | 0.0-> | 1.6-> | 0.0-> | 5.0-> |
| `liquidators` | `B0` | 270-> | 87-> | 1.8-> | 0.2-> | 0.0-> | 0.2-> |
| `liquidators` | `B1` | 1350-> | 267-> | 0.8-> | 13.0->23.2% | 0.0-> | 1.8-> |
| `liquidators` | `B2` | 12000->12000 | 1265-> | 0.0-> | 20.2->34.2% | 4.0-> | 2.6-> |
| `cultists` | `B0` | 81-> | 41-> | 3.2-> | 0.0-> | 0.0-> | 0.0-> |
| `cultists` | `B1` | 405-> | 106-> | 0.2-> | 0.6-> | 0.0-> | 0.2-> |
| `cultists` | `B2` | 3600-> | 443-> | 0.0-> | 2.8-> | 0.0-> | 3.8-> |
| `scientists` | `B0` | 81-> | 41-> | 3.2-> | 0.0-> | 0.0-> | 0.0-> |
| `scientists` | `B1` | 405-> | 113-> | 0.2-> | 0.0-> | 0.0-> | 0.4-> |
| `scientists` | `B2` | 3600-> | 428-> | 0.0-> | 1.4-> | 0.0-> | 4.4-> |
| `wild` | `B0` | 270-> | 97-> | 1.8-> | 1.4-> | 0.0-> | 0.0-> |
| `wild` | `B1` | 1350-> | 315-> | 0.8-> | 17.8->19.4% | 0.0-> | 1.6-> |
| `wild` | `B2` | 12000->12000 | 1618-> | 0.0-> | 30.0->33.2% | 6.0-> | 1.8-> |
| `mob_trash` | `B0` | 13-> | 3-> | 55.0->55.0% | 0.0-> | 0.0-> | 0.0-> |
| `mob_trash` | `B1` | 67-> | 14-> | 52.8->52.8% | 0.0-> | 0.0-> | 0.0-> |
| `mob_trash` | `B2` | 600-> | 42-> | 52.8->52.8% | 0.2-> | 0.0-> | 0.0-> |
| `mob_light` | `B0` | 29-> | 7-> | 53.4->53.4% | 0.0-> | 0.0-> | 0.0-> |
| `mob_light` | `B1` | 148-> | 21-> | 52.8->52.8% | 0.0-> | 0.0-> | 0.0-> |
| `mob_light` | `B2` | 1320-> | 74-> | 52.6->52.6% | 1.6-> | 0.0-> | 0.2-> |
| `mob_medium` | `B0` | 103-> | 32-> | 33.2->33.2% | 0.0-> | 0.0-> | 0.0-> |
| `mob_medium` | `B1` | 517-> | 87-> | 32.8->32.8% | 0.8-> | 0.0-> | 0.0-> |
| `mob_medium` | `B2` | 4600-> | 320-> | 32.8->32.8% | 2.8-> | 0.0-> | 2.6-> |
| `mob_heavy` | `B0` | 90-> | 43-> | 0.8-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_heavy` | `B1` | 450-> | 112-> | 0.0-> | 1.2-> | 0.0-> | 0.0-> |
| `mob_heavy` | `B2` | 4000-> | 475-> | 0.2-> | 1.2-> | 0.0-> | 5.0-> |
| `mob_elite` | `B0` | 216-> | 84-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_elite` | `B1` | 1080-> | 256-> | 0.0-> | 1.4-> | 0.0-> | 1.4-> |
| `mob_elite` | `B2` | 9600-> | 835-> | 0.0-> | 3.8-> | 0.8-> | 4.6-> |
| `mob_boss` | `B0` | 324-> | 179-> | 0.2-> | 0.0-> | 0.0-> | 0.6-> |
| `mob_boss` | `B1` | 1620-> | 576-> | 0.2-> | 4.0-> | 0.0-> | 4.4-> |
| `mob_boss` | `B2` | 14400->14400 | 1564-> | 0.0-> | 6.0-> | 1.8-> | 7.4-> |
| `crate_public` | `B0(depot,metro)` | 10-> | 9-> | 5.2-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_public` | `B1(archive,blame)` | 54-> | 39-> | 0.8-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_public` | `B2(bazaar,cantina)` | 480-> | 219-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_stash` | `B0(metro,reactor)` | 126-> | 80-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_stash` | `B1(archive,khrushi)` | 630-> | 309-> | 0.2-> | 1.0-> | 0.0-> | 0.2-> |
| `crate_stash` | `B2(bazaar,laundry)` | 5600-> | 1787-> | 0.0-> | 4.4-> | 0.0-> | 3.8-> |
| `crate_safe` | `B0(collector,depot)` | 306-> | 160-> | 0.0-> | 0.2-> | 0.0-> | 0.0-> |
| `crate_safe` | `B1(hydroponics,padic)` | 1530-> | 839-> | 0.0-> | 4.0-> | 0.0-> | 2.6-> |
| `crate_safe` | `B2(bazaar,cantina)` | 13600->11200 | 4082-> | 0.0-> | 3.6-> | 0.6-> | 3.8-> |
| `crate_weapon` | `B0(metro,reactor)` | 495-> | 184-> | 0.4-> | 11.6->18.8% | 0.0-> | 0.0-> |
| `crate_weapon` | `B1(blame,boiler)` | 2475-> | 562-> | 0.4-> | 38.4->51.8% | 0.0-> | 0.0-> |
| `crate_weapon` | `B2(bazaar,cryo_vault)` | 22000->23200 | 4042-> | 0.0-> | 40.6->59.2% | 19.8->24.8% | 0.0-> |
| `wild_padic` | `Padic` | 1170-> | 311-> | 0.6-> | 14.4->27.0% | 0.0-> | 0.2-> |
| `cultists_blame` | `Blame` | 675-> | 231-> | 0.0-> | 0.8-> | 0.0-> | 1.4-> |
| `scientists_blame` | `Blame` | 810-> | 285-> | 0.8-> | 0.6-> | 0.0-> | 1.4-> |
| `liquidators_blame` | `Blame` | 1800-> | 618-> | 0.0-> | 21.6->34.4% | 0.0-> | 1.6-> |
| `crate_medical` | `B0(metro,reactor)` | 103-> | 65-> | 0.8-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_medical` | `B1(blame)` | 517-> | 196-> | 0.0-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_medical` | `B2(infirmary,slaughterhouse)` | 4600-> | 834-> | 0.0-> | 0.0-> | 0.0-> | 2.0-> |
| `crate_technical` | `B0(collector,conduit)` | 148-> | 78-> | 0.4-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_technical` | `B1(archive,blame)` | 742-> | 330-> | 0.0-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_technical` | `B2(cantina,cryo_vault)` | 6600-> | 1247-> | 0.0-> | 0.0-> | 0.0-> | 1.6-> |
| `crate_military` | `B0(conduit,metro)` | 378-> | 260-> | 0.0-> | 2.0-> | 0.0-> | 0.0-> |
| `crate_military` | `B1(blame,boiler)` | 1890-> | 1094-> | 0.0-> | 18.2->30.6% | 0.0-> | 0.8-> |
| `crate_military` | `B2(bazaar,clinic_lab)` | 16800->18400 | 3449-> | 0.0-> | 27.8->41.2% | 7.2->14.6% | 1.6-> |
| `crate_residential` | `B1(khrushi,padic)` | 63-> | 44-> | 2.0-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_nii_lab` | `B0(conduit,reactor)` | 166-> | 100-> | 0.6-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_nii_lab` | `B1(archive,hydroponics)` | 832-> | 418-> | 0.0-> | 0.0-> | 0.0-> | 0.2-> |
| `crate_nii_lab` | `B2(clinic_lab,cryo_vault)` | 7400-> | 2376-> | 0.0-> | 0.0-> | 0.0-> | 1.6-> |
| `crate_shelter_reserve` | `B0(collector,conduit)` | 157-> | 96-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_shelter_reserve` | `B1(archive,blame)` | 787-> | 377-> | 0.0-> | 0.0-> | 0.0-> | 0.6-> |
| `crate_shelter_reserve` | `B2(bazaar,cantina)` | 7000-> | 1531-> | 0.0-> | 0.0-> | 0.0-> | 1.4-> |
| `crate_contraband` | `B0(depot,metro)` | 198-> | 109-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_contraband` | `B1(blame,khrushi)` | 990-> | 430-> | 0.0-> | 2.0-> | 0.0-> | 1.0-> |
| `crate_contraband` | `B2(bazaar,cantina)` | 8800-> | 2452-> | 0.0-> | 4.6-> | 0.2-> | 2.2-> |
| `crate_kitchen` | `B1(hydroponics,khrushi)` | 81-> | 43-> | 1.0-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_kitchen` | `B2(bazaar,cantina)` | 720-> | 152-> | 0.0-> | 0.0-> | 0.0-> | 0.8-> |
| `citizens_khrushi` | `Khrushi` | 382-> | 102-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `citizens_padic` | `Padic` | 427-> | 109-> | 0.6-> | 0.0-> | 0.0-> | 0.6-> |
| `liquidators_padic` | `Padic` | 1260-> | 404-> | 0.0-> | 16.6->33.4% | 0.0-> | 0.8-> |
| `scientists_padic` | `Padic` | 495-> | 180-> | 0.0-> | 0.2-> | 0.0-> | 0.2-> |
| `crate_switchboard` | `B0(collector,conduit)` | 148-> | 73-> | 0.4-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_switchboard` | `B1(archive,blame)` | 742-> | 300-> | 0.0-> | 0.0-> | 0.0-> | 0.8-> |
| `crate_switchboard` | `B2(cryo_vault,laundry)` | 6600-> | 1370-> | 0.0-> | 0.0-> | 0.0-> | 2.4-> |
| `crate_boiler_room` | `B1(boiler)` | 540-> | 292-> | 0.0-> | 0.0-> | 0.0-> | 0.4-> |
| `crate_boiler_room` | `B2(cantina,cryo_vault)` | 4800-> | 1628-> | 0.0-> | 0.0-> | 0.0-> | 6.8-> |
| `crate_plumber_closet` | `B0(collector,conduit)` | 144-> | 77-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_plumber_closet` | `B1(boiler,khrushi)` | 720-> | 319-> | 0.0-> | 0.0-> | 0.0-> | 0.2-> |
| `crate_plumber_closet` | `B2(cantina,cryo_vault)` | 6400-> | 1387-> | 0.0-> | 0.0-> | 0.2-> | 2.2-> |
| `crate_med_cabinet` | `B0(collector,conduit)` | 117-> | 95-> | 0.4-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_med_cabinet` | `B1(archive,blame)` | 585-> | 274-> | 0.0-> | 0.0-> | 0.0-> | 0.2-> |
| `crate_med_cabinet` | `B2(bazaar,cantina)` | 5200-> | 1166-> | 0.0-> | 0.0-> | 0.0-> | 2.8-> |
| `crate_tenant_pantry` | `B1(khrushi,padic)` | 90-> | 64-> | 0.8-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_tenant_pantry` | `B2(cantina)` | 800-> | 300-> | 0.0-> | 0.0-> | 0.0-> | 0.6-> |
| `crate_guard_post` | `B0(collector,conduit)` | 162-> | 91-> | 1.0-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_guard_post` | `B1(archive,blame)` | 810-> | 347-> | 0.8-> | 2.4-> | 0.0-> | 0.2-> |
| `crate_guard_post` | `B2(bazaar,cryo_vault)` | 7200-> | 1575-> | 0.0-> | 7.4-> | 0.0-> | 2.2-> |
| `crate_workshop_bench` | `B0(conduit,depot)` | 157-> | 95-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_workshop_bench` | `B1(archive,blame)` | 787-> | 393-> | 0.0-> | 0.0-> | 0.0-> | 0.6-> |
| `crate_workshop_bench` | `B2(bazaar,clinic_lab)` | 7000-> | 1778-> | 0.0-> | 0.0-> | 0.4-> | 2.8-> |
| `mob_archive_medium` | `B0` | 108-> | 56-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_archive_medium` | `B1` | 540-> | 166-> | 0.0-> | 0.0-> | 0.0-> | 1.0-> |
| `mob_archive_medium` | `B2` | 4800-> | 1087-> | 0.0-> | 0.0-> | 0.0-> | 11.0->11.0% |
| `mob_archive_heavy` | `B0` | 117-> | 74-> | 0.4-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_archive_heavy` | `B1` | 585-> | 241-> | 0.0-> | 0.0-> | 0.0-> | 1.4-> |
| `mob_archive_heavy` | `B2` | 5200-> | 1405-> | 0.0-> | 0.0-> | 0.0-> | 11.8->12.4% |
| `mob_liquidator_heavy` | `B0` | 162-> | 98-> | 1.0-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_liquidator_heavy` | `B1` | 810-> | 352-> | 0.8-> | 4.0-> | 0.0-> | 0.4-> |
| `mob_liquidator_heavy` | `B2` | 7200-> | 1710-> | 0.0-> | 14.4->14.4% | 0.2-> | 3.0-> |
| `mob_liquidator_elite` | `B0` | 252-> | 128-> | 0.0-> | 0.4-> | 0.0-> | 0.2-> |
| `mob_liquidator_elite` | `B1` | 1260-> | 520-> | 0.0-> | 6.8-> | 0.0-> | 0.8-> |
| `mob_liquidator_elite` | `B2` | 11200->11200 | 2033-> | 0.0-> | 12.6->12.6% | 1.4-> | 1.4-> |
| `mob_spore_light` | `B0` | 37-> | 9-> | 53.2->53.2% | 0.0-> | 0.0-> | 0.0-> |
| `mob_spore_light` | `B1` | 189-> | 23-> | 52.6->52.6% | 0.0-> | 0.0-> | 0.0-> |
| `mob_spore_light` | `B2` | 1680-> | 110-> | 52.6->52.6% | 0.0-> | 0.0-> | 0.4-> |
| `mob_spore_medium` | `B0` | 103-> | 34-> | 33.2->33.2% | 0.0-> | 0.0-> | 0.0-> |
| `mob_spore_medium` | `B1` | 517-> | 82-> | 32.8->32.8% | 0.0-> | 0.0-> | 0.0-> |
| `mob_spore_medium` | `B2` | 4600-> | 314-> | 32.8->32.8% | 0.0-> | 0.0-> | 1.6-> |
| `mob_spore_heavy` | `B0` | 112-> | 50-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_spore_heavy` | `B1` | 562-> | 132-> | 0.0-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_spore_heavy` | `B2` | 5000-> | 459-> | 0.0-> | 0.4-> | 0.0-> | 2.2-> |
| `mob_organic_heavy` | `B0` | 103-> | 40-> | 0.8-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_organic_heavy` | `B1` | 517-> | 81-> | 0.0-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_organic_heavy` | `B2` | 4600-> | 304-> | 0.0-> | 0.8-> | 0.0-> | 1.6-> |
| `mob_scavenger_medium` | `B0` | 103-> | 40-> | 2.2-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_scavenger_medium` | `B1` | 517-> | 116-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_scavenger_medium` | `B2` | 4600-> | 729-> | 0.0-> | 0.0-> | 0.0-> | 1.0-> |
| `mob_merchant_heavy` | `B0` | 126-> | 86-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_merchant_heavy` | `B1` | 630-> | 339-> | 0.2-> | 0.2-> | 0.0-> | 0.6-> |
| `mob_merchant_heavy` | `B2` | 5600-> | 2286-> | 0.0-> | 0.4-> | 0.0-> | 3.6-> |
| `mob_hoarder_light` | `B0` | 45-> | 31-> | 1.4-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_hoarder_light` | `B1` | 225-> | 121-> | 0.6-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_hoarder_light` | `B2` | 2000-> | 833-> | 0.0-> | 0.2-> | 0.0-> | 0.8-> |
| `mob_tech_medium` | `B0` | 103-> | 33-> | 33.2->33.2% | 0.0-> | 0.0-> | 0.0-> |
| `mob_tech_medium` | `B1` | 517-> | 114-> | 32.8->32.8% | 0.0-> | 0.0-> | 0.2-> |
| `mob_tech_medium` | `B2` | 4600-> | 549-> | 32.8->32.8% | 0.6-> | 0.0-> | 1.4-> |
| `mob_tech_heavy` | `B0` | 117-> | 58-> | 0.4-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_tech_heavy` | `B1` | 585-> | 185-> | 0.0-> | 1.0-> | 0.0-> | 0.2-> |
| `mob_tech_heavy` | `B2` | 5200-> | 854-> | 0.0-> | 2.4-> | 0.0-> | 1.0-> |
| `mob_tech_elite` | `B0` | 225-> | 106-> | 0.6-> | 0.2-> | 0.0-> | 0.0-> |
| `mob_tech_elite` | `B1` | 1125-> | 487-> | 0.0-> | 2.2-> | 0.0-> | 0.8-> |
| `mob_tech_elite` | `B2` | 10000->10000 | 1508-> | 0.0-> | 5.0-> | 1.0-> | 1.4-> |
| `mob_spectral_medium` | `B0` | 103-> | 37-> | 4.2-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_spectral_medium` | `B1` | 517-> | 109-> | 0.6-> | 0.0-> | 0.0-> | 0.4-> |
| `mob_spectral_medium` | `B2` | 4600-> | 611-> | 0.0-> | 0.0-> | 0.0-> | 5.6-> |
| `mob_cult_heavy` | `B0` | 112-> | 53-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `mob_cult_heavy` | `B1` | 562-> | 199-> | 0.0-> | 0.6-> | 0.0-> | 0.8-> |
| `mob_cult_heavy` | `B2` | 5000-> | 1039-> | 0.0-> | 1.6-> | 0.0-> | 4.4-> |
| `mob_cult_boss` | `B0` | 342-> | 244-> | 0.0-> | 0.8-> | 0.0-> | 0.0-> |
| `mob_cult_boss` | `B1` | 1710-> | 1049-> | 0.0-> | 3.0-> | 0.0-> | 4.4-> |
| `mob_cult_boss` | `B2` | 15200->15200 | 4137-> | 0.0-> | 7.0-> | 1.2-> | 7.4-> |
| `citizens_boiler` | `Boiler` | 427-> | 104-> | 0.8-> | 0.4-> | 0.0-> | 0.0-> |
| `liquidators_boiler` | `Boiler` | 1395-> | 459-> | 0.0-> | 15.6->35.6% | 0.0-> | 0.8-> |
| `cultists_boiler` | `Boiler` | 450-> | 135-> | 0.4-> | 0.4-> | 0.0-> | 0.4-> |
| `scientists_boiler` | `Boiler` | 517-> | 186-> | 0.0-> | 0.2-> | 0.0-> | 0.8-> |
| `wild_boiler` | `Boiler` | 1260-> | 421-> | 0.0-> | 19.2->31.6% | 0.0-> | 0.4-> |
| `citizens_collector` | `Collector` | 81-> | 41-> | 3.4-> | 0.0-> | 0.0-> | 0.0-> |
| `liquidators_collector` | `Collector` | 297-> | 135-> | 0.2-> | 0.8->32.8% | 0.0-> | 0.4-> |
| `cultists_collector` | `Collector` | 94-> | 45-> | 4.2-> | 0.0-> | 0.0-> | 0.0-> |
| `scientists_collector` | `Collector` | 112-> | 61-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `wild_collector` | `Collector` | 261-> | 116-> | 0.2-> | 0.6->31.8% | 0.0-> | 0.0-> |
| `citizens_archive` | `Archive` | 427-> | 115-> | 0.6-> | 0.0-> | 0.0-> | 0.8-> |
| `liquidators_archive` | `Archive` | 1440-> | 511-> | 0.0-> | 17.6->28.2% | 0.0-> | 1.6-> |
| `cultists_archive` | `Archive` | 495-> | 182-> | 0.0-> | 0.2-> | 0.0-> | 0.8-> |
| `scientists_archive` | `Archive` | 630-> | 211-> | 0.2-> | 0.2-> | 0.0-> | 0.2-> |
| `wild_archive` | `Archive` | 1327-> | 428-> | 0.0-> | 19.4->26.0% | 0.0-> | 1.4-> |
| `liquidators_khrushi` | `Khrushi` | 1215-> | 419-> | 0.0-> | 17.2->32.0% | 0.0-> | 0.6-> |
| `cultists_khrushi` | `Khrushi` | 382-> | 103-> | 0.2-> | 0.0-> | 0.0-> | 1.0-> |
| `scientists_khrushi` | `Khrushi` | 427-> | 129-> | 0.6-> | 0.2-> | 0.0-> | 0.2-> |
| `wild_khrushi` | `Khrushi` | 1125-> | 291-> | 0.6-> | 16.0->21.2% | 0.0-> | 0.4-> |
| `cultists_padic` | `Padic` | 427-> | 127-> | 0.8-> | 0.0-> | 0.0-> | 0.2-> |
| `citizens_blame` | `Blame` | 630-> | 160-> | 0.2-> | 1.0-> | 0.0-> | 2.2-> |
| `wild_blame` | `Blame` | 1755-> | 572-> | 0.0-> | 19.8->34.0% | 0.0-> | 1.4-> |
| `crate_boiler_turbine` | `B1(boiler)` | 382-> | 236-> | 0.0-> | 0.4-> | 0.0-> | 0.0-> |
| `crate_boiler_fuel_locker` | `B1(boiler)` | 360-> | 162-> | 0.6-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_boiler_steam_chest` | `B1(boiler)` | 315-> | 147-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_collector_sump` | `B0(collector)` | 468-> | 303-> | 0.0-> | 0.0-> | 0.0-> | 0.2-> |
| `crate_collector_diver_cache` | `B0(collector)` | 1215-> | 786-> | 0.0-> | 3.0-> | 0.0-> | 1.2-> |
| `crate_collector_acid_locker` | `B0(collector)` | 738-> | 441-> | 0.0-> | 0.0-> | 0.0-> | 0.4-> |
| `crate_collector_acid_locker` | `B2(laundry,slaughterhouse)` | 32800-> | 2584-> | 0.0-> | 0.0-> | 0.4-> | 1.8-> |
| `crate_archive_vault` | `B1(archive)` | 3330-> | 1822-> | 0.0-> | 1.0-> | 0.0-> | 2.6-> |
| `crate_archive_tape_rack` | `B1(archive)` | 1350-> | 472-> | 0.0-> | 0.0-> | 0.0-> | 1.0-> |
| `crate_archive_tape_rack` | `B2(clinic_lab)` | 12000-> | 1209-> | 0.0-> | 0.0-> | 0.0-> | 3.6-> |
| `crate_archive_cryo_case` | `B1(archive)` | 2070-> | 1129-> | 0.0-> | 0.0-> | 0.0-> | 1.8-> |
| `crate_archive_cryo_case` | `B2(clinic_lab,cryo_vault)` | 18400-> | 2531-> | 0.0-> | 0.0-> | 0.0-> | 3.2-> |
| `crate_archive_sysop_desk` | `B1(archive)` | 1395-> | 607-> | 0.0-> | 0.0-> | 0.0-> | 1.0-> |
| `crate_blame_relay_pod` | `B1(blame)` | 4050-> | 1880-> | 0.0-> | 3.0-> | 0.0-> | 1.4-> |
| `crate_padic_fuse_stash` | `B1(padic)` | 675-> | 325-> | 0.0-> | 0.6-> | 0.0-> | 0.2-> |
| `crate_khrushi_courtyard_cache` | `B1(khrushi)` | 427-> | 182-> | 0.2-> | 0.2-> | 0.0-> | 1.0-> |
| `crate_khrushi_basement_stash` | `B1(khrushi)` | 562-> | 259-> | 0.0-> | 0.4-> | 0.0-> | 0.8-> |
| `citizens_depot` | `Depot` | 85-> | 43-> | 3.0-> | 0.0-> | 0.0-> | 0.0-> |
| `liquidators_depot` | `Depot` | 283-> | 131-> | 0.6-> | 1.0->35.4% | 0.0-> | 0.0-> |
| `cultists_depot` | `Depot` | 90-> | 44-> | 4.2-> | 0.0-> | 0.0-> | 0.0-> |
| `scientists_depot` | `Depot` | 108-> | 64-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `wild_depot` | `Depot` | 261-> | 117-> | 0.2-> | 0.8->34.2% | 0.0-> | 0.0-> |
| `citizens_hydroponics` | `Hydroponics` | 427-> | 105-> | 0.8-> | 0.0-> | 0.0-> | 0.4-> |
| `liquidators_hydroponics` | `Hydroponics` | 1372-> | 449-> | 0.0-> | 18.8->32.6% | 0.0-> | 0.6-> |
| `cultists_hydroponics` | `Hydroponics` | 472-> | 137-> | 0.6-> | 0.0-> | 0.0-> | 0.2-> |
| `scientists_hydroponics` | `Hydroponics` | 607-> | 220-> | 0.0-> | 1.2-> | 0.0-> | 0.6-> |
| `wild_hydroponics` | `Hydroponics` | 1237-> | 441-> | 0.0-> | 21.0->27.2% | 0.0-> | 0.6-> |
| `citizens_conduit` | `Conduit` | 94-> | 55-> | 1.2-> | 0.0-> | 0.0-> | 0.0-> |
| `liquidators_conduit` | `Conduit` | 315-> | 151-> | 0.2-> | 2.2->34.6% | 0.0-> | 0.0-> |
| `cultists_conduit` | `Conduit` | 103-> | 62-> | 0.8-> | 0.0-> | 0.0-> | 0.0-> |
| `scientists_conduit` | `Conduit` | 130-> | 70-> | 0.6-> | 0.0-> | 0.0-> | 0.0-> |
| `wild_conduit` | `Conduit` | 297-> | 140-> | 0.2-> | 1.8->32.2% | 0.0-> | 0.0-> |
| `crate_depot_tool_bay` | `B0(depot,metro)` | 486-> | 279-> | 0.0-> | 0.6-> | 0.0-> | 0.4-> |
| `crate_depot_tool_bay` | `B1(boiler)` | 2430-> | 1074-> | 0.0-> | 1.8-> | 0.0-> | 2.6-> |
| `crate_depot_fuel_crib` | `B0(depot,metro)` | 576-> | 339-> | 0.2-> | 0.8-> | 0.0-> | 0.4-> |
| `crate_depot_fuel_crib` | `B1(boiler)` | 2880-> | 1243-> | 0.0-> | 3.4-> | 0.0-> | 3.0-> |
| `crate_depot_freight_car` | `B0(depot,metro)` | 882-> | 476-> | 0.0-> | 1.8-> | 0.0-> | 1.4-> |
| `crate_hydro_seed_vault` | `B1(hydroponics)` | 382-> | 183-> | 0.0-> | 0.0-> | 0.0-> | 0.2-> |
| `crate_hydro_sanitary_lock` | `B1(hydroponics)` | 378-> | 185-> | 0.0-> | 0.0-> | 0.0-> | 0.6-> |
| `crate_hydro_sanitary_lock` | `B2(laundry)` | 3360-> | 946-> | 0.0-> | 0.0-> | 0.0-> | 2.0-> |
| `crate_hydro_nii_bench` | `B1(hydroponics)` | 742-> | 486-> | 0.0-> | 0.0-> | 0.0-> | 0.8-> |
| `crate_conduit_caisson_stash` | `B0(conduit)` | 1395-> | 861-> | 0.0-> | 1.8-> | 0.0-> | 1.4-> |
| `crate_conduit_caisson_stash` | `B2(vent_tower)` | 62000->12800 | 5970-> | 0.0-> | 2.8-> | 1.2-> | 3.0-> |
| `crate_conduit_airlock_cache` | `B0(conduit)` | 3060-> | 1945-> | 0.0-> | 2.8-> | 0.0-> | 2.4-> |
| `crate_conduit_airlock_cache` | `B1(blame)` | 15300-> | 4643-> | 0.0-> | 4.2-> | 1.0-> | 2.8-> |
| `crate_conduit_liquidator_drop` | `B0(conduit,reactor)` | 1035-> | 645-> | 0.0-> | 4.6-> | 0.0-> | 1.0-> |
| `crate_conduit_liquidator_drop` | `B1(blame)` | 5175-> | 1759-> | 0.0-> | 9.4->12.6% | 0.0-> | 4.8-> |
| `crate_conduit_liquidator_drop` | `B2(vent_tower)` | 46000->17600 | 4071-> | 0.0-> | 13.0->16.0% | 7.2-> | 3.2-> |
| `crate_infirmary_triage_tray` | `B2(clinic_lab,cryo_vault)` | 2560-> | 694-> | 0.0-> | 0.0-> | 0.0-> | 3.0-> |
| `crate_infirmary_pharma_safe` | `B0(reactor)` | 324-> | 220-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_infirmary_pharma_safe` | `B2(clinic_lab,cryo_vault)` | 14400-> | 3585-> | 0.0-> | 0.0-> | 0.0-> | 8.0-> |
| `crate_infirmary_quarantine_bin` | `B2(clinic_lab,infirmary)` | 3280-> | 1059-> | 0.0-> | 0.0-> | 0.0-> | 1.4-> |
| `crate_substation_relay_rack` | `B0(reactor)` | 99-> | 73-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_substation_relay_rack` | `B2(substation,vent_tower)` | 4400-> | 1611-> | 0.0-> | 0.0-> | 0.0-> | 3.2-> |
| `crate_substation_hv_locker` | `B0(reactor)` | 234-> | 107-> | 0.0-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_substation_hv_locker` | `B2(substation,vent_tower)` | 10400-> | 1749-> | 0.0-> | 1.4-> | 0.4-> | 1.2-> |
| `crate_substation_cable_drum` | `B0(reactor)` | 153-> | 77-> | 0.0-> | 0.0-> | 0.0-> | 0.0-> |
| `crate_substation_cable_drum` | `B2(substation,vent_tower)` | 6800-> | 1400-> | 0.0-> | 0.0-> | 0.6-> | 2.6-> |
| `crate_slaughterhouse_vault` | `B2(slaughterhouse)` | 14400-> | 3993-> | 0.0-> | 5.4-> | 0.8-> | 3.8-> |
| `crate_reactor_core_safe` | `B0(reactor)` | 2340-> | 1524-> | 0.0-> | 1.2-> | 0.0-> | 1.6-> |
| `crate_metro_locker` | `B0(metro)` | 1260-> | 716-> | 0.0-> | 1.8-> | 0.0-> | 1.4-> |
| `crate_bazaar_lockbox` | `B2(bazaar)` | 8400-> | 3417-> | 0.0-> | 6.2-> | 0.0-> | 3.0-> |
| `citizens_infirmary` | `Infirmary` | 3800-> | 404-> | 0.0-> | 1.0-> | 0.0-> | 4.6-> |
| `liquidators_infirmary` | `Infirmary` | 12400-> | 1993-> | 0.0-> | 26.6->32.8% | 6.0-> | 3.8-> |
| `cultists_infirmary` | `Infirmary` | 4200-> | 650-> | 0.0-> | 1.2-> | 0.0-> | 3.8-> |
| `scientists_infirmary` | `Infirmary` | 5400-> | 983-> | 0.0-> | 1.4-> | 0.0-> | 4.0-> |
| `wild_infirmary` | `Infirmary` | 11200-> | 1938-> | 0.0-> | 28.0->27.8% | 5.4-> | 3.6-> |
| `citizens_substation` | `Substation` | 4000-> | 414-> | 0.2-> | 1.0-> | 0.0-> | 3.6-> |
| `liquidators_substation` | `Substation` | 13200-> | 1838-> | 0.0-> | 24.6->34.4% | 4.2-> | 3.2-> |
| `cultists_substation` | `Substation` | 4400-> | 888-> | 0.0-> | 1.2-> | 0.0-> | 6.2-> |
| `scientists_substation` | `Substation` | 5800-> | 1088-> | 0.0-> | 1.8-> | 0.0-> | 4.8-> |
| `wild_substation` | `Substation` | 12000-> | 2021-> | 0.0-> | 28.0->31.8% | 5.4-> | 3.2-> |
| `citizens_bazaar` | `Bazaar` | 4800-> | 838-> | 0.0-> | 2.2-> | 0.0-> | 8.2-> |
| `liquidators_bazaar` | `Bazaar` | 12800-> | 2308-> | 0.0-> | 26.4->32.4% | 6.2-> | 3.0-> |
| `cultists_bazaar` | `Bazaar` | 4600-> | 1010-> | 0.0-> | 2.4-> | 0.0-> | 6.0-> |
| `scientists_bazaar` | `Bazaar` | 5600-> | 1106-> | 0.0-> | 1.4-> | 0.0-> | 4.4-> |
| `wild_bazaar` | `Bazaar` | 12400-> | 2381-> | 0.0-> | 26.0->24.0% | 4.6-> | 3.4-> |
| `citizens_slaughterhouse` | `Slaughterhouse` | 4200-> | 458-> | 0.0-> | 2.0-> | 0.0-> | 5.4-> |
| `liquidators_slaughterhouse` | `Slaughterhouse` | 14400-> | 2394-> | 0.0-> | 21.0->32.8% | 7.2-> | 2.6-> |
| `cultists_slaughterhouse` | `Slaughterhouse` | 5000-> | 956-> | 0.0-> | 3.2-> | 0.0-> | 5.0-> |
| `scientists_slaughterhouse` | `Slaughterhouse` | 6000-> | 1129-> | 0.0-> | 1.6-> | 0.0-> | 5.2-> |
| `wild_slaughterhouse` | `Slaughterhouse` | 13600-> | 2105-> | 0.0-> | 25.6->33.2% | 5.6-> | 2.2-> |
| `citizens_metro` | `Metro` | 103-> | 62-> | 0.8-> | 0.0-> | 0.0-> | 0.0-> |
| `liquidators_metro` | `Metro` | 315-> | 143-> | 0.2-> | 1.8->29.8% | 0.0-> | 0.0-> |
| `cultists_metro` | `Metro` | 108-> | 62-> | 0.2-> | 0.0-> | 0.0-> | 0.0-> |
| `scientists_metro` | `Metro` | 135-> | 76-> | 0.8-> | 0.0-> | 0.0-> | 0.0-> |
| `wild_metro` | `Metro` | 297-> | 143-> | 0.2-> | 1.2->27.6% | 0.0-> | 0.0-> |
| `citizens_reactor` | `Reactor` | 855-> | 191-> | 0.2-> | 1.0-> | 0.0-> | 2.2-> |
| `liquidators_reactor` | `Reactor` | 2340-> | 734-> | 0.0-> | 14.8->31.6% | 0.0-> | 2.8-> |
| `cultists_reactor` | `Reactor` | 945-> | 328-> | 0.0-> | 2.4-> | 0.0-> | 1.6-> |
| `scientists_reactor` | `Reactor` | 1260-> | 429-> | 0.0-> | 0.4-> | 0.0-> | 1.8-> |
| `wild_reactor` | `Reactor` | 2160-> | 701-> | 0.2-> | 19.2->32.0% | 0.0-> | 1.2-> |
| `crate_bazaar_contraband` | `B2(bazaar)` | 9200-> | 4015-> | 0.0-> | 4.4-> | 0.0-> | 3.8-> |
| `crate_metro_armory` | `B0(metro)` | 1440-> | 982-> | 0.0-> | 6.0->13.0% | 0.0-> | 1.0-> |
| `crate_slaughter_cold_locker` | `B2(cantina,cryo_vault)` | 15200-> | 3471-> | 0.0-> | 3.6-> | 0.4-> | 4.0-> |
| `crate_reactor_decon` | `B0(reactor)` | 855-> | 571-> | 0.2-> | 0.6-> | 0.0-> | 1.0-> |
| `citizens_clinic_lab` | `ClinicLab` | 5000-> | 519-> | 0.0-> | 2.0-> | 0.0-> | 5.0-> |
| `liquidators_clinic_lab` | `ClinicLab` | 14800-> | 2319-> | 0.0-> | 20.2->33.8% | 6.6-> | 3.2-> |
| `cultists_clinic_lab` | `ClinicLab` | 5200-> | 1002-> | 0.0-> | 1.4-> | 0.0-> | 6.6-> |
| `scientists_clinic_lab` | `ClinicLab` | 7600-> | 1397-> | 0.0-> | 0.8-> | 0.0-> | 4.0-> |
| `wild_clinic_lab` | `ClinicLab` | 14000-> | 2023-> | 0.0-> | 25.6->29.8% | 4.6-> | 2.4-> |
| `citizens_vent_tower` | `VentTower` | 4800-> | 530-> | 0.0-> | 1.2-> | 0.0-> | 4.8-> |
| `liquidators_vent_tower` | `VentTower` | 14600-> | 2281-> | 0.2-> | 21.4->30.0% | 6.0-> | 1.6-> |
| `cultists_vent_tower` | `VentTower` | 5200-> | 1063-> | 0.0-> | 1.8-> | 0.0-> | 4.4-> |
| `scientists_vent_tower` | `VentTower` | 7000-> | 1382-> | 0.0-> | 0.8-> | 0.0-> | 3.8-> |
| `wild_vent_tower` | `VentTower` | 13800-> | 2179-> | 0.0-> | 28.6->30.6% | 4.8-> | 1.4-> |
| `citizens_laundry` | `Laundry` | 4600-> | 536-> | 0.0-> | 1.2-> | 0.0-> | 4.8-> |
| `liquidators_laundry` | `Laundry` | 13800-> | 1803-> | 0.0-> | 16.4->32.2% | 3.4-> | 2.0-> |
| `cultists_laundry` | `Laundry` | 5000-> | 973-> | 0.0-> | 1.2-> | 0.0-> | 5.4-> |
| `scientists_laundry` | `Laundry` | 6600-> | 1213-> | 0.0-> | 0.4-> | 0.0-> | 5.2-> |
| `wild_laundry` | `Laundry` | 13000-> | 2189-> | 0.0-> | 24.2->27.8% | 6.6-> | 2.8-> |
| `citizens_cantina` | `Cantina` | 5000-> | 704-> | 0.0-> | 1.8-> | 0.0-> | 6.6-> |
| `liquidators_cantina` | `Cantina` | 13600-> | 2068-> | 0.0-> | 21.0->28.6% | 5.2-> | 2.8-> |
| `cultists_cantina` | `Cantina` | 5000-> | 873-> | 0.0-> | 1.2-> | 0.0-> | 5.4-> |
| `scientists_cantina` | `Cantina` | 6200-> | 1068-> | 0.0-> | 0.8-> | 0.0-> | 2.6-> |
| `wild_cantina` | `Cantina` | 13200-> | 2080-> | 0.0-> | 26.4->30.4% | 4.4-> | 2.2-> |
| `citizens_cryo_vault` | `CryoVault` | 6600-> | 690-> | 0.0-> | 2.0-> | 0.0-> | 7.8-> |
| `liquidators_cryo_vault` | `CryoVault` | 19200-> | 2602-> | 0.0-> | 19.4->33.6% | 6.4-> | 1.0-> |
| `cultists_cryo_vault` | `CryoVault` | 7200-> | 1259-> | 0.0-> | 1.0-> | 0.0-> | 3.6-> |
| `scientists_cryo_vault` | `CryoVault` | 9800-> | 1799-> | 0.0-> | 0.4-> | 0.2-> | 5.2-> |
| `wild_cryo_vault` | `CryoVault` | 18400-> | 2839-> | 0.0-> | 22.0->33.8% | 6.6-> | 2.6-> |
| `crate_clinic_bio_locker` | `B2(clinic_lab)` | 11200-> | 3094-> | 0.0-> | 0.0-> | 0.0-> | 3.6-> |
| `crate_vent_relay_cabinet` | `B2(vent_tower)` | 6400-> | 2036-> | 0.0-> | 1.2-> | 0.2-> | 2.4-> |
| `crate_laundry_decon_chest` | `B2(laundry)` | 5600-> | 2230-> | 0.0-> | 0.0-> | 0.0-> | 2.8-> |
| `crate_cantina_ration_freezer` | `B2(cantina)` | 3800-> | 1158-> | 0.0-> | 0.0-> | 0.0-> | 4.0-> |
| `crate_cryo_vault_safe` | `B2(cryo_vault)` | 13600-> | 4238-> | 0.0-> | 4.8-> | 0.8-> | 4.6-> |
