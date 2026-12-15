#include "game/programs/tape_decrypt.h"

#include "core/rng.h"

namespace giga::game {

namespace {

static_assert(kProgramSeats >= 2);

constexpr std::uint8_t other_seat(std::uint8_t seat) {
    return seat == 0 ? 1 : 0;
}

const ProgramTapeDecryptRow& row_of(const Session& s) {
    return kProgramTapeDecryptRows[kProgramRow[s.program]];
}

std::uint8_t clamp_len(const ProgramTapeDecryptRow& r) {
    if (r.len <= 1) return 1;
    if (r.len >= static_cast<std::int32_t>(kTapeMaxTracks)) return kTapeMaxTracks;
    return static_cast<std::uint8_t>(r.len);
}

std::uint8_t clamp_shifts(const ProgramTapeDecryptRow& r) {
    if (r.shifts <= 2) return 2;
    if (r.shifts >= 10) return 10;
    return static_cast<std::uint8_t>(r.shifts);
}

std::uint8_t clamp_turns(const ProgramTapeDecryptRow& r) {
    if (r.turns <= 1) return 1;
    if (r.turns >= 16) return 16;
    return static_cast<std::uint8_t>(r.turns);
}

void score_guess(const std::uint8_t* secret, const std::uint8_t* guess, std::uint8_t len,
                 std::uint8_t shifts, std::uint8_t& exactOut, std::uint8_t& nearOut) {
    std::uint8_t exact = 0;
    std::uint8_t secHist[10]{};
    std::uint8_t gueHist[10]{};
    for (std::uint8_t i = 0; i < len; ++i) {
        if (secret[i] == guess[i]) {
            ++exact;
        } else {
            if (secret[i] < shifts) ++secHist[secret[i]];
            if (guess[i] < shifts) ++gueHist[guess[i]];
        }
    }
    std::uint8_t near = 0;
    for (std::uint8_t v = 0; v < shifts; ++v) {
        near = static_cast<std::uint8_t>(near + (secHist[v] < gueHist[v] ? secHist[v] : gueHist[v]));
    }
    exactOut = exact;
    nearOut = near;
}

void roll_ai_plan(Session& s, TapeDecryptState& d, const ProgramTapeDecryptRow& r,
                  std::uint8_t seat) {
    const std::uint8_t len = clamp_len(r);
    const std::uint8_t shifts = clamp_shifts(r);
    const std::uint8_t turns = clamp_turns(r);
    const std::uint8_t used = d.turnsUsed[seat];
    for (std::uint8_t i = 0; i < len; ++i) {
        if (used > 0 && d.guess[seat][i] == d.secret[seat][i]) {
            d.aiTarget[seat][i] = d.secret[seat][i];
            continue;
        }
        s.rng = hash_u32(s.rng + 1u);
        const std::uint32_t lockPct =
            static_cast<std::uint32_t>(20 + (static_cast<std::uint32_t>(used) * 65u) / turns);
        if (rand_below(s.rng, 100u) < lockPct) {
            d.aiTarget[seat][i] = d.secret[seat][i];
        } else {
            s.rng = hash_u32(s.rng + 1u);
            d.aiTarget[seat][i] = static_cast<std::uint8_t>(rand_below(s.rng, shifts));
        }
    }
    d.aiPlanned[seat] = 1;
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

std::uint8_t resolve_winner(const TapeDecryptState& d, std::uint8_t a, std::uint8_t b) {
    if (d.cracked[a] != d.cracked[b]) return d.cracked[a] != 0 ? a : b;
    if (d.cracked[a] != 0) {
        if (d.turnsUsed[a] != d.turnsUsed[b]) return d.turnsUsed[a] < d.turnsUsed[b] ? a : b;
        return kNoSeat;
    }
    if (d.bestExact[a] != d.bestExact[b]) return d.bestExact[a] > d.bestExact[b] ? a : b;
    return kNoSeat;
}

std::uint8_t tape_decrypt_forfeit(Registry& reg, NpcPool& pool, Entity session,
                                  std::uint8_t seat) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    TapeDecryptState& d = reg.get<TapeDecryptState>(session);
    if (seat >= s.seats) return kProgramNoSaid;
    settle_tape(s, b, d, pool, other_seat(seat));
    return static_cast<std::uint8_t>(TapeDecryptLeaveSaid::Lost);
}

void tape_decrypt_abort(Registry& reg, Entity session) {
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

std::uint8_t tape_decrypt_outcome_for(const Registry& reg, Entity session, std::uint8_t seat) {
    const TapeDecryptState* d = reg.try_get<const TapeDecryptState>(session);
    if (d == nullptr || seat >= kProgramSeats) return kProgramNoSaid;
    if (d->winner >= kProgramSeats) return static_cast<std::uint8_t>(TapeDecryptSubmitSaid::Draw);
    return static_cast<std::uint8_t>(
        d->winner == seat ? TapeDecryptSubmitSaid::Win : TapeDecryptSubmitSaid::Lose);
}

std::int32_t pack_code(const std::uint8_t* guess, std::uint8_t len) {
    std::int32_t code = 0;
    for (std::uint8_t i = 0; i < len; ++i) {
        code = code * 10 + static_cast<std::int32_t>(guess[i]);
    }
    return code;
}

} // namespace

std::uint8_t tape_decrypt_start(Registry& reg, NpcPool& pool, Entity session) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    const ProgramTapeDecryptRow& r = row_of(s);
    TapeDecryptState& d = reg.emplace_or_replace<TapeDecryptState>(session);
    reg.emplace_or_replace<SessionProgramHooks>(
        session, SessionProgramHooks{&tape_decrypt_ai_move, &tape_decrypt_forfeit,
                                     &tape_decrypt_abort, &tape_decrypt_outcome_for});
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
    const std::uint8_t len = clamp_len(r);
    const std::uint8_t shifts = clamp_shifts(r);
    for (std::uint8_t seat = 0; seat < s.seats && seat < kProgramSeats; ++seat) {
        for (std::uint8_t i = 0; i < len; ++i) {
            s.rng = hash_u32(s.rng + 1u);
            d.secret[seat][i] = static_cast<std::uint8_t>(rand_below(s.rng, shifts));
            d.guess[seat][i] = 0;
        }
        roll_ai_plan(s, d, r, seat);
    }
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
    if (s.phase != SessionPhase::Live || seat >= s.seats) return kProgramNoSaid;
    const std::uint8_t other = other_seat(seat);
    const std::uint8_t len = clamp_len(r);
    const std::uint8_t shifts = clamp_shifts(r);
    const std::uint8_t turns = clamp_turns(r);
    const auto mv = static_cast<TapeDecryptMove>(move);
    if (mv == TapeDecryptMove::Leave) {
        settle_tape(s, b, d, pool, other);
        return static_cast<std::uint8_t>(TapeDecryptLeaveSaid::Lost);
    }
    if (seat != b.activeSeat || d.done[seat] != 0) return kProgramNoSaid;
    switch (mv) {
        case TapeDecryptMove::Shift0:
        case TapeDecryptMove::Shift1:
        case TapeDecryptMove::Shift2:
        case TapeDecryptMove::Shift3: {
            const std::uint8_t track = static_cast<std::uint8_t>(
                static_cast<std::uint8_t>(mv) - static_cast<std::uint8_t>(TapeDecryptMove::Shift0));
            if (track >= len) return kProgramNoSaid;
            d.guess[seat][track] = static_cast<std::uint8_t>((d.guess[seat][track] + 1u) % shifts);
            return static_cast<std::uint8_t>(TapeDecryptShift0Said::Dialed);
        }
        case TapeDecryptMove::Submit: {
            std::uint8_t exact = 0;
            std::uint8_t near = 0;
            score_guess(d.secret[seat], d.guess[seat], len, shifts, exact, near);
            d.lastExact[seat] = exact;
            d.lastNear[seat] = near;
            if (exact > d.bestExact[seat]) d.bestExact[seat] = exact;
            ++d.turnsUsed[seat];
            const bool cracked = exact == len;
            const bool exhausted = d.turnsUsed[seat] >= turns;
            if (!cracked && !exhausted) {
                roll_ai_plan(s, d, r, seat);
                return static_cast<std::uint8_t>(TapeDecryptSubmitSaid::Checked);
            }
            d.done[seat] = 1;
            if (cracked) d.cracked[seat] = 1;
            if (d.done[other] == 0) {
                b.activeSeat = other;
                return static_cast<std::uint8_t>(
                    cracked ? TapeDecryptSubmitSaid::Cracked : TapeDecryptSubmitSaid::Exhausted);
            }
            const std::uint8_t winSeat = resolve_winner(d, seat, other);
            settle_tape(s, b, d, pool, winSeat);
            if (winSeat >= s.seats) return static_cast<std::uint8_t>(TapeDecryptSubmitSaid::Draw);
            return static_cast<std::uint8_t>(
                winSeat == seat ? TapeDecryptSubmitSaid::Win : TapeDecryptSubmitSaid::Lose);
        }
        case TapeDecryptMove::Start:
        case TapeDecryptMove::Leave:
        case TapeDecryptMove::Count:
            break;
    }
    return kProgramNoSaid;
}

std::uint8_t tape_decrypt_ai_move(const Registry& reg, const NpcPool&, Entity session,
                                  std::uint8_t seat) {
    const Session* s = reg.try_get<const Session>(session);
    const SessionBoard* b = reg.try_get<const SessionBoard>(session);
    const TapeDecryptState* d = reg.try_get<const TapeDecryptState>(session);
    if (s == nullptr || b == nullptr || d == nullptr) return kNoMove;
    if (s->phase != SessionPhase::Live || seat >= s->seats || seat != b->activeSeat)
        return kNoMove;
    if (d->done[seat] != 0) return kNoMove;
    const ProgramTapeDecryptRow& r = row_of(*s);
    const std::uint8_t len = clamp_len(r);
    if (d->aiPlanned[seat] != 0) {
        for (std::uint8_t i = 0; i < len; ++i) {
            if (d->guess[seat][i] != d->aiTarget[seat][i]) {
                return static_cast<std::uint8_t>(
                    static_cast<std::uint8_t>(TapeDecryptMove::Shift0) + i);
            }
        }
    }
    return static_cast<std::uint8_t>(TapeDecryptMove::Submit);
}

std::int32_t tape_decrypt_slot(const Registry& reg, Entity session, std::uint8_t seat,
                               std::uint8_t slot) {
    const Session* s = reg.try_get<const Session>(session);
    const TapeDecryptState* d = reg.try_get<const TapeDecryptState>(session);
    if (s == nullptr || d == nullptr || seat >= kProgramSeats) return 0;
    const ProgramTapeDecryptRow& r = row_of(*s);
    const std::uint8_t other = other_seat(seat);
    const std::uint8_t len = clamp_len(r);
    const std::uint8_t turns = clamp_turns(r);
    switch (static_cast<TapeDecryptSlot>(slot)) {
        case TapeDecryptSlot::TdStake:     return d->stake;
        case TapeDecryptSlot::TdCode:      return pack_code(d->guess[seat], len);
        case TapeDecryptSlot::TdExact:     return d->lastExact[seat];
        case TapeDecryptSlot::TdNear:      return d->lastNear[seat];
        case TapeDecryptSlot::TdTurnsLeft:
            return turns > d->turnsUsed[seat] ? static_cast<std::int32_t>(turns - d->turnsUsed[seat]) : 0;
        case TapeDecryptSlot::TdBest:      return d->bestExact[seat];
        case TapeDecryptSlot::TdTheirBest: return d->bestExact[other];
        case TapeDecryptSlot::TdPaid:      return d->paid;
        case TapeDecryptSlot::Count:       break;
    }
    return 0;
}

} // namespace giga::game
