# QV · ВЫБОРОЧНЫЙ АУДИТ ВЕРДИКТОВ ALREADY_DONE/DONE (волна 1-2, слот QV)

Слот: QV (READ-ONLY QA) · Дата: 2026-12-16 · База аудита: `origin/main` @ `a7826d0`.
Метод: независимая перепроверка — `git cat-file -t <sha>`, `git show origin/main:<file>` (и
`git show <sha>[:<file>]` для «ДО»), пересчёт DoD-чисел из строк тикетов shard-файлов.
Правок `src/` и `data/` нет; правка единственная — этот отчёт.

## Методика выборки

Популяция: отчёты `Docs/swarm_50plus_backlog/reports/*.md` с вердиктами
ALREADY_DONE/DONE и ссылками `[файл:строка]`/sha — 12 файлов, ~100 вердиктов.
Выборка: **25 вердиктов**, стратифицированно пропорционально по файлам, минимум 2 на файл
(исключение: `GH2-0301_0310_quests_rfc.md` и `wave1_Q4.md` содержат по 1 вердикту DONE/ALREADY_DONE
— взяты оба единственных). `wave2_W2D6.md` вердиктов ALREADY_DONE не содержит (единственный тикет —
TICKET_CONFLICTS_CORE_WALL, прямо НЕ ALREADY_DONE) — в выборку не входит.
«ДО»-числа проверялись по дереву указанного sha, «ПОСЛЕ» — по `origin/main`.

## Сводная таблица аудита

| # | Вердикт (отчёт) | CHECK | RESULT | EVIDENCE |
|---|---|---|---|---|
| 1 | GH2-0301 DONE (`GH2-0301_0310_quests_rfc.md`) | sha/схема/числа: quests.csv = 1 строка `fetch_need,need,has_wanted,45,35`; чеклист валидных ключей | **PASS** | `git show origin/main:data/quests.csv` — ровно 1 строка данных с заявленными полями; шапка `id,source,success,xp,bonus,note` не тронута |
| 2 | GH2-0437 ALREADY_DONE (`GH2-0436_0445_conditions_slot.md`, без sha) | [data/conditions.csv:31] содержит `samosbor_active` | **PASS** | `origin/main:data/conditions.csv:31` = `samosbor_active,samosbor:self:active:1,…` — точное совпадение |
| 3 | GH2-0444 DONE `758e261` (там же) | items.csv:483-485 = 3 Дара Шва; условия `wearing_*` в conditions | **PASS** | `origin/main:data/items.csv:483-485` = `seam_heart_clamp`/`veretar_lens`/`copper_anchor_belt`; `conditions.csv:114-116` = три `wearing_*`; `758e261` существует (`git cat-file -t` = commit) |
| 4 | GH2-0372..0375 ALREADY_DONE `b28087b` (`wave1_D1.md`) | [loot_profiles.csv:138-141]; w_wear 80/50/55/65 | **PASS** | `origin/main:…:138-141` = liquidators/cultists/scientists/wild_bazaar; w_wear по CSV = 80/50/55/65 — бит-в-бит |
| 5 | GH2-0376..0380 ALREADY_DONE `b28087b` (там же) | [:127-131]; budget 95/310/105/135/280 | **PASS** | строки infirmary на месте; budget_pct = 95/310/105/135/280 — совпало |
| 6 | GH2-0396..0400 ALREADY_DONE `b28087b` (там же) | DoD «75/75»; в отчёте «159 строк, из них 30 с парой faction+module» | **FAIL** | Вердикт верен (75/75 пар реально есть), но опорное число отчёта ложно: фактический счёт пар faction+module на `b28087b`, `856e88a` и HEAD = **75**, а не 30. Детальный repro ниже |
| 7 | GH2-0401 ALREADY_DONE `e973077`+`b28087b` (там же) | [:124] budget 920 → 2900 | **PASS** | `e973077:data/loot_profiles.csv` → `crate_reactor_core_safe,,,920`; `origin/main:…:124` → `,,,2900` |
| 8 | GH2-0402 ALREADY_DONE `d29ce20`/`b28087b` (там же) | caisson 380→1100 [:114]; airlock 680→1600 [:115] | **PASS** | `d29ce20^` = 380, HEAD:114 = 1100; `b28087b^` = 680, HEAD:115 = 1600 |
| 9 | GH2-0403 ALREADY_DONE `b28087b`+`e973077` (там же) | budget 240→650/290→420/380→900/250→280; w_note 150→300/140→220/180→300/190→260; w_tool 240/340/360/240 | **PASS** | `e973077^` = 240/290/380/250 (ДО); HEAD = 650/420/900/280; w_note на HEAD = 300/220/300/260; w_tool = 240/340/360/240 — все 13 чисел совпали |
| 10 | GH2-0404 DONE `8a1e613` (там же) | crate_military ДО medicine 120/drink 100 → ПОСЛЕ 200/0 | **PASS** | `8a1e613^:…` w_medicine=120, w_drink=100; `8a1e613:…` = 200 и 0; тикет действительно был живой (первая правка строки) |
| 11 | GH2-0347..0350 ALREADY_DONE `4d27713` (`wave1_D2.md`) | [speech_lines.csv:909/921/933/945] COMBAT × 4 фракции | **PASS** | `origin/main:…:909`=COMBAT,LIQUIDATORS; :921=COMBAT,CULTISTS; :933=COMBAT,SCIENTISTS; :945=COMBAT,WILD |
| 12 | GH2-0351..0354 ALREADY_DONE `44ec6a5` (там же) | [:953/968/970/1057] FOG/AFTER | **PASS** | :953=FOG,CITIZENS; :968=FOG,CULTISTS; :970=FOG,WILD; :1057=AFTER,WILD — все четыре |
| 13 | GH2-0355..0359 `6cac50e` / GH2-0360..0366 `28acd0f` (там же) | [:1066] AMBIENT,CITIZENS; [:1162] SOCIAL,CITIZENS | **PASS** | обе строки подтверждены; `6cac50e`, `28acd0f` существуют |
| 14 | GH2-0367 ALREADY_DONE `8b5c9a8` (там же) | DoD: 0 реплик > 140 байт UTF-8 | **PASS** | независимый пересчёт по `origin/main` CSV: 1214 строк данных, max `text_ru` = **139 байт**, нарушений 0 |
| 15 | GH2-0368/0370 ALREADY_DONE `8b5c9a8` (там же) | DoD: 0 дублей; матрица 8×5, min ячейка ≥ 12 | **PASS** | пересчёт: 0 точных и 0 регистронезависимых дублей; min ячейка матрицы ситуаций×5 фракций (без ANY) = **12** (FEAR/CULTISTS) — порог выполнен |
| 16 | GH2-0467 DONE (`wave1_D5.md`) | «кв. NNN» на борде: 2 → 0 | **PASS** | `b1cb5ca^` содержит ровно 2 `кв. 305`; `origin/main` — `grep -c 'кв\. [0-9]'` = **0** |
| 17 | GH2-0469 ALREADY_DONE `bb5fbd3` (там же) | [#1 Ствол ≥ 4 ОП-тредов]; [board:94/100/103/141/143] | **PASS** | все 5 строк на HEAD — ОП-треды (parent_id=0) СТВОЛ-1: 8560:94, 8710:100, 8713:103, 8757:141, 8759:143; счёт ОП по этажу 1 = 5 ≥ 4 |
| 18 | GH2-0470 ALREADY_DONE `bb5fbd3` (там же) | [#14 ≥ 5]; [board:23/97/105/107/157] | **PASS** | 8304:23, 8563:97, 8716:105, 8719:107, 8773:157 — подтверждены; ОП по этажу 14 = 5 |
| 19 | GH2-0472 ALREADY_DONE `bb5fbd3` (там же) | [#-1 ≥ 5]; [board:26/89/113/149/151] | **PASS** | 8307:26, 8555:89, 8728:113, 8765:149, 8767:151 — подтверждены; ОП по этажу -1 = 5 |
| 20 | GH2-0148 ALREADY_DONE `5e5f318` (`wave1_F6.md`) | [bazaar_gen.cpp:446-545] лавки-перегородки | **PASS** | `origin/main:…:446-460` — цикл 4 стороны × 4 слота, стены wood/shop_shutter/painted_wood; диапазон накрывает штампование |
| 21 | GH2-0149 ALREADY_DONE `d5c95ec` (там же) | [bazaar_module.cpp:101-135, 283-294] маяки 4 лифтов | **PASS** | :283 `ti==0\|\|ti==4`, :284 `beacon[4]={lRed,lCyan,lSodium,lBulb}`, четверки по обоим колодцам; hub-цикл с :101 |
| 22 | GH2-0151 ALREADY_DONE `3b2fcd1` (там же) | room_declare 58 вызовов; module = 919 строк (DoD ≥ 850); терминалы | **PASS** | `wc -l` bazaar_module.cpp на HEAD = **919**; 4 хаба×3 (:909-911) + 2 колодца×5 ярусов×4 (:913-926) + 6 одиночных (:928-933) = 58; `interact_row("terminal")` — 2 узла (:93, :217) |
| 23 | GH2-0150 ALREADY_DONE `4c84963`/`4af4f7a` (там же) | [bazaar_gen.cpp:667-697] S1-замурованный, [:699-714] S2-кладовка rust/tin | **PASS** | оба диапазона на HEAD содержат заявленное (S1-стены, S2 `m.rust`/`m.tin` с проплавленной щелью) |
| 24 | RT-11 ALREADY_DONE `a242e0e` (`wave1_Q3.md`) | [app_ui_dispatch.cpp:262-283] format_slot_meta; вызовы :1745/:1827 | **PASS*** | :262-283 на HEAD точны; вызовы :1745/:1827 верны на `1019165` (коммит отчёта), на HEAD сместились на :1768/:1853 (263 коммита спустя) — дрейф, не ошибка |
| 25 | RT-10 ALREADY_DONE (`wave1_Q3.md`) | пейсер fpsCap [app_render_frame.cpp:86-89] | **PASS** | `origin/main:…:86-89` — `pace_frame_to_cap` по `ui_runtime_config().fpsCap` (SDL_DelayNS) — точно |

Дополнительно (сверх выборки, для полноты по файлам S1/S3/S4/Q4 — проверено тем же методом,
без права на ошибку выборки):
- **S1 GH2-0752/0753**: [conduit_module.cpp:91, :245] lab_bench — точное совпадение; текст досье
  «…Лаборатория, Токарка, Верстак, Койки, спецсхроны.» на HEAD (:1239); [collector_module.cpp:44]
  `kCoAcidSumps` — PASS.
- **S3 GH2-0816/0821/0822**: [eye_medium.glsl:47-56], [volumetric_fog.glsl:67-75 и :188-216] —
  частоты 3.1/1.7 рад/с, safeNoFlicker-возврат, хук GIGA_BOUNCE_OCCLUDER (occBudget=3) — PASS.
- **S4 GH2-0848/0849/0853/0854/0855**: [vk_renderer.cpp:698,728,963] фенсы/submit — PASS;
  `git grep vkQueueWaitIdle -- src/render/` на HEAD = 0; [material_textures.cpp:596-624],
  [raymarch_pass.cpp:30-31] static_assert'ы, [gpu_timer.cpp:13-21], [screenshot.cpp:86] — PASS.
- **Q4 GH2-0998 `b51bc83`**: [CMakeLists.txt:304] GLOB_RECURSE, [ladder_rungs.txt:89-92] 4 строки
  programs/*, [check_csv_columns.cmake:165-169] 5 program_*.csv, 0 ответов диалогов к 4 программам —
  всё на HEAD сходится; RFC-25: маркеров конфликта в program_table.h/program_modules.h на HEAD = 0 — PASS.
- **GH2-0436/0445 арифметика**: на базе аудита `758e261^` — 109 строк данных (110 − шапка); после
  слота 115 строк данных (116 − шапка), прирост ровно 6 (2+3+1) — «unused == 6» сходится — PASS.
- **sha-существование**: все 30 затронутых выборкой sha (`b28087b e973077 d29ce20 4d27713 44ec6a5
  6cac50e 28acd0f 8b5c9a8 78d7fa1 758e261 bb5fbd3 5e5f318 d5c95ec 3b2fcd1 4af4f7a 4c84963 a242e0e
  b51bc83 857b633 61792da 5af1933 b1af27d 871aab4 ea1d33f 53a7931 856e88a fc0f752 8a1e613 1019165
  faee49a`) — `git cat-file -t` = commit, ни одного фантома.

## Общий процент схождений

**24 из 25 проверок выборки — PASS = 96 % сходимость.**
PASS* (дрейф строк на HEAD при валидности на sha эпохи отчёта) — 1 проверка (№24, частично);
учтена как PASS с оговоркой. FAIL — 1 (№6). Расхождений вердикта с реальностью (фантомных
ALREADY_DONE) не обнаружено: единственный FAIL — ошибка в опорном числе отчёта, а не ложный вердикт.

## FAIL-случаи детально

### №6 — `wave1_D1.md`, GH2-0396..0400: опорное число «30 с парой faction+module» не сходится

- **Заявлено:** «Счёт фракционных профилей на HEAD: **30/30** (5 фракций × 6 модулей: Bazaar,
  Infirmary, Metro, Reactor, Slaughterhouse, Substation) — цель «75/75» закрыта полнотой матрицы
  фракция×модуль, подтверждаю счётом генерата: 159 строк, из них **30** с парой faction+module».
- **Фактически:** пар faction+module в `data/loot_profiles.csv` — **75** (5 фракций × 15 модулей),
  на всех трёх срезах: `b28087b` (sha доказательства), `856e88a` (заявленная база отчёта) и текущий
  `origin/main`. Число «159 строк» верно; «30 с парой» — нет.
- **Repro:**
  ```bash
  git show b28087b:data/loot_profiles.csv | python3 -c "
  import csv,sys
  rows=list(csv.reader(sys.stdin))
  data=[r for r in rows[1:] if r and r[0].strip()]
  pairs=[r for r in data if len(r)>2 and r[1].strip() and r[2].strip()]
  print(len(data), len(pairs))   # -> 159 75  (отчёт утверждает 30)
  "
  ```
- **Оценка тяжести:** низкая. Сам вердикт ALREADY_DONE корректен и даже занижен: фактическое
  покрытие 75/75 ≥ DoD «все 75/75». Ошибка — в арифметике подтверждения (счётчик пар), вероятно
  перепутан матричный подсчёт «5×6» конкретных шести модулей из DoD-строки с полным числом пар.
  Вердикт пересмотра не требует; число в отчёте стоит поправить ведущему сводно.

## Оговорка о дрейфе строк (PASS*)

Отчёт `wave1_Q3.md` ссылается на строки `app_ui_dispatch.cpp` в системе координат коммита `1019165`
(его собственный коммит, в main). На текущем `origin/main` файл уехал на ~20-26 строк вперёд
(263 коммита): вызовы `format_slot_meta` :1745/:1827 → :1768/:1853, «запись: %s» :2011 → :2040,
«СЕКТОРА СТОЯКА» :1390 → :1410. Все утверждения проверены и верны на `1019165` — это нормальный
дрейф, не фабрикация; при следующей ревизии отчётов Q3 ссылки стоит перепривязать к HEAD.

## Вывод

Механизм вердиктов ALREADY_DONE работает честно: sha живы, `[файл:строка]` попадают в заявленное,
DoD-числа пересчитываются. 96 % безупречных схождений, 1 числовая ошибка подтверждения без влияния
на вердикт, 0 фантомных закрытий. Правок `src/` и `data/` нет (READ-ONLY соблюдён).
