# RFC 14 (GH2-0989): цикл Самосбора — фаз четыре, «Seal» не фаза, а флаг внутри Active; гермозащита комнаты требует закрыть все двери, кроме лифтовых створок; события сирен изданы не там, где шина

- **Тикет:** GH2-0989 (T3-HARD, READ-ONLY)
- **Слот:** Q6, волна 1
- **Статус:** RFC оформлен, ядро не правилось (READ-ONLY)
- **HEAD на момент замера:** `f75a707` (после RFC 13)

## 1. Тезис

Цикл Самосбора — расписание волн на слот этажа, фазы `Idle → Warning → Active → Aftermath → Idle` (`src/game/samosbor.cpp:229-234, 262-282`). «Seal» в тикете назван фазой — по коду это **флаг внутри Active** (`st.sealed`, `samosbor.cpp:341-344`), честное исправление фактуры. Гермозащита (`room_hermetic_sealed`) требует закрыть все двери комнаты с тегом `kRoomTagHermetic`, **кроме механизированных створок** — лифтовый проём не рушит печать. Событий сирен в шине (`EventBus`) нет: переходы видны только флагам `SamosborTransition`, из потребителей — туман-спавн (`mob_spawn.cpp:378`); точки публикации для ЗВ6–ЗВ8 названы ниже.

## 2. Диаграмма переходов [файл:строка]

```
Idle ──(waveStartTick)──► Warning ──(activeStartTick)──► Active ──(activeEndTick)──► Aftermath ──(cycleEndTick)──► Idle
                            │                               │
                            │                    sealTick: st.sealed=true (флаг,
                            │                    не фаза; samosbor.cpp:341-344)
                            └─ Warning=«ревун», Active=волна, Aftermath=разбор
```

| Факт | Место |
|---|---|
| Имена фаз: `Idle, Warning, Active, Aftermath` — Seal в перечне нет | `src/game/samosbor.cpp:229-234` |
| Расчёт фаз из расписания слота: `waveStart/activeStart/sealTick/activeEnd/cycleEnd` | `src/game/samosbor.cpp:120-132, 247-286` (`samosbor_sample_at`) |
| Пошаговые переходы с флагами (до 4 переходов за шаг — «флаги не выводить из from/to») | `src/game/samosbor.cpp:312-361` (`samosbor_step_floor`), `src/game/samosbor.h:100-110` |
| Печать: `sealTick = activeEndTick − seal_before_end` (вариант-зависимый) | `src/game/samosbor.cpp:130-132, 365-370` |
| Давление на неприкрытое тело: `samosbor_unsheltered_pressure` (радиус/сила тумана, HP/ПСИ) | `src/game/samosbor.cpp:487-491` |

## 3. Гермозащита комнат [файл:строка]

| Факт | Место |
|---|---|
| Комната защищена ⇔ тег `kRoomTagHermetic` ∧ **все** её немеханизированные двери закрыты | `src/game/samosbor.cpp:493-504` (`room_hermetic_sealed`) |
| Механизированные створки (лифт) исключены из проверки: `if (g.mechanism != 0u) continue;` | `src/game/samosbor.cpp:498-499` |
| Тело укрыто: в гермо-комнате закрытой, ИЛИ у лифтового хаба за закрытой створкой своего яруса | `src/game/samosbor.cpp:506-540` (`body_is_sheltered`) |
| Тег комнаты: `kRoomTagHermetic = 1u << 0` | `src/game/room.h:29` |

Сценарий-перекос (найденный при проверке, не из тикета): гермо-комната, чей единственный выход — лифтовая створка, считается запечатанной **с открытой створкой**: `mechanism != 0` выбрасывает её из проверки (`samosbor.cpp:498-499`). Тело в такой комнате стоит под полной защитой при открытом проёме в шахту. Для решающего: либо створка лифта в гермо-комнате тоже обязана быть закрыта (убрать исключение для проёмов этой комнаты), либо исключение должно требовать закрытой створки тем же `doorClosed`.

## 4. Точки шины для сирен (ЗВ6–ЗВ8) [файл:строка]

Издаватель один — потребитель переходов; сейчас их читает только туман-спавн (`mob_spawn.cpp:378` — `fog_phase_cleanup` по `activeEnded/warningBegan`). Точки публикации события шины/шума:

| событие | флаг перехода | место | звук (RFC 10 §3) |
|---|---|---|---|
| `siren_warn` | `out.warningBegan` | `src/game/samosbor.cpp:333` | 118 дБ |
| `siren_active` | `out.activeBegan` | `src/game/samosbor.cpp:337` | 124 дБ |
| `siren_seal` | `out.sealed` | `src/game/samosbor.cpp:341-344` | 132 дБ |

Флаги одноразовые на переход (гарантия «флаги не выводить из from/to», `samosbor.h:100`) — повторной сирены за шаг не будет. Публикация — `noise_publish` профилем `sound_noise(SoundRow::Siren*)` на позиции комнаты/этажа (канал единый, RFC 10 §2).

## 5. Замер

- Фаз: 4 (`samosbor_phase_name`, `samosbor.cpp:229-234`); флагов перехода: 5 (`warningBegan, activeBegan, sealed, activeEnded, cycleEnded` — `samosbor.h:106-110`).
- Потребителей `SamosborTransition`: 1 (`mob_spawn.cpp:378`); событий шины `EventBus` с типом про сирену: **0** (grep по `EventType::` — Deed/RelationChanged и т.п., сирен нет).
- Гермо-проверка: дверей комнаты n → n вызовов `doorClosed`; створок с `mechanism` — исключены (число зависит от модуля этажа; на #6 khrushi лифтовых порталов 4 — по числу хабов, `doors.lift[hub]`, `src/game/door.cpp:522-548`).

## 6. Доказательство по закону базиса (S34)

Фазы — чистая функция расписания (сид этажа, слот, тик) — теорема уже выведена; сирена — факт шины над существующим переходом (издатель, не новая система). Гермозащита — существующие тег и двери; перекос со створкой — область действия одного `continue`, сужение, не новая механика. Данных не хватает только в том смысле, что фактов сирены в шине нет — а шина уже есть, слова — `EventBus.publish` (та же образующая, что `Deed`/`RelationChanged`).

## 7. Воспроизведение

```bash
sed -n '312,361p' src/game/samosbor.cpp   # переходы и флаги
sed -n '493,504p' src/game/samosbor.cpp   # гермо-проверка (исключение створок)
sed -n '229,234p' src/game/samosbor.cpp   # имена фаз (Seal отсутствует)
grep -rn "SamosborTransition\|samosbor_step_floor" src/game/ --include=*.cpp | grep -v samosbor
```
Runtime: волна на #6 — сирена не звучит (RFC 10 §3), тело у лифтового хаба с открытой створкой укрыто (`body_is_sheltered`).
