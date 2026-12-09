#include "game/programs/dice.h"

#include <iterator>

#include "core/rng.h"

namespace giga::game {

namespace {

static_assert(kProgramSeats >= 2);

constexpr std::uint8_t other_seat(std::uint8_t seat) {
    return seat == 0 ? 1 : 0;
}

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

void settle_dice(Session& s, SessionBoard& b, DiceState& d, NpcPool& pool, std::uint8_t winner) {
    s.phase = SessionPhase::Over;
    b.activeSeat = kNoSeat;
    if (d.settled != 0) return;
    d.settled = 1;
    d.winner = winner;
    b.winner = winner;
    if (winner >= s.seats) {
        d.paid = 0;
        b.paid = 0;
        return;
    }
    const std::uint8_t loser = other_seat(winner);
    if (s.npc[loser] == s.npc[winner] || !pool.valid(s.npc[loser]) || !pool.valid(s.npc[winner])) {
        d.paid = 0;
        b.paid = 0;
        return;
    }
    d.paid = static_cast<std::int32_t>(
        money_move(pool.inventory(s.npc[loser]), pool.inventory(s.npc[winner]), d.stake));
    b.paid = d.paid;
}

std::uint8_t dice_forfeit(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    DiceState& d = reg.get<DiceState>(session);
    if (seat >= s.seats) return kProgramNoSaid;
    settle_dice(s, b, d, pool, other_seat(seat));
    return static_cast<std::uint8_t>(DiceLeaveSaid::Lost);
}

void dice_abort(Registry& reg, Entity session) {
    if (Session* s = reg.try_get<Session>(session)) s->phase = SessionPhase::Over;
    if (SessionBoard* b = reg.try_get<SessionBoard>(session)) {
        b->activeSeat = kNoSeat;
        b->winner = kNoSeat;
        b->paid = 0;
        b->endReason = SessionEndReason::SeatDead;
    }
    if (DiceState* d = reg.try_get<DiceState>(session)) {
        d->settled = 1;
        d->winner = kNoSeat;
        d->paid = 0;
    }
}

std::uint8_t dice_outcome_for(const Registry& reg, Entity session, std::uint8_t seat) {
    const DiceState* d = reg.try_get<const DiceState>(session);
    if (d == nullptr || seat >= kProgramSeats) return kProgramNoSaid;
    if (d->winner >= kProgramSeats) return static_cast<std::uint8_t>(DiceHoldSaid::Draw);
    return static_cast<std::uint8_t>(d->winner == seat ? DiceHoldSaid::Win : DiceHoldSaid::Lose);
}

} // namespace

std::uint8_t dice_start(Registry& reg, NpcPool& pool, Entity session) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    const ProgramDiceRow& r = row_of(s);
    DiceState& d = reg.emplace_or_replace<DiceState>(session);
    reg.emplace_or_replace<SessionProgramHooks>(
        session, SessionProgramHooks{&dice_ai_move, &dice_forfeit, &dice_abort, &dice_outcome_for});
    const std::uint8_t first = b.firstSeat < s.seats ? b.firstSeat : 0;
    const std::uint8_t second = other_seat(first);
    b.activeSeat = kNoSeat;
    const std::int64_t cashFirst = inventory_money(pool.inventory(s.npc[first]));
    const std::int64_t cashSecond = inventory_money(pool.inventory(s.npc[second]));
    if (cashSecond <= 0) return static_cast<std::uint8_t>(DiceStartSaid::PartnerBroke);
    if (cashFirst <= 0) return static_cast<std::uint8_t>(DiceStartSaid::SelfBroke);
    const std::int64_t minCash = cashFirst < cashSecond ? cashFirst : cashSecond;
    const std::int64_t div = r.stake_div > 0 ? r.stake_div : 1;
    std::int64_t stake = minCash / div;
    if (stake < 1) stake = 1;
    if (stake > minCash) stake = minCash;
    if (stake > 0x7FFFFFFF) stake = 0x7FFFFFFF;
    d.stake = static_cast<std::int32_t>(stake);
    b.activeSeat = first;
    b.winner = kNoSeat;
    b.paid = 0;
    b.endReason = SessionEndReason::None;
    s.phase = SessionPhase::Live;
    return static_cast<std::uint8_t>(DiceStartSaid::Ready);
}

std::uint8_t dice_move(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat,
                       std::uint8_t move) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    DiceState& d = reg.get<DiceState>(session);
    const ProgramDiceRow& r = row_of(s);
    if (s.phase != SessionPhase::Live || seat >= s.seats) return kProgramNoSaid;
    const std::uint8_t other = other_seat(seat);
    switch (static_cast<DiceMove>(move)) {
        case DiceMove::Roll:
            if (seat != b.activeSeat || d.held[seat] != 0) return kProgramNoSaid;
            cast_dice(s, d, r, seat);
            if (d.score[seat] <= r.target)
                return static_cast<std::uint8_t>(DiceRollSaid::Rolled);
            settle_dice(s, b, d, pool, other);
            return static_cast<std::uint8_t>(DiceRollSaid::Bust);
        case DiceMove::Hold: {
            if (seat != b.activeSeat || d.held[seat] != 0 || d.rolls[seat] == 0)
                return kProgramNoSaid;
            d.held[seat] = 1;
            if (d.held[other] == 0) {
                b.activeSeat = other;
                return kProgramNoSaid;
            }
            const std::int32_t my = d.score[seat];
            const std::int32_t their = d.score[other];
            if (my == their) {
                settle_dice(s, b, d, pool, kNoSeat);
                return static_cast<std::uint8_t>(DiceHoldSaid::Draw);
            }
            const bool win = my > their;
            settle_dice(s, b, d, pool, win ? seat : other);
            return static_cast<std::uint8_t>(win ? DiceHoldSaid::Win : DiceHoldSaid::Lose);
        }
        case DiceMove::Leave:
            settle_dice(s, b, d, pool, other);
            return static_cast<std::uint8_t>(DiceLeaveSaid::Lost);
        case DiceMove::Start:
        case DiceMove::Count: break;
    }
    return kProgramNoSaid;
}

std::uint8_t dice_ai_move(const Registry& reg, const NpcPool&, Entity session, std::uint8_t seat) {
    const Session* s = reg.try_get<const Session>(session);
    const SessionBoard* b = reg.try_get<const SessionBoard>(session);
    const DiceState* d = reg.try_get<const DiceState>(session);
    if (s == nullptr || b == nullptr || d == nullptr) return kNoMove;
    if (s->phase != SessionPhase::Live || seat >= s->seats || seat != b->activeSeat)
        return kNoMove;
    if (d->held[seat] != 0) return kNoMove;
    const ProgramDiceRow& r = row_of(*s);
    if (d->rolls[seat] == 0) return static_cast<std::uint8_t>(DiceMove::Roll);
    if (static_cast<std::int32_t>(d->rolls[seat]) >= r.guard)
        return static_cast<std::uint8_t>(DiceMove::Hold);
    const std::uint8_t other = other_seat(seat);
    const std::int32_t my = d->score[seat];
    if (d->held[other] != 0) {
        const std::int32_t their = d->score[other];
        if (my > their) return static_cast<std::uint8_t>(DiceMove::Hold);
        if (my == their && my >= r.hold) return static_cast<std::uint8_t>(DiceMove::Hold);
        return static_cast<std::uint8_t>(DiceMove::Roll);
    }
    return static_cast<std::uint8_t>(my >= r.hold ? DiceMove::Hold : DiceMove::Roll);
}

std::int32_t dice_slot(const Registry& reg, Entity session, std::uint8_t seat,
                       std::uint8_t slot) {
    const DiceState* d = reg.try_get<const DiceState>(session);
    if (d == nullptr || seat >= kProgramSeats) return 0;
    const std::uint8_t other = other_seat(seat);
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
