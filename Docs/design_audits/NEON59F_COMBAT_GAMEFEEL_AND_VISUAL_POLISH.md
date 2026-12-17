# Аудит боевой отдачи, частиц и постобработки (NEON-59F)

## Зона работы

Правки внесены строго в открытую оболочку (`shell` по `tools/core_boundary.txt`):

- `src/render/vk_renderer.h`
- `src/render/vk_renderer.cpp`
- `src/app/app_render_frame.cpp`
- `shaders/post_pass.frag`
- `shaders/particle.vert`
- `shaders/particle.frag`
- `shaders/shard.vert`
- `shaders/shard.frag`

Замороженные `.comp`, `src/app/main.cpp`, `src/input/*`, `src/game/*`, `data/*`, `tools/*`, `tests/*` и UI-файлы прошлых волн не затронуты.

## Убранная вялость и мыло в бою (ДО -> ПОСЛЕ)

| Файл и строки | Проблема (ДО) | Решение (ПОСЛЕ) |
|---|---|---|
| `src/render/vk_renderer.h:113`, `src/render/vk_renderer.cpp:880-882` | Свободный слот `PostPush.style1[3]` пустовал (`0.0f`); постобработка не получала сигнала о выстреле, ударе или проломе стены. | Добавил поле `VulkanRenderer::impactPulse` (`0..1`) и пробросил его в `push.style1[3]` (строго `0.0f` в `shotCleanMode` и `safeNoFlicker`). Размер `PostPush` остался 80 байт, контракты `static_assert` и сигнатуры функций не менялись. |
| `src/app/app_render_frame.cpp:76-90, 308-405, 673-674` | Пролом стены/взрыв (`ctx.prof.carveT.carved`) и бросок (`kActHurl`) не давали ни отдачи камеры, ни световой вспышки, ни импульса постобработки; замах ближнего боя всегда валил камеру в одну сторону. | Подключил к `CombatPulseState` пролом стены (`carveT.cells` масштабирует отдачу, чередующийся крен, оранжевую вспышку радиусом 12 м и `impactPulse`) и бросок (`kActHurl`), сделал чередование стороны крена при ударах и передал `impactPulse` в `ctx.renderer`. |
| `shaders/post_pass.frag:124-135, 214-217` | Боевой удар не давал краткого оптического толчка по краям экрана (при этом в центре экрана любое размытие вредно для прицеливания). | Добавил краевую хроматическую вспышку `impactCa` (`smoothstep(0.10, 0.52, centerDist2)`) и лёгкое краткое затемнение кромки (`0.12 * impactPulse`) с нулём новых выборок текстур в спокойном кадре и полным отключением в `safeNoFlicker`/`shotClean`. |
| `shaders/particle.vert:52-85`, `shaders/particle.frag:22-44` | Искры выстрелов и рикошетов (`emissive = 235`) рисовались тем же круглым мыльным диском (`smoothstep(0.55, 1.0, r)`), что и пыль, и теряли ощущение скорости и жара. | В `particle.vert` добавил вытягивание горячих частиц (`em > 0.25`) вдоль экранной проекции скорости `cur - prev` (без смены вершинных форматов и без влияния на пыль/кровь/капли). В `particle.frag` добавил раскалённое ядро `hotCore` с беловато-жёлтым пиком и резким краем без единого дополнительного деления. |
| `shaders/shard.vert:26-80`, `shaders/shard.frag:14-35` | Осколки разрушенных пропов освещались как плоские безнормальные ленты (`vec3(0.0)` в `dressing_light` и `bounce_light`), из-за чего сливались с фоном. | Вывел фасетную нормаль `vNormal` (`location = 3`) из ориентации ребра осколка, объединил `dressing_light` и `bounce_light` в один проход `dressing_light_with_bounce` (меньше работы в светосетке на фрагмент) и добавил краевой блик от прямого света. |

## Производительность и инварианты (RTX 3060 + M2 Pro TBDR)

- `post_pass.frag`: 0 новых чтений `sSceneColor` при `impactPulse == 0` и 0 лишних делений.
- `particle.vert` / `particle.frag`: ветка вытягивания работает только для горячих искр (`em > 0.25`); в `particle.frag` 0 делений и 0 новых буферов.
- `shard.frag`: вместо двух отдельных обходов светосетки (`dressing_light` + `bounce_light`) выполняется один `dressing_light_with_bounce`, что снижает число чтений SSBO на фрагмент осколка.
- В C++ нет новых аллокаций в кадре, нет `try`/`catch`/`throw`/`dynamic_cast`, сигнатуры методов не изменены.
