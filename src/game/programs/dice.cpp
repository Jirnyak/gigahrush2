#include "game/programs/dice.h"

#include <iterator>

#include "core/rng.h"

namespace giga::game {

namespace {

constexpr std::uint8_t kChooser = 0;
constexpr std::uint8_t kBanker = 1;
constexpr std::uint8_t kNobody = kProgramSeats;
static_assert(kBanker < kProgramSeats);

const ProgramDiceRow& row_of(const Session& s) {
    return kProgramDiceRows[kProgramRow[s.program]];
}

std::uint8_t die(Session& s, const ProgramDiceRow& r) {
    s.rng = hash_u32(s.rng + 1u);
    return static_cast<std::uint8_t>(1 + rand_below(s.rng, static_cast<std::uint32_t>(r.faces)));
}

void cast_dice(Session& s, DiceState& d, const ProgramDiceRow& r, std::uint8_t seat) {
    std::int32_t sum = 0;
    for (std::int32_t i = 0; i < r.dice; ++i) {
        const std::uint8_t v = die(s, r);
        if (static_cast<std::size_t>(i) < std::size(d.last[seat])) d.last[seat][i] = v;
        sum += v;
    }
    d.score[seat] += sum;
    ++d.rolls[seat];
}

void settle(Session& s, DiceState& d, NpcPool& pool, std::uint8_t winner) {
    s.phase = SessionPhase::Over;
    if (winner >= kProgramSeats) return;
    const std::uint8_t loser = winner == kChooser ? kBanker : kChooser;
    d.paid = static_cast<std::int32_t>(
        money_move(pool.inventory(s.npc[loser]), pool.inventory(s.npc[winner]), d.stake));
}

} // namespace

std::uint8_t dice_start(Registry& reg, NpcPool& pool, Entity session) {
    Session& s = reg.get<Session>(session);
    const ProgramDiceRow& r = row_of(s);
    DiceState& d = reg.emplace_or_replace<DiceState>(session);
    const std::int64_t bank = inventory_money(pool.inventory(s.npc[kBanker]));
    d.stake = bank <= 0 ? 0 : static_cast<std::int32_t>(bank / r.stake_div < 1 ? 1 : bank / r.stake_div);
    if (d.stake <= 0) return static_cast<std::uint8_t>(DiceStartSaid::PartnerBroke);
    if (inventory_money(pool.inventory(s.npc[kChooser])) < d.stake)
        return static_cast<std::uint8_t>(DiceStartSaid::SelfBroke);
    s.phase = SessionPhase::Live;
    return static_cast<std::uint8_t>(DiceStartSaid::Ready);
}

std::uint8_t dice_move(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat,
                       std::uint8_t move) {
    Session& s = reg.get<Session>(session);
    DiceState& d = reg.get<DiceState>(session);
    const ProgramDiceRow& r = row_of(s);
    if (s.phase != SessionPhase::Live || seat != kChooser) return kProgramNoSaid;
    switch (static_cast<DiceMove>(move)) {
        case DiceMove::Roll:
            cast_dice(s, d, r, kChooser);
            if (d.score[kChooser] <= r.target)
                return static_cast<std::uint8_t>(DiceRollSaid::Rolled);
            settle(s, d, pool, kBanker);
            return static_cast<std::uint8_t>(DiceRollSaid::Bust);
        case DiceMove::Hold: {
            for (std::int32_t i = 0; i < r.guard; ++i) {
                const std::int32_t b = d.score[kBanker];
                if (b > r.target || (b >= r.hold && b >= d.score[kChooser])) break;
                cast_dice(s, d, r, kBanker);
            }
            const std::int32_t p = d.score[kChooser];
            const std::int32_t b = d.score[kBanker];
            const bool pBust = p > r.target;
            const bool bBust = b > r.target;
            if ((pBust && bBust) || p == b) {
                settle(s, d, pool, kNobody);
                return static_cast<std::uint8_t>(DiceHoldSaid::Draw);
            }
            const bool chooserWins = bBust || (!pBust && p > b);
            settle(s, d, pool, chooserWins ? kChooser : kBanker);
            return static_cast<std::uint8_t>(chooserWins ? DiceHoldSaid::Win
                                                         : DiceHoldSaid::Lose);
        }
        case DiceMove::Leave:
            settle(s, d, pool, kBanker);
            return static_cast<std::uint8_t>(DiceLeaveSaid::Lost);
        case DiceMove::Start:
        case DiceMove::Count: break;
    }
    return kProgramNoSaid;
}

std::int32_t dice_slot(const Registry& reg, Entity session, std::uint8_t seat,
                       std::uint8_t slot) {
    const DiceState* d = reg.try_get<const DiceState>(session);
    if (d == nullptr || seat >= kProgramSeats) return 0;
    const std::uint8_t other = seat == kChooser ? kBanker : kChooser;
    switch (static_cast<DiceSlot>(slot)) {
        case DiceSlot::Stake: return d->stake;
        case DiceSlot::My:    return d->score[seat];
        case DiceSlot::Their: return d->score[other];
        case DiceSlot::A:     return d->last[seat][0];
        case DiceSlot::B:     return d->last[seat][1];
        case DiceSlot::Paid:  return d->paid;
        case DiceSlot::Count: break;
    }
    return 0;
}

} // namespace giga::game
