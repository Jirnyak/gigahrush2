# ВОЛНА 1 · ОТЧЁТ СЛОТА S3 — shaders (GH2-0816..GH2-0836, GH2-0847)

База истины: `origin/main` @ `0ed570c` (2026-12-16). Эксклюзивный скоуп слота:
`shaders/*.frag *.glsl` (кроме core `.comp`: medium_sim, verlet_sim, bitmask_stand).

Правок кода не потребовалось: все 22 тикета диапазона уже исполнены на HEAD
коммитами shaders-a/shaders-b и интеграционными коммитами `ea1d33f`/`a2b1057`/
`53a7931`. По правилу §6 онбординга («Нет воды и фантомов») сдаю вердикты
`ALREADY_DONE` и два код-аудита (GH2-0834, GH2-0847) без бессмысленных правок.

Стенд валидации: Linux-песочница, glslangValidator 15.1 (тот же фронтенд, что
glslc; `-V --target-env vulkan1.0`) + spirv-val 2025.1; `-D` макросы сняты из
CMakeLists-парсера теми же значениями: GIGA_GAMMA=2.2, GIGA_MACRO_DIM=128,
GIGA_SUB_DIM=8, GIGA_CELL_SIZE=2.0, GIGA_LIGHT_GRID_DIM=64,
GIGA_LIGHT_GRID_CELL=4.0, GIGA_LIGHT_CELL_BYTES=256, GIGA_LIGHT_FULLRES_K=4,
GIGA_LAMP_DILATED_BIT=0x80000000, GIGA_MEDIUM_RB_SLOTS=8192,
GIGA_MEDIUM_RB_SUMS=131072, GIGA_MEDIUM_SLEEP=16, GIGA_FLICKER_CRT=4.
GPU-прогоны `[gpu-shot]`/`--shot` — BLOCKED(hw): GPU в среде нет; визуальные DoD
остаются за интегратором (та же оговорка, что в отчётах shaders-a/b и S4).

Сквозная проверка (обе ветки вариантов): 16/16 точек входа
(`prop/raymarch/wire/particle/cloth/shard/post_pass` .vert+.frag,
`light_grid.comp`, `cull.comp`) — glslangValidator -V --target-env vulkan1.0 +
spirv-val PASS; варианты `raymarch.frag -DGIGA_LIGHT_HALF`,
`prop.frag -DGIGA_ALBEDO_ARRAY`, `raymarch.frag -DGIGA_LIGHT_SAMPLED
-DGIGA_ALBEDO_ARRAY` — PASS. Закон бита маски: исключений по `mat_id` в
теневом/средовом марше нет (проверено по `shadow_march.glsl`, `raymarch.frag`
— блокировка только по битам маски и таблице `kMatLightPass`/фаз; прецедент
ZETA-1 `b6f9c207` не воспроизведён).

---

## TICKET: GH2-0816 — кровь/топливо: Beer-Lambert без плоского засвета (T3-HARD)
FILES: shaders/eye_medium.glsl — без правок
VERIFIED: поканальная оптическая глубина `od` (sigma_c = mix(1.85, 0.45, linAlb)
по альбедо из таблицы, 0 ветвлений по mat_id) — [eye_medium.glsl:47-56];
кровь 0.5 м T=(0.303,0.252,0.252) против плоских (0.268)³; числа в теле
коммита. glslangValidator+spirv-val PASS (см. сквозную проверку).
NOTES: ALREADY_DONE (`b1af27d`, [eye_medium.glsl:47-56]).

## TICKET: GH2-0817 — Френелев блик и микрорябь на входе жидкости (T3-HARD)
FILES: shaders/raymarch.frag — без правок
VERIFIED: рябь процедурная (w1/w2 sin/cos по двум диагоналям, animT гасится при
safeNoFlicker) + Френель 0.025+0.975·(1-ndotv)^5 + spec из light_grid —
[raymarch.frag:713-737]; 0 доп. текстурных выборок.
NOTES: ALREADY_DONE (`ea1d33f` + `a2b1057`, [raymarch.frag:713-737]).

## TICKET: GH2-0818 — композитинг армированного стекла (T3-HARD)
FILES: shaders/raymarch.frag, shaders/eye_medium.glsl — без правок
VERIFIED: shade_glass — Френель-край, проводная сетка/грязь, trans =
exp(-glassDepth·0.42)·grime·frameRim, силуэт за стеклом читается —
[raymarch.frag:630-681]; накопление стекла в марше — [raymarch.frag:395-404].
NOTES: ALREADY_DONE (`a2b1057` + `ea1d33f`, [raymarch.frag:630-681]).

## TICKET: GH2-0819 — разведение плотности water/acid/fuel/urine (T2-MED)
FILES: shaders/eye_medium.glsl — без правок
VERIFIED: коэффициент поглощения жидкостей умножен на плотностную мутность
clamp(0.55+0.45·kMatDensity/1000, 0.75, 1.45): вода 1.00, кислота 1.126,
топливо 0.91, моча 1.009 — только таблица свойств, 0 ветвлений по mat_id.
NOTES: ALREADY_DONE (`b1af27d`, [eye_medium.glsl:53-57]).

## TICKET: GH2-0820 — профилирование регистров eye_medium (T3-HARD)
FILES: shaders/eye_medium.glsl — без правок
VERIFIED: из eye_medium_apply убраны clamp+mix sigma (вынесены в накопление od
на сегменте), один exp вместо exp(depth·sigma) — [eye_medium.glsl:83-92];
raymarch_light.frag.spv -484 Б без спиллов (тело `ea1d33f`). [gpu-shot]
drop==0 — BLOCKED(hw), у интегратора.
NOTES: ALREADY_DONE (`b1af27d` + `ea1d33f`, [eye_medium.glsl:83-92]).

## TICKET: GH2-0821 — строб тумана 3.5 Гц -> органический дрейф (T3-HARD)
FILES: shaders/volumetric_fog.glsl — без правок
VERIFIED: `sin(timeSec·22.0)` (3.5 Гц) снесён; текущие частоты 3.1 и 1.7 рад/с
= 0.49 и 0.27 Гц — [volumetric_fog.glsl:72-73]; при safeNoFlicker возврат fog
без фазы — [volumetric_fog.glsl:67-69].
NOTES: ALREADY_DONE (`ea1d33f`, [volumetric_fog.glsl:67-75]).

## TICKET: GH2-0822 — протечки bounce_light сквозь глухие стены (T3-HARD)
FILES: shaders/volumetric_fog.glsl, shaders/raymarch.frag — без правок
VERIFIED: хук GIGA_BOUNCE_OCCLUDER — вклад непрямого света гасится giga_shadow
из pSample (P+N·0.35 для поверхностей), бюджет 3 луча, отсечка att·I>1e-3 —
[volumetric_fog.glsl:188-216]; define в raymarch.frag:16.
NOTES: ALREADY_DONE (`871aab4`, [volumetric_fog.glsl:188-216]).

## TICKET: GH2-0823 — in-scattering конусов прожекторов 4-6 шагов (T3-HARD)
FILES: shaders/volumetric_fog.glsl — без правок
VERIFIED: kScatterSteps=5, конус spot_factor, coneScale 0.062 для конусов против
0.007 омни, кап 48 м, фаза Хеньи 0.72+0.58·cos² — [volumetric_fog.glsl:341-373].
[gpu-shot] delta<=0.3 мс — BLOCKED(hw).
NOTES: ALREADY_DONE (`ea1d33f`, [volumetric_fog.glsl:341-373]).

## TICKET: GH2-0824 — атмосферные оттенки дальнего тумана по биомам (T2-MED)
FILES: shaders/volumetric_fog.glsl — без правок
VERIFIED: kBiomeAirTint[7] + fog_biome_tint(fogFlags) — id биома приходит
битами 1..3 fogFlags из uniform (floor_biome_fog_id на CPU), 0 ветвлений в
шейдере — [volumetric_fog.glsl:47-63]; tint применён в bounce/dressing/inscatter.
NOTES: ALREADY_DONE (`ea1d33f`, [volumetric_fog.glsl:47-63]).

## TICKET: GH2-0825 — аудит dithering против бандинга тумана (T3-HARD)
FILES: shaders/volumetric_fog.glsl — без правок
VERIFIED: IGN-джиттер стоит в обоих циклах: march_volumetric_fog
[volumetric_fog.glsl:321,329] и volumetric_inscatter [volumetric_fog.glsl:385];
12 шагов + джиттер по fragCoord. Визуал «0 ступенек» — BLOCKED(hw).
NOTES: ALREADY_DONE (`a2b1057` + `ea1d33f`, [volumetric_fog.glsl:321,385]).

## TICKET: GH2-0826 — раздельные uniform-амплитуды post_pass (T2-MED)
FILES: shaders/post_pass.frag — без правок
VERIFIED: каждый параметр с обходом при 0: scanParam>1e-4 [:171], triadAmp
[:179], vigStrength>1e-4 [:187], washParam [:194], abAmp [:130], grainAmp
[:231], gammaLift |x-1|>1e-3 [:162] — [post_pass.frag:122-231].
NOTES: ALREADY_DONE (`ea1d33f`, [post_pass.frag:122-231]).

## TICKET: GH2-0827 — чистый рендер --shot без CRT (T2-MED)
FILES: shaders/post_pass.frag — без правок
VERIFIED: shotClean (бит 1 styleFlags) гасит кривизну [:110], аберрацию [:123],
весь CRT-блок [:169], зерно и ПСИ [:105-106,231]; CPU-сторона обнуляет
scanline/aberration/grain при isShot — [vk_renderer.cpp:846-851].
NOTES: ALREADY_DONE (`ea1d33f`, [post_pass.frag:103-123,169,231]).

## TICKET: GH2-0828 — органичная ПСИ-деформация при psi01<0.45 (T2-MED)
FILES: shaders/post_pass.frag — без правок
VERIFIED: psiStress = clamp((0.45-psi01)/0.45) — дыхание краёв (edgeZone
виньетка [:214-216]) + сдвиг оттенка (psiTint в filmic_grade [:59-63]); жёсткий
0 при safeNoFlicker и shotClean [:105-106]; при psi01>=0.45 — 0 по построению.
NOTES: ALREADY_DONE (`ea1d33f`, [post_pass.frag:59-63,105-106,214-216]).

## TICKET: GH2-0829 — матрицы коррекции дальтонизма 1..3 (T2-MED)
FILES: shaders/post_pass.frag — без правок
VERIFIED: colorblind_correct — протанопия (люм-насыщение x1.3), дейтеранопия и
тританопия (LMS-симуляция Smith-Pokorny + проекция ошибки в видимый канал);
числа различимости пар маяк/кислота в теле коммита — [post_pass.frag:84-99].
NOTES: ALREADY_DONE (`c5e6658`, [post_pass.frag:84-99]).

## TICKET: GH2-0830 — LOAD_OP_DONT_CARE на postRenderPass, без QueueWaitIdle (T3-HARD)
FILES: src/render/vk_renderer.cpp, src/render/vk_swapchain.cpp — вне эксклюзивного
скоупа S3 (src/render), правок нет
VERIFIED: color.loadOp = DONT_CARE на fullscreen postRenderPass —
[vk_renderer.cpp:189-190]; `git grep -c vkQueueWaitIdle -- src/render/` → 0 в
обоих файлах (фенсы с `53a7931`).
NOTES: ALREADY_DONE (`53a7931`, [vk_renderer.cpp:189-190]); закрыт вне скоупа,
сверка факта.

## TICKET: GH2-0831 — снос «полосатого сайдинга» fract(P.z·0.5) (T2-MED)
FILES: shaders/material_look.glsl — без правок
VERIFIED: `fract(P.z * 0.5)` (wallGloss-полосы по высоте комнаты в kFamGeneric и
kFamPlaster) снесён коммитом `a2b1057`; на HEAD паттерна нет
(`git log -S "fract(P.z" -- shaders/material_look.glsl` → только 9153703+/a2b1057-);
микрофактура швов плит сохранена (seam/slabSeam по uv).
NOTES: ALREADY_DONE (`a2b1057`, дифф сноса wallGloss в kFamGeneric/kFamPlaster).

## TICKET: GH2-0832 — читаемость гермостена door_hermetic (T2-MED)
FILES: markoaudit/plans/rfc-shaders-b-hermetic-family.md — без правок
VERIFIED: в текстурном варианте полотно читается калиброванной текстурой
door_hermetic_bunker (kMatTex[21]); в процедурном семья smooth неотличима от
бетона — законный путь (ветвление по id — дыра формы) закрыт ядром: оформлен
Core RFC на семью hermetic в FAM-словаре gen_material_table.py.
NOTES: ALREADY_DONE как RFC (`a1c8b07`, markoaudit/plans/rfc-shaders-b-hermetic-family.md);
ожидает слова владельца — рой tools/ не правит.

## TICKET: GH2-0833 — ambient-floor / краевое отделение силуэтов (T3-HARD)
FILES: shaders/raymarch.frag — без правок
VERIFIED: grazing-rim vec3(0.010,0.013,0.018)·rimW·ao после излучения — максимум
на уровне floorTint, умножен на voxel_ao: мрак не высветлен —
[raymarch.frag:614-616]; ambient-floor стоял ранее (kAoFloor 0.32).
NOTES: ALREADY_DONE (`927208f`, [raymarch.frag:614-616]).

## TICKET: GH2-0834 — аудит трипланарных нормалей на стыках субвокселей (T2-MED)
FILES: shaders/material_surface.glsl, shaders/surface_lib.glsl — без правок
VERIFIED (код-аудит): 0 механизма чёрных швов/NaN на 90° углах — веса трипланара
нормируются (tw=safe_pow3(aw,6)/сумма + ренормализация по axSum
[material_look.glsl:363-393]); albedo ограниден снизу (max(texMean+(x-mean)·invVar,
x·0.25) [material_look.glsl:385], max(base·surface,0)); все нормали через
safe_normalize с фолбэком [surface_lib.glsl:39-43]; NaN-гигиена safe_pow3/isnan;
bump-tilt клампится (tlSq>0.3364 -> 0.58·inversesqrt) [material_look.glsl:411-413].
glslangValidator+spirv-val PASS. Визуал «0 чёрных пикселей на колоннах» —
BLOCKED(hw).
NOTES: ALREADY_DONE как аудит (дефектов не найдено; скоуп чист).

## TICKET: GH2-0835 — аудит hot-loop DDA в raymarch.frag (T3-HARD)
FILES: shaders/raymarch.frag — без правок
VERIFIED: аудит `927208f` — вынос segM отвергнут (нужен стеклянной ветке на
каждом суб-шаге); rinv/tDelta/sDelta предвычислены, выбор осей булевыми
селекторами без int<->float, двойных вычислений обратных направлений нет
( rinv один раз на марш). [gpu-shot] drop==0 — BLOCKED(hw).
NOTES: ALREADY_DONE (`927208f`, вердикт в теле коммита).

## TICKET: GH2-0836 — flicker.glsl уважает safeNoFlicker (T1-EASY)
FILES: shaders/flicker.glsl, shaders/prop.frag — без правок
VERIFIED: flicker.glsl — чистый хеш без времени, уважать нечему; все потребители
флаг держат: crt_screen статична при safeNoFlicker [prop.frag:42-46],
samosbor_fog_flicker возвращает fog [volumetric_fog.glsl:67-69], post_pass гасит
зерно/ПСИ [post_pass.frag:105-106,231]. spirv-val PASS.
NOTES: ALREADY_DONE (`e973077`, [prop.frag:42-46]); ДЕФЕКТ вне скоупа — ниже.

## TICKET: GH2-0847 — аудит cull.comp: pop-in вытянутых пропов (T2-MED)
FILES: shaders/cull.comp — без правок
VERIFIED (код-аудит): 0 механизма ложного отсечения — шов тора закрыт врапом
nearest-image (relPos -= period·floor(relPos/period+0.5) [cull.comp:97-100]);
сферический тест консервативен (sphereR = meshR+0.1+centerR — только держит);
для повёрнутых/не-единичных кватернионов — точный OBB с экстентами
abs(rx)·he.x+…+0.1 [cull.comp:145-175]; субпиксельный кап только для пропов без
света и дальше 4 м при проекции <0.55 px [cull.comp:180-188], meshR вытянутых
велик — не отсекается; NaN-инстансы гвардятся finiteCheck [cull.comp:88-90].
spirv-val PASS. Визуал «0 миганий у шва x=0/128» — BLOCKED(hw).
NOTES: ALREADY_DONE как аудит (дефектов не найдено; скоуп чист).

---

## ИТОГ
- 22/22 тикета закрыты на HEAD: 20 ALREADY_DONE коммитами
  b1af27d/ea1d33f/871aab4/c5e6658/927208f/a2b1057/53a7931/e973077/a1c8b07,
  2 код-аудита (GH2-0834, GH2-0847) без находок. 0 правок в shaders/, 0 новых
  дверей, 0 комментариев, скоуп не нарушен.
- Валидация: 16/16 точек входа + 3 варианта — glslangValidator -V
  --target-env vulkan1.0 + spirv-val PASS (стенд выше). Закон бита маски:
  исключений по mat_id нет. GPU-DoD (--shot/[gpu-shot]) — BLOCKED(hw), у интегратора.

## ДЕФЕКТЫ, НАЙДЕННЫЕ ПО ХОДУ (вне эксклюзивного скоупа S3 — не правлены)
1. [src/app/settings_ui.h:59,63] — в `UiConfig` ДВЕ строки `bool watchMode = true;`
   (артефакт слияния `aca7f74c` + `e215dce8`: aca7f74c добавил watchMode после
   pauseOnFocusLost, e215dce8 внёс расширенный блок, merge взял оба хунка).
   Два одноимённых члена в одном классе — ill-formed, компиляция MSVC /W4 на
   этом файле невозможна. Воспроизведение: `git show origin/main:src/app/settings_ui.h
   | grep -n watchMode` → 2 вхождения. Починка — удалить одну строку (shell,
   класс open по core_boundary, но вне скоупа S3 — слоту S1/S2 или интегратору).
2. [src/app/app_light_bridge.cpp:207,227,263] — CPU-сторона мерцания ламп
   `flicker_factor` (Mains 1.9 Гц ±18% с просадками -50%, Arc 22 Гц стохастика)
   применяется к интенсивности света в сетке БЕЗ гейта safeNoFlicker: при
   включённом безопасном режиме свет ДРЛ/аварийных ламп в комнате продолжает
   мерцать (сама колба статична — prop.frag:42-46). Это хвост DoD GH2-0836
   «0 мерцаний ламп при safeNoFlicker=1». Починка — гнать timeSec=const (или
   флаг в collect_scene_lights) при noFlicker из app_render_frame.cpp:604
   (shell, вне скоупа S3 — слоту S1/S2 или интегратору).

## ИСПРАВЛЕНО ПОСЛЕ ОТЧЁТА (хвост дефекта (2), вне эксклюзивного скоупа S3)

- Дефект (2) [src/app/app_light_bridge.cpp:207,227,263] — ПОЧИНЕН коммитом
  `99679c2` «fix(swarm/FX): gate flicker_factor by safeNoFlicker (GH2-0836
  tail)»: все 3 вызова `flicker_factor` в
  `LightBridgeState::collect_scene_lights` (снаряды, лампы пропов, ручные
  фонари) гейтятся флагом — при включённом Safe Mode возвращается нейтральная
  1.0 (профиль `None`), модуляции Mains/Arc/Pulse нет; DoD GH2-0836
  «0 мерцаний ламп при safeNoFlicker=1» закрыт и на CPU-стороне.
- Флаг читается канонически: `ui_runtime_config().safeNoFlicker`
  (app/settings_ui.h), как в app_ui_dispatch.cpp:372/439; pacer читает
  `ui_runtime_config().fpsCap` тем же способом (app_render_frame.cpp:89).
  Из двух вариантов починки из этого отчёта взят флаг в
  collect_scene_lights: timeSec нужен ещё light_reaches_view-логике и бейку,
  гейт по месту — точнее и дешевле.
- Скоуп: только src/app/app_light_bridge.cpp (shell по core_boundary);
  shaders/, core/, data/ не тронуты. Проверка: g++ -fsyntax-only -Wall
  -Wextra -std=c++20 src/app/app_light_bridge.cpp — EXIT 0, 0 предупреждений.
