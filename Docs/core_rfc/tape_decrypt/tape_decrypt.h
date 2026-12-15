#pragma once

#include <cstdint>

#include "game/program_window.h"

namespace giga::game {

enum class TapeDecryptMove : std::uint8_t {
    Start = 0,
    Shift0,
    Shift1,
    Shift2,
    Shift3,
    Submit,
    Leave,
    Count
};

enum class TapeDecryptStartSaid : std::uint8_t { Ready = 0, PartnerBroke, SelfBroke, Count };
enum class TapeDecryptShift0Said : std::uint8_t { Dialed = 0, Count };
enum class TapeDecryptShift1Said : std::uint8_t { Dialed = 0, Count };
enum class TapeDecryptShift2Said : std::uint8_t { Dialed = 0, Count };
enum class TapeDecryptShift3Said : std::uint8_t { Dialed = 0, Count };
enum class TapeDecryptSubmitSaid : std::uint8_t {
    Checked = 0,
    Cracked,
    Exhausted,
    Win,
    Lose,
    Draw,
    Count
};
enum class TapeDecryptLeaveSaid : std::uint8_t { Lost = 0, Count };

enum class TapeDecryptSlot : std::uint8_t {
    TdStake = 0,
    TdCode,
    TdExact,
    TdNear,
    TdTurnsLeft,
    TdBest,
    TdTheirBest,
    TdPaid,
    Count
};

// 4 дорожки перфоленты ЭВМ ЕС-1045: верхняя граница числа позиций в фиксированном состоянии
inline constexpr std::uint8_t kTapeMaxTracks = 4;

struct TapeDecryptState {
    std::int32_t stake = 0;
    std::int32_t paid = 0;
    std::uint8_t secret[kProgramSeats][kTapeMaxTracks]{};
    std::uint8_t guess[kProgramSeats][kTapeMaxTracks]{};
    std::uint8_t aiTarget[kProgramSeats][kTapeMaxTracks]{};
    std::uint8_t lastExact[kProgramSeats]{};
    std::uint8_t lastNear[kProgramSeats]{};
    std::uint8_t bestExact[kProgramSeats]{};
    std::uint8_t turnsUsed[kProgramSeats]{};
    std::uint8_t done[kProgramSeats]{};
    std::uint8_t cracked[kProgramSeats]{};
    std::uint8_t aiPlanned[kProgramSeats]{};
    std::uint8_t winner = kNoSeat;
    std::uint8_t settled = 0;
};

std::uint8_t tape_decrypt_start(Registry& reg, NpcPool& pool, Entity session);
std::uint8_t tape_decrypt_move(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat,
                               std::uint8_t move);
std::int32_t tape_decrypt_slot(const Registry& reg, Entity session, std::uint8_t seat,
                               std::uint8_t slot);
std::uint8_t tape_decrypt_ai_move(const Registry& reg, const NpcPool& pool, Entity session,
                                  std::uint8_t seat);

} // namespace giga::game
