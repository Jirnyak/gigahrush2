# NEON-62G: Зачистка технического имени «Блейм» из всех игровых текстов

**Основание:** `GAME.md` §2 и `markoaudit/plans/team-letter-2026-12-17.md` п. 6 (коммит `003016a9`): «Блейм» / `Blame` — техническое имя модуля (`blame`) и референс стиля; игроку его не показываем. Имена строк (`lore_blame*`, `note_blame_relay_cipher`, `blame_relay_pod`, `blame_gas_telemetry`, `note_blame_craft`) и колонка `module=blame` в таблицах сохранены.

---

## 1. Обновлённые таблицы и локализация (RU / EN 1:1)

| Файл | Что сделано |
|---|---|
| `data/dialogue_nodes.csv`, `assets/lore/dialogue_nodes_en.csv` | Вычищены все упоминания «Блейм» (и `сталкеры` в `lore_arms_tier`) из `ru` и `note` (47 строк; в тексте — `Переход` / `Пустые залы` / `пятый ярус`). В EN устранены `Deep Turbines` (ошибочно стоявшие в ветках пятого яруса) -> `Empty Halls` / `Fifth Span`. |
| `data/dialogue_answers.csv`, `assets/lore/dialogue_answers_en.csv` | Заменены 5 ответов (`ask_floors_deep` + ветки `lore_blame`, `lore_blame_core`, `react_note_blame`, `route_padic_blame`, `route_blame_archive`) и `note` -> `Переход` / `Empty Halls`. |
| `data/items.csv` | `note_blame_relay_cipher`: `Шифровка реле #5 Перехода` / `Empty Halls Relay Cipher` и описание без слова `Блейм`; `note_padic_cult_chalk`: обновлена ссылка в `desc_ru`. |
| `data/craft_recipes.csv` | Очищены 3 заметки `text_ru`: `note_blame_craft`, `endgame_cryo_ordnance_kit`, `endgame_blame_field_tactics`. |
| `data/bloknet_grammar.csv` | Очищены 3 падежных узла (`fnom_05`, `floc_05`, `fgen_05`): `#5 Переход`, `на #5 Переходе`, `с #5 Перехода`. |
| `data/containers.csv`, `data/conditions.csv`, `data/lights.csv`, `data/loot_profiles.csv` | Очищены заметки в `blame_relay_pod`, 3 условиях (`has_note_blame`, `has_relay_diagram`, `has_gas_sample_ampoule`), `welding_floodlight` и 3 профилях лута. |
| `assets/lore/bloknet_board.tsv`, `bloknet_board_en.tsv` | Убраны 13 RU / 13 EN упоминаний `Блейм` / `Blame` (оставлено только английское `themselves to blame` в посте `8563`); тег `БЛЕЙМ` -> `ЭТ-05`, автор `Разведчик Блейма` -> `Разведчик Пятого` (`Fifth_Scout`). |
| `assets/lore/bloknet_feed.tsv`, `bloknet_feed_en.tsv` | Убраны 14 RU / 15 EN упоминаний `Блейм` / `Blame` -> `Переход` / `Empty Halls` / `ЭТ-05` / `FL-05` / `Fifth_Scout`. |
| `assets/lore/samosbor_pa_lines.csv` | Очищены 2 дикторские сводки (`pa_lift_03`, `pa_civ_08`) в RU и EN. Для `voice_ru.vpk` / `voice_en.vpk` требуется точечный перерендер этих 2 клипов. |

- Строки `data/speech_lines.csv` не содержали слова `Блейм`; в `assets/lore/speech_lines_en.csv` строка `897` содержит английский глагол `who's to blame` (не название этажа) — не трогалась, существующие клипы речи сохранены без сдвига.
- Литералы экрана `src/app/` не затрагивались (вне зоны этой задачи).

---

## 2. Верификация

- Программный контроль по всем текстам игрока (`verify_no_player_blame.py`): `PLAYER_FACING_BLAME_HITS=0`.
- Двойной прогон всех 8 затронутых генераторов (`gen_item_table.py` -> `gen_craft_table.py`, `gen_dialogue_table.py`, `gen_condition_table.py`, `gen_container_table.py`, `gen_bloknet_grammar.py`, `gen_light_table.py`, `gen_loot_profile_table.py`): 100% побайтный SHA-256 паритет.
- Проверка MSVC `cl.exe /Zs /W4 /WX`, строгих линтеров RU/EN и CMake-гейтов пройдена.

### Список изменённых и созданных файлов (`NEON-62G`, помимо коммита `62E`/`62F`)

- `data/dialogue_nodes.csv`, `assets/lore/dialogue_nodes_en.csv`, `src/game/dialogue_table.h`
- `data/dialogue_answers.csv`, `assets/lore/dialogue_answers_en.csv`
- `data/items.csv`, `src/game/item_table.h`, `src/game/item_table.cpp`, `src/game/item_count.h`
- `data/craft_recipes.csv`, `src/game/craft_table.h`, `src/game/craft_table.cpp`, `src/game/craft_count.h`
- `data/containers.csv`, `src/game/container_kind.h`
- `data/conditions.csv`, `src/game/condition_table.h`
- `data/lights.csv`, `src/game/light_table.h`
- `data/loot_profiles.csv`, `src/game/loot_profile_table.h`
- `data/bloknet_grammar.csv`, `src/app/bloknet_grammar_table.h`, `src/app/bloknet_grammar_table.cpp`
- `assets/lore/samosbor_pa_lines.csv`
- `assets/lore/bloknet_board.tsv`, `assets/lore/bloknet_board_en.tsv`
- `assets/lore/bloknet_feed.tsv`, `assets/lore/bloknet_feed_en.tsv`
- `Docs/design_audits/NEON62G_BLAME_TEXT_PURGE.md`
