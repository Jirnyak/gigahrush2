# HANDOFF ДЛЯ JIRNYAK / ВЕДУЩЕГО ЯДРА (2026-12-16) — 11 ГОТОВЫХ ВЕТОК `marko/core-*` + СТАТУС `main` (`6c72ea9c`)

> **ЧИТАТЬ ПЕРВЫМ ПРИ СТАРТЕ СЛЕДУЮЩЕЙ СЕССИИ ЯДРА.**
> Все 11 веток ниже выполнены строго по договору `AGENTS.md` п. 6 (`writer marko1olo open shell gen`): короткие тематические ветки поверх свежего `origin/main`, с замерами `code_map.py --core` / `--numbers`, `check_ladder` PASS, `check_row_law` PASS, `MSVC /W4 /WX` 0 warnings и честными SUT-тестами. Они **НЕ вливались в `main` напрямую** только ради сохранения зелёного `core_lock` на `main` — просим **лично отсмотреть, проверить по закону базиса и корректно внести в `main` своим squash-коммитом** (после чего удалить ветки).

---

## 1. Состояние `main` (`6c72ea9c`, `origin/main` == `marko/main`)

В `main` уже влиты и вычищены от брака стороннего роя (`Obvious`, 372 коммита) **11 чистых `open`/`shell`/`gen` траншей** (`core_lock PASS`, `ladder PASS`, `row_law PASS`, 0 правок `core`):
1. `528e840c` — чистка `boiler` (`source_rules` 559/559 PASS) + `NEON-17`: откат регрессии `Borshchevik`/`BLOOD_PLANT` (`Immobile`), `conscripts_doublebarrel → shot_doublebarrel`, оживлены все 15 мёртвых эффектов (`254/254`), 6 мёртвых условий (`115/115`), починены 25 битых строк и 2 дубля в `perks.csv`, выровнен `w_wear` на 36 профилях 9 старых этажей, добавлены наводки на 4 мини-игры в диалоги/реплики.
2. `f6cb988b` (`NEON-14B`) — закрыты все 3 UI/UX-косяка Q3 (0px overlap Памятки/меню, Zero-Clipping Настроек/Паузы/Верстака, подъём глухих теней спавна `15–24/255` при 0 лишних инструкций на TBDR), `GH2-0763` (`BottomLeft`), 4 поломанные раскладки плат мини-игр, **44 коллизии ID в Блокнете** (`cross_dups 44→0`) + готовый чертёж `П4б` ([NEON14B_UI_UX_RENDER_FIXES.md](design_audits/NEON14B_UI_UX_RENDER_FIXES.md)).
3. `cd5502a2` (`NEON-20`) — отбракован 21 битый WAV слота A3 (stride-скрежет Найквиста + свист 562 Гц), пережаты `shots/*.wav` (`−33.4%`, 16-bit PCM mono 48kHz), интегрированы 45 чистых SFX, вынесены 12 устаревших staged-дублей.
4. `b81f8399` (`NEON-19`) — перепечены 15 костюмов W2A5 с мёртвой UV на MakeHuman MPFB2 UV (`ratio_mean=1.000`, `8/8` golden `look_rules` PASS), развёрнуты 12 знаков от `uint8`-overflow, влиты 49 штампов лиц (`slot=0`).
5. `df90ae36` (`NEON-7`) — удалена последняя пустышка `lamp` из `flashlight.glb` (`0/131 PROP_POINTS` + жёсткий запрет `--socket` в `ingest_prop_glb.py`), заменены все 9 12-треугольных кубов-заглушек, влиты 15 AAA/hero-пропов (`24/24` слепой QA PASS), синхронизирован `ingest_body_glb.py` с выпрямленными руками `0d810281` (`judge_hands PASS`), `gen_mesh_pack ×2` (`190/255` слоёв, `157` мешей). Патч-фрагмент `data/props.csv` готов в [NEON7_3D_AUDIT_AND_INTEGRATION.md](design_audits/NEON7_3D_AUDIT_AND_INTEGRATION.md) (ждёт снятия заморозки `Ш3а`).
6. `572c03fb` (`NEON-18`) — починен `padic_gen.cpp:751` (`antourage`), вычищены все `24→0` `//` и `24→0` mid-stamp `clear_cell`, исправлены `vent_tower`, `cantina`, `clinic_lab`, `laundry`, `boiler`, `blame` (`source_rules` PASS).
7. `69d63701` (`NEON-21`) — `cantina` перенесена `10→19` (`cat.claimed(10)` P0), подключены 14 осиротевших контейнеров (`56/56`), вычищены 22 мёртвых слота крафта + подключены все 10 этажных лор-записок `note_*` (`167` источников, 0 эксплойтов).
8. `25a1e03a` (`NEON-23`) + `6c72ea9c` (`NEON-31`) — `cryo_vault` снесён и построен с нуля (`NO-GO → GO`: 160 ламп, 0 коллизий хабов, 3 яруса, 6 пандусов, герметичные крио-баки, `put_atom 155696→11232`) и подключён в игру как **20-й этаж `#20 Криосвод`** (+ фикс `bloknet_ui.cpp` для этажей `#16..#20`).
9. `b9e4ce10` (`NEON-22`) — математика всех 4 мини-игр доведена до `0%` неразрешимых и `0%` тривиальных на 14 000 сидах + TBDR-оптимизация `gpu_light_grid`, `raymarch_pass`, `verlet_pass`.
10. `e5e13356` (`NEON-27`) — честная Blender 5.2 переразвёртка 4 советских табличек (`terminal`, `electrical_shield`, `notice_board`, `medicine_cabinet`, ошибка аспекта `0.2–0.7%`) + восстановление всех 21 отбракованных WAV из легальных CC0-1.0 (`287/287` clean WAV, `>20 kHz = 0.00%`) + `gen_mesh_pack ×2`.
11. `035cfc21` (`NEON-37`) — 6 чётких RPG-архетипов перков (`253/254`, анти-имба калибровка на 25-перковых стеках), граф диалогов `254/254` достижимы с выходом (+4 узла `#16..#20`/Дары Шва/топоры, `+60` реплик `0` цифр), 25 фракционных лут-профилей новых этажей (`20/20`), `weapon_crate` пустых в `E0` `18%→0%`, фикс ваншотов `SCULPTURE`/`SBORKA`/`TONKAYA_TEN`.
12. `ef5c79cb` (`NEON-34`) + `caeb7bdd` (`NEON-35`) — глубокий рентген и переработка ВСЕХ 12 старых этажей (`khrushi`, `conduit`, `depot`, `collector`, `archive`, `hydroponics`, `infirmary`, `substation`, `bazaar`, `metro`, `reactor`, `slaughterhouse`): сняты смерти на спавне (`#9`/`#12`/`#15`), `put_atom` −55..−64% на `#-2`/`#15`, встроены новые контейнеры `NEON-21`, размурованы лифты/тайники, `24/24` `/W4 /WX` 0 warnings.
13. `4ef48fe0` (`NEON-36`) — диэгетический советский UX (0-аллокационный кэш крафта и Блокнета `O(N²)→O(1)`, 20-этажный паспорт в Журнале и досье лифта, 0px HUD для 99% нормы, фикс модала сброса) + 29 межэтажных детективных тредов (`20/20` этажей).
14. `31b07472` (`NEON-32` вердикт + P0-хотфикс) — перегенерирован `prop_table.cpp` ×2 (`BUG-01`: 116/118 пропов снова со своими мешами) + снята паразитная строка `smoke,air,always,,28` (`BUG-04`: фикс `medium_test`).

Полный критический геймдизайн-синтез: [GH2_MASTER_GAME_DESIGN_AND_RETENTION_SYNTHESIS_2026-12-16.md](design_audits/GH2_MASTER_GAME_DESIGN_AND_RETENTION_SYNTHESIS_2026-12-16.md).
В активной работе Волны 2 ещё 5 веток `marko/core-*` (`core-appearance-32-and-headgear`, `core-a1-mob-silhouettes`, `core-sound-pack-wiring`, `core-procedural-speech-grammar`, `core-procedural-bloknet-and-notes`) + P0-фикс `NEON-40` и шейдеры `NEON-39`.

---

## 2. Рекомендуемый порядок ревью и squash-слияния 11 веток `marko/core-*`

Все 11 веток уже запушены на `origin` (`Jirnyak/gigahrush2`) и `marko` (`marko1olo/gigahrush2`).

| № | Ветка | SHA | Суть и базис | Эффект на доску ядра (`code_map --core`) | Риски / пересечения при слиянии |
|---|---|---|---|---|---|
| **1** | `marko/core-build-pins-and-gates` | `ad119fca` | Пин `csv_columns` (`254→284`), фикс относительного `GIGA_ROOT` в `check_ladder.cmake`, `EnTT` в `INTERFACE_SYSTEM_INCLUDE_DIRECTORIES` (GCC 13/14/15), `tools/capture_showcase.py shell` (`Н4`). | `writers: 237→237`, `doors: +0` | Минимальный (3 файла). Лить первым! |
| **2** | `marko/core-trim-doors-and-writers` | `010046d9` | Единственный хозяин `Session`/`SessionBoard`, снос `SessionProgramHooks`, перенос хуков в `ProgramModule`, снос **10 подтверждённых мёртвых дверей ядра** (`−278` строк). | **`writers: 237 → 221` (−16! Потолок `240→221`, ниже старого `225`)**, **`doors: −7` на `nm`**. | Снимает весь «долг писателей» от 4 программ. Осторожно: также сносит `item_equip_role` (пересечение с №4 `sense-gas`). |
| **3** | `marko/core-purge-legacy` | `84c0ef5c` | Прямая директива владельца `Н2`: полный снос `min_samosbor` (`mobs.csv`, `gen_mob_table.py`, `MobDef::minSamosbor`, `samosbor_allows_kind`, `effCount`/`relaxed`, `floor_danger`, `floor_depth01`) и несистемного `src/game/rumour.{h,cpp}` (**−822 строки**). | **`modules: 220→219`, `doors: −6` на `nm`, `writers: +0`**. | Дельта проверок `game_test`: `−253 CHECK` (обновить пин `CMakeLists.txt:719`). |
| **4** | `marko/core-sense-gas` | `f21eab31` | Директива `Н5`: строго ТОЛЬКО газовый слот `FormRole::Sense` (без `sync_armour`), `ip4_gasmask` защищает в `toxic_gas` (не в жидкой `acid`), снос `item_equip_role`, +12 SUT `CHECK`. | **`writers: 237 → 234` (−3)**, `doors: −1`. | Трогает `damage.{h,cpp}`, `combat.cpp`, `equip.h`, `data/items.csv:197`. |
| **5** | `marko/core-sound-hooks` | `fce0dd6f` | `Q6 RFC-10+14+11`: `EventType::SamosborPhase` + сирены `SirenWarn`/`SirenActive`/`SirenSeal`, лифт (`LiftHum`/`LiftBell`), `DryFire` (по фронту без спама), `CrateOpen`, `ArmorHit`, `PlayerHurt`; снос ANSI-дубля `resolve_sound_dir` (`−23` строки, единый UTF-8/macOS `resolve_resource_dir`). +20 SUT `CHECK`. | **`writers: 237 → 234` (−3)**, `doors: +0`. | Трогает `damage.{h,cpp}` и `combat.{h,cpp}` (согласовать при слиянии с №4 и №9). |
| **6** | `marko/core-hermetic-doors` | `6e324d30` | `Q6 RFC-05+14`: ортогональный бит `kMaskHermetic = 1u<<2` (отвязано от `kMaskShield`), вытеснение среды полотном, проверка пробоин в `door_closed`, снятие пропуска `mechanism!=0` в `samosbor.cpp` (открытая створка лифта больше не «запечатана»). `verify_hermetic.exe: 26/26 PASS`. | `writers: +0`, `doors: +0`. | Трогает `samosbor.cpp`, `door.{h,cpp}`, `app_save_bridge.cpp`, `CMakeLists.txt:719` (`+26 CHECK`). |
| **7** | `marko/core-spawn-safety` | `1df6198a` | `Q6 RFC-06`: exclusion-радиус мобов `9` кл. от 4 хабов и `8` кл. от живых тел `NpcRef`. Живой SUT: `Reactor f-2 badHub 39→0`, `Padic f4 29→0`, `live 12→0`. | `writers: +0`, `doors: +0`. | 3 файла (`mob_spawn.{h,cpp}`, `game_test.cpp`); пин `CMakeLists.txt` НЕ сдвинут. |
| **8** | `marko/core-quests-stock` | `561fffe0` | `Q6 RFC-09`: ортогональный источник `stock` без смены запертой шапки `data/quests.csv`, извлечение предмета из `conditions.csv` (`bag:self:<item>:<n>`), +7 живых квестов `GH2-0302..0310`, +9 SUT `CHECK`. | `writers: +0`, `doors: +0`. | Изолирован (`desire.cpp`, `conversation.cpp`, `gen_quest_table.py`, `quests.csv`, `conditions.csv`). |
| **9** | `marko/core-decoy-throw` | `89bbb983` | `Q7 RFC-18`: `proj_type=lob` + `noise_can`, публикация `SoundRow::CanClatter → NoiseSource::Decoy` строго по физике материала (`0` имён контента в C++), моб уходит в `SteerRank::Noise`, +8 SUT `CHECK`. | `writers: +0`, `doors: +0`. | Трогает `combat.cpp`, `impact.cpp`, `weapons_ranged.csv`. |
| **10** | `marko/core-combat-ux-fixes` | `37aac6ae` | `RFC-16` (`kConvMaxOptions 16→24`), `RFC-13` (самооборона через `Offence::retaliatory` в `damage.cpp`/`witness.cpp`), `RFC-21` (дроп `Rigid`/`Sense` в `loot.cpp:119`), `RFC-15` (Win32 `SDL_ShowSimpleMessageBox` на 10 `return 1` в `main.cpp`), +13 SUT `CHECK`. | `writers: +0`, `doors: +0`. | Трогает `damage.{h,cpp}` и `main.cpp` (согласовать при слиянии с №4 и №5). |
| **11** | `marko/core-u16-ids` | `1c66fb0f` | Расширение `PerkId`, `EffectId`, `CondId`, `CondAtom::arg`, `DialogueId` и `InvUiRequest::slot` с `u8` до `u16`, бамп `kSaveVersion 50→51`, `kFloorFileVersion 26→27`. Проба 257 перков + `arg=256`: `PASS`. | `writers: +0`, `doors: +0`. | Лучше лить последним после №8 (меняет генерируемые таблицы и версии сейва). |

---

## 3. Точки пересечения между ветками (чтобы сэкономить время на мерже)

1. **`CMakeLists.txt:719` (пин числа `CHECK` в `game_test`):** каждая ветка со своими SUT-тестами двигала пин от базы `84066` независимо (`purge-legacy`: `−253`, `sense-gas`: `+12`, `sound-hooks`: `+20`, `hermetic-doors`: `+26`, `quests-stock`: `+9`, `decoy-throw`: `+8`, `combat-ux-fixes`: `+13`). После вливания выбранного набора веток достаточно 1 раз прогнать `game_test` и поставить точный итоговый пин.
2. **`src/game/damage.{h,cpp}` и `src/game/combat.{h,cpp}`:** пересекаются ветки №4 (`sense-gas`), №5 (`sound-hooks`), №9 (`decoy-throw`), №10 (`combat-ux-fixes`) — правки в разных функциях/строках, но `damage.cpp` и `combat.cpp` потребуют ручного `git merge` / ребейза по очереди.
3. **`src/game/equip.h` (`item_equip_role`):** сносится в №2 (`trim-doors-and-writers`) и в №4 (`sense-gas`) — при вливании №2 первым, из №4 просто пропускается ханк удаления.
4. **Что ждёт твоей очереди (`П3 Ш3а → П4а`):**
   - После снятия заморозки `data/props.csv` — готовы строки 10 новых AAA-пропов (`NEON-7`).
   - После `П4а` — готов чертёж `П4б` (`ui_layers.{h,cpp}` + шов `Б26` от `NEON-14B`).
   - После вливания №5 (`sound-hooks`) — готовы 65 новых чистых WAV и [Docs/staged/audio_wav/data_sounds_draft.csv](staged/audio_wav/data_sounds_draft.csv) для подключения в `data/sounds.csv`.

---

## 4. Прозрачное партнёрское предупреждение по будущим точечным правкам ядра

Мы не стоим и продолжаем качать визуал, этажи, UX и контент к Steam. Если по пути сильная, проверенная фича (например, интеграция 10 3D-силуэтов мобов `A1_MOB_PACK`, 3D-головные уборы CC0 или подъём `kMaxCandidates 16→32` в `appearance.cpp:16` под 4 уже перепечённых MakeHuman-костюма) упрётся в мелкий ядровый потолок, мы **честно, минимально и проверяемо** закроем её (с замерами `code_map.py --core`, `ladder`/`row_law`/`source_rules` PASS, `MSVC /W4 /WX` 0 warnings и честными SUT-тестами), чтобы не простаивать в ожидании.
По умолчанию подаём такие правки чистыми ветками `marko/core-*` (как все 11 веток выше), чтобы ты мог их быстро просмотреть и корректно внести в ядро; если критический блокер зависнет без ревью, будем честно предупреждать до вливания, без скрытых обходов и с полным пакетом доказательств.
