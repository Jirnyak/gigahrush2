# NEON-18 Floors Surgery Report (19-Floor Audit, P0 Gate Fixes & Steam Upgrade)

- **Слот:** `NEON-18` (хирургия модулей этажей `src/game/floors/**`)
- **Дата:** 2026-12-16
- **Объём правок:** 20 файлов в `src/game/floors/{padic,blame,boiler,vent_tower,cantina,clinic_lab,laundry}/` + этот отчёт. Вне скоупа (`tools/`, `tests/`, `data/`, `src/app/`, `src/core/`, `CMakeLists.txt`) — **0 правок**.

## 1. Результаты структурных гейтов

| Гейт | ДО | ПОСЛЕ | Вывод |
|---|---|---|---|
| `check_source_rules.cmake` | **FAIL** (4 нарушения в `boiler_gen.cpp`, `boiler_module.cpp`) | **PASS** | `GIGA_SOURCE_RULES=PASS files_scanned=559`, `GIGA_COMMENTS lines=1948/2425`, `GIGA_MODULE_WORDS headers=46 declared=660 used=61` |
| `check_ladder.cmake` | PASS | **PASS** | `GIGA_LADDER=PASS files=491 modules=220 wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 board=off writers=237/240` |
| `//`-комментарии в `src/game/floors/**` (19 этажей) | 24 (`boiler`: 20, `blame`: 3, `clinic_lab`: 1) | **0** | `BAD_COMMENTS: []` |
| Сырые mid-stamp `g.clear_cell(...)` в `src/game/floors/**` | 24 (`boiler`: 9, `cantina`: 11, `vent_tower`: 4) + 2 этажа без initial full-grid clear | **0** (ровно 1 initial clear на каждый из 19 этажей) | `MULTI_CLEAR: []` |
| Нелегальные `fill_cell`/`set_cell`/`ensure_page`/`drop_page` | 0 | **0** | Все 19 этажей |
| Ссылки `material_row`/`container_row`/`light_row`/`interact_row` | — | **0 битых** | `BAD_CSV: []` (проверено против `data/{materials,containers,lights,interactables}.csv`) |
| Хардкод номера этажа `10` в `src/game/floors/cantina/*` | — | **0** | Подтверждено; падение `tests/suite_floor_modules.inl:296` вызвано назначением этажа `10` в `data/floors.csv:19` (вне скоупа, ведёт `NEON-21`) |

## 2. Сводка правок ДО → ПОСЛЕ по 7 этажам

### 2.1. `padic` (P0 фикс падения `antourage` — `tests/suite_antourage.inl:161-166, 576-581`)
- **Файлы:** `src/game/floors/padic/padic.h`, `src/game/floors/padic/padic_gen.cpp` (`kPadicGenVersion: 8 → 9`).
- **Причина падения:** `padic_gen.cpp:751-752` штамповал `mats().pipe_metal` в подвальные коридоры `wz=7` (а `suite_antourage.inl` требует `pipeMatCells == 0` для `Padic`, так как `pipe_metal` зарезервирован под запечённый антураж), причём на строке 752 отсутствовал guard `fast_hub_near(c, t) < 0 && !is_lattice_shaft_cell(c, t)`.
- **Фикс:** заменён `mats().pipe_metal` на `mats().rust`, добавлен симметричный guard для `(c, t)`, удалено неиспользуемое поле `pipe_metal` из `PadicMats` (0 ворнингов `-Wunused`).

### 2.2. `boiler` (P0 фикс `source_rules`, 9× `clear_cell`, перекрытия комнат, пропы и свет)
- **Файлы:** `src/game/floors/boiler/boiler.h`, `boiler_gen.cpp`, `boiler_module.cpp` (`kBoilerGenVersion: 8 → 9`).
- **Фиксы в `boiler_gen.cpp`:**
  - Вычищены все 13 `//`-комментариев (4 нарушения `source_rules`).
  - Добавлен единый начальный full-grid `g.clear_cell` в `generate_boiler_floor`; устранены все 9 mid-stamp `g.clear_cell` через void-предикаты до `put_cell` (`bo_in_turbine_pit`, `in_firebox`, `stamp_hermetic_dispatch`, `stamp_secrets`).
  - Починен баг ориентации дверей/окон в `stamp_hermetic_dispatch` (`doorDy = -dSign * 3`): на северных хабах (`cy = 80, dSign = +1`) дверь и окна теперь смотрят на лифт (`y = 88`), совпадая с `boiler_doorways`.
  - Починены перекрытия и невалидные координаты в `boiler_rooms`: `machBox` вынесен из тела главного котла (`34..39 × 34..39`), `satThird` вынесен из затопленной ямы турбины (`119..125 × 106..118`), разведены перекрытия `pumpHall`/`airlock`, `fuelStore`/восточная галерея, `locksmith`/`turbBox`, `sanBlock`/`s1Box`; `s1Box` привязан к `bo_layout_of(seed, number)`.
- **Фиксы в `boiler_module.cpp`:**
  - Вычищены все 7 `//`-комментариев.
  - Исправлены координаты диспетчерской (`KitchenTable`, `MetalChair` ×2, `Radiator` ×2, `NoticeBoard`, `SignBoilerSteam`, `WaterValve` больше не попадают в стену `dx=-4` и воздух), перенесён ящик рапорта смены из шахты лифта `(cx-1, cy-1)` на пол вестибюля `(cx-3, cy-3)`, перенесены пропы верхних сателлитных галерей с воздуха `z=30` на настил `z=26` (`m==8`), перенесён санблок с наружной стены S1 на `69..73 × 11..14`, перенесены таблички `SignDanger6000v`/`SignLiftShaft` и добавлен верхний контражурный свет сводов (`welding_floodlight` + `sodium_depot_lamp` на `z=22`) на реальные колонны вестибюлей лифтов.

### 2.3. `vent_tower` (исправление замурованных машзалов/шахты, `clear_cell`, гермодиспетчерские, мебель)
- **Файлы:** `src/game/floors/vent_tower/vent_tower.h`, `vent_tower_gen.cpp`, `vent_tower_module.cpp` (`kVent_towerGenVersion: 1 → 2`).
- **Фиксы в `vent_tower_gen.cpp`:**
  - Добавлен единый начальный full-grid `g.clear_cell`, устранены все 4 mid-stamp `g.clear_cell`.
  - Пробиты 4 монументальные арки (`z=3..7`, ширина ±2) в глухой стене вентшахты `m == kShaftR + 1` + снято вторжение стены шахты (`x=79`/`y=79`) в вестибюль лифта `(80, 80)`.
  - Опущены висевшие в воздухе (`kBaseZ + 1, wz = 7`) направляющие полосы лифтов на пол (`kBaseZ, wz = 7`).
  - Исправлен баг наглухо замурованных машзалов в `stamp_mach_rooms` (`door` ранее всегда был `false` при `border == true`) и добавлен потолок `z = 6`.
  - Добавлена отсутствовавшая функция `stamp_hermetic_dispatch` с `vt_dispatch_sign(cy)` (`cy <= 48 ? -1 : +1`), чтобы все 4 гермодиспетчерские имели реальные стены/окна/потолки и не перекрывались с западным машзалом (`(16, 64)`) и шахтой (`(80, 80)`).
  - Смещён вариант `s1Idx == 1` со стены шахты (`y = 75..81`) на `y = 96..102`.
- **Фиксы в `vent_tower_module.cpp`:**
  - Синхронизированы `vent_tower_rooms` и `vent_tower_place` на `vt_dispatch_sign(cy)`.
  - Меблированы все 4 гермодиспетчерские и оба машзала: `KitchenTable`, `MetalChair` (0 → 3 точек спавна), `Radiator` (0 → 3), `NoticeBoard` (0 → 3), `Bench`, `ElectricalShield`, `WaterValve`, `military_locker` / `guard_locker` / `switchboard_box`.
  - Перевешены 16 светильников шахты с пустого воздуха на реальные внутренние стены шахты (`kShaftCz ± 15`) и 4 светильника машзалов на потолок `z = 6` (`drl_fluorescent` + `sodium_depot_lamp`).

### 2.4. `cantina` (11× `clear_cell`, лестницы в погреб, потолочный свет, лифтовые шахты, обеденный зал)
- **Файлы:** `src/game/floors/cantina/cantina.h`, `cantina_gen.cpp`, `cantina_module.cpp` (`kCantinaGenVersion: 1 → 2`).
- **Фиксы в `cantina_gen.cpp`:**
  - Добавлен единый начальный full-grid `g.clear_cell`, устранены все 11 mid-stamp `g.clear_cell`.
  - Починены лестницы в погреб (`ca_stamp_cellar_stairs` ранее затирал собственные ступени через `g.clear_cell` по макроклетке `h >> 3`): добавлен предикат `ca_in_cellar_stair_well`, убраны висящие рёбра `slab_tan` над погребом и проёмами лестниц.
  - В кухне стеклянное окно раздачи (`z = 5, y = 34..42`) больше не скрыто внутри сплошной плиточной стены.
  - В `ca_stamp_lift_vestibules` добавлены реальные шахты лифтов (`dx, dy ∈ [-1..1], z = 3..13`), в `cantina_rooms` поднят пол погреба `vCellar` с `z = 0` на проходимый `z = 1`.
- **Фиксы в `cantina_module.cpp`:**
  - Исправлены высоты потолочных светильников, ранее уходивших в воздух/бетон: зал `12 → 13`, кухня `7 → 8`, холодильники `6 → 7`, офис `6 → 14`, лифты (на стену шахты `z = 5`), погреб (настенные `z = 2`, ящики опущены на реальный пол `z = 0`).
  - `NoticeBoard` перевешен с пола на стены зала; обеденный зал расширен с 4 до 9 столов (`KitchenTable` + 36 позиций `MetalChair`), добавлено оснащение верхних галерей (`z = 9`, свет с `z = 14`, скамьи, ящики).

### 2.5. `clinic_lab` (комментарий, жидкости через `put_atom`, геометрия рамп, перекрытия комнат, свет)
- **Файлы:** `src/game/floors/clinic_lab/clinic_lab.h`, `clinic_lab_gen.cpp`, `clinic_lab_module.cpp` (`kClinic_labGenVersion: 1 → 2`).
- **Фиксы в `clinic_lab_gen.cpp`:**
  - Удалён комментарий `}  // namespace` (`:147`).
  - Заливка крови и кислоты в коллектор (`z = 1`) перенесена из `put_bits` (который молча игнорирует `MatPhase::Liquid` в `matter_stamp.h:19`) в `clinic_lab_apply_rules` через законный `put_atom`.
  - Починена функция `lab_stamp_ramp`: развёрнуты слайсы под `dx < 0`, `dy > 0`, `dy < 0`, убран заливающий ступени `kLabAllBits`, убран дублированный тернарник `(i < 2) ? (c.cx - 2) : (c.cx - 2)`.
  - Убраны перекрытия комнат в `clinic_lab_rooms` (`vVivarium` vs камера #3 `{92, 88}`, `vSanlock` vs фойе `{16, 16}`).
- **Фиксы в `clinic_lab_module.cpp`:**
  - Исправлены высоты потолочного света под реальную геометрию: фойе `10/7 → 8`, камеры `7 → 9`, лаборатории/операционная/саншлюз/пост/S2 `7/6 → 8`, галереи `11 → 12`, архив `11 → 16`, S1 `12 → 13`, шлюзовые лотки `15 → 16`, люки коллектора `1 → 2`. Добавлены настенные `NoticeBoard` и `WaterValve` в лабораториях.

### 2.6. `laundry` (оси/высоты дверей, тонкие перила, коллизия саншлюза с залом, душевые)
- **Файлы:** `src/game/floors/laundry/laundry.h`, `laundry_gen.cpp`, `laundry_module.cpp` (`kLaundryGenVersion: 1 → 2`).
- **Фиксы в `laundry_gen.cpp`:**
  - В `laundry_doorways` добавлена маска `kLdLeafY`, разведены `axis = 0u` / `1u` под E/W и N/S стены, а двери паровых камер подняты с `kLdGroundZ (3)` на реальный `kLdLoftZ (21)`.
  - В `ld_stamp_decks` и `ld_stamp_loft` сплошные 1-метровые блоки перил (`kLdAllBits`) заменены на тонкие 1-воксельные перила по внешнему краю (`kLdEdgeX0/X7/Y0/Y7`).
  - Разведена коллизия служебного саншлюза `rooms[0]` (`{20..27, 20..27}`) с залом #0 (`{24..39, 24..39}`): саншлюз перенесён в `{12..19, 24..31}` (`vSan` `13..18 × 25..30`, дверь `(19, 27)`).
- **Фиксы в `laundry_module.cpp`:**
  - Исправлена вторая душевая (`wi == 1`): пропы и настенные щиты перенесены с дверной стены `y = 109` на глухую наружную `y = 118` (`propY = 117`, `backFace = 3u`), светильники перенесены со стен внутрь душевых (`y = 13 / 114`).
  - Синхронизированы координаты саншлюза (`13..17 × 24..30`), `SupplyCrate` (`hydro_sanitary_lock`) переставлен со стены (`ld_place_wall_crate`) на пол (`ld_place_crate`).

### 2.7. `blame` (комментарии, мебель гермозон, `military_locker`, контражурный свет пропасти)
- **Файлы:** `src/game/floors/blame/blame.h`, `blame_gen.cpp`, `blame_module.cpp` (`kBlameGenVersion: 10 → 11`).
- **Фиксы:**
  - В `blame_gen.cpp` удалены 3 `//`-комментария (`1442, 1443, 1501`), контракт `blame_rooms` (ровно 256 гермозон `kRoomTagHermetic`, `kVerbShelter = 10`, `owner = 0`) сохранён бит-в-бит.
  - В `blame_module.cpp` добавлены нижние контражурные прожекторы `welding_floodlight` под 4 мегаконтрфорсами в провалы, `military_locker` на блокпостах и в лифтовых вестибюлях, а также `MetalChair`, `Radiator`, `NoticeBoard` в вестибюлях и гермоубежищах (0 новых `reg.view`, 0 новых `network_add_*`).

## 3. Точный список изменённых / созданных файлов

1. `src/game/floors/padic/padic.h`
2. `src/game/floors/padic/padic_gen.cpp`
3. `src/game/floors/blame/blame.h`
4. `src/game/floors/blame/blame_gen.cpp`
5. `src/game/floors/blame/blame_module.cpp`
6. `src/game/floors/boiler/boiler.h`
7. `src/game/floors/boiler/boiler_gen.cpp`
8. `src/game/floors/boiler/boiler_module.cpp`
9. `src/game/floors/vent_tower/vent_tower.h`
10. `src/game/floors/vent_tower/vent_tower_gen.cpp`
11. `src/game/floors/vent_tower/vent_tower_module.cpp`
12. `src/game/floors/cantina/cantina.h`
13. `src/game/floors/cantina/cantina_gen.cpp`
14. `src/game/floors/cantina/cantina_module.cpp`
15. `src/game/floors/clinic_lab/clinic_lab.h`
16. `src/game/floors/clinic_lab/clinic_lab_gen.cpp`
17. `src/game/floors/clinic_lab/clinic_lab_module.cpp`
18. `src/game/floors/laundry/laundry.h`
19. `src/game/floors/laundry/laundry_gen.cpp`
20. `src/game/floors/laundry/laundry_module.cpp`
21. `Docs/design_audits/NEON18_FLOORS_SURGERY_REPORT.md` (создан)
