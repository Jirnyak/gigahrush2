#include "game/dice.h"

#include "core/rng.h"
#include "game/item_table.h"

namespace giga::game {

namespace {

// One die: 1..6 off the game's own stream.
std::uint8_t die(DiceGame& g) {
    g.rng = hash_u32(g.rng ^ 0x9E3779B9u);
    return static_cast<std::uint8_t>(1u + (g.rng % 6u));
}

void settle(DiceGame& g, NpcPool& pool) {
    if (g.settled) return;   // idempotent, like the reference's flag
    g.settled = true;
    g.phase = DicePhase::Finished;
    if (g.winner == DiceWinner::Draw || g.winner == DiceWinner::None) return;
    Inventory& pv = pool.inventory(g.player);
    Inventory& nv = pool.inventory(g.npc);
    g.paid = static_cast<std::int32_t>(
        g.winner == DiceWinner::Player ? inventory_move(nv, pv, kItemRuble, g.stake)
                                       : inventory_move(pv, nv, kItemRuble, g.stake));
}

DiceWinner winner_for(std::int32_t player, std::int32_t npc) {
    const bool pBust = player > kDiceTarget;
    const bool nBust = npc > kDiceTarget;
    if (pBust && nBust) return DiceWinner::Draw;
    if (pBust) return DiceWinner::Npc;
    if (nBust) return DiceWinner::Player;
    if (player == npc) return DiceWinner::Draw;
    return player > npc ? DiceWinner::Player : DiceWinner::Npc;
}

} // namespace

std::int32_t dice_stake_for(const NpcPool& pool, NpcId npc) {
    const std::int64_t money = inventory_count(pool.inventory(npc), kItemRuble);
    if (money <= 0) return 0;
    const std::int64_t stake = money / 10;
    return static_cast<std::int32_t>(stake < 1 ? 1 : stake);
}

bool dice_start(DiceGame& g, const NpcPool& pool, NpcId player, NpcId npc,
                std::uint32_t seed) {
    const std::int32_t stake = dice_stake_for(pool, npc);
    if (stake <= 0) return false;                              // partner broke
    if (inventory_count(pool.inventory(player), kItemRuble) < stake) return false;  // you broke
    g = DiceGame{};
    g.npc = npc;
    g.player = player;
    g.stake = stake;
    g.rng = hash_u32(seed ^ 0xD1CEB0E5u);
    g.phase = DicePhase::PlayerTurn;
    g.active = true;
    return true;
}

void dice_roll(DiceGame& g, NpcPool& pool) {
    if (!g.active || g.phase != DicePhase::PlayerTurn) return;
    g.lastA = die(g);
    g.lastB = die(g);
    g.playerScore += g.lastA + g.lastB;
    ++g.playerRolls;
    if (g.playerScore > kDiceTarget) {
        // Bust ends it on the spot: the partner does not even pick the cup up.
        g.winner = DiceWinner::Npc;
        settle(g, pool);
    }
}

void dice_hold(DiceGame& g, NpcPool& pool) {
    if (!g.active || g.phase != DicePhase::PlayerTurn) return;
    if (g.playerScore <= 0) return;   // stand on nothing? roll first
    // The greedy packet: draw to the hold floor AND to beat the player, capped.
    for (int i = 0; i < kDiceNpcRollGuard; ++i) {
        if (g.npcScore > kDiceTarget) break;
        if (g.npcScore >= kDiceNpcHoldFloor && g.npcScore >= g.playerScore)
            break;
        g.npcLastA = die(g);
        g.npcLastB = die(g);
        g.npcScore += g.npcLastA + g.npcLastB;
        ++g.npcRolls;
    }
    g.winner = winner_for(g.playerScore, g.npcScore);
    settle(g, pool);
}

void dice_surrender(DiceGame& g, NpcPool& pool) {
    if (!g.active || g.phase == DicePhase::Finished) return;
    g.winner = DiceWinner::Npc;
    settle(g, pool);
}

} // namespace giga::game
