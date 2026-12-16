#pragma once

#include <cstdint>

#include "game/program_window.h"

namespace giga::game {

enum class DiceMove : std::uint8_t { Start = 0, Roll, Hold, Leave, Count };

enum class DiceStartSaid : std::uint8_t { Ready = 0, PartnerBroke, SelfBroke, Count };
enum class DiceRollSaid : std::uint8_t { Rolled = 0, Bust, Count };
enum class DiceHoldSaid : std::uint8_t { Win = 0, Lose, Draw, Count };
enum class DiceLeaveSaid : std::uint8_t { Lost = 0, Count };

enum class DiceSlot : std::uint8_t { Stake = 0, My, Their, A, B, Paid, Count };

struct DiceState {
    std::int32_t stake = 0;
    std::int32_t paid = 0;
    std::int32_t score[kProgramSeats]{};
    std::uint8_t last[kProgramSeats][2]{};
    std::uint8_t rolls[kProgramSeats]{};
    std::uint8_t held[kProgramSeats]{};
    std::uint8_t winner = kNoSeat;
    std::uint8_t settled = 0;
};

std::uint8_t dice_start(Registry& reg, NpcPool& pool, Entity session, Session& s, SessionBoard& b);
std::uint8_t dice_move(Registry& reg, NpcPool& pool, Entity session, Session& s, SessionBoard& b,
                       std::uint8_t seat, std::uint8_t move);
std::int32_t dice_slot(const Registry& reg, Entity session, std::uint8_t seat,
                       std::uint8_t slot);
std::uint8_t dice_ai_move(const Registry& reg, const NpcPool& pool, Entity session,
                          std::uint8_t seat);

} // namespace giga::game
