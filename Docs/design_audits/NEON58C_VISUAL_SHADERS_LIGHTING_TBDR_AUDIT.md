# NEON-58C: Аудит шейдеров вида, светосетки TBDR и таблиц этажей и света

## Резюме и главные цифры

Проверка волны 3А закрыла 7 дефектов в шейдерах вида (`shaders/prop.frag`, `shaders/raymarch.frag`, `shaders/post_pass.frag`), коде рендера (`src/render/gpu_light_grid.cpp`, `src/render/raymarch_pass.cpp`) и таблицах (`data/floors.csv`, `data/lights.csv`). Модуль `src/render/prop_pass.cpp` прошёл проверку без правок (`[ПРОВЕРЕНО: ЧИСТО, ДЕФЕКТОВ НЕТ]`).

- Все 6 вариантов SPIR-V собрались через `glslc -O --target-env=vulkan1.0` и прошли `spirv-val --target-env vulkan1.0`.
- В `post_pass.frag.spv` число операций деления `OpFDiv` снизилось с 12 до 7 на пиксель (минус 5 делений, минус 40 инструкций, минус 680 байт).
- В `raymarch_light.frag.spv` (`shaders/raymarch.frag -DGIGA_LIGHT_HALF`) убран лишний вызов `normalize(h.n)` (минус 1 инструкция, минус 24 байта, 0 новых масок, 0 новых чтений текстур).
- В `prop.frag.spv` и `raymarch.frag.spv` закрыт пересвет белых халатов, плитки и металлов при близком фонарике (`< 2 м`) и наложении ламп `emergency_red_plafon`, `cherenkov_blue`, `sodium_depot_lamp` без роста числа `OpFDiv` и без затемнения тёмных коридоров.
- Все 3 файла C++ (`gpu_light_grid.cpp`, `raymarch_pass.cpp`, `prop_pass.cpp`) прошли `cl.exe /Zs /O2 /std:c++latest /W4 /WX /permissive- /GR- /arch:AVX2` с 0 ошибок и 0 предупреждений.
- Генераторы `tools/gen_floor_table.py` и `tools/gen_light_table.py` прошли два прогона подряд с совпадением SHA-256 всех трёх заголовков (`floor_kind.h`, `floor_modules.h`, `light_table.h`).
- Гейт `tools/check_core_lock.cmake` вернул `GIGA_CORE_LOCK=PASS`, линтер `Docs/scripts/lint_russian_slop.py --strict` вернул `SLOP_SCORE=0.0` на `data/floors.csv`, `data/lights.csv` и на этом отчёте.

## Сравнение SPIR-V ДО и ПОСЛЕ (TBDR: RTX 3060 + Apple M2 Pro)

Флаги компиляции: `glslc -O --target-env=vulkan1.0` с точными макросами из `build-win/build.ninja`, проверка `spirv-val --target-env vulkan1.0`.

| Вариант SPIR-V | Байты ДО | Байты ПОСЛЕ | Ops ДО | Ops ПОСЛЕ | OpFDiv ДО | OpFDiv ПОСЛЕ | Sqrt ДО | Sqrt ПОСЛЕ | Tex ДО | Tex ПОСЛЕ | spirv-val |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| `prop.frag.spv` | 129936 | 130392 | 6238 | 6259 | 19 | 19 | 1 | 1 | 1 | 1 | PASS |
| `prop_tex.frag.spv` | 146572 | 147028 | 7098 | 7119 | 26 | 26 | 2 | 2 | 5 | 5 | PASS |
| `post_pass.frag.spv` | 21024 | 20344 | 1225 | 1185 | 12 | 7 | 2 | 2 | 5 | 5 | PASS |
| `raymarch_light.frag.spv` | 38800 | 38776 | 2218 | 2217 | 7 | 7 | 0 | 0 | 0 | 0 | PASS |
| `raymarch.frag.spv` | 229400 | 229724 | 12188 | 12203 | 73 | 73 | 0 | 0 | 2 | 2 | PASS |
| `raymarch_tex.frag.spv` | 246004 | 246328 | 13086 | 13101 | 82 | 82 | 1 | 1 | 10 | 10 | PASS |

## Найденные дефекты и правки по файлам

### 1. `shaders/prop.frag` (устранение пересвета и лишнего деления)

- `[shaders/prop.frag:170-174]`: расчёт вектора взгляда `V = toCam / max(length(toCam), 1e-4)` заменён на `inversesqrt(max(dot(toCam, toCam), 1e-8))` (как в `volumetric_fog.glsl:151-153`). Освобождённое деление скомпенсировало компрессор пересвета, поэтому счёт `OpFDiv` остался ровно 19 (26 в текстурном варианте).
- `[shaders/prop.frag:198-207]`: при близком фонарике (`< 2 м`) и наложении ламп `drl_fluorescent`, `emergency_red_plafon`, `cherenkov_blue` или `sodium_depot_lamp` суммарная освещённость `amb * ao + directDiffuse * aoDirect` доходила до 5.5, схлопывая контраст белых халатов и плитки в плоский белый цвет до `aces_filmic`. Введена гладкая компрессия выше порога `irrRef = max(irrLum, maxRGB * 0.72) > 1.8` с наклоном `0.30` (ниже `1.8` масштаб ровно `1.0`, тёмные коридоры и калибровка `kAtlasDef` не меняются). Скалярный множитель сохраняет оттенок красных маяков и голубого свечения реактора.
- `[shaders/prop.frag:202-207]`: для металлов (`metalness > 0`) диффуз ослаблен коэффициентом `1.0 - metalness * 0.55`, чтобы сумма диффуза и блика не выжигала оружие и застёжки. Ограничена энергия контрового света `envEnergy` порогом `vec3(1.6)` по аналогии с ограничением подповерхностного рассеяния кожи из аудита NEON-39.

### 2. `shaders/raymarch.frag` (`raymarch_light.frag.spv` и полный проход мира)

- `[shaders/raymarch.frag:761]`: в ветке `GIGA_LIGHT_HALF` (`raymarch_light.frag.spv`) убран избыточный `normalize(h.n)`, потому что `dda_face_normal` всегда возвращает единичную нормаль грани или `-rd`. Полуразрешённый проход света стал на 1 инструкцию короче и не получил новых регистров или делений.
- `[shaders/raymarch.frag:76-79]`: в `sample_half_light` два векторных деления `accD / accW` и `accS / accW` заменены на один расчёт `invW = 1.0 / accW` и два умножения.
- `[shaders/raymarch.frag:888-892]`: добавлен тот же порог мягкой компрессии яркости (`irrRef > 1.8`, наклон `0.30`), что и в `prop.frag`, чтобы белая плитка стен и пропы на ней совпадали по яркости под близким фонариком и перекрывающимися маяками.

### 3. `shaders/post_pass.frag` (защита от деления на ноль, SIMD и чистые скриншоты)

- `[shaders/post_pass.frag:27-29,163]`: раньше `sanitize_param(pc.style0.y, 0.70, 1.45)` возвращал `0.0` на невалидном `NaN`/`Inf`, после чего `1.0 / gammaLift` давал `+Inf` и гасил весь кадр. Теперь `sanitize_param` зажимает запасное значение в `[lo, hi]`, а `gammaLift` при невалидном входе откатывается к `1.0`.
- `[shaders/post_pass.frag:42-55]`: три скалярных вызова `filmic_scurve` сведены в векторный `filmic_scurve3(vec3)`, а отношение `filmic_scurve(lum) / lum` алгебраически сокращено на `lum`, убрав ветку `lum > 1e-6` и 5 операций `OpFDiv` на каждый пиксель экрана.
- `[shaders/post_pass.frag:128-132]`: при `shotClean` (`--shot`) и при пользовательском значении `aberrationAmp == 0` старое выражение `(abAmp > 0.0 ? min(abAmp, 1.5) : 1.0)` всё равно включало хроматическую аберрацию Самосбора с тремя выборками текстуры вместо одной. Исправлено на прямое `min(abAmp, 1.5)` и обнуление `samCa` в режиме `shotClean`.

### 4. `src/render/gpu_light_grid.cpp` и `src/render/raymarch_pass.cpp`

- `[src/render/gpu_light_grid.cpp:596-607]`: при переполнении клетки (`> 63` достижимых источников на плотных этажах с 160–220 лампами) лог `[light-grid] cell overflow` раньше печатался в `stderr` на каждом кадре. Добавлено прореживание вывода: первый случай, рост пика или раз в 300 кадров переполнения (по аналогии с `dynBucketOverflowFrames_`).
- `[src/render/gpu_light_grid.cpp:724-794]`: в скоринге динамических бакетов (`kDynBucketSlots = 15`) дальнобойные яркие маяки (`radius >= 18 м`, `intensity >= 2.0`) получили приоритетный коэффициент `0.55` (прожекторы сохранили `0.25`), чтобы искры и вспышки в перестрелке не вытесняли маяки из бакета. Для вставляемой лампы `i` скоринг при переполнении переиспользует уже вычисленный квадрат расстояния `sSq` без повторного расчёта `wrap_delta_f`.
- `[src/render/raymarch_pass.cpp:794-799]`: в `record_light()` добавлена проверка кэша `cachedViewProj_[f][e]` (как в `record()` на строках 842–847), чтобы на неподвижной камере, в меню и при `--shot` не пересчитывать `mat4_inverse` на каждом кадре.
- `src/render/prop_pass.cpp`: проверен целиком (`[ПРОВЕРЕНО: ЧИСТО, ДЕФЕКТОВ НЕТ]`). Обнуление `indirectCmdBase_`, защита `if (useGpuCulling_)`, SSE2-отсечение кирпичей и очистка буферов в `destroy()` работают штатно, замечаний `/W4 /WX` нет.

### 5. `data/floors.csv` и `data/lights.csv`

- `[data/floors.csv:18]`: исправлена опечатка `"фабра-прачечная"` на `"фабрика-прачечная"`.
- `[data/floors.csv:3,7,21]`: уточнены описания Блейма (пропасти, узкие мостки и уступы), Архива ЭВМ (сухие стеллажи и машинные ряды вместо современных «серверных») и Криосвода (четыре стеклянных криобака под давлением) с сохранением всех расчётов времени лифта `ride_ms`.
- `[data/lights.csv:12,21]`: убран мета-жаргон `"#-2"` (заменено на `"реактора"`), слово `"Черенковский"` переведено в строчный вид `"черенковский"`. Числовые радиусы и яркости в `data/lights.csv` оставлены без правок, чтобы не ломать дальность маяков на 25–30 м (близкий пересвет снят мягкой компрессией в шейдерах).
- Прогон `tools/gen_floor_table.py` и `tools/gen_light_table.py` дважды подряд дал одинаковые контрольные суммы: `floor_kind.h` (`7b84821fa2fafc81`), `floor_modules.h` (`e105f0e89ab1704c`), `light_table.h` (`cb565e7de287700f`). Сгенерированные заголовки не получили лишнего диффа относительно `HEAD`.

## Что сделать L1 прямо сейчас

1. Пересобрать проект (`build-win` через `run_ninja.bat`) и прогнать 4 бинарных `ctest` последовательно вместе со структурными гейтами.
2. Снять живые кадры `--shot` и `[gpu-shot]` на RTX 3060 в Криосводе, Скотобойне и Архиве с близким фонариком по белому халату и плитке, чтобы глазами подтвердить отсутствие пересвета и мерцания маяков.
3. Включить в `git commit --only` ровно 8 файлов волны 3А: `shaders/prop.frag`, `shaders/raymarch.frag`, `shaders/post_pass.frag`, `src/render/gpu_light_grid.cpp`, `src/render/raymarch_pass.cpp`, `data/floors.csv`, `data/lights.csv`, `Docs/design_audits/NEON58C_VISUAL_SHADERS_LIGHTING_TBDR_AUDIT.md`.
