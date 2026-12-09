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

struct SessionProgramHooks {
    std::uint8_t (*ai_move)(const Registry&, const NpcPool&, Entity, std::uint8_t) = nullptr;
    std::uint8_t (*forfeit)(Registry&, NpcPool&, Entity, std::uint8_t) = nullptr;
    void (*abort)(Registry&, Entity) = nullptr;
    std::uint8_t (*outcome_for)(const Registry&, Entity, std::uint8_t) = nullptr;
};

static_assert(std::is_trivially_copyable_v<SessionSeat>);
static_assert(std::is_trivially_copyable_v<SessionBoard>);
static_assert(std::is_trivially_copyable_v<SessionProgramHooks>);

} // namespace giga::game
