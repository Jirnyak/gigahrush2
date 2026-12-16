#include "game/programs/valve_balance.h"

#include "core/rng.h"

namespace giga::game {

bool valve_in_norm(const ValveBalanceState& d) {
    for (std::uint8_t i = 0; i < 4; ++i) {
        if (d.bar[i] < d.norm_lo || d.bar[i] > d.norm_hi) return false;
    }
    return true;
}

namespace {

constexpr std::uint8_t other_seat(std::uint8_t seat) {
    return seat == 0 ? 1 : 0;
}

const ProgramValveBalanceRow& row_of(const Session& s) {
    return kProgramValveBalanceRows[kProgramRow[s.program]];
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

void settle_valve(Session& s, SessionBoard& b, ValveBalanceState& d, NpcPool& pool,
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

std::uint8_t valve_forfeit(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    ValveBalanceState& d = reg.get<ValveBalanceState>(session);
    if (seat >= s.seats) return kProgramNoSaid;
    settle_valve(s, b, d, pool, other_seat(seat));
    return static_cast<std::uint8_t>(ValveBalanceLeaveSaid::Lost);
}

void valve_abort(Registry& reg, Entity session) {
    if (Session* s = reg.try_get<Session>(session)) s->phase = SessionPhase::Over;
    if (SessionBoard* b = reg.try_get<SessionBoard>(session)) {
        b->activeSeat = kNoSeat;
        b->winner = kNoSeat;
        b->paid = 0;
        b->endReason = SessionEndReason::SeatDead;
    }
    if (ValveBalanceState* d = reg.try_get<ValveBalanceState>(session)) {
        d->settled = 1;
        d->winner = kNoSeat;
        d->paid = 0;
    }
}

std::uint8_t valve_outcome_for(const Registry& reg, Entity session, std::uint8_t seat) {
    const ValveBalanceState* d = reg.try_get<const ValveBalanceState>(session);
    if (d == nullptr || seat >= kProgramSeats) return kProgramNoSaid;
    if (d->winner >= kProgramSeats) return static_cast<std::uint8_t>(ValveBalancePump0Said::Over);
    return static_cast<std::uint8_t>(d->winner == seat ? ValveBalancePump0Said::Bled
                                                       : ValveBalancePump0Said::Over);
}

enum class ValveTurn : std::uint8_t { Pump = 0, Drain, Link, Leave, None };

ValveTurn valve_turn_kind(std::uint8_t move) {
    if (move >= valve_pump_base && move < valve_pump_base + 4u) return ValveTurn::Pump;
    if (move >= valve_drain_base && move < valve_drain_base + 4u) return ValveTurn::Drain;
    if (move >= valve_link_base && move < valve_link_base + 4u) return ValveTurn::Link;
    if (move == static_cast<std::uint8_t>(ValveBalanceMove::Leave)) return ValveTurn::Leave;
    return ValveTurn::None;
}

void valve_apply(ValveBalanceState& d, std::uint8_t move, std::int32_t pump_step,
                 std::int32_t link_share) {
    if (move >= valve_pump_base && move < valve_pump_base + 4u) {
        const std::uint8_t i = static_cast<std::uint8_t>(move - valve_pump_base);
        d.bar[i] = clamp_i32(d.bar[i] + pump_step, 0, 100);
        return;
    }
    if (move >= valve_drain_base && move < valve_drain_base + 4u) {
        const std::uint8_t i = static_cast<std::uint8_t>(move - valve_drain_base);
        d.bar[i] = clamp_i32(d.bar[i] - pump_step, 0, 100);
        return;
    }
    if (move >= valve_link_base && move < valve_link_base + 4u) {
        const std::uint8_t i = static_cast<std::uint8_t>(move - valve_link_base);
        const std::uint8_t j = static_cast<std::uint8_t>((i + 1u) & 3u);
        const std::int32_t diff = d.bar[i] - d.bar[j];
        const std::int32_t flow = diff / link_share;
        d.bar[i] -= flow;
        d.bar[j] += flow;
    }
}

} // namespace

std::uint8_t valve_balance_start(Registry& reg, NpcPool& pool, Entity session) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    const ProgramValveBalanceRow& r = row_of(s);
    ValveBalanceState& d = reg.emplace_or_replace<ValveBalanceState>(session);
    reg.emplace_or_replace<SessionProgramHooks>(
        session, SessionProgramHooks{&valve_balance_ai_move, &valve_forfeit, &valve_abort,
                                     &valve_outcome_for});
    const std::uint8_t first = b.firstSeat < s.seats ? b.firstSeat : 0;
    const std::uint8_t second = other_seat(first);
    b.activeSeat = kNoSeat;
    const std::int64_t cashFirst = inventory_money(pool.inventory(s.npc[first]));
    const std::int64_t cashSecond = inventory_money(pool.inventory(s.npc[second]));
    if (cashSecond <= 0) return static_cast<std::uint8_t>(ValveBalanceStartSaid::PartnerBroke);
    if (cashFirst <= 0) return static_cast<std::uint8_t>(ValveBalanceStartSaid::SelfBroke);
    const std::int64_t minCash = cashFirst < cashSecond ? cashFirst : cashSecond;
    const std::int64_t div = r.stake_div > 0 ? r.stake_div : 1;
    std::int64_t stake = minCash / div;
    if (stake < 1) stake = 1;
    if (stake > minCash) stake = minCash;
    if (stake > 0x7FFFFFFF) stake = 0x7FFFFFFF;
    d.stake = static_cast<std::int32_t>(stake);
    d.norm_lo = clamp_i32(r.norm_lo, 1, 99);
    d.norm_hi = clamp_i32(r.norm_hi, d.norm_lo, 100);
    for (std::uint8_t i = 0; i < 4; ++i) {
        const std::int32_t side = i < 2 ? -1 : 1;
        const std::int32_t depth =
            static_cast<std::int32_t>(draw_u8(s, static_cast<std::uint32_t>(r.depth_max) + 1u)) + 1;
        d.bar[i] = clamp_i32(50 + side * depth, 0, 100);
        if (d.bar[i] >= d.norm_lo && d.bar[i] <= d.norm_hi) {
            d.bar[i] = d.bar[i] < 50 ? d.norm_lo - 1 : d.norm_hi + 1;
        }
    }
    d.moves_left = r.moves;
    d.winner = kNoSeat;
    d.settled = 0;
    b.activeSeat = first;
    b.winner = kNoSeat;
    b.paid = 0;
    b.endReason = SessionEndReason::None;
    s.phase = SessionPhase::Live;
    return static_cast<std::uint8_t>(ValveBalanceStartSaid::Ready);
}

std::uint8_t valve_balance_move(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat,
                                std::uint8_t move) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    ValveBalanceState& d = reg.get<ValveBalanceState>(session);
    const ProgramValveBalanceRow& r = row_of(s);
    if (s.phase != SessionPhase::Live || seat >= s.seats || d.settled != 0) return kProgramNoSaid;
    const ValveTurn kind = valve_turn_kind(move);
    if (kind == ValveTurn::None) return kProgramNoSaid;
    if (seat != b.activeSeat) return kProgramNoSaid;
    if (kind == ValveTurn::Leave) {
        settle_valve(s, b, d, pool, other_seat(seat));
        return static_cast<std::uint8_t>(ValveBalanceLeaveSaid::Lost);
    }
    valve_apply(d, move, r.pump_step, r.link_share > 1 ? r.link_share : 2);
    --d.moves_left;
    if (valve_in_norm(d)) {
        settle_valve(s, b, d, pool, seat);
        return static_cast<std::uint8_t>(ValveBalancePump0Said::Bled);
    }
    const bool lastMove = d.moves_left <= 0;
    if (lastMove) settle_valve(s, b, d, pool, other_seat(seat));
    else b.activeSeat = other_seat(seat);
    return static_cast<std::uint8_t>(lastMove ? ValveBalancePump0Said::Over
                                              : ValveBalancePump0Said::Bled);
}

std::uint8_t valve_balance_ai_move(const Registry& reg, const NpcPool& pool, Entity session,
                                   std::uint8_t seat) {
    (void)pool;
    const Session* s = reg.try_get<const Session>(session);
    const SessionBoard* b = reg.try_get<const SessionBoard>(session);
    const ValveBalanceState* d = reg.try_get<const ValveBalanceState>(session);
    if (s == nullptr || b == nullptr || d == nullptr) return kNoMove;
    if (s->phase != SessionPhase::Live || seat >= s->seats || seat != b->activeSeat) return kNoMove;
    const ProgramValveBalanceRow& r = row_of(*s);
    const std::uint8_t trial[12] = {
        static_cast<std::uint8_t>(ValveBalanceMove::Pump0),
        static_cast<std::uint8_t>(ValveBalanceMove::Pump1),
        static_cast<std::uint8_t>(ValveBalanceMove::Pump2),
        static_cast<std::uint8_t>(ValveBalanceMove::Pump3),
        static_cast<std::uint8_t>(ValveBalanceMove::Drain0),
        static_cast<std::uint8_t>(ValveBalanceMove::Drain1),
        static_cast<std::uint8_t>(ValveBalanceMove::Drain2),
        static_cast<std::uint8_t>(ValveBalanceMove::Drain3),
        static_cast<std::uint8_t>(ValveBalanceMove::Link0),
        static_cast<std::uint8_t>(ValveBalanceMove::Link1),
        static_cast<std::uint8_t>(ValveBalanceMove::Link2),
        static_cast<std::uint8_t>(ValveBalanceMove::Link3),
    };
    std::int32_t bestErr = 0x7FFFFFFF;
    std::uint8_t bestMove = static_cast<std::uint8_t>(ValveBalanceMove::Leave);
    for (const std::uint8_t mv : trial) {
        ValveBalanceState probe = *d;
        valve_apply(probe, mv, r.pump_step, r.link_share > 1 ? r.link_share : 2);
        std::int32_t err = 0;
        for (std::uint8_t i = 0; i < 4; ++i) {
            if (probe.bar[i] < probe.norm_lo) err += probe.norm_lo - probe.bar[i];
            if (probe.bar[i] > probe.norm_hi) err += probe.bar[i] - probe.norm_hi;
        }
        if (err < bestErr) {
            bestErr = err;
            bestMove = mv;
        }
    }
    return bestMove;
}

std::int32_t valve_balance_slot(const Registry& reg, Entity session, std::uint8_t seat,
                                std::uint8_t slot) {
    const ValveBalanceState* d = reg.try_get<const ValveBalanceState>(session);
    if (d == nullptr || seat >= kProgramSeats) return 0;
    switch (static_cast<ValveBalanceSlot>(slot)) {
        case ValveBalanceSlot::ValveWager:  return d->stake;
        case ValveBalanceSlot::ValveBar0:   return d->bar[0];
        case ValveBalanceSlot::ValveBar1:   return d->bar[1];
        case ValveBalanceSlot::ValveBar2:   return d->bar[2];
        case ValveBalanceSlot::ValveBar3:   return d->bar[3];
        case ValveBalanceSlot::ValveMoves:  return d->moves_left;
        case ValveBalanceSlot::ValvePayout: return d->paid;
        case ValveBalanceSlot::ValveNormLo: return d->norm_lo;
        case ValveBalanceSlot::ValveNormHi: return d->norm_hi;
        case ValveBalanceSlot::Count: break;
    }
    return 0;
}

} // namespace giga::game
