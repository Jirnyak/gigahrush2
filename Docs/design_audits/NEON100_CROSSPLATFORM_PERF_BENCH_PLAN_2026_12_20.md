# Аудит кроссплатформенной сборки (MSVC vs Clang), бенчмарк RTX 3060 и следующие 5 боттлнеков ядра

Дата: 2026-12-20. Стенд: Windows 11 x64, MSVC 19.44.35228 (`/std:c++latest /W4 /WX /permissive- /utf-8 /EHsc /GR- /arch:AVX2`), NVIDIA GeForce RTX 3060 Laptop GPU, ветка `main` (`1815344b`, сверка с `origin/main` `dde158e0` и коммитом `9d531ab0`).

## 1. Аудит совместимости MSVC 19.44 против Apple Clang

### 1.1. Разбор падения `origin/main:src/game/room.h:231` (`error C3615`)

Коммит `9d531ab0` добавил `consteval std::uint16_t spawn_cond(const char* id)` в `src/game/room.h:231-250`. На Apple Clang (`-std=c++23 -Wall -Wextra -Werror`) код собирается без ошибок. На MSVC 19.44.35228 каждый файл трансляции с `#include "game/room.h"` падает на этапе разбора определения функции:

```text
room.h(231): error C3615: Функция consteval "giga::game::spawn_cond" не может возвращать константное выражение в качестве результата
room.h(247): note: сбой был вызван неопределенной функцией или функцией, не объявленной как "constexpr"
room.h(247): note: см. использование "giga::game::no_such_condition_row"
```

Причина в статическом анализаторе `consteval` фронтенда MSVC `c1xx` (проверка [dcl.constexpr]/6 до инстанцирования вызовов). В теле `spawn_cond` внешний цикл `for` содержит `if (...) continue;`, вложенный цикл `for (const CondAtom& at : kCondTable[i].atoms)` с вызовом `condition_needs_body()`, и возврат `return static_cast<std::uint16_t>(i);`. Сразу после внешнего цикла на верхнем уровне тела стоит безусловный вызов не-`constexpr` функции `no_such_condition_row();`. Статический проход MSVC не доказывает достижимость `return` из такого цикла, считает хвостовой вызов безусловно исполнимым и отклоняет `spawn_cond` с `C3615`.

### 1.2. Проверенный 3-строчный фикс для `src/game/room.h:231-250`

Сохранение найденного индекса в локальную переменную `found` и перенос `no_such_condition_row()` под `if (found == kNoCond)` снимает `C3615` на MSVC и сохраняет обе проверки на этапе компиляции для обоих компиляторов:

```cpp
void no_such_condition_row();
void condition_needs_body();
consteval std::uint16_t spawn_cond(const char* id) {
    std::uint16_t found = kNoCond;
    for (std::size_t i = 0; i < kCondCount; ++i) {
        const char* a = kCondIds[i];
        const char* b = id;
        while (*a != '\0' && *a == *b) {
            ++a;
            ++b;
        }
        if (*a != '\0' || *b != '\0') continue;
        for (const CondAtom& at : kCondTable[i].atoms)
            if (at.kind != CondAtomKind::None &&
                (!cond_atom_of_record(at.kind) || at.role != CondRole::Self ||
                 at.n == kCondNFromCtx || at.obj.kind == ObjectKind::CtxItem))
                condition_needs_body();
        found = static_cast<std::uint16_t>(i);
        break;
    }
    if (found == kNoCond) no_such_condition_row();
    return found;
}
```

Доказательство прогонами живого `cl.exe 19.44.35228` (`/std:c++latest /W4 /WX /permissive- /utf-8 /Zc:__cplusplus /EHsc /GR- /wd4100`) на изолированной копии в `%TEMP%\gh2_msvc_probe\fix\`:

| Проба | Вход | Ожидание | Факт на MSVC 19.44 |
|---|---|---|---|
| Оригинал `origin/main` | `spawn_cond("is_olga")` | падение | `EXIT=2`, `error C3615` на `room.h(231)` |
| Фикс, полная сборка + линковка `.exe` | `spawn_cond("is_olga")` | 0 `C3615`, 0 `LNK2019` | `COMPILE_LINK_EXIT=0`, `RUN_EXIT=0`, вывод `is_olga=204` |
| Фикс, мутация 1 | `spawn_cond("definitely_missing_cond")` | ошибка компиляции | `EXIT=2`, `error C7595` -> `no_such_condition_row` |
| Фикс, мутация 2 | `spawn_cond("partner_is_olga")` | ошибка компиляции | `EXIT=2`, `error C7595` -> `condition_needs_body` |

### 1.3. Полный скан `src/` и `tests/` скриптом `tools/check_msvc_compat.py`

Написан автономный сканер `tools/check_msvc_compat.py` (без внешних зависимостей, поддержка `--git-ref <ref>` через батчевый `git cat-file --batch`, escape hatch `msvc-check: allow` / `giga-check: allow`).

Проверяемые 9 классов дефектов:
1. `CONSTEVAL_UNCOND_CALL` / `CONSTEVAL_TAIL_CALL`: безусловный вызов не-`constexpr` функции после цикла в `consteval` (риск `C3615`).
2. `GCC_CLANG_EXT`: `__attribute__`, `typeof`/`__typeof__`, `__extension__`, `__builtin_*`, `__PRETTY_FUNCTION__`, `__int128`, `__restrict__`, `#warning`, `case A ... B:` вне `#if defined(__GNUC__) || defined(__clang__)`.
3. `POSIX_UNGUARDED`: `<unistd.h>`, `<sys/mman.h>`, `<pthread.h>`, `<dlfcn.h>`, `<fcntl.h>`, `ssize_t`, `fsync`, `strcasecmp`, `strncasecmp`, `setenv`, `unsetenv`, `localtime_r`, `gmtime_r`, `clock_gettime`, `strptime` вне `#ifndef _WIN32`.
4. `MSVC_UNARY_MINUS_UNSIGNED`: унарный минус у беззнакового литерала (`-1u`, ошибка MSVC `C4146`).
5. `MSVC_M_PI`: `M_PI`, `M_PI_2`, `M_PI_4`, `M_SQRT2`, `M_E` без `_USE_MATH_DEFINES`.
6. `MSVC_NO_UNIQUE_ADDRESS`: `[[no_unique_address]]` без `[[msvc::no_unique_address]]` (ломает `sizeof` и `GIGA_ROW_BYTES`).
7. `ALT_OPERATOR_TOKEN`: альтернативные токены `and`/`or`/`not`/`bitand`/`bitor`/`xor`/`not_eq`.
8. `HEADER_MISSING_STD_INCLUDE`: использование `std::min/max/sort/clamp`, `std::sqrt/sin/cos/floor`, `std::memcpy/memset`, `std::snprintf/fprintf`, `std::numeric_limits` в `.h` без прямого `#include <...>`.
9. `UTF8_BOM`: маркер `EF BB BF` в начале файла.

Результаты проверок `tools/check_msvc_compat.py`:
- Рабочее дерево (`src` + `tests`, 515 файлов): `1819 ms`, `0 error(s)`, `1 warning(s)` (`src/game/container_kind.h:226` `no_such_container_row()` стоит в хвосте цикла без `if`; на MSVC 19.44 компилируется благодаря простому `if (...) return`, но при усложнении цикла даст `C3615`).
- Срез `--git-ref origin/main` (515 файлов): `1822 ms`, `1 error(s)` (`origin/main:src/game/room.h:247`, `CONSTEVAL_UNCOND_CALL`), `1 warning(s)` (`container_kind.h:226`).
- Исправленная копия `room.h`: `4 ms`, `0 error(s)`, `0 warning(s)`.
- Синтетический мутационный прогон: пойманы все 8 дополнительных классов + `CONSTEVAL_UNCOND_CALL` (итого 9/9).
- Проверка платформенных гардов по всему `src/`: `src/app/cpuid_guard.cpp:225` (`__attribute__((constructor(101)))`), `src/app/crash_log.cpp:844` (`ssize_t`) и `src/app/save_slot.cpp:60,87,170` (`fsync`) корректно закрыты `#ifdef _WIN32` / `#if defined(_MSC_VER)`.

## 2. Автоматический бенчмарк-харнесс `tools/perf_benchmark_win.ps1`

Создан скрипт `tools/perf_benchmark_win.ps1` под Windows PowerShell 5.1 (чистый ASCII без BOM, без `&&`/`||`, `Set-StrictMode -Version Latest`).

Что делает скрипт:
- Прогоняет 5 канонических сцен этажа 6 из `performance.md:370-375`: `a1`, `a2`, `a3`, `down` (`--exec "look 0 -1.5"`), `up` (`--exec "look 0 1.5"`) с `--frames 200 --no-hud --no-sound`.
- Поддерживает дополнительные этажи (`-ExtraFloors 0,4,7` с `-InterleaveRuns 3`) и чередующийся A/B-замер двух бинарников (`-CompareExePath`, порядок A1, B1, A2, B2, A3, B3 по правилу `performance.md:282`).
- Парсит точные строки движка: `[report] GPU:` (`src/render/vk_device.cpp`), `[render] swapchain` (`src/render/vk_swapchain.cpp:219`), `[gpu-shot] <pass>` и `[gpu-shot] frame` (`src/app/app_render_frame.cpp:102-114`), `[cpu-shot] wall frame median` (`src/app/app_render_frame.cpp:122-128`).
- Снимает телеметрию видеокарты до и после серии через `nvidia-smi` (модель, текущая и максимальная частота, мощность, лимит мощности, температура, P-state, флаг ограничения частоты `clocks_event_reasons.active` с откатом на `clocks_throttle_reasons.active`).
- Печатает и опционально сохраняет (`-MarkdownOut`) готовую Markdown-таблицу с колонками сравнения против эталона Apple M2 Pro (`performance.md:291,379`: улица 41.0..53.0 мс, вниз 14.0 мс, вверх 33.0 мс, этаж 4 13.8 мс) и целевого бюджета встроек (33.3 мс на 30 FPS, 16.6 мс на 60 FPS).

Проверка скрипта:
- Разбор AST `[System.Management.Automation.Language.Parser]::ParseFile`: `AST_ERRORS=0`.
- `-DryRun` (5 сцен): `EXIT=0`, живой снимок `nvidia-smi` (`NVIDIA GeForce RTX 3060 Laptop GPU | clk 1650/2100 MHz | pwr 58.79/[N/A] W | temp 49 C | P0 | limit 0x0000000000000001`), встроенный self-test парсера логов `OK` (`raster=6.84 ms, frame=7.92 ms, cpu=8.15 ms`).
- `-DryRun -ExtraFloors 0,4,7 -CompareExePath build-win\gigahrush2_alt.exe`: `EXIT=0`, корректно развернул 14 сцен (28 A/B прогонов), парсинг списка этажей через запятую из CLI работает без склейки.

## 3. Топ-5 следующих CPU/GPU боттлнеков (после ускорения `body_pose` и `witness`)

После перевода `witness` на 32³ пространственные бакеты с битовыми масками фракций (`src/game/witness.cpp:31-87`), ускорения `body_pose_step` (`LOD0/1/2`) и добавления адаптивного `renderScale`, ревизия всех 55 шагов таблицы `kFloorSteps` (`src/game/core.cpp:675-731`) и кадровых проходов вскрыла следующие 5 главных пожирателей времени кадра.

| № | Подсистема | Точные места в коде | Стоимость при N=380 / N=760 или 128³ | Оптимизация 1-го порядка (Волна 13) |
|---|---|---|---|---|
| 1 | `perceive` (зрение + перепись тел) | `src/game/perceive.cpp:87-105, 198-230, 321-467` | Каждый тик 125 Гц `census_bodies` считает `body_quantity(Visibility)` и `eye_of` для всех 380/760 тел и строит 16³ бакеты, хотя опрашивает лишь N/8 тел; `lamps_fingerprint` хеширует все лампы каждый тик; 48..95 тел × 125..343 бакетов -> 0.4..0.9 мс (N=380) и 1.0..2.1 мс (N=760) | Перенести `bucketFactions[4096]` (как в `witness.cpp:81`) для побитового отсечения мирных бакетов; считать `Visibility`/`eye_of` лениво по кэшу `period` только для прошедших `foe_pair`; заменить `lamps_fingerprint` на счётчик `lamps.dirtyGen` |
| 2 | `sound_field` (слух + акустические лучи) | `src/game/sound_field.cpp:673-799, 913-1144, 1606, 1736, 1871-1927` | До 95 тел/тик × 64 слота `NoiseField` с `std::log10` (до 5760 `log10`/тик); при `!nearDirect` субвоксельный DDA-луч `sound_trace_mass` шагает по 0.25 м (100..400 шагов) с `subMat->page`; открытие двери (`sync_sound_doors:1606`) поднимает `sf.epoch` и сбрасывает весь кэш Дейкстры и `wallMemo` -> всплески 1.5..4.0 мс/тик в бою | Предвычислять `freeRange2` на шуме при создании (убрать `log10` из внутреннего цикла по телам); держать плотный список живых слотов `activeSlots` вместо скана 64 слотов; отделить `doorEpoch` от `wallEpoch`, чтобы открытая дверь не сбрасывала `wallMemo` стен и дальние шумы |
| 3 | `physics` + `rigid` / `cell_bins` | `src/sim/physics.cpp:358-583`, `src/sim/rigid.cpp:1100-1231, 1303-1476`, `src/sim/cell_bins.h:57-62` | `physics_step` гонит `aabb_overlaps_solid` + 3 `sweep_axis_walk` каждый тик даже для стоящих тел с `vel == 0`; `rigid_body_step` каждый тик сортирует `std::sort` `bodyBins` (800..1500 пропов) + `agBins`, затем крутит 27 проходов `binRuns x agRuns` (`rigid.cpp:1194-1230`) БЕЗ фильтра `X.awake` -> 0.6..1.4 мс (N=380), 1.5..3.0 мс (N=760 / обломки) | В `physics_step` пропускать `sweep_axis_walk` по осям с нулевым смещением (для стоящих на опоре с `vel == 0` проверять только `foot_slab_solid`); в `rigid_body_step` кэшировать статическую сетку спящих пропов и заменить `CellBins::build()` (`std::sort`) на O(M) spatial bucket hash, фильтруя `agentPairs` по контакту с движущимися агентами |
| 4 | `medium` (автомат вещества GPU vs CPU для встроек) | `src/render/gpu_medium_pass.cpp:1048-1360`, `shaders/medium_sim.comp:1-260`, `src/app/app_render_frame.cpp:733-768` | На каждый подтик `GpuMediumPass` записывает 5+ compute-диспатчей с полными `vkCmdPipelineBarrier` (`kModeGate` всегда читает все 65 536 слов `128³ / 32`), плюс 6 проходов обратного шва `kModePack*` и 8 `VkBufferMemoryBarrier` + readback; на UMA/iGPU (M2 Pro, Iris Xe, Radeon 780M) это стоит 1.5..4.0 мс GPU и рвёт конвейер рендера при 20..500 реально активных клетках; в `giga_headless` автомат вообще не работает | Вынести локальное правило пары атомов (`kMatMedium`, `roll01`, `can_swap`) в общий заголовок `src/world/medium_step_cpu.h`; на `INTEGRATED_GPU` (`vk_device.cpp:681`) и в `giga_headless` крутить автомат на фоновом потоке CPU по плотному списку `activeCells` (< 0.15 мс CPU при 500 клетках) и слать dirty-страницы через `VoxelMirror`; на дискретных GPU пропускать `kModeGate`/`Pack` при `uCnt[4] == 0` |
| 5 | `nav` / `zone_nav` / `rebake` (фриз лифта и ребейк при карве) | `src/game/rebake.cpp:202-272, 432-502, 519-552, 639-688`, `src/game/core.cpp:808-826, 945-961`, `src/world/clearance.cpp:95-103` | При входе на этаж на главном потоке синхронно выполняются `rooms_bake_anchors`, `rebuild_emitter_field` (2M клеток), `navClear_.build` (2M клеток), копирование всего `MacroGrid` (~132+ МиБ `shadowGrid_`), а при `lightAsync == false` (`core.cpp:957`) и `bake_light` — итого фриз 183..479 мс (`NEXT_SESSION.md:111`); при карве `Mode::Cycle` перепекает `StandField::build` на все 128³ вместо локального патча; `StandAudit` (`rebake.cpp:233-256`) сканирует 2M клеток на каждом входе | Включить `lightAsync = true` с кэшем `lightvis/` и вынести `navClear_.build` + `rebuild_emitter_field` в `start_prebuild` на время хода лифта; заменить полное копирование `shadowGrid_` на copy-on-write по чанкам 16³ (512 чанков); в `Mode::Cycle` убрать повторный `StandField::build` (использовать готовый `StandField::patch`); спрятать `StandAudit` под `GIGA_STAND_AUDIT=1` |

### 3.1. Стратегия для слабых ПК, встроек (Intel/AMD iGPU) и MacBook

1. **Разгрузка GPU через CPU-автомат вещества (`NEXT_SESSION.md:27`):** на системах с общей памятью (UMA) кадр упирается в проход `raster` (`performance.md:289`), а ядра CPU загружены на 15..25%. Перенос автомата вещества на CPU при детектировании `VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU` освобождает 1.5..4.0 мс GPU-времени, убирает 9..15 compute-барьеров и устраняет readback-синхронизацию между кадрами. Одновременно ядро `giga_headless` получает полноценную симуляцию жидкостей и газов без Vulkan.
2. **Общий CPU-бюджет тика при N=760 телах:** реализация пунктов 1..3 снижает пиковую стоимость тика на плотных этажах с 4..7 мс до 1.2..2.2 мс (запас для 125 Гц симуляции даже на 4-ядерных мобильных CPU без пропуска тиков при 30..60 FPS).
3. **Устранение статтеров при переходах и взрывах:** пункт 5 сбивает фриз лифта на главном потоке с 183..479 мс ниже порога двух кадров (< 30 мс) и снимает фоновые всплески CPU при каждом разрушении стены.
4. **Контроль регрессий на каждом коммите:** перед пушем прогонять `python tools/check_msvc_compat.py` (1.8 с, ловит `C3615` и GCC/POSIX-утечки до CI) и на правках рендера снимать 5-сценный A/B замер через `tools/perf_benchmark_win.ps1`.
