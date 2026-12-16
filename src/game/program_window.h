#pragma once

#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/program_table.h"
#include "game/session_types.h"

namespace giga::game {

inline constexpr std::uint8_t kNoSeat = kProgramSeats;
inline constexpr std::uint8_t kNoMove = 0xFF;

enum class SeatControl : std::uint8_t { External = 0, Ai = 1 };

enum class SessionEndReason : std::uint8_t {
    None = 0,
    Normal,
    Leave,
    Timeout,
    SeatDead,
};

struct SessionSeat {
    Entity body = entt::null;
    SeatControl control = SeatControl::External;
};

struct SessionBoard {
    SeatControl control[kProgramSeats]{};
    std::uint64_t turnStartTick = 0;
    std::uint64_t timeoutTicks = 0;
    std::uint8_t activeSeat = 0;
    std::uint8_t firstSeat = 0;
    std::uint8_t winner = kNoSeat;
    SessionEndReason endReason = SessionEndReason::None;
    std::int32_t paid = 0;
    std::uint8_t autoFinishAi = 0;
};

inline std::int32_t session_settle(Session& s, SessionBoard& b, NpcPool& pool,
                                   std::int32_t stake, std::uint8_t winner) {
    s.phase = SessionPhase::Over;
    b.activeSeat = kNoSeat;
    b.winner = winner;
    if (winner >= s.seats) {
        b.paid = 0;
        return 0;
    }
    const std::uint8_t loser = winner == 0 ? 1 : 0;
    if (s.npc[loser] == s.npc[winner] || !pool.valid(s.npc[loser]) || !pool.valid(s.npc[winner])) {
        b.paid = 0;
        return 0;
    }
    b.paid = static_cast<std::int32_t>(
        money_move(pool.inventory(s.npc[loser]), pool.inventory(s.npc[winner]), stake));
    return b.paid;
}

static_assert(std::is_trivially_copyable_v<SessionSeat>);
static_assert(std::is_trivially_copyable_v<SessionBoard>);

} // namespace giga::game
