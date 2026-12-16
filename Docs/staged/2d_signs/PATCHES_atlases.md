# ПАТЧИ атласов GH2-0689..0692 — слот W2A7 + ревизия NEON-19 (STAGED, L1-приёмка)

Режим STAGED: файлы `assets/models/props/*_atlas.png` принадлежат слоту NEON-7 и НЕ правились.
В ревизии NEON-19 (2026-12-16) устранён критический брак `uint8` overflow wrap-around (кислотный зелёный/синий пережар W2A7):
- `terminal_atlas_patch.png` перегенерирован заново в Nano Banana (тёмный CRT-фон `luma=0.074`, чёткий зелёный люминофор «ХРУЩНЕТ // ГОТОВ █», 0 выжига).
- `electrical_shield_atlas_patch.png` и `notice_board_atlas_patch.png` математически развёрнуты от `uint8`-переполнения и перекалиброваны (`clip=0.0%`, горчичный ГОСТ-треугольник + «380В», тёплые пожелтевшие записки + «ОБЪЯВЛЕНИЯ»).
- `medicine_cabinet_atlas_patch.png` прошёл аудит чистым без правок (`luma=0.639`, `clip=0.5%`, чистый красный крест + «АПТЕЧКА»).
- Все 12 самостоятельных вывесок/плакатов (`sign_*.png`, `poster_*.png`) также очищены и разложены в `assets/textures/nano_banana/`; `soviet_wall_carpet_khrushi.png` синхронизирован с чистым живым эталоном `assets/textures/nano_banana/soviet_wall_carpet_khrushi.png`.

## GH2-0689 · terminal_atlas_patch.png → `assets/models/props/terminal_atlas.png`
- Файл патча: `Docs/staged/2d_signs/terminal_atlas_patch.png`, 256×256 RGB (`A=0` выставляется в `gen_mesh_pack.py`), `luma=0.074`, `clip=0.0%`.
- Содержимое: тёмный советский CRT-монитор ЕС-ЭВМ со сканлайнами, чёткий люминофорный текст «ХРУЩНЕТ» / «// ГОТОВ █».
- UV-прямоугольник по `terminal.glb` (1204 вершины): лицевые `+Z` вершины (`197v`) лежат в `u ∈ [1.0..254.5]`, `v ∈ [129.5..255.0]` (нижняя/экранная полоса атласа; сверить экранный квад перед вшивкой).

## GH2-0690 · electrical_shield_atlas_patch.png → `assets/models/props/electrical_shield_atlas.png`
- Файл патча: `Docs/staged/2d_signs/electrical_shield_atlas_patch.png`, 256×256 RGB, `luma=0.638`, `clip=0.0%`.
- Содержимое: пыльный серый металл, чёрно-жёлтая полоса сверху, горчичный ГОСТ-треугольник с молнией + «380В».
- UV-прямоугольник по `electrical_shield.glb` (1104 вершины): лицевая панель `+Z` (`101v`) лежит в `u ∈ [1.2..252.0]`, `v ∈ [1.2..150.7]`.

## GH2-0691 · notice_board_atlas_patch.png → `assets/models/props/notice_board_atlas.png`
- Файл патча: `Docs/staged/2d_signs/notice_board_atlas_patch.png`, 256×256 RGB, `luma=0.568`, `clip=0.0%` (альтернатива — готовый эталон `assets/textures/nano_banana/notice_board_soviet_albedo.png`).
- Содержимое: пробковая доска в деревянной раме, «ОБЪЯВЛЕНИЯ», пожелтевшие записки со штрихами, 0 латиницы.
- UV-прямоугольник по `notice_board.glb` (913 вершин): лицевая плоскость `+Z` (`118v`) лежит в `u ∈ [196.5..250.1]`, `v ∈ [3.5..125.3]` (вертикальный прямоугольник справа; вписывать патч с сохранением читаемости заголовка или переразвернуть переднюю грань).

## GH2-0692 · medicine_cabinet_atlas_patch.png → `assets/models/props/medicine_cabinet_atlas.png`
- Файл патча: `Docs/staged/2d_signs/medicine_cabinet_atlas_patch.png`, 256×256 RGB, `luma=0.639`, `clip=0.5%`.
- Содержимое: потрёпанная белая дверца с ручкой, контрастный красный крест + «АПТЕЧКА».
- UV-прямоугольник по `medicine_cabinet.glb` (916 вершин): лицевая дверца `+Z` (`151v`) лежит в `u ∈ [1.5..248.1]`, `v ∈ [22.5..252.9]`.

## Общий протокол вливания на L1 (после приёмки NEON-7)
1. Влить каждый патч в указанный UV-прямоугольник соответствующего `assets/models/props/*_atlas.png` (256×256 RGB).
2. Прогнать `python tools/gen_mesh_pack.py` (дважды на идемпотентность `tables_fresh`).
3. Сделать живой `--shot` и внести строки в `assets/models/props/PROVENANCE.csv`.
