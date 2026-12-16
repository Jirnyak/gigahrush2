# ВОЛНА 1 · СЛОТ Q4 — qa-steam-packaging (T2-MED, READ-ONLY)

База: `origin/main` `856e88a` (2026-12-16). Режим: READ-ONLY — `src/` и `data/` не тронуты,
отчёты и один RFC-документ в `Docs/`. Тикеты GH2-0956..0959, 0967, 0998, 0999.

Все числа ниже сняты в этой сессии на дереве `856e88a`, если не сказано иное. Среда слота —
Linux-песочница без MSVC/Vulkan-GPU: чист-room прогон Windows-бинарника невозможен физически,
поэтому GH2-0956..0959 сданы статической проверкой дерева с `[файл:строка]`; каждая строка,
требующая живого Windows-прогона, помечена `[WIN]` — это остаток, не вердикт.

---

## БЛОКЕР ВОЛНЫ (найден до тикетов): в `main` закоммичены конфликт-маркеры

**`git grep -l '<<<<<<<'` на `856e88a` → 3 файла:**
- `src/game/program_table.h` — 11 маркеров (`<<<<<<< HEAD` / `=======` / `>>>>>>> origin/swarm/programs-all`);
- `src/game/program_modules.h` — 2 маркера;
- `assets/fonts/JetBrainsMono-Regular.ttf` — **ложное срабатывание**: байт-последовательность
  `3c fd e4 3c…` внутри бинарных данных шрифта, не маркер (проверено контекстом по смещению 190363).

Источник: merge-коммит `7c58da9` («Merge swarm/programs-all», родители `35fa7e2` + `a9e3e99`)
закоммитил неразрешённый конфликт. **Оба родителя чисты** (`git show <sha>:… | grep -c '<<<<<<<'` → 0/0) —
маркеры появились только в самом merge. Следствие: **`giga_game` не собирается на HEAD**, значит
clean-room установка (GH2-0956) и любой замер exe невозможны до починки.

**Проверенное лечение (в temp-клоне `/tmp/gh2gen`, репо не тронут):** оба файла — GENERATED
(`tools/gen_program_table.py` из `data/programs.csv` + `data/program_<module>.csv`). Прогон
генератора **дважды** даёт чистые заголовки, sha256 повторного прогона совпал:
`program_table.h` `c224cacf…`, `program_modules.h` `532b7f0a…`, и оба **байт-в-байт равны**
стороне `a9e3e99` (`git diff a9e3e99 -- <файлы>` пуст). Правка — одна команда, ядро не трогает,
но файлы класса `gen`/`core`-производное — слоту Q4 запрещены. **RFC-25 (ниже).**

**ОБНОВЛЕНИЕ 2026-12-16, закрывающее RFC-25:** пока слот работал, в `main` прилетел
`857b633` («fix(core): resolve conflict markers in program tables — regen via
tools/gen_program_table.py») — чужой слот починил тем же способом. На новом HEAD
(`4e2bb3a` + отчёт `13be0f7`) `git grep '<<<<<<<' -- src/game/` пуст. RFC-25 снят:
блокер волны закрыт, чист-room прогон (GH2-0956) снова осмыслен.

---

## GH2-0956 — Clean-room установка (READ-ONLY, статика + блокер)

**VERDICT: BLOCKED (блокер выше), статика упаковки PASS.**

Проверено чтением `cmake/GigaPackaging.cmake` и `Docs/STEAM_RELEASE_AUDIT_2026-12-15.md`:
- `-DGIGA_RELEASE_PACKAGE=ON` включает install-правила, `.rc` и WIN32-подсистему
  (`GigaPackaging.cmake:70-107`); `-DGIGA_BUNDLE_CRT=ON` кладёт MSVC CRT (`:164-167` +
  `InstallRequiredSystemLibraries`) — команда чист-room прогона из аудита §3 корректна.
- `bitmask_stand.comp.spv` исключается из релиза фильтром `:119-126` — подтверждено
  (`GIGA_RELEASE_PACKAGE AND _giga_pkg_spv_files` → `list(FILTER … EXCLUDE)`).
- Все ресурсные резолверы идут от `SDL_GetBasePath()` (`app_paths.cpp:403-437`,
  `material_textures.cpp:101-133`, `imgui_layer.cpp:323-325`, `bloknet_ui.cpp:413`,
  `audio_system.cpp:73-85`) — обращений к `C:\gigahrush2` в коде нет.
- `[WIN]` Сам прогон `--shot` из `%TEMP%` без env — только на Windows-машине; на HEAD
  бессмыслен до снятия блокера (не соберётся).

## GH2-0957 — Кириллический путь установки (READ-ONLY, статика)

**VERDICT: PASS (статически), `[WIN]` прогон остаётся.**

Цепочка UTF-8 на Windows проверена по коду:
- `fopen_utf8` → `utf8_to_wide` (`MB_ERR_INVALID_CHARS`, фолбэк на ACP) → `_wfopen`
  (`app_paths.cpp:46-70, 380-390`) — не ANSI-`fopen`.
- `fs_path_from_utf8` → `std::filesystem::path(std::wstring)` (`app_paths.cpp:372-378`) —
  `create_directories`/`is_directory` идут по wide-пути.
- Манифест `.rc` несёт `activeCodePage=UTF-8` (`assets/gigahrush2.rc`, блок
  `<windowsSettings>`) — ACP-фолбэк корректен и для legacy-входов.
- KTX2: `ktxFOpenUTF8` (аудит, `ktx-src/lib/texture.c:412`); `BodyAtlas::init` деградирует
  до 1×1 заглушки, если файл не прочитан (`material_textures.cpp:1093`).
- Сейвы: `SDL_GetPrefPath("TenevikGames","gigahrush2")` (`main.cpp:331`) — путь
  `%APPDATA%`, от имени установки не зависит.
- `GIGA_SOUND_DIR` читается **ANSI** `std::getenv` (`audio_system.cpp:76`) — известный
  дефект аудита (Finding #3), на кириллическом пути установки не стреляет (env пуст),
  но стреляет при задании env кириллицей. Остатся за линией звука (владелец `src/audio/`).

## GH2-0958 — Read-only папка установки (READ-ONLY, статика)

**VERDICT: PASS (статически), `[WIN]` прогон остаётся.**

Полная карта записей рантайма (все — от `prefDir`/`saveDir`, ни одна — в каталог exe):
- `AppPaths` (`app_paths.h:18-42`): сейвы `saveDir/slotN/...`, `lightvis/` → `saveDir`
  (`app_paths.cpp:314`), `logs/`, `gigahrush2.keys`, `gigahrush2.ui`, `soak_log.txt`,
  `prof` и `crash.log` → `prefDir` (`app_paths.cpp:321-343`).
- `resolve_paths` (`app_paths.cpp:216-266`): CLI → `GIGA_PREF_DIR` → `SDL_GetPrefPath` →
  `GIGA_SAVE_DIR` → CWD; каждый кандидат проходит `probe_dir_writable` (`:140-156`,
  пробный файл + удаление). На read-only установке `SDL_GetPrefPath`-ветка указывает в
  `%APPDATA%` — пишется туда, каталог установки не трогается.
- Нюанс `--shot`: при `shotPath != nullptr` `sdlPref` не запрашивается вовсе
  (`main.cpp:328-334`), пути падают на CWD-фолбэк — прибор `--shot` пишет PNG по своему
  явному пути, а не в prefDir. Для чист-room прогона из read-only каталога это значит:
  `--shot` с явным путём вне установки проходит, F5-сейв в обычном режиме уходит в `%APPDATA%`.

## GH2-0959 — PE-зависимости и манифест дистрибутива

**VERDICT: PASS (статически по дереву), `[WIN]` `dumpbin` остаётся.**

Чек-лист артефактов по install-правилам `GigaPackaging.cmake` (числа — с дерева `856e88a`):

| Артефакт | Правило (`GigaPackaging.cmake`) | Факт на дереве | Статус |
|---|---|---|---|
| `gigahrush2.exe` + `.rc` (версия/иконка/манифест) | `:70-107` | `assets/gigahrush2.rc`: `VS_VERSION_INFO`, иконка при `GIGA_APP_ICON_RC_PATH`, манифест `asInvoker` + `activeCodePage=UTF-8`; `assets/gigahrush2.ico` в дереве | PASS `[WIN]` |
| `SDL3.dll`, `ktx.dll` | `$<TARGET_RUNTIME_DLLS>` `:161-163` | SDL3 `release-3.4.12` FetchContent (`CMakeLists.txt:235-238`), ktx `v4.4.0` (`:196-199`); размеры 2.72/2.03 MB — замер аудита, не этой сессии | PASS `[WIN]` |
| `shaders/*.spv` — **21** | `:119-126` | 14 (foreach `CMakeLists.txt:482`) + 8 extras (`:504-584`) = 22, минус `bitmask_stand` = **21**; пересобраны здесь glslangValidator 15.1.0 (18+3 варианта, 0 ошибок при дефайнах из `CMakeLists.txt:439-453`) | PASS |
| `data/textures/*.ktx2` — **112** | `:128-132` | 112 на диске, 1:1 с `data/textures.csv` + `body_atlas` (проверено скриптом: 0 лишних, 0 недостающих); `body_atlas.ktx2` 256×256, **145 слоёв** (≤255), 36.24 MiB | PASS |
| `data/sounds/**` wav/ogg/opus/flac | `:134-142` | 222 `.wav` (17.34 MiB) + 20 `.ogg` (10.84 MiB), opus/flac 0; `sounds.csv` ↔ диск: 222 ссылки, 0 битых, 0 сирот | PASS |
| `assets/fonts/` ttf+LICENSE | `:144-152` | `JetBrainsMono-Regular.ttf` 270 224 Б + `LICENSE.txt` 4 893 Б; резолвер `imgui_layer.cpp:323-325` | PASS |
| `assets/lore/*.tsv` — 2 | `:154-159` | `bloknet_board.tsv` 82 610 Б, `bloknet_feed.tsv` 81 453 Б; резолвер `bloknet_ui.cpp:413` | PASS |
| `bitmask_stand.comp.spv` — **отсутствует** | фильтр `:119-126` | исключён в релизе | PASS |
| `vulkan-1.dll` — **не кладём** | — | системный загрузчик драйвера (политика `MASTER_PLAN_PERF…:664`) | PASS |

## GH2-0967 — Бюджет веса Steam-депо (цель ≤ 450 МБ)

**VERDICT: PASS — 278.1 MiB известного + exe (не замерен, нет MSVC в песочнице); запас ≥ 170 MiB.**

Замер этой сессии (байты с диска, категория = install-правилам):

| Категория | Файлов | Байт | MiB |
|---|---:|---:|---:|
| `.ktx2` (текстуры, вкл. `body_atlas` 36.24) | 112 | 255 584 603 | 243.74 |
| `.wav` (шаги 6.77, sfx 3.45, shots 2.66, siren 2.52, body 0.97, horror 0.73, weapons 0.23) | 222 | 18 183 426 | 17.34 |
| `.ogg` (soundscapes, **не подключены** — см. GH2-0999) | 20 | 11 362 480 | 10.84 |
| `.spv` (21, релизный набор, пересобран здесь) | 21 | 1 290 168 | 1.23 |
| `.ttf` + `LICENSE.txt` | 2 | 275 117 | 0.26 |
| `.tsv` (блокнет) | 2 | 164 063 | 0.16 |
| `SDL3.dll` + `ktx.dll` (замер аудита `2026-12-15`, не этой сессии) | 2 | ~4 750 000 | ~4.53 |
| **Итого известно** | 361 | **~291 549 857** | **~278.1** |
| `gigahrush2.exe` (MSVC Release) | 1 | — | `[WIN]` не замерен |

Два рычага, если вес когда-нибудь станет проблемой (сейчас не становится):
1. `.ogg` soundscapes — 10.84 MiB мёртвого груза (GH2-0999, вариант (а)).
2. Каталог текстур 207.49 MiB — 81 % депо; `tools/fetch_textures.py --format bc7` меняет
   компромисс UASTC+zstd ↔ BC7 (контракт `data/textures/README.md`), но это перегенерация
   контента — не трогать без слова владельца.

## GH2-0998 — Core RFC-23: регистрация 4 программ (tape_decrypt, relay_logic, signal_tuner, valve_balance)

**VERDICT: ALREADY_DONE по существу тикета; остаток — контент, не регистрация.**

Тикет просил «минимальный точный патч-спецификацию для подключения к сборке и Лестнице».
Проверка HEAD:
- **Сборка** (`CMakeLists.txt:304`): `file(GLOB_RECURSE GIGA_GAME_SOURCES … src/game/*.cpp)` —
  4 модуля подхватываются GLOB'ом, явных строк в CMake не нужно и не было (grep `dice|programs`
  в CMakeLists — 0 вне GLOB).
- **Лестница** (`tools/ladder_rungs.txt:89-92`): все 4 строки `programs/<имя> L7` стоят —
  внесены `b51bc83` («ранги лестницы и декларации CSV для 4 модулей программ»).
- **CSV-декларации** (`tools/check_csv_columns.cmake:165-169`): все 5 `program_*.csv` объявлены.
- **`program_window.h`**: окно программы generic (`SessionProgramHooks`, `kNoSeat`) —
  пер-программных строк не содержит и не требует; диспетчер — `kProgramModules[kProgramModule[p]]`
  (`session.cpp:18`), таблица генерируется из `data/programs.csv` (10 программ, 5 модулей).
- **Потолок писателей** поднят 225→240 под эту работу словом владельца
  (`check_source_rules.cmake:2012`); текущий борд `writers=237` (`code_map --numbers`).

**Остаток (контент, вне тикета):** в `data/dialogue_answers.csv` **0 ответов** ведут к 4 новым
программам — узел `play` (строка 42-44) предлагает только КОСТИ/КОСТИ 31; в `data/props.csv` нет
машин-якорей (перфолент/релейный коммутатор/пеленгатор/балансирный стенд — grep 0). Программы
собираются, но недостижимы из мира. Это строки открытых таблиц (`open`), не ядро — отдельные
контентные тикеты, не RFC.

## GH2-0999 — Core RFC-24: судьба 20 `.ogg` soundscapes

**VERDICT: рекомендация (а) — исключить из release-депо до ЗВ7; вернуть одной строкой при
подключении декодера.**

Замер этой сессии (парсинг Ogg-заголовков):
- 20 файлов, **11 362 480 Б = 10.84 MiB**; каждый ~30.1 с, суммарно **602 с**
  звука; 2ch 44 100 Hz, 124–181 kbps.
- Ни одна не привязана: `data/sounds.csv` — 0 ссылок на `.ogg` (все 222 ссылки — `.wav`,
  0 битых, 0 сирот); `git grep soundscapes` по `src/` и `data/` — 0; Vorbis-декодера в
  `src/audio/` нет (`stb_vorbis` не вендорен, grep 0).
- Пакует их обобщённый PATTERN `*.ogg` (`GigaPackaging.cmake:139`) — без исключения soundscapes.

| | (а) исключить из депо | (б) подключить в ЗВ6/ЗВ7 |
|---|---|---|
| Вес депо | −10.84 MiB (−3.9 % известных) | +0 (уже в депо) |
| Риск | 0: файлы и так мертвы — декодера нет, строк в `sounds.csv` нет | план ЗВ7 (`design_audits/09…:191-194`): `stb_vorbis` + `data/music.csv` + кроссфейд 1.5–2.0 с |
| RAM при (б) | — | банк базиса: 602 с × 48 000/256 hop = 112 875 кадров × 576 Б = **62 MiB**, если держать все 20 декодированными; загрузка = 112 875 FFT-1024 |
| Обратимость | одна строка PATTERN-исключения | — |

Цена ошибки в обе стороны мала (10.84 MiB против бюджета 450 МБ — 2.4 %), но (а) честнее:
депо без файлов, которые игра не может прочитать ни при каком раскладе. Решение за
`GigaPackaging.cmake` (класс core) — владельцу/ведущему.

---

## RFC-25 (исходящий, класс core): конфликт-маркеры в сгенерированных заголовках

- **Где:** `src/game/program_table.h` (11 маркеров), `src/game/program_modules.h` (2) на `856e88a`.
- **Воспроизведение:** `git grep -l '<<<<<<<' -- src/` → 2 файла; `cmake --build` падает на
  `giga_game`. Внесены merge-коммитом `7c58da9` (оба родителя чисты — проверено).
- **Лечение (проверено в temp-клоне):** `python tools/gen_program_table.py` дважды; sha256
  второго прогона `c224cacf…`/`532b7f0a…`, результат байт-в-байт равен стороне `a9e3e99`.
  Файлы GENERATED — руками не править (§2 онбординга), правка одним прогоном генератора.
- **Замер:** до — сборка красная; после — заголовки чистые, 10 программ / 5 модулей, 0 маркеров.

## Итог волны

| Тикет | Вердикт | Ключевое число |
|---|---|---|
| GH2-0956 | BLOCKED на момент замера; блокер снят `857b633`, статика PASS | 0 обращений к `C:\gigahrush2` в коде |
| GH2-0957 | PASS (статически) | `_wfopen`+wide-`std::filesystem`+UTF-8-манифест |
| GH2-0958 | PASS (статически) | все записи → `%APPDATA%` (`app_paths.cpp:216-266`) |
| GH2-0959 | PASS (статически) | 21 spv / 112 ktx2 / 222 wav / 2 tsv / 2 dll — сходится |
| GH2-0967 | PASS | 278.1 MiB известных + exe ≤ 450 МБ |
| GH2-0998 | ALREADY_DONE (`b51bc83`) | регистрация стоит; контент-проводка — 0 ответов |
| GH2-0999 | RFC-24, рекомендация (а) | 10.84 MiB / 602 с / 62 MiB RAM при (б) |
| RFC-25 | снят — закрыт `857b633` (чужой слот) | 13 маркеров, лечение = 2 прогона генератора |
