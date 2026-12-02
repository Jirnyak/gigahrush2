#pragma once
#include <cstddef>

namespace giga {

template <class Row, std::size_t N, class Enum>
constexpr bool rows_in_enum_order(const Row (&rows)[N], Enum Row::*key) {
    for (std::size_t i = 0; i < N; ++i)
        if (rows[i].*key != Enum(i)) return false;
    return true;
}

#define GIGA_TABLE_BY_ENUM(TABLE, KEY, COUNT_EXPR)                             \
    static_assert(sizeof(TABLE) / sizeof((TABLE)[0])                           \
                      == static_cast<std::size_t>(COUNT_EXPR),                 \
                  #TABLE ": одна строка на значение энума — население "        \
                         "таблицы и энума разъехалось (вставили или удалили "  \
                         "значение, а таблицу не тронули).");                  \
    static_assert(::giga::rows_in_enum_order(TABLE, KEY),                      \
                  #TABLE ": строки обязаны стоять В ПОРЯДКЕ энума. Проверка "  \
                         "длины этого не ловит, а таблица индексируется "      \
                         "значением: при перестановке она начинает отвечать "  \
                         "на ЧУЖОЙ вопрос, пройдя и сборку, и ctest. "         \
                         "Поправь порядок строк, а не это утверждение.");      \
    static_assert(true, "") /* макрос требует ';' на месте вызова */

} // namespace giga
