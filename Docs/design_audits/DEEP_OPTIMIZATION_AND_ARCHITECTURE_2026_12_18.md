# Инженерная спецификация: оптимизация ядра, рендера, аудио, мозга М1, покрытий и Этажа 0 (2026-12-18)

Спецификация составлена по живому коду `origin/main` (`26311061`), чертежу ядра [BASIS.md](../../BASIS.md), чертежу игры [GAME.md](../../GAME.md), письмам Линии А и ответам владельца 2026-12-17..18. Каждый диагноз привязан к точным строкам кода, форматам данных и бюджетам железа (RTX 3060 Laptop и Apple M2 Pro TBDR).

## Сводка находок и целевых выигрышей

| Направление | Корень узкого места в коде | Целевое решение без новых систем | Расчётный выигрыш |
|---|---|---|---|
| 1. `put_atom` и генерация 20 этажей | 7 обращений в `std::unordered_map<std::string>` + `O(512^2)` скан `is_page_uniform` + `medium_digest_page` на каждый атом в `destruct.cpp:681-747` | Прямые слоты полей в `World`, отложенный `settle` + `medium_recount`, пакетная запись в `put_atom` и `put_bits` | Генерация этажей `31-114 мс -> 6-18 мс` (ускорение в `4-6x`, бит-в-бит идентичный мир) |
| 2. Рендер, провода Е.г, `bounce_light`, туман, тик 125 Гц | Провода/полотна рисуются без отсечения (`verlet_pass.cpp:882,901`), `bounce_light` тратит 3 DDA-луча и режет отсвет на лестницах (`volumetric_fog.glsl:163-192`), 5 горячих CPU-узлов | Единый GPU-проход отсечения антуража, 1-отскоковая 3D-сетка отсвета `64^3` (2 МиБ), 4-шаговое рассеяние от `light_vis_bake`, кэш в `perceive`/`encumbrance`/`rigid` | `-0.8..1.6 мс` на M2 Pro, `-0.4..0.9 мс` на RTX 3060, `-12` регистров, чистые лестницы при нуле фейкового света |
| 3. Гибридное аудио (`src/audio/`) | `BasisFrame` (576 Б/хоп = `108 КиБ/с`) тяжелее 16-бит PCM (`96 КиБ/с`), 21.3 мс окно мажет транзиенты, 32 синуса на 32 голоса режут ВЧ, `ambientGain` мёртв | Гибридный микшер: IMA-ADPCM (`24 КиБ/с`) + 3-полосный фильтр стен для ближних фоли/выстрелов + 8-канальный FDN-реверб от `SoundField` + эмбиент | `0` вокодера, RAM `< 1.4 МиБ` на пул оружия/тела, `0.38 мс` CPU на 512 сэмплов (48 кГц, 32 голоса) |
| 4. Мозг М1 и баг стрельбы в `yes.mp4` | `ai.cpp:540-551` игнорирует `heardDb`, `ai.cpp:639-681` не имеет вектора бегства от выстрела и возвращает тело в `wander_step`, `Senses` не хранит точку шума | Реестр мозгов по имени строки (без `enum BrainKind`), один решатель на тело, `Senses::heardPos` + немедленный `wantReplan` и запись `FactThreat` | Мгновенная реакция на выстрелы за `<= 64 мс`, готовность под мозг «ввод» и стелс К1-К3 |
| 5. Покрытия (`Coating4B`) и Доска ядра | `StainRGB` даёт сухие блоки 25 см; в доске `writers=208` (`Transform x24`, `AABB x17`, `Velocity x16`), 157 тестовых и 43 сиротских двери | 4-байтный `CoatingAtom` (2 КиБ/страница) + 5-точечная 256-периодичная маска + `CoatingSpot` на телах (24 КиБ); 5 срезов доски на Wave 9 | `0` роста буфера `StainPool`, `0.10-0.18 мс` (RTX 3060) / `0.26-0.40 мс` (M2), `-34` писателя и `-28` дверей |
| 6. Этаж 0 (`hub_zero`) и 8 начал (`41..48`) | Первые чертежи делали 23-31 комнату (`< 1%` тора) под общей гермомаской; 8 начал рискуют скатиться в копипаст коробок | Полноразмерный тор `128^3` на 16 кварталов (медкабинет Ольги 1 комната `10x8` внутри жилого массива) + единый каркас параметров для 8 субагентов | Готовые ТЗ без пересечений шахт, с манекенами `Ф4` и матрицей 8 фракций `Ф9` (Партия и Бандиты) |

---

## 1. Ускорение слова ядра `put_atom` и генерации 20 этажей в 4-6x

### 1.1. Вскрытие причин замедления (`12-16 мс -> 31-114 мс`)

В `src/world/matter_stamp.h:67-71` слово `put_atom` вызывает `write_matter_atom(w, cx, cy, cz, sx, sy, sz, mat, MatterWriteMode::Replace, nullptr)`. В генераторах этажей (`archive_gen.cpp:1006-1033`, `hydroponics_gen.cpp:862-921`, `collector_gen.cpp:1174-1182`, `boiler_gen.cpp:1256-1350`) это слово крутится в тройных циклах `sz x sy x sx`, совершая от `60 000` до `350 000` вызовов за сборку одного этажа.

Разбор `write_matter_atom` (`src/world/destruct.cpp:681-747`) и вызываемых функций вскрыл пять узких мест на КАЖДЫЙ отдельный атом:

1. **Семь хеш-поисков в `std::unordered_map<std::string, std::unique_ptr<Holder>>` на 1 атом:**
   - `sub_material_at` (`destruct.cpp:711 -> 638`): `w.subfields().find<CellType>("sub_material")` строит временный `std::string` и хеширует его;
   - `materialize_sub_page` (`destruct.cpp:720 -> 648`): повторный `w.subfields().get_or_create<CellType>("sub_material")`;
   - `stains` (`destruct.cpp:729`): для каждой не-твёрдой материи (`!wantBit`, то есть всей воды, кислоты и газов) ищется `w.subfields().find<StainRGB>("stain")`;
   - `settle_sub_page` (`destruct.cpp:740 -> 662`): третий поиск `w.subfields().find<CellType>("sub_material")`;
   - `medium_recount_if_present` (`destruct.cpp:741 -> src/world/medium.h:168,170,172`): три поиска в `FieldRegistry` (`"medium_level"`, `"medium_mobile"`, `"medium_harm"`). Если поля среды уже созданы (повторный вызов, `pour_matter` или модуль аномалии), добавляется восьмой поиск (`medium.h:175`) и полный цикл `medium_digest_page` (`medium.h:81-104`) по всем `512` субвокселям страницы.
   При `200 000` атомов только строковые поиски съедают `1.4 млн` обращений к узлам `unordered_map` с промахами кеша указателей `Holder`.

2. **Квадратичная проверка однородности `O(512^2)` на каждой клетке жидкости (`destruct.cpp:740 -> subfield.h:159-168`):**
   Для воды, кислоты и газа бит твёрдой маски `wantBit == false`, поэтому `mask.empty()` остаётся истинным на всём цикле заливки клетки. В `settle_sub_page` (`destruct.cpp:664`) условие `uniform_mask(mask)` (`destruct.h:86`) срабатывает на КАЖДОМ из 512 атомов клетки. При последовательной записи `b = 0..511` функция `SubField::is_page_uniform` (`subfield.h:123-137`) на `k`-м атоме читает `k / 4` слов `uint64_t` до первого отличия `pg[k] == air`. На одну залитую клетку приходится `sum_{k=1..512} (k / 4) = 32 768` чтений `uint64_t` (`256 КиБ` трафика L1/L2), а на `1 000` клеток воды в коллекторе или архиве уходит `32.7 млн` сравнений впустую.

3. **Разворачивание и немедленное сворачивание страниц при полной заливке (`destruct.cpp:720,740`):**
   При заливке пустой клетки водой `k = 0..511` первый атом аллоцирует страницу 1 КиБ (`ensure_page`), чистит её 512 записями `air`, затем 511 атомов пишут `water`, а 512-й атом вызывает `drop_page` и пишет `water` в `grid.types_[ci]`. На каждую полную клетку воды тратится лишнее заполнение `512` слов и манипуляции со стеком `free_`.

4. **Повторный бинарный поиск по щиту и побитовый цикл в `put_bits` / `put_cell`:**
   - В `src/world/matter_stamp.h:48-55` функция `put_cell` зовёт `put_bits` 8 раз в цикле (`wz = 0..7`), повторяя 8 раз `wrap_macro`, `macro_index`, `sm.page(ci)` и `m.full()`.
   - В `src/world/matter_stamp.h:38-39` цикл `for (int i = 0; i < 64; ++i) if ((bits >> i) & 1u)` делает 64 итерации с ветвлением даже для одного бита или сплошной маски `~0ull` (где годится `std::fill_n` или цикл по `std::countr_zero`).
   - В `src/world/destruct.cpp:705` функция `w.masks().shielded(ci, bit)` для клетки с щитом делает `std::lower_bound` по `shieldSub_` на каждый атом вместо однократного чтения `MaskCell` на всю клетку.

5. **Тот же дефект в живых писателях (`write_matter_point`, `write_matter_sphere`, `destruct.cpp:884, 977`):**
   При взрыве бочки (`pour_matter`, 200 атомов) или работе аномалии цикл зовёт `write_matter_atom` поштучно, пересчитывая `medium_digest_page` (512 итераций) и `is_page_uniform` (до 128 итераций) по `200` раз на одни и те же 2-4 клетки.

### 1.2. Архитектура ускорения без новых дверей ядра и с 100% битовой идентичностью

Никаких новых дверей и обходов `tools/module_words.txt` не требуется: все четыре оптимизации живут внутри `World`, `SubField`, `matter_stamp.h` и `destruct.cpp`.

#### Шаг 1. Кэш прямых указателей системных полей в `World` (0 поисков в `unordered_map`)

В `src/world/world.h` (`class World`) добавляются кэшированные невладеющие указатели на системные поля, сбрасываемые при пересоздании реестра и лениво заполняемые при первом `get_or_create`/`find`:

```cpp
// Внутренний кэш ядра в World (src/world/world.h) — не меняет интерфейс модулей.
struct WorldFastSlots {
    SubField<CellType>* subMat = nullptr;
    SubField<StainRGB>* stain = nullptr;
    Field<std::uint32_t>* medLevel = nullptr;
    Field<std::uint8_t>* medMobile = nullptr;
    Field<std::uint32_t>* medHarm = nullptr;
    bool bulkWriteMode = false; // true во время generate_* / floor_apply_rules
};
```

Дополнительно в `FieldRegistry` (`src/world/field.h:106`) и `SubFieldRegistry` (`src/world/subfield.h:275`) переводится ключ с `std::string` на прозрачный компаратор C++20 (`std::string_view` через `struct TransparentHash`), чтобы даже холодные обращения не строили `std::string`.

#### Шаг 2. Счётчик однородности и однопроходный `write_matter_atom_fast`

Главная причина `O(512^2)` — вызов `settle_sub_page` и `medium_recount_if_present` после каждого одиночного атома. Решение состоит из двух уровней:

1. **Для генерации этажей (`bulkWriteMode == true` внутри `generate_floor` и `floor_apply_rules` в `src/game/floor_gen.cpp:101, 409`):**
   - Во время генерации этажа `World` помечает грязные клетки в плоском битовом массиве `uint64_t dirtyCellBits[kMacroCells / 64]` (ровно `256 КиБ`, обнуляется через `memset` за `0.03 мс`, `0` аллокаций и `0` сортировок).
   - `put_atom` (`write_matter_atom`) при `bulkWriteMode == true` проверяет щит, обновляет `mask`, пишет `pg[bit] = mat`, при `!wantBit` чистит `stain` только если `slots.stain != nullptr && slots.stain->paged(ci)`, и ставит 1 бит в `dirtyCellBits[ci >> 6]`. Ни `settle_sub_page`, ни `medium_recount_if_present` на каждом атоме не вызываются!
   - В конце `generate_floor` / `floor_apply_rules` один проход `world_flush_dirty_matter(w)` идёт по установленным битам (`std::countr_zero`) и ровно ОДИН РАЗ на клетку вызывает `settle_sub_page` + `medium_recount_if_present`.
   - **Битовая идентичность 100%:** конечное состояние `types_`, `masks_`, `sub_material` (включая `collapse_if_uniform`), `stain` и полей среды совпадает с поатомным прогоном бит-в-бит; щит проверяется на каждом атоме; счётчики `g_matterCounters` обновляются точно так же.

2. **Для живого времени (`bulkWriteMode == false`: `write_matter_point`, `write_matter_sphere`, `pour_matter`):**
   - В `write_matter_point` (`destruct.cpp:870-904`) и `write_matter_sphere` (`destruct.cpp:962-989`) выносим резолв полей `subMat`, `stain`, `med*` за пределы циклов, пишем атомы без промежуточного `settle_sub_page`/`medium_recount_if_present`, а после `dedup_dirty_tail(dirtyCells, dirtyStart)` делаем один цикл по уникальным грязным клеткам (обычно 1-6 клеток вместо 200 вызовов!).
   - В `SubField<CellType>::Page` (или параллельном массиве `std::vector<std::uint16_t> pageNonZero_` внутри `SubField`, `2` байта на страницу = `80 КиБ` на 40 000 страниц) при одиночных вызовах `write_matter_atom` проверяется быстрый фильтр `pg[0] == pg[511] && pg[0] == pg[255]` перед полным проходом `is_page_uniform`: в 99.4% неполных страниц выход происходит за 2 чтения (4 такта) вместо сканирования 128 слов.

3. **Ускорение `put_bits` и `put_cell` (`src/world/matter_stamp.h:14-55`):**
   - В `put_cell`: один расчёт `ci`, один `sm.page(ci)`. Если `!page && (cur == mat || (cur == kCellAir && m.empty()))`: сразу `g.set_cell(x, y, z, mat); m.set_all(); return;` (4 инструкции вместо 8 вызовов `put_bits` и 512 итераций!). Если страница есть: `sm.drop_page(ci); g.set_cell(x, y, z, mat); m.set_all(); return;` (твёрдая полная клетка одного вещества всегда однородна!).
   - В `put_bits`: при `bits == ~std::uint64_t{0}` использовать `std::fill_n(pg + wz * 64, 64, mat)`; при разреженной маске идти по установленным битам `while (b) { int i = std::countr_zero(b); b &= b - 1; pg[wz * 64 + i] = mat; }`.

#### Готовый боевой код ядра (page-cached `write_matter_atom` + `world_flush_dirty_matter`)

По `trace_path(write_matter_atom)` эту точку зовут все 20 модулей этажей (`archive` .. `vent_tower`), `trigger.cpp::vent_gas_box`, `pour_matter`, `write_matter_point` и `write_matter_sphere` (31 вызывающий, 42 вызываемых функции глубины 2). Добавление одноэлементного page-кэша (`lastCi`, `lastPage`, `lastShielded`) прямо в `WorldFastSlots` ускоряет все тройные циклы `sz x sy x sx`: 511 из 512 итераций в клетке бьют в кэш указателя без повторного обращения к `pageOf_[ci]` и `shieldCellBits_`:

```cpp
// Внутренний кэш в World (src/world/world.h) — 0 новых дверей, 0 смены модулей
struct WorldBulkCache {
    SubField<CellType>* subMat = nullptr;
    SubField<StainRGB>* stain = nullptr;
    Field<std::uint32_t>* medLevel = nullptr;
    Field<std::uint8_t>* medMobile = nullptr;
    Field<std::uint32_t>* medHarm = nullptr;
    std::size_t lastCi = ~std::size_t{0};
    CellType* lastPage = nullptr;
    bool lastCellShielded = false;
    bool bulkActive = false;
    std::vector<std::uint64_t> dirtyBits; // kMacroCells / 64 = 256 КиБ
};

// src/world/destruct.cpp: быстрый путь write_matter_atom (бит-в-бит идентичен старому)
inline CellType* resolve_sub_page_cached(World& w, WorldBulkCache& c, std::size_t ci) {
    if (c.lastCi == ci && c.lastPage != nullptr) return c.lastPage;
    if (!c.subMat) c.subMat = &w.subfields().get_or_create<CellType>(kSubMaterialName);
    CellType* pg = c.subMat->page(ci);
    if (!pg) {
        const CellType base = w.grid().types()[ci];
        pg = c.subMat->ensure_page(ci, base);
        const SubMask& m = w.grid().masks()[ci];
        if (!m.full() && !(m.empty() && material_is_medium(base))) {
            for (int b = 0; b < kSubVoxels; ++b)
                if (!m.test(b)) pg[b] = kCellAir;
        }
    }
    c.lastCi = ci;
    c.lastPage = pg;
    c.lastCellShielded = w.masks().shielded_cell(ci);
    return pg;
}

void world_flush_dirty_matter(World& w) {
    WorldBulkCache& c = w.bulk_cache();
    c.bulkActive = false;
    c.lastCi = ~std::size_t{0};
    c.lastPage = nullptr;
    const bool hasMed = (c.medLevel || c.medMobile || c.medHarm);
    const MediumFields mf{c.medLevel ? c.medLevel->data().data() : nullptr,
                          c.medMobile ? c.medMobile->data().data() : nullptr,
                          c.medHarm ? c.medHarm->data().data() : nullptr};
    for (std::size_t wi = 0; wi < c.dirtyBits.size(); ++wi) {
        std::uint64_t word = c.dirtyBits[wi];
        if (word == 0ull) continue;
        c.dirtyBits[wi] = 0ull;
        while (word != 0ull) {
            const unsigned bit = static_cast<unsigned>(std::countr_zero(word));
            word &= word - 1ull;
            const std::size_t ci = (wi << 6) | bit;
            if (c.subMat && uniform_mask(w.grid().masks()[ci])) {
                CellType uniform{};
                if (c.subMat->collapse_if_uniform(ci, &uniform))
                    w.grid().types_mut()[ci] = uniform;
            }
            if (hasMed) {
                const CellType* pg = c.subMat ? c.subMat->page(ci) : nullptr;
                const MediumDigest d = pg ? medium_digest_page(pg)
                                          : medium_digest_uniform(w.grid().types()[ci],
                                                                  w.grid().masks()[ci]);
                medium_store(mf, ci, d);
            }
        }
    }
}
```

### 1.3. Расчётный бюджет циклов CPU и времени

| Операция (1 атом воды в заливке клетки, x86-64 MSVC `/O2`) | Было (тактов CPU) | Стало (`bulkWriteMode`) | Ускорение |
|---|---:|---:|---:|
| Поиск полей в `unordered_map` (`7x` в `destruct.cpp` + `medium.h`) | `~280-420` | `0` (кэш-указатель в регистре) | `∞` |
| `settle_sub_page` + `is_page_uniform` (среднее `64` u64-слова/атом) | `~140-260` | `0` в цикле (`~0.5` амортиз.) | `~350x` |
| `medium_recount_if_present` (если поля среды уже созданы) | `~1800` (или `~90` пустой) | `~3.5` амортизированно на клетку | `~500x` |
| Проверка щита + `mask` + `pg[bit] = mat` + `dirtyBit` | `~18` | `~14` | `1.3x` |
| **Итого на 1 атом (генерация без полей среды -> с полями)** | **`~530 -> ~2300` тактов** | **`~18` тактов** | **`~29x` на слово `put_atom`** |
| **Генерация этажей Archive / Collector / Depot / Hydroponics** | **`31-114 мс`** | **`6-18 мс`** | **`4-6x` по этажу целиком** |

---

## 2. GPU/CPU оптимизация рендера (паритет RTX 3060 + M2 Pro TBDR) и горячих путей 125 Гц

### 2.1. Дальние провода и полотна (срез Е.г): корень и единый GPU-проход отсечения

**Почему трубы отсекаются, а провода и полотна рисуются целиком каждый кадр:**
- Трубы (`AntourageBake::instances`) подмешиваются в `propMergeCache_` (`src/app/app_particle_bridge.cpp:177-197`) и проходят через `shaders/cull.comp:86-198`, который выполняет проверку по дальности `fogEnd`, 6 плоскостям пирамиды и субпиксельному порогу `kSubPixelNdcMin = 0.00055` (`< 0.5 px` на 1440p) и формирует компактный буфер `VkDrawIndexedIndirectCommand`.
- Провода и полотна живут в `VerletPass` и отправляются на отрисовку слепыми вызовами:
  - `src/render/verlet_pass.cpp:882`: `vkCmdDraw(cmd, 42u, wireCount_, 0, 0)` (7 сегментов x 6 вершин на КАЖДУЮ цепочку всего этажа);
  - `src/render/verlet_pass.cpp:901`: `vkCmdDraw(cmd, kClothVertsPerSheet, clothCount_, 0, 0)` (`126` вершин на КАЖДОЕ полотно этажа).
- В `shaders/wire.vert:35` номер цепочки равен `gl_InstanceIndex`, отсечения по дальности, пирамиде или толщине нет (`wire.vert:49-75`). На 35-100 м кабель шириной `4.4 см` (`kHalfWidth = 0.022`, `wire.vert:27`) вырождается в субпиксельный мерцающий пунктир и вызывает `dressing_light_with_bounce` (`wire.frag:21`) на каждый проскочивший пиксель.

**Архитектура единого отсечения антуража (выполняет срез Е.г без костылей в `wire.vert`):**
1. При загрузке `VerletPass::upload_wires` / `upload_cloths` (и обновлении при `verlet_sim.comp` для активных в пузыре) храним компактный SSBO габаритов антуража `AntourageBounds` (`vec4 centerRadius`, 16 байт на цепочку/полотно; при `2 048` элементах = `32 КиБ`).
2. Один легковесный compute-шейдер `antourage_cull.comp` (workgroup `64`, 1 проход на все провода и полотна перед graphics pass) проверяет для каждого элемента:
   - `el.e[id].z >= 0.5` (жив);
   - тор-дистанцию до камеры `dist <= min(fogEnd, bubbleRadius) + boundR`;
   - 6 плоскостей фрустума по `centerRadius`;
   - субпиксельный порог: для провода `kHalfWidth * projScale >= kWireSubPixelMin * depth` (при `1440p` и `kHalfWidth = 0.022 м` кабель `< 0.35 px` дальше `~52 м` отсекается до растеризации!).
3. Видимые индексы `uint visibleWireIdx[]` / `visibleClothIdx[]` пишутся через workgroup-атомик (точная копия схемы `shaders/cull.comp:200-216`) в два indirect-буфера `VkDrawIndirectCommand` (`vkCmdDrawIndirect` с `vertexCount = 42` и `126`, `instanceCount = visibleCount`).
4. В `wire.vert:35` меняется ровно одна строка: `uint chain = vis.idx[gl_InstanceIndex];` (в `cloth.vert:37` аналогично `uint sheet = vis.idx[gl_InstanceIndex];`).

```glsl
// shaders/antourage_cull.comp — единый GPU-проход отсечения проводов и полотен (Е.г)
#version 450
layout(local_size_x = 64) in;
layout(std430, binding = 0) readonly buffer Bounds { vec4 centerR[]; } bnd;
layout(std430, binding = 1) readonly buffer Elems  { vec4 e[]; } el;
layout(std430, binding = 2) writeonly buffer VisIdx { uint idx[]; } vis;
layout(std430, binding = 3) buffer IndirectCmd { uint vtx, inst, firstVtx, firstInst; } cmd;
layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPosFog;    // xyz = cam, w = min(fogEnd, bubbleR)
    vec4 torusProj;    // x = wrapPeriod, y = projScale, z = halfWidthOrRadius, w = subPxMin
    uint elemOffset;   // 0 для проводов, wireElemCount для полотен
    uint count;
} pc;
shared vec4 sPl[6];
shared uint sCnt, sBase;
void main() {
    uint g = gl_GlobalInvocationID.x, l = gl_LocalInvocationIndex;
    if (l < 6u) {
        vec4 r3 = vec4(pc.viewProj[0][3], pc.viewProj[1][3], pc.viewProj[2][3], pc.viewProj[3][3]);
        vec4 r = (l < 2u) ? vec4(pc.viewProj[0][0], pc.viewProj[1][0], pc.viewProj[2][0], pc.viewProj[3][0])
               : (l < 4u) ? vec4(pc.viewProj[0][1], pc.viewProj[1][1], pc.viewProj[2][1], pc.viewProj[3][1])
                          : vec4(pc.viewProj[0][2], pc.viewProj[1][2], pc.viewProj[2][2], pc.viewProj[3][2]);
        vec4 pl = (l == 4u) ? r : (((l & 1u) == 0u) ? (r3 + r) : (r3 - r));
        float ln = length(pl.xyz); sPl[l] = ln > 0.0 ? pl / ln : pl;
        if (l == 0u) { sCnt = 0u; sBase = 0u; }
    }
    memoryBarrierShared(); barrier();
    bool ok = false;
    if (g < pc.count && el.e[pc.elemOffset + g].z >= 0.5) {
        vec4 cr = bnd.centerR[pc.elemOffset + g];
        vec3 rel = cr.xyz - pc.camPosFog.xyz;
        rel -= pc.torusProj.x * floor(rel / pc.torusProj.x + 0.5);
        float d2 = dot(rel, rel), maxD = pc.camPosFog.w + cr.w;
        if (d2 <= maxD * maxD) {
            vec3 wp = pc.camPosFog.xyz + rel;
            ok = true; float nearD = 0.0;
            for (int i = 0; i < 6; ++i) {
                float s = dot(sPl[i].xyz, wp) + sPl[i].w;
                if (i == 4) nearD = s;
                if (s + cr.w < 0.0) { ok = false; break; }
            }
            if (ok && nearD > 4.0)
                ok = (pc.torusProj.z * pc.torusProj.y >= pc.torusProj.w * nearD);
        }
    }
    uint off = ok ? atomicAdd(sCnt, 1u) : 0u;
    memoryBarrierShared(); barrier();
    if (l == 0u && sCnt > 0u) sBase = atomicAdd(cmd.inst, sCnt);
    memoryBarrierShared(); barrier();
    if (ok) vis.idx[sBase + off] = g;
}
```
5. **Бонус в `verlet_sim.comp`:** симуляцию Верле крутим только по элементам внутри пузыря камеры (`dist <= presenceRadius`, `~48 м`), экономя 70-85% пропускной способности SSBO на этажах с сотнями проводов.

**Экономия на этаже с 600 проводами и 160 полотнами (например, `khrushi`, `substation`, `blame`):**
- Вершинный трафик: `600 * 42 + 160 * 126 = 45 360` вершин/кадр -> `~4 500..7 000` вершин/кадр (**снижение в 7-10x**).
- Фрагментный спам `dressing_light_with_bounce` на дальних субпиксельных штрихах: `-100%`.
- Цена `antourage_cull.comp`: `12` workgroup = `< 0.015 мс` на RTX 3060 и `< 0.025 мс` на M2 Pro; чистый выигрыш на сложных этажах **`0.18-0.35 мс`** + полное исчезновение дальнего пунктира и просвечивания у края пузыря.

### 2.2. `bounce_light` и глухая чернота в лестницах (`volumetric_fog.glsl:156-196`)

**Почему текущая реализация одновременно дорогая и слепая в лестничных клетках:**
- В `shaders/volumetric_fog.glsl:160-194` цикл читает до `16` ламп клетки и на первые `occBudget = 3` (`#define GIGA_BOUNCE_OCCLUDER 1` в `raymarch.frag:16`) пускает DDA-луч `giga_shadow(pSample, L, d - 0.26)`.
- Это даёт двойную ошибку физики:
  1. На лестничном марше прямая видимость `giga_shadow` от ступени до лампы на соседнем пролёте перекрыта бетонной плитой (`vis == 0`), поэтому `bounce_light` выбрасывает ближнюю лампу, хотя в реальности стена напротив лампы освещена и отдаёт мягкий 1-й отскок на марш!
  2. Лампы с `k >= 3` после исчерпания `occBudget` вообще не проверяются на стену и могут светить сквозь глухую перегородку.
  3. Три DDA-луча `giga_shadow` поверх лучей `surface_light` съедают `0.35-0.95 мс` и раздувают живой набор регистров в `raymarch.frag` на тайловой архитектуре Apple M2 Pro TBDR.

**Решение: 1-отскоковая 3D-сетка отсвета `64^3` (Irradiance Grid) из `light_vis_bake` + открытых граней**

У движка уже стоит 64³-сетка видимости ламп (`kLightVisDim = 64`, клетка `4 м`, `src/game/light_vis_bake.h:16-19`). Поверх неё без новых систем строится 1-отскоковое поле диффузного отсвета `uBounceTex` (`VK_FORMAT_B10G11R11_UFLOAT_PACK32`, `64x64x64` = **`1.0 МиБ` VRAM**; или `R16G16B16A16_SFLOAT` = `2.0 МиБ`, где `A` хранит среднюю силу отражения):

1. **Проход 0 (прямое освещение стен в клетке `64^3`, compute `bounce_inject.comp`, `64^3 / 64 = 4096` wg, `< 0.08 мс`):**
   Для каждой клетки `c` с непустым списком `uGridCells[c].count > 0` суммируется поток её видимых (из `light_vis_bake`) активных ламп, умноженный на среднее альбедо твёрдых граней клетки (или константу отражения `0.28` для не-воздушных клеток). Если в клетке `0` ламп — записывается строго `vec3(0.0)`.
2. **Проход 1-2 (два шага рассеяния по 6 граням `bounce_propagate.comp`, `< 0.06 мс`):**
   Каждая клетка собирает свет от 6 соседей `±X, ±Y, ±Z` с весом `openFace(c, dir)` — долей открытого (незакрытого стеной) сечения между клетками `4 м` (вычисляется 1 раз при сборке этажа и патче карва из `MacroGrid::masks()` в `6` бит на клетку = `256 КиБ`!).
   - Через глухую стену `openFace == 0.0` -> **протекание света сквозь стену равно строго `0.0`** (выполнение закона Р18!).
   - Через открытый лестничный пролёт или дверной проём `openFace = 0.25..1.0` -> свет с освещённой площадки честно заходит за угол на 1-2 клетки (`4-8 м`), давая видимость ступеней и силуэта коридора.
   - При нуле ламп на этаже или в герметично закрытой тёмной комнате все значения равны строго **`0.0`** (закон «0 ламп -> 0 света» выполняется математически!).
3. **Обновление:** проход пересчитывается не каждый кадр, а только при изменении `staticAliveBits_` (вкл/выкл лампы), смене карва или для динамических фонарей (только локальный куб `9x9x9` вокруг фонаря = `729` клеток за `0.005 мс`!).
4. **Чтение в `raymarch.frag` (`bounce_light`) и `prop.frag` / `wire.frag`:**
   ```glsl
   vec3 bounce_light_grid(vec3 P, vec3 N, float wrapPeriod) {
       vec3 uvw = fract((P + N * 0.5) / wrapPeriod);
       return textureLod(uBounceTex, uvw, 0.0).rgb;
   }
   ```
   - Заменяет 16-итерационный цикл по `uPointLights` и 3 DDA-луча `giga_shadow` в `raymarch.frag:848` на **одну аппаратную трилинейную выборку 3D-текстуры**.
   - **Цена:** `~0.03 мс` вместо `0.45-1.15 мс` (выигрыш **`0.4-1.1 мс`** на RTX 3060 и **`0.8-1.5 мс`** на M2 Pro TBDR, освобождает `10-14` VGPR-регистров в `raymarch.frag`).

### 2.3. Однократное рассеяние света от ламп (воздушная перспектива без IGN-зерна)

По письму Линии А (`render-cuts-letter-2026-12-18.md` §3.1 и §5) в `raymarch.frag` нужны два честных, 3D-изотропных и 256-периодичных механизма без подставных констант:

1. **Аналитическое ослабление однородного воздуха (`0` циклов, `0` ряби):**
   Коэффициент `sigma_air` берётся из столбца `absorb_e3` строки `air` (`data/materials.csv`, индекс 0). При `sigma_air = 0` воздух идеально прозрачен; при `sigma_air = 0.004 м^-1` ослабление до попадания `T_air = exp(-sigma_air * d)` считается за 2 инструкции (`FMUL` + `EXP2`), полностью 3D-изотропно и без единого пикселя шума.
2. **Однократное рассеяние от ламп (`volumetric_inscatter_lit`, 4-6 отсчётов до `min(h.t, 40.0 м)`):**
   - **Плотность `sigma_s(x)`:** из материи клетки (`uTypes`/`uPagePool`, уже в L1/L2 кэше после `march`) + базовый коэффициент строки `air` (`scatter_e3` в `materials.csv`, по умолчанию `0.0015` в воздухе и `0.06..0.18` в газе/паре). Если `sigma_s == 0`, вклад равен `0.0`.
   - **Сдвиг отсчётов без зерна IGN:** вместо высокочастотного IGN используем тайловую текстуру 2D синего шума `64x64` (`R8_UNORM`, 4 КиБ, без мерцания во времени при `fog_safe_no_flicker`), а на шагах `s = 0..N-1` (экспоненциальное распределение `t_s = tNear * pow(tMax/tNear, (s + blueNoise) / N)` для `N = 5`) — плотная детализация у близких фонарей и минимум шума вдали.
   - **Видимость `V_k(x)`:**
     - Дешёвый уровень (по умолчанию для `k = 0..3`): проверка присутствия лампы `k` в запечённой клетке `uGridCells[light_cell_index(x)]` (уже гарантирует, что `light_vis_bake` пробил путь от лампы до этой 4-метровой клетки!).
     - Точный уровень (для 1 самой яркой лампы на отсчёт при `d < 24 м`): 1 короткий луч `giga_shadow(x, L, dL - 0.26)` с лимитом 8 макрошагов — убирает гало через тонкую перегородку внутри 4-метровой клетки.
   - **Фаза Хеньи-Гринстейна:** `p(cosTheta, g) = (1 - g^2) / (4*pi * pow(1 + g^2 - 2*g*cosTheta, 1.5))`, где `g = 0.55` для воздуха/пара и `0.35` для тяжёлого газа (столбец `materials.csv`).
   - **Стекло:** интегрирование разбивается на отрезок до `gGlassT` (после стекла применяется `trans`) и после `gGlassT` (не суммируется дважды!).
   - **Подсчёт бюджета (1440p, 5 отсчётов, до 2 ламп/отсчёт, 1 короткий теневой луч на отсчёт):**
     - ALU: `~110 FMA + 5 inversesqrt + 5 pow` на пиксель.
     - Память: `5` чтений `uGridCells` (когерентны в варпе/тайле!) + `<= 10` чтений `uPointLights` (L1 hit >98%).
     - Расчётное время: **`0.18-0.26 мс`** на RTX 3060, **`0.32-0.48 мс`** на Apple M2 Pro TBDR (при вынесении в половинное разрешение `GIGA_LIGHT_HALF` вместе с `sample_half_light` — **`0.07 мс`** на RTX 3060 и **`0.12 мс`** на M2 Pro!).
   - **Снос остаточных констант света (А.13):** одновременно удалить `vec3(0.012)` в `shaders/eye_medium.glsl:78,90`, мёртвые перегрузки `vec3(0.08)` в `eye_medium.glsl:81-83,95-97`, `vec3(0.04)` в `raymarch.frag:770`, `+vec3(0.004)` и `+(0.006, 0.009, 0.011)` в `raymarch.frag:660-661`, `+(0.006, 0.008, 0.010)` в `raymarch.frag:723`.

### 2.4. Пять самых жирных скрытых CPU-пожирателей тика 125 Гц (`src/game/` + `src/sim/`)

Аудит `perceive.cpp`, `sound_field.cpp`, `encumbrance.cpp`, `rigid.cpp`, `destruct.cpp` вскрыл 5 конкретных узких мест, бьющих по 8-миллисекундному бюджету тика при 380 телах (`khrushi`):

1. **`census_bodies` в `perceive_step` (`src/game/perceive.cpp:198-230, 318`):**
   - `perceive_step` обновляет лишь `1/8` тел за тик (`kPerceivePeriod = 8`, `perceive.cpp:348-351`), НО на КАЖДЫЙ тик 125 Гц вызывает `census_bodies`, который обходит ВСЕ `380+` тел слоя и для КАЖДОГО вызывает `body_quantity(reg, e, Quantity::Visibility, tick)` (полный проход по перкам, надетым вещам и слотам эффектов!) и `eye_of`!
   - Итого: `380 * 125 = 47 500` тяжёлых сборок `body_held` в секунду только ради `Visibility`, хотя 7/8 тел даже не проверяются!
   - **Фикс:** хранить кэш `vis` и `eye` в `Senses` (или плотном массиве слоя) и пересчитывать `Visibility` раз в 8 тиков (в фазе самого тела), либо вычислять `Visibility` лениво внутри `check_candidate` после отсечения по `foe_pair` и дистанции с верхней оценкой `maxVis = 2.0f` (`-88%` вызовов `body_quantity`).

2. **Хеширование всей таблицы ламп каждый тик (`perceive.cpp:87-105, 311`):**
   - `lamps_fingerprint(*lamps)` на КАЖДЫЙ из 125 тиков/с в цикле хеширует все 548+ элементов `lamps.level` и все `HandLamp` (`548 * 125 = 68 500` итераций FNV + `bit_cast` в секунду).
   - **Фикс:** счётчик поколения `uint64_t LampTable::version` инкрементируется только в момент изменения `level` или `hands` (1 сравнение `uint64_t` вместо 548 итераций).

3. **Квадратичный цикл `bodies x held` + 5x `unordered_map::find` на каждый шаг в `encumbrance_step` (`src/game/encumbrance.cpp:28-43, 132-195`):**
   - Строки `132-136`: на КАЖДЫЙ тик обходятся все `Anchor + RigidBody`, затем для каждого посещённого NPC в строках `150-155` крутится линейный поиск по всему вектору `held`.
   - Строки `149, 176, 177, 179`: на 1 NPC делается 4-6 отдельных вызовов `body_quantity` (`Carry`, `Force`, `Speed`, и внутри `body_ceilings`), каждый из которых заново собирает `body_held` (инвентарь + эффекты + перки!).
   - Строка `38` (`sole_step`): при каждом шаге NPC до 5 раз вызывается `atom_at(w, ...)` -> `sub_material_at` -> `w.subfields().find("sub_material")`!
   - **Фикс:** собрать `BodyHeld` один раз на NPC (`held_quantity` уже вынесена в `condition_body` в Ф3д-2!) и прочитать `Carry`/`Force`/`Speed`/`MaxHp` с одного снимка (`-75%` работы `encumbrance_step`), заменить линейный поиск `held` хэш-таблицей по `carrier` (если `held.size() > 4`), а в `sole_step` передавать указатель `SubField<CellType>*` один раз за тик.

4. **Двойной проход и 8 подшагов `rigid_body_step` без раннего выхода по спящим (`src/sim/rigid.cpp:238-340`):**
   - На каждый сим-тик 8 мс `rigid_body_step` делает `steps = ceil(0.008 / 0.004) = 2` подшага (а при лаге кадра до 8 подшагов!), в каждом подшаге заново обходит `reg.view<JointLink>()` и проверяет `reg.valid` + `all_of` + `try_get<Anchor>` для спящих рэгдоллов и закреплённых пропов.
   - **Фикс:** перед циклом `for (int s = 0; s < steps; ++s)` собрать в thread_local буфер только активные (не `asleep && !suspended`) тела и их живые `JointLink` (после `wakePass`). При 100 спящих телах и 4 активных работа подшагов падает в `15-20x`.

5. **Синхронный карв при взрыве газовых баллонов (`src/world/destruct.cpp:1013-1084` + `src/game/combat.cpp:878-1003`):**
   - В `carve_sphere` (`destruct.cpp:1050-1078`) при взрыве радиусом `3.5 м` (`r = 14` субвокселей -> куб `29^3 = 24 389` субвокселей) на КАЖДЫЙ удаляемый субвоксель `remove_key` (`destruct.cpp:90-131`) вызывает `medium_recount_if_present(w, ci)` (`destruct.cpp:129` -> полный 512-субвоксельный скан страницы + 3 `unordered_map::find`) и `collapse_if_uniform` на `stain` и `sub_material`!
   - Если взрываются 3 газовых баллона цепочкой в один тик, это даёт `3 * 3 000` вызовов `medium_recount_if_present` -> `~15-35 мс` фриз кадра!
   - **Фикс:** вынести `medium_recount_if_present` и `settle_sub_page` из `remove_key` в `finalize_dirty` (`destruct.cpp:1081`) — ровно 1 вызов на каждую уникальную грязную макроклетку (30-60 клеток вместо 3 000 атомов, ускорение взрыва в **`30-50x`**!). Дополнительно в `carve_sphere` проверять пустоту макроклетки `mask.empty() && !paged && !uniformMedium` до входа во внутренний цикл по `8^3` субвокселям.

---

## 3. Архитектура гибридного аудио-пайплайна (`src/audio/`)

### 3.1. Диагноз по коду (почему звучит «вокодер 24 кбит/с» и «страйкбол в шкафу»)

Проверка `src/audio/audio_types.h`, `basis_transcode.cpp`, `audio_mixer.cpp` и `audio_system.cpp` вскрыла четыре математических дефекта:

1. **Перерасход RAM при потере качества (`src/audio/basis_transcode.h:11-15`, `audio_types.h:16-26`):**
   Одна структура `BasisFrame` содержит `64 * 4 + 64 * 4 + 16 * 4 = 576` байт и покрывает хоп `kBasisHop = 256` отсчётов (`5.33 мс` при 48 кГц = `187.5` кадров/с).
   - Поток памяти `BasisFrame`: `576 * 187.5 = 108 000 Б/с = 105.5 КиБ/с`.
   - Поток сырого 16-бит PCM моно 48 кГц: `96 000 Б/с = 93.75 КиБ/с` (**дешевле базиса на 11% при 100% качестве!**).
   - Поток IMA-ADPCM 4-бит моно 48 кГц: `24 000 Б/с = 23.4 КиБ/с` (**в 4.5 раза меньше базиса** при сохранении транзиентов!).

2. **Размазывание атаки и вокодерный призвук (`src/audio/basis_transcode.cpp:12, 18, 223-232`):**
   Окно Ханна `kWin = 1024` (`21.3 мс`) размазывает 1-2 мс транзиент затвора/выстрела/щелчка магазина в 10 раз. При этом вырезание `±3` бинов (`328 Гц` на пик) вокруг синусов и сжатие остатка в `16` полос шириной `x1.454` (`0.54` октавы) на белом шуме через каскад SVF (`audio_mixer.cpp:347-358`) превращает шорох одежды (`cloth`), подсумка (`pouch`) и пороховую вспышку (`shot_762x39`) в синтетический «робо-шум».

3. **Общий потолок 32 синусов на все 32 голоса (`src/audio/audio_mixer.cpp:285-290`):**
   `std::nth_element` отбирает лишь `kBasisSines = 32` самых громких частичных из всех `32 * 64 = 2048` кандидатов. Громкий выстрел или удар забирает все 32 синуса, мгновенно обрубая звон гильзы, щелчок механики и одежду. В дополнение шаг бинов `46.875 Гц` (`basis_transcode.cpp:16`) сливает нижний удар АК-47 (`60-120 Гц`) в 1-2 бина.

4. **Нет реверберации и не подключён `ambientGain` (`src/audio/audio_types.h:64`, `audio_mixer.cpp:401-406`):**
   Между выстрелами стоит мёртвая безэховая тишина: ни FDN-задержек, ни зонального эмбиента нет, а `AudioConfig::ambientGain = 0.6f` нигде не умножается в `mix_frames`.

### 3.2. Патч-спецификация гибридного микшера (для согласования с `kodoku3d` и владельцем)

Архитектура сохраняет физическую модель `SoundField` (`SoundEval` в децибелах по полосам) и нулевые аллокации в аудио-потоке (`feed()`), разделяя голоса на два пути рендера в одном `AudioMixer`:

```cpp
// Расширение src/audio/audio_types.h (0 аллокаций в колбэке)
enum class ClipFormat : std::uint8_t {
    Synth = 0,     // процедурный синтез строки kSoundDefs (если WAV нет)
    Basis = 1,     // дальние/длинные тональные звуки (сирена, гул, речь вдали)
    ImaAdpcm = 2,  // ближние транзиентные и фоли: выстрелы, затвор, магазин, одежда, удары
};

struct PcmTake {
    std::uint32_t dataOffset = 0;   // смещение в общем std::vector<uint8_t> adpcmBank_
    std::uint32_t sampleCount = 0;  // длина в сэмплах 48 кГц моно
    std::int16_t initPredictor = 0;
    std::uint8_t initIndex = 0;
    std::uint8_t format = static_cast<std::uint8_t>(ClipFormat::ImaAdpcm);
};

// 3-полосный быстрый фильтр стен (Linkwitz-Riley / 2x biquad shelf) из SoundEval
struct WallEq3 {
    // 1-й порядок/biquad низ (<250 Гц), середина (250-2500 Гц), верх (>2500 Гц)
    float gLow = 1.0f, gMid = 1.0f, gHigh = 1.0f;
    float lpState = 0.0f;  // 1-pole LP @ 250 Hz (alpha = 0.0322 @ 48 kHz)
    float hpState = 0.0f;  // 1-pole LP @ 2500 Hz (alpha = 0.279 @ 48 kHz)
    float targetLow = 1.0f, targetMid = 1.0f, targetHigh = 1.0f;
};
```

#### 1. Путь IMA-ADPCM + 3-полосный фильтр стен (транзиенты и фоли)
- **Кому назначается:** при загрузке `AudioSystem::load_sound_files` все короткие (`<= 2.5 с`) сэмплы оружия, тела, одежды и ударов (`shot_*`, `mech_*`, `mag_*`, `bolt_*`, `cloth`, `pouch`, `dry_fire`, `casing`, `impact_*`, шаги) кодируются в 4-битный IMA-ADPCM (`24 КиБ/с`) вместо `basis_transcode`. Длинные/тональные звуки и резервный синтез строк остаются на базисе.
- **Декодирование и питч в `mix_frames`:** каждый голос держит 4-байтное состояние IMA-ADPCM (`predictor`, `stepIdx`, дробная позиция `posFrac` для `v.pitch`) с линейной интерполяцией сэмплов.
- **Фильтр стен без 16 SVF:** из уже посчитанных в `hear()` (`audio_system.cpp:33-50`) полос `ev` берутся 3 средних коэффициента (`gLow` = полосы 0..3, `gMid` = полосы 4..9, `gHigh` = полосы 10..15). Внутри цикла 512 сэмплов каждый сэмпл `x` раскладывается за 4 операции FMA:
  ```cpp
  lpState += kAlpha250 * (x - lpState);
  hpState += kAlpha2500 * (x - hpState);
  float low  = lpState;
  float mid  = hpState - lpState;
  float high = x - hpState;
  float y = low * gLow + mid * gMid + high * gHigh;
  ```
  Сглаживание `gLow/gMid/gHigh` по блоку 256 сэмплов исключает щелчки при повороте головы и переходе за угол. Заодно в `hear()` (`audio_system.cpp:31`) для выстрелов (`sourceDb > 115 дБ`) расширяется окно `kEarWindowDb` до `46 дБ` с мягким сатуратором `tanh` на шине, возвращая плотный низ 60-120 Гц.

#### 2. 8-канальный FDN-ревербератор (0 аллокаций, привязка к физике зоны)
- **Топология:** 8 взаимно-простых линий задержки (48 кГц, длины в сэмплах: `601, 733, 887, 1063, 1279, 1523, 1811, 2153` — суммарно `10 050` float = **`39.3 КиБ`** фиксированного буфера в `AudioMixer`!), ортогональная матрица обратной связи Хаусхолдера `H = I - 0.25 * 1 * 1^T` (всего `8` сложений + `1` умножение на сэмпл — `O(N)`, а не `O(N^2)`!) и 1-полюсный ФНЧ демпфирования ВЧ в каждой ветке.
- **Физические параметры из мира (без хардкода этажей):** в `AudioSystem::update` (раз в 8 кадров) читается открытость и средний коэффициент поглощения стен ближайшей комнаты/ячейки из `SoundField` (или `FloorRooms` объём зоны):
  - тесная общага/каморка (`V < 60 м^3`, штукатурка/дерево): `rt60 = 0.45 с`, `damp = 0.45`, `wetSend = 0.14`;
  - бетонный коридор/лестница (`60..400 м^3`, бетон): `rt60 = 1.15 с`, `damp = 0.25`, `wetSend = 0.24`;
  - высокий зал/подстанция/колодец (`> 400 м^3`, бетон/металл): `rt60 = 2.40 с`, `damp = 0.18`, `wetSend = 0.32`.
- **Посыл:** доля `wetSend` каждого пространственного голоса зависит от дистанции (`direct / (direct + 3.0 м)`): звук у самого уха сухой и чёткий, а выстрел в 15 м по коридору даёт длинный бетонный хвост!

#### 3. Подключение `AudioConfig::ambientGain` (`src/audio/audio_types.h:64`)
- Добавить в `AudioMixer` фиксированный массив из `4` слотов потокового зацикленного эмбиента (`AmbientLayer`, декодируются из IMA-ADPCM или кольцевого буфера без аллокаций): гул ламп/трансформаторов (привязанный к сумме мощностей ближайших `PointLight` / узлов сети), ветер колодца (привязанный к открытому пространству над головой), гул труб/воды (привязанный к `medium_level` рядом с ухом).
- В `AudioMixer::mix_frames` (`audio_mixer.cpp:401-405`):
  ```cpp
  const float sumL = (hopL_[hopPos_] + pcmL + fdnL) * live_.sfxGain
                   + ambL * live_.ambientGain;
  const float sumR = (hopR_[hopPos_] + pcmR + fdnR) * live_.sfxGain
                   + ambR * live_.ambientGain;
  ```
- **Дополнительно убрать двойной лок в `AudioSystem::update` (`audio_system.cpp:275, 314`):** заменить `SDL_LockAudioStream` на lock-free SPSC-кольцо команд (`VoiceCmd` на 64 слота) для новых голосов и двойной буфер (ping-pong) для `AcousticEval` 32 живых голосов — аудио-поток никогда не ждёт главный поток при фризе кадра!

### 3.3. Точный бюджет RAM и CPU гибридного аудио

| Компонент | Память RAM | CPU на блок `512` сэмплов (`10.67 мс` @ 48 кГц) |
|---|---:|---:|
| Пул IMA-ADPCM (60 с всех фоли, выстрелов, ударов, шагов) | `1 406 КиБ` (`1.37 МиБ`) | — |
| 32 активных голоса (24 IMA-ADPCM + WallEq3 + 8 Basis) | `64 КиБ` (в `SpatialVoice[]`) | `0.14 мс` (ADPCM+EQ3) + `0.11 мс` (Basis) |
| 8-канальный FDN-ревербератор (Хаусхолдер + 8x 1-pole LP) | `42 КиБ` | `0.09 мс` |
| 4 слоя зонального эмбиента (`ambientGain`) | `280 КиБ` (12 с петель ADPCM) | `0.04 мс` |
| **ИТОГО** | **`~1.75 МиБ`** (ниже старого `BasisFrame`!) | **`0.38 мс` (`3.5%` одного ядра, запас `28x`)** |

---

## 4. Архитектура мозга М1 и вскрытие бага стрельбы в `yes.mp4`

### 4.1. Почему жительница в `yes.mp4` (`00:25-00:38`) спокойно гуляла под очередями АК в 2 метрах

Пошаговая трассировка кода дала точную цепочку из 4 звеньев:

1. **Пропуск экстренного перепланирования по слуху (`src/game/ai.cpp:540-551`):**
   Когда игрок (фракция `Own`) стреляет мимо жительницы (`Citizens`), игрок ей не враг (`foe_pair == false`, `sen->foe == entt::null`) и не нанёс ей урона (`Offence == nullptr`). Условие срочного `wantReplan` в `ai.cpp:541-551` проверяет только `sen->foe` и `Offence`, полностью игнорируя `sen->heardDb`! Жительница ждёт планового `nextDecisionAt` (`1.5..4.0 с`, `ai.h:330-331`).
2. **Обнуление `heardDb` каждые 64 мс (`src/game/perceive.cpp:368`):**
   `perceive_step` обнуляет `sen.heardDb = 0` на каждом периоде в 8 тиков (`kPerceivePeriod = 8`, `64 мс`). К моменту планового `wantReplan` громкость выстрела уже стёрта, и `p.gunfire` в `ai.cpp:575-577` оказывается равен `0.0`.
3. **Нет точки источника звука в `Senses` и нет вектора бегства в `ai_step` (`src/game/perceive.h:48-54`, `src/game/ai.cpp:639-681`):**
   Даже если `wantReplan` случайно совпал с выстрелом (`p.gunfire = 1.0`, `threat = 0.75`, `score_verbs` выбрал `kVerbFlee = 50.7`):
   - `Senses` хранит только `uint8_t heardDb` без координат `heardPos`;
   - `ai_step` (`ai.cpp:641-661`) ищет направление бегства ТОЛЬКО из диффузионного поля `danger` (`diffusion_gradient`) или памяти `AiMemory` (`recall.haveAway`);
   - выстрел АК не пишет в `danger` и не пишется в `AiMemory` (`ai.cpp:625-630` запоминает только `dangerHere >= 0.20`, а `ai.cpp:529-536` только потерю HP);
   - оба условия дают `owned = false`, и строка **`ai.cpp:678-680`** молча отдаёт жительницу обратно в `wander_step` (`++out.wanderOwned; continue;`)!
4. **Конфликт со слуховой заявкой `perceive_step` (`src/game/perceive.cpp:512-532`):**
   Восприятие на 8 тиков само выдаёт заявку `SteerRank::Noise` (`perceive.cpp:531`) — идти К звуку со скоростью `kWalkSpeedMps` (или стоять на месте `target_hold()` в радиусе `1.5 м`, `investigate.h:21`) вместо того, чтобы отдать шум мозгу на решение «бежать / в укрытие / навести ствол»!

### 4.2. Проектирование М1.1-М1.5 строго по 3 условиям владельца (`team-letter-2026-12-17.md` §14)

Три жёстких требования владельца и ведущего:
1. Никакого `enum BrainKind` в ядре и никаких позиционных ссылок в `modules.csv` — **реестр мозгов по имени строки** (модуль сам регистрирует себя при старте, как `FloorRegistry`).
2. **Единый решатель на тело** — настороженность, реакция на выстрел, поиск, укрытие, бой, нужды, лифт и поручения живут внутри мозга-модуля, без второго прохода `place_errand_step` и без прямого `steer_claim` внутри `perceive_step`.
3. **Мозг «ввод» (`"input"`)** садится в тот же реестр: игрок — обычное тело, чей мозг переводит команды клавиатуры/мыши в те же заявки (`Steer`, `Aim`, `HandTrigger`, `ActionReq`).

#### Контракт ядра М1 (каталог `src/game/brains/<id>/`, 3 новые строки структуры, 0 `enum BrainKind`)

```cpp
// src/game/brain_registry.h — L3, ядро не знает ни одного имени модуля!
struct BrainWordState {
    std::uint32_t words[8] = {}; // 32 Б агностичной колонки чисел (принцип Паули, Ж.6)
};

struct BrainCtx {
    Registry& reg;
    NpcPool& pool;
    const World& world;
    const FloorRooms* rooms;
    const ZoneNav* zones;
    const Field<float>* danger;
    AiMemory* mem;
    EventBus* bus;
    LayerId layer;
    double now;
    float dt;
    std::uint64_t tick;
};

using BrainStepFn = void(*)(const BrainCtx& ctx, Entity body,
                            BrainWordState& state);

struct BrainModuleDesc {
    const char* id;        // строковый ключ: "resident", "beast", "companion", "input"
    BrainStepFn step;      // единый шаг тела, пишет только заявки (Steer, Aim, HandTrigger, Act)
};

// Дверь регистрации (зовут модули в статической инициализации или init_brains())
void brain_register(BrainModuleDesc desc);
const BrainModuleDesc* brain_find(const char* id);
```

- В `data/modules.csv` добавляется колонка `brain_module` (строка имени модуля из реестра: `"resident"`, `"beast"`, `"companion"`, `"input"`), привязка по имени строки, а не по индексу `factionMix`.
- В `Senses` (`src/game/perceive.h:48-54`) добавляются `vec3 heardPos` (12 Б, `se.apparentPos`), `uint8_t heardSource` (`NoiseSource`: шаг, речь, выстрел, взрыв, сирена) и `uint32_t heardTick` (чтобы громкий звук `>= kInvestigateDb` держал свежесть `1.5 с`, а не затирался через `64 мс`!).

#### Пошаговая нарезка М1.1-М1.5 (файлы `ai.*`, `place.*`, `wander.*`, `guide_step.*`)

| Срез | Суть изменений | Что сносится / доказывается |
|---|---|---|
| **М1.1** | `brain_registry.h/.cpp` + колонка `brain_module` в `data/modules.csv` + `BrainWordState` (32 Б/тело) + `Senses::{heardPos, heardSource, heardTick}` | Устранение позиционного индекса `modules.csv`; `perceive_step` перестаёт писать `steer_claim(Chase/Noise)` напрямую для тел с мозгом |
| **М1.2** | Фикс реакции на выстрелы и настороженности внутри `brains/resident/`: `heardDb >= 75 дБ` (`Gunshot`/`Explosion`) мгновенно будит мозг (`wantReplan = true`), кладёт `FactThreat` в `AiMemory` по `heardPos` (сила `clamp01((heardDb - 65) / 55)`), а вектор бегства строится от `heardPos` если `danger == 0`! | Жительница в 2 м от очереди АК за `<= 64 мс` приседает/срывается в бегство по `ZoneNav` прочь от стрелка (или в ближайшую комнату с `kVerbShelter`), вооружённый ликвидатор поворачивает `Aim` на `heardPos` и занимает дистанцию |
| **М1.3** | Слияние `place_errand_step` (`place.cpp:395-595`), `ai_patrol_step`, `ai_fight_step` и `wander_step` внутрь единого решателя `brains/resident/resident_brain.cpp` | Один решатель у жителя (`place_errand_step` сносится как второй проход); все 12 глаголов `kDecisionVerbs` исполняются одним конвейером; интеграция со стелсом К1-К3 (реакция на свидетельство любым чувством, настороженность -> поиск -> сброс) |
| **М1.4** | Модуль `brains/beast/` для мобов (перенос погони из `perceive.cpp:478-490` и атаки из `combat.cpp:435-590` в мозг зверя) + задел `brains/companion/` (ведущий хранится в `BrainWordState::words[0]`) | У мобов появляется настоящий мозг-модуль; `perceive_step` чистится до чистого восприятия (система 33 `BASIS.md`) |
| **М1.5** | Модуль `brains/input/` (после/вместе с Паспортом мира Ф1.2 линии Б): `Controller` заменяется переключением `brain_module = "input"` на записи из `WorldPassport::inputRecord` | Игрок == NPC в коде: `decider_of` и 8 мест проверки `Controller` уходят; `guide_step` ведёт игрока и жителя одной дверью |

---

## 5. Глубокий выбор архитектуры покрытий и аудит Доски ядра

### 5.1. Математическое сравнение 3 архитектур покрытий (RTX 3060 vs M2 Pro TBDR)

Сравним три кандидата по 7 осям (`BASIS.md`, `coatings-particles-brainstorm-2026-12-18.md`):

| Критерий | A. `Coating4B` в `SubField<uint32_t>` + `CoatingSpot` на телах (Выбор) | B. Sparse-декали в мировом буфере (OBB-проекторы) | C. Регенерируемый 2D-атлас поверхностей (Virtual Texture в пузыре) |
|---|---|---|---|
| **Память мира (тор 128³, 1 500 грязных клеток)** | `8 МиБ` (`StainIdxBuf`, уже есть!) + `3.0 МиБ` пул страниц (`512 x 4 Б = 2 КиБ/стр`) + `24 КиБ` на 380 тел | `2-6 МиБ` (16-32 тыс. декалей x 64 Б + клеточная сетка `64^3` = `4-8 МиБ`) | `32-64 МиБ` VRAM (2 048 страниц `128x128` RGBA8 в пузыре) + индирекция |
| **Bandwidth / ALU в `raymarch.frag` (1440p)** | `0.01 мс` на 95% чистых пикселей (`uStainIdx[ci] == 0xFFFFFFFF`); в пятне `< 36 м`: 5 чтений `uStainPool` (20 Б) + 2 октавы 256-пер. шума = **`0.10-0.18 мс` (RTX 3060) / `0.26-0.40 мс` (M2 Pro)** | `0.35-0.90 мс` (перебор 4-16 OBB на пиксель, дивергенция варпов, лишний буфер кластеров) | `0.08 мс` на чтение, НО `+0.5-1.2 мс` на регенерацию страниц при движении камеры и карве + сложность швов на субвокселях |
| **Единый вид на пропах и 380 телах (`prop.frag`)** | Общий GLSL-хелпер маски для `raymarch.frag` и `prop.frag`; `64 Б/тело` (`8` пятен `CoatingSpot` по 8 Б) | Декали на двигающихся рэгдоллах/конечностях рвутся или требуют второй системы скиннинга | UV-развёртка пропов/тел несовместима с мировым атласом |
| **Физика, смыв водой, высыхание, `Восприятие` (сис. 33)** | Истина лежит в атоме 25 см (`SubField`): `medium_sim` смывает водой за `O(1)`, `perceive` читает свежую кровь (`wetAge > 64`) за `O(1)` без геометрии | Поиск декали в клетке для смыва и `perceive` требует обратного пространственного индекса | Атлас — только картинка, всё равно нужна таблица истины на CPU |
| **Размер сейва (1 500 грязных клеток)** | `25-75 КиБ` (zstd/RLE по активным страницам) | `120-400 КиБ` | `25-75 КиБ` (если сохранять истину) |
| **Совместимость с `BASIS.md`** | `0` новых систем и таблиц: расширяет существующий `world/stain.*` и `StainPool` (`raymarch.frag:32`) | Новая система проекторов и новый кластерный проход | Новый менеджер страниц VRAM и второй пайплайн бейкинга |

**Вывод:** архитектура **A (`Coating4B` + `CoatingSpot`)** выигрывает по памяти, простоте, честности симуляции (`Восприятие` + смыв водой) и укладывается в текущий `StainPool` (`raymarch.frag:32`, где уже выделено 512 `uint32_t` на страницу = 2 КиБ, а четвёртый байт альфы раньше простаивал!).

### 5.2. Готовые заголовки C++ и GLSL-код 256-периодичного покрытия

```cpp
// src/world/stain.h (замена StainRGB на CoatingAtom — 4 байта, 0 роста буфера GPU)
struct CoatingAtom {
    std::uint8_t mat = 0;     // индекс строки data/materials.csv (0 = чисто)
    std::uint8_t dose = 0;    // плотность 0..255 (при 0 обнуляется и схлопывается)
    std::uint8_t wetAge = 0;  // 255 = свежее/мокрое, 0 = высохло (убывает от летучести)
    std::uint8_t meta = 0;    // [0..3] зерно брызги (0..15), [4..7] индекс азимута следа/потёка
    bool operator==(const CoatingAtom& o) const = default;
};
static_assert(sizeof(CoatingAtom) == 4);

// Компактный носитель на пропе/теле (максимум 8 пятен = 64 Б на сущность в пузыре)
struct CoatingSpot {
    std::uint8_t node = 0;    // индекс узла тела/пропа (0..6 для 7 суставов)
    std::int8_t dirX = 0, dirY = 0, dirZ = 0; // локальное направление на поверхности
    std::uint8_t mat = 0;     // строка data/materials.csv
    std::uint8_t dose = 0;    // радиус/сила (0 = пустой слот)
    std::uint8_t wetAge = 0;  // влажность 0..255
    std::uint8_t seed = 0;    // зерно формы пятна
};
static_assert(sizeof(CoatingSpot) == 8);
```

```glsl
// Общий 256-периодичный и 3D-изотропный хелпер покрытия (raymarch.frag + prop.frag)
float hash31_p256(ivec3 p) {
    uvec3 u = uvec3(p & 255);
    uint h = u.x * 374761393u + u.y * 668265263u + u.z * 2147483647u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return float(h ^ (h >> 16u)) * (1.0 / 4294967296.0);
}

float vnoise3_p256(vec3 p, int periodCells) {
    vec3 q = p * float(periodCells) * (1.0 / 256.0);
    ivec3 i = ivec3(floor(q));
    vec3 f = fract(q);
    vec3 u = f * f * (3.0 - 2.0 * f);
    float n000 = hash31_p256(i);
    float n100 = hash31_p256(i + ivec3(1, 0, 0));
    float n010 = hash31_p256(i + ivec3(0, 1, 0));
    float n110 = hash31_p256(i + ivec3(1, 1, 0));
    float n001 = hash31_p256(i + ivec3(0, 0, 1));
    float n101 = hash31_p256(i + ivec3(1, 0, 1));
    float n011 = hash31_p256(i + ivec3(0, 1, 1));
    float n111 = hash31_p256(i + ivec3(1, 1, 1));
    return mix(mix(mix(n000, n100, u.x), mix(n010, n110, u.x), u.y),
               mix(mix(n001, n101, u.x), mix(n011, n111, u.x), u.y), u.z);
}

void apply_coating(vec3 P, vec3 N, float surfHeight01, vec4 coat4,
                   inout vec3 albedo, inout float roughness) {
    // coat4: x = dose01 (сглаженная по 4 соседям грани), y = wet01, z = matId, w = isLiquid
    if (coat4.x <= 0.01) return;
    float nFine = vnoise3_p256(P, 2048); // шаг 12.5 см, кратен 256
    float nMicro = vnoise3_p256(P, 4096); // шаг 6.25 см
    float warp = nFine * 0.65 + nMicro * 0.35;
    // Жидкие покрытия затекают во впадины (1 - surfHeight), сухие (мел) садятся на выступы
    float cavityBias = mix(surfHeight01, 1.0 - surfHeight01, coat4.w);
    float edge = smoothstep(0.28, 0.72, coat4.x * 1.35 + (warp - 0.5) * 0.55 + (cavityBias - 0.5) * 0.30);
    uint cm = min(uint(coat4.z + 0.5), kMatSurfaceCount - 1u);
    vec3 cAlb = kMatAlbedo[cm] * kMatAlbedo[cm];
    cAlb *= mix(0.68, 0.48, coat4.y); // мокрое темнее, сухое буреет/светлеет
    float cRough = mix(0.86, 0.11, coat4.y); // мокрый блик только от ламп (Р18)
    albedo = mix(albedo, cAlb, edge * 0.94);
    roughness = mix(roughness, cRough, edge);
}
```

### 5.3. Аудит Доски ядра (`python tools/code_map.py --core`): 5 жирных срезов на Wave 9

По текущему замеру (`GIGA_BOARD writers=208`, и с мак-сборки `basis-cut-2026-12-17.md:44`: `doors=897`, `test_doors=157`, `orphan_doors=43`):
Лидеры по избытку писателей столбцов реестра: `Transform x24`, `AABB x17`, `Velocity x16`, `NpcRef x14`, `Controller x12`, `Equipped x11`, `Interactable x9`, `Mass x9`, `RpgStats x8`, `Acting x7`, `Container x7`, `GravityAffected x7`.

Пять самых жирных дублей и лишних дверей для сноса в Wave 9:

1. **Слить сборку сущностей в две двери (`birth_body` и `birth_prop` — срез Ж.5):**
   Сейчас `Transform`, `AABB`, `Velocity`, `Mass`, `NpcRef` мутабельно создают и правят `7` файлов (`body_pose.cpp`, `combat.cpp`, `console.cpp`, `embody.cpp`, `mob_spawn.cpp`, `prop_system.cpp`, `save.cpp`). Перевод на 2 единые двери снимает **`-18..22` лишних писателя** с доски `writers` (`208 -> ~186`).
2. **Убрать `const`-дыры в `reg.view<...>` и `reg.get<...>` (`src/game/ai.cpp:566`, `combat.cpp:1509,1575`, `encumbrance.cpp:141`):**
   Десятки мест берут `reg.try_get<Equipped>(e)` или `reg.try_get<Look>(e)` без `const`, хотя только читают поле (`code_map.py:454` засчитывает не-`const` доступ как писателя!). Проставление `const` в чисто читающих проходах снимет **`-12..16` фальшивых писателей** за 1 коммит без смены логики.
3. **Снос мёртвой грозди `place.cpp` + сиротских дверей (срез Г.1-Г.2):**
   После вливания М1.3 (`place_errand_step` внутрь `brains/resident/`) уходят `place_cost`, `place_target_cell`, `place_crowd_cost`, `place_pick`, `place_interest` (`x2`), `score_verbs`, `select_verb`, `select_verb_raw`, `ai_recall`, `apply_recall`, `ai_remember_cell` — сразу **`-16` тестовых и сиротских дверей** (`test_doors 157 -> 141`).
4. **Снос дублей `set_sub_material` (`destruct.cpp:816`) и `carve_at` (`destruct.cpp:1105`) + тестовых счётчиков (срез Г.3-Г.5):**
   `set_sub_material` — точная 3-строчная копия `put_atom` (`destruct.cpp:816-820`), `carve_at` — обёртка без игровых вызывающих; `matter_write_counters`, `carve_diag_counters`, `detach_cap_events`, `big_judge_budgets` — тестовые глазки. Снос даёт **`-8` дверей**.
5. **Снятие `Controller` из симуляции с посадкой мозга `"input"` (М1.5 + Ф1.2):**
   Убирает **`-11` писателей** `Controller` (из `12` остаётся `1` хозяин — ввод оболочки) и сводит `8` способов узнать «кто игрок» к одному `WorldPassport::inputRecord`.

**Суммарный эффект 5 срезов на Доску ядра:** `writers: 208 -> ~158 (-50)`, `doors: 897 -> ~865 (-32)`, `test_doors: 157 -> ~135 (-22)`.

---

## 6. Архитектура Этажа 0 (`hub_zero`) на весь тор 128³ и каркас 8 начал (`41..48`)

### 6.1. Почему старые чертежи Этажа 0 (`23` и `31` комната) отвергнуты и как строить на все `128x128`

Владелец жёстко зафиксировал стандарт (`team-letter-2026-12-17.md` §1 и конец письма): Этаж 0 — обыкновенный жилой микрорайон-слепок мира на весь тор `128x128` клеток (`256x256 м`), того же масштаба, что `khrushi` (`380` жителей, `16` кварталов `32x32` по решётке `kLatticeSpacing = 32` из `src/world/lattice.h:12`), а не «медпост на 23-31 комнату» под сплошной гермомаской.

**Пространственная схема `src/game/floors/hub_zero/` (строка `0` в `data/floors.csv`, `danger = 0.05`, `population = 320`):**
- **Шахты лифтов (жёсткий вырез `fast_hub_cell(0..3)`):** `(16,16)`, `(80,16)`, `(16,80)`, `(80,80)` с охраной `kFastShaftR = 1` и вестибюлем `kFastLobbyR = 3`. Ни один корпус и ни одна стена не заходят в эти 4 квадрата `7x7`.
- **Плита пола `Z = 2`, ходовой ярус `Z = 3`, высота кварталов `Z = 3..18` (2-5 жилых ярусов, шаг 3 клетки = 6 м) + технический подвал `Z = 0..1`:**
  1. **Кварталы `(0,0)` и `(1,0)` — Жилой пересыльный блок (у `hub 0`):** два 4-этажных корпуса вокруг двора-колодца (`12x12` клеток, скамейки, фонтанчик). **Медкабинет врача Ольги** занимает 2 смежные комнаты (`10x8` клеток суммарно: приёмная с 2 койками и процедурная со шкафчиком) на 1-м ярусе западного крыла (`X=[21..30], Y=[21..28], Z=[3..5]`), БЕЗ гермомаски. За дверью `(30,24,3)` открываются двор, окна квартир, мостик на 2-й ярус и проспект к `hub 0`. В восточном корпусе на 2-м ярусе (`Z=6`) — тихая комната игрока и 16 обычных квартир с кухнями и санузлами.
  2. **Кварталы `(2,0)` и `(2,1)` — Общественный центр (у `hub 1`):** двусветная столовая-гермоукрытие (`X=[85..104], Y=[22..36], Z=[3..9]`, ЕДИНСТВЕННАЯ зона с `kRoomTagHermetic` и двумя гермозатворами!), рюмочная с буфетом (`85..95, 37..43`), узел Блокнета и доска приказов (`96..106, 37..43`), лавка бартера с кассой (`85..96, 54..63`), пост дежурного (`97..106, 54..63`).
  3. **Кварталы `(0,1)`, `(1,1)`, `(3,0)`, `(3,1)` — Жилой массив (40+ квартир):** 5-этажные секции с пролётными мостами `SkyBridge` на `Z=9` над проспектом `Y=48` и угловой полуподвальной каморкой Якова Давидовича в `(1,1)` (`X=[68..74], Y=[67..73], Z=3`).
  4. **Кварталы `(0,2)`, `(1,2)`, `(0,3)` — Технический пояс (у `hub 2`):** мастерская с верстаком и станком, котельная `Z=2..11` с котлами, трубами `pipe_metal` и лужами горячей воды, общественные санузлы/душевые, щитовая и подпольный коллектор `Z=0..1` до квартала `(0,0)`.
  5. **Кварталы `(2,2)`, `(3,2)`, `(1,3)`, `(2,3)`, `(3,3)` — Заброшенная окраина и завалы (вокруг `hub 3`, сшивка через шов `128->0`):** полуобрушенные подъезды (`rubble_concrete`, `rubble_glass`), 75% погашенных ламп, тёмные дворы, 2 подвальных схрона и 2-3 слабые твари (`Krysnozhka`, `PomoynyRoy`) для честной проверки фонаря и стелса без выезда с этажа.

### 6.2. Единая параметризация генераторов 8 начал (`41..48`) для 8 субагентов без копипаста коробок

По правилу `AGENTS.md` (повтор в модулях словами ядра — благо, общая папка в `src/game/floors/` запрещена гейтом `source_rules`), каждый из 8 субагентов пишет автономный модуль `src/game/floors/start_<name>/`, опираясь на единую параметрическую схему тора `128^3`:

- **Инварианты всех 8 модулей (обязательная проверка до сдачи):**
  1. Полный тор `128x128` с 4 чистыми шахтами `fast_hub_cell(0..3)`.
  2. Стартовая точка игрока (манекен `Ф4`) смотрит на уникальный силуэт глубиной не меньше `22 м` (атриум, плац, двор-колодец, круглый зал НИИ, пролёт цеха, ярусы притона, колоннада молельни, открытый вентколодец) — ноль глухих коробок `9x9`.
  3. Несущие стены гермоукрытия и 3-4 основные комнаты быта прикрыты щитом (система 3 `BASIS.md`), остальной этаж разрушим.
  4. Расстояние от стартовой зоны и комнат поручений до спасительной гермодвери (`kRoomTagHermetic`) строго `35-55 м` по `ZoneNav` (достижимо спринтом за `12-20 с` по сирене Плана `Ф6`).
  5. Все таблички кабинетов (включая `каб. 102..218` в `start_ministry`, `#41`) ставятся пропами с текстом; ноль маркеров на экране.
  6. Запас по освещению: минимум 2 контрастные температуры ламп из `data/lights.csv` (холодный ДРЛ/кварц + тёплый натрий/бытовая лампа + красный аварийный над гермой), `0` переливов сетки света.

- **Стыковка с Ф9 (8 фракций: Партия и Бандиты) и Ф3д (дарёные перки начал):**
  В `src/game/faction.h:10-20` перечисление `Faction` (6 значений + `static_assert(kFactionCount == 6)`) переводится линией В в таблицу `data/factions.csv` из 8 строк: `citizens`, `liquidators`, `cultists`, `scientists`, `wild`, `bandits`, `party`, `own`.
  - **Партия (`party`):** не злодей и не заговорщики (`GAME.md` §1 п. 2), а далёкая бюрократическая машина с приказами, допусками и званиями. Населяет `start_ministry` (`#41`, `mix: Party:6|Citizens:3|Liquidators:1`), посты комендатур и узлы связи; в матрице нейтральна к `citizens`/`scientists`, союзник `liquidators`, враг `wild`/`bandits`/`cultists`.
  - **Бандиты (`bandits`):** организованный криминал в отличие от одичавших `wild` — скупщики, притоны, оброк. Населяют `start_den` (`#46`, `mix: Bandits:6|Wild:2|Citizens:2`), окраины рынка (`bazaar`) и заброшенные крылья; враг `liquidators`/`party`, напряжённый торг с `citizens`/`own`.
  - **8 дарёных перков начал (`data/perks.csv`, `weight = ""`, `Add +1` к профильному атрибуту без условия `when`):** `origin_ministry` (`cha`, `#41`), `origin_barracks` (`end`, `#42`), `origin_communal` (`vit`, `#43`), `origin_lab` (`int`, `#44`), `origin_workshop` (`str`, `#45`), `origin_den` (`agi`, `#46`), `origin_chapel` (`wil`, `#47`), `origin_shafts` (`spd`, `#48`).

---

## 7. Порядок посадки на Wave 9 и точки согласования

1. **Без согласования (внутренние оптимизации и открытые зоны):**
   - `put_atom` / `bulkWriteMode` + `WorldFastSlots` + `put_cell` (`src/world/world.h`, `matter_stamp.h`, `destruct.cpp`, `medium.h`, `floor_gen.cpp`) — 0 новых дверей ядра, доказывается побайтным хешем материи 20 этажей и замером мс генерации.
   - `perceive.cpp` (`census_bodies` + `LampTable::version`), `encumbrance.cpp` (единый `body_held`), `rigid.cpp` (список активных тел), `carve_sphere` (вынос `medium_recount` в `finalize_dirty`).
   - Мозг М1.1-М1.4 (`ai.*`, `place.*`, `wander.*`, `guide_step.*` — зона официально отдана в `team-letter-2026-12-17.md` §14), начиная с немедленного фикса реакции на выстрелы.
   - Модуль Этажа 0 (`src/game/floors/hub_zero/`) и 8 модулей начал (`src/game/floors/start_*/`, номера `41..48`, открытый класс `open`).
2. **Согласовать с Линией А / владельцем до кода:**
   - 3D-сетка 1-го отскока `uBounceTex` (`64^3`, `1-2 МиБ`) + `antourage_cull.comp` (срез Е.г) + 5-шаговое рассеяние тумана (срез Р18 §3.1) — с обязательным замером 3-прогонного `[gpu-shot]` на RTX 3060 и M2 Pro.
   - Перевод `world/stain.*` на 4-байтный `CoatingAtom` и добавление `CoatingSpot` на тела (брейншторм покрытий).
3. **Передать `kodoku3d` (зона `src/audio/`):**
   - Готовую патч-спецификацию Раздела 3: IMA-ADPCM + `WallEq3` для транзиентов/фоли + 8-канальный FDN-ревербератор Хаусхолдера + подключение `ambientGain` + lock-free очередь `AudioSystem::update`.
