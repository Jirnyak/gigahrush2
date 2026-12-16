# ВОЛНА 1 · ОТЧЁТ СЛОТА S4 — render-props-pass (GH2-0848..GH2-0855)

База истины: `origin/main` @ `856e88a` (2026-12-16). Правок кода не потребовалось:
все 8 тикетов диапазона уже исполнены на HEAD. По правилу §6 онбординга («Нет воды
и фантомов») сдаю вердикты `ALREADY_DONE` без бессмысленных правок.

Эксклюзивный скоуп слота: `src/render/{material_textures,prop_pass,gpu_timer,screenshot,vk_renderer}.*`.
Тикеты GH2-0851/0852/0853 из моего диапазона называют файлы вне скоупа
(`body_atlas.*`, `body_instances.*`, `raymarch_pass.*`) — они закрыты другими
слотами; ниже только сверка факта, без правок.

---

## TICKET: GH2-0848 — аудит синхронизации vk_renderer (T3-HARD)
FILES: src/render/vk_renderer.{h,cpp} — без правок
VERIFIED: `git grep -n vkQueueWaitIdle -- src/render/` → 0 вхождений во всём
`src/render/`. `drawFrame()` держит пер-фреймовые фенсы:
`vkWaitForFences(inFlight)` [vk_renderer.cpp:698], повторный `vkWaitForFences`
на образ свопчейна [vk_renderer.cpp:728], `vkQueueSubmit(..., inFlight[currentFrame])`
[vk_renderer.cpp:963]. Внедрено коммитом `53a7931`
(perf(render,shaders,conduit): Vulkan VkFence, TBDR LOAD_OP_DONT_CARE …).
NOTES: ALREADY_DONE (`53a7931`, [vk_renderer.cpp:698,728,963]). DoD «0
`vkQueueWaitIdle` в drawFrame» выполнен по построению — грубого ожидания в
горячем кадре нет; остался только легитимный `vkDeviceWaitIdle` в
медленных путях (ресайз/перезагрузка текстур/скриншот).

## TICKET: GH2-0849 — kTexQualityAuto на ≤ 4 ГБ VRAM (T2-MED)
FILES: src/render/material_textures.{h,cpp} — без правок
VERIFIED: расчётный тест по порогам `choose_auto_mip_skip`
[material_textures.cpp:596-624, константы :56-61]. Развилки:
`kCapacityFor2K = 6656 МиБ`, `kCapacityFor1K = 3584 МиБ`. Любая карта
`capacity ≤ 4096 МиБ` проваливает условие 2K (`4096 < 6656`), проходит
`>= 3584` → `chosen = 1`; при `capacity < 3584 МиБ` → `chosen = 2` (дефолт).
Итог: на ≤ 4 ГБ авто-выбор всегда `mipSkip ≥ 1`. Плюс страховки: ретрай-цикл
по alloc-fail с подъёмом mipSkip до `kMaxAutoMipSkip=2`
[material_textures.cpp:1144-1152] и VRAM-губернатор `check_vram_governor`
[material_textures.cpp:1328+], понижающий тир при превышении бюджета.
NOTES: ALREADY_DONE (`856e88a`, [material_textures.cpp:596-624,56-61,1144-1152]).

## TICKET: GH2-0850 — live-перезагрузка текстур, 0 утечек VRAM (T2-MED)
FILES: src/render/material_textures.{h,cpp} — без правок
VERIFIED: разбор `reload_tier` [material_textures.cpp:1255-1318]: новые
`VkImage/View/Memory` строятся ДО сноса старых (`build_tier_slots` →
`vkDeviceWaitIdle` → `drop_arrays` → `update_descriptor_set`); при провале
нового тира — rollback с сохранением старого, частичные аллокации чистит
`cleanup_slots` [material_textures.cpp:721-724]. `destroy_slot`
[material_textures.cpp:658-684] освобождает sampler→view→image→memory и
снимает учёт `mem_untally("текстуры материалов (KTX2)")` — утечки байтов
не остаётся. Путь OOM-шагания вниз: `drop_arrays` перед каждым ретраем
[material_textures.cpp:1292], FATAL-аборт вместо утечки, если тир не лёг.
NOTES: ALREADY_DONE (`856e88a`, [material_textures.cpp:1255-1318,658-684,721-724]).
Прогон «5 переключений» требует живого GPU/свапчейна — в этой среде (Linux,
без Vulkan-SDK, `vulkan_core.h` отсутствует) не исполняется; сдан
код-аудит с путями освобождения. Числа `vramUsageBytes` ДО->ПОСЛЕ не сняты —
честная оговорка, не замер.

## TICKET: GH2-0851 — body_atlas: 255 слоёв, UTF-8, fallback (T1-EASY)
FILES: вне эксклюзивного скоупа S4 (`src/render/body_atlas.*`) — правок нет
VERIFIED: `git log -- src/render/body_atlas.cpp` → `1aa8981`
feat(swarm/render-core): GH2-0851 body_atlas — явный потолок слоёв с чистым
фолбэком.
NOTES: ALREADY_DONE (`1aa8981`), закрыт другим слотом; скоуп не нарушен.

## TICKET: GH2-0852 — сортировка/инстансинг prop_pass, переполнение буфера (T2-MED)
FILES: src/render/prop_pass.{h,cpp} — без правок; body_instances.* — вне скоупа
VERIFIED: кламп + лог на обеих шапках инстансов: root cap —
`overflowDropped_` [prop_pass.cpp:771-791] с разовым отчётом
«dropped %u of %u submitted»; dynamic cap — `note_dynamic_overflow`
[prop_pass.cpp:799-835, :1029-1042]. Телесные инстансы идут через ту же
шапку: `body_instances.cpp:82,106` зовут `out.note_dynamic_overflow(...)`
и режутся `kMaxBodyParts` [body_instances.cpp:80,93]. Сортировка —
подсчётная (counting sort по кирпичам, `cursor[b]++` в `sortScratch_`)
[prop_pass.cpp:876-908]: детерминированный порядок вставки, мигания пропов
от нестабильной сортировки нет по построению.
NOTES: ALREADY_DONE (`ea1d33f`/`856e88a`,
[prop_pass.cpp:771-791,799-835,876-908], [body_instances.cpp:80-106]).

## TICKET: GH2-0853 — std140/push-контракты raymarch (T2-MED)
FILES: вне эксклюзивного скоупа S4 (`src/render/raymarch_pass.*`) — правок нет
VERIFIED: `git log -- src/render/raymarch_pass.cpp` → `fc0f752`
feat(swarm/render-core): GH2-0853 std140/push-контракты под static_assert
offsetof; на HEAD: `static_assert(sizeof(MarchUbo) == 80, …)` и
`static_assert(offsetof(MarchUbo, invViewProj) == 0 && …)`
[raymarch_pass.cpp:30-31].
NOTES: ALREADY_DONE (`fc0f752`, [raymarch_pass.cpp:30-31]), закрыт другим слотом.

## TICKET: GH2-0854 — сброс/валидация timestamp queries gpu_timer (T1-EASY)
FILES: src/render/gpu_timer.{h,cpp} — без правок
VERIFIED: сброс — `vkCmdResetQueryPool` в `frame_begin` до render pass
[gpu_timer.cpp:155, комментарий-ловушка на :154]. Валидация дельт:
`delta_ticks` гасит переход через wrap маски (дельта больше полмаски → 0)
[gpu_timer.cpp:13-16], `clamp_ms` прижимает отрицательные/NaN к 0
[gpu_timer.cpp:19-21]. Первый кадр: чтение только при `frameEnded_` +
`pending_` [gpu_timer.cpp:181-183]; ресайз/потеря — `vkGetQueryPoolResults`
без WAIT_BIT, готовность даёт фенс, неуспех уходит в `dropped_`, а не в
битую дельту [gpu_timer.cpp:196-244]. GPU-прогон `[gpu-shot]` в среде
невозможен (нет Vulkan); сдан код-аудит.
NOTES: ALREADY_DONE (`856e88a`, [gpu_timer.cpp:13-21,155,181-183,196-244]).

## TICKET: GH2-0855 — screenshot: UTF-8 пути, BGRA→RGBA, width % 4 (T1-EASY)
FILES: src/render/screenshot.{h,cpp} — без правок
VERIFIED: UTF-8 — запись через `fopen_utf8(path, "wb")`
[screenshot.cpp:86; реализация render_io.h:86-99 (WideCharToMultiByte-путь
на Windows)]. Swizzle — флаг `bgr` по формату свопчейна:
`VK_FORMAT_B8G8R8A8_* → cap.bgr = true` [screenshot.cpp:255-256], в писателе
`dst[0]=s[2]; dst[2]=s[0]` при `bgr`. Ширина `w % 4 != 0` безопасна: PNG-строки
пишутся побайтно (filter byte + RGB по 3 байта) без выравнивающих допущений,
строка чтения — ровно `w*4` [screenshot.cpp:62, 190-225]. `--shot`-прогон с
кириллицей требует Windows/GPU — не исполнялся здесь; сдан код-аудит.
NOTES: ALREADY_DONE (`856e88a`, [screenshot.cpp:86,190-226,255-256]).

---

## ИТОГ
- 8/8 тикетов ALREADY_DONE на `856e88a`; 0 правок в `src/`, 0 новых дверей, 0 комментариев.
- Среда исполнения: Linux-песочница без Vulkan SDK и без MSVC — компиляционные
  DoD (`cl /Zs /W4` 0 warnings) и GPU-прогоны воспроизвести нечем; сдан
  пофайловый код-аудит с точными координатами. Это оговорка о среде, не вердикт о коде.
- Core RFC: дефектов ядра по ходу аудита не найдено.
