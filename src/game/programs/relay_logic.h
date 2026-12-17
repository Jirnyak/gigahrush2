#pragma once

#include <bit>
#include <cstdint>
#include <type_traits>

#include "game/program_window.h"

namespace giga::game {

enum class RelayLogicMove : std::uint8_t {
    Start = 0,
    Toggle0,
    Toggle1,
    Toggle2,
    Toggle3,
    Toggle4,
    Toggle5,
    Toggle6,
    Toggle7,
    Toggle8,
    Toggle9,
    Toggle10,
    Toggle11,
    Toggle12,
    Toggle13,
    Toggle14,
    Toggle15,
    Leave,
    Count
};

enum class RelayLogicStartSaid : std::uint8_t { Ready = 0, PartnerBroke, SelfBroke, Count };
enum class RelayLogicToggle0Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle1Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle2Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle3Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle4Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle5Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle6Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle7Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle8Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle9Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle10Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle11Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle12Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle13Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle14Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicToggle15Said : std::uint8_t { Toggled = 0, Over, Count };
enum class RelayLogicLeaveSaid : std::uint8_t { Lost = 0, Count };

enum class RelayLogicSlot : std::uint8_t {
    RelayWager = 0,
    RelayGrid,
    RelayGoal,
    RelayMoves,
    RelayClosed,
    RelayPayout,
    RelaySide,
    Count
};

struct RelayLogicState {
    std::int32_t stake = 0;
    std::int32_t paid = 0;
    std::int32_t moves_left = 0;
    std::uint16_t grid = 0;
    std::uint16_t goal = 0;
    std::uint8_t side = 4;
    std::uint8_t winner = kNoSeat;
    std::uint8_t settled = 0;
};

static_assert(std::is_trivially_copyable_v<RelayLogicState>);

inline constexpr std::uint8_t relay_toggle_base = static_cast<std::uint8_t>(RelayLogicMove::Toggle0);

inline constexpr std::uint16_t relay_cross(std::uint8_t cell, std::uint8_t side) {
    if (side == 0u || cell >= static_cast<std::uint8_t>(side * side)) return 0u;
    const std::uint8_t x = static_cast<std::uint8_t>(cell % side);
    const std::uint8_t y = static_cast<std::uint8_t>(cell / side);
    std::uint16_t m = 0;
    if (x > 0) m |= static_cast<std::uint16_t>(1u << (y * side + x - 1u));
    if (x + 1u < side) m |= static_cast<std::uint16_t>(1u << (y * side + x + 1u));
    if (y > 0) m |= static_cast<std::uint16_t>(1u << ((y - 1u) * side + x));
    if (y + 1u < side) m |= static_cast<std::uint16_t>(1u << ((y + 1u) * side + x));
    m |= static_cast<std::uint16_t>(1u << (y * side + x));
    return m;
}

inline constexpr std::uint16_t relay_press(std::uint16_t grid, std::uint8_t cell,
                                           std::uint8_t side) {
    return static_cast<std::uint16_t>(grid ^ relay_cross(cell, side));
}

inline std::uint8_t relay_open_count(std::uint16_t grid) {
    return static_cast<std::uint8_t>(std::popcount(grid));
}

std::uint8_t relay_logic_start(Registry& reg, NpcPool& pool, Entity session, Session& s,
                               SessionBoard& b);
std::uint8_t relay_logic_move(Registry& reg, NpcPool& pool, Entity session, Session& s,
                              SessionBoard& b, std::uint8_t seat, std::uint8_t move);
std::int32_t relay_logic_slot(const Registry& reg, Entity session, std::uint8_t seat,
                              std::uint8_t slot);
std::uint8_t relay_logic_ai_move(const Registry& reg, const NpcPool& pool, Entity session,
                                 std::uint8_t seat);

} // namespace giga::game
