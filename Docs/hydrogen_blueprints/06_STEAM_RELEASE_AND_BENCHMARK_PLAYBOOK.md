> **ЗАКОН ЯДРА — ПРОЧТИ ДО ЭТОГО ФАЙЛА** (вставка по слову владельца Jirnyak, 2026-12-14). Полный текст
> с примерами и строгими обоснованиями — `Docs/00_CORE_LAW_READ_FIRST.md`; выше него — только `AGENTS.md`.
> Коротко: ядро — язык, минимальный базис ортогональных агностичных систем; механики — теоремы на этом
> языке. Весь код игры, контент и системы говорят с миром только словами ядра. Повтор кода в модулях —
> благо; две системы ядра, делающие похожее, — брак, слить. Обход языка — запись материи мимо `put_*`,
> вопросы к реестру из модуля, своя система рядом с ядром, заплатка под вид — запрещён: ядро должно знать
> о себе всё. Держит компилятор: остановила сборка — не обходи, спроси владельца, какого слова не хватает.
> Правила этого файла, которые расходятся с `AGENTS.md`, недействительны.

# 06 · PLAYBOOK ГИДРОГЕНА: АВТОНОМНАЯ УПАКОВКА STEAM (WINDOWS), ЧЕСТНЫЙ БЕНЧМАРК И 4-БЛОЧНЫЙ КОММИТ

> **Назначение:** прикладной чеклист автономной упаковки Steam Early Access под Windows (`MSVC Release`), честная методика замеров `RTX 3060 Laptop` vs `Apple M2 Pro` (3-прогонная медиана `[prof] gpu` / `[gpu-shot]`) и железобетонный стандарт 4-блочного тела коммита GigaHrush 2 (под `git bisect`, 0 поводов для ревью-отката; «подъёб Opus 5.5» отменён владельцем 2026-12-14 — `Docs/00_CORE_LAW_READ_FIRST.md` §7).
> **Верифицировано по живому дереву:** ветка `main` (после `d48d4d14`), файлы [`CMakeLists.txt`](file:///c:/gigahrush2/CMakeLists.txt), [`cmake/GigaPackaging.cmake`](file:///c:/gigahrush2/cmake/GigaPackaging.cmake), [`assets/gigahrush2.rc`](file:///c:/gigahrush2/assets/gigahrush2.rc), [`src/app/app_paths.cpp`](file:///c:/gigahrush2/src/app/app_paths.cpp), [`src/app/cpuid_guard.cpp`](file:///c:/gigahrush2/src/app/cpuid_guard.cpp), [`src/app/app_telemetry.cpp`](file:///c:/gigahrush2/src/app/app_telemetry.cpp), [`tools/core_boundary.txt`](file:///c:/gigahrush2/tools/core_boundary.txt), [`tools/check_core_lock.cmake`](file:///c:/gigahrush2/tools/check_core_lock.cmake).

---

## 1. ГРАНИЦЫ ДОСТУПА ДЛЯ РЕЛИЗНЫХ ЗАДАЧ (`tools/core_boundary.txt`)

Перед правкой любого файла упаковки проверь его класс:

| Путь | Класс (`core_boundary.txt` / `check_core_lock.cmake`) | Что может делать Гидроген |
|---|---|---|
| `assets/gigahrush2.ico`, `assets/gigahrush2.rc`, `assets/fonts/*`, `data/textures/*.ktx2`, `data/sounds/*` | **`open`** (`core_boundary.txt:33,38`) | **Свободно:** добавить мультиразмерную иконку `assets/gigahrush2.ico`, проверить метаданные версии в `assets/gigahrush2.rc`. |
| `src/app/{app_paths,cpuid_guard,main,settings_ui,ui_shell}.cpp`, `src/render/imgui_layer.cpp`, `src/render/material_textures.cpp` | **`shell`** (`core_boundary.txt:23-24`) | **Свободно** (с учётом одиночного владения `src/app/main.cpp`!): чинить поиск ресурсов от `SDL_GetBasePath()`, заголовок окна (`main.cpp:368`), пути `SDL_GetPrefPath`, `crash.log`. |
| `src/audio/audio_system.cpp` | **`shell`**, но **линия звука (ЗВ1–ЗВ8)** (`AGENTS.md` п.1) | **НЕ трогать без сообщения линии звука!** *(Зафиксированная находка: на `:76` есть `"data/sounds"`, но нет `"../Resources/data/sounds"` для macOS `.app` — передать линии звука.)* |
| `CMakeLists.txt` (`:15`), `tools/*` (`:31`) | **`core`** | **Запрещено рою** без явного согласования с хозяином ядра! |
| `cmake/GigaPackaging.cmake` | Вне `LOCK_SCOPE` (`check_core_lock.cmake:24`), но включается напрямую из `CMakeLists.txt:627` | Приравнено к сборочной системе — менять только по явному тикету L1 с согласованием. |

---

## 2. ЧЕКЛИСТ АВТОНОМНОЙ УПАКОВКИ STEAM EARLY ACCESS (WINDOWS x64, MSVC RELEASE)

### 2.1. Что УЖЕ работает в коде и `cmake/GigaPackaging.cmake` (проверено вживую)

1. **Изоляция CPUID AVX2-гарда (`giga_cpuid_guard`, [`cmake/GigaPackaging.cmake:23-59`](file:///c:/gigahrush2/cmake/GigaPackaging.cmake#L23-L59), [`src/app/cpuid_guard.cpp:112-200`](file:///c:/gigahrush2/src/app/cpuid_guard.cpp#L112-L200)):**
   - Основной бинарник собирается с `/arch:AVX2` (`CMakeLists.txt:130`), но `cpuid_guard.cpp` выделен в отдельную статическую библиотеку `giga_cpuid_guard` **без `/arch:AVX2` и без LTO/IPO** (`#error` на `cpuid_guard.cpp:31-33` страхует от случайного AVX2).
   - На первой строке `main()` (`src/app/main.cpp:283`) зовётся `cpuid_require_avx2()` — проверяет AVX, AVX2, FMA, OSXSAVE, XCR0(XMM+YMM), BMI1, BMI2 и на до-2013 процессорах показывает человеческий двуязычный `MessageBoxW` вместо молчаливого краша `STATUS_ILLEGAL_INSTRUCTION`.
2. **WIN32 GUI Subsystem без чёрной консоли (`[`cmake/GigaPackaging.cmake:69-77`](file:///c:/gigahrush2/cmake/GigaPackaging.cmake#L69-L77)`):**
   - При `-DGIGA_RELEASE_PACKAGE=ON` (и `GIGA_WIN32_SUBSYSTEM=ON` по умолчанию) ставится `WIN32_EXECUTABLE TRUE` + `/ENTRY:mainCRTStartup`, сохраняя обычный `int main(int, char**)` без всплывающего `cmd.exe`.
3. **Ресурс версии Windows и иконка (`[`cmake/GigaPackaging.cmake:79-90`](file:///c:/gigahrush2/cmake/GigaPackaging.cmake#L79-L90)`, [`assets/gigahrush2.rc:1-54`](file:///c:/gigahrush2/assets/gigahrush2.rc#L1-L54)):**
   - `VS_VERSION_INFO` уже прошит (`TENEVIK GAMES`, `GigaHrush 2`, `0.1.0.0`).
   - Иконка (`1 ICON GIGA_APP_ICON_RC_PATH`) подключится **автоматически**, как только в `assets/` появится файл **`assets/gigahrush2.ico`** (сейчас его **НЕТ на диске** — см. §2.3!).
4. **Разделение Read-Only установки и Writable профиля игрока (`SDL_GetPrefPath`):**
   - [`src/app/main.cpp:332-334`](file:///c:/gigahrush2/src/app/main.cpp#L332-L334): в игровом запуске (без `--shot`) вызывается `SDL_GetPrefPath("TenevikGames", "gigahrush2")` → `%APPDATA%\TenevikGames\gigahrush2\`.
   - [`src/app/app_paths.cpp:226-267`](file:///c:/gigahrush2/src/app/app_paths.cpp#L226-L267): проверяет записываемость пробой `.giga_write_probe_*.tmp` (`:140-156`) и раскладывает всё пользовательское строго в `prefDir`: `save/slotN/{run.sav, floor_*.sav, draft/}`, `save/lightvis/*.lvc`, `logs/crash.log`, `gigahrush2.keys`, `gigahrush2.ui`, `soak_log.txt`, `gigahrush2_prof.txt`. В папку Steam (`Program Files (x86)\Steam\steamapps\common\...`) не пишется **ни байта**!
5. **Поиск всех 5 групп рантайм-ресурсов относительно `SDL_GetBasePath()` (рядом с `gigahrush2.exe`):**
   - `shaders/*.spv`: [`src/app/main.cpp:274-278`](file:///c:/gigahrush2/src/app/main.cpp#L274-L278) → `resolve_resource_dir(..., "shaders", SDL_GetBasePath(), "prop.frag.spv", ...)`
   - `data/textures/*.ktx2`: [`src/render/material_textures.cpp:98-133`](file:///c:/gigahrush2/src/render/material_textures.cpp#L98-L133) → `basePath / "data/textures"`
   - `data/sounds/*`: [`src/audio/audio_system.cpp:75-76`](file:///c:/gigahrush2/src/audio/audio_system.cpp#L75-L76) → `basePath / "data/sounds"`
   - `assets/fonts/JetBrainsMono-Regular.ttf`: [`src/render/imgui_layer.cpp:180-196`](file:///c:/gigahrush2/src/render/imgui_layer.cpp#L180-L196) → `basePath / "assets/fonts/..."`
   - `assets/lore/*.tsv`: [`src/app/bloknet_ui.cpp:305-307`](file:///c:/gigahrush2/src/app/bloknet_ui.cpp#L305-L307) → `resolve_resource_dir(..., "assets/lore", base, ...)`
   - *Важно:* файлы `data/*.csv` в поставку **НЕ копируются и НЕ нужны** — все таблицы контента вкомпилированы в бинарник кодогенами `tools/gen_*.py`.
6. **Правила `install(...)` и `CPack` ([`cmake/GigaPackaging.cmake:109-209`](file:///c:/gigahrush2/cmake/GigaPackaging.cmake#L109-L209)):**
   - Ставит `gigahrush2.exe`, `SDL3.dll` (`$<TARGET_RUNTIME_DLLS:gigahrush2>`), `shaders/*.spv` (автоматически исключая тестовый `bitmask_stand.comp.spv` при `GIGA_RELEASE_PACKAGE=ON`!), `data/textures/*.ktx2`, `data/sounds/*.{wav,ogg,opus,flac}`, `assets/fonts/*.{ttf,otf,ttc}` + `LICENSE.txt`, `assets/lore/*.tsv`.
   - `GIGA_BUNDLE_CRT=OFF` по умолчанию (для Steam — там подключается Steamworks Common Redistributable `VC_redist.x64.exe`); для standalone-ZIP вне Steam передавать `-DGIGA_BUNDLE_CRT=ON`.

### 2.2. Точная структура автономного Windows Steam-депо (после `cmake --install`)

```text
<STEAM_DEPOT_ROOT>\
├── gigahrush2.exe                  # MSVC Release, /arch:AVX2, WIN32 subsystem, иконка + VS_VERSION_INFO
├── SDL3.dll                        # из $<TARGET_RUNTIME_DLLS:gigahrush2>
├── shaders\
│   ├── raymarch.vert.spv           # + raymarch.frag.spv, raymarch_tex.frag.spv, raymarch_light.frag.spv
│   ├── prop.vert.spv               # + prop.frag.spv, prop_tex.frag.spv
│   ├── post_pass.{vert,frag}.spv
│   ├── wire.{vert,frag}.spv, cloth.{vert,frag}.spv, shard.{vert,frag}.spv, particle.{vert,frag}.spv
│   └── light_grid.comp.spv, cull.comp.spv, medium_sim.comp.spv, verlet_sim.comp.spv
│   (НЕТ bitmask_stand.comp.spv!)
├── data\
│   ├── textures\*.ktx2             # все KTX2 из data/textures.csv + body_atlas.ktx2
│   └── sounds\*                    # *.wav / *.ogg / *.opus / *.flac (если есть звуки)
└── assets\
    ├── fonts\JetBrainsMono-Regular.ttf (+ LICENSE.txt)
    └── lore\*.tsv
```

### 2.3. Оставшиеся открытые дыры до реального Steam-депо (чеклист задач)
- [ ] **REL-1 (`open`):** Создать и положить мультиразмерную иконку **`assets/gigahrush2.ico`** (`16, 32, 48, 64, 128, 256 px`, советский КИПиА/фосфорный знак) — сейчас `GigaPackaging.cmake:85` пропускает иконку из-за отсутствия файла!
- [ ] **REL-2 (`shell`):** Заменить технический заголовок окна `"gigahrush2 — voxel core"` в [`src/app/main.cpp:368`](file:///c:/gigahrush2/src/app/main.cpp#L368) на `"GigaHrush 2"`.
- [ ] **REL-3 (верификация L1):** Собрать релизный пакет и прогнать **Clean Room Launch Test** из совершенно пустой папки вне `C:\gigahrush2`!

### 2.4. Команды сборки релиза и Clean Room Launch Test (запускает строго L1 — один владелец сборки!)

```powershell
# 1. Конфигурация и сборка отдельного release-дерева (не ломает dev build-win!):
#    Запускать из VS 2022 x64 Native Tools Prompt (или после vcvars64.bat)
cmake -S . -B build-win-release -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DGIGA_BUILD_TESTS=OFF `
  -DGIGA_RELEASE_PACKAGE=ON `
  -DGIGA_WIN32_SUBSYSTEM=ON `
  -DGIGA_BUNDLE_CRT=OFF
cmake --build build-win-release --parallel

# 2. Установка в изолированную пустую папку ВНЕ C:\gigahrush2:
$DIST = "C:\Temp\gh2_steam_clean"
if (Test-Path $DIST) { Remove-Item -Recurse -Force $DIST }
cmake --install build-win-release --prefix $DIST

# 3. Clean Room Smoke Test (CWD = пустая папка, проверяем что ресурсы взяты НЕ из C:\gigahrush2!):
$PREF = "C:\Temp\gh2_clean_pref"
if (Test-Path $PREF) { Remove-Item -Recurse -Force $PREF }
Push-Location $DIST
.\gigahrush2.exe --shot "$PREF\clean_smoke.png" --frames 120 --floor 6 --save-dir "$PREF" --no-sound --prof "$PREF\clean_smoke.log"
$rc = $LASTEXITCODE
Pop-Location

# 4. Жёсткая проверка лога Clean Room:
#    - EXITCODE == 0 и clean_smoke.png существует
#    - "[build] optimized" (НЕ DEBUG!)
#    - "[build] шейдеры: C:\Temp\gh2_steam_clean\shaders" (НЕ C:\gigahrush2\build-win\shaders!)
#    - "[raymarch] world pass up (textured)" (НЕ procedural-only!)
#    - НЕТ "[imgui] no TTF font loaded"
#    - НЕТ "[body-atlas] ... недоступен"
#    - В папке $DIST НЕ появилось ни одного нового файла (0 записей в папку установки!)
Select-String -Path "$PREF\clean_smoke.log" -Pattern "\[build\]|\[paths\]|\[raymarch\]|\[imgui\]|\[body-atlas\]|shot:"
```

---

## 3. ПРОТОКОЛ ЧЕСТНОГО БЕНЧМАРКА (`RTX 3060 Laptop` vs `Apple M2 Pro`)

### 3.1. Почему нельзя сравнивать сырые числа между NVIDIA (IMR) и Apple (TBDR)
В разборе волны [`markoaudit/plans/marko-wave-2026-12-13.md:25-28,53`](file:///c:/gigahrush2/markoaudit/plans/marko-wave-2026-12-13.md#L25-L28) зафиксирован реальный прецедент: правка шейдеров дала якобы `9.69 → 8.07 мс` на одном прогоне без указания стенда, но на **Apple M2 Pro (TBDR)** обвалила кадр с `16.4 мс` до `21.3 / 23.2 мс`!

| Архитектурное отличие | Windows · NVIDIA RTX 3060 Laptop (IMR) | macOS · Apple M2 Pro (TBDR + MoltenVK) |
|---|---|---|
| **Тип GPU** | Immediate-Mode Renderer (дискретная 6 ГБ VRAM, PCIe) | Tile-Based Deferred Renderer (unified memory) |
| **Цена лишнего render target / loadOp CLEAR** | Относительно дёшево (быстрый GDDR6/L2) | **СМЕРТЕЛЬНО ДОРОГО** (+2..+6 мс на tile load/store и spill) |
| **Показания `[gpu-shot]` внутри render pass** | Реальные timestamp-дельты для `world`, `bodies`, `props`, `drawphys` | **Пустота!** Фрагменты исполняются на `vkCmdEndRenderPass` ([`src/app/app_telemetry.cpp:956-971`](file:///c:/gigahrush2/src/app/app_telemetry.cpp#L956-L971)) |
| **Как честно мерять цену пасса** | Прямой `[gpu-shot]` / `[prof] gpu` + `GIGA_SKIP=...` для декомпозиции | Только **`[gpu-shot] frame`** и **дельта `raster` при `GIGA_SKIP=<token>`** (`vk_renderer.h:42-51`) |

### 3.2. Методика 3-прогонной медианы `[prof] gpu` и `[gpu-shot]` (ОБЯЗАТЕЛЬНА для любого перф-утверждения!)

**Запрещено** публиковать цифры из 1 прогона, из Debug-сборки, при питании ноутбука от батареи или без указания камеры/разрешения!

1. **Фиксация стенда:**
   - Сборка строго **`Release`** (`[build] optimized`, проверка по первой строке лога).
   - Ноутбук подключён к сети питания, закрыты браузер/видео/майнеры/фоновые рендеры.
   - Фиксированное разрешение окна: **`1280x720`** (в `--shot` fullscreen из `gigahrush2.ui` отклоняется автоматически, [`src/app/main.cpp:983-987`](file:///c:/gigahrush2/src/app/main.cpp#L983-L987)).
   - Фиксированные камеры (совпадают с эталоном Жирняка на M2 Pro + улица):
     * **Камера 1 (эталон M2 Pro, этаж 4 `yaw 0`):** `--floor 4 --pos 28 16 21 --yaw 0.0 --pitch 0.0 --frames 300 --no-sound`
     * **Камера 2 (эталон M2 Pro, этаж 4 `yaw 1.6`):** `--floor 4 --pos 28 16 21 --yaw 1.6 --pitch 0.0 --frames 300 --no-sound`
     * **Камера 3 (улица, этаж 6):** `--floor 6 --exec "goto 15 32 3; look 0.60 0.12; wait 30" --frames 300 --no-sound`
2. **Прогрев и 3 независимых прогона (ДО и ПОСЛЕ):**
   - Выполни **1 прогревочный запуск** (прогревает Vulkan pipeline/shader cache драйвера, в таблицу НЕ идёт).
   - Выполни **3 независимых запуска `run1`, `run2`, `run3`** на базе **ДО** и **3 независимых запуска** на ветке **ПОСЛЕ** (каждый раз с чистым `--save-dir`).
3. **Скрипт расчёта 3-прогонной медианы (PowerShell):**
```powershell
# Пример для 3 прогонов на одной камере:
$EXE = ".\build-win\Release\gigahrush2.exe"   # или build-win\gigahrush2.exe при Ninja
$TAG = "after_f4_yaw0"
$OUT = "$env:TEMP\gh2_bench\$TAG"
New-Item -ItemType Directory -Force $OUT | Out-Null

$frames = @()
$worlds = @()
$lights = @()
for ($i = 1; $i -le 3; $i++) {
    $sv = "$OUT\save_$i"
    if (Test-Path $sv) { Remove-Item -Recurse -Force $sv }
    & $EXE --shot "$OUT\run_$i.png" --frames 300 --floor 4 --pos 28 16 21 --yaw 0.0 --pitch 0.0 --save-dir $sv --no-sound --prof "$OUT\run_$i.log"
    if ($LASTEXITCODE -ne 0) { throw "Benchmark run $i failed (rc=$LASTEXITCODE)" }
    $log = Get-Content "$OUT\run_$i.log" -Raw
    if ($log -match "\[gpu-shot\]\s+frame\s+([0-9.]+)\s+ms") { $frames += [double]$Matches[1] }
    if ($log -match "\[gpu-shot\]\s+world\s+([0-9.]+)\s+ms") { $worlds += [double]$Matches[1] }
    if ($log -match "\[gpu-shot\]\s+light\s+([0-9.]+)\s+ms") { $lights += [double]$Matches[1] }
}
$sf = $frames | Sort-Object
$sw = $worlds | Sort-Object
$sl = $lights | Sort-Object
Write-Host "$TAG | frame median=$($sf[1]) ms (runs: $($frames -join ', ')) | world median=$($sw[1]) ms | light median=$($sl[1]) ms"
```
4. **Диагностика узких мест через `GIGA_SKIP` ([`src/render/vk_renderer.h:20-51`](file:///c:/gigahrush2/src/render/vk_renderer.h#L20-L51)):**
   Доступные токены (через запятую): `rm_sub`, `rm_med`, `rm_ao`, `rm_mat`, `rm_lit`, `rm_fog`, `mesh_mat`, `mesh_lit`, `mesh_fog`, `mesh_med`, `cull`, `cull_test`, `post`, `halflight`, `crt`.
   Пример: `$env:GIGA_SKIP="halflight"` и повтор 3 прогонов → разница медианы `frame` покажет честную цену полурезного света на ЛЮБОМ GPU (включая TBDR!).

---

## 4. ЖЕЛЕЗОБЕТОННЫЙ СТАНДАРТ 4-БЛОЧНОГО ТЕЛА КОММИТА GH2

В [`markoaudit/plans/marko-wave-2026-12-13.md:46`](file:///c:/gigahrush2/markoaudit/plans/marko-wave-2026-12-13.md#L46) Жирняк справедливо разнёс волну за **28 коммитов с пустым телом** и несобираемые в одиночку коммиты (ломающие `git bisect`).

Отныне **КАЖДЫЙ** коммит, который L1 кладёт в `main` (а Гидроген готовит черновик тела при сдаче тикета!), обязан:
1. **Собираться и проходить `ctest 11/11` самостоятельно** (100% годность под `git bisect`).
2. **Иметь строго 4-блочное тело коммита** (записывать через `git commit --only -- <точные пути> -F <tmp_msg.txt>` — **НИКОГДА** `git add .`!).

### 4.1. Канонический шаблон 4-блочного тела коммита

```text
<type>(<scope>): <краткая суть до 72 символов>

1. СТЕНД И СБОРКА:
   - Машина: Windows 11 x64, MSVC Release (cl.exe /O2 /arch:AVX2, NDEBUG), NVIDIA GeForce RTX 3060 Laptop GPU (6 GiB)
   - Разрешение / режим: 1280x720, crt=1, GIGA_TEX_MIP_SKIP=0 (или указать фактический)

2. АРХИТЕКТУРА И СПИСОК ПРАВОК ([файл:строка]):
   - [src/app/app_sim_loop.cpp:1-...] — что изменено и почему выведено из первых принципов.
   - [src/app/main.cpp:1483-2405] — что удалено/сжато; все 9 иголок geometry_changed нетронуты.
   - Инварианты: 0 из 10 грехов 6c2b8f8e, 0 новых комментариев сверх потолка GIGA_COMMENTS, 0 нарушений Лестницы S33.

3. ДОКАЗАТЕЛЬСТВА ДО -> ПОСЛЕ:
   - ctest --test-dir build-win -C Release --output-on-failure: 11/11 PASS
     (world_test, medium_test 4352/4352, verlet_test, game_test, source_rules, wired, tables_fresh, csv_columns, row_law, ladder wall=0 hcycle=0 scycle=0, core_lock)
   - SPIR-V (если менялись шейдеры): glslc -O --target-env=vulkan1.0 + spirv-val PASS, IFACE_EQ=PASS, OpImageSample X -> Y, инструкций A -> B
   - Бенчмарк (3-прогонная медиана, RTX 3060 Laptop Release):
     * F4 yaw 0.0: frame 9.42 -> 8.85 ms (runs: 8.81, 8.85, 8.90), world 3.10 -> 2.74 ms
     * F6 street:  frame 10.15 -> 9.60 ms (runs: 9.58, 9.60, 9.64), VRAM 412.4 MiB (0 spill)
   - Визуальная приёмка: живой --shot PNG проверен слепым flash Visual Critic -> ACCEPT (0% magenta, black 18.2%, clipped 1.1%).

4. (блок «подъёб Опусу» — ОТМЕНЕНО владельцем 2026-12-14 (`Docs/00_CORE_LAW_READ_FIRST.md` §7): тело коммита — доказательство, а не место для шпилек.)
```

### 4.2. Блок №4 — ОТМЕНЕНО владельцем 2026-12-14 (`Docs/00_CORE_LAW_READ_FIRST.md` §7): тело коммита — доказательство, а не место для шпилек.

---

## 5. ФИНАЛЬНЫЙ ЧЕКЛИСТ ГИДРОГЕНА ПЕРЕД СДАЧЕЙ ТИКЕТА L1

1. **Границы:** ни один файл вне выданного `Disjoint File Scope` не задет; файлы `core` (`CMakeLists.txt`, `tools/*`, `src/core|world|ecs|sim|game/*`, `shaders/{medium_sim,verlet_sim,bitmask_stand}.comp`) и `gen` (`// GENERATED`) не тронуты.
2. **Нет мусора:** в корне репо нет временных `*.spv`, `*.png`, `*.log`, `run.sav`, `scratch/*.py`.
3. **Текстовые гейты (можно гонять самому без `build-win/`):**
   ```powershell
   cmake -P tools/check_source_rules.cmake
   cmake -P tools/check_ladder.cmake
   cmake -P tools/check_core_lock.cmake
   ```
4. **Не трогать `build-win/` и `git commit`/`add`/`push`/`stash`:** сборку, `ctest 11/11`, `--shot` и `git commit --only` выполняет единый интегратор L1.
5. **Сдать L1:** точный список изменённых/созданных путей + верифицированные `[файл:строка]` + готовый черновик 4-блочного тела коммита!
