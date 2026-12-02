#pragma once

#include <cstdint>

#include "game/npc_pool.h"

namespace giga::game {

inline constexpr std::int32_t kDiceTarget = 21;
inline constexpr std::int32_t kDiceNpcHoldFloor = 16;  // greedy AI stands here
inline constexpr int kDiceNpcRollGuard = 8;            // hard cap on its turn

enum class DicePhase : std::uint8_t { PlayerTurn = 0, Finished };
enum class DiceWinner : std::uint8_t { None = 0, Player, Npc, Draw };

// One game. POD, lives in main beside the conversation state; one at a time.
struct DiceGame {
    NpcId npc = kInvalidNpc;
    NpcId player = kInvalidNpc;
    std::int32_t stake = 0;
    std::int32_t playerScore = 0;
    std::int32_t npcScore = 0;
    std::uint8_t lastA = 0, lastB = 0;        // player's last pair (0 = none yet)
    std::uint8_t npcLastA = 0, npcLastB = 0;  // partner's last pair
    std::uint8_t playerRolls = 0;
    std::uint8_t npcRolls = 0;
    DicePhase phase = DicePhase::Finished;
    DiceWinner winner = DiceWinner::None;
    std::int32_t paid = 0;       // rubles that actually moved at settle
    std::uint32_t rng = 0;       // per-game stream state
    bool active = false;
    bool settled = false;
};

// The partner's stake: a tenth of their PHYSICAL rubles, min 1, 0 when broke.
std::int32_t dice_stake_for(const NpcPool& pool, NpcId npc);

// Put the dice on the table. False (and no game) when the partner cannot
// stake or the player cannot cover — the conversation option explains which.
bool dice_start(DiceGame& g, const NpcPool& pool, NpcId player, NpcId npc,
                std::uint32_t seed);

// The player throws one pair. Bust settles immediately (partner wins).
void dice_roll(DiceGame& g, NpcPool& pool);

// The player stands; the partner plays its greedy packet and the game settles.
// Refused (no-op) before the first roll: standing on zero is not a game.
void dice_hold(DiceGame& g, NpcPool& pool);

// Walking away mid-game is a loss, and it pays like one.
void dice_surrender(DiceGame& g, NpcPool& pool);

} // namespace giga::game
