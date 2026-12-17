# Аудит трейлерного и хай-тек арсенала: ПМ, Чиж-3, АК-47, Плазма и Гаусс (`NEON-62D`)

Дата: 2026-12-17  
Зона правок: только `open` + `gen` (`data/items.csv`, `data/weapons_ranged.csv`, `data/sounds.csv`, `data/sound_cues.csv`, `data/craft_recipes.csv`, `data/conditions.csv`, `data/effects.csv`, `data/perks.csv`, `assets/lore/perks_en.csv` и перегенерированные таблицы в `src/game/`)

---

## 1. Какие критические разрывы вскрыл аудит

1. **Плазма, гаусс и энергоячейки вообще не выпадали в луте.**  
   В `data/items.csv` у `ammo_energy`, `plasma`, `gauss`, `bau69`, `ato41_atomic_flamer`, `grn420_gravizhernov` и `gravity_beam_emitter` стояло `spawn_w_milli = 0`. В `loot_roll.cpp` формула веса `d.spawnWeight * q.catPct[cat]` давала им ноль. Одновременно цена комплекта (`value_rub + magazine * magsPerGun * 580`) у `plasma` (`54 280` руб.) и `gauss` (`65 800` руб.) превышала потолок оружейного ящика на полосе E2 (`46 400` руб.). Игрок не мог выбить их ни в одном забеге.

2. **Плазма и гаусс стреляли со звуком Макарова.**  
   В `data/sound_cues.csv` строка `shoot,,shot,start,0` перехватывала все стволы без собственных записей. Поэтому `plasma`, `gauss`, `bau69`, `ato41_atomic_flamer`, `grn420_gravizhernov`, `gravity_beam_emitter`, `ppsh`, `tt_pistol`, `nagant` и `losyash_rifle` звучали одинаковым выстрелом ПМ 9x18 (`shot`, 125 дБ). У помпы `chizh3_shotgun`, `plasma` и `gauss` не было своих звуков перезарядки и досыла цевья или конденсатора.

3. **Плазма проигрывала АК-47 по смыслу и была сломана по баллистике.**  
   При `dmg=52`, `spread_rad=0.115` (разброс шире автомата Калашникова в 2.4 раза) и стоимости выстрела `580` руб. за одну `ammo_energy` (против `18` руб. за `7.62`) плазмаган тратил дефицитные энергоячейки впустую и уступал обычному автомату на средней дистанции.

4. **Перекос стоимости крафта и описания в `data/items.csv`.**  
   Описание `plasma` указывало старый урон 26, `gauss` — 180, `ak47` — 26, `chizh3_shotgun` — 13x8. Крафт `plasma` на терминале тянул 45 995 руб. ресурсами (78 единиц осей, из них 21 электроники), а журнал подстанции `note_substation_arc_log` не учил производству `ammo_energy`.

5. **Нет адресных перков под стволы трейлера.**  
   Условия `armed_firearm_pistol`, `armed_firearm_rifle`, `armed_firearm_chizh` уже лежали в `data/conditions.csv`, но в `data/effects.csv` и `data/perks.csv` на них не висел ни один перк.

---

## 2. Таблица ТТХ, цены и звука: ДО -> ПОСЛЕ

| Ствол / боеприпас | Параметр | Было (`HEAD`) | Стало (`NEON-62D`) | Игровая роль |
|---|---|---|---|---|
| `makarov` (ПМ) | Урон / КД / Маг | 22 / 0.34 с / 8 | 22 / 0.34 с / 8 | Точная дешёвая самооборона начала, выстрел 3 руб. |
| | Спред / Звук | 0.014 / `shot` | 0.014 / `shot` + перк ПМ | Тихая стычка, резкий спуск |
| `chizh3_shotgun` | Урон / КД / Маг | 15×8 (120) / 0.62 с / 4 | **16×8 (128) / 0.52 с / 5** | Король узких коридоров и зачистки, быстрая помпа |
| | Спред / Звук | 0.145 / `shot_shell` | **0.135** / `shot_shell` + `pump_rack` | После выстрела слышен ход цевья и досыл в трубку |
| `ak47` | Урон / КД / Маг | 29 / 0.125 с / 30 | **30 / 0.120 с / 30** | Универсальный советский молот, ровная очередь (250 ДПС) |
| | Вес дропа / Спред | `w=30` / 0.048 | **`w=120`** / **0.044** | Доступен на полосе E2 (`crate_weapon`, `crate_safe`) и Базаре |
| `plasma` | Урон / КД / Маг | 52 / 0.160 с / 12 | **115 / 0.220 с / 8** | Дорогой пробой укрытий (522.7 ДПС, carve 492, `plasma_bolt`) |
| | Скорость / Спред | 140 м/с / 0.115 | **190 м/с / 0.032** | Уверенный средний бой с подсветом тёмного коридора |
| | Цена / Дроп / Звук | 45000₽ / `w=0` / `shot` | **18500₽ / `w=320`** / `shot_plasma` | Искрящий дуговой разряд 139 дБ + перезарядка `electric_arc` |
| `gauss` | Урон / КД / Маг | 290 / 1.050 с / 4 | **345 / 0.880 с / 5** | Гиперзвуковой пробой элиты (392 ДПС, 1350 м/с, carve 512) |
| | Цена / Дроп / Звук | 60000₽ / `w=0` / `shot` | **26000₽ / `w=220`** / `shot_gauss` | Сверхзвуковой щелчок 144 дБ + заряд шины `electric_arc` |
| `ammo_energy` | Цена / Дроп / Крафт | 580₽ / `w=0` (`max=1`) | 580₽ / **`w=320` (`max=2`)** | Падает в сейфе Реактора, Подстанции, Криосводе и крафтится по `note_substation_arc_log` |

Дополнительно закрыт звуковой пробел у остальных 11 стволов без собственного `shoot`:
- в `data/sounds.csv` добавлены `pump_rack` (готовые семплы `weapons/pump_rack_01..03.wav`), `shot_smg` (128 дБ), `shot_plasma` (синтез 139 дБ), `shot_gauss` (синтез 144 дБ) и `shot_energy_heavy` (синтез 146 дБ);
- в `data/sound_cues.csv` привязаны выстрелы `plasma`, `gauss`, `ato41_atomic_flamer`, `bau69`, `grn420_gravizhernov`, `gravity_beam_emitter`, `losyash_rifle`, `ppsh`, `slyoznev_pps41`, `zatychkin_pistol`, `tt_pistol`, `nagant`, а также перезарядка и ход цевья `chizh3_shotgun`, `plasma` и `gauss`.

---

## 3. Проверка экономики лута и изоляция по полосам

Проверка Монте-Карло (`scratch/mc_62d_v2.py`, 3000 прогонов на профиль по точному `loot_roll`):

- **Полоса E0 (`#1..#3, #-1, #-2`):** `plasma = 0.0%`, `gauss = 0.0%`, `ak47 = 0.0%`. В подъездах и на старте хай-тек оружие не появляется. В `crate_reactor_core_safe` (`#-2 Реактор`) и `crate_metro_armory` изредка встречаются штучные `ammo_energy` (`0.37–0.47%`), что поощряет риск до спуска к терминалам сборки.
- **Полоса E1 (`#4..#9`):** `plasma = 0.0%`, `gauss = 0.0%`, `ak47 = 0.0%`, при этом в оружейных ящиках уже идут `makarov` (`8.8%`) и `chizh3_shotgun` (`1.0%`).
- **Полоса E2 (`#13 Подстанция`, `#16 Виварий`, `#20 Криосвод`):** в `crate_weapon` выпадают `ak47` (`0.57%`), `plasma` (`0.80%`), `gauss` (`0.43%`) и `ammo_energy` (`1.23%`, с полным комплектом на два магазина), а в `crate_cryo_vault_safe` и `crate_substation_hv_locker` дополнительно падают одиночные энергоячейки (`0.13–0.23%`).

---

## 4. Перки и связки для боевого отыгрыша (`open`)

1. **`data/conditions.csv`:** 152 -> 154 строки (`holding_plasma`, `holding_gauss`).
2. **`data/effects.csv`:** 254 -> 260 строк (`makarov_aim`, `makarov_snap`, `ak47_burst`, `chizh_pump`, `plasma_focus`, `gauss_cap`).
3. **`data/perks.csv` + `assets/lore/perks_en.csv`:** 253 -> 259 строк (6 новых перков 1:1 RU и EN):
   - `pistol_sidearm_1` («Табельный ПМ») -> `pistol_sidearm_2` («Быстрый добор»): -23% разброса и -20% отката выстрела с ПМ;
   - `assault_ak_1` («Проходной калибр») -> `assault_ak_2` («Прорыв в броне»): -23% разброса с Калашниковым, -20% отката с ЧИЖ-3, +15% здоровья и ускорение темпа в гермозоне;
   - `hightech_emitter_1` («Магнитный фокус») -> `hightech_emitter_2` («Разгон шины»): -26% разброса магнитоплазмы, -20% отката рельсотрона Гаусса и прирост ПСИ у терминала.

---

## 5. Список изменённых файлов (`open` + `gen`)

- `data/items.csv` -> `src/game/item_table.cpp`, `src/game/item_count.h`
- `data/weapons_ranged.csv` -> `src/game/ranged_table.cpp`, `src/game/ranged_count.h`
- `data/sounds.csv` -> `src/game/sound_table.h`
- `data/sound_cues.csv` -> `src/game/sound_cue_table.h`
- `data/craft_recipes.csv` -> `src/game/craft_table.cpp`, `src/game/craft_count.h`
- `data/conditions.csv` -> `src/game/condition_table.h`
- `data/effects.csv` -> `src/game/effect_table.h`
- `data/perks.csv`, `assets/lore/perks_en.csv` -> `src/game/perk_table.h`
