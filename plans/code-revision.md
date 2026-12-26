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

1. ~~`src/world/types.h:16` («Change to 16 for 4096-voxel blocks»)~~ — **ЗАКРЫТО**: комментарий снят, избыточные комментарии `src/world/{types,gravity,surface}.h` зачищены, голого `unsigned` в `src/world/` — 0.
2. ~~`src/game/room.h:117,119` (`GoalsScratch` / «см. шапку»)~~ — **ЗАКРЫТО (`071d6195`)**: ложная ссылка `(see above)` на `room.h:21` заменена, `GoalsScratch` отсутствует.
3. ~~`src/game/steer_probe.h:26` (называет снесённую `investigate_step`)~~ — **ЗАКРЫТО (`071d6195`)**: ложный комментарий снят (`SteerLink::Noise` жив).
4. ~~`kVerbPoses@src/game/body_pose.cpp`~~ — **ЗАКРЫТО** до волны marko: 21 строка, `GIGA_TABLE_BY_ENUM(..., kVerbCount)` и `rows_match_ids(kVerbPoses, kVerbIds)` судят порядок и число компилятором.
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
13. ~~`needs_step@src/game/needs.h:144-145`~~ — **ЗАКРЫТО (`071d6195`)**: мёртвые параметры `mem`, `now` удалены из `needs_step@src/game/needs_step.{h,cpp}` и всех вызовов (`main.cpp`, `suite_needs`, `suite_soak`).
14. Ветки выбора скорости в `ai_step` (`src/game/ai.cpp:574-621`) недостижимы на `origin/main`: `owned` ставится только при
    `IntentFlee` (`:574-594`), поэтому ветка `IntentSafety` (`:620`) и `kErrandSpeed` (`:621`) недостижимы (шаг линии Б `e15e99ce` ещё не дошёл до шагов 3–5).
15. `room_rep@src/game/room.h:137-138` — живо на `origin/main`: колонка `rep` пишется (`room.cpp:124,240`), гасится (`witness.cpp:43-46`), сохраняется (`save.cpp:869-872,958-971,1816,1957`), читателя в геймплее нет. Решение владельца: читатель или снос.
16. Шина событий (`EventType@src/game/event_bus.h:9-21`, 9 типов) — живо на `origin/main`: из 9 типов читаются только `Deed` (`xp.cpp:18`, `witness.cpp:57`, `growth.cpp:22`), `NpcDied` (`main.cpp:3862`) и `PropDetached` (`cycle_count` в `main.cpp:7361,7373`); `ItemTransferred` (`loot.cpp:157,194,301`, `serve.cpp:288`) и `RelationChanged` (`witness.cpp:158`) пишутся без читателя; 4 типа (`None`, `NpcSpawned`, `NpcMigrated`, `FloorEntered`) никто не пишет в `src/`; `total_count@src/game/event_bus.h:72` читают только тесты.
17. Глаголы `hunt`, `profit` (`data/verbs.csv:15,17`, `kVerbHunt`/`kVerbProfit@src/game/verb_table.h:36,38`, и `haul` `:37`) — живо на `origin/main`: никто не производит (`trade` и `patrol` живы через бартер/диалог и `ai_patrol_step`, `nest` в `room_declare` тегах).
18. `src/game/wander.h:38-44` — живо на `origin/main`: `15.0f` вместо `kPackEpochTicks / kSimHz` (`:39,44`);
    `kMobMedianSpeedMps = 2.7f` (`:42`) — медиана `mobs.csv`, переписанная руками, а не
    выход генератора (константа обязана выводиться).

## Р3. Два кода одного закона, скрытые дефекты

19. ~~Слух свидетеля и поле шума считают расстояние двумя кодами~~ — **ЗАКРЫТО (`071d6195`)**: единая дверь `sound_free_range_m@src/game/sound_field.{h,cpp}` для `spread_budget_m` и `witness.cpp:106` (`noise_distance` снесена).
20. ~~Скрытый дефект: топот публикует `NpcId`, слушатели фильтруют по entt-целому~~ — **ЗАКРЫТО**
    (сверено 2026-12-06): `src/game/encumbrance.cpp:180` теперь публикует `entt::to_integral(e)`
    в согласии с `src/game/perceive.cpp:255` и `src/game/sight_probe.h:345`.
21. Контракт 4096 акторов — **ЧАСТИЧНО ЗАКРЫТО (рендер ✓)**: `static_assert(kActorContract == game::kMobBudgetCap)` в `src/render/body_instances.cpp`, громкая телеметрия переполнения `prop_pass.{h,cpp}`; остаток — явный кап в `src/game/mob_spawn.cpp:351` (Линия В).
22. ~~Корень (`MoveLock`) не едет в сейв и не виден в углу эффектов HUD~~ — **ЗАКРЫТО**
    (сверено 2026-12-06): `effect_restore@src/game/effect.cpp:22-30` (`src/app/main.cpp:3233`)
    восстанавливает `MoveLock` из `EffectSlots` при загрузке для слотов `EffectOp::Root`, а
    `draw_status@src/app/hud_ui.cpp:178-187` показывает все живые слоты `EffectSlots`.
23. Нога наряда не закрывается (`ai_patrol_step@src/game/ai.h:457`, `src/game/ai.cpp:630-722`), прибытия после
    сноса токена не перемерены — нужен прогон.
24. Члены СРЕДА, ФОРМА, НАРОД предложения комнаты (CANON S12.4) не построены — живо на `origin/main`:
    (`src/game/room_supply.h:13-16` — только `supply_add_item`, `supply_add_interact`).
58. Поиск каталога данных — **ЧАСТИЧНО ЗАКРЫТО (`7cae1f6c`, `2e6aa82e`)**: единая дверь `giga::app::resolve_resource_dir@src/app/app_paths.{h,cpp}`
    (с UTF-8 env и `../Resources/` для macOS `.app`) подключена в `resolve_shader_dir@src/app/main.cpp`;
    `resolve_texture_dir@src/render/material_textures.cpp` переведён на UTF-8 `get_env_utf8("GIGA_TEXTURE_DIR")`,
    `../Resources/data/textures` для macOS `.app` и проверку пробного файла `kTextureSets[0].albedo` (`2e6aa82e`);
    остаток — свести `resolve_texture_dir`/`resolve_sound_dir@src/audio/audio_system.cpp` на единую дверь
    и убрать дубль `fs_path_from_utf8`/`fopen_utf8` в `src/render/render_io.h`.

## Р4. Изотропия и физика

25. `wrapi@src/core/wrap.h:8-11` — живо на `origin/main`: сворачивает `v % size` с ветвлением, хотя сторона мира —
    степень двойки (лечение — маска для стороны мира, отдельная дверь для
    произвольного периода). Владелец 2026-10-01: не трогать без замера.
26. ~~Режим fly живёт в Z-фрейме~~ — **ЗАКРЫТО** (`src/sim/controller.cpp:19-44`: и ходьба, и `ctl.fly` работают в `GravityFrame`; подтверждено `test_six_axis_isotropy@tests/world_test.cpp`).
27. ~~`camera_forward@src/sim/camera.cpp` — рыскание вокруг z~~ — **ЗАКРЫТО** (`src/sim/camera.cpp:115-139` использует `GravityFrame`; остаток Z-хардкода в `camera_eye_of@src/sim/camera.cpp:36-45` и `find_standable_cell@src/game/save.cpp:1464-1505` переведены на `GravityFrame`; подтверждено `test_six_axis_isotropy`).
28. ~~Статического трения нет как закона (§64в)~~ — **ЗАКРЫТО** (`contact_impulse@src/sim/rigid.cpp:357-400` + вес-зависимое кулоново трение многоточечных опор `ContactForm` в `src/sim/rigid.cpp:1224-1305`; подтверждено `test_rigid_static_friction_slope@tests/world_test.cpp`).

## Р5. Приборы и храповики

29. Поклеточная запись мимо тороидальной двери — **ЧАСТИЧНО ЗАКРЫТО (`src/world/`, `src/render/` и `save.cpp` чисты ✓: `6a7e338c`, `2e6aa82e`, `bbcb1988`)**: `settle_sub_page@src/world/destruct.cpp` переведён на `MacroGrid::set_cell` + добавлена shield-aware дверь `write_matter_bits@src/world/destruct.{h,cpp}`; `gpu_medium_pass.cpp` (`2e6aa82e`) и `src/game/save.cpp` (`bbcb1988`) очищены (`0` сырых `types_mut`/`masks_mut` в `src/world/`, `src/render/`, `src/game/`). **Остаток:** `src/app/main.cpp:924-925` (перемещение векторов целиком при обмене мира).
30. Шесть родов конструкций без храповика: `GIGA_COMMENTS` снижен до **`2686/3105`** строк (`2385/2625` хвостов); в `src/render/` и 14 файлах `src/app/*` (`!main.cpp`) и `src/world/` голых `unsigned` (кроме `%llu`) = **0**; в `src/app/main.cpp` вычищены все 17 `/W4 C4456` затенений.
31. Закон приборов 7: `wired` не замечает отложку, пережившую свою причину
    (`check_wired@tools/check_wired.cmake`) — живо на `origin/main` (отложка сжата `deferred 3 → 2` в `071d6195`/`ede99c3a` вместе со срезом цикла L7 `10 → 6`: `embody`/`needs`/`serve`/`settle` вынесены из цикла).
32. Закон приборов 8: `wired` считает место вызова, а не достижимость — вызов в
    `if (false)` проходит (`tools/check_wired.cmake`) — живо на `origin/main`.
33. ~~`kPassName@src/app/main.cpp:9854-9858`~~ — **ЗАКРЫТО**: заменено на `gpu::kGpuPassRows@src/render/gpu_timer.h` с compile-time проверкой `GIGA_TABLE_BY_ENUM` (`main.cpp` читает `kGpuPassRows[i].name`).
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
41. ~~Копия прибытия харнесса `--ride` в `src/app/main.cpp` мимо `arrive_after_ride`~~ — **ЗАКРЫТО**: сведено к единым дверям `leave_current_floor()` + `streamer.travel(...)` + `arrive_after_ride(r, -1)`.
42. ~~И3б: звук шагов из одометра, а не своим периодом~~ — **ЗАКРЫТО** (волна marko `8a2d5be2`, приведено линией В): `footstep_period_ticks` снесён; звук шага и поза ног идут от одного одометра `Gait::metres`, его пишет только `gait_step`; длина шага — `step_stride_m@src/game/body_const.h`. Снесены второй писатель одометра в `encumbrance_step`, «перегруз укорачивает шаг» (литералы 0.35/0.65 без вывода) и счётчик шагов без читателя.
43. Контекст эффекта (противогаз не смягчает споры) — **ЯДРО ✓, носителя нет**: колонка `when` у `data/effects.csv` (У1в `3c3b177b`) и условия надетого (`wearing_gasmask`, целая вещь — `equipped_intact_index`) стоят; живы `gasmask_seal` и `antispore_clear`. Строки спор, газа и дыма (`spore_*`, `gas_*`, `smoke_cough`) не называет ни один носитель — источником станут аномалии и самосбор (СБ). `effect_eval`/`effect_mitigated`/`effect_remove`/`effect_clear_quantity` волны marko `f8ef2fe6` звали только тесты — снесены; «снять эффект» — значение закрытого словаря, исполняет `act_land` (Б-10, Э-1).
44. Действие «открыть» для жителя (ключ жителя ничего не открывает): core-closure
    ссылается на «Д1», в `effects.md` Д1–Д6 строки нет. Живо на `origin/main`.
45. ~~Окно разговора зовёт `conv_activate` мимо сим-тика~~ — закрыто З8 К1 (`b7bef935`, 2026-12-05). ~~Стол костей (`dice_roll`/`dice_hold` из отрисовки)~~ — **снесён `1981bc54` (С1, 2026-12-05)**. ~~Окно крафта (`src/app/craft_ui.cpp`)~~ — **ЗАКРЫТО**: в `craft_ui.{h,cpp}` 0 мутаций мира (все параметры `const`, возвращает POD `CraftUiRequest`), а бартер, ремонт, крафт и касса в `main.cpp` исполняются в 125 Гц сим-тике: окно ставит POD-заявку оболочки, тик зовёт прямые двери `barter_commit`, `craft_repair_item`, `craft_item`/`craft_disassemble`, `teller_*`. Модуль очередей К7 волны marko (`economy_drain_queues`) снесён.
46. Деяние подбора — живо: цена опыта — колонкой `xp` в `data/verbs.csv` (О1). Шкала «опыт из цены в рублях» (`deed_xp_from_value`/`deed_publish_valued`) волны marko `f8ef2fe6` снесена: противоречила решению о двух осях (награда торговли — деньги, не опыт). Оставлены граница `deed_publish` и множитель `Quantity::Xp` в `deed_xp_step`.

## Р7. Сверка планов marko 2026-12-05 — слово владельца «вырезать» и долги без шага

Источник — `history/markoaudit/master-plans-audit-2026-12-05.md` (решения №1–16); пункты с шагом
(замах, сумма боя, З8, З9, Д2д) живут в своих планах и сюда не перенесены.

47. `CameraTag` — признак «игрок» в симуляции: дополнительно вырезан из `src/sim/controller.{h,cpp}` (М2) и `src/game/encumbrance.{h,cpp}` (`out.sawPlayer`/`playerEffect` удалены) и `samosbor.cpp`; второй признак — флаг пула `NpcPlayer@src/game/npc_pool.h:87,117`. Владелец: вырезать нещадно, шов сервера не строить (№9).
48. ~~`PowerGridState@src/game/combat.h` — щиток вне навесов~~ — вырезан `6e359f3c` (2026-12-05: заглушка, саботаж, ключи в файле этажа, `ShieldProgram`). ~~Остаток пункта — класс «хардкод мимо навесов»: ветки лампоглаза и ковра в `src/app/main.cpp` (№13)~~ — **вырезаны `57f2eec9` (2026-12-05)**: ветки вспышки лампоглаза, ковра-споровика, камуфляжа и мокрой регенерации в `main.cpp` плюс `monster_traits.*` снесены полностью (0 вхождений `PowerGridState`/`lampoglaz`/`kovrik` в `src/app/main.cpp`).
49. ~~Ремаппинг `ItemId` в `run.sav` и `poolBlob`~~ — **ЗАКРЫТО** (`kSaveVersion = 47u` с обратной загрузкой `v46`, словарь ASCII `kItemIdStrs` и ремаппинг `player.inv`, `craft.known`, `ranged`, `acting`, `instances`, `desires` и `poolBlob` в `src/game/save.{h,cpp}`; подтверждено `item_table_remap_on_growth_and_reorder@tests/suite_saveload.inl`).
50. ~~`kProjGravity@src/game/combat.h` (`6.0f`), `kGunGravityPct@src/game/combat.h` (`40`)~~ — **ЗАКРЫТО (№15)**: снесены, снаряд падает по `gravity().at(tr.pos)` (`src/game/combat.cpp:1176`), `proj_speed_mps` в СИ (`data/weapons_ranged.csv:2-31`).
51. Три закона слуха — **ЧАСТИЧНО ЗАКРЫТО** (сверено 2026-12-06, см. `history/markoaudit/plans/sound-field.md`): `SoundField@src/game/sound_field.{h,cpp}`
    подключён к `perceive.cpp:252`, `witness.cpp:125`, `audio_system.cpp:173,180`, `door_crowd.cpp:30-34`; снесены
    `sub_thickness_cells` в `spatial_audio.cpp`, `std::sqrt` в `witness.cpp`, `UiSynth` (`synth_ui.*`, `CMakeLists.txt`), немые двери в `door_crowd.cpp`;
    `refDist/maxDist` читаются (`audio_mixer.cpp:236-237`, `audio_system.cpp:181`); №20 (`encumbrance.cpp:180` → `entt::to_integral`) закрыт.
    **Остаток:** `sub_thickness_cells@src/game/sight_probe.h:356`, fallback `noise_distance`/`loudest_heard@src/game/noise.cpp:214-259`,
    прямые `noise_publish` в `src/app/main.cpp:6489,6976,7011,7359`.
52. ~~`NoiseSource@src/game/noise.h:15-27` — ложные хвосты~~ — сняты `24955e7f` (2026-12-05, сносом мёртвого после щитка).
53. ~~`henyey_greenstein_phase@shaders/volumetric_fog.glsl` — ноль вызовов~~ — снят `24955e7f` (2026-12-05, 0 вхождений в `shaders/`).
54. ~~`giga_game` линкует `giga_audio`~~ — ребро перенесено в приложение `24955e7f` (2026-12-05; `CMakeLists.txt:301-309,603`: `giga_game` линкует только `giga_core`, `gigahrush2` линкует `giga_game` и `giga_audio`).
55. Изотропия X/Y-этажей — **ЧАСТИЧНО ЗАКРЫТО (ядро генерации столбов и опоры ✓)**: `stamp_lift_pillars`, `stamp_protection` (шахты, гермозоны и их проёмы) в `src/game/floor_gen.cpp` и `floor_standable` (`GravityField::effective_regime()`) в `src/world/surface.cpp` переведены на 6-осевой `GravityFrame`; `antourage.{h,cpp}` и `floor_seam.{h,cpp}` проверены чистыми. **Остаток:** `kFloorArrivalCoord`/`fast_hub_*` по Z, AABB тел по Z, покраска стен, туман `pos.xy`, `quat_about_z` yaw антуража в `src/app/main.cpp`.
56. ~~Глифа ₽ нет в диапазонах шрифта `src/render/imgui_layer.cpp:117-128`~~ — **ЗАКРЫТО** (сверено 2026-12-06): в `kExtraRanges@src/render/imgui_layer.cpp:125` добавлен диапазон `0x20A0, 0x20CF` (включает `₽` `U+20BD`).
57. ~~D3 / V-11: двойной CRT `ImGuiLayer::draw_crt_overlay`~~ — **СНЕСЕНО** (сверено 2026-12-06: 0 вхождений `draw_crt_overlay` в `src/`).
