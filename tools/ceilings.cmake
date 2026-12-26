# ПОТОЛКИ ГЕЙТОВ — все храповики проекта одним файлом (AGENTS.md, раздел 4, «Потолки»).
# Число только вниз. Выросший потолок зелен только отдельным коммитом, который трогает один этот файл,
# со словом владельца в теле; опускают до замера раз на пачку перед пушем. Рост стережёт гейт ceilings,
# само число судит гейт, названный над строкой. Потолков в других файлах приборов нет: стена ceilings.
# Форма строки — с начала строки слово set, в скобках имя потолка заглавными буквами и число без кавычек:
# её читают CMake, Python и гейт ceilings; строку иной формы он назовёт слепотой разбора.

# Доска ядра — гейт ladder, tools/code_map.py --numbers. Дверь и писатель столбца считаются по системам
# чертежа, а не по файлам; SPLIT — пары систем в одном модуле; TEST и ORPHAN — стены на нуле.
set(GIGA_BOARD_DOORS_CEILING 448)
set(GIGA_BOARD_TEST_DOORS_CEILING 0)
set(GIGA_BOARD_ORPHAN_DOORS_CEILING 0)
set(GIGA_BOARD_WRITERS_CEILING 68)
set(GIGA_BOARD_SPLIT_CEILING 15)
# Слово и дверь: глаголов verbs.csv без исполняющего места ядра; с двумя местами и больше — стена.
set(GIGA_BOARD_WORDLESS_CEILING 7)
set(GIGA_BOARD_WORDMANY_CEILING 0)
# Изменяемые данные ядра по объектным файлам: STATE — глобалы и статика функций, SCRATCH — списки thread_local.
set(GIGA_BOARD_STATE_CEILING 9)
set(GIGA_BOARD_SCRATCH_CEILING 37)
# Заголовки ядра, которые клиенты включают мимо стыков.
set(GIGA_BOARD_JOINTS_CEILING 304)

# Гейт source_rules. Комментарии: храповик числа строк в ядре и в оболочке; PER_1024 — доля «одна на 32
# строки кода», она судит только рост сверх храповика.
set(GIGA_COMMENTS_PER_1024_CEILING 32)
set(GIGA_COMMENTS_CORE_CEILING 1102)
set(GIGA_COMMENTS_REST_CEILING 607)
# Имена строк таблиц в коде ядра и оболочки (правило «контент не называется в коде»).
set(GIGA_CONTENT_NAMES_CEILING 46)
set(GIGA_CONTENT_NAMES_SHELL_CEILING 13)
# Строки ядра со словом player вне места ввода; вызовы печати в ядре.
set(GIGA_PLAYER_LINES_CEILING 86)
set(GIGA_CORE_PRINTS_CEILING 87)
# Место этажа одно: строки кода с именем типа CellBins вне его заголовка.
set(GIGA_PLACE_COPIES_CEILING 3)

# Гейт isotropy, tools/check_isotropy.py: векторы {0,0,±1} в роли вертикали в ядре и оболочке.
set(GIGA_ISOTROPY_LITERALS_CEILING 18)

# Гейт docs. Строк AGENTS.md — грубый потолок с запасом; упоминаний доков контента в документах ядра.
set(GIGA_AGENTS_LINES_CEILING 500)
set(GIGA_DOCS_CONTENT_REFS_CEILING 22)
