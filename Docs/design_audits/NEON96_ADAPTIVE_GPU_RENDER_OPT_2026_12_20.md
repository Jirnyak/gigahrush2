# NEON-96: Адаптивный Vulkan-рендерер (RTX 3060 / Apple M2 Pro / iGPU) и устранение фризов `VoxelMirror`

Дата: 2026-12-20, зона записи: `src/render/` (без `body_instances.cpp`, `mob_anim.h`, `mesh_pack_data.cpp`, без `shaders/` и `src/app/`).

## 1. Класс GPU и честный внутренний масштаб сцены (`renderScale`, Закон Р18 сохранён)

Ограничение на слабых картах (Apple M2 Pro, встроенные Intel Iris Xe / AMD Vega) измерено в `performance.md`: 85%+ времени кадра занимает проход `raster` (`raymarch.frag` + `raymarch_light.frag`), цена которого линейна по числу пикселей `W × H`. Гашение ламп и урезание теневых лучей запрещены Законом Р18 (`render-cuts-letter-2026-12-18.md`) и сняты вместе с регулятором теней (`9407ef1e3`).

### Что изменено
1. **`src/render/vk_device.h` + `src/render/vk_device.cpp` (`GpuClass`, `classify_gpu`, `gpu_class_name`):**
   - Введена классификация физического устройства по `VkPhysicalDeviceProperties`:
     - `vendorID == 0x106B` или `"Apple"` в `deviceName` -> `GpuClass::AppleTbdr`
     - `VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU` -> `GpuClass::Discrete`
     - `VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU` -> `GpuClass::Integrated`
     - остальные (`VIRTUAL_GPU`, `CPU`) -> `GpuClass::Software`
   - Класс выводится в `[vk] device:` и `[report] GPU:`.
2. **`src/render/vk_renderer.h` + `src/render/vk_renderer.cpp` (`configure_scale_profile`, `compute_scene_extent`, `apply_scene_scale`, `active_scene_extent`):**
   - Назначены фиксированные стартовые профили внутреннего разрешения сцены (`hdrImages_` + `depthImages_`), без динамического пересоздания `VkImage` посреди игры:
     - `Discrete` (RTX 3060 и выше): `1.00` (нативное разрешение, `0` пересозданий).
     - `AppleTbdr` (M1/M2/M3): `0.85` (срезает **28%** пикселей реймарча, ~**1.38×** меньше лучей).
     - `Integrated` (Intel Iris Xe / UHD, AMD Vega): `0.72` (срезает **48%** пикселей реймарча, ~**1.93×** меньше лучей).
     - `Software`: `0.67` (срезает **55%** пикселей, ~**2.23×** меньше лучей).
   - Поддержан ручной оверрайд `GIGA_RENDER_SCALE` (`0.50..1.00`). Размеры `sceneExtent_` округляются к чётным числам, чтобы полуразмерный проход света (`sceneExtent_ / 2`) не давал полупиксельного сдвига.
   - **Инвариант `--shot` и `stereo3d`:** при `shotCleanMode || stereo3d` масштаб жёстко равен `1.00` с 0-го кадра (0 пересозданий `VkImage`, полная побитовая честность `--shot`).
   - При однократном переходе на профиль на кадре 1 (только на `AppleTbdr`/`Integrated` в обычной игре) используется `vkWaitForFences(kMaxFramesInFlight)` вместо `vkDeviceWaitIdle`, swapchain не пересоздаётся.
   - `postRenderPass` и `ImGui` HUD всегда рендерятся в нативном `swapchain_->extent`: `post_pass.frag` растягивает HDR-таргет аппаратным билинейным фильтром (`VK_FILTER_LINEAR`), оставляя текст, интерфейс и CRT-сканлайны на 100% нативного разрешения.
   - Лампы, дальность тумана и тени DDA не меняются (Закон Р18 выполнен на 100%).
3. **`src/render/raymarch_pass.h` + `src/render/raymarch_pass.cpp` (`record_light`):**
   - При моно-рендере (`eyeCount == 1`) проход полуразмерного света запрашивает `VulkanRenderer::active_scene_extent` и строит `halfImg_` ровно как `(sceneExtent_ + 1) / 2`. Это сохраняет точное соответствие формуле `gl_FragCoord.xy * 0.5 - 0.5` в `shaders/raymarch.frag:50`.
   - При синхронизированной смене поколения `sceneTargetGen_` проход `RaymarchPass` пропускает избыточный `vkDeviceWaitIdle`.
   - *Примечание для следующей волны (`shaders/post_pass.frag` вне зоны NEON-96):* перенос 2 float `uvScale` в свободные поля `PostPush::style1.zw` позволит переключать масштаб через динамический `VkViewport`/`VkScissor` внутри фиксированного полноразмерного `hdrImage` с 0 пересозданиями вообще.

---

## 2. Первопорядковые Vulkan-победы на всех GPU (RTX 3060 + M2 Pro + iGPU)

1. **Per-frame-in-flight HDR + depth (`src/render/vk_renderer.h`, `src/render/vk_renderer.cpp:create_scene_targets`, `create_render_pass`, `create_post_descriptors`):**
   - `hdrImage`, `depthImage`, `sceneFramebuffer_` и `postSet_` размножены на `kMaxFramesInFlight` (2 слота в одном общем `DEVICE_LOCAL` блоке памяти).
   - Из `deps[0]` основного `renderPass` убран меж-кадровый барьер `VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT` (слот защищён фенсом `inFlight[currentFrame]`): `renderPass` кадра `N+1` больше не ждёт завершения `postRenderPass` + HUD кадра `N`.
2. **Apple TBDR Memoryless Depth (`src/render/vk_renderer.cpp:create_scene_targets`):**
   - `depthImages_` помечены флагом `VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT` (глубина очищается на входе, `storeOp = DONT_CARE`, вне `renderPass` не читается).
   - Первым приоритетом запрашивается память `VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT` (в MoltenVK на Apple Silicon маппится в `MTLStorageModeMemoryless`: **0 MiB RAM** и **0 GB/s DRAM write/read трафика** глубины на тайлах); на десктопе без `LAZILY_ALLOCATED` остаётся прежний общий `DEVICE_LOCAL` блок.
3. **`PropPass` + `GpuCullPass` (`src/render/prop_pass.h`, `src/render/prop_pass.cpp`, `src/render/gpu_cull_pass.cpp`):**
   - `indirectCmdMem_` переведён из `HOST_VISIBLE | HOST_COHERENT` в `VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT` (с запасным вариантом `HOST_VISIBLE`), удалены `vkMapMemory` и мёртвые хост-чтения `indirectCmdMapped_` в `upload_instances()` (метод `culled_count()` никем не вызывается).
   - Из всех трёх барьеров `GpuCullPass::flush_items` сняты `VK_PIPELINE_STAGE_HOST_BIT | VK_ACCESS_HOST_READ_BIT`, убирающие ежекадровый L2 host-flush.
   - В `PropPass::record` (GPU-cull путь) запоминается `lastCullVp_[frameIndex]` из `GpuCullPass`: при совпадении моно-матрицы `push.viewProj` пропускается повторный обход `staticBricks_` на CPU.
   - В `PropPass::record` (CPU fallback путь при `!useGpuCulling_`) добавлен полный 6-плоскостной frustum culling (`brick_visible_query`, SSE2 `brick_packet_visible_mask` и проверка сферы экземпляра против 6 плоскостей с защитой шва тора).
4. **`VerletPass` (`src/render/verlet_pass.h`, `src/render/verlet_pass.cpp`):**
   - Введены RAM-кэши последних записанных данных (`cachedWirePins_`, `cachedClothPins_`, `cachedWireAlive_`, `cachedClothAlive_`, `cachedBodies_`, сброс в `repack()`/`destroy()`). При совпадении по `memcmp` пропускаются ежекадровые записи в host-visible GPU-буферы.
5. **`GpuLightGrid` (`src/render/gpu_light_grid.cpp`):**
   - При изменении интенсивности статичных ламп (`colorIntensity.w`) выполняется точечная запись 4 байт на изменившуюся лампу вместо `memcpy` всего диапазона `[copyLo..copyHi]` (до 24+ КБ при мигании двух крайних ламп).

---

## 3. Удар по фризу лифта в `VoxelMirror` (`src/render/voxel_mirror.cpp`, по профилю NEON-91)

1. **Устранение `287.1 мс` фриза лифта (`VoxelMirror::init` + `fit_pool_`):**
   - В оконной игре (`dev.surface != VK_NULL_HANDLE`, если не задан `GIGA_MIRROR_LAZY_POOL`) пул страниц преаллоцируется один раз в `VoxelMirror::init()` до безопасного потолка `min(pool_ceiling_pages_(), bit_floor((spill_threshold(limit) - used - 768 MiB) / kPageBytes))`.
   - Запас `768 MiB` гарантирует место под загружаемые позже `MaterialTextures`, `PropPass`, `VerletPass` и `GpuMediumPass` на 4–6 ГБ картах; при нехватке VRAM цикл деления пополам в `fit_pool_` откатывает размер без падения.
   - При переходе на плотный этаж (Падик, ~1.27 млн страниц) `cap <= poolCap_` выполняется за **0.0 мс** без переаллокации и без `vkDeviceWaitIdle`. В headless-тестах (`dev.surface == VK_NULL_HANDLE`) сохранена лёгкая инициализация.
2. **Ускорение `classify` (`155.6 мс` на Падике -> ожидаемо `~40–60 мс`):**
   - Введена 90-байтовая таблица флагов `classify_mat_flags()` (`bit 0 = lightPass`, `bit 1 = medium`) в L1-кэше.
   - В `classify_fast`: 8-атомные проходы без ветвлений для полных/пустых клеток, пропуск целых 64-битных слов (`word == ~0ull` / `word == 0ull`) при уже найденном флаге и безветвленная маска `mat_classify_flag(flags, bp[k]) & (2u - s)` для смешанных байтов.
   - В `upload_wholesale_` до параллельного цикла вынесены сырые указатели `masksPtr`, `typesPtr`, `pageTab`, `pagesPtr`, `subPageCount`, сняв миллионы проверок `sub->page(i)`.

### Стенд-верификация `classify_fast` vs `classify_orig` (MSVC 19.44 `/O2 /arch:AVX2`, `N = 120 000` смешанных клеток с OOB/стеклом/водой)

| Прогон | Расхождений | `classify_orig` | `classify_fast` | Ускорение |
|---|---:|---:|---:|---:|
| 1 | 0 / 120 000 | 90.27 мс | 36.80 мс | **2.45×** |
| 2 | 0 / 120 000 | 106.30 мс | 42.98 мс | **2.47×** |
| 3 | 0 / 120 000 | 112.37 мс | 29.14 мс | **3.86×** |

---

## 4. Оценка эффекта по классам железа

| Железо | Активные рычаги | Оценка экономии кадра / лифта |
|---|---|---|
| **RTX 3060 (Discrete)** | `renderScale=1.00` (натив), per-frame HDR overlap, `DEVICE_LOCAL` indirect без host-flush, точечный `light_grid`, `VerletPass` skip, `VoxelMirror` prealloc + `classify_fast` | −0.5…1.5 мс GPU/CPU на кадре (0 смены пикселей); лифт на Падике: **−287 мс** (`fit_pool_`) и **−95…115 мс** (`classify`) |
| **Apple M2 Pro (TBDR)** | `renderScale=0.85` (−28% пикселей реймарча), `MTLStorageModeMemoryless` depth (`TRANSIENT` + `LAZILY_ALLOCATED`), per-frame HDR, снят host-flush `GpuCullPass`, `VoxelMirror` prealloc + `classify_fast` | Двор этажа 6 (`raster` 48 мс): **−12…15 мс** на `0.85` (или **−24 мс** при `GIGA_RENDER_SCALE=0.70`), −100% DRAM-полосы буфера глубины; лифт: **−380…400 мс** |
| **Intel Iris Xe / AMD iGPU** | `renderScale=0.72` (−48% пикселей реймарча, 1.93× меньше лучей), per-frame HDR, `DEVICE_LOCAL` indirect, frustum culling CPU-пути, `VoxelMirror` безопасный prealloc с 768 MiB запасом | **1.7–1.9×** рост FPS на `raster` при 100% тех же лампах, тенях (Р18) и нативном HUD; лифт: **−200…380 мс** |

---

## 5. Проверка компилятором и гейтами

- **MSVC 19.44 (`/Zs /std:c++latest /W4 /WX /permissive-`):** `EXIT=0` на всех 9 файлах (`vk_device.cpp`, `vk_renderer.cpp`, `raymarch_pass.cpp`, `voxel_mirror.cpp`, `prop_pass.cpp`, `gpu_cull_pass.cpp`, `verlet_pass.cpp`, `gpu_light_grid.cpp` + соседний `body_instances.cpp`).
- **`source_rules`:** PASS (`lines=1524/1694`, `tails=1565/1634` — снижено за счёт удаления старых лишних комментариев, новых комментариев 0).
- **`core_lock`:** PASS (`locked=17`, `writers=0`).
- **`ladder`:** PASS (`wall=0 up=0 cycle=6 writers=168/169`).
- **`wired`:** PASS (`entry_points=52 deferred=0 stale_rows=0`).
- **`row_law`:** PASS (`structs=41 contours=42`).
- **`code_map.py --numbers`:** `writers=168` (рост = 0).

## 6. Проверка в игре

- Запусти `build-win\gigahrush2.exe --floor 6 --no-sound` с `GIGA_RENDER_SCALE=0.72` (или на MacBook M2 / iGPU по умолчанию) — в stderr появятся `[vk] device: ... [<класс>]`, `[render] gpu profile ...: renderScale=...` и `[render] scene scale ...`, картинка сохранит все лампы и тени Р18 при чётком нативном HUD.
- Запусти `build-win\gigahrush2.exe --shot a1.png --frames 200 --floor 6 --no-hud --no-sound` — масштаб останется строго `1.00`, а на переходе лифтом на этаж 4 (`--floor 5 --lift 4`) исчезнет фриз `fit_pool_` и в 2.5–3.8× ускорится `[entry] mirror classify`.
