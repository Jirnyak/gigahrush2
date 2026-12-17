# Аудит баланса ближнего боя, физики материалов и EN-аномалий (Волна 4B)

Дата: 2026-12-17. Роль: NEON-56.
Область правок: `data/weapons_melee.csv`, `data/materials.csv`, `assets/lore/anomalies_en.csv` и сгенерированные файлы `src/game/weapon_table.cpp`, `src/game/melee_count.h`, `src/world/materials.h`, `src/world/material_props.h`, `src/render/material_table.h`, `shaders/material_surface.glsl`.

## 1. Итоги волны (ДО и ПОСЛЕ)

| Объект | Изменения (ДО → ПОСЛЕ) | Сводка проверки |
|---|---|---|
| `data/weapons_melee.csv` | Пик `chainsaw`: `188.9 → 91.7` DPS (прочность `52 → 36`); `knife`: `41.2 → 58.8` DPS | 5 разведённых боевых ролей, 0 сломанных ассертов |
| `data/materials.csv` | `SLOP_SCORE`: `23.0 → 0.0`, длинные тире: `30.3% → 0.0%` | Все 89 материалов и 181 правило переходов на месте, 0 сдвигов тестовой прочности |
| `assets/lore/anomalies_en.csv` | `SLOP_SCORE`: `3.0 → 0.0`, `HARD_ERRORS`: `1 → 0` | Полный 1:1 паритет с `data/anomalies.csv` по 7 строкам |

Проверочные гейты пройдены чисто:
1. `lint_russian_slop.py --strict` для `data/materials.csv` и этого отчёта: `SLOP_SCORE=0.0`, `HARD_ERRORS=0`.
2. `lint_english_slop.py --strict` для `assets/lore/anomalies_en.csv`: `SLOP_SCORE=0.0`, `HARD_ERRORS=0`, `0` длинных тире, `0` мета-жаргона и калек.
3. `check_core_lock.cmake`: `GIGA_CORE_LOCK=PASS`.
4. `check_csv_columns.cmake`: `GIGA_CSV_COLUMNS=PASS`.
5. Двойной прогон `tools/gen_weapon_table.py` и `tools/gen_material_table.py` подтвердил 100% побайтную SHA-256 идемпотентность всех 6 сгенерированных файлов.

## 2. Баланс `data/weapons_melee.csv` (26 строк: кулак + 25 предметов)

Порог кулака `unarmed_melee().dmg == 3`, привязанный тестом `tests/game_test.cpp:2174`, сохранён без изменений. Мощность пролома стен считается в движке по формуле `carve_power_from_dmg(dmg) = min(512, 32 + dmg * 4)` (`src/game/combat.h:281`).

Проблема до правки:
1. Бензопила (`chainsaw`) выдавала `34 / 0.18 = 188.9` DPS при прочности `52`, затмевая и `tracked_zhernov` (`81.8` DPS, `14 кг`), и `sledgehammer` (`48.2` DPS).
2. Нож (`knife`) с `7` урона (`41.2` DPS, дальность `1.2 м`, `carve=60`) проигрывал любому другому оружию и с трудом вскрывал даже дерево или стекло.

Калибровка по 5 чётким боевым ролям:
1. **Быстрые клинки и кастеты (`knife`, `sharpened_file`, `brass_knuckles`, `bayonet`):** `58.8–66.7` DPS, быстрая пауза `0.17–0.26 с`, малый вес (`250–400 г`). Нож поднялся с `7` до `10` урона (`58.8` DPS, `1.4 м`, `carve=72` для уверенного реза штукатурки и дерева).
2. **Инструменты пролома и контроля (`crowbar`, `pipe_wrench`, `hammer`, `wrench`, `welding_slag_hammer`, `entrenching_spade`, `rubber_club`, `shock_baton`, `metal_chair`, `axe`, `heavy_bolt_cutter`, `liquidator_axe`):** лом (`crowbar`) даёт `32` урона (`61.5` DPS, `3.4 м`, `dur=150`, `kb=0.58`, `carve=160` под пролом ржавых переборок и гипса), `liquidator_axe` выходит на `48` урона (`64.9` DPS, `carve=224` под кирпич и асфальт), `rubber_club` и `shock_baton` держат фокус на отбрасывании (`kb=0.82/0.78`).
3. **Длинные древки контроля толпы (`rusty_rake`, `chain`, `rebar`, `rake_bayonet`, `liquidator_rake`, `fire_hook`):** дистанция `4.0–4.7 м`, радиус зацепа до `0.95 м`, `35.4–61.1` DPS. `rusty_rake` поднят с `28.8` до `35.4` DPS как стартовое древко, `fire_hook` дотянут до `29` урона и сильного отбрасывания (`0.60`).
4. **Тяжёлые сокрушители с окном наказания (`sledgehammer`, `tracked_zhernov`):** `sledgehammer` усилен с `54` до `64` урона (`1.08 с` откат, `59.3` DPS, `carve=288` выше бетона `256`, чтобы кувалда честно крошила бетонную стену с каждого удара); `tracked_zhernov` откалиброван до `140` урона (`1.60 с` откат, `87.5` DPS, `carve=512`, `dur=50`).
5. **Рискованная бензопила (`chainsaw`):** урон снижен с `34` до `22`, шаг вырос с `0.18 с` до `0.24 с` (`91.7` DPS вместо `188.9`), дистанция сжата с `2.6` до `2.4 м`, отбрасывание снижено до `0.18`, ресурс зубьев урезан до `36`. Пила остаётся лидером чистого урона в секунду, но не держит врага на расстоянии и сгорает за `8.6 с` непрерывного пиления.

## 3. Физика разрушения и чистота `data/materials.csv`

Проверены зависимости в `tests/game_test.cpp`, `tests/medium_test.cpp` и `tests/suite_destruct.inl`:
1. Пороги твёрдости `plaster=32`, `glass=96`, `rust=112`, `brick=224`, `asphalt=224`, `concrete=256`, `door_steel=384` и все 89 строк оставлены без изменений, чтобы не сдвигать физические тесты и пороги удара оболочек.
2. Пороги разрушения и рикошета согласованы с этажами: `plaster (32)` вскрывается любым ножом или ломом, `glass (96)` бьётся молотком (`carve=104`) и любым стволом калибром выше, `rust (112)` уверенно крошится сварочным молотком (`116`), ломом (`160`) или травится кислотой за `1.8 с` по `data/transitions.csv`. Рикошет пуль (`kRicochetMinHardness=128`) отскакивает от стали и бетона, но входит в гипс, стекло и ржавчину.
3. По `data/transitions.csv` подтверждена 100% кислотостойкость материалов поддонов и баков: `asphalt`, `plastic`, `rubber` и `glass` не имеют правил растворения от `acid` (при этом `rubber_floor` честно набухает и крошится за `6.5 с`, а `fuel`, `alcohol`, `napalm`, `methane` стабильно поддерживают правила горения и детонации).
4. Из колонки `note` во всех 89 строках `data/materials.csv` убраны 27 лишних длинных тире, снизив `SLOP_SCORE` с `23.0` до `0.0`.

## 4. Синхронизация `assets/lore/anomalies_en.csv`

Все 7 строк (`classic`, `wet`, `electric`, `meat`, `maronary`, `istotit`, `veretar`) синхронизированы 1:1 с обновлённой `data/anomalies.csv` по структуре, весам и числовым флагам (`weight`, `duration_pct`, `spawn_pct`, `seal_shift_s`).

В английских строках `effect_en` и `note_en`:
1. Убрано слово `spawn` в `meat` (давало `HARD_ERRORS=1` как игровой мета-жаргон) и сухие процентные скобки `(108%)`, `(115%)`, `(118%)`, `(82%)`, `(52%)`.
2. Уточнены сенсорные детали под стиль Darkwood и Half-Life 2: жгучий туман, конденсат на полу, запах сварки и залипающие реле, тёплая слизь по углам, чужая экипировка в руках и тёплый белый песок на месте исчезнувших людей.

## 5. Проверка идемпотентности кодогенерации (SHA-256)

Оба генератора запущены дважды подряд; хэши первого и второго прогонов совпали побайтно:

| Сгенерированный файл | SHA-256 (прогон 1 = прогон 2) |
|---|---|
| `src/game/weapon_table.cpp` | `037d28aa7e5e0bd89838acc842525254f3ab85b91102a116d835a7aa1fb38302` |
| `src/game/melee_count.h` | `f4b8f92d7e8530cf38b8fa697b2a8b2ba1121b33c034d4a36ed9bf26806827e7` |
| `src/world/materials.h` | `6f9b0f65d4adb36d86a3f074247d0d1951d84ef5e23cc30e2790bbf6fbe782f7` |
| `src/world/material_props.h` | `8b2782329a823ce058255c41b841540ff29b1021cfc464065b8c466b023bcc57` |
| `src/render/material_table.h` | `dc3c8fc13df3da24cf13699896e362675b02c9a5bf7e499c7f1e2997c1d1b26b` |
| `shaders/material_surface.glsl` | `223eccddb2077d405b4fdd7712e3737a0d09bde77e90ddf8050926f4722218aa` |
