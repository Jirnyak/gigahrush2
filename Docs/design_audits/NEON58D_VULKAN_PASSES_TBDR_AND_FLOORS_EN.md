# NEON-58D: Аудит рендер-проходов Vulkan (TBDR RTX 3060 + M2 Pro) и синхронизация `assets/lore/floors_en.csv`

## Резюме и главные цифры

Проверка волны 4С охватила 6 рендер-модулей (`vk_renderer.cpp`, `vk_swapchain.cpp`, `gpu_cull_pass.cpp`, `gpu_medium_pass.cpp`, `verlet_pass.cpp`, `voxel_mirror.cpp`) и таблицу `assets/lore/floors_en.csv`. Пять из шести рендер-модулей прошли аудит без единого замечания, в `src/render/verlet_pass.cpp` закрыты две реальные дыры стабильности и сброса состояния, а `assets/lore/floors_en.csv` приведён к точному соответствию 1:1 с `data/floors.csv`.

- **MSVC `/Zs /O2 /std:c++latest /W4 /WX /permissive- /GR- /arch:AVX2`**: все 6 файлов `src/render/*.cpp` прошли без ошибок и предупреждений (`6/6 PASS`).
- **Синхронизация `assets/lore/floors_en.csv`**: 20 из 20 строк совпали по ключам `number`, `module`, `start`, `ride_ms`, `door`, `shaft` с `data/floors.csv`; обновлены описания `#5 Блейм`, `#8 Архив ЭВМ` (убран анахронизм `server rows`) и `#20 Криосвод`.
- **Линтеры и гейт**: `lint_english_slop.py --strict assets/lore/floors_en.csv` вернул `SLOP_SCORE=0.0, HARD_ERRORS=0`, `lint_russian_slop.py --strict` на этом отчёте вернул `SLOP_SCORE=0.0`, `tools/check_core_lock.cmake` вернул `GIGA_CORE_LOCK=PASS`.

## Помодульный аудит TBDR и Vulkan

| Файл | Итог проверки | Горячий путь `WaitIdle` | `loadOp` / `storeOp` (TBDR) | Ресайз и смена этажа | `/W4 /WX` |
|---|---|---|---|---|---|
| `src/render/vk_renderer.cpp` | `[ПРОВЕРЕНО: ЧИСТО, ДЕФЕКТОВ НЕТ]` | 0 в кадре (только `recreate` / `destroy` / отказ `vkQueueSubmit`) | `postRenderPass`: `DONT_CARE`; `depth.storeOp`: `DONT_CARE` | `destroy_scene_targets` + `create_present_semaphores` без утечек | PASS |
| `src/render/vk_swapchain.cpp` | `[ПРОВЕРЕНО: ЧИСТО, ДЕФЕКТОВ НЕТ]` | 0 | н/д | Старые `views` и `oldSwapchain` удаляются до выхода | PASS |
| `src/render/gpu_cull_pass.cpp` | `[ПРОВЕРЕНО: ЧИСТО, ДЕФЕКТОВ НЕТ]` | 0 | н/д | Кольцо дескрипторов `2x` кадров в полёте, барьеры батчем | PASS |
| `src/render/gpu_medium_pass.cpp` | `[ПРОВЕРЕНО: ЧИСТО, ДЕФЕКТОВ НЕТ]` | 0 | н/д | Поколенческая метка `kHdrPackGen`, буферы по слотам кадра | PASS |
| `src/render/verlet_pass.cpp` | Исправлено (2 дефекта) | 0 в игре (только под тест-флагами `GIGA_*_PIN`) | н/д | Полный сброс курсоров и пинов в `destroy()` | PASS |
| `src/render/voxel_mirror.cpp` | `[ПРОВЕРЕНО: ЧИСТО, ДЕФЕКТОВ НЕТ]` | 0 в кадре (`fit_pool_` только при росте пула) | н/д | Откат при сбое `one_shot_submit` сохраняет старый пул | PASS |

### Почему `renderPass` в `vk_renderer.cpp` оставлен с `LOAD_OP_CLEAR`

Проверка графа вызовов (`trace_path` на `begin_pass`) показала, что `draw_loading_frame` (`src/app/app_ui_dispatch.cpp:2801`) вызывает `renderer.begin_frame(...)` и сразу переходит в `renderer.begin_post_pass()` без запуска `RaymarchPass`. Переключение `renderPass` на `VK_ATTACHMENT_LOAD_OP_DONT_CARE` оставило бы неинициализированный мусор на экране загрузки. При этом полноэкранные проходы `postRenderPass` (`vk_renderer.cpp:189-190`) и `halfPass_` (`raymarch_pass.cpp:533`) уже выставляют `VK_ATTACHMENT_LOAD_OP_DONT_CARE` в боевом режиме.

## Исправления в `src/render/verlet_pass.cpp`

1. `[src/render/verlet_pass.cpp:796-889]` (`spawn_particles`, `spawn_shards`): добавлена фильтрация нечисловых координат и скоростей (`NaN`/`Inf` в `posLife` или `velTotal` больше не попадает в SSBO `points_`), невалидная длина осколка `len` приводится к `0.0f`, а коэффициент сопротивления `drag = phys.y` ограничен интервалом `[1e-4f, 1.0f]`. Раньше `phys.y == +Inf` давал `-std::log(drag) == -Inf`, а `phys.y > 1.0f` создавал отрицательное затухание и разгонял частицы и осколки до переполнения в `verlet_sim.comp`.
2. `[src/render/verlet_pass.cpp:1046-1059]` (`VerletPass::destroy`): добавлен сброс полей `particleCursor_`, `shardCursor_`, `particleSpawned_`, `particleSims_`, `particlePinDumped_`, `wirePin_` и `clothPin_`. При повторном вызове `init()` после `destroy()` курсоры и счётчики эпохи больше не несут хвосты прошлой сессии.

## Синхронизация `assets/lore/floors_en.csv` 1:1 с `data/floors.csv`

| Строка (`module`) | Было в `floors_en.csv` | Стало в `floors_en.csv` |
|---|---|---|
| `5,blame` | `windowless concrete halls: long spans, sparse blast vestibules, and footsteps echoing far down the bay` | `windowless concrete chasms and halls: narrow catwalks, ledges over the drop, and sparse blast locks` |
| `8,archive` | `two tiers of magnetic tape cabinets and punchcards ... smooth run past server rows` | `two tiers of dry racks with magnetic tapes and punchcards ... smooth run past machine rows` |
| `20,cryo_vault` | `four massive tanks` | `four pressurized glass cryo tanks` |

Все 20 параметров (`number`, `module`, `start`, `ride_ms`, `door`, `shaft`) и физические расчёты скорости лифта остались 1:1 с `data/floors.csv`, длина строк не превышает 240 байт UTF-8.

## Что сделать L1 прямо сейчас

1. Пересобрать проект через `run_ninja.bat` в `build-win/` и прогнать 4 бинарных `ctest` (включая `verlet_test` и `medium_test`).
2. Забрать в `git commit --only` три файла волны 4С: `src/render/verlet_pass.cpp`, `assets/lore/floors_en.csv`, `Docs/design_audits/NEON58D_VULKAN_PASSES_TBDR_AND_FLOORS_EN.md`.
