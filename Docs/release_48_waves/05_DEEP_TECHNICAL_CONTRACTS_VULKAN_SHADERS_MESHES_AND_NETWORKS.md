> **ЗАКОН ЯДРА — ПРОЧТИ ДО ЭТОГО ФАЙЛА** (вставка по слову владельца Jirnyak, 2026-12-14). Полный текст
> с примерами и строгими обоснованиями — `Docs/00_CORE_LAW_READ_FIRST.md`; выше него — только `AGENTS.md`.
> Коротко: ядро — язык, минимальный базис ортогональных агностичных систем; механики — теоремы на этом
> языке. Весь код игры, контент и системы говорят с миром только словами ядра. Повтор кода в модулях —
> благо; две системы ядра, делающие похожее, — брак, слить. Обход языка — запись материи мимо `put_*`,
> вопросы к реестру из модуля, своя система рядом с ядром, заплатка под вид — запрещён: ядро должно знать
> о себе всё. Держит компилятор: остановила сборка — не обходи, спроси владельца, какого слова не хватает.
> Правила этого файла, которые расходятся с `AGENTS.md`, недействительны.

# ⚙️ Том 05 — Глубокие Технические Контракты: Vulkan, Шейдеры, Сжатие Буферов, glTF 2.0 `.glb`, Сети `networks.csv`, Mod SDK и Кооп-Протокол

> **Навигация:** [Том 00 · Общий Пул 48 Волн](00_MASTER_48_WAVES_INDEX.md) | [Том 01 (`W01–W12`)](01_ECHELON_1_2_VISUAL_OVERHAUL_AND_VRAM_SHIELD_W01_W12.md) · [Том 02 (`W13–W24`)](02_ECHELON_3_4_CORE_CLOSURE_AI_AND_3D_NOITA_GAMEFEEL_W13_W24.md) · [Том 03 (`W25–W36`)](03_ECHELON_5_6_FLOORS_ECOSYSTEM_AUDIO_AND_DEMO_W25_W36.md) · [Том 04 (`W37–W48`)](04_ECHELON_7_8_EARLY_ACCESS_MODDING_COOP_AND_1_0_W37_W48.md) · **Том 05 (Техконтракты)** · [Том 06 (Мины, Карточки и `W49–W60`)](06_ZERO_GUESSING_EXECUTION_CARDS_AND_FAILURE_MINES.md)
> **Назначение:** низкоуровневая побайтовая спецификация всех ключевых узлов `W01–W48`, чтобы любой исполнитель, взявший волну из общего пула, сразу имел готовые `struct`, `static_assert`, битовые маски, GLSL-контракты, формулы и барьеры Vulkan без гадания и обратного инжиниринга.

---

## 1. БАЙТОВЫЙ КОНТРАКТ `LightGridCell` (`W09`: `128 MiB → 64 MiB` + 1 КЭШ-ЛИНИЯ GPU)

### 1.1. Сравнение раскладки ДО и ПОСЛЕ
- **Было (`256 Б × 262 144 = 64 MiB` × 2 буфера = `128 MiB`):**
  - `count` (`4 Б`) + `pad[3]` (`12 Б`) + `uint32_t lightIndices[60]` (`240 Б`) = `256 Б` (2 кэш-линии GPU по 128 Б; верхние 16 бит каждого индекса всегда равны `0`!).
- **Станет (`128 Б × 262 144 = 32 MiB` × 2 буфера = `64 MiB`):**
```cpp
// src/render/gpu_light_grid.h (и зеркало в shaders/light_grid.comp + volumetric_fog.glsl)
inline constexpr std::uint32_t kLightCellSlots = 60u;
inline constexpr std::uint32_t kLightCellPackedWords = kLightCellSlots / 2u; // 30

struct alignas(16) LightGridCell {
    std::uint32_t count;                             // 0..60
    std::uint32_t flags;                             // резерв под маску динамических/эмиссивных ламп
    std::uint32_t packedIndices[kLightCellPackedWords]; // 2× uint16 в каждом uint32
};
static_assert(sizeof(LightGridCell) == 128u, "ровно 1 кэш-линия GPU 128 Б");
static_assert(kLightCellSlots <= 60u && (kLightCellSlots & 1u) == 0u);
```
### 1.2. Запись в `shaders/light_grid.comp` и чтение в `shaders/volumetric_fog.glsl`
```glsl
// Запись пары слотов k (0..59) внутри одного compute-потока ячейки (без race!):
uint lo = (k0 < cnt) ? localIdx[k0] : 0xFFFFu;
uint hi = (k1 < cnt) ? localIdx[k1] : 0xFFFFu;
uGridCells[cellIdx].packedIndices[w] = (lo & 0xFFFFu) | ((hi & 0xFFFFu) << 16u);

// Чтение без ветвлений в surface_light / march_volumetric_fog:
uint word = uGridCells[cellIdx].packedIndices[k >> 1u];
uint lightIdx = ((k & 1u) != 0u) ? (word >> 16u) : (word & 0xFFFFu);
if (lightIdx >= uPointLightCount) continue;
```
- **Инвариант безопасности:** `static_assert` на `kMaxPointLights <= 65534u` (`0xFFFFu` = sentinel «нет лампы»). На самом плотном этаже (`F4 Padic`) всего `15 496` ламп (`< 24%` потолка!).

---

## 2. БАЙТОВЫЙ КОНТРАКТ `VoxelMirror` `uPagePool` И СХЛОП ОДНОРОДНЫХ СТРАНИЦ (`W07`: `-850 MiB` НА F4)

### 2.1. Диагностика и схлоп `sub_field_collapse_uniform`
1. Каждая макроклетка `ci` (`0 .. 2 097 151`) имеет 64-байтную маску `SubMask` (`uint64_t words[8]`, 512 бит).
2. Алгоритм прохода по `SubField<CellType>` перед загрузкой на GPU:
```cpp
struct PageCollapseStats {
    std::uint32_t totalBefore = 0;
    std::uint32_t collapsedAir = 0;
    std::uint32_t collapsedUniform = 0;
    std::uint32_t keptTwoMat = 0;
    std::uint32_t keptMultiMat = 0;
};

// Проходим ТОЛЬКО ненулевые биты маски через std::countr_zero (tzcnt):
inline bool check_uniform_occupied(const SubMask& mask, const CellType* page,
                                   CellType& outMat, bool& outTwoMat) {
    CellType m0 = kCellAir, m1 = kCellAir;
    bool has0 = false, has1 = false;
    for (int z = 0; z < 8; ++z) {
        std::uint64_t w = mask.z[z];
        while (w != 0ull) {
            const int bit = std::countr_zero(w);
            w &= (w - 1ull);
            const CellType m = page[(z << 6) | bit];
            if (!has0) { m0 = m; has0 = true; }
            else if (m != m0) {
                if (!has1) { m1 = m; has1 = true; }
                else if (m != m1) { outTwoMat = false; return false; }
            }
        }
    }
    if (!has0) { outMat = kCellAir; outTwoMat = false; return true; }
    if (!has1) { outMat = m0; outTwoMat = false; return true; }
    outTwoMat = true;
    return false;
}
```
### 2.2. Упаковка `uPagePool` в `1 байт/субвоксель` (`512 Б/стр.`) и гранулярность `32 MiB`
- В `uPagePool` хранится `uint32_t words[128]` на страницу (`128 × 4 Б = 512 Б`).
- Индексация в `shaders/raymarch.frag` (`sub` в `0..511`):
```glsl
uint word = uPagePool[pageIdx * 128u + (sub >> 2u)];
uint mat = (word >> ((sub & 3u) * 8u)) & 0xFFu;
```
- **Политика роста `fit_pool_`:**
  - `kStepPages = 65536u` (`65536 × 512 Б = 32 MiB` шаг).
  - При `keep == false` (загрузка нового этажа): сначала `vkDeviceWaitIdle(dev.device)` → `destroy_tallied_buffer(dev, pagePool_, "voxel-mirror page-pool")` → расчёт `capPages = max(kStepPages, align_up(need + need / 8u, kStepPages))` → `create_tallied_buffer(...)`. **Гарантирует 0 двойных пиков памяти!**
  - При `keep == true` (игрок разрушил стену в живом кадре и кончился 12.5%-ный запас): безопасное расширение на `+kStepPages` с `vkCmdCopyBuffer` старых страниц.

---

## 3. КОНТРАКТ `PropPass` STATIC/DYNAMIC SPLIT И GPU CULLING (`W09`: `64 MiB → ~5 MiB`)

### 3.1. Раздельные буферы вместо двойных 16-мегабайтных массивов
1. `staticInstBuf_` (1 экземпляр на GPU, НЕ дублируется на 2 кадра!): обновляется только при `propsChanged` через `staging` и `vkCmdCopyBuffer`. Начальная ёмкость `16 384` инстансов (`1.0 MiB`), шаг роста `16 384` (до `kRootPropInstances = 131 072`).
2. `dynInstBuf_[kMaxFramesInFlight]` (2 кадра, `HOST_VISIBLE | DEVICE_LOCAL` или staging): начальная ёмкость `8 192` инстансов (`0.5 MiB × 2 = 1.0 MiB`), шаг роста `8 192` (до `kMaxBodies`).
3. `culledInstBuf_[kMaxFramesInFlight]` (результат `cull.comp`): начальная ёмкость `16 384` инстансов (`1.0 MiB × 2 = 2.0 MiB`); если `atomicAdd(drawCmd.instanceCount, 1)` превысил текущую ёмкость, `cull.comp` пишет флаг `overflowMask = 1`, и на следующем кадре буфер расширяется с шагом `16 384` — **0 выходов за границу памяти и `-59 MiB` экономии на старте!**

### 3.2. Барьеры синхронизации (`VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT → DRAW_INDIRECT | VERTEX_INPUT`)
- После `cullPass.dispatch(...)` обязателен строгий `VkMemoryBarrier`:
  - `srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT`
  - `dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT`
  - `srcStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT`
  - `dstStageMask = VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_INPUT_BIT`
  - Никаких `VK_PIPELINE_STAGE_ALL_COMMANDS_BIT`! Проверяется `Vulkan Sync Validation = 0 errors` (`W41`).

---

## 4. КОНТРАКТ `ViewmodelPass` И ПАЙПЛАЙН РЕНДЕРА (`W01`)

### 4.1. Матрица проекции и ортонормированный базис (без `Z = up` хардкода!)
- `vmProj = perspective_vk(vmFovRad, aspect, 0.02f, 4.0f)` с `vmFovRad = std::clamp(worldFovRad * 0.72f, 0.907f, 1.117f)` (`52°..64°`).
- Позиция каждого предмета в мире для `PropInstance::origin`:
  ```cpp
  const vec3 worldOrigin = in.camPos
      + in.camRight   * (anchor.x + swayPos.x + bobPos.x + recoilPos.x + wallPos.x)
      + in.camForward * (anchor.y + swayPos.y + bobPos.y + recoilPos.y + wallPos.y)
      + in.camUp      * (anchor.z + swayPos.z + bobPos.z + recoilPos.z + wallPos.z);
  ```
- Ориентация `PropInstance::rot`: `quat_from_basis(camRight, camForward, camUp) * quat_euler(pitch, roll, yaw)` — где углы `pitch/roll/yaw` суммируют базовый угол хвата + sway + recoil + wallPullback + meleeArc + reloadTilt.
- **Почему `worldOrigin` именно в мировых координатах:** `prop.vert` вычисляет `vWorldPos = nearest_image(inOrigin, camPos, torus) + localPos` и `gl_Position = pc.viewProj * vec4(world, 1.0)`. Передавая `pc.viewProj = vmProj * camView`, мы **не меняем ни строчки в `prop.vert`/`prop.frag`**, получаем идеальную проекцию без «рыбьего глаза» и **100% честное мировое освещение `LightGrid` + воксельные тени прямо на стволе!**

### 4.2. Контракт `vmRenderPass`
- `Attachment 0 (HDR Color)`: `loadOp = LOAD`, `storeOp = STORE`, `initialLayout = COLOR_ATTACHMENT_OPTIMAL`, `finalLayout = COLOR_ATTACHMENT_OPTIMAL`.
- `Attachment 1 (Depth D32_SFLOAT)`: `loadOp = CLEAR` (`1.0f`), `storeOp = DONT_CARE`, `initialLayout = DEPTH_STENCIL_ATTACHMENT_OPTIMAL`, `finalLayout = DEPTH_STENCIL_ATTACHMENT_OPTIMAL`.
- **Порядок проходов кадра:**
  1. `World` (`raymarchPass`)
  2. `Bodies` (`propPass`, `Dynamic`)
  3. `Props` (`propPass`, `Static`)
  4. `DrawPhysics` (`verletPass`: провода, полотна, осколки, частицы)
  5. `GasPass` (`W11`, `half-res` композит поверх глубины мира/NPC)
  6. **`Viewmodel` (`vmRenderPass`: очистка depth → руки, оружие, фонарик, дульная вспышка)**
  7. `PostPass` (`post_pass.frag`: блум, CRT-кривизна, сканлайны, виньетка, фосфор)
  8. `ImGui` (HUD, терминал Хрущнет, настройки, консоль)

---

## 5. БИНАРНЫЙ СТАНДАРТ ПРОПОВЫХ 3D `.glb` + `256×256` АТЛАСОВ (`W02–W04`)

Все 22+ новые модели обязаны проходить 7 автоматических проверок валидатора до регенерации `gen_mesh_pack.py`:
1. **Формат:** валидный `glTF 2.0` binary (`.glb`, magic `glTF`, `version = 2`, 4-байтное выравнивание JSON и BIN чанков, ровно 1 меш-примитив `TRIANGLES`, `POSITION` VEC3 float, `NORMAL` VEC3 float, `TEXCOORD_0` VEC2 float, `INDICES` `UNSIGNED_SHORT`/`UNSIGNED_INT`).
2. **Оси:** циклическая формула `tools/gen_mesh_pack.py`: `(engine_x, engine_y, engine_z) = (gltf_z, gltf_x, gltf_y)` — лицевая сторона (экран терминала, дверца плиты/щитка, сиденье дивана, этикетка тушёнки) строго на **`+engine_y`** (`+gltf_x`), верх строго на **`+engine_z`** (`+gltf_y`).
3. **Центровка и габариты:** bbox строго симметричен относительно `(0, 0, 0)` с точностью `<= 1 мм`, реальный размер в метрах соответствует `data/props.csv` (`size_x_m`, `size_y_m`, `size_z_m`).
4. **Обход и нормали:** `100%` треугольников имеют ненулевую площадь (`area >= 1e-7`) и сонаправлены с авторской нормалью (`dot(cross(b-a, c-a), n) > 0`).
5. **UV-гигиена:** `100%` UV лежат в `[0.004, 0.996]`, отступ между UV-островами `>= 2 px` на сетке `256×256` (0 кровотечения мипов после `W09` `BodyAtlas` мип-цепочки!).
6. **Атлас:** строго `256×256` PNG RGB (8 бит/канал, 0 альфа-мусора, `gen_mesh_pack.py` выставляет `slot = 0` «как нарисовано»); обязательный baked AO по швам и рёбрам + советская приглушённая палитра (0 кислотных `S > 0.85`).
7. **Полигональный бюджет:** малые предметы `180–350` треуг., мебель/сантехника `320–560` треуг., сложные станки/терминалы `550–650` треуг.

---

## 6. КОНТРАКТ MOD SDK `mod.json` (`W44`) И КООП-ПРОТОКОЛА LISTEN-SERVER (`W45–W46`)

### 6.1. Схема `mods/<mod_id>/mod.json` (0 C++ перекомпиляции, 100% песочница данных)
```json
{
  "schema_version": 1,
  "id": "soviet_boiler_pack",
  "title": "Советский Индустриальный Пак",
  "version": "1.0.0",
  "min_game_version": "0.1.0",
  "csv_append": [
    "data/items.csv",
    "data/props.csv",
    "data/perks.csv",
    "data/speech_lines.csv"
  ],
  "lore_append": {
    "bloknet_ru": "assets/lore/bloknet_board.tsv",
    "bloknet_en": "assets/lore/bloknet_board_en.tsv"
  },
  "models_dir": "assets/models/props",
  "textures_dir": "data/textures",
  "floor_blueprints": [
    "floors/custom_pump_station.json"
  ]
}
```
- **Безопасность:** мод может только **дописывать** новые строки по уникальным строковым `id` и добавлять ассеты; перезапись системных путей `../` запрещена (`canonical path check`), любой невалидный CSV/GLB пропускается с ясной строкой в `logs/mods.log` без краша игры!

### 6.2. Сетевой протокол Listen-Server 2–4 игрока (`W45–W46`)
1. **Модель времени:** авторитетный сервер тикает `simTick` на `60 Гц`, рассылает снимки `ServerSnapshot` на `20–30 Гц` по `SteamNetworkingSockets` (два канала: `Reliable` для разрушений вокселей/сетей/диалогов/инвентаря, `Unreliable` для позиций тел и проектайлов).
2. **Сжатие дельт субвокселей (`VoxelDeltaPacket`):**
   - Каждая мутация мира (`carve`, `put_bits`, `pour_matter`, `stain`) кодируется компактной записью `{ uint32_t ci; uint64_t maskXor[8]; uint8_t matId; }` + `LZ4`-сжатие пакета — одиночный выстрел в стену весит **`~24 байта`** по сети!
   - При подключении нового клиента на уже частично разрушенный этаж хост отправляет только дельту `dirtyFromGen` (`W12`!) поверх того же детерминированного сида генератора — подключение к этажу занимает **`< 300 мс` и `< 150 КБ` трафика**!
3. **Предсказание и компенсация лага:** клиент локально предсказывает своё движение (`controller`), поворот и отдачу `ViewmodelPass`; сервер сверяет `inputSeq` и плавно (за `80 мс`) корректирует дрейф `> 0.08 м`.


---

## 7. КОНТРАКТ `half-res GasPass` (`W11`: `21 ms → <= 2.5 ms`) И BILATERAL COMPOSITE

### 7.1. Разделение масок занятости (`uSolidOcc` vs `uGasOcc`) и октантный `uGasSummary`
Главная причина просадки кадра до `21 ms` на `F4 Padic` при утечке газа — единая маска `uOcc`, в которой 1 молекула газа сбрасывала brick-skipping `8×8×8` для твёрдых лучей `raymarch.comp` и `shadow_march.glsl`.
```cpp
// В src/render/voxel_mirror.h — раздельные битовые маски бриков 16^3:
struct BrickOccupancyBuffers {
    VkBuffer solid_occ;    // бит = 1 только если в брике есть непрозрачный твёрдый субвоксель
    VkBuffer gas_occ;      // бит = 1 если в брике есть дым/газ/пар/огонь/туман Самосбора
    VkBuffer gas_summary;  // 8 байт на макроклетку (8 октантов 4x4x4 по 1 байту: плотность + тип)
};
```
- `raymarch.comp` и `shadow_march.glsl` читают **исключительно `uSolidOcc`** и проверяют 5 бит `uClass` — чистый газ пропускается за `0` лишних чтений `uPagePool`, возвращая мгновенный brick-skipping!
- Новый `GasPass` запускается на текстуре половинного разрешения `(W/2) × (H/2)` (`VK_FORMAT_R16G16B16A16_SFLOAT`, RGB = рассеянный свет, A = пропускание `transmittance`):
  1. Читает `half_depth = max(d00, d10, d01, d11)` (консервативный min/max глубины из `Raymarch + PropPass`, так чтобы NPC и 3D-пропы корректно обрывали луч газа и **честно тонули в тумане**!).
  2. Марширует только по брикам, где `uGasOcc == 1`, делая шаг по октантам `uGasSummary` (в 8× меньше чтений SSBO!).
  3. Проход `gas_composite.frag` на полном разрешении делает depth-aware bilateral upsample по 4 соседям `half-res` (веса `exp(-abs(z_full - z_half) * kDepthSharpness)`), исключая светлые ореолы вокруг рук `ViewmodelPass` и силуэтов NPC.

---

## 8. КОНТРАКТ ЛОКАЛЬНОГО ПАТЧА `LightGrid` ПРИ `CARVE` (`<= 0.8 ms`) И `OOM-Shield` (`W08`, `W12`)

### 8.1. Инкрементальное обновление света вокруг пролома стены
```cpp
struct DirtyLightBox {
    int32_t min_cx, min_cy, min_cz; // границы в чанках (обычно +-1 чанк от точки carve)
    int32_t max_cx, max_cy, max_cz;
    uint32_t priority;              // 0 = вокруг камеры/взрыва (текущий кадр), 1 = фон
};
```
- При взрыве или вырезании проёма `carve()` в `World` очередь `DirtyLightQueue` получает бокс `3×3×3` чанка (`24×24×24` макровокселей).
- `light_bake_incremental()` пересчитывает только затронутый бокс за `<= 0.8 ms` и заливает 1 компактный `vkCmdCopyBuffer` регион в `LightGrid` SSBO (`~48 КБ`), без сброса всего этажа.
- Свет от горящего огня/кислоты и выстрелов НЕ триггерит `light_bake` вообще — они идут через отдельный 4-метровый динамический кластерный массив `uDynLights[64]` (`4 КБ` в UBO/SSBO, обновляется за `0.02 ms` каждый кадр!).

### 8.2. Контракт `OOM-Shield` и `VkPipelineCache` (`W08`, `W10`)
- При старте: проверка `VK_EXT_memory_budget` (`VkPhysicalDeviceMemoryBudgetPropertiesEXT`):
  - `avail_mib = sum(heapBudget - heapUsage)` по `DEVICE_LOCAL` хипам;
  - `avail_mib >= 5200` → `tex_mip_skip = 0` (`2K`);
  - `2400 <= avail_mib < 5200` → `tex_mip_skip = 1` (`1K`);
  - `avail_mib < 2400` → `tex_mip_skip = 2` (`512`).
- Любая аллокация текстурного массива или `uPagePool` оборачивается в retry-контур: при получении `VK_ERROR_OUT_OF_DEVICE_MEMORY` или `VK_ERROR_OUT_OF_HOST_MEMORY` вызывается `vkDeviceWaitIdle()`, `MaterialTextures::reload_with_mip_skip(min(current + 1, 2))`, `StainPool::shrink_to_minimum()`, повторная аллокация и вывод неблокирующего предупреждения в CRT-лог.
- `VkPipelineCache` сериализуется в `%PREF%/cache/vk_pipelines_<vendor>_<device>_<driver>.bin` (ключ включает `pipelineCacheUUID[16]` из `VkPhysicalDeviceProperties` — при обновлении драйвера NVIDIA/AMD кэш безопасно пересобирается без крашей!).

---

## 9. КОНТРАКТ БИНАРНОГО СЕЙВА TLV + SLICING-BY-8 CRC32 (`run.sav v48+`, `W12`, `W19`)

```cpp
// Заголовок файла сохранения (32 байта, строго little-endian, packed):
struct SaveHeader {
    char     magic[4];       // "GH2S" для run.sav, "GH2F" для floor_*.sav
    uint32_t format_version; // >= 48 (поддерживает обратное чтение v46/v47)
    uint32_t flags;          // bit 0: compressed_lz4, bit 1: hardcore_ironman
    uint32_t section_count;  // число TLV-секций ниже
    uint64_t sim_tick;       // точный simTick момента записи
    uint32_t payload_bytes;  // длина всех секций после заголовка
    uint32_t payload_crc32;  // Slicing-by-8 IEEE CRC32 по всем payload_bytes
};
static_assert(sizeof(SaveHeader) == 32, "SaveHeader ABI locked");

// Заголовок каждой TLV-секции (16 байт):
struct SaveSectionHeader {
    char     tag[4];         // "DICT", "TIME", "BODY", "ITEM", "DESR", "CHRN", "FACT", "NETW", "LIMB", "MODS"
    uint32_t version;        // версия конкретной секции
    uint32_t byte_length;    // неизвестный tag безопасно пропускается через fseek(byte_length)!
    uint32_t reserved;
};
static_assert(sizeof(SaveSectionHeader) == 16, "SaveSectionHeader ABI locked");
```
- **Секция `"DICT"` (всегда первая):** хранит маппинг `uint16_t local_idx → ASCII string id` для всех таблиц (`items`, `perks`, `effects`, `quests`, `mobs`, `factions`, `floors`). При загрузке любой старый или моддированный сейв перемапивается за `O(N)` в текущие ID таблиц без потери единого предмета.
- **Атомарность:** запись строго в `.tmp` → `fsync/FlushFileBuffers` → переименование старого в `.bak` → атомарный `rename(.tmp → .sav)`.
