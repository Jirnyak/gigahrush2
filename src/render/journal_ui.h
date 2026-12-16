#pragma once

#include <cstddef>
#include <cstdint>

namespace giga {

struct JournalRow {
    char who[96] = {};
    const char* want = "";
    const char* floorTitle = nullptr;
    std::int32_t floor = 0;
    std::uint32_t ageMin = 0;
    std::int64_t have = 0;
    std::uint16_t amount = 0;
    std::uint32_t debt = 0;
};

struct JournalFloorEntry {
    std::int32_t number = 0;
    const char* title = "";
    const char* hazard = "";
    const char* reward = "";
    const char* stations = "";
    bool visited = false;
    bool current = false;
    bool needsMask = false;
    bool highRisk = false;
};

struct JournalContext {
    std::int32_t currentFloor = 0;
    const char* currentFloorTitle = nullptr;
    const char* const* chronicleLines = nullptr;
    std::size_t chronicleCount = 0;
    const JournalFloorEntry* floors = nullptr;
    std::size_t floorCount = 0;
    std::uint16_t samosborCount = 0;
};

bool journal_ui_draw(const JournalRow* rows, std::size_t n,
                     const JournalContext* ctx = nullptr);

}
