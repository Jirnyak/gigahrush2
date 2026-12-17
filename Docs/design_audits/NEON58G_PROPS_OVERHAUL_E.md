# NEON-58G: Переработка 6 видимых предметных 3D-моделей (Волна 6G)

В Волне 6G переработаны шесть крупных и заметных на каждом этаже моделей в `assets/models/props/`: стойка `ecm_rack`, корпус `terminal`, настенные таблички `sign_danger_6000v` и `sign_quarantine`, промышленный вентилятор `exhaust_fan` и органический сгусток `psi_clot`. Зоны Волн 6A/6B/6D/6E, `data/props.csv`, `assets/models/props/PROVENANCE.csv` и `tools/gen_mesh_pack.py` не тронуты: провенанс и общую перегенерацию выполнит L1.

## Таблица ДО → ПОСЛЕ и контроль контракта

Все шесть моделей прошли `gen_mesh_pack.prop_model()`, `gen_mesh_pack.read_png()` и прямую сверку с `git show HEAD:assets/models/props/<id>.glb`. Смещение центра равно `0.0000 мм`, отклонение габаритов не превышает `0.010 мм`, в каждом файле ровно один узел `<id>` без transform, все атласы сохранены как `256×256` RGBA с `A=0`.

| Предмет (`id`) | Треугольники ДО → ПОСЛЕ | Габарит glTF (м) | Погрешность габарита / центра vs HEAD | Средний RGB и яркость `p05..p95` | Геометрия и развёртка |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `ecm_rack` | `552 → 1900` | `0.7800 × 1.7284 × 0.7312` | `0.010 мм / 0.000 мм` | `[73.2, 79.2, 79.3]`, `0.09..0.62` | Советская стойка ЕС ЭВМ с цоколем, фасками корпуса, углублённой нишей с двумя 3D-бобинами магнитной ленты и головками, 10 тумблерами, лампами, объёмными жалюзи и шильдиком «ЕС-1045 ГОСТ» |
| `terminal` | `610 → 1096` | `0.4800 × 1.3800 × 0.8800` | `0.000 мм / 0.000 мм` | `[62.9, 66.1, 53.0]`, `0.07..0.67` | Оригинальный атлас экрана «ХРУЩНЕТ // ГОТОВ» и клавиатуры сохранён 1:1; рубленый корпус заменён на стойку с фасками, козырьком ЭЛТ, наклонной клавиатурной полкой, 3D-кнопками, поворотной ручкой, жалюзи и разъёмами сзади |
| `sign_danger_6000v` | `172 → 804` | `0.0400 × 0.3600 × 0.5000` | `0.000 мм / 0.000 мм` | `[132.6, 107.6, 53.5]`, `0.18..0.69` | Двусторонняя эмалевая табличка со скруглённым загнутым бортом, 8 угловыми заклёпками, 4 крепёжными скобами с болтами и однопроходным Cycles AO поверх чёткой надписи «ОПАСНО 6000 В» |
| `sign_quarantine` | `172 → 804` | `0.0400 × 0.3400 × 0.5600` | `0.000 мм / 0.000 мм` | `[157.7, 142.2, 116.2]`, `0.24..0.74` | Двусторонняя эмалевая табличка стандарта `sign_biohazard` с загнутым бортом, 8 заклёпками, 4 крепёжными скобами с болтами и однопроходным Cycles AO поверх плаката «САНЧАСТЬ / УБЕЖИЩЕ ГО» |
| `exhaust_fan` | `480 → 1720` | `0.9337 × 0.9337 × 0.3600` | `0.002 мм / 0.000 мм` | `[75.5, 74.3, 61.4]`, `0.09..0.47` | Промышленный вентилятор ВО-06 с фланцевой плитой, 8 болтами, цилиндрическим кожухом, 6 изогнутыми лопастями на статоре, защитной решёткой, клеммной коробкой и трафаретом «ВО-06 ОПАСНО» |
| `psi_clot` | `480 → 960` | `0.1200 × 0.0936 × 0.1079` | `0.010 мм / 0.000 мм` | `[69.5, 40.4, 49.9]`, `0.09..0.39` | Органический ганглиозный сгусток Самосбора со сглаженными мозговыми складками, пятью обвивающими сосудистыми отростками и запечённым Cycles AO |

## Визуальная проверка через слепого критика

Контрольная 3×2 превью-сетка отрендерена в Cycles поверх финальных `.glb` и `256×256` атласов (`scratch/wave6g_work/wave6g_preview_grid.png`) и трижды проверена слепым `flash`-критиком:
1. На первом прогоне прошли `terminal`, `sign_danger_6000v` и `sign_quarantine`. Критик поймал три дефекта: скрытый шильдик на `ecm_rack`, обрезанный внизу трафарет `exhaust_fan` и угловатые треугольники после децимации на `psi_clot`.
2. После перестройки `psi_clot` (сглаженная сфера без децимации) прошёл проверку, но критик выявил низкую плотность текселей на шильдиках `ecm_rack` и `exhaust_fan` при обычной авто-развёртке.
3. Под оба шильдика выделена отдельная верхняя UV-полоса `246×47` пикселей, заменена текстура фланца вентилятора без полос, а после финального замечания разведён пробел между «ВО-06» и «ОПАСНО». Итог проверки: `6/6 PASS`.

## Строки для слияния в `assets/models/props/PROVENANCE.csv`

```csv
ecm_rack,repo-blender,ecm_rack_es1045_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1900,256x256,bd9420ef7aae2e2c7f779fef79e205e007c471c63677103d8971b89d0845843e,bd66203405fce391f7765a1b6525f6e1dc9ffb552d5058e29446454ebaaa83b2,scratch/build_wave6g_props.py,wave6g_cycles_ao,cycles_ao_24s_512to256_banner_a0
terminal,repo-blender,terminal_chassis_v2,blender52+terminal_atlas_patch,Project-Original,GigaHrush2 (Blender 5.2 + NEON-27 screen),1096,256x256,394eb09b5449b0737e9305d806e329564dd8d67914b1c827430f22237c6a6b7b,7735ac9932df20026a8c14f28826644c13385682d6ba26c6ef93962468a916de,scratch/build_wave6g_props.py,wave6g_direct_uv,direct_uv_preserve_crt_1to1_a0
sign_danger_6000v,repo-blender,sign_danger_6000v_framed_v2,blender52+polyhaven_rusty_metal_03,CC0-1.0+Project-Original,GigaHrush2 (Blender 5.2 + Soviet GOST),804,256x256,28d14645a28525f73cf98953241c488ef71bf8317c4da86e8d0c13919f1b9d72,adda32afd83776fd6641f7972adae4c2998a46594722a99e6007ff293e5f6b9c,scratch/build_wave6g_props.py,wave6g_cycles_ao,framed_brackets_rivets_cycles_ao_a0
sign_quarantine,repo-blender,sign_quarantine_framed_v2,blender52+nano_banana_sanchast,CC0-1.0+Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),804,256x256,1322c45cc322bc8dae1ce48c44f3329f7c9c81b30accd9be678543ea79e257bc,f95832ccabde7f6dc711cd6b84309c214a9deb2cd75f3a37fbb4feca7404fad6,scratch/build_wave6g_props.py,wave6g_cycles_ao,framed_brackets_rivets_cycles_ao_a0
exhaust_fan,repo-blender,exhaust_fan_vo06_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1720,256x256,fdc71965704efc6b9d414132692657e728ebd826f263d80e0a4c16ddfb91a597,0b543b0903c37da21342131d68735470ec11c3d5bdb30efd61ed8cf5a88376b7,scratch/build_wave6g_props.py,wave6g_cycles_ao,cycles_ao_24s_512to256_banner_a0
psi_clot,repo-blender,psi_clot_ganglion_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),960,256x256,b6740fd43de3ee783e360271c4d9a66b4c6e372fb5dce4c256b8349421e096d9,64b538d32c3f4e72a33a34fbb3aaa038882f052dedebbe1ed20ce7f7a95c4bda,scratch/build_wave6g_props.py,wave6g_cycles_ao,cycles_ao_24s_512to256_smooth_a0
```
