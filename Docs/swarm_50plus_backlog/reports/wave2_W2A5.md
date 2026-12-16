# W2A5 · 2d-outfits — отчёт слота (волна 2, STAGED)

Слот: W2A5 · Тир: T2-MED · Диапазон: GH2-0641..GH2-0655 · Дата: 2026-12-16 · База: origin/main

Метод: Nano Banana 2 — 4 мастер-листа 2×2 (артефакты проекта: `fabrics sheet A..D`, fl_ire6Ht7q, fl_1YNo4Zsd, fl_Mi0wcOFJ, fl_iNTz5WMc), 16 сшивок. Атласы 256×256 собраны программной растеризацией упакованных UV выпущенных `resident_m.glb`/`resident_f.glb` (та же раскладка, что у действующих атласов), покраска — по примитивам `assets/models/src/soviet_human_textures.py` (калибровка `calibrate_tile_for_prop_frag`, контракт маски R = slot·16). Каждая пара атлас+маска выправлена в допуск DoD: ratio_mean ≈ 1.00 (гамма 2.2 против def-цветов), p05 ≥ 0.72, p95 ≤ 1.196 — по каждому слоту top/bottom/shoes/accent (числа: `fabrics_manifest.json` и лог прогона).

| TICKET | FILES | VERIFIED | NOTES |
|---|---|---|---|
| GH2-0641 | Docs/staged/2d_outfits/GH2-0641_electrician/body_m_electrician_{atlas,mask}.png | top ratio_mean 0.996 p05 0.774 p95 1.184; 256×256; sha256 в PROVENANCE-патче | электрик, роба + жёлтый кант/повязка (accent), правило Scientists/Own |
| GH2-0642 | GH2-0642_butcher/body_m_butcher_{atlas,mask}.png | top 0.999/0.835/1.145 | мясник, фартук top, пятна slot=0; правило Wild/Cultists |
| GH2-0643 | GH2-0643_orderly/body_m_orderly_{atlas,mask}.png | top 0.997/0.826/1.177 | санитар, крест slot=0 на повязке; Scientists/Own |
| GH2-0644 | GH2-0644_ozk/body_m_ozk_{atlas,mask}.png | top 0.997/0.763/1.185 | ОЗК, шпеньки slot=0; Scientists/Own |
| GH2-0645 | GH2-0645_depot/body_m_depot_{atlas,mask}.png | top 0.995/0.774/1.185 | дебаркадер, сигнальный кант accent; Own/Wild |
| GH2-0646 | GH2-0646_stalker/body_m_stalker_{atlas,mask}.png | top 0.997/0.765/1.186 | сталкер, нашивка accent; Own/Wild |
| GH2-0647 | GH2-0647_metro/body_m_metro_{atlas,mask}.png | top 0.997/0.773/1.186 | метро, светлые пуговицы slot=0; Own/Scientists |
| GH2-0648 | GH2-0648_cult_weaver/body_m_weaver_{atlas,mask}.png | top 0.996/0.781/1.185 | куль-ткач, медные пластинки slot=0; Cultists |
| GH2-0649 | GH2-0649_wild_sweater/body_m_rags_{atlas,mask}.png | top 0.995/0.787/1.178 | дикий свитер, заплатки slot=0; Wild |
| GH2-0650 | GH2-0650_stoker/body_m_stoker_{atlas,mask}.png | top 0.997/0.771/1.188 | кочегар, копоть slot=0; Own/Wild |
| GH2-0651 | GH2-0651_f_archivist/body_f_archivist_{atlas,mask}.png | top 0.995/0.758/1.188 | ж-архив, нарукавники slot=0; Scientists/Own |
| GH2-0652 | GH2-0652_f_surgeon/body_f_surgeon_{atlas,mask}.png | top 0.997/0.740/1.182 | ж-хирург; Scientists |
| GH2-0653 | GH2-0653_f_bazaar/body_f_bazaar_{atlas,mask}.png | top 0.996/0.837/1.185 | ж-базар, фартук slot=0; Own/Wild |
| GH2-0654 | GH2-0654_f_lift/body_f_lift_{atlas,mask}.png | top 1.001/0.795/1.043 | ж-лифт, красная повязка accent; Own/Scientists |
| GH2-0655 | GH2-0655_f_rags/body_f_rags_{atlas,mask}.png | top 0.996/0.783/1.185 | ж-тряпки, обмотки slot=0; Wild |

Патчи (L1 вливает руками, запертые CSV не тронуты):
- `Docs/staged/2d_outfits/looks.patch.csv` — 15 строк outfit в `assets/models/looks.csv` (px_per_m 149 м / 132 ж).
- `Docs/staged/2d_outfits/look_rules.patch.csv` — 24 правила, ТОЛЬКО Scientists/Cultists/Wild/Own; Citizens/Liquidators не тронуты (пин §3 соблюдён).
- `Docs/staged/2d_outfits/PROVENANCE_HUMANS.patch.csv` — 15 строк, sha256 атласа и маски каждой пары.
- `Docs/staged/2d_outfits/fabrics_manifest.json` — калибровка 16 сшивок Nano Banana (ratio_mean ≈ 1.0, диапазоны в допуске), происхождение каждого квадранта.

VERIFIED: 30 PNG (15 атлас + 15 масок) 256×256 RGB; маска R=slot·16 (соответствие `ingest_body_glb.py::save_atlas_and_mask`); программная растеризация совпадает по раскладке с действующим `body_m_labcoat_atlas.png` (сверено визуально); body_atlas.ktx2 не тронут (141+15=156 ≤ 255 — запас подтверждён, вливание через `gen_mesh_pack.py` на приёмке L1).

NOTES:
- Blender в песочнице нет — gbuf-пайплайн `ingest_body_glb.py` заменён программной растеризацией тех же UV-треугольников тех же GLB; атласы идти в игру будут при условии, что L1 вольёт их вместе с патчем looks.csv и прогонит `gen_mesh_pack.py`. Отклонение от эталонного пути помечено для приёмки.
- Градиент отклонений не найден; core не тронут, `tools/`, `data/*.csv`, `assets/` не правлены (STAGED-ONLY соблюдён).
- Отчёт одного прогоном: раскраска детерминирована сидами; перегенерация возможна скриптом слота (в /home/user/work, вне дерева — по §YOUR SCRATCH IS NOT PROJECT STATE).
