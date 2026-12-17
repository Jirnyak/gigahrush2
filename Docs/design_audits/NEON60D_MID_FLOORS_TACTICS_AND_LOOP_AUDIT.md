# Аудит средних и промышленных этажей (Волна 5): тактика, вертикальность и игровой цикл

Зона правок: модули четырёх этажей (`collector`, `archive`, `hydroponics`, `bazaar`). Задачи: убрать смертельные тупики, открыть системные приёмы с огнём, водой и кислотой, разделить яркие безопасные островки и тёмные обходные тропы, вычистить пересечения комнат и наложения пропов.

## 1. Сводка изменений по этажам (`ДО -> ПОСЛЕ`)

| Этаж | `GenVersion` | Что мешало игроку (`ДО`) | Что изменилось в игре (`ПОСЛЕ`) |
|---|---|---|---|
| `#3 Коллектор` (`collector`) | `9 -> 10` | В каналах стояли лишь 2 пары пандусов на ось (`{20, 84}`), между ними тянулись 30-метровые водные участки. Сплошной поддон `z=11` под подвесными баками намертво перехватывал кислоту и топливо после выстрела по стеклу. На берегах не хватало бочек с горючим и подсказки лома у S1. | Добавлены 4 новые пары пандусов выхода из воды (`{6, 26, 70, 90}` по X и Y, всего 6 пар на ось). Внутренний квадрат `3x3` поддона нетреснувших баков заменен на простреливаемое `glass`, при этом поддон `crackedVat` остался сплошным (0 утечек на 0-м тике). На берегах и шпорах расставлены `FuelBarrel`, у ниш S1 добавлен `Crowbar`. |
| `#8 Архив ЭВМ` (`archive`) | `9 -> 10` | Кабинет начальника смены (`57..62, 30..34`) стоял без стен и наползал на главный проход `x=58..59`. У `ar_place_stand` и `ar_place_light` отсутствовал битовый реестр занятых клеток `occupied`. На длинных линиях обстрела не хватало укрытий от стрелков `PARAGRAPH` и зажигательных бочек у бумажных стеллажей. | Построен закрытый секретный кабинет начальника смены (`x=60..63, y=30..35, z=3..6`, проход `x=58..59` чист) со взламываемой западной стеной `plaster + wallpaper` и щелью `glass` на `x=60, y=31..32`; снаружи положен `Crowbar`, внутри стоит `archive_vault`. Добавлен битовый реестр `occupied`, 4 низких укрытия в пролётах и расширен набор `kShelfIgniters` (`6 -> 12` точек `FuelBarrel`/`FuelCanister`/`NapalmCanister`). |
| `#9 Гидропоника` (`hydroponics`) | `8 -> 9` | Единственный верхний водяной бак в куполе висел в 14 метрах от споровой камеры, а его стенки имели толщину 2 субвокселя (`kHpGlassX/Y`). По краям куполов не было обходных верхних мостков. У `hp_place_stand` и `hp_place_light` отсутствовал реестр `occupied`. | В каждом из 3 куполов подвешен второй хрупкий водяной бак (`3x3`, стенки 1 субвоксель `kHpPaneX/Y`) прямо над споровой камерой (`midX-8..-6, midY+6..8, z=12..14`), крыша споровой камеры облегчена до 1 субвокселя `glass`: один выстрел заливает споры водой сверху. Добавлен круговой обходной мосток на `z=11` вдоль периметра купола, реестр `occupied`, бочки/ящики наверху и `Crowbar` у фальшстены S1. |
| `#14 Шанхай / Базар` (`bazaar`) | `10 -> 11` | Зона `decl(68, 30, 3, 24, 34, 5)` перекрывалась с клеткой S2 `kBazCageS2` (`87..93, 49..55`). Функция `baz_place_stand` звала только `place_prop_standing` без опоры на пол и без `occupied`, из-за чего пропы и ящики на открытых рядах не ставились. Проулки за ларьками заливало 12 лампами `kAlleyLights`, размывая контраст. | Перекрытие комнат закрыто сужением зоны до `decl(68, 30, 3, 18, 34, 5)`. В `baz_place_stand` и `baz_place_light` добавлены `occupied` и fallback на пол (`sff.columns >= 16u`, `baz_prop_half_h`). Свет `kAlleyLights` сокращён с `12` до `6` точек на перекрёстках, а тёмные тыловые проулки за ларьками и колодцами наполнены ящиками контрабанды (`bazaar_contraband_crate`, `contraband_stash`, `bazaar_lockbox`) плюс `Crowbar` у S1. |

## 2. Проверка компиляции, геометрии и инвариантов

1. **MSVC `/Zs /std:c++latest /O2 /W4 /WX /permissive- /GR- /arch:AVX2`** (через `vcvars64.bat`, все 8 правленных `.cpp`): `8/8 PASS` (`0 errors`, `0 warnings`).
2. **Статический аудит и симуляция `RoomBox` по 10 сидам (`verify_wave5.py`)**:
   - `0` комментариев `//` и `/*` во всех 12 файлах.
   - `0` запрещённых вызовов (`ensure_page`, `set_cell`, `fill_cell`, `reg.view`, `auxPwr`).
   - `0` битых имён в `container_row`, `light_row`, `interact_row`, `material_row`.
   - `0` пересечений `RoomBox` на всех 4 этажах по 10 сидам (`seed = 1..10`).
   - Вызовы расстановки контейнеров в модулях: `collector` (`14 attach_crate`), `archive` (`32 ar_place_crate`), `hydroponics` (`27 hp_place_crate`), `bazaar` (`43 baz_place_crate`).
3. **Границы ядра (`check_core_lock.cmake`, `GIGA_CORE_BOUNDARY_AUTHOR=marko1olo`)**: `GIGA_CORE_LOCK=PASS`.

## 3. Точный список изменённых файлов

- `src/game/floors/collector/collector.h`
- `src/game/floors/collector/collector_gen.cpp`
- `src/game/floors/collector/collector_module.cpp`
- `src/game/floors/archive/archive.h`
- `src/game/floors/archive/archive_gen.cpp`
- `src/game/floors/archive/archive_module.cpp`
- `src/game/floors/hydroponics/hydroponics.h`
- `src/game/floors/hydroponics/hydroponics_gen.cpp`
- `src/game/floors/hydroponics/hydroponics_module.cpp`
- `src/game/floors/bazaar/bazaar.h`
- `src/game/floors/bazaar/bazaar_gen.cpp`
- `src/game/floors/bazaar/bazaar_module.cpp`
- `Docs/design_audits/NEON60D_MID_FLOORS_TACTICS_AND_LOOP_AUDIT.md`
