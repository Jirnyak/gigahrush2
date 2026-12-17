# NEON-62K: Пакет Блокнета по канону Артёма (`7d43cc8f`)

Пакет добавляет 40 постов ленты и 20 объявлений доски в изолированный каталог `Docs/staged_content/` без изменения `data/`, `assets/lore/` и исходников игры. Сюжетные линии выстроены строго по канону `GAME.md` (`7d43cc8f`): без спойлеров имени Виктора в Блокнете, без карикатурного изображения Партии, с опорой на нулевой этаж, врача Ольгу и Переход.

## Состав пакета и формат

Все четыре TSV-файла повторяют точные заголовки и правила разбора из `src/app/bloknet_ui.cpp` (`\t`, экранированные `\n`, пустой заголовок у ответов, свободные `id` и `thread_id` в диапазонах `9101–9140` и `9201–9220`).

| Файл | Строк | Диапазон ID | Основные линии |
|---|---|---|---|
| [wave7_canon_bloknet_feed_ru.tsv](file:///c:/gigahrush2/Docs/staged_content/wave7_canon_bloknet_feed_ru.tsv) | 40 | `9101–9140` | 13 тредов: эвакуация восьми этажей на нулевой к Ольге, бюрократия далёкого центра, косвенные следы инженера в сером пальто, Переход и Яков Давидович |
| [wave7_canon_bloknet_feed_en.tsv](file:///c:/gigahrush2/Docs/staged_content/wave7_canon_bloknet_feed_en.tsv) | 40 | `9101–9140` | Зеркальный EN-перевод без клюквы и буквальных калек |
| [wave7_canon_bloknet_board_ru.tsv](file:///c:/gigahrush2/Docs/staged_content/wave7_canon_bloknet_board_ru.tsv) | 20 | `9201–9220` | 7 тредов: розыск пропавших, обмен фильтров, заявки на Переход, быт нулевого этажа, клиника Ольги и следы перемычек |
| [wave7_canon_bloknet_board_en.tsv](file:///c:/gigahrush2/Docs/staged_content/wave7_canon_bloknet_board_en.tsv) | 20 | `9201–9220` | Зеркальный EN-перевод без клюквы и кириллицы |

## Итоги проверок

- Перекрёстная сверка `build_62k.py`: `0` коллизий по `id`/`thread_id` и тексту против `assets/lore/bloknet_feed*.tsv` и `assets/lore/bloknet_board*.tsv`, `0` запрещённых слов и мета-жаргона.
- `lint_russian_slop.py --strict` на `wave7_canon_bloknet_feed_ru.tsv`, `wave7_canon_bloknet_board_ru.tsv` и этом отчёте: `SLOP_SCORE=0.0`, `HARD_ERRORS=0`.
- `lint_english_slop.py --strict` на `wave7_canon_bloknet_feed_en.tsv` и `wave7_canon_bloknet_board_en.tsv`: `SLOP_SCORE=0.0`, `HARD_ERRORS=0`, `STYLE_ERRORS=0`.
