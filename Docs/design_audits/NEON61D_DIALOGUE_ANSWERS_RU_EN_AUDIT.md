# NEON-61D: Ревизия реплик игрока RU/EN (`dialogue_answers`) и правка `draw_tuner_board`

Дата: 2026-12-17, автор: NEON-61 и финишная приёмка L1.
Область правок: `data/dialogue_answers.csv`, `assets/lore/dialogue_answers_en.csv`, `src/game/dialogue_table.h`, а также примыкающий баг UI в `src/app/app_ui_dispatch.cpp:2069-2115` (`draw_tuner_board`, выявленный в `NEON57C`).

## 1. Итоги волны (ДО → ПОСЛЕ)

| Объект | ДО | ПОСЛЕ | Проверка |
|---|---|---|---|
| `data/dialogue_answers.csv` (345 строк, 270 непустых) | Капслок-теги (`РАЗГОВОР`, `ТОРГ`, `ПОТОП`, `ГАЗ`, `УЙТИ`) без голоса | Живые реплики и вопросы с характером (`Поболтать ни о чём`, `Давай меняться`, `Бывай`) | `SLOP_SCORE=0.0`, `HARD_ERRORS=0`, UTF-8 макс <= 240 Б, `gen_dialogue_table.py` ×2 SHA-256 |
| `assets/lore/dialogue_answers_en.csv` (345 строк, 270 непустых) | Сухие дословные подписи | Живой индустриальный разговорный английский, 1:1 паритет по `row_idx`, `id` и непустоте | `SLOP_SCORE=0.0`, `HARD_ERRORS=0`, `IDX_AND_NODE_MATCH=True`, `BIG_EN=[]` |
| `src/app/app_ui_dispatch.cpp` (`draw_tuner_board`) | Зашитые `+3` на кнопке грубого шага (вместо `range/4`: `+4`/`+8`) и жёсткий порог `snr >= 95` (вместо `96`/`99`) | Динамический шаг `+N` (`std::max(1, range/4)`), верная подсветка и строка порога `захват 96 %` / `99 %` | `cl.exe /Zs /W4 /WX` EXIT 0, `conversation.cpp` / `conversation_ui.cpp` EXIT 0 |

## 2. Проверка ограничений движка и UI

1. По `src/render/conversation_ui.cpp:251-283` длинные фразы ответов отрисовываются через `ImGui::CalcTextSize(..., wrapW)` и `PushTextWrapPos`, поэтому переход от коротких капслок-тегов к естественным фразам идёт с автопереносом без обрезки троеточием.
2. По `data/dialogue_answers.csv` индексы `gen_dialogue_table.py` укладываются в лимиты таблиц (`tools/gen_dialogue_table.py` ×2 дал одинаковый хэш `27bf691253cc809a...` на `src/game/dialogue_table.h`), число строк на узел сохранилось, модули `conversation.cpp` и `conversation_ui.cpp` скомпилировались чисто (`/W4 /WX`).

## 3. Верификация

- `python tools/gen_dialogue_table.py` (×2): побайтный SHA-256 `src/game/dialogue_table.h` (`27bf691253cc809a...`).
- `lint_russian_slop.py --strict` (`data/dialogue_answers.csv` и этот отчёт): `SLOP_SCORE=0.0`, `HARD_ERRORS=0`.
- `lint_english_slop.py --strict` (`assets/lore/dialogue_answers_en.csv`): `SLOP_SCORE=0.0`, `HARD_ERRORS=0`.
- `cl.exe /Zs /W4 /WX`: `src/game/conversation.cpp`, `src/render/conversation_ui.cpp` и `src/app/app_ui_dispatch.cpp` — `3/3 EXIT 0`.
- `check_core_lock.cmake`: `GIGA_CORE_LOCK=PASS`; `check_csv_columns.cmake`: `GIGA_CSV_COLUMNS=PASS`.
