# NEON-22: Аудит и докрутка 4 программ-миниигр и горячего пути Vulkan-рендера

Дата: 2026-12-16
Роль: NEON-22 (T.A.R.S. 100% честность / 80% скепсис)
Стенд верификации: Windows 11, MSVC 2022 (`cl /nologo /Zs /WX /W4 /O2 /permissive- /GR- /std:c++latest`), `cmake` структурные гейты (`check_core_lock`, `check_ladder`), `python tools/gen_program_table.py` ×2.

---

## ЧАСТЬ 1. РЕНТГЕН И ДОКРУТКА 4 МИНИ-ИГР (`src/game/programs/*`)

### 1.1. Контракт `GIGA_BOARD_WRITERS_CEILING` (`237/240`) — честный разбор
Замер `python tools/code_map.py --core`:
- Типов в обращениях к реестру: `81`, с одним писателем: `29`, пар «тип — модуль»: `318`, избыток над одним хозяином: `237` (лимит `240` в `tools/check_source_rules.cmake:2012`).
- Каждый из 5 модулей программ (`dice`, `tape_decrypt`, `relay_logic`, `signal_tuner`, `valve_balance`) имеет изменяемый доступ ровно к 3 общим компонентам ядра (`Session`, `SessionBoard`, `SessionProgramHooks`) и 1 собственному `*State` (избыток по собственному состоянию = `0`).
- **Почему нельзя снизить `237` без правки `core`:** все три компонента (`Session`, `SessionBoard`, `SessionProgramHooks`) требуются контрактом `ProgramModule` в `src/game/session.cpp:101,167` и `src/game/program_window.h` (оба — класс `core`, запрещён к правке роем).
- **Core RFC (предложение хозяину ядра, без правки `core`):**
  1. Вынести указатели хуков (`ai_move`, `forfeit`, `abort`, `outcome_for`) прямо в таблицу `ProgramModule` (`tools/gen_program_table.py`), убрав компонент `SessionProgramHooks` и его `emplace_or_replace` из всех 5 модулей (**−5 писателей**).
  2. Вынести общий хелпер `session_settle(Session&, SessionBoard&, NpcPool&, stake, winner)` и `session_abort(...)` в `src/game/session.cpp` (**−8..10 писателей** по `Session`/`SessionBoard`).

### 1.2. Проверка `kConvMaxOptions = 16` в `relay_logic`
- `RelayLogicMove` содержит 18 значений (`Start`, `Toggle0..Toggle15`, `Leave`) — 17 игровых ходов.
- В `data/dialogue_answers.csv` 4 новые программы пока не подключены к текстовым узлам диалога; все 4 управляются напрямую через выделенные ImGui-доски (`src/app/app_ui_dispatch.cpp:1673-2012`), где `draw_relay_board` держит `relay_toggle_base + i` (`i = 0..15`) и `RelayLogicSlot::*`.
- Контракт с `app_ui_dispatch.cpp` (включая порядок модулей `0..4` в `data/programs.csv` и все имена enum/слотов) сохранён 100%. При будущем подключении `relay_logic` в `dialogue_answers.csv` диалоговый узел должен открывать сеанс (`Start`) и давать `Сдаться` (`Leave`), оставляя 16 тумблеров ImGui-доске (`answerCount <= 2 <= 16 = kConvMaxOptions`).

### 1.3. Найденные и исправленные дефекты (ДО → ПОСЛЕ, прогон 5000 / 2000 сидов)

| Программа (строка CSV) | ДО (подтверждённые баги и статистика) | ПОСЛЕ (после фиксов) |
|---|---|---|
| `tape_decrypt` (`moves=6, lo=2, hi=4`) | `dist==0` (победа в 1 клик): **19.8%** (`991/5000`); `dist==1`: **24.9%** (`1246/5000`); кража победы ИИ: при сборке `cur == target` ход передавался ИИ, и ИИ на `autoFinishAi` мгновенно жал `Commit` и забирал ставку! | `dist==0`: **0**; `dist==1`: **0**; `unsolv`: **0** (5000/5000). Ход при `cur == target` остаётся у собравшего (`TurnContinues` под `ВВОД`), на последнем ходе (`moves_left==0`) — автозачёт победы. |
| `tape_decrypt_evm` (`moves=5, lo=3, hi=4`) | `dist==0`: **8.3%** (`415/5000`); `dist==1`: **45.0%** (`2250/5000`); **неразрешимых (`d >= moves`)**: **1.4%** (`72/5000`, `scramble_hi=5` при `moves=5`); вырожденные маски (`0x00, 0xFF, 0x55, 0xAA, 0x33, 0x0F`) имели диаметр орбиты `< 3`. | `dist==0`: **0**; `dist==1`: **0**; `unsolv`: **0** (5000/5000). Фильтр `rh != target && rh != ~target` оставляет ровно 224 из 256 8-битных масок с гарантированным диаметром орбиты **5**; `scramble_hi` в `data/program_tape_decrypt.csv` выровнен в `4`. |
| `relay_logic` (`4×4, moves=8, lo=4, hi=7, goal=65535`) | Тривиальных `w <= 2`: **14.3%** (`287/2000`) из-за повторных нажатий одной клетки в скрамбле; `d.goal` не маскировался при `side < 4`; баг фолбэка ИИ (`popcount(next)` вместо `popcount(next ^ goal)`); при чётном стартовом весе (`49.1%`) безошибочный GF(2)-ИИ делал победу человека математически невозможной. | `trivial(w<=2)`: **0**; `unsolv`: **0** (2000/2000). Перестановка Фишера-Йетса без повторов + проверка точного `popcount(relay_solution)`; маска `fullMask`; починен фолбэк `popcount(next ^ goal)`; ИИ сохраняет добивание за 1 ход (`w==1`), случайно выбирает бит `sol`, а при `w >= 3` в 10–26% (по фракции) играет локально-жадно. |
| `relay_logic_shitok` (`4×4, moves=9, lo=5, hi=8, goal=0`) | Тривиальных `w <= 2`: **8.7%** (`174/2000`); фатальная чётность `50.4%`. | `trivial(w<=2)`: **0**; `unsolv`: **0** (2000/2000). |
| `signal_tuner` (`range=16, moves=10, lock=95`) | **Смертельный баг 1:** `Leave` вообще не обрабатывался (`turn_kind` возвращал `None` — бесплатный выход без потери ставки!). **Смертельный баг 2:** `trial[12]` содержал 3 неинициализированных нуля (`Start`), а при `start_snr == 0` (**50.5%**, `2524/5000`!) ИИ-радист на 1-м ходе жал `Commit` и сливал ставку. **Смертельный баг 3:** **48.5%** (`2426/5000`) стартов математически неразрешимы (`min_mv > moves`). **Баг 4:** `start_won`: `3/5000`. | `start_won`: **0**; `start_snr==0`: **0**; `unsolv`: **0** (5000/5000). `Leave` обрабатывается до проверки `activeSeat`; `tuner_snr_of` нормирован на `maxErr = (range - 1) * 3` (0% мёртвых зон, честный градиент на осциллографе); генератор стартов гарантирует `minMoves ∈ [3, moves - 2]` и `snr < lock_pct`; `trial[9]` оценивается по `(minMoves, L1Err)`; достижение `snr >= lock_pct` оставляет ход за игроком (`TurnContinues`) под кнопку `ЗАХВАТ`. |
| `signal_tuner_dv` (`range=32, moves=14, lock=97`) | `start_snr == 0`: **49.8%** (`2492/5000`); **неразрешимых**: **64.1%** (`3204/5000`); `start_won`: `1/5000`. | `start_won`: **0**; `start_snr==0`: **0**; `unsolv`: **0** (5000/5000). |
| `valve_balance` (`45..55, step=6, share=3, moves=12`) | `solved <= 2`: **2.1%** (`42/2000`); `Leave` стоял ПОСЛЕ проверки `seat != b.activeSeat` (неактивное место не могло сдаться по контракту `session_act:158`); `r.depth_max` не зажимался. | `fail`: **0**; `solved<=2`: **0** (2000/2000). `Leave` перенесён до `seat != activeSeat`; случайная перестановка знаков `[-, -, +, +]` по 4 магистралям; контроль стартов через `valve_greedy_steps ∈ [3, moves - 1]`; ИИ отбрасывает нулевые ходы и тай-брейкает по центру нормы. |
| `valve_balance_tight` (`48..52, step=3, share=2, moves=16`) | Математически неразрешимых только по сумме давлений: **1.1%** (`56/5000`); не решается ИИ за 16 ходов: **3.1%** (`63/2000`); `solved <= 2`: **4.5%** (`91/2000`). | `fail`: **0**; `solved<=2`: **0** (2000/2000). |

---

## ЧАСТЬ 2. АУДИТ И ХИРУРГИЯ VULKAN-РЕНДЕРА (`src/render/**`)

Базовая сверка с `Docs/swarm_50plus_backlog/reports/wave1_S4.md` и ручная инспекция горячего кадра (`vk_renderer`, `vk_swapchain`, `vk_device`, `vk_buffer`, `raymarch_pass`, `gpu_light_grid`, `prop_pass`, `gpu_cull_pass`, `gpu_medium_pass`, `verlet_pass`, `voxel_mirror`, `imgui_layer`):

### 2.1. Узлы, подтверждённые как чистые (`[ПРОВЕРЕНО: ЧИСТО]`)
- `vkQueueWaitIdle`: **0 вхождений** во всём `src/render/`.
- `postRenderPass` (`src/render/vk_renderer.cpp:190`): уже использует `VK_ATTACHMENT_LOAD_OP_DONT_CARE` (в режиме `skipPost` — `CLEAR`). `depth` (`:132`) — `VK_ATTACHMENT_STORE_OP_DONT_CARE`. `halfPass_` (`src/render/raymarch_pass.cpp:533`) — `VK_ATTACHMENT_LOAD_OP_DONT_CARE`.
- `renderPass` (`hdrImage`, `vk_renderer.cpp:117`): `VK_ATTACHMENT_LOAD_OP_CLEAR` легитимен (кадры меню/без мира не перекрывают `hdrImage` целиком).
- `0×0` swapchain resize/minimize и `VK_SUBOPTIMAL_KHR` (`vk_renderer.cpp:684,708-718,999-1037`, `vk_swapchain.cpp:121-140`): проверка `caps.maxImageExtent`/`currentExtent` выполняется ДО сноса старого свапчейна; `VK_SUBOPTIMAL_KHR` корректно выставляет `framebufferResized = true`. (Наблюдение для будущего: при смене `swapchain_->format` на `recreate` в `vk_renderer.cpp:1063` сейчас только логируется предупреждение без пересборки `postRenderPass`.)
- `gpu_medium_pass.cpp:1189-1196`: два `vkCmdFillBuffer` пишут неперекрывающиеся пары (`kCntPageReq=13..14` и `kCntPageSlots=18..19` из `gpu_medium_pass.h:47-50`) — WAW-хазарда нет.
- `gpu_cull_pass.cpp`: `pending_.reserve(kMaxBatchChunk)` есть (`:105`), кольцевой пул дескрипторов `kCullSetRing` (`:178`) с защитой `safeAge` (`:243`) — утечек нет.
- VRAM <= 4 ГБ (`material_textures.cpp:56-61,596-624,1144-1152,1328+`): авто-выбор всегда даёт `mipSkip >= 1` при `capacity <= 4096 MiB`, OOM-откат до `kMaxAutoMipSkip = 2` + `check_vram_governor` + `mem_untally`.

### 2.2. Реальные дефекты горячего пути, исправленные в `src/render/**`
1. **`src/render/gpu_light_grid.h` + `src/render/gpu_light_grid.cpp` (мерцающие лампы + 0 аллокаций в кадре):**
   - **ДО:** любое мерцание одной статической лампы (`set_static_intensity`) взводило `staticIntensityDirty_` и вызывало `std::memcpy` ВСЕЙ статической таблицы (`staticCount_ * 48 B`) в host-mapped буфер `lightMapped_` + полный линейный скан всех `staticCount_` ламп на изменение `staticAliveBits_`. Кроме того, `uploadedDynLights_` и `bakedRegions_` не резервировались в `init()`, вызывая реаллокации `std::vector` в горячем кадре.
   - **ПОСЛЕ:** добавлен трекинг грязного диапазона `dirtyStaticLo_..dirtyStaticHi_` (`set_static_intensity` / `clear_lights` / `set_static_table`): при мерцании ламп копируется и сканируется на смену `alive`-бита только изменённый срез `[copyLo, copyHi)`. В `init()` добавлены `uploadedDynLights_.reserve(256u)` и `bakedRegions_.reserve(kPatchMaxCells)`.
2. **`src/render/raymarch_pass.cpp:755-762` (убран лишний `vkDeviceWaitIdle` на холодном старте):**
   - **ДО:** на первом кадре при `halfExtent_ == {0, 0}` `record_light` вызывал `vkDeviceWaitIdle(dev_->device)` и `destroy_half_targets()`, хотя ни одного старого half-таргета ещё не существовало.
   - **ПОСЛЕ:** `vkDeviceWaitIdle` + `destroy_half_targets()` выполняются строго при реальном ресайзе (`halfExtent_.width != 0u || halfExtent_.height != 0u`).
3. **`src/render/verlet_pass.cpp:688-710` (чистый TBDR/RTX WAR-барьер в `VerletPass::record_sim`):**
   - **ДО:** на каждом кадре ставился 4-буферный `vkCmdPipelineBarrier` с `VK_PIPELINE_STAGE_HOST_BIT` + `VK_ACCESS_HOST_WRITE_BIT` + `VK_ACCESS_SHADER_READ_BIT` в `srcAccessMask` и лишним `VK_PIPELINE_STAGE_VERTEX_SHADER_BIT` в `dstStageMask` (тормозил перекрытие тайловых вершинных проходов на Apple M2 Pro TBDR и делал избыточный L2-флаш, хотя все 4 буфера `HOST_COHERENT` и `vkQueueSubmit` гарантирует host-write visibility по Vulkan 1.0 §6.9).
   - **ПОСЛЕ:** заменён на один минимальный WAR-барьер по `points_.buffer` (`VERTEX_SHADER_BIT -> COMPUTE_SHADER_BIT`, `srcAccessMask = 0`, `dstAccessMask = SHADER_WRITE | SHADER_READ`).

---

## ЧАСТЬ 3. ВЕРИФИКАЦИЯ

- `python tools/gen_program_table.py` ×2: **PASS, SHA256 MATCH**
  - `src/game/program_table.h`: `de9c65e9d3c6f33c4cc7cf1154402f5684eab66551c256c2eb84d9090f56fa2a`
  - `src/game/program_modules.h`: `532b7f0a585e3403cc2402198d2534837a777a46bc1c8d3bd57d7e2c196512bb`
- `cmake -DGIGA_ROOT=C:/gigahrush2 -P tools/check_core_lock.cmake`: **PASS** (`files=1571 rules=25 core=407 open=985 shell=132 gen=47 locked=17 ratchets=9 writers=1 git=on`)
- `cmake -DGIGA_ROOT=C:/gigahrush2 -P tools/check_ladder.cmake`: **PASS** (`files=491 modules=220 wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 writers=237/240`)
- MSVC `cl /nologo /Zs /WX /W4 /O2 /permissive- /GR- /std:c++latest` (0 errors, 0 warnings):
  - `src/game/programs/tape_decrypt.cpp`: **PASS**
  - `src/game/programs/relay_logic.cpp`: **PASS**
  - `src/game/programs/signal_tuner.cpp`: **PASS**
  - `src/game/programs/valve_balance.cpp`: **PASS**
  - `src/render/gpu_light_grid.cpp`: **PASS**
  - `src/render/raymarch_pass.cpp`: **PASS**
  - `src/render/verlet_pass.cpp`: **PASS**
- Примечание: полная сборка `build-win/` и живой `--shot`/`[gpu-shot]` прогон оставлены L1-интегратору по правилу единого владельца `build-win/`.
