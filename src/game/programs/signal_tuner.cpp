#include "game/programs/signal_tuner.h"

#include "core/rng.h"

namespace giga::game {

std::int32_t tuner_snr_of(const std::uint8_t* freq, const std::uint8_t* target,
                          std::int32_t range) {
    if (range <= 0) return 100;
    std::int32_t err = 0;
    for (std::uint8_t i = 0; i < 3; ++i) {
        const std::int32_t d = freq[i] - target[i];
        err += d < 0 ? -d : d;
    }
    if (err >= range) return 0;
    return ((range - err) * 100) / range;
}

namespace {

constexpr std::uint8_t other_seat(std::uint8_t seat) {
    return seat == 0 ? 1 : 0;
}

const ProgramSignalTunerRow& row_of(const Session& s) {
    return kProgramSignalTunerRows[kProgramRow[s.program]];
}

std::int32_t clamp_i32(std::int32_t v, std::int32_t lo, std::int32_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

std::uint8_t draw_u8(Session& s, std::uint32_t bound) {
    s.rng = hash_u32(s.rng + 1u);
    return static_cast<std::uint8_t>(rand_below(s.rng, bound));
}

void settle_tuner(Session& s, SessionBoard& b, SignalTunerState& d, NpcPool& pool,
                  std::uint8_t winner) {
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

std::uint8_t tuner_forfeit(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    SignalTunerState& d = reg.get<SignalTunerState>(session);
    if (seat >= s.seats) return kProgramNoSaid;
    settle_tuner(s, b, d, pool, other_seat(seat));
    return static_cast<std::uint8_t>(SignalTunerLeaveSaid::Lost);
}

void tuner_abort(Registry& reg, Entity session) {
    if (Session* s = reg.try_get<Session>(session)) s->phase = SessionPhase::Over;
    if (SessionBoard* b = reg.try_get<SessionBoard>(session)) {
        b->activeSeat = kNoSeat;
        b->winner = kNoSeat;
        b->paid = 0;
        b->endReason = SessionEndReason::SeatDead;
    }
    if (SignalTunerState* d = reg.try_get<SignalTunerState>(session)) {
        d->settled = 1;
        d->winner = kNoSeat;
        d->paid = 0;
    }
}

std::uint8_t tuner_outcome_for(const Registry& reg, Entity session, std::uint8_t seat) {
    const SignalTunerState* d = reg.try_get<const SignalTunerState>(session);
    if (d == nullptr || seat >= kProgramSeats) return kProgramNoSaid;
    if (d->winner >= kProgramSeats) return static_cast<std::uint8_t>(SignalTunerCommitSaid::Lose);
    return static_cast<std::uint8_t>(d->winner == seat ? SignalTunerCommitSaid::Win
                                                       : SignalTunerCommitSaid::Lose);
}

enum class Turn : std::uint8_t { Step = 0, Coarse, Commit, None };

Turn turn_kind(std::uint8_t move) {
    if (move >= tuner_up_base && move < tuner_up_base + 6u) return Turn::Step;
    if (move >= tuner_coarse_base && move < tuner_coarse_base + 3u) return Turn::Coarse;
    if (move == static_cast<std::uint8_t>(SignalTunerMove::Commit)) return Turn::Commit;
    return Turn::None;
}

std::uint8_t tuner_apply(SignalTunerState& d, std::uint8_t move) {
    if (move >= tuner_up_base && move < tuner_up_base + 6u) {
        const std::uint8_t ch = static_cast<std::uint8_t>((move - tuner_up_base) / 2u);
        const bool up = ((move - tuner_up_base) & 1u) == 0u;
        if (up && d.freq[ch] < d.range - 1) ++d.freq[ch];
        if (!up && d.freq[ch] > 0) --d.freq[ch];
        return ch;
    }
    if (move >= tuner_coarse_base && move < tuner_coarse_base + 3u) {
        const std::uint8_t ch = static_cast<std::uint8_t>(move - tuner_coarse_base);
        const std::int32_t step = d.range / 4 > 1 ? d.range / 4 : 1;
        const std::int32_t want = d.freq[ch] + step;
        d.freq[ch] = static_cast<std::uint8_t>(want > d.range - 1 ? d.range - 1 : want);
        return ch;
    }
    return 0xFF;
}

} // namespace

std::uint8_t signal_tuner_start(Registry& reg, NpcPool& pool, Entity session) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    const ProgramSignalTunerRow& r = row_of(s);
    SignalTunerState& d = reg.emplace_or_replace<SignalTunerState>(session);
    reg.emplace_or_replace<SessionProgramHooks>(
        session, SessionProgramHooks{&signal_tuner_ai_move, &tuner_forfeit, &tuner_abort,
                                     &tuner_outcome_for});
    const std::uint8_t first = b.firstSeat < s.seats ? b.firstSeat : 0;
    const std::uint8_t second = other_seat(first);
    b.activeSeat = kNoSeat;
    const std::int64_t cashFirst = inventory_money(pool.inventory(s.npc[first]));
    const std::int64_t cashSecond = inventory_money(pool.inventory(s.npc[second]));
    if (cashSecond <= 0) return static_cast<std::uint8_t>(SignalTunerStartSaid::PartnerBroke);
    if (cashFirst <= 0) return static_cast<std::uint8_t>(SignalTunerStartSaid::SelfBroke);
    const std::int64_t minCash = cashFirst < cashSecond ? cashFirst : cashSecond;
    const std::int64_t div = r.stake_div > 0 ? r.stake_div : 1;
    std::int64_t stake = minCash / div;
    if (stake < 1) stake = 1;
    if (stake > minCash) stake = minCash;
    if (stake > 0x7FFFFFFF) stake = 0x7FFFFFFF;
    d.stake = static_cast<std::int32_t>(stake);
    d.range = clamp_i32(r.range, 2, 255);
    for (std::uint8_t i = 0; i < 3; ++i) {
        d.target[i] = static_cast<std::uint8_t>(draw_u8(s, static_cast<std::uint32_t>(d.range)));
        d.freq[i] = static_cast<std::uint8_t>(draw_u8(s, static_cast<std::uint32_t>(d.range)));
    }
    d.snr = tuner_snr_of(d.freq, d.target, d.range);
    d.moves_left = r.moves;
    d.winner = kNoSeat;
    d.settled = 0;
    b.activeSeat = first;
    b.winner = kNoSeat;
    b.paid = 0;
    b.endReason = SessionEndReason::None;
    s.phase = SessionPhase::Live;
    return static_cast<std::uint8_t>(SignalTunerStartSaid::Ready);
}

std::uint8_t signal_tuner_move(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat,
                               std::uint8_t move) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    SignalTunerState& d = reg.get<SignalTunerState>(session);
    const ProgramSignalTunerRow& r = row_of(s);
    if (s.phase != SessionPhase::Live || seat >= s.seats || d.settled != 0) return kProgramNoSaid;
    const Turn kind = turn_kind(move);
    if (kind == Turn::None) return kProgramNoSaid;
    if (seat != b.activeSeat) return kProgramNoSaid;
    if (kind == Turn::Commit) {
        if (d.snr >= r.lock_pct) {
            settle_tuner(s, b, d, pool, seat);
            return static_cast<std::uint8_t>(SignalTunerCommitSaid::Win);
        }
        settle_tuner(s, b, d, pool, other_seat(seat));
        return static_cast<std::uint8_t>(SignalTunerCommitSaid::Lose);
    }
    tuner_apply(d, move);
    d.snr = tuner_snr_of(d.freq, d.target, d.range);
    --d.moves_left;
    if (d.snr >= r.lock_pct) {
        settle_tuner(s, b, d, pool, seat);
        return static_cast<std::uint8_t>(SignalTunerCommitSaid::Win);
    }
    const bool lastMove = d.moves_left <= 0;
    if (lastMove) settle_tuner(s, b, d, pool, other_seat(seat));
    else b.activeSeat = other_seat(seat);
    return static_cast<std::uint8_t>(lastMove ? SignalTunerUp0Said::Over
                                              : SignalTunerUp0Said::Tuned);
}

std::uint8_t signal_tuner_ai_move(const Registry& reg, const NpcPool& pool, Entity session,
                                  std::uint8_t seat) {
    (void)pool;
    const Session* s = reg.try_get<const Session>(session);
    const SessionBoard* b = reg.try_get<const SessionBoard>(session);
    const SignalTunerState* d = reg.try_get<const SignalTunerState>(session);
    if (s == nullptr || b == nullptr || d == nullptr) return kNoMove;
    if (s->phase != SessionPhase::Live || seat >= s->seats || seat != b->activeSeat) return kNoMove;
    const ProgramSignalTunerRow& r = row_of(*s);
    if (d->snr >= r.lock_pct) return static_cast<std::uint8_t>(SignalTunerMove::Commit);
    const std::int32_t range = d->range;
    std::int32_t bestErr = range * 3;
    std::uint8_t bestMove = static_cast<std::uint8_t>(SignalTunerMove::Leave);
    const std::uint8_t trial[12] = {
        static_cast<std::uint8_t>(SignalTunerMove::Up0),
        static_cast<std::uint8_t>(SignalTunerMove::Down0),
        static_cast<std::uint8_t>(SignalTunerMove::Up1),
        static_cast<std::uint8_t>(SignalTunerMove::Down1),
        static_cast<std::uint8_t>(SignalTunerMove::Up2),
        static_cast<std::uint8_t>(SignalTunerMove::Down2),
        static_cast<std::uint8_t>(SignalTunerMove::Coarse0),
        static_cast<std::uint8_t>(SignalTunerMove::Coarse1),
        static_cast<std::uint8_t>(SignalTunerMove::Coarse2),
    };
    for (const std::uint8_t mv : trial) {
        SignalTunerState probe = *d;
        tuner_apply(probe, mv);
        const std::int32_t err =
            range * 3 - tuner_snr_of(probe.freq, probe.target, probe.range);
        if (err < bestErr) {
            bestErr = err;
            bestMove = mv;
        }
    }
    if (bestMove == static_cast<std::uint8_t>(SignalTunerMove::Leave)) {
        return static_cast<std::uint8_t>(SignalTunerMove::Commit);
    }
    return bestMove;
}

std::int32_t signal_tuner_slot(const Registry& reg, Entity session, std::uint8_t seat,
                               std::uint8_t slot) {
    const SignalTunerState* d = reg.try_get<const SignalTunerState>(session);
    if (d == nullptr || seat >= kProgramSeats) return 0;
    switch (static_cast<SignalTunerSlot>(slot)) {
        case SignalTunerSlot::TunerWager:   return d->stake;
        case SignalTunerSlot::TunerFreq0:   return d->freq[0];
        case SignalTunerSlot::TunerFreq1:   return d->freq[1];
        case SignalTunerSlot::TunerFreq2:   return d->freq[2];
        case SignalTunerSlot::TunerTarget0: return d->target[0];
        case SignalTunerSlot::TunerTarget1: return d->target[1];
        case SignalTunerSlot::TunerTarget2: return d->target[2];
        case SignalTunerSlot::TunerSnr:     return d->snr;
        case SignalTunerSlot::TunerMoves:   return d->moves_left;
        case SignalTunerSlot::TunerPayout:  return d->paid;
        case SignalTunerSlot::TunerRange:   return d->range;
        case SignalTunerSlot::Count: break;
    }
    return 0;
}

} // namespace giga::game
