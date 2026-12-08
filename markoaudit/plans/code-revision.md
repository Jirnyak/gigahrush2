# РЕЕСТР К РЕВИЗИИ КОДА — долги без своего ряда (2026-12-04)

Слово владельца 2026-12-04: «после замыкания ядра — спецсессия ревизии всего кода на
"система ядра или легаси/костыль/хардкод" — нещадно резать». Этот файл — её вход.

Откуда: SKELETON.md (карта кода прозой) ушёл в `history/` по слову владельца
2026-12-04 («явно надо использовать их прибор» — карта кода теперь вывод
`python3 tools/code_map.py`). Перед архивацией два читателя рассудили по коду
(HEAD `0b0bc509`) все строки скелета со статусом РАСХОЖДЕНИЕ: исполненные и
ведущиеся в живых планах (core-closure, ladder, module-language, effects, shooter,
items-as-props) сюда НЕ перенесены; здесь — живые долги, которых нет ни в одном
плане, и те, что держались только на датированных хрониках `NEXT_SESSION.md`.
Метод — timaert `9e334d07` (раздел «ДОЛГИ БЕЗ СВОЕГО РЯДА»).
Сверено с `origin/main` (`fa064760`, 2026-12-05): актуальные адреса и закрытия отмечены по живому дереву.

Правило файла: пункт снимается тем же коммитом, что его исполняет или сносит
(строка вычёркивается с хешем); новый пункт — с адресом `символ@файл` и одной
фразой «что не так в коде сегодня». Номер строки — только как подсказка на дату.

## Р1. Ложь в коде (дёшево, первым)

1. `src/world/types.h:16` («Change to 16 for 4096-voxel blocks») — живо на `origin/main`; смену
   `kSubDim` запрещают `static_assert(kSubDim == 8` в `destruct.cpp`, `clearance.cpp`
   и `po2_log2(kSubDim) == 3` в том же файле.
2. `src/game/room.h:117` (`GoalsScratch` — такого типа нет) и `src/game/room.h:119` («см. шапку» —
   шапки нет) — живо на `origin/main`.
3. `src/game/steer_probe.h:26` — живо на `origin/main` (называет снесённую `investigate_step`).
4. `kVerbPoses@src/game/body_pose.cpp:32-53` — живо на `origin/main`: 20 строк ПО ПОЗИЦИИ при `kVerbCount == 21`
   (21-й глагол `kVerbFulfil = 20@src/game/verb_table.h:43` молча получает нулевую позу, `GIGA_TABLE_BY_ENUM`
   нет; ссылка между таблицами не по имени, закон AGENTS.md).
5. ~~`CANON.md` S31 (~4148) утверждает рикошет — в `src/` его нет (0 вхождений
   ricochet/рикошет/reflect). Либо поправить канон, либо ряд на фичу — к владельцу.~~ — опровергнуто
   сверкой `72d5ae9b` (`master-plans-audit-2026-12-05.md:167`): рикошет ЕСТЬ на
   `origin/main` в `[src/game/combat.cpp:1307-1352]` (`cosInc`, `eRest`/`fFric`, искры и карв); реальный
   долг там же — зашитые списки `isSteel`/`isConcrete` и литералы `0.55f`/`0.40f`/`0.85f`/`0.70f`/`65`/`50`
   (`master-plans-audit-2026-12-04.md:141`).
6. ~~Справка оболочки~~ — **ЗАКРЫТО** (сверено 2026-12-06): в `src/game/console.cpp:318`
   подсказка `{"hud", "toggle the debug panel", ConsoleRequest::Hud}`, а снесённый `ride` в
   подсказках `src/app/main.cpp:8366,9175` заменён на существующую команду `ft` (`fasttravel`).

## Р2. Мёртвое: пишется — не читается, объявлено — не зовётся

7. `kGrenadeRestitution`, `kGrenadeFriction`, `kGrenadeRestSpeed@src/game/combat.h:159-161` —
   живо на `origin/main`: 0 читателей с `e262296d` (отскок — твёрдость материала через `rigid_attach_sphere`).
8. `Perception::grudge@src/game/ai.h:361` — живо на `origin/main` и после `0ce6d1ac` (который снёс 8 других мёртвых полей и `rhythm`, но `grudge` оставил): пишется в `src/game/ai.cpp:392`, не читается.
9. `MemoryRecall::foe@src/game/ai.h:323` — живо на `origin/main`: пишется в `src/game/ai.cpp:346`, не читается в `src/`.
10. `AiBrain::decisions`, `AiBrain::switches@src/game/ai.h:65-66` — живо на `origin/main`: пишутся в `src/game/ai.cpp:549,555`, читаются только в `tests/suite_utilai.inl`.
11. `AiMemory::forget@src/game/ai.h:279` (`src/game/ai.cpp:305`) — живо на `origin/main`: 0 вызывающих в `src/`;
    `AiMemory::live_traces@src/game/ai.h:275` (`src/game/ai.cpp:292`) — только `tests/suite_utilai.inl`.
12. У 6 видов памяти из 8 (`MemFoe`, `MemFood`, `MemWater`, `MemRest`, `MemToilet`, `MemAlly@src/game/ai.h:144-149`) нет производителя (живы только `MemHurt@src/game/ai.cpp:481` и `MemDanger@src/game/ai.cpp:565`); ряды `kSiteIntents@src/game/ai.cpp:71-77` мертвы (читаются в `:403`).
13. `needs_step@src/game/needs.h:144-145` (`src/game/needs.cpp:153-154`) — живо на `origin/main`: параметры `mem`, `now` передаются и не читаются.
14. Ветки выбора скорости в `ai_step` (`src/game/ai.cpp:574-621`) недостижимы на `origin/main`: `owned` ставится только при
    `IntentFlee` (`:574-594`), поэтому ветка `IntentSafety` (`:620`) и `kErrandSpeed` (`:621`) недостижимы (шаг линии Б `e15e99ce` ещё не дошёл до шагов 3–5).
15. `room_rep@src/game/room.h:137-138` — живо на `origin/main`: колонка `rep` пишется (`room.cpp:124,240`), гасится (`witness.cpp:43-46`), сохраняется (`save.cpp:869-872,958-971,1816,1957`), читателя в геймплее нет. Решение владельца: читатель или снос.
16. Шина событий (`EventType@src/game/event_bus.h:9-21`, 9 типов) — живо на `origin/main`: из 9 типов читаются только `Deed` (`xp.cpp:18`, `witness.cpp:57`, `growth.cpp:22`), `NpcDied` (`main.cpp:3862`) и `PropDetached` (`cycle_count` в `main.cpp:7361,7373`); `ItemTransferred` (`loot.cpp:157,194,301`, `serve.cpp:288`) и `RelationChanged` (`witness.cpp:158`) пишутся без читателя; 4 типа (`None`, `NpcSpawned`, `NpcMigrated`, `FloorEntered`) никто не пишет в `src/`; `total_count@src/game/event_bus.h:72` читают только тесты.
17. Глаголы `hunt`, `profit` (`data/verbs.csv:15,17`, `kVerbHunt`/`kVerbProfit@src/game/verb_table.h:36,38`, и `haul` `:37`) — живо на `origin/main`: никто не производит (`trade` и `patrol` живы через бартер/диалог и `ai_patrol_step`, `nest` в `room_declare` тегах).
18. `src/game/wander.h:38-44` — живо на `origin/main`: `15.0f` вместо `kPackEpochTicks / kSimHz` (`:39,44`);
    `kMobMedianSpeedMps = 2.7f` (`:42`) — медиана `mobs.csv`, переписанная руками, а не
    выход генератора (константа обязана выводиться).

## Р3. Два кода одного закона, скрытые дефекты

19. Слух свидетеля и поле шума считают расстояние двумя кодами — живо на `origin/main`:
    `src/game/witness.cpp:117-121` против `noise_distance@src/game/noise.cpp`.
20. ~~Скрытый дефект: топот публикует `NpcId`, слушатели фильтруют по entt-целому~~ — **ЗАКРЫТО**
    (сверено 2026-12-06): `src/game/encumbrance.cpp:180` теперь публикует `entt::to_integral(e)`
    в согласии с `src/game/perceive.cpp:255` и `src/game/sight_probe.h:345`.
21. Контракт 4096 акторов — два несвязанных дома на `origin/main`: `kActorContract@src/render/prop_pass.h:29`
    и `kMobBudgetCap@src/game/mob_table.h:110`; симуляция кап рендера не знает
    (`src/game/mob_spawn.cpp:351` «bounded by the 4096» без проверки).
22. ~~Корень (`MoveLock`) не едет в сейв и не виден в углу эффектов HUD~~ — **ЗАКРЫТО**
    (сверено 2026-12-06): `effect_restore@src/game/effect.cpp:22-30` (`src/app/main.cpp:3233`)
    восстанавливает `MoveLock` из `EffectSlots` при загрузке для слотов `EffectOp::Root`, а
    `draw_status@src/app/hud_ui.cpp:178-187` показывает все живые слоты `EffectSlots`.
23. Нога наряда не закрывается (`ai_patrol_step@src/game/ai.h:457`, `src/game/ai.cpp:630-722`), прибытия после
    сноса токена не перемерены — нужен прогон.
24. Члены СРЕДА, ФОРМА, НАРОД предложения комнаты (CANON S12.4) не построены — живо на `origin/main`:
    (`src/game/room_supply.h:13-16` — только `supply_add_item`, `supply_add_interact`).
58. Поиск каталога данных — три кода одного закона: `resolve_texture_dir@src/render/material_textures.cpp`,
    `resolve_sound_dir@src/audio/audio_system.cpp` (ЗВ3а, 2026-12-08), `resolve_shader_dir@src/app/main.cpp`;
    и две копии `fs_path_from_utf8`/`fopen_utf8` (`src/app/app_paths.h`, `src/render/render_io.h`). Одна дверь
    «каталог `data/<имя>` рядом с бинарником или от рабочего» — при распиле оболочки после спринта.

## Р4. Изотропия и физика

25. `wrapi@src/core/wrap.h:8-11` — живо на `origin/main`: сворачивает `v % size` с ветвлением, хотя сторона мира —
    степень двойки (лечение — маска для стороны мира, отдельная дверь для
    произвольного периода). Владелец 2026-10-01: не трогать без замера.
26. Режим fly живёт в Z-фрейме — живо на `origin/main`: `src/sim/controller.cpp:50-54` — `camera_forward`
    и «вверх» по базису, в то время как обычная ходьба — в GravityFrame (`:28-48`).
27. `camera_forward@src/sim/camera.cpp:9-12` — живо на `origin/main`: рыскание вокруг z (`cos(yaw), sin(yaw)`): при боковой гравитации
    взгляд и ходьба расходятся. Долги изотропии записаны только навыком
    `dolgi-izotropiya` вне дерева — здесь их ряд.
28. Статического трения нет как закона (§64в) — живо на `origin/main`: `contact_impulse@src/sim/rigid.cpp:350`
    — `jtMax = mu * jn`, `jn` из скорости сближения подшага без накопления; порог
    съезда не зависит от µ, держит порог сна. Было только в `problems.md` §64в.

## Р5. Приборы и храповики

29. Поклеточная запись мимо тороидальной двери, прибора «пакетная / поклеточная»
    нет — живо на `origin/main`: `src/world/destruct.cpp:622` `types_mut()[ci] = …`, `src/render/gpu_medium_pass.cpp:716`
    `masks_mut()[ci]`; всего 10 сырых вызовов `types_mut`/`masks_mut` в 4 файлах (`destruct.cpp`, `gpu_medium_pass.cpp`, `save.cpp:1651-1652,1662-1663,1706-1707`, `main.cpp:903-904`).
30. Шесть родов конструкций без храповика, счёт растёт (замер 2026-12-04):
    `push_back` и родня 409 (было 323), `= -1` 102 (78), голый `unsigned` 153 (55;
    101 из них в `main.cpp`), heap-члены 496 (247), `map`/`string` 143 (76). Живо на `origin/main` (`tools/check_source_rules.cmake` держит только `GIGA_COMMENTS`).
31. Закон приборов 7: `wired` не замечает отложку, пережившую свою причину
    (`check_wired@tools/check_wired.cmake`) — живо на `origin/main`.
32. Закон приборов 8: `wired` считает место вызова, а не достижимость — вызов в
    `if (false)` проходит (`tools/check_wired.cmake`) — живо на `origin/main`.
33. `kPassName@src/app/main.cpp:9854-9858` — живо на `origin/main`: порядок строк без закона, проверена
    только длина (`GIGA_TABLE_BY_ENUM` не стоит).
34. Марш растра стоит на обрыве занятости (§86) — не перемерено, нужен GPU-замер.
35. Двери в документах: карта кода помечает мёртвую `символ@src/…` (✗), гейтом это
    не стережётся; `doc_refs` снят вместе со SKELETON (строгой формы адресов живые
    документы не держат: CANON 167 отказов, core-closure 106).

## Р6. Держались только хроникой `NEXT_SESSION.md` — поднять в живой план

36. ~~Кап `kZoneFlowMaxPlanes` = 16 и переполнение (`overflow*`) вопреки §89.4~~ — **ЗАКРЫТО**
    (сверено 2026-12-06): `kZoneFlowMaxPlanes` и 7 векторов `overflow*` снесены в `src/game/zone_nav.{h,cpp}`;
    `ZoneFlow::planes@src/game/zone_nav.h:155-157` и `bake_zone_flow@src/game/zone_nav.cpp:964-970` выделяют плоскости по максимальной степени зоны графа.
37. Силы мобам (`Climb` ставится только в `src/game/embody.cpp:105-107`, в `src/game/mob_spawn.cpp` отсутствует; у мобов мгновенная ступенька на атом) и
    нав, судящий вертикаль не временем (S30 п.6) — живо на `origin/main`.
38. ~~Цена обрыва в графе зон (`src/game/zone_nav.cpp`)~~ — **ЗАКРЫТО** (сверено 2026-12-06):
    `kZoneCliffFreeCells = 1`, `kZoneCliffBaseCost = 64u@src/game/zone_nav.h:137-138`,
    `cell_drop_depth`/`face_transition_cost@src/game/zone_nav.cpp:15,36-64,548` и кратчайшие пути
    Дейкстрой в `bake_zone_dist@src/game/zone_nav.cpp:669-819` (`zone_next@src/game/zone_nav.cpp:855,885`).
39. ~~Скан трёх сеялок `src/game/floor_dress.cpp` и `floor_standable@src/world/surface.cpp` спрашивают ТИП клетки~~ — **ЗАКРЫТО**
    (сверено 2026-12-06): `src/world/surface.{h,cpp}` (`is_solid_mat`, `sub_is_solid`, `cell_has_solid`, `cell_full_solid`, `surface_face_at@src/world/surface.cpp:15-133`, `floor_standable@src/world/surface.cpp:135-181`) и три сеялки `src/game/floor_dress.cpp:62,70,130,141,150,242,252,267,277` переведены на субвоксельные маски и твёрдую фазу (`MatPhase::Solid`).
40. Смерть 13-интентного словаря (`IntentId@src/game/ai.h:29-44`) — одна сумма S13 (шаги 1–2 линии Б `aeedf7d8`, `0ce6d1ac` посажены; шаги 3–5 в работе, `e15e99ce`).
41. Копия прибытия харнесса `--ride` в `src/app/main.cpp:9775-9844` мимо `arrive_after_ride@src/app/main.cpp:2799` — живо на `origin/main`.
42. И3б: звук шагов из одометра (`gt->metres@src/game/body_pose.cpp:433-435`), а не своим периодом (`footstep_period_ticks@src/game/encumbrance.h:33`) — живо на `origin/main`.
43. Контекст эффекта (противогаз не смягчает споры): у `data/effects.csv` (7 столбцов: `id,name,quantity,op,value,dur_ms,note`) нет
    колонки контекста, хотя core-closure Б5 обещал её «с З6» — З6 закрыт. Живо на `origin/main`.
44. Действие «открыть» для жителя (ключ жителя ничего не открывает): core-closure
    ссылается на «Д1», в `effects.md` Д1–Д6 строки нет. Живо на `origin/main`.
45. ~~Окно разговора зовёт `conv_activate` мимо сим-тика~~ — закрыто З8 К1 (`b7bef935`, 2026-12-05): окно
    ставит заявку, `conv_choose` исполняется в сим-тике. ~~Стол костей (`dice_roll`/`dice_hold` из отрисовки)~~ — **снесён `1981bc54` (С1, 2026-12-05)**: кости переведены в модуль `src/game/programs/dice.{h,cpp}` поверх `Session@src/game/session.cpp`, старые `dice.{h,cpp}` и панель в `main.cpp` удалены (0 вхождений `dice_roll`/`dice_hold` в `src/`). **Остаток пункта:** окно крафта (`src/app/craft_ui.cpp:206`, уйдёт с К7 / С6).
46. Деяние подбора (`deed_publish@src/game/deed.h:19-21`, опыт за всё: цена опыта в `data/verbs.csv:19,22` есть только у `kill` и `fulfil` через `quests.csv:2`) — живо на `origin/main`.

## Р7. Сверка планов marko 2026-12-05 — слово владельца «вырезать» и долги без шага

Источник — `markoaudit/master-plans-audit-2026-12-05.md` (решения №1–16); пункты с шагом
(замах, сумма боя, З8, З9, Д2д) живут в своих планах и сюда не перенесены.

47. `CameraTag` — признак «игрок» в симуляции: сокращён с 17 файлов / 39 вхождений до 13 файлов / 34 вхождения в `src/game/`
    (сверено 2026-12-06; снят в `body_pose`, `loot`, `rumour`, `floor_stream`, `wander`, стамина/шаг `encumbrance.cpp`; осталась только телеметрия `out.sawPlayer` в `encumbrance.cpp:106` и `cameraDamage` в `samosbor.cpp`);
    второй признак — флаг пула `NpcPlayer@src/game/npc_pool.h:87,117`. Владелец: вырезать нещадно, шов сервера не строить (№9).
48. ~~`PowerGridState@src/game/combat.h` — щиток вне навесов~~ — вырезан `6e359f3c` (2026-12-05: заглушка, саботаж, ключи в файле этажа, `ShieldProgram`). ~~Остаток пункта — класс «хардкод мимо навесов»: ветки лампоглаза и ковра в `src/app/main.cpp` (№13)~~ — **вырезаны `57f2eec9` (2026-12-05)**: ветки вспышки лампоглаза, ковра-споровика, камуфляжа и мокрой регенерации в `main.cpp` плюс `monster_traits.*` снесены полностью (0 вхождений `PowerGridState`/`lampoglaz`/`kovrik` в `src/app/main.cpp`).
49. `item_table_fingerprint@src/game/save.cpp:465-469` / `mob_table_fingerprint@src/game/save.cpp:471-475` / `row_table_fingerprint@src/game/save.cpp:477-486`
    уже хешируют строковые id (`kItemIdStrs`, `kMobTokens`, id эффектов/перков/квестов/осей крафта/действий/глаголов) вместо `name_ru`, но `save_read@src/game/save.cpp:630-639`
    всё равно отказывает при любой добавленной или переставленной строке, а в блобе пула `src/game/npc_pool.cpp:442` (`inv.slots[s].item = static_cast<ItemId>(r.u32())`)
    и в сейве хранятся сырые числовые индексы `ItemId` без перенумерации по `id` (№6). Остаток открыт.
50. ~~`kProjGravity@src/game/combat.h` (`6.0f`), `kGunGravityPct@src/game/combat.h` (`40`)~~ — **ЗАКРЫТО (№15)**: снесены, снаряд падает по `gravity().at(tr.pos)` (`src/game/combat.cpp:1176`), `proj_speed_mps` в СИ (`data/weapons_ranged.csv:2-31`).
51. Три закона слуха — **ЧАСТИЧНО ЗАКРЫТО** (сверено 2026-12-06, см. `sound-field.md`): `SoundField@src/game/sound_field.{h,cpp}`
    подключён к `perceive.cpp:252`, `witness.cpp:125`, `audio_system.cpp:173,180`, `door_crowd.cpp:30-34`; снесены
    `sub_thickness_cells` в `spatial_audio.cpp`, `std::sqrt` в `witness.cpp`, `UiSynth` (`synth_ui.*`, `CMakeLists.txt`), немые двери в `door_crowd.cpp`;
    `refDist/maxDist` читаются (`audio_mixer.cpp:236-237`, `audio_system.cpp:181`); №20 (`encumbrance.cpp:180` → `entt::to_integral`) закрыт.
    **Остаток:** `sub_thickness_cells@src/game/sight_probe.h:356`, fallback `noise_distance`/`loudest_heard@src/game/noise.cpp:214-259`,
    прямые `noise_publish` в `src/app/main.cpp:6489,6976,7011,7359`.
52. ~~`NoiseSource@src/game/noise.h:15-27` — ложные хвосты~~ — сняты `24955e7f` (2026-12-05, сносом мёртвого после щитка).
53. ~~`henyey_greenstein_phase@shaders/volumetric_fog.glsl` — ноль вызовов~~ — снят `24955e7f` (2026-12-05, 0 вхождений в `shaders/`).
54. ~~`giga_game` линкует `giga_audio`~~ — ребро перенесено в приложение `24955e7f` (2026-12-05; `CMakeLists.txt:301-309,603`: `giga_game` линкует только `giga_core`, `gigahrush2` линкует `giga_game` и `giga_audio`).
55. Текст стены изотропии в `src/game/floor_gen.cpp:87-92` уже перечисляет все реальные блокеры X/Y-этажа
    (`stamp_lift_pillars`, `stamp_lift_protection`, `kFloorArrivalCoord` по Z, AABB тел по Z, покраска стен, туман `pos.xy`, yaw антуража, `CameraTag::eyeOffset`). Ложь в тексте снята; неготовность X/Y-этажей открыта.
56. ~~Глифа ₽ нет в диапазонах шрифта `src/render/imgui_layer.cpp:117-128`~~ — **ЗАКРЫТО** (сверено 2026-12-06): в `kExtraRanges@src/render/imgui_layer.cpp:125` добавлен диапазон `0x20A0, 0x20CF` (включает `₽` `U+20BD`).
57. ~~D3 / V-11: двойной CRT `ImGuiLayer::draw_crt_overlay`~~ — **СНЕСЕНО** (сверено 2026-12-06: 0 вхождений `draw_crt_overlay` в `src/`).
