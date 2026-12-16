# RFC 22 · GH2-0997 · Аудит staged-пакета 3D-силуэтов мобов и чеклист интеграции (`A1_MOB_PACK`)

**Слот:** Q7 (core-rfc-b), волна 1 · **Режим:** READ-ONLY · **Дата:** 2026-12-16
**Адресат:** владелец `tools/gen_mesh_pack.py` / линия А (открытие A1)

## Статус верификации staged-пакета

Манифест: `Docs/design_audits/A1_MOB_PACK_MANIFEST.md` (прочитан целиком).
Пакет лежит в Windows-стейджинге:

- `%TEMP%\gh2_mob_silhouettes_staged\`, `%TEMP%\gh2_wave3_mobs_staged\`
  (`A1_MOB_PACK_MANIFEST.md`, шапка).

**Верификация файлов пакета из этой среды НЕВОЗМОЖНА:** слот работает на
Linux-песочнице репо (`/home/user/work/gigahrush2`), Windows `%TEMP%` машины
владельца отсюда не виден (проверено: `find / -name "*mob_silhouettes*"`, в
`Docs/staged/` пакета мобов нет — только другие партии). Репозиторий пакета
не содержит — так и задумано (staged до `--apply`). Команда верификации —
на машине владельца:

```powershell
python C:\Users\Admin\AppData\Local\Temp\gh2_mob_silhouettes_staged\integrate_mobs.py --verify
```

До её запуска независимый слот не подтверждает и не опровергает вердикт
манифеста «10/10 PASS» — это повтор чужого замера, не свой.

## Что проверено В РЕПОЗИТОРИИ (`856e88a`) — согласованность с манифестом

| Утверждение манифеста | Проверка в репо | Результат |
|---|---|---|
| Лимит формы `kMaxFormSegs = 7`, `kMaxFormSockets = 2` | `src/game/prop_form_table.h:62` | ✅ совпадает — 6 новых форм по 7 (5 у `eye`) влезают |
| `body_look.h:26` — `hairSeg = 0xFF` → 1 слой на моба | `src/game/body_look.h` (`body_part_layer`: hairSeg → `hairLayer`, остальные → `outfitLayer`) | ✅ структура совпадает; при `hairSeg=0xFF` все сегменты берут `outfitLayer` → **+1 слой на моба** |
| Бюджет атласа ≤ 255 | `src/game/body_mesh_table.h:128`: `kAtlasLayers = 145`; `assets/models/looks.csv` — 45 строк данных | ✅ 45 + 10 = 55 ≤ 145; запас 90 слотов. Манифест говорит «41 body rows» и «≤255» — на `856e88a` потолок 145, а не 255: цифра лимита в манифесте протухла, вывод (влезает) не меняется |
| Мобы — красные боксы `FormId::Humanoid` | `src/game/mob_spawn.cpp:171-172` — `Renderable{tier_color(...)}`, `BodyPlan{FormId::Humanoid}` | ✅ подтверждено: силуэтов мобов в спавне нет, A1 ждёт включения |
| Золотые пины `silhouette_for_sex('m'/'f')` не задеты | `silhouettes_additions.csv` пакета — `sex=""`, строки после `resident_m/f` | ⚠️ файл в стейджинге, из репо не проверяем; пин `tests/suite_props_game.inl` (8 golden-записей) остаётся гейтом на `--apply` |

## Оценка расхода слоёв `body_atlas` (DoD)

**+10 слотов** (по одному `outfitLayer` на моба, причёсок нет) — итого
**55 / 145** на `856e88a` (38 %). Даже при текущем весе людей (45 строк) и
всех будущих партиях W2 (humans, residents) потолок 145 держит интеграцию
без перекройки массива. Ограничение НЕ в 255 из онбординга §3, а в текущем
`kAtlasLayers = 145` (`body_mesh_table.h:128`) — при росте партий следить за
этим числом, не за онберинговым.

## Чеклист интеграции для владельца `gen_mesh_pack.py`

1. На Windows-машине: `integrate_mobs.py --verify` (0 ошибок) — до `--apply`.
2. `--apply --repo <корень>`: GLB → `assets/models/`, атласы 256×256, CSV-добавления,
   `PROVENANCE_MOBS.csv` (68 строк SHA-256 — сверить `sha256sum` по факту).
3. Регенерация ДВАЖДЫ с контролем совпадения: `gen_prop_form_table.py` ×2,
   `gen_mesh_pack.py` ×2 (sha256 вывода 1-го и 2-го прогона идентичны).
4. Ядро (класс `core`, по слову владельца): колонка `silhouette` в `mobs.csv` +
   `gen_mob_table.py`; `FormId` новые значения (`Hunched, Quadruped, Crawler, Eye,
   Automaton, Hulk`) в генераторе форм; `mob_spawn.cpp`/`appearance.cpp` —
   `BodyPlan{form}` и `BodyLook` из `MobDef::silhouette` вместо хардкода
   `FormId::Humanoid` (`mob_spawn.cpp:172`).
5. Гейты: `ctest --no-tests=error` (11/11), особое внимание `suite_props_game.inl`
   (8 golden-записей `Citizens`/`Liquidators`) и пин `kh.size() % 5 == 0` —
   не задеты, но прогнать.
6. Прогон игры + `--shot` на заселённом этаже — довод владельца.

## Вердикт

Манифест согласован с ядром репо по всем проверяемым из кода пунктам; численно
бюджет атласа сходится (55/145). Пакет ждёт только (а) верификации на Windows,
(б) слова владельца на 4 правки класса `core`. Сам пакет READ-ONLY-слотом не
тронут, ничего в `assets/`/`tools/` не переносилось.
