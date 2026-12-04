#pragma once

#include <cstddef>
#include <cstdint>

namespace giga {

struct JournalRow {
    char who[96] = {};
    const char* want = "";
    std::int32_t floor = 0;
    std::uint32_t ageMin = 0;
    std::int64_t have = 0;
    std::uint16_t amount = 0;
    std::uint32_t debt = 0;
};

bool journal_ui_draw(const JournalRow* rows, std::size_t n);

}
