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
6. Справка оболочки — живо на `origin/main`: `src/app/main.cpp:8246` всё ещё перечисляет
   снесённый `ride` в консольной подсказке (`console.cpp` команды `ride` нет); `src/game/console.cpp:317`
   говорит `"toggle the HUD overlay"`, а переключает `showHud` отладочной панели (`src/app/main.cpp:4200,7757`).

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
20. Скрытый дефект — живо на `origin/main`: топот публикует `NpcId` (`src/game/encumbrance.cpp:182-183`), слушатели
    фильтруют по entt-целому (`src/game/perceive.cpp:249`, `src/game/sight_probe.h:338-339`). Немо
    только потому, что тяжесть топота `1` (`encumbrance.cpp:180`) ниже порога `kInvestigateMinSeverity = 2` (`src/game/investigate.h:14`).
21. Контракт 4096 акторов — два несвязанных дома на `origin/main`: `kActorContract@src/render/prop_pass.h:29`
    и `kMobBudgetCap@src/game/mob_table.h:110`; симуляция кап рендера не знает
    (`src/game/mob_spawn.cpp:351` «bounded by the 4096» без проверки).
22. Корень (`MoveLock`) не едет в сейв и не виден в углу эффектов HUD — живо на `origin/main`:
    `effect_apply@src/game/effect.cpp:16-19` на `EffectOp::Root` пишет только `MoveLock`; `save.h:266` и
    `draw_status@src/app/hud_ui.cpp:178-187` видят только `EffectSlots`.
23. Нога наряда не закрывается (`ai_patrol_step@src/game/ai.h:457`, `src/game/ai.cpp:630-722`), прибытия после
    сноса токена не перемерены — нужен прогон.
24. Члены СРЕДА, ФОРМА, НАРОД предложения комнаты (CANON S12.4) не построены — живо на `origin/main`:
    (`src/game/room_supply.h:13-16` — только `supply_add_item`, `supply_add_interact`).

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

36. Кап `kZoneFlowMaxPlanes@src/game/zone_nav.h:144` = 16 и переполнение (`src/game/zone_nav.cpp:830-836`) вопреки §89.4 — живо на `origin/main`.
37. Силы мобам (`Climb` ставится только в `src/game/embody.cpp:105-107`, в `src/game/mob_spawn.cpp` отсутствует; у мобов мгновенная ступенька на атом) и
    нав, судящий вертикаль не временем (S30 п.6) — живо на `origin/main`.
38. Цена обрыва в графе зон (`src/game/zone_nav.cpp`) — живо на `origin/main`.
39. Скан трёх сеялок `src/game/floor_dress.cpp:63,129,241` и `floor_standable@src/world/surface.cpp:10` спрашивают ТИП клетки — живо на `origin/main`.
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

47. `CameraTag` — признак «игрок» в симуляции: на `origin/main` 17 файлов `src/game/`, 39 вхождений (в т.ч. добыча моба
    `mob_attack_step@src/game/combat.cpp:469,1093,1663,1750,1800`, `src/game/wander.cpp:113`, лут `src/game/loot.cpp:171,273`,
    слухи `src/game/rumour.cpp:53`, такт `src/game/encumbrance.cpp:101`, граната, `floor_stream.cpp:367`); второй признак — флаг пула `NpcPlayer@src/game/npc_pool.h:87,117`. Владелец: вырезать
    нещадно, шов сервера не строить (№9).
48. ~~`PowerGridState@src/game/combat.h` — щиток вне навесов~~ — вырезан `6e359f3c` (2026-12-05: заглушка, саботаж, ключи в файле этажа, `ShieldProgram`). ~~Остаток пункта — класс «хардкод мимо навесов»: ветки лампоглаза и ковра в `src/app/main.cpp` (№13)~~ — **вырезаны `57f2eec9` (2026-12-05)**: ветки вспышки лампоглаза, ковра-споровика, камуфляжа и мокрой регенерации в `main.cpp` плюс `monster_traits.*` снесены полностью (0 вхождений `PowerGridState`/`lampoglaz`/`kovrik` в `src/app/main.cpp`).
49. `item_table_fingerprint@src/game/save.cpp:392-396` / `mob_table_fingerprint@src/game/save.cpp:398-402` хешируют `kItemNames`/`kMobNames` (`name_ru`); любая
    новая строка — отказ загрузки. До EA — имена строк (`id`) в сейве и перенумерация (№6). Живо на `origin/main`.
50. `kProjGravity@src/game/combat.h:155` (`6.0f`), `kGunGravityPct@src/game/combat.h:80` (`40`) — свой закон тяжести снаряда; `proj_speed_mps`
    в `data/weapons_ranged.csv:2-30` не в СИ (28–88 м/с). Поле `g(pos)` + скорости в СИ (№15). Живо на `origin/main`.
51. Три закона слуха — живо на `origin/main`: `sub_thickness_cells@src/audio/spatial_audio.cpp:105` (`src/game/sight_probe.h:350`), прямая без
    стен в `src/game/noise.cpp`, свой `std::sqrt` в `src/game/witness.cpp:117`; `refDist/maxDist` без
    читателя (`src/audio/audio_mixer.cpp:61-62`, `src/audio/audio_types.h:45-46`); `UiSynth@src/audio/synth_ui.h:9` (`CMakeLists.txt:300`); ложные источники (`NoiseSource::Door@src/app/main.cpp:6444,7243`, `WeaponFire@src/app/main.cpp:6928`, `Body@src/app/main.cpp:6963`, немой `src/game/door_crowd.cpp`).
    Один судья слышимости (№4); №19, №20 и №42 сводятся туда же.
52. ~~`NoiseSource@src/game/noise.h:15-27` — ложные хвосты~~ — сняты `24955e7f` (2026-12-05, сносом мёртвого после щитка).
53. ~~`henyey_greenstein_phase@shaders/volumetric_fog.glsl` — ноль вызовов~~ — снят `24955e7f` (2026-12-05, 0 вхождений в `shaders/`).
54. ~~`giga_game` линкует `giga_audio`~~ — ребро перенесено в приложение `24955e7f` (2026-12-05; `CMakeLists.txt:301-309,603`: `giga_game` линкует только `giga_core`, `gigahrush2` линкует `giga_game` и `giga_audio`).
55. Текст стены изотропии в `src/game/floor_gen.cpp:88-92` называет единственным блокером лифт; X/Y-этаж
    сломает ещё AABB по Z, покраску стен, туман `pos.xy`, yaw антуража, глаз камеры. Живо на `origin/main`.
56. Глифа ₽ нет в диапазонах шрифта `src/render/imgui_layer.cpp:117-128` (`kExtraRanges` без `0x20BD`, `AddText` без `₽`; знак в коде 7 раз). Живо на `origin/main`.
