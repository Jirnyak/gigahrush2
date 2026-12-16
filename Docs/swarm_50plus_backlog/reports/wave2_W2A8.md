# Отчёт W2A8 — props-weapons-staged (T2-MED)

Дата: 2026-12-16 · База: `origin/main` `e9a245e6` · Режим: STAGED-ONLY
Ведомость: [Docs/staged/props_weapons/ВЕДОМОСТЬ_W2A8.md](../../staged/props_weapons/ВЕДОМОСТЬ_W2A8.md)

## Сводка

| TICKET | FILES | VERIFIED | NOTES |
|---|---|---|---|
| GH2-0570 | — | ALREADY_DONE `059ae4f` (vial.glb, PROVENANCE.csv:115, props.csv:57) | закрыт слотом ART3D-props-a |
| GH2-0571 | — | ALREADY_DONE `059ae4f` (pill_pack.glb, PROVENANCE.csv:82, props.csv:58) | закрыт слотом ART3D-props-a |
| GH2-0626 | Docs/staged/props_weapons/seam_heart_clamp.glb + _atlas.png | prop_model PASS; tris 312/780; 0 сокетов; gen ×2 sha256 match | Дар Шва |
| GH2-0627 | veretar_lens.glb + _atlas.png | prop_model PASS; tris 260/780; 0 сокетов; gen ×2 match | Дар Шва |
| GH2-0628 | copper_anchor_belt.glb + _atlas.png | prop_model PASS; tris 384/820; 0 сокетов; gen ×2 match | Дар Шва |
| GH2-0629 | doublebarrel_shotgun.glb + _atlas.png | prop_model PASS; tris 224/1100; 0 сокетов; gen ×2 match | origin=хват |
| GH2-0630 | pm_suppressed.glb + _atlas.png | prop_model PASS; tris 212/1200; 0 сокетов; gen ×2 match | процедурно, см. примечание |
| GH2-0631 | submachine_ppsh.glb + _atlas.png | prop_model PASS; tris 384/1250; 0 сокетов; gen ×2 match | |
| GH2-0632 | sledgehammer.glb + _atlas.png | prop_model PASS; tris 208/620; 0 сокетов; gen ×2 match | origin=хват |
| GH2-0633 | welding_cutter.glb + _atlas.png | prop_model PASS; tris 260/780; 0 сокетов; gen ×2 match | |
| GH2-0634 | geiger_dp5.glb + _atlas.png | prop_model PASS; tris 272/750; 0 сокетов; gen ×2 match | |
| GH2-0635 | flare_stick.glb + _atlas.png | prop_model PASS; tris 308/380; 0 сокетов; gen ×2 match | |
| GH2-0636 | med_injector.glb + _atlas.png | prop_model PASS; tris 200/360; 0 сокетов; gen ×2 match | |
| GH2-0637 | soviet_backpack.glb + _atlas.png | prop_model PASS; tris 160/760; 0 сокетов; gen ×2 match | |
| GH2-0638 | liquidator_helmet_prop.glb + _atlas.png | prop_model PASS; tris 328/720; 0 сокетов; gen ×2 match | |
| GH2-0639 | tape_reel_prop.glb + _atlas.png | prop_model PASS; tris 328/480; 0 сокетов; gen ×2 match | |
| GH2-0640 | keycard_pass.glb + _atlas.png | prop_model PASS; tris 100/200; 0 сокетов; gen ×2 match | |

Дополнительно в поставке: `props_tail_patch.csv` (15 строк в хвост `data/props.csv`,
шапку и строки 1..120 не трогать), `PROVENANCE_patch.csv` (15 строк в хвост
`assets/models/props/PROVENANCE.csv`), `ВЕДОМОСТЬ_W2A8.md` (полная ведомость
с габаритами и порядком вливания L1).

## VERIFIED — метод

- Гейт — функция `prop_model` из `tools/gen_mesh_pack.py` (тот же код, что у генератора
  L1): ровно один узел `<id>` с мешем, без переноса/поворота/масштаба/детей, треугольники
  с POSITION/NORMAL/TEXCOORD_0. Прогон: `python3 /tmp/w2a8_build.py check` —
  «15 пропов, все гейты prop_model пройдены, 0 сокетов».
- Сборка ×2 — побайтно совпадает: `gen x2 sha256 match: True` (sha256 всех 30 файлов
  — в `PROVENANCE_patch.csv` и в телах коммитов).
- Атласы 256×256 RGB (8×8 тайлов), проверены `read_png` того же генератора.
- Сокеты `muzzle`/`grip2`/`lamp`: 0 (дети узла запрещены и отсутствуют — директива
  владельца, NEXT_SESSION.md:91,103, §3 онбординга).
- ctest не гонялся: коммит несёт только ассеты/док в `Docs/staged/` (гейты `.md`/ассетов
  их не читают; ядро и таблицы не тронуты — патчи реестров отдаются L1).

## NOTES

1. **DoD «gen_mesh_pack.py --verify»**: такого режима у генератора нет (файл читан
   целиком, `tools/` — core, рой не правит). Приёмка выполнена теми же функциями
   генератора — гейт тот же. Если владельцу нужен режим `--verify` в инструменте —
   это правка core, слово владельца.
2. **GH2-0630 (ПМ с глушителем)**: тикет называет источник Poly Haven `service_pistol`
   CC0. Источник доступен (api.polyhaven.com) и скачан: узел рамы 4946 tris, затвор
   2212, магазин 9094 — при бюджете 1200 нужна десимация, инструмента в дереве нет
   (ingest-конвейер `ingest_prop_glb.py` снесён, шапки старых GLB на него ссылаются).
   Меш собран процедурно (repo-original, прецедент `pill_pack`/`vial` —
   PROVENANCE.csv:82,115); CC0-источник в PATCH-строке не указан как источник меша.
3. **Формат источника для будущих слотов**: скачанный CC0-GLB формата glTF с узлами
   по имени годится для прямого включения через `prop_model` только если трисов
   ≤ бюджета; иначе нужен инструмент десимации (кандидат в Core RFC на слово владельца).
4. Ядро, `tools/`, `src/**`, таблицы `data/*.csv` — не тронуты; замков `core_lock`
   нарушение отсутствует (коммит несёт `Docs/staged/**` + одну строку отрицания
   в `.gitignore` по процедуре из его же шапки).
