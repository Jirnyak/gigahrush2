#include "game/programs/tape_decrypt.h"

#include "core/rng.h"

namespace giga::game {

std::uint8_t tape_dist(std::uint8_t from, std::uint8_t to, std::uint8_t bits) {
    const std::uint8_t mask = tape_full(bits);
    std::uint8_t dist[256];
    for (std::uint32_t i = 0; i < 256; ++i) dist[i] = 0xFF;
    dist[to & mask] = 0;
    for (std::uint8_t round = 0; round < 8; ++round) {
        bool changed = false;
        for (std::uint32_t m = 0; m <= mask; ++m) {
            if (dist[m] != round) continue;
            for (std::uint8_t op = 0; op < 3; ++op) {
                const std::uint8_t nm = tape_apply(static_cast<std::uint8_t>(m), op, bits);
                if (dist[nm] > static_cast<std::uint8_t>(round + 1u)) {
                    dist[nm] = static_cast<std::uint8_t>(round + 1u);
                    changed = true;
                }
            }
        }
        if (!changed) break;
    }
    return dist[from & mask];
}

namespace {

static_assert(kProgramSeats >= 2);

constexpr std::uint8_t other_seat(std::uint8_t seat) {
    return seat == 0 ? 1 : 0;
}

const ProgramTapeDecryptRow& row_of(const Session& s) {
    return kProgramTapeDecryptRows[kProgramRow[s.program]];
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

std::uint8_t draw_bits(Session& s, std::uint8_t bits) {
    return static_cast<std::uint8_t>(draw_u8(s, 1u << bits) & tape_full(bits));
}

void settle_tape(Session& s, SessionBoard& b, TapeDecryptState& d, NpcPool& pool,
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

std::uint8_t tape_forfeit(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    TapeDecryptState& d = reg.get<TapeDecryptState>(session);
    if (seat >= s.seats) return kProgramNoSaid;
    settle_tape(s, b, d, pool, other_seat(seat));
    return static_cast<std::uint8_t>(TapeDecryptLeaveSaid::Lost);
}

void tape_abort(Registry& reg, Entity session) {
    if (Session* s = reg.try_get<Session>(session)) s->phase = SessionPhase::Over;
    if (SessionBoard* b = reg.try_get<SessionBoard>(session)) {
        b->activeSeat = kNoSeat;
        b->winner = kNoSeat;
        b->paid = 0;
        b->endReason = SessionEndReason::SeatDead;
    }
    if (TapeDecryptState* d = reg.try_get<TapeDecryptState>(session)) {
        d->settled = 1;
        d->winner = kNoSeat;
        d->paid = 0;
    }
}

std::uint8_t tape_outcome_for(const Registry& reg, Entity session, std::uint8_t seat) {
    const TapeDecryptState* d = reg.try_get<const TapeDecryptState>(session);
    if (d == nullptr || seat >= kProgramSeats) return kProgramNoSaid;
    if (d->winner >= kProgramSeats) return static_cast<std::uint8_t>(TapeDecryptCommitSaid::Lose);
    return static_cast<std::uint8_t>(d->winner == seat ? TapeDecryptCommitSaid::Win
                                                      : TapeDecryptCommitSaid::Lose);
}

} // namespace

std::uint8_t tape_decrypt_start(Registry& reg, NpcPool& pool, Entity session) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    const ProgramTapeDecryptRow& r = row_of(s);
    TapeDecryptState& d = reg.emplace_or_replace<TapeDecryptState>(session);
    reg.emplace_or_replace<SessionProgramHooks>(
        session,
        SessionProgramHooks{&tape_decrypt_ai_move, &tape_forfeit, &tape_abort, &tape_outcome_for});
    const std::uint8_t first = b.firstSeat < s.seats ? b.firstSeat : 0;
    const std::uint8_t second = other_seat(first);
    b.activeSeat = kNoSeat;
    const std::int64_t cashFirst = inventory_money(pool.inventory(s.npc[first]));
    const std::int64_t cashSecond = inventory_money(pool.inventory(s.npc[second]));
    if (cashSecond <= 0) return static_cast<std::uint8_t>(TapeDecryptStartSaid::PartnerBroke);
    if (cashFirst <= 0) return static_cast<std::uint8_t>(TapeDecryptStartSaid::SelfBroke);
    const std::int64_t minCash = cashFirst < cashSecond ? cashFirst : cashSecond;
    const std::int64_t div = r.stake_div > 0 ? r.stake_div : 1;
    std::int64_t stake = minCash / div;
    if (stake < 1) stake = 1;
    if (stake > minCash) stake = minCash;
    if (stake > 0x7FFFFFFF) stake = 0x7FFFFFFF;
    d.stake = static_cast<std::int32_t>(stake);
    const std::uint8_t bits = static_cast<std::uint8_t>(clamp_i32(r.bits, 1, 8));
    d.target = draw_bits(s, bits);
    const std::int32_t lo = clamp_i32(r.scramble_lo, 1, r.moves);
    const std::int32_t hi = clamp_i32(r.scramble_hi, lo, r.moves);
    const std::uint8_t k = static_cast<std::uint8_t>(
        lo + draw_u8(s, static_cast<std::uint32_t>(hi - lo + 1)));
    std::uint8_t cur = d.target;
    for (std::uint8_t i = 0; i < k; ++i) {
        cur = tape_apply(cur, static_cast<std::uint8_t>(draw_u8(s, 3)), bits);
    }
    d.cur = cur;
    d.moves_left = r.moves;
    d.ops = 0;
    d.winner = kNoSeat;
    d.settled = 0;
    b.activeSeat = first;
    b.winner = kNoSeat;
    b.paid = 0;
    b.endReason = SessionEndReason::None;
    s.phase = SessionPhase::Live;
    return static_cast<std::uint8_t>(TapeDecryptStartSaid::Ready);
}

std::uint8_t tape_decrypt_move(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat,
                               std::uint8_t move) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    TapeDecryptState& d = reg.get<TapeDecryptState>(session);
    const ProgramTapeDecryptRow& r = row_of(s);
    if (s.phase != SessionPhase::Live || seat >= s.seats || d.settled != 0) return kProgramNoSaid;
    const std::uint8_t bits = static_cast<std::uint8_t>(clamp_i32(r.bits, 1, 8));
    switch (static_cast<TapeDecryptMove>(move)) {
        case TapeDecryptMove::ShiftL:
        case TapeDecryptMove::ShiftR:
        case TapeDecryptMove::Invert: {
            if (seat != b.activeSeat) return kProgramNoSaid;
            const std::uint8_t op = move == static_cast<std::uint8_t>(TapeDecryptMove::ShiftL)   ? 0
                                    : move == static_cast<std::uint8_t>(TapeDecryptMove::ShiftR) ? 1
                                                                                          : 2;
            d.cur = tape_apply(d.cur, op, bits);
            --d.moves_left;
            ++d.ops;
            const bool lastMove = d.moves_left <= 0;
            if (lastMove) settle_tape(s, b, d, pool, other_seat(seat));
            else b.activeSeat = other_seat(seat);
            if (move == static_cast<std::uint8_t>(TapeDecryptMove::ShiftL)) {
                return static_cast<std::uint8_t>(lastMove ? TapeDecryptShiftLSaid::Over
                                                          : TapeDecryptShiftLSaid::Shifted);
            }
            if (move == static_cast<std::uint8_t>(TapeDecryptMove::ShiftR)) {
                return static_cast<std::uint8_t>(lastMove ? TapeDecryptShiftRSaid::Over
                                                          : TapeDecryptShiftRSaid::Shifted);
            }
            return static_cast<std::uint8_t>(lastMove ? TapeDecryptInvertSaid::Over
                                                      : TapeDecryptInvertSaid::Shifted);
        }
        case TapeDecryptMove::Commit:
            if (seat != b.activeSeat) return kProgramNoSaid;
            if (d.cur == d.target) {
                settle_tape(s, b, d, pool, seat);
                return static_cast<std::uint8_t>(TapeDecryptCommitSaid::Win);
            }
            settle_tape(s, b, d, pool, other_seat(seat));
            return static_cast<std::uint8_t>(TapeDecryptCommitSaid::Lose);
        case TapeDecryptMove::Leave:
            settle_tape(s, b, d, pool, other_seat(seat));
            return static_cast<std::uint8_t>(TapeDecryptLeaveSaid::Lost);
        case TapeDecryptMove::Start:
        case TapeDecryptMove::Count: break;
    }
    return kProgramNoSaid;
}

std::uint8_t tape_decrypt_ai_move(const Registry& reg, const NpcPool& pool, Entity session,
                                  std::uint8_t seat) {
    (void)pool;
    const Session* s = reg.try_get<const Session>(session);
    const SessionBoard* b = reg.try_get<const SessionBoard>(session);
    const TapeDecryptState* d = reg.try_get<const TapeDecryptState>(session);
    if (s == nullptr || b == nullptr || d == nullptr) return kNoMove;
    if (s->phase != SessionPhase::Live || seat >= s->seats || seat != b->activeSeat) return kNoMove;
    const ProgramTapeDecryptRow& r = row_of(*s);
    const std::uint8_t bits = static_cast<std::uint8_t>(clamp_i32(r.bits, 1, 8));
    if (d->cur == d->target) return static_cast<std::uint8_t>(TapeDecryptMove::Commit);
    std::uint8_t bestOp = 0xFF;
    std::uint8_t bestDist = tape_dist(d->cur, d->target, bits);
    for (std::uint8_t op = 0; op < 3; ++op) {
        const std::uint8_t nd = tape_dist(tape_apply(d->cur, op, bits), d->target, bits);
        if (nd < bestDist) {
            bestDist = nd;
            bestOp = op;
        }
    }
    if (bestOp == 0xFF) bestOp = 0;
    return static_cast<std::uint8_t>(bestOp == 0   ? TapeDecryptMove::ShiftL
                                     : bestOp == 1 ? TapeDecryptMove::ShiftR
                                                   : TapeDecryptMove::Invert);
}

std::int32_t tape_decrypt_slot(const Registry& reg, Entity session, std::uint8_t seat,
                               std::uint8_t slot) {
    const Session* s = reg.try_get<const Session>(session);
    const TapeDecryptState* d = reg.try_get<const TapeDecryptState>(session);
    if (d == nullptr || s == nullptr || seat >= kProgramSeats) return 0;
    const ProgramTapeDecryptRow& r = row_of(*s);
    const std::uint8_t bits = static_cast<std::uint8_t>(clamp_i32(r.bits, 1, 8));
    switch (static_cast<TapeDecryptSlot>(slot)) {
        case TapeDecryptSlot::TapeWager:   return d->stake;
        case TapeDecryptSlot::TapeTarget:  return d->target;
        case TapeDecryptSlot::TapeCurrent: return d->cur;
        case TapeDecryptSlot::TapeMoves:   return d->moves_left;
        case TapeDecryptSlot::TapeMatched: return tape_matched(d->cur, d->target, bits);
        case TapeDecryptSlot::TapePayout:  return d->paid;
        case TapeDecryptSlot::TapeBits:    return bits;
        case TapeDecryptSlot::Count: break;
    }
    return 0;
}

} // namespace giga::game
