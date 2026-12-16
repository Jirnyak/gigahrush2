#pragma once

#include <cstdint>
#include <type_traits>

#include "game/program_window.h"

namespace giga::game {

enum class TapeDecryptMove : std::uint8_t { Start = 0, ShiftL, ShiftR, Invert, Commit, Leave, Count };

enum class TapeDecryptStartSaid : std::uint8_t { Ready = 0, PartnerBroke, SelfBroke, Count };
enum class TapeDecryptShiftLSaid : std::uint8_t { Shifted = 0, Over, Count };
enum class TapeDecryptShiftRSaid : std::uint8_t { Shifted = 0, Over, Count };
enum class TapeDecryptInvertSaid : std::uint8_t { Shifted = 0, Over, Count };
enum class TapeDecryptCommitSaid : std::uint8_t { Win = 0, Lose, Count };
enum class TapeDecryptLeaveSaid : std::uint8_t { Lost = 0, Count };

enum class TapeDecryptSlot : std::uint8_t {
    TapeWager = 0,
    TapeTarget,
    TapeCurrent,
    TapeMoves,
    TapeMatched,
    TapePayout,
    TapeBits,
    Count
};

struct TapeDecryptState {
    std::int32_t stake = 0;
    std::int32_t paid = 0;
    std::int32_t moves_left = 0;
    std::uint8_t target = 0;
    std::uint8_t cur = 0;
    std::uint8_t ops = 0;
    std::uint8_t winner = kNoSeat;
    std::uint8_t settled = 0;
};

static_assert(std::is_trivially_copyable_v<TapeDecryptState>);

inline constexpr std::uint8_t tape_full(std::uint8_t bits) {
    return static_cast<std::uint8_t>((1u << bits) - 1u);
}

inline constexpr std::uint8_t tape_rotl(std::uint8_t m, std::uint8_t bits) {
    const std::uint32_t mask = tape_full(bits);
    const std::uint32_t v = m & mask;
    return static_cast<std::uint8_t>(((v << 1) & mask) | (v >> (bits - 1u)));
}

inline constexpr std::uint8_t tape_rotr(std::uint8_t m, std::uint8_t bits) {
    const std::uint32_t mask = tape_full(bits);
    const std::uint32_t v = m & mask;
    return static_cast<std::uint8_t>(((v >> 1) & mask) | ((v & 1u) << (bits - 1u)));
}

inline constexpr std::uint8_t tape_flip(std::uint8_t m, std::uint8_t bits) {
    return static_cast<std::uint8_t>(~m & tape_full(bits));
}

inline constexpr std::uint8_t tape_apply(std::uint8_t m, std::uint8_t op, std::uint8_t bits) {
    if (op == 0) return tape_rotl(m, bits);
    if (op == 1) return tape_rotr(m, bits);
    if (op == 2) return tape_flip(m, bits);
    return m;
}

inline constexpr std::uint8_t tape_matched(std::uint8_t a, std::uint8_t b, std::uint8_t bits) {
    std::uint8_t n = 0;
    const std::uint8_t same = static_cast<std::uint8_t>(~(a ^ b) & tape_full(bits));
    for (std::uint8_t bit = 0; bit < bits; ++bit) n += static_cast<std::uint8_t>((same >> bit) & 1u);
    return n;
}

std::uint8_t tape_decrypt_start(Registry& reg, NpcPool& pool, Entity session, Session& s,
                                SessionBoard& b);
std::uint8_t tape_decrypt_move(Registry& reg, NpcPool& pool, Entity session, Session& s,
                               SessionBoard& b, std::uint8_t seat, std::uint8_t move);
std::int32_t tape_decrypt_slot(const Registry& reg, Entity session, std::uint8_t seat,
                               std::uint8_t slot);
std::uint8_t tape_decrypt_ai_move(const Registry& reg, const NpcPool& pool, Entity session,
                                  std::uint8_t seat);

} // namespace giga::game
