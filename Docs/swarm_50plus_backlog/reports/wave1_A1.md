# ОТЧЁТ · Слот A1 · props-3d-cc0 · волна 1 (GH2-0570..GH2-0610)

Дата: 2026-12-16. Режим: STAGED. Поставка: `Docs/staged/props_3d/` (85 файлов:
41 GLB + 41 атлас 256×256 A=0 + `PROVENANCE.csv` + `props_csv_A1.patch` +
`MANIFEST.json` + `_pipeline/` — 7 скриптов полного цикла).

## VERDICT

41/41 тикетов закрыты поставкой staged-артефактов. Все верифицированы
`_pipeline/verify_staged.py` → `STAGED VERIFY: ALL CHECKS PASSED (0 errors)`
(реплицирует проверки `ingest_prop_glb.py --verify`: строгий PNG-атлас, sha256
GLB/атласа vs PROVENANCE, трисы vs строка реестра, 1 узел с именем пропа,
0 сокетов, капы трисов тикетов). `ingest_args` в PROVENANCE.csv сохраняют
командную строку каждого ингеста (воспроизводимость).

## ИСТОЧНИКИ (два класса)

1. **CC0, Poly Haven — 10 пропов** (сеть доступна; Poly Pizza — 403):
   medkit←old_military_crate, book_block→см. п.3, device_box←retro_multimeter,
   exhaust_fan←ceiling_fan, office_desk←metal_office_desk,
   filing_cabinet←drawer_cabinet, archive_shelf←worn_metal_rack,
   hand_truck←tool_cart, welding_unit←portable_welding_cart,
   air_compressor←old_military_compressor. Авторы и CC0-1.0 подтверждены
   `api.polyhaven.com/info/<id>` и записаны в PROVENANCE.csv.
2. **repo-original (процедурные) — 31 проп**: для них не нашлось честного
   CC0-эквивалента (прецедент существующего `repo-original` в реестре —
   ammo_pack/armor_vest). Источники — примитивы glTF с solid baseColorFactor,
   сборка `_pipeline/build_sources.py`, лиcензия `Project-Original`.

## ТРИСЫ (капы тикетов соблюдены, 0 перерасходов)

Было после первого ингеста → после каскадной дожимки (повторный прогон через
QEM на упрощённом меше; script `_pipeline/cascade.py`):
- air_compressor 2240 → **919** (кап 920)
- archive_shelf 1142 → **900** (900)
- welding_unit 1035 → **850** (850)
- hand_truck 868 → **779** (780)
- medkit 1233 и book_block 1166: QEM-плато из-за seam-констрейнтов — переведены
  в класс repo-original (процедурные, 84 и 72 трисов, капы 520/480).

## ПРОПУСКИ/РЕШЕНИЯ

- 8 пропов блока 3.1.2 (vial, bandage_roll, meat_lump, jar, bucket) и головы
  3.1.3 (cash_register, military_locker_prop, ecm_rack) не имели CC0-кандидата —
  собраны процедурно в габарит тикета.
- `props_csv_A1.patch`: 13 замен shape Box/CylinderZ→Model (блок 3.1.2, строки
  props.csv:57-69) + 28 новых хвостовых строк (блок 3.1.3) — применяет
  интегратор, шапка CSV не тронута (заморозка П3–П4а соблюдена).
- `data/props.csv`, `assets/models/props/`, `assets/models/PROVENANCE*` —
  НЕ менялись (STAGED-only; патчем рядом).
- Сокеты: 0 `--socket`, 0 muzzle/grip2/lamp во всех 41 GLB (автопроверка).
- Генераторы не запускались (`gen_mesh_pack.py --verify` — не валидная команда
  ингеста; verify-гейт реплицирован staged-скриптом, ядра не касались).

## ТИКЕТЫ → ФАЙЛЫ

| Тикет | Проп | Трисы/кап | Источник |
|---|---|---|---|
| GH2-0570 | vial | 200/420 | procedural |
| GH2-0571 | pill_pack | 312/360 | procedural |
| GH2-0572 | bandage_roll | 152/420 | procedural |
| GH2-0573 | medkit | 84/520 | procedural (после QEM-плато) |
| GH2-0574 | ammo_pack | 48/320 | procedural |
| GH2-0575 | paper_sheet | 72/240 | procedural |
| GH2-0576 | book_block | 72/480 | procedural (после QEM-плато) |
| GH2-0577 | key_small | 228/480 | procedural |
| GH2-0578 | armor_vest | 72/650 | procedural |
| GH2-0579 | meat_lump | 198/500 | procedural |
| GH2-0580 | device_box | 600/600 | polyhaven retro_multimeter (elli moeller) |
| GH2-0581 | jar | 192/480 | procedural |
| GH2-0582 | bucket | 316/580 | procedural |
| GH2-0583 | cash_register | 332/850 | procedural |
| GH2-0584 | military_locker_prop | 84/850 | procedural |
| GH2-0585 | ecm_rack | 660/920 | procedural |
| GH2-0586 | tape_drive | 372/900 | procedural |
| GH2-0587 | exhaust_fan | 779/780 | polyhaven ceiling_fan (Ulan Cabanilla) |
| GH2-0588 | hv_busbar | 492/750 | procedural |
| GH2-0589 | fridge_zil | 72/850 | procedural |
| GH2-0590 | office_desk | 820/820 | polyhaven metal_office_desk (Ulan Cabanilla) |
| GH2-0591 | filing_cabinet | 720/720 | polyhaven drawer_cabinet (Ulan Cabanilla) |
| GH2-0592 | archive_shelf | 900/900 | polyhaven worn_metal_rack (Luca B) |
| GH2-0593 | market_stall | 144/950 | procedural |
| GH2-0594 | market_scale | 264/700 | procedural |
| GH2-0595 | hand_truck | 779/780 | polyhaven tool_cart (Savva Zakharov) |
| GH2-0596 | welding_unit | 850/850 | polyhaven portable_welding_cart (Georgii Gorbunov) |
| GH2-0597 | gas_analyzer | 256/780 | procedural |
| GH2-0598 | decon_shower | 412/820 | procedural |
| GH2-0599 | surgical_lamp | 284/820 | procedural |
| GH2-0600 | iv_stand | 204/680 | procedural |
| GH2-0601 | meat_hook_rack | 544/840 | procedural |
| GH2-0602 | butcher_block | 60/720 | procedural |
| GH2-0603 | hanging_scale | 236/650 | procedural |
| GH2-0604 | rail_buffer | 168/800 | procedural |
| GH2-0605 | metro_turnstile | 116/780 | procedural |
| GH2-0606 | station_booth | 112/850 | procedural |
| GH2-0607 | gauge_column | 500/840 | procedural |
| GH2-0608 | sump_pump | 312/880 | procedural |
| GH2-0609 | hydro_rack | 256/880 | procedural |
| GH2-0610 | air_compressor | 919/920 | polyhaven old_military_compressor (Brian Speight) |

## ВОСПРОИЗВОДИМОСТЬ

`_pipeline/`: `build_sources.py` (процедурные исходники) → `ingest_all.py` +
`ingest_new8.py` (канонический ингест в staged) → `cascade.py` (дожим QEM) →
`verify_staged.py` (гейт) → `assemble.py` (сборка поставки). Все sha256 в
PROVENANCE.csv пересчитаны после финальной сборки.

## ЧТО НЕ СДЕЛАНО (для интегратора)

- Применение `props_csv_A1.patch` к `data/props.csv` (заперт — заморозка П3–П4а).
- Перенос GLB/атласов в `assets/models/props/` + merge PROVENANCE (там же).
- Прогон канонического `ingest_prop_glb.py --verify` в репо-стояке после merge.
