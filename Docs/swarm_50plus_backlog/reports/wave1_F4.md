# ВОЛНА 1 · СЛОТ F4 — infirmary (T2-MED) — отчёт

Тикеты GH2-0109..GH2-0126, этаж `#12 infirmary`, скоуп `src/game/floors/infirmary/**`.
База: `origin/main` на `856e88a` (волна 1 — брифы слотов).

## Обозначения верификации

- Машина: Linux sandbox, **Clang 19.1.7, Release** (единственная доступная; стенды
  владельца — MSVC `/W4` и macOS — не забывали: CI мёртв с 2026-09-28, биллинг).
- Гейты без компилятора (на правленом дереве, до коммита):
  `cmake -P tools/check_source_rules.cmake` → `GIGA_SOURCE_RULES=PASS files_scanned=559`,
  храповики `GIGA_COMMENTS lines=1945/2425 tails=1912/2212` (0 новых комментариев);
  `cmake -DGIGA_ROOT=. -P tools/check_core_lock.cmake` → `GIGA_CORE_LOCK=PASS files=1463`;
  `cmake -P tools/check_ladder.cmake` → `GIGA_LADDER=PASS wall=0 up=0 cycle=6 faction=0`;
  `cmake -P tools/check_csv_columns.cmake` → `GIGA_CSV_COLUMNS=PASS`.
- Полная сборка и `ctest`: см. §Проверка сборки внизу.

## Тикеты

### GH2-0109 — Clang fix: неиспользуемая `kInfPier6x6` — ALREADY_DONE
Константа удалена коммитом `4c84963` («rebuild all 15 128^3 biome modules»):
`git show 4c84963 -- src/game/floors/infirmary/infirmary_gen.cpp` содержит строку
`-inline constexpr std::uint64_t kInfPier6x6 = 0x007E7E7E7E7E7E00ull;`;
там же бамп `kInfirmaryGenVersion` 4→5 (текущая на базе — 6 после `3b2fcd1`).
В живом дереве `grep kInfPier6x6 src/` — 0 вхождений. Вердикт: сделано до волны.

### GH2-0110 — сид-управляемые прорванные изоляторы — DONE (был частичный)
БЫЛО: каждый бокс протекал по своему хешу `((h & 3u) == 0u)` → ~16 прорванных
боксов на этаж, материал стекла не менялся, луж нет, лор «1–2 прорванных + чистый
бокс выживших» не читался.
СТАЛО (`infirmary_gen.cpp`):
- `inf_breach_boxes(number, seed)` — соль `0x12E1`: 1–2 бокса из 64
  (нумерация `ai*32 + ti*8 + side*4 + byIdx`), выбор по `hash3`;
- `inf_stamp_quarantine_atriums(..., number, seed)`: прорванный бокс получает
  переднее стекло материалом `rubble_glass` (`kInfGlassBrokenX`) и осколки на полу
  бокса (ti==0, `put_bits` по поверхности z=2);
- `inf_stamp_breach_spills(world, number, seed)` — лужи словом ядра `put_atom`:
  первый прорванный бокс — `blood`, второй — `toxic_gas` (интерьер бокса, низ
  яруса: z=3 на земле, иначе `kInfTierWalkZ[ti]`).
ВЕРИФИКАЦИЯ DoD «3 seed дают разные прорванные боксы»: прибор `/tmp/inf_probe`
(заголовок `core/rng.h`, число этажа 12): seed=1 → 2 бокса {10, 8}; seed=2 → 1 бокс
{59}; seed=3 → 2 бокса {49, 26}. 4 лифтовых столба боксами не задеваются
(`inf_in_any_lift_shaft` не перекрывается боксами: боксы вне kFastShaftR-зон).

### GH2-0111 — галереи 2-го яруса и лестницы — ALREADY_DONE (на базе)
Каркас был в `4c84963`/`3b2fcd1`: стеклянные ограждения ярусов `ti>0` (в т.ч. 2-й
ярус, walkZ=11) в `inf_stamp_quarantine_atriums` (put_bits `kInfRail*`: стекло +
пipe_metal сверху), диагональные мосты атриумов в `inf_stamp_diagonals_and_acoustics`
(2 моста на атриум, z=11/19), лестничные башни `kInfStairs` — 6 штук по 12 маршей
(z=3..31); башни (34,78) и (94,78) стоят в полосе между приёмными холлами
(y=77..83) и операционным крылом (y>=88). Сcepов не менял.

### GH2-0112 — 4-цветные линии от лифтов — DONE (было 2-цветно)
БЫЛО: `quadA`/`quadB` — ротация 2 схем, маяки только cyan/red.
СТАЛО (`infirmary_module.cpp`, `inf_place_receptions_and_hubs`): `hubSig[4] =
{lCyan, lUv, lDrl, lEmerg}` — ровно 4 цвета тикета; каждый лифт получил свою
подпись на обоих прожекторах + линию из 2 прожекторов по своему коридору
(`hx, hy±9/±18` в полосе приёмных коридоров) + угловой маяк к регистратуре/
операционному крылу (`hx±8, hy±8` — углы атриумов и операционного крыла).
`lSodium` (не из тикета) снят из схемы. Бюджет `kInfMaxLights=280` — с запасом
(см. числа внизу).

### GH2-0113 — аптечный склад S2 + вентход над операционной — ALREADY_DONE (на базе)
`inf_stamp_reception_partitions_and_surgical`: перегородка сейфа — `plaster`
(s1Wall, z=3..4), щель-вент — `kInfVentMask` с `tread`, вентканал — `rust`/`tin`
(s2Vent); перегородка кислотно-разъедаема строками `transitions.csv` для
`plaster` (химия ядра, 0 строк кода). Позиция по сиду: `inf_pick_vault`
(соль `0x1251`). Комната заявлена в `infirmary_rooms` (decl сейфа), контейнер
`infirmary_pharma_safe` стоял с базы.

### GH2-0114 — субвоксельная отделка коридоров — DONE
СТАЛО (`infirmary_gen.cpp`, `inf_stamp_corridor_dressing`): палатные коридоры —
кольцо вокруг колодцев атриумов (`inf_in_well_gallery`, ±4 клетки от well):
на лицевой колонне соседних сплошных стен (0 новых писателей мимо `put_bits`;
материя читается `g.cell`/`g.mask` — lawful вход генерации):
- плинтус `dirty_concrete` (субряды 0–1 клетки z=3),
- панели `white_ceramic_tile` до 1.5 м (субряды 2–5: 6 × 0.25 м),
- сколы `plaster` на под hashed-позициях (соль `0x12F1`, 1/8 стен),
- стеклянные стены пропускаются (`g.cell == m.glass`).
Решётки слива `tread` в санблоках/санпропускниках: `kInfDrainGrates` — 3 полосы
(12..15/22, 12..15/86, 90..94/113 — под туалетами и раковинами). Морг на этаже
не построен (зоны морга нет) — решётки даны в существующих мокрых зонах; зона
морга — отдельный тикет шарда (в диапазоне F4 отсутствует).

### GH2-0115 — room_declare >= 16 — DONE (по сути) / длина файла — НЕ ГОНЮТСЯ
`infirmary_rooms`: 39 вызовов decl (4 хаба × 3 + 2 атриума × 9 + 8 фиксированных
+ сейф), владелец — `floor_room_owner`; потолок >= 16 зон перекрыт более чем
вдвое (комнаты без пересечений — проверено гейтом комнат на базе). Столбец DoD
«infirmary_module.cpp >= 800L» — прокси длины: файл 779L после волны; гнать
файл длиной ради числа — «подгонка числа под вид» (AGENTS.md), не делал.

### GH2-0116 — attach_crate >= 14 — DONE (с базой + добор)
26 точек `inf_place_crate` (в циклах ×4 хаба / ×8 ярусов — счёт при генерации
кратно выше 14). Шесть родов контейнеров тикета: `infirmary_triage_tray`,
`infirmary_pharma_safe`, `infirmary_quarantine_bin`, `med_cabinet`, `nii_locker` —
с базы; `medical_crate` (data/containers.csv:6) — добавлен в сейф (9504).
Все ящики озвучены: каждый получает `attach_crate` со своим контейнером и
сид-хешем наполнения.

### GH2-0117 — спиртовая кладовая — DONE (доработка)
Проливы `alcohol` стояли на базе (`infirmary_apply_rules`, 3 пятна). Добил
обмазку (`infirmary_module.cpp`, конец `inf_place_vertical_atriums_and_boxes`):
у каждого пролива — `FuelCanister` + `ReagentSack` (кластер кладовой), у выхода
из атриумов — `WaterBarrel` (стоял с базы: `midX, wellY1+3` на каждом ярусе).
Вспышка — не код, а химия ядра: `alcohol` + огонь в `transitions.csv`
(теорема «разбил — течёт, огонь — вспышка»); спавн далеко от проливов
(хабы 16/80, проливы 35..106/40..104).

### GH2-0118 — контраст света прорванных боксов — DONE
СТАЛО (`infirmary_module.cpp`, `inf_place_vertical_atriums_and_boxes`): модуль
пересчитывает тот же `inf_breach_sel` (соль `0x12E1`, те же 64 бокса) и в каждом
прорванном боксе вешает `emergency_red_plafon` (`FloodLamp`, drop 0.40) под
перекрытием яруса; чистые боксы остаются с холодным `quartz_uv_lamp`/`drl_fluorescent`
(стояли с базы). `overflow == 0` — бюджет ламп не рванут (см. внизу).

### GH2-0119 — контейнер под записку box2 — DONE
2-й карантинный бокс (атриум 0, земля, западная галерея, byIdx=1: интерьер
25..28/35..39, дверь 29/37): контейнер `container_row("infirmary_quarantine_bin")`
(MedicineCabinet-форма, сид 601) + табличка `SignInfirmaryQuarantine` на стене
бокса (29,36, z=4, грань X+, рядом с дверью). Лор записки: строка
`note_infirmary_box2` живёт в `data/items.csv:478` («Журнал приёма #12 Санчасти»),
условие `has_note_infirmary` — `data/conditions.csv:106`; профиль лута ящика —
`crate_infirmary_quarantine_bin` (`data/containers.csv:32`).

### GH2-0120 — биохим-лаборатория и хозблок — ALREADY_DONE (на базе)
Лаборатория/хозблок: `lab_bench` ×2 с `interact_row("lab_bench")` (38/108, 44/108),
`autoclave` ×2 (36/108, 48/108), `workbench` с `interact_row("workbench")` (96/106),
терминалы с `interact_row("terminal")` (34/91 ярус 2, 102/106 ординаторская,
4 хаба); шаг 2 клетки = 4 м — проход > 1.25 м у всех интеракторов (раскладка
`inf_place_surgical_and_secrets` / хабов).

### GH2-0121 — койки палат — ALREADY_DONE (на базе, с запасом)
Палаты: 2 атриума × 4 яруса × 2 стороны × 4 койки = 64 `BedCot` + 10 в палатах
операционного крыла (`kWardBeds`) = 74 >= 14; `MetalChair` 11 точек (в циклах
кратно), `Radiator` 9 точек, `MedicineCabinet` при койках (bi==1||bi==3).
Вылечено раньше (`3b2fcd1`, «палаты Санчасти»); «1 койка на госпиталь» — не
воспроизводится на HEAD.

### GH2-0122 — регистратура и ординаторская — ALREADY_DONE (на базе)
4 хаба + 2 северные регистратуры (38/11, 104/11): `kitchen_table` +
`interact_row("kitchen_table")`, терминал, 2 × `MetalChair`, `Sofa` с
`interact_row("sofa")`, `NoticeBoard`, `SignInfirmaryQuarantine`/`SignQuarantine`
чередуются по хабам. `NoticeBoard` на этаже — 6 точек >= 3.

### GH2-0123 — операционная и автоклавная — DONE (добор знака и сейфа)
С базы: `HospitalGurney` ×3, `Autoclave` ×2, `LabBench` ×2, `WaterBarrel` ×2,
щиток/доска, ящики 505/506/501/502. Добором: `SignBiohazard` на южной стене
операционной (46,88, z=4, грань Y+ в крыло) и `infirmary_pharma_safe`
(SupplyCrate, сид 507) в крыле (52,110) — полный сет тикета.

### GH2-0124 — санузлы и санпропускники — DONE (добор)
3 санблока (2 хаба 0/2 — с базы; ординаторский — с базы). Добором: `Bucket` у
каждого блока (11/22, 11/86, 94/113) и `med_cabinet`-шкаф (`MedicineCabinet`
+ `container_row("med_cabinet")`, сиды 130+hub, 526) в каждом блоке. Полный
набор: toilet_pan + sink + medicine_cabinet + radiator + bucket + (решётки
слива — GH2-0114).

### GH2-0125 — зоны ожидания у лифтов — ALREADY_DONE (на базе)
В каждом из 4 хабов: `Bench` с `interact_row("bench")`, `DrinkingFountain` с
`interact_row("drinking_fountain")`, `NoticeBoard`, `ElectricalShield`,
`SignLiftShaft` (на стене шахты). Коридоры приёмных полос 7 клеток (14 м) —
сужений < 1.25 м нет (заявленные зоны `vReception` шириной 3 клетки).

### GH2-0126 — запертый аптечный склад S2 — DONE (добор)
С базы: сейф `infirmary_pharma_safe` (9501), сортировочный (9502), бокс (9503),
`WoodBox` (9499), `AcidBarrel` у стены (взлом кислотой), свет UV/аварийный.
Добором: `ReagentSack` (vx+2, vy+2), `medical_crate` (9504, vx+8, vy+6),
`LabBench` с `interact_row("lab_bench")` (vx+8, vy+2). Склад читается как
оправдание взлома.

## RFC: ЯДРО — главная ветка не собирается (конфликтные маркеры в сгенерированных файлах)

- Дефект: в `HEAD` (`main`) коммит-мерж `7c58da9` «Merge swarm/programs-all:
  GH2-0856..0879» внёс НЕРАЗРЕШЁННЫЙ конфликт в сгенерированных файлах
  `src/game/program_table.h` и `src/game/program_modules.h` — в файле стоят
  `<<<<<<< HEAD` / `=======` / `>>>>>>> origin/swarm/programs-all`
  (program_table.h:16-21, 26-36). Класс файлов — `core` (генерат:
  «GENERATED by tools/gen_program_table.py»), рой их не правит.
- Воспроизведение: `cmake --build build` → `error: version control conflict
  marker in file` (13 ошибок), `BUILD_EXIT=2` — до правки ни один слот волны
  не может дать зелёный `ctest` в коммите.
- Замер/факт: `data/programs.csv` (источник) корректен — 10 программ / 5 модулей;
  `python3 tools/gen_program_table.py` (дважды) пишет файлы без маркеров и
  совпадает с принимаемой стороной мержа (`kProgramCount = 10`,
  `kProgramModuleCount = 5`, 10 id).
- Что сделал F4: перегенерировал ОБА файла ЛОКАЛЬНО для верификации своей
  сборки и НЕ КОММИТИЛ (класс `core`, договор ядра и роя п.1). Правильный шаг
  за владельцем/ведущим ядра: перегенерировать (или домержить) и залить в
  `main` — до этого `main` красный для всех.

## Проверка сборки

- `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release` (Clang 19, Linux) — CONF_EXIT=0.
- Полная сборка на финальном HEAD (`0a4360d` + чужие фиксы `fe3028a`/`a7826d0`,
  вошедшие в main): `cmake --build build -j 8` — BUILD_EXIT=0, 0 warnings.
- `ctest --test-dir build --output-on-failure --no-tests=error -E "medium_test|verlet_test"`
  (GPU-сюиты не гоняются без GPU): **6/9 PASS** — source_rules, wired, row_law,
  ladder, core_lock, world_test (16310/16310 checks). Три падения — НЕ F4:
  (а) `game_test`: 82112 checks, 21 failure — атрибуция доказана прогоном того
  же game_test на ЧИСТОЙ базе `856e88a` (worktree, + cherry-pick чужих фиксов
  fe3028a/a7826d0, без правок F4): те же 82112/21, наборы FAIL совпали
  ПОБАЙТОВО (antourage pipeMatCells, saveload water/medium, perceive Borshchevik,
  cat.claimed(10) этажа #10) — базовые, Q7 их уже видел; (б) `tables_fresh`:
  7 отставших генератов — вся цепочка mesh/atlas (mesh_catalog.h,
  body_mesh_table.h, prop_table.cpp, mesh_pack_data.cpp, body_look.glsl,
  material_surface.glsl, body_atlas.ktx2) — известная L1-задача из W2Q8,
  0 упоминаний infirmary; (в) `csv_columns`: фактический вывод
  `GIGA_CSV_COLUMNS=PASS covered=30/42` — тест упал из-за УСТАРЕВШЕГО regex
  ожидания в harness (26/38), контент улучшился.
- Локально перегенерированные `program_table.h`/`program_modules.h` (RFC-факт
  корректного разрешения) В КОМИТ НЕ ВОШЛИ — класс `core`.
- Изменение генерации этажа — `kInfirmaryGenVersion` 6 → 7 (`infirmary.h`).
