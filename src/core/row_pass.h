#pragma once

namespace giga {

#ifdef GIGA_PROBE
// Определения в ядре нет намеренно: наблюдателя даёт прибор сборки с флагом, без него она не слинкуется.
void row_probe(const char* table, const char* row, bool done);
#endif

template <class Rows, class Ctx>
inline void row_pass([[maybe_unused]] const char* table, const Rows& rows, Ctx& ctx) {
    for (const auto& row : rows) {
#ifdef GIGA_PROBE
        row_probe(table, row.name, false);
#endif
        row.run(ctx);
#ifdef GIGA_PROBE
        row_probe(table, row.name, true);
#endif
    }
}

}
