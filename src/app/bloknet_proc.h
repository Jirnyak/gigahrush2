#pragma once

#include "app/bloknet_grammar_table.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace giga {

inline constexpr std::uint32_t kBloknetProcIdBase = 90000u;
inline constexpr std::uint32_t kBloknetProcIdMax = 98999u;

enum class BloknetProcEventKind : std::uint8_t {
    None = 0,
    ChronicleKill,
    ChronicleStrike,
    ChronicleRob,
    ChronicleHeal,
    ChronicleToilet,
    MacroAccident,
    MacroMigration,
    MacroBirth,
    MacroMarriage,
    MacroYearTurn,
    SamosborWarning,
    SamosborActive,
    SamosborAftermath,
    PowerOutage,
    WaterBreach,
    Count
};

struct BloknetProcEvent {
    BloknetProcEventKind kind = BloknetProcEventKind::None;
    int floor = 0;
    int auxFloor = 0;
    std::uint64_t tick = 0;
    std::uint32_t seq = 0;
    std::uint32_t param = 0;
    std::string factSummary;
    std::string actorLabel;
};

struct BloknetProcInput {
    static constexpr std::size_t kMaxEvents = 6;

    std::uint32_t runSeed = 0x51ed270bu;
    int currentFloor = 6;
    std::uint64_t simTick = 0;
    bool samosborWarning = false;
    bool samosborActive = false;
    bool samosborAftermath = false;
    std::uint16_t samosborCount = 0;
    std::uint32_t powerOutages = 0;
    std::uint32_t waterBreaches = 0;
    float psi01 = 1.0f;
    std::array<BloknetProcEvent, kMaxEvents> events{};
    std::size_t eventCount = 0;
};

struct BloknetProcPost {
    std::uint32_t id = 0;
    std::uint32_t parentId = 0;
    BloknetProcBoard board = BloknetProcBoard::Bred;
    BloknetTopic topic = BloknetTopic::Floor;
    BloknetArchetype archetype = BloknetArchetype::Resident;
    bool pinned = false;
    bool isMadness = false;
    std::string floorTag;
    std::string authorTag;
    std::string title;
    std::string body;
};

bool bloknet_proc_valid_utf8(std::string_view sv) noexcept;
std::string_view bloknet_proc_truncate_utf8(std::string_view sv,
                                            std::size_t maxBytes) noexcept;
std::uint64_t bloknet_proc_dirty_key(const BloknetProcInput& in) noexcept;
std::uint64_t bloknet_proc_dirty_key_raw(std::uint32_t runSeed, int currentFloor,
                                         std::uint64_t simTick,
                                         bool samosborWarning,
                                         bool samosborActive,
                                         bool samosborAftermath,
                                         std::uint16_t samosborCount,
                                         std::uint32_t powerOutages,
                                         std::uint32_t waterBreaches,
                                         float psi01,
                                         const BloknetProcEvent* events,
                                         std::size_t eventCount) noexcept;
std::uint32_t bloknet_proc_madness_pct(int floorNo, float psi01,
                                       bool samosborWarning,
                                       bool samosborActive,
                                       bool samosborAftermath) noexcept;
void bloknet_proc_generate(const BloknetProcInput& in,
                           std::vector<BloknetProcPost>& out);

}
