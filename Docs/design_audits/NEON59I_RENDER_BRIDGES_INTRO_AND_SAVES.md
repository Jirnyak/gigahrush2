# NEON-59I: Технический аудит мостов рендера, интро и сохранений (Волна 6N)

> Дата: 2026-12-17. Зона: `src/render/intro_ui.cpp`, `src/render/body_instances.cpp`, `src/render/gpu_light_grid.cpp`, `src/app/save_slot.cpp`. Проверен без правок: `src/render/prop_pass.cpp`.

## 1. Статус аудита по файлам

- **`src/render/prop_pass.cpp` [ПРОВЕРЕНО: ЧИСТО]:** буферизация статических и динамических мешей, выравнивание смещений (`minStorageBufferOffsetAlignment`), SSE2-отсечение брик-пакетов по тору (`wrap_unit_torus`, `wrap_delta3`), диагностика переполнений `kRootPropInstances` / `kMaxBodies` и защита `instance_finite_and_unit` работают без аллокаций в кадре и без дефектов.
- **`src/render/intro_ui.cpp` [ИСПРАВЛЕНО]:** устранены 4 дефекта масштабирования и тайминга на узких экранах и высокой частоте кадров.
- **`src/render/body_instances.cpp` [ИСПРАВЛЕНО]:** добавлена санитизация неединичных/неконечных кватернионов и `half`/`pos` перед подачей в `PropPass`.
- **`src/render/gpu_light_grid.cpp` [ИСПРАВЛЕНО]:** устранён молчаливый «тёмный фонарь» при вырожденном векторе направления `dir`; проверена приоритезация динамических огней и `staticAliveBits_`.
- **`src/app/save_slot.cpp` [ИСПРАВЛЕНО]:** добавлен сброс буферов на диск (`FlushFileBuffers` / `F_FULLFSYNC` / `fsync`) для временного файла в `backup_existing_file`; основная запись `write_bytes_file` и `slot_write_meta` проверены как атомарные.

## 2. Исправленные дефекты (ДО -> ПОСЛЕ)

| Файл и строки | До | После |
|---|---|---|
| `src/render/intro_ui.cpp:176-207` | Шапка ЭВМ-86 на узком окне (`390px`) могла выйти за правую рамку без клиппинга. | Сократил узкий заголовок `titleMode` до «ЭВМ-86 · ГИГАХРУЩ 2» и заключил шапку в `PushClipRect` внутри внутренней рамки. |
| `src/render/intro_ui.cpp:544-625` | `build_logo` и `retarget_title` держали нижний предел `cellPx` на `2.5`/`2.0`, не учитывая высоту окна `h` в `retarget_title` и внутренние отступы `pad` на `390x844`; заголовок `ГИГАХРУЩ 2` мог выходить за рамку или наезжать на верхнюю строку при крупном шрифте. | Снизил минимальный `cellPx` до `1.5`, ограничил ширину логотипа и титула по `w - pad*2 - 24` и высоту титула по `h * 0.16`, привязал `topY`/`titleY` к `pad + GetTextLineHeight()`. |
| `src/render/intro_ui.cpp:657-735` | `step_draw` не проверял `std::isfinite(dt/w/h)` (при `NaN` `std::clamp` пропускал `NaN`), а отмотка ленты `c.cur -= kRewindRate * c.rate` зависела от частоты кадров (на 144 Гц шла в 2.4 раза быстрее). | Добавил проверки `std::isfinite` для `w`, `h`, `dt` и привязал шаг ленты к `dt * 60.0f` (`tapeStepScale`). |
| `src/render/body_instances.cpp:34-45, 108-134` | `p.q` и `tr.q` копировались в `PropInstance::rot` без проверки длины; неединичный кватернион или `NaN` в `p.pos`/`p.half` переводил весь батч динамического меша в `alwaysVisible` или ломал `quat_rotate` в `prop.vert`. | Добавил быструю проверку `finite_vec3` и `sanitize_unit_quat` (fast-path без `sqrt`, если `|q2 - 1| <= 1e-3`, единичный кватернион при нуле/`NaN`). Цена: 0 аллокаций. |
| `src/render/gpu_light_grid.cpp:444-451` | При нулевом `dir` в `add_light(..., dir, cosOuter)` записывался вектор `(0, 0, 0, cosOuter)`, из-за чего `spot_factor` в шейдере полностью гасил источник вместо безопасного отката. | При `len <= 1e-6f` источник переводится в сентинель омни `(0, 0, 1, -2.0f)`. Приоритет фонаря игрока (`score *= 0.25f` для спотов в `score_of`) и `staticAliveBits_` проверены и работают штатно. |
| `src/app/save_slot.cpp:68-107` | `backup_existing_file` копировал файл во временный `.tmp` через `fs::copy_file` и сразу переименовывал его поверх `.bak`/`run.sav.prev` без `FlushFileBuffers`/`fsync`, что при обрыве питания могло оставить нулевой резерв. | Добавил `sync_file_path` (`FlushFileBuffers` на Windows, `F_FULLFSYNC`/`fsync` на POSIX) до `replace_file_atomic`; при ошибке временный файл удаляется. `write_bytes_file` и `slot_write_meta` уже используют `_commit` + `MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)` и утечек дескрипторов не имеют. |

## 3. Верификация

1. **Граф вызовов (`codebase-memory` `trace_path`):** проверены вызывающие для `collect_body_instances` (`app_render_frame.cpp`, `main.cpp`), `IntroFx::step_draw` (`app_ui_dispatch.cpp`) и `write_bytes_file` (`app_floor_io`, `app_save_bridge`, `save_slot`, `main.cpp`). Сигнатуры `.h` не менялись.
2. **Компиляция C++ (`cl.exe /Zs /W4 /WX /wd4244`):** `src/render/intro_ui.cpp`, `src/render/body_instances.cpp`, `src/render/gpu_light_grid.cpp`, `src/app/save_slot.cpp` прошли 4/4 с кодом 0.
3. **Гейты ядра и текста:** `check_core_lock.cmake` (`GIGA_WRITER=marko1olo`) вернул `GIGA_CORE_LOCK=PASS`; `lint_russian_slop.py --strict` для этого отчёта выдал `SLOP_SCORE=0.0` и `HARD_ERRORS=0`.
