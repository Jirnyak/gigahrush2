#pragma once

#include <cstdint>
#include <type_traits>

#include "game/program_window.h"

namespace giga::game {

enum class SignalTunerMove : std::uint8_t {
    Start = 0,
    Up0,
    Down0,
    Up1,
    Down1,
    Up2,
    Down2,
    Coarse0,
    Coarse1,
    Coarse2,
    Commit,
    Leave,
    Count
};

enum class SignalTunerStartSaid : std::uint8_t { Ready = 0, PartnerBroke, SelfBroke, Count };
enum class SignalTunerUp0Said : std::uint8_t { Tuned = 0, Over, Count };
enum class SignalTunerDown0Said : std::uint8_t { Tuned = 0, Over, Count };
enum class SignalTunerUp1Said : std::uint8_t { Tuned = 0, Over, Count };
enum class SignalTunerDown1Said : std::uint8_t { Tuned = 0, Over, Count };
enum class SignalTunerUp2Said : std::uint8_t { Tuned = 0, Over, Count };
enum class SignalTunerDown2Said : std::uint8_t { Tuned = 0, Over, Count };
enum class SignalTunerCoarse0Said : std::uint8_t { Tuned = 0, Over, Count };
enum class SignalTunerCoarse1Said : std::uint8_t { Tuned = 0, Over, Count };
enum class SignalTunerCoarse2Said : std::uint8_t { Tuned = 0, Over, Count };
enum class SignalTunerCommitSaid : std::uint8_t { Win = 0, Lose, Count };
enum class SignalTunerLeaveSaid : std::uint8_t { Lost = 0, Count };

enum class SignalTunerSlot : std::uint8_t {
    TunerWager = 0,
    TunerFreq0,
    TunerFreq1,
    TunerFreq2,
    TunerTarget0,
    TunerTarget1,
    TunerTarget2,
    TunerSnr,
    TunerMoves,
    TunerPayout,
    TunerRange,
    Count
};

struct SignalTunerState {
    std::int32_t stake = 0;
    std::int32_t paid = 0;
    std::int32_t moves_left = 0;
    std::int32_t snr = 0;
    std::int32_t range = 16;
    std::uint8_t freq[3] = {};
    std::uint8_t target[3] = {};
    std::uint8_t winner = kNoSeat;
    std::uint8_t settled = 0;
};

static_assert(std::is_trivially_copyable_v<SignalTunerState>);

inline constexpr std::uint8_t tuner_up_base = static_cast<std::uint8_t>(SignalTunerMove::Up0);
inline constexpr std::uint8_t tuner_down_base = static_cast<std::uint8_t>(SignalTunerMove::Down0);
inline constexpr std::uint8_t tuner_coarse_base = static_cast<std::uint8_t>(SignalTunerMove::Coarse0);

std::int32_t tuner_snr_of(const std::uint8_t* freq, const std::uint8_t* target,
                          std::int32_t range);

std::uint8_t signal_tuner_start(Registry& reg, NpcPool& pool, Entity session);
std::uint8_t signal_tuner_move(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat,
                               std::uint8_t move);
std::int32_t signal_tuner_slot(const Registry& reg, Entity session, std::uint8_t seat,
                               std::uint8_t slot);
std::uint8_t signal_tuner_ai_move(const Registry& reg, const NpcPool& pool, Entity session,
                                  std::uint8_t seat);

} // namespace giga::game
