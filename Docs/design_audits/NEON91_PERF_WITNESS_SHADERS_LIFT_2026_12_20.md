# NEON-91: Оптимизация CPU и GPU (`witness` O(N), шейдеры RTX 3060 + M2 Pro, профиль фриза лифта)

Дата: 2026-12-20, база `1815344b`, сверка по `origin/main` (`dde158e0`).

## 1. Удар 1: `witness` переведён с O(N²) на O(N) (`src/game/witness.cpp`)

### Причина квадратичного роста
В исходной версии `witness_step` (`src/game/witness.cpp:139-202`) каждое деяние из `EventBus` прогоняло полный перебор `reg.view<const NpcRef, const Transform>()`:
- Число деяний `M` за тик и число воплощённых тел `N` растут пропорционально населению этажа (`O(M * N) = O(N²)`).
- Для каждого кандидата в двойном цикле вызывались `body_quantity(Hearing)` (обход стека эффектов), `std::log10(witHear)` и `perceive_sees(...)` (три дополнительных `body_quantity`, `light_at` и лучевой марш видимости).
- Раннего выхода при заполнении всех фракций этажа не было, а обход шёл в произвольном порядке реестра и проверял далёких жителей за стенами раньше ближних.

### Что изменено (`src/game/witness.cpp`)
1. Добавлена ленивая per-tick перепись свидетелей (`ensure_census`): при нуле валидных деяний в шине сетка не строится и реестр не сканируется.
2. За один проход `O(N)` строится фиксированная 3D тороидальная сетка **32×32×32** с шагом ячейки **8.0 м** (`kWorldExtent = 256.0f`, `kBucketDim = 32`, `kBucketM = 8.0f`, `kWitnessCap = 16384`).
3. Скретч-буфер `WitnessScratch` выделяется однократно через `static thread_local std::unique_ptr<WitnessScratch>` (8 Б TLS на фоновых потоках, 0 аллокаций в `witness_step` на тиках), а очистка в конце тика обнуляет только `touchedBuckets[0..touchedCount-1]` за `O(touched) <= O(N)`.
4. Торус-шов обёрнут по модулю 32: `bucket_coord` использует `wrapf(v, kWorldExtent)`, `bucket_index` маскирует `& 31`, а дистанция по ячейкам считается через `bucket_torus_delta` (`0 ↔ 31`), радиусы зрения и слуха не урезаны.
5. Каждая ячейка хранит 1-байтовую битовую маску фракций `bucketFactions[bi]`, по этажу ведётся общая маска `floorFactionMask` и списки `factionHead[rowW]`.
6. Поиск свидетелей идёт в две фазы в детерминированном порядке:
   - Фаза 1: расширяющиеся оболочки Чебышёва `r = 0..min(maxRad, 4)` (до 32–40 м, строго `< kBucketDim / 2 = 16`, без повторного визита ячеек на шве) с отсечением пустых углов по точной нижней границе `minD2 > maxDist2` и пропуском ячеек без нужных фракций `(bucketFactions[bi] & curNeed) == 0`.
   - Фаза 2: для громких деяний (`strike` 80 дБ, `scream` 105 дБ, `maxRad > 4`), если после ближних оболочек остались неувидевшие фракции `curNeed != 0`, проход идёт только по `factionHead[f]` этих фракций с пропуском уже проверенных оболочек `cheb <= 4`.
7. `witHear`, `20 * log10(witHear)` и `witSight` кэшируются один раз за тик в переписи; `perceive_sees` вызывается только после проверки `dist2 <= (wb.sight * actorVis)^2`, при `N > 16384` срабатывает запасной линейный путь.
8. Удалены 11 строк лишних комментариев и 2 хвостовых комментария (`source_rules` снижен).

### Замер проверок (`ДО -> ПОСЛЕ`, 100% совпадение результата с наивным O(N²), включая шов `0.5 м ↔ 255.7 м`)

| Сценарий | N тел | M деяний | Наивный O(M*N) | 8 м торус-сетка | Снижение | Масштаб `N -> 2N` |
|---|---:|---:|---:|---:|---:|---|
| Зрение 25 м (`toilet`/`heal`/`rob`) | 380 | 380 | 144 400 | 3 261 | **44.3x** | 4.00x -> **2.11x** |
| Зрение 25 м (`toilet`/`heal`/`rob`) | 760 | 760 | 577 600 | 6 876 | **84.0x** | O(N²) -> **O(N)** |
| Зрение 25 м (реальный тик) | 380 | 10 | 3 800 | 134 | **28.4x** | 4.00x -> **1.48x** |
| Зрение 25 м (реальный тик) | 760 | 20 | 15 200 | 198 | **76.8x** | O(N²) -> **O(N)** |
| Громкий `strike` 80 дБ (316 м) | 380 | 380 | 144 400 | 2 501 | **57.7x** | 4.00x -> **2.08x** |
| Громкий `strike` 80 дБ (316 м) | 760 | 760 | 577 600 | 5 195 | **111.2x** | O(N²) -> **O(N)** |

---

## 2. Удар 2: Первопорядковая оптимизация шейдеров (RTX 3060 + M2 Pro TBDR, закон Р18 сохранён)

Все правки математически эквивалентны исходным формулам: при 0 ламп свет равен 0, тени DDA не ослаблены, новых локальных массивов и регистровых спиллов нет. Ветвления, которые при инлайнинге раздували `wire`/`cloth`/`shard`/`particle` или `raymarch.frag`, отсеяны по `spirv-dis` и откачены сразу.

### Что изменено
1. **`shaders/raymarch.frag`** (`march`, `giga_shadow`, `march_cell_solid`, `march_cell`, `shadow_cell_occluded`, `main`) и **`shaders/shadow_march.glsl`** (`giga_shadow`, `eye_medium_march`, `sm_cell_blocked`, `sm_cell_medium`):
   - Из циклов пропуска пустых кирпичей 8³ вынесены инварианты `bvec3 posStp = greaterThanEqual(rd, vec3(0.0))` и `vec3 absRdInvCell = abs(rd) * kInvCell`.
   - Удалены избыточные `bc = c >> 3`, `bc << 3` и `maxS`: алгебраически `c - (bc << 3) == c & 7` и `(bc << 3) + 7 - c == 7 - (c & 7)`, то есть `maxS == rem - 1` (`ivec3 remM1 = mix(c7, 7 - c7, posStp)`).
   - В под-DDA передаются уже живые `posStp` и `sDelta = tDelta * (1.0 / float(GIGA_SUB_DIM))`, снимая `max(vec3(stp), 0.0)` и повторный `abs(rinv)` на каждом входе в клетку.
   - В `raymarch.frag:main` убраны повторный `normalize(h.n)` перед `material_look` и 4 лишних `length(P - camPos)` в пользу уже посчитанной дистанции `d` / `gGlassT` (`eye_encode_dist`).
2. **`shaders/volumetric_fog.glsl`** (`surface_light`, `bounce_light`, `eye_encode_dist`):
   - В `surface_light` вынесен `pBias = P + N * 0.06` до цикла, объединены два ветвления `lt.dirCone.w > -1.5` (омни-лампы пропускают `spot_factor` и `smoothstep`), снято лишнее умножение на `vis == 1.0`.
   - В `bounce_light` омни-лампы (`dirCone.w <= -1.5`) идут коротким путём `coneB = 1.0` без двойной проверки и `mix(1.0, 1.0, 0.20)`.
   - Добавлен `eye_encode_dist` для готового расстояния без повторного `length`.
3. **`shaders/prop.frag`**:
   - В `crt_screen` `pow(..., 2.0)` заменён на `oscD * oscD` (убран трансцендентный `pow`).
   - В `look_albedo` `/ 16u` заменён на `>> 4u`.
   - Снята двойная нормализация `vObjNormal` перед `material_look`.
   - Финальный вывод использует `eye_encode_dist(lit, d, ...)` без повторного `length`.
4. **`shaders/light_grid.comp`**:
   - Деления `period / float(pc.dynBucketDim)` и `cellCenter / bucketM` заменены на умножение на `float(pc.dynBucketDim) * invPeriod` (`OpFDiv` в шейдере упал с 5 до 3).
   - Условие `cnt == kDynFallback` вычисляется один раз до цикла вместо трёх проверок.

### Верификация `glslc -O --target-env=vulkan1.0` + `spirv-val` + `spirv-dis` (`ДО -> ПОСЛЕ`)

| Таргет SPIR-V | Байты `.spv` | Инструкции SPIR-V | SSA Bound (регистры) | `OpFDiv` | `OpExtInst` | `spirv-val` |
|---|---:|---:|---:|---:|---:|---|
| `raymarch.frag.spv` | 193 120 -> **192 196 (−924)** | 10 163 -> **10 118 (−45)** | 31 691 -> **31 642 (−49)** | 54 -> 54 | 868 -> **858 (−10)** | PASS |
| `raymarch_light.frag.spv` | 39 192 -> **38 620 (−572)** | 2 237 -> **2 209 (−28)** | 8 956 -> **8 892 (−64)** | 7 -> 7 | 65 -> **60 (−5)** | PASS |
| `raymarch_tex.frag.spv` | 215 296 -> **214 372 (−924)** | 11 355 -> **11 310 (−45)** | 35 353 -> **35 283 (−70)** | 63 -> 63 | 913 -> **903 (−10)** | PASS |
| `prop.frag.spv` | 135 864 -> **135 108 (−756)** | 6 564 -> **6 528 (−36)** | 19 661 -> **19 558 (−103)** | 16 -> 16 | 624 -> **616 (−8)** | PASS |
| `prop_tex.frag.spv` | 158 128 -> **157 372 (−756)** | 7 721 -> **7 685 (−36)** | 23 114 -> **23 011 (−103)** | 23 -> 23 | 685 -> **677 (−8)** | PASS |
| `light_grid.comp.spv` | 11 296 -> **11 272 (−24)** | 669 -> **668 (−1)** | 972 -> **971 (−1)** | 5 -> **3 (−2)** | 15 -> 15 | PASS |
| `wire/cloth/shard/particle` | 0 Б дельта | 0 инстр. дельта | 0 дельта | 0 дельта | 0 дельта | PASS |

---

## 3. Удар 3: Профиль фриза лифта (183–479 мс) и ускорение чистого хелпера `light_bake.cpp`

### Точная раскладка трёх главных тормозов на главном потоке (этаж 4 Падик / этаж 5 Блейм, по `front-2026-12-20.md` §1 и `trace_path`)

1. **`VoxelMirror::fit_pool_` (`src/render/voxel_mirror.cpp:600-683`) — 287.1 мс (Падик) / 86.1 мс (Блейм):**
   - Синхронный `vkDeviceWaitIdle(dev_->device)` на строке `voxel_mirror.cpp:650` и выделение 2048 МиБ SSBO при росте пула страниц `524288 -> 2097152`.
   - Файл `src/render/voxel_mirror.cpp` оставлен нетронутым (зона NEON-96). Рекомендация для патча после NEON-96: выделять потолок `pool_ceiling_pages_()` однократно в `VoxelMirror::init` с имеющимся циклом деления пополам при OOM (`voxel_mirror.cpp:623-640`).
2. **`VoxelMirror::upload_wholesale_` -> `classify` (`src/render/voxel_mirror.cpp:71-112`, `754-781`) — 155.6 мс (Падик) / 19.0 мс (Блейм):**
   - Проход по всем **2 097 152** клеткам `128³` (~1.27 млн страниц на Падике = **~650 млн** проверок субвокселей).
   - Готовый патч для `src/render/voxel_mirror.cpp` (после NEON-96): `constexpr std::array<uint8_t, kMatCount>` с 2 битами (`medium | lightPass`), 8-атомный цикл без ветвлений `any = fl[0] | ... | fl[7]`, побайтовая маска `maskByte` и вынос сырых указателей `pageTab`/`pagesPtr` до цикла (ожидаемое ускорение 4–6x, ~155 мс -> ~25–35 мс).
3. **`LightBridgeState::floor_light_rebuild` -> `rebuild_emitter_field` + `rebuild_mobile_emitter_field` (`src/game/light_bake.cpp:63-165`, `216-244`, `481-508`, вызов `src/app/app_light_bridge.cpp:374-378`) — 143 мс (Падик: 88.3 мс + ~55 мс) / 49 мс (Блейм):**
   - Два полных прохода по **2 097 152** клеткам (~650 млн атомов в каждом на Падике = **1.3 млрд** проверок атомов).
   - Старый `emitting_scan(i, nullptr)` на проходе 1 не выходил на первом светящемся атоме, крутил зависимую цепочку `std::countr_zero` + `bits &= bits - 1` по всем 512 битам цельных клеток и строил локальную `SubMask` вхолостую (`out == nullptr`).
   - Старый `mobile_scan(i, nullptr)` на проходе 1 проверял 3 отдельных массива (`kMatLightRadiusMm`, `kMatLightIntensityE3`, `kMatPhase`) и 4 ветвления на каждый из 650 млн атомов.
   - **Ускорено на месте (`src/game/light_bake.cpp`):** добавлена `constexpr` таблица `kEmitKind[90]` (90 Б в L1: бит 0 = твёрдый эмиттер, бит 1 = подвижный эмиттер), развёрнутый 8-атомный цикл без ветвлений `any = k[0] | ... | k[7]` с мгновенным возвратом на проходе 1 при первом попадании (проход 2 восстанавливает точную `SubMask` и максимальный `best` с `f.mat[idx] = best`), а проход 2 по `f.mat` проверяет по 4 клетки (`uint64_t`) за итерацию. Побайтный выход идентичен исходному, ожидаемое ускорение **4–6x** (~143 мс -> ~25–35 мс).

### План переноса остатка фриза в фоновый поток (`floor_stream.cpp` / `app_save_bridge.cpp`, зона ведущей сессии)
1. **`app_save_bridge.cpp:324-327` (`rooms_declare` + `rooms_bake_anchors`):** убрать повторную сборку комнат на главном потоке, передавая готовый `FloorRooms` из `FloorStreamer::prebuild_begin` (`floor_stream.cpp:73`).
2. **`app_light_bridge.cpp:374-378` (`rebuild_emitter_field`, `rebuild_mobile_emitter_field`, `bake_material_lights`):** читают только `World` целевого этажа и переносятся в фоновое задание `prebuild_begin` до `SwapRefresh`.
3. **`rebake.cpp:454-456` (`shadowGrid_ = std::make_unique<MacroGrid>(grid)`, 30–32 мс):** копия 138 МиБ `MacroGrid` переносится в фоновый пребилд вместе с `start_fresh`.
4. **`voxel_mirror.cpp:754-790` (`classify`, `build_occ_from_classes`, `build_shield_from_masks`):** чистый CPU по `World`, переносится в фон; `SwapUpload` остаётся чистой DMA-заливкой.

---

## 4. Кроссплатформенный патч-заметка для Windows MSVC 19.44 (`origin/main` `src/game/room.h:241-261`, `error C3615`)

Файл `src/game/room.h` вне зоны записи и не изменён. В `origin/main` (`9d531ab0`/`dde158e0`) функция `consteval std::uint16_t spawn_cond(const char* id)` вызывает не-`constexpr` функцию `no_such_condition_row()` безусловно в хвосте после цикла `for` и `condition_needs_body()` внутри цикла; превалидатор MSVC 19.44 отклоняет это ошибкой `C3615`, тогда как `material_row` (`src/world/materials.h:135`) компилируется чисто, потому что вызов ошибки стоит под `if (...)` перед нормальным `return`.

Фикс для MSVC 19.44 `/W4` и Clang `-Werror` (без `throw` и без `#ifdef`):

```cpp
constexpr std::uint16_t find_spawn_cond(const char* id, bool& needsBody) {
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
                 at.n == kCondNFromCtx || at.obj.kind == ObjectKind::CtxItem)) {
                needsBody = true;
                return kNoCond;
            }
        return static_cast<std::uint16_t>(i);
    }
    return kNoCond;
}

consteval std::uint16_t spawn_cond(const char* id) {
    bool needsBody = false;
    const std::uint16_t idx = find_spawn_cond(id, needsBody);
    if (needsBody) condition_needs_body();
    if (idx == kNoCond) no_such_condition_row();
    return idx;
}
```

---

## 5. Итог гейтов и проверка в игре

- `source_rules`: **PASS** (`lines=1637/1694`, `tails=1602/1634`).
- `core_lock`: **PASS** (`locked=17`).
- `ladder`: **PASS** (`wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 writers=168/169`).
- `ladder_acyclic`: **PASS** (`rungs=15 edges=21`).
- `wired`: **PASS** (`entry_points=52 deferred=0 stale_rows=0`).
- `row_law`: **PASS** (`structs=41 contours=42`).
- `code_map.py --numbers`: `writers=168` (рост = 0).
- `glslc -O --target-env=vulkan1.0` + `spirv-val`: **10/10 PASS**.
- `lint_russian_slop.py --strict`: **PASS (`SLOP_SCORE = 0.0`)**.

Проверка в игре: `build-win\gigahrush2.exe --shot a1.png --frames 200 --floor 6 --no-hud --no-sound` (3 прогона вперемежку для `[gpu-shot] raster`) и `--shot lift.png --frames 800 --floor 5 --lift 4 --no-hud --no-sound` (тайминг `[lights] field rebuilt` в stderr).
