# STAND — журнал стендов и проверок

Копилка всех стендов, верификаций и проверок проекта. Правило: каждая проверка получает запись с датой, коммитом (HEAD), что проверялось, чем и результатом. Обновляется агентами и писателем. Проверка, которой нет здесь, формально не считалась.

## Как читать

- **HEAD** — SHA, на котором выполнялась проверка (короткий).
- **Гейт source-rules** — локальный текстовый гейт `cmake -DGIGA_ROOT=$PWD -P tools/check_source_rules.cmake` из `.github/workflows/source-rules.yml`. GitHub Actions мёртв (биллинг-лок, workflow никогда не стартует) — гейт заменяет CI и обязателен перед каждым squash-мёржем в main.
- **Полная сборка / game_test** — требует хост с Vulkan + SDL3 + glslc; в песочнице недоступна. Такие проверки помечены ⏳ и должны быть закрыты при первой сборке на хосте с SDK.

---

## 2026-12-16 — конвейер слияния 11 веток marko/core-* + PR #23

- **HEAD:** финальный `a83991f` (feat(network): padic ведёт сеть по форме Б24/Р10, PR #23).
- **Что:** локальный гейт source-rules на каждом из 12 слитых деревьев (11 веток + финальный main).
- **Результат:** PASS ×12; финальный прогон `files_scanned=562`. SHA всех 11 веток совпали с HANDOFF до слияния.
- **Ограничение:** без компилятора — сборка и game_test не шли.

## 2026-12-16 — содержательная сверка слияний перед сносом веток

- **HEAD:** `a83991f`.
- **Что:** греп-проверки спорных пересечений на итоговом main: обе тестовые функции в `tests/suite_noise.inl` (test_sound_hooks + test_noise_decoy_throw_distracts); retaliatory-логика в `src/game/damage.{cpp,h}`; u16 CondId + kNoCond=0xFFFF + kCondCount=116 в `src/game/condition_table.h`; колонка `min_samosbor` отсутствует в `data/mobs.csv` при сохранённом балансе NEON-37.
- **Результат:** все ключевые решения писателя подтверждены в main.

## 2026-12-16 — страхование и снос веток marko/core-*

- **Что:** перед `git push origin --delete` на каждую ветку поставлен тег-страховка `keep-marko-<имя>` на tip-SHA ( squash-слияние не оставляет исходные коммиты в main; после удаления ссылки коммиты восстановимы только по тегу). 11 тегов + 12-й `keep-marko-core-hands` (77fbe1d). Ветки marko/core-* удалены с origin (0 осталось).
- **core-hands:** единственная ветка вне HANDOFF-списка. Тщательно проверена и НЕ слита: её фикс писателя (straighten four arm meshes) уже в main через PR #22 (`0d81028`), а регенерация таблиц мешей устарела (main трижды пересобирал меш-пак после: NEON-19, NEON-7, NEON-27 — конфликты в 6 генератах подтвердили). Удалена, содержимое доступно по тегу `keep-marko-core-hands`.

## 2026-12-16 — сверка с marko1olo/gigahrush2 (параллельное репо писателя)
- **Что:** подключён второй remote `marko`; его main `9a7fc5d0` (NEON-39, tiered light priority) проверен на вхождение в наш main — `git merge-base --is-ancestor`: **полностью внутри**, `git cherry` = 0 не-эквивалентных коммитов. Вся его пачка (20 этажей, 190 слоёв атласа, 287 WAV, 11 веток core-*) у нас.
- **Ветки fix-z-axis-hardcodes (505 комм.) и light-vis-wip (625 комм.):** tips от 12.08 и 19.08.2026 — старые WIP-ветки четырёхмесячной давности от древнего корня `387212eb` (несвязанная история, −500k строк). НЕ к слиянию; это его локальные эксперименты, содержимое доступно через remote `marko`.
- **Слово Матвея (10:14–10:16):** ждёт от нас сдачу «Неонов Волны 2 (32..37)»; предупредил, что будет минимально и проверяемо залезать в ядро при упоре в потолки (kMaxCandidates 16→32, подключение 3D-мобов) — с замерами code_map --core, /W4 /WX, judge_hands PASS.
- **Риск коллизий:** его будущие ядерные правки могут пересечься с нашими четырьмя рабочими ветками (ai.cpp — Б28, npc_pool.h — NPC-пул, samosbor.h — Б27). При его следующих пушах — сверять затронутые файлы до слияния.

## 2026-12-16 — верификация S28 грепом (пачка 7 «Обвязка», ветка docs/pack7-obvyazka)

- **HEAD:** 8789ce0 (main).
- **Что:** греп по `src/` — что искали: `cut_link` / `JointLink` / `sever`.
- **Нашли:** `console.cpp:815–862` (`cmd_cut_link`: ближайший линк в радиусе 5 м, будит обе стороны `rigid_wake_body` до разруба, затем `destroy` линка), `prop_system.cpp:414` (`severedLinks`), `antourage.h:90` (FallClock, «severed THIS frame»).
- **Результат:** PASS — расчленение действительно `destroy` JointLink одной дверью `cut_link`; JointLink — отдельная сущность-стык (`sim/rigid`), в `sim/anchor.h` его нет (якорь — моторное крепление к узлу носителя); в подвесном режиме `b = entt::null`, линк и есть подвес. Решение S28 подтверждено в коде.

## 2026-12-16 — Б28 этап 1: IntentId → глаголы (ветка feat/b28-stage1-verbs)

- **HEAD ветки:** `1c3a6e8` (после ребейза на `b2dff99` — коммит миграции `ec4421e`).
- **Что:** verbs.csv + 7 колонок (target, steer, base/urgent/threat веса, mem_ttl_s, speech_group), глаголы-модуляции safety/combat/flee, modules.csv (мозг NPC — uint8-ключ таблицы черт, фракция чертами не занимается); score_intents → score_verbs по таблице; MemoryTrace kind 5 битов со сжатым strength; снос IntentId (speech, HUD, тесты).
- **Паритет:** дамп скоринга 42 блока байт-в-байт равен базе до сноса (md5 b9791508), после сноса — равен по именам глаголов; AI-шим 9589 CHECK / 0 FAIL.
- **Полный game_test (g++, -O0):** 11 предсуществующих FAIL (noise ×7 decoy, sborka, antourage, saveload 2238/2265), оба прогона обрываются на одной entt-ассерте «Set does not contain entity» — наборы ветки и чистой базы `2a48413` совпали бит-в-бит.
- **Фикс по ходу:** brain-байт в writer'е пула (npc_pool.cpp) без синхронной копии констант в save.cpp (валидатор/remap: 623/111 vs факт 624/112) — 18 ложных FAIL saveload; константы синхронизированы, миграция v51→v53 дописывает нулевой мозг.
- **Гейты:** `GIGA_SOURCE_RULES=PASS files_scanned=563`; `GIGA_TABLES_FRESH=PASS generators=32 files_compared=526` (после чистки комментариев по канону и регенерации таблиц).

## 2026-12-16 — S33: ацикличность графа ступеней (ladder.md §6, блок ladder-acyclic)

- **HEAD:** 25f1fab.
- **Что:** `python3 tools/check_ladder_acyclic.py` (ctest ladder_acyclic).
- **Результат:** PASS rungs=15 edges=21; мутации: циклы L1↔L2 / B→T→K→B / M↔S / петля T:T красные, висячая ссылка и рассинхрон с LADDER_CLASSES красные.

## 2026-12-16 — свод вечерних решений владельца в core-closure.md (ЖГ1–ЖГ4 + два закона)

- **HEAD:** 3593997 (main, после PR #29).
- **Что:** в `markoaudit/plans/core-closure.md` новый раздел «0б. Решения владельца 2026-12-16 (вечер)»: ЖГ1 — смерть это РЕЖИМЫ (Iron Man / загрузка / воплощение в случайного жителя макропопа, выбор в создании персонажа, XP/сейв — режим-агностично); ЖГ2 — каталог этажей без предела, 8 стартовых модулей = клепание контента, не архитектура; ЖГ3 — портреты: уникальные у ключевых + пулы по профессии/фракции; ЖГ4 — приоритет после мёржа волны: шутер-геймфил (G4+Б19). Плюс два закона: **«ИГРОК == NPC»** (одна система потребностей — ресурсы в анкете у каждого, отдельной системы игрока нет и не заводить) и **«GitHub Actions не используется и не считается»** (единственный гейт — локальный source-rules + ctest на хосте с SDK; сигналы check_run/check_suite игнорируются; дополняет §90.1 problems.md, где пауза «по биллингу с возвратом»).
- **Нумерация ЖГ1–ЖГ4** — чтобы не путать с гейтами Г1–Г14 из §2 core-closure.md (коллизия имён поймана при записи).
- **Противоречий с существующими решениями не найдено:** ЖГ1 не отменяет Б16 (цикл забега) — режимы его параметризуют; ЖГ2 снимает потолок EA-каталога из ROADMAP; «игрок == NPC» согласуется с Б14/З11 (embody) и needs u16.
- **Гейт:** правки только в Docs/markoaudit — source-rules не задет (прогон PASS на bc52e2f, files_scanned=565).

## 2026-12-16 — Б28 этап 1: глагольная модель в main (PR #31, d8781300)

- **HEAD:** d8781300 (main, после PR #31).
- **Что проверялось:** подтверждение слияния Б28 и независимый локальный гейт после сноса IntentId.
- **Результат:** `GIGA_SOURCE_RULES=PASS files_scanned=566` (+1 файл: verbs-модуль). Независимо от воркера подтверждено: verbs.csv 26 глаголов × 20 колонок (7 новых: target, steer, base/urgent/threat_w_e3, mem_ttl_s, speech_group), IntentId снесён (speech, HUD, тесты), modules.csv ключует мозг NPC uint8-модулем, faction_assault удалён, MemoryTrace kind 5 бит, HUD top-N, kVerbNone=255.
- **Паритет (доказательство воркера, th_QoVaiGrI):** дамп скоринга 42 блока байт-в-байт равен базе до сноса (md5 b9791508); после сноса равен по именам. AI-шим 9589 CHECK/0 FAIL; миграционный зонд сейва 0 FAIL. game_test: 11 FAIL — предсуществующие, набор построчно равен чистой базе 2a48413 (todo_qWhlXE4A).
- **Save:** версия 53 (52 из Б27 + байт мозга Б28); kSaveVersion растёт тем же коммитом, что формат.

## 2026-12-16 — верификация слияний #33–#36 (docs: лут/опыт, макропоп, экспорт знаний, зеркала OD-1)

- **HEAD:** `9620fe2` (main после PR #36); все четыре SHA дополнительно проверены как предки свежего `e6b897a` (main после #38).
- **Что:** каждое слияние верифицировано `git log` + `git merge-base --is-ancestor` на origin/main: #33 `a9a505e` (docs лут: долг без награды, опыт за сделанное, бюджет этажа в макропопе), #34 `5c65b50` (макропоп течёт между этажами — уточнение), #35 `a0fd059` (экспорт планов, аудитов и сводок из рабочей области), #36 `9620fe2` (зеркала OD-1 — спека v16, touch-points, аудит ядра).
- **Результат:** все четыре — предки main, SHA совпадают с ожидаемыми.

## 2026-12-16 — верификация слияния #38 (Б14/З11: снос легаси-заселения)

- **HEAD:** `e6b897a` (main после PR #38, поверх `9620fe2`).
- **Что:** `e6b897a` — tip origin/main, подтверждён `git log`; замена жива — `arrive_settle` присутствует в `app_save_bridge.cpp` и `app_floor_setup.cpp`.
- **Гейт (моя проверка):** локальный `GIGA_SOURCE_RULES=PASS files_scanned=566` на `e6b897a`.
- **ctest (отчёт воркера, не моя проверка):** 81632 проверок, 6 известных базовых отказов — по отчёту владельцу воркера Б14.

## 2026-12-16 — греп «мёртвого дыхания» легаси-заселения на свежем main (шаг 6 Б14)

- **HEAD:** `e6b897a`.
- **Чем:** `grep -rnE` по `src/`, `tools/`, `data/` — паттерн шага 6 из карты сноса (art_EQWbeXMw) плюс доп. слова: exclusion-радиусы 9/8, `economy_band`, `effCount`, `desire_on_death`, `floorMask`, `spawnWeightX10`.
- **Нашлось (живое):**
  - `count_layer_mobs` — остаётся, не мусор: декл. `mob_spawn.h:39`, опр. `mob_spawn.cpp:195`, потребитель — debug-оверлей `app_debug_overlay.cpp:633`.
  - `economy_band` — жив, по решению владельца (В4) сносится отдельным шагом, вне Б14: опр. `item_table.cpp:6356`, потребители `economy.cpp:78`, `loot_roll.cpp:170`, `app_debug_overlay.cpp:380`, декл. `item_table.h:194`, генерат `gen_item_table.py:503,519`.
  - Один реальный труп — доккомментарий: `tools/gen_mob_table.py:66,70` (`fixed_nonzero`) всё ещё ссылается на снесённые `MobDef::spawnWeightX10` и `mob_spawn.cpp:162`. Мелкая правка кода генерата — вне этой docs-ветки, на слове владельца по Б14.
- **Чисто (0 упоминаний в коде/данных):** `spawn_floor_mobs`, `refresh_floor_mobs`, `despawn_layer_mobs`, `anchor_for_floor`, `FloorBit`, `floorMask`, `spawnWeightX10` (код), `mob_count_for_floor`, `mob_level_for_floor`, `samosbor_fog_roster`, `min_samosbor` (код + данные), `samosbor_allows_kind`, `effCount`, `desire_on_death`, exclusion-радиусы 9/8. Летописные упоминания — только надгробные комментарии `mob_spawn.h:28`, `mob_spawn.cpp:24-25`, `mob_table.h:38-39`, `app_floor_setup.cpp:102` («снесено Б14/З11»), это не код.
- **Результат:** шаг 6 Б14 — PASS; два живых остатка ожидаемы (`count_layer_mobs` — потребитель, `economy_band` — В4), труп-комментарий один.

## 2026-12-16 — Windows SDK Release сборка, Лестница S33, 4 бинарных ctest и живой RTX 3060 стенд (`NEON-46`, ветка `marko/core-ladder-and-sdk-green` от `5a90985b`)

- **Стенд:** Windows 11 x64, MSVC 19.44.35228.0 (`cl.exe /O2 /Ob2 /DNDEBUG`), Ninja, Vulkan SDK 1.4.350, NVIDIA GeForce RTX 3060 Laptop GPU (6 GiB VRAM).
- **HEAD базы:** `5a90985b` (все 11 веток `marko/core-*`, PR #23–#39: `Б24/Б27/Б28/З11/NPC-пул/Б6/Б14`, `NEON-39/40/43`).
- **Починено в ветке для зелёной сборки, Лестницы S33 и 0 failures:**
  - Лестница S33 (6 нарушений → 0, `tools/ladder_ledger.txt` не рос): вынесен лист `src/game/trigger_row.h` (`T`, глубина 1), `tools/gen_trigger_table.py` → `src/game/trigger_table.h` (`T`, глубина 13 → 2), убран обратный `#include "game/needs.h"` из `src/game/demand.cpp`, зарегистрированы `npc_pool_wire` (`P`) и `trigger_row` (`T`) в `tools/ladder_rungs.txt`.
  - Компиляция и предупреждения (`src/` → 0 warnings MSVC `/W4`): `src/game/samosbor.cpp:47` (`samosbor_wave` выведен из анонимного `namespace`, `C2668`), `src/app/main.cpp:1732` (восстановлена скобка `{` блока самосбора Б27), `src/app/app_save_bridge.cpp:244` (`#include "game/trigger.h"` + `game::kTriggerJournalMax`), 11 × `C4244` (`antourage.cpp` ×9, `npc_pool.h:92`, `trigger.cpp:339`).
  - Пойманные и закрытые баги ядра в `game_test`: `src/game/npc_pool.h:130` (`kNpcChunkCount = 20 - 12 = 8` → `1u << 8 = 256` + `static_assert`, чинит краш OOB `0xC0000005` на `macrosim` 40k), `src/game/needs.cpp:318` (`needs_satisfy(kVerbToilet)` затирал `relieve_needs` старым `v`), `src/game/xp.cpp:48` (синхронизация `pool.rpg(ref->id) = *sheet` после удаления `maxHp_`), `src/game/antourage/antourage.cpp:276` (масштаб `outlets` от `budget` для zero-g), 7 устаревших проверок в `tests/suite_*.inl` после Б27/Б28/PR#39/NEON-43; пины в `CMakeLists.txt`: `game_test` `84167 → 83802` (`0 failures`), `csv_columns` `30/42 columns=284 live=229 → 30/45 columns=285 live=230`.
- **4 бинарных ctest (последовательно, 0 failures):**
  - `world_test`: **PASS** (`16310/16310 checks passed`)
  - `verlet_test`: **PASS** (`125/125 checks passed`)
  - `medium_test`: **PASS** (`4352/4352 checks passed`, `BUG-04` закрыт)
  - `game_test`: **PASS** (`83802 checks, 0 failures`, `BUG-05`/`BUG-06` закрыты)
- **Структурные гейты и прибор:**
  - `GIGA_LADDER=PASS files=500 modules=228 wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 board=off writers=218/221`
  - `GIGA_LADDER_ACYCLIC=PASS rungs=15 edges=21`
  - `GIGA_ROW_LAW=PASS structs=41 contours=42`
  - `GIGA_CSV_COLUMNS=PASS covered=30/45 columns=285 live=230 gen=45 writeonly=2 dead=8`
  - `GIGA_TABLES_FRESH=PASS generators=33 files_compared=531 headers=51` (`BUG-01` закрыт)
  - `GIGA_SOURCE_RULES=PASS files_scanned=569`
  - `code_map --numbers`: `GIGA_BOARD link=off-nm writers=218`
  - `core_lock`: красен только по строке писателя `marko1olo` для файлов класса `core` (норма для ветки `marko/core-*` на ревью ведущему).
- **Живой прогон RTX 3060 (`--frames 150 --prof --shot`, 9 этажей + `#20 --lift 6`):**
  - Все 9 этажей (`#6, #7, #16, #17, #18, #19, #20, #5, #-2`) и `#20 → #6` завершились с `exit=0`, `0` переполнений `rb window > 8192` (`BUG-02` закрыт), `0` отбросов `dyn bucket capped` (было `646` на `#-2`, `61` на `#16`), `0` `lightvis overflow`, `0` дропов GPU-таймера.
  - `#16 Клиника-Лаб`: CPU median `70.49 ms → 4.484 ms`, GPU frame `18.95 ms → 3.315 ms`, источников `1261 → 89`, ящиков `0 → 25`, интеракторов `1 → 54`.
  - `#18`/`#19` на кадре 150: `104/104 HP` (урон на спавне `−56`/`−30 HP` ушёл, `BUG-07` по урону закрыт).
  - Визуальная приёмка 9 PNG слепым критиком (`Docs/design_audits/NEON46_SDK_VERIFICATION_AND_LADDER_FIX.md`): `#5` `GO (8/10)`, `#6/#17/#20/#-2` `WARN`, `#7/#16/#18/#19` `NO-GO` (остался void на `#7`, пустые стартовые ракурсы `#16/#18/#19/#-2`, потолочные чёрные нити проводов на `#16/#18`, ступенчатый пол `#18`, кромки и дизеринг на `#17`).

## ⏳ Открытые проверки (ждут хоста с SDK)

| Проверка | Контекст | Примечание |
|---|---|---|
| Пин CHECK 84167 | CMakeLists.txt, сведён арифметически при 12 слияниях | ✅ ЗАКРЫТ 16.12 (`NEON-46`, ветка `marko/core-ladder-and-sdk-green`): фактический прогон `game_test` = `83802 checks, 0 failures`; пин обновлён |
| Полная сборка + game_test | после 12 слияний (a83991f) и #23–#39 | ✅ ЗАКРЫТ 16.12 (`NEON-46`): Release MSVC + Vulkan 1.4.350 + SDL3; `world_test` 16310/16310, `verlet_test` 125/125, `medium_test` 4352/4352, `game_test` 83802/83802 (0 failures) |
| Формат сейва v51, needs 16 Б, u16-фикспоинт 0..100% | ветка feat/npcpool-hot-arena-demand (#39) | ✅ ЗАКРЫТ 16.12 (`NEON-46`): `suite_npcpool` и `suite_saveload` зелёные после фикса `kNpcChunkCount` (`8 → 256`) и `needs_satisfy(kVerbToilet)` |
| Паритет скоринга IntentId → verbs.csv | ветка feat/b28-stage1-verbs (в работе) | ✅ ЗАКРЫТ 16.12: дамп байт-в-байт равен базе (md5 b9791508) до сноса; после сноса — 42/42 блока по именам; запись выше |
| Греп «мёртвого дыхания» легаси-заселения | ветка refactor/b14-legacy-settle-purge (в работе) | ✅ ЗАКРЫТ 16.12: PR #38 слит (`e6b897a`), греп на свежем main чист — запись выше |
| Триггерный каркас: сирены на навесах, самосбор от floorSeed | ветка feat/b27-trigger-framework (#25) | ✅ ЗАКРЫТ 16.12 (`NEON-46`): сборка + `suite_samosbor*` и `suite_chronicle` зелёные после фикса `samosbor_wave`, скобки в `main.cpp`, `trigger_row.h` |
| Я4б: живой прогон кадра/якоря | решения пачки 7 «Обвязка» (S28, Б25) | ✅ ЗАКРЫТ 16.12 (`NEON-46`): живой RTX 3060 прогон 9 этажей (`--frames 150 --shot`) + `#20 → #6`, 0 крашей, все тела с якорями стоят на полу |

---

*Ведётся агентами Obvious. Последнее обновление: 2026-12-16.*
