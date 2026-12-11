# СООБЩЕНИЕ ОТ КОДОКУ (звук: ассеты, привязка выстрелов и разбор зон/ядра)

Привет! Подготовил и сжал звуковой пакет на свежую ветку `main` (`712752d1`), при этом код ядра (`encumbrance`, `main.cpp`, `weapons_ranged.csv`, `gen_sound_table.py`) и таблицу `sounds.csv` не трогал, чтобы не конфликтовать с текущими правками линий Б/В и не ронять `ctest` до поднятия `TAKE_MAX = 12` и швов.

Весь код прототипа из `src/audio/` вынесен в патч [src_audio.patch](src_audio.patch) (в нём только `src/audio/`, без `main.cpp` и `encumbrance`).

---

## 1. Что лежит в `data/sounds/` (88 файлов, ~15.7 МБ вместо 103+ МБ)

1. **Шаги (`data/sounds/steps/*.wav`, 48 файлов, 2.16 МБ):**
   - `concrete_01..12.wav` (`step`)
   - `asphalt_01..12.wav` (`step_asphalt`)
   - `parquet_01..12.wav` (`step_parquet`)
   - `wood_01..12.wav` (`step_wood`)
   *(Ждут `TAKE_MAX = 12` в `tools/gen_sound_table.py` и колонки звука поверхности в `data/materials.csv`.)*

2. **Фоны / саундскейпы (`data/sounds/soundscapes/*.ogg`, 20 файлов, 10.84 МБ):**
   - Пережаты из WAV (`44.1 кГц` стерео) через `FFmpeg / libvorbis -q:a 6` (`~192 kbps VBR`):
     - `foley_corridor_01..04.ogg`
     - `foley_emptiness_01..04.ogg`
     - `foley_room_01..04.ogg`
     - `foley_street_01..04.ogg`
     - `void_foley_01..04.ogg`

3. **Выстрелы (`data/sounds/shots/*.wav`, 18 уникальных файлов, ~2.65 МБ):**
   - Конвертированы в **`48 кГц моно, 24-bit PCM WAV`** и переименованы под правило `tools/gen_sound_table.py` (`[a-z0-9_]+.wav`).
   - Два точных дубля из исходного архива удалены (`7.62x39_shot4.wav == 7.62x39_shot.wav`, `9x18_shot4.wav == 9x18_shot1.wav`).
   - **Желаемая привязка к `data/weapons_ranged.csv` (для шага ЗВ3б / подключения в `sounds.csv`):**
     - `ak47` (и `eralashnikov_auto`, калибр `7.62x39`) → `shots/762x39_01.wav .. shots/762x39_07.wav` (7 дублей)
     - `makarov` (калибр `9x18`) → `shots/9x18_01.wav .. shots/9x18_04.wav` (4 дубля)
     - `nosin_rifle` (калибр `7.62x54R`) → `shots/762x54r_01.wav .. shots/762x54r_03.wav` (3 дубля)
     - `conscripts_doublebarrel` (двуствольное ружьё) → `shots/shell_double_01.wav .. shots/shell_double_02.wav` (2 дубля)
     - `toz_shotgun` / `chizh3_shotgun` / `shotgun` (обычный дробовик) → `shots/shell_one_01.wav .. shots/shell_one_02.wav` (2 дубля)

---

## 2. Что выяснили по коду ядра (по факту)

1. **Зоны (`FloorRooms` в `src/game/room.h`) и привязка фонов к зонам:**
   - 3D-боксы `RoomBox` / `FloorRooms::roomAt` (`128³`) и граф порталов `SoundField` (включая `dynamicPortals` при разрушении стен) в ядре действительно есть; наш код в `src_audio.patch` уже читает `room_at(*rooms, ...)` для комнат и обходит `SoundField` для плавного смешивания через двери и проломы стен.
   - **Два фактических пробела на стороне ядра/модулей, из-за которых фон сейчас нельзя взять «только из зоны»:**
     1. В структуре `RoomFeature` (`src/game/room.h`) сейчас нет поля/слота для имени строки фона (свободны `reserved_` / `reserved2_`), поэтому модули этажей не могут передать фон в `room_declare`.
     2. По канону `S12` (*«Коридор — не комната... всё, что не покрыто ни одним боксом»*) генераторы `padic_rooms`, `blame_rooms` и `khrushi_rooms` объявляют только жилые комнаты / гермобункеры. Прихожие и подъезды Хрущей, улица, коридоры, решётки и 256-метровые шахты 4-го этажа в `FloorRooms` равны `kNoRoom` (`0`). Для `kNoRoom` всё равно нужен либо дефолтный фон модуля этажа (+ разделение внутри `kNoRoom` на закрытый коридор / открытое небо / провал), либо отдельные звуковые 3D-боксы.

2. **Привязка выстрелов к оружию (`data/weapons_ranged.csv`):**
   - В `weapons_ranged.csv` нет колонки `sound` (`check_csv_columns.cmake` проверяет точный состав колонок), `RangedDef` (`src/game/ranged_table.h`) зафиксирован ровно в `20` байт, а `src/game/combat.cpp:1711` сейчас всегда публикует `SoundRow::Shot`.
   - Кроме того, в `tools/gen_sound_table.py` на `main` пока `TAKE_MAX = 4`, поэтому строки с `7` дублями (`762x39`) и `12` дублями (`steps/*`) туда ещё не пролезут.

3. **Разбор щелчков, реверба и решёток (детали в `src_audio.patch`):**
   - **Щелчки раз в ~3 с:** это `GeigerSynth` (`synth_geiger.cpp`) с фоновым `lambda0 = 0.35f` и `geigerGain = 0.75f` на поле `kDangerField` (где сейчас только паника НПС, без радиации). В патче мы временно обнулили гейн, а при переносе на `main` `GeigerSynth` и `AmbientDroneSynth` стоит **удалить целиком**, как и согласовала линия Б.
   - **Реверб и решётки 4-го этажа (`padic_gen.cpp`):** на решётках `kGrateBars` (полосы 1/8 по X) одиночный вертикальный луч `+up`/`-up` пролетал насквозь через все этажи; а широкие 45° лучи уличной проверки ловили окна подъездов 6-го этажа (`khrushi`) и занижали хвост. Разделение 45° лучей (эмбиенс) и 30° конуса + смещённой проверки решёток (`+0.25 м`) решило проблему, а подъём возбуждения FDN в `RoomReverb` сделал хвост шагов читаемым поверх фонов.
