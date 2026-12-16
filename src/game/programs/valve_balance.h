#pragma once

#include <cstdint>
#include <type_traits>

#include "game/program_window.h"

namespace giga::game {

enum class ValveBalanceMove : std::uint8_t {
    Start = 0,
    Pump0,
    Pump1,
    Pump2,
    Pump3,
    Drain0,
    Drain1,
    Drain2,
    Drain3,
    Link0,
    Link1,
    Link2,
    Link3,
    Leave,
    Count
};

enum class ValveBalanceStartSaid : std::uint8_t { Ready = 0, PartnerBroke, SelfBroke, Count };
enum class ValveBalancePump0Said : std::uint8_t { Bled = 0, Over, Count };
enum class ValveBalancePump1Said : std::uint8_t { Bled = 0, Over, Count };
enum class ValveBalancePump2Said : std::uint8_t { Bled = 0, Over, Count };
enum class ValveBalancePump3Said : std::uint8_t { Bled = 0, Over, Count };
enum class ValveBalanceDrain0Said : std::uint8_t { Bled = 0, Over, Count };
enum class ValveBalanceDrain1Said : std::uint8_t { Bled = 0, Over, Count };
enum class ValveBalanceDrain2Said : std::uint8_t { Bled = 0, Over, Count };
enum class ValveBalanceDrain3Said : std::uint8_t { Bled = 0, Over, Count };
enum class ValveBalanceLink0Said : std::uint8_t { Bled = 0, Over, Count };
enum class ValveBalanceLink1Said : std::uint8_t { Bled = 0, Over, Count };
enum class ValveBalanceLink2Said : std::uint8_t { Bled = 0, Over, Count };
enum class ValveBalanceLink3Said : std::uint8_t { Bled = 0, Over, Count };
enum class ValveBalanceLeaveSaid : std::uint8_t { Lost = 0, Count };

enum class ValveBalanceSlot : std::uint8_t {
    ValveWager = 0,
    ValveBar0,
    ValveBar1,
    ValveBar2,
    ValveBar3,
    ValveMoves,
    ValvePayout,
    ValveNormLo,
    ValveNormHi,
    Count
};

struct ValveBalanceState {
    std::int32_t stake = 0;
    std::int32_t paid = 0;
    std::int32_t moves_left = 0;
    std::int32_t bar[4] = {};
    std::int32_t norm_lo = 45;
    std::int32_t norm_hi = 55;
    std::uint8_t winner = kNoSeat;
    std::uint8_t settled = 0;
};

static_assert(std::is_trivially_copyable_v<ValveBalanceState>);

inline constexpr std::uint8_t valve_pump_base = static_cast<std::uint8_t>(ValveBalanceMove::Pump0);
inline constexpr std::uint8_t valve_drain_base = static_cast<std::uint8_t>(ValveBalanceMove::Drain0);
inline constexpr std::uint8_t valve_link_base = static_cast<std::uint8_t>(ValveBalanceMove::Link0);

std::uint8_t valve_balance_start(Registry& reg, NpcPool& pool, Entity session, Session& s,
                                 SessionBoard& b);
std::uint8_t valve_balance_move(Registry& reg, NpcPool& pool, Entity session, Session& s,
                                SessionBoard& b, std::uint8_t seat, std::uint8_t move);
std::int32_t valve_balance_slot(const Registry& reg, Entity session, std::uint8_t seat,
                                std::uint8_t slot);
std::uint8_t valve_balance_ai_move(const Registry& reg, const NpcPool& pool, Entity session,
                                   std::uint8_t seat);

} // namespace giga::game
