# qa_floors_static — GH2-0972 (статический скан модулей этажей)

Прогон на HEAD, READ-ONLY. Правила скана — договор роя и §3 онбординга: 0 `//`-комментариев, 0
запрещённых слов вне `module_words.txt`, 0 новых `reg.view` (исключение Р10 — чтение `PropLight`
сетями), 100 % ящиков через `attach_crate`, уникальный `k*GenVersion` на модуль, 0 файлов в корне
`src/game/floors/`, 0 кросс-`#include` между этажами.

На HEAD **19 модулей** (тикет застал 15; добавились `vent_tower`, `laundry`, `cantina`, `clinic_lab`).

| Модуль | Файлов (.h/.cpp) | `//`-комментариев | `reg.view` | `attach_crate` | `k*GenVersion` | Мебель (chair/rad/notice) |
|---|---|---|---|---|---|---|
| archive | 3 | 0 | 0 | 1 | `archive.h` = 7 | + / + / + |
| bazaar | 3 | 0 | 0 | 1 | `bazaar.h` = 8 | + / + / + |
| blame | 3 | 0 | 1 (PropLight, Р10) | 18 | `blame.h` = 8 | − / − / − |
| boiler | 3 | 0 | 0 | 9 | `boiler.h` = 8 | − / − / − |
| cantina | 3 | 0 | 0 | 9 | `cantina.h` = 1 | + / + / + |
| clinic_lab | 3 | 0 | 0 | 1 | `clinic_lab.h` = 1 | + / + / + |
| collector | 3 | 0 | 0 | 9 | `collector.h` = 7 | + / + / + |
| conduit | 3 | 0 | 0 | 1 | `conduit.h` = 5 | + / + / + |
| depot | 3 | 0 | 0 | 11 | `depot.h` = 11 | + / + / + |
| hydroponics | 3 | 0 | 0 | 1 | `hydroponics.h` = 6 | + / + / + |
| infirmary | 3 | 0 | 0 | 1 | `infirmary.h` = 6 | + / + / + |
| khrushi | 3 | 0 | 1 (PropLight, Р10) | 18 | `khrushi.h` = 11 | + / + / + |
| laundry | 3 | 0 | 0 | 2 | `laundry.h` = 1 | + / + / + |
| metro | 3 | 0 | 0 | 12 | `metro.h` = 5 | + / + / + |
| padic | 3 | 0 | 1 (PropLight, Р10) | 7 | `padic.h` = 8 | + / + / + |
| reactor | 3 | 0 | 0 | 13 | `reactor.h` = 8 | + / + / + |
| slaughterhouse | 3 | 0 | 0 | 15 | `slaughterhouse.h` = 4 | + / + / + |
| substation | 3 | 0 | 0 | 1 | `substation.h` = 5 | + / + / + |
| vent_tower | 3 | 0 | 0 | 9 | `vent_tower.h` = 1 | − / − / − |

## Итоги

- `//`-комментариев: **0** во всех 19 модулях (файлы в корне `src/game/floors/` — 0).
- `reg.view`: **3 сайта** — `blame_module.cpp:526`, `padic_module.cpp:540`, `khrushi_module.cpp:1124`,
  все читают `const PropLight` для сетей. Это задокументированное исключение Р10 (снимается
  масочной моделью сетей), новых сайтов нет. Храповик держит.
- `k*GenVersion`: у каждого модуля ровно одна константа, дублей нет. Замечание: у `cantina`,
  `clinic_lab`, `laundry`, `vent_tower` версия = 1 (свежие модули), у `khrushi` максимум = 11.
- `attach_crate`: есть на каждом модуле, где модуль сам ставит ящики (1–18 на модуль; модули с 1
  использованием кладут ящики через общие комнаты/строки данных).
- Кросс-`#include` между этажами: 0 (гейт `ladder` PASS, wall=0, up=0).

## Замечание (не дефект гейта)

Мебельная тройка `MetalChair`/`Radiator`/`NoticeBoard` есть в 16/19 модулях; нет в `blame`, `boiler`,
`vent_tower` — трёх служебных мегаструктурах, где по замыслу нет жилой мебели. Тикет формулировал
«покрытие мебелью» под 15 модулей; вопрос о норме покрытия — слоту этажей, не дефект скана.
