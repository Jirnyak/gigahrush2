# RFC (shaders-b, GH2-0832): семья «hermetic» для гермополотна

Слот: `swarm/shaders-b`, тикет GH2-0832 (`Docs/swarm_50plus_backlog/04_SHARD_SHELL_UI_SHADERS_PERF_150_TASKS.md:135`).
Кому: владелец/ведущий ядра. Рой `tools/` не правит — потому это письмо, а не коммит.

## Просьба одной строкой

Добавить семью структуры `hermetic` в `FAM` генератора материалов и назначить её
строкам `door_hermetic` (id 21) и `rubble_door_hermetic` (id 68); обработчик семьи
в `shaders/material_look.glsl` готов и прилагается ниже — после вашего шага он
оживает одним ребром генератора.

## Почему нельзя без ядра

- Семья материала — единственная законная гранулярность авторской структуры:
  «the seam/groove DEPTHS are authored per family in material_look.glsl»
  (`shaders/material_surface.glsl:8-10`, сгенерирован `tools/gen_material_table.py`).
- Список семей — закрытый словарь `FAM` в `tools/gen_material_table.py:52-56`
  (класс `core`, красная стена роя): `generic/plaster/plank/tile/ribbed/tread/rust/rubble/smooth`.
- Ветвление по `id` материала внутри шейдера — дыра формы (закон ядра, §6 п.3
  `Docs/00_CORE_LAW_READ_FIRST.md`), поэтому «просто нарисовать швы сварки
  для id 21» я не стал.

## Что сейчас (HEAD 0e7023b)

- `door_hermetic` — семья `smooth` (`kMatFamily[21] = 8u`), текстура слоя 12
  `door_hermetic_bunker` (`kMatTex[21]`, `shaders/material_surface.glsl:667`).
  В текстурном варианте (`GIGA_ALBEDO_ARRAY`) полотно читается калиброванной
  текстурой — швы сварки на ней есть.
- В процедурном варианте (без массива сэмплеров, экономия VRAM на слабых
  картах) `kFamSmooth` возвращает голый `mottle` — гермополотно неотличимо
  от гладкого бетона; штукатурка рядом шовная и пятнистая. Игрок читает
  «нерушимое» только по геометрии. Это и есть дыра Q-X8-08.

## Что просится в генератор (2 строки)

```python
FAM = { "generic": 0, ..., "smooth": 8, "hermetic": 9 }
```
и в `data/materials.csv` строкам 21, 68 — `family=hermetic` (остальные колонки
не трогать; перегенерация `python tools/gen_material_table.py`, CSV+все gen-
файлы одним коммитом).

## Прилагаемый обработчик (shaders/material_look.glsl, ветки surface()/surface_height())

Варка: вертикальные швы сварных панелей (шаг 1 м, `pitch=1.0` из CSV уже
заявлен), двойная болтовая строка по низу/верху полотна, лёгкий холодный
металлический отклик через заниженную шероховатость в канавке шва. Ничего
не знает об id — только семья и CSV-колонки sigma/pitch/bump.

```glsl
if (fam == kFamHermetic) {
    float d = resolved(px, pitch);
    float weld = smoothstep(0.46, 0.5, abs(fract(uv.x * pitch) - 0.5));
    float bolts = 1.0 - smoothstep(0.10, 0.16,
        length(vec2(abs(fract(uv.x * pitch * 3.0) - 0.5) - 0.25,
                    abs(fract(uv.y * 2.0) - 0.5) - 0.1)));
    float n = (g - 0.5) * kNormGrain * 0.30
            - weld * kNormMask * 0.55 * d
            + (bolts - 0.12) * kNormStud * 0.70 * d;
    return mottle(sigma, n) * (1.0 - 0.10 * weld * d);
}
```
`surface_height`: `-0.8 * weld * d + 0.5 * bolts * d` (та же фаза — шов
вдавлен, болт выпуклый), плюс «ловушка»: трогать глубины только парой с
текстурным вариантом, иначе варианты разъедутся.

## Цена и проверка

- Вариант задевает только семьи `hermetic` (2 материала из 89); бетон,
  штукатурка и стекло не трогаются — проверка спорности не требует.
- После вливания: `glslc -O` + `spirv-val` оба варианта prop.frag,
  `--shot` гермошлюзов #1/#6 (DoD тикета), замер кадра до/после.
