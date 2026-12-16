#include "game/programs/relay_logic.h"

#include <bit>

#include "core/rng.h"

namespace giga::game {

std::uint16_t relay_solution(std::uint16_t grid, std::uint16_t goal, std::uint8_t side) {
    const std::uint8_t n = static_cast<std::uint8_t>(side * side);
    std::uint16_t rows[16];
    std::uint16_t comb[16];
    std::uint16_t kernel[16];
    std::uint8_t rank = 0;
    std::uint8_t kernelN = 0;
    for (std::uint8_t c = 0; c < n; ++c) {
        std::uint16_t v = relay_cross(c, side);
        std::uint16_t k = static_cast<std::uint16_t>(1u << c);
        for (std::uint8_t i = 0; i < rank; ++i) {
            const std::uint16_t pivot =
                static_cast<std::uint16_t>(1u << (15 - std::countl_zero(rows[i])));
            if ((v & pivot) != 0) {
                v = static_cast<std::uint16_t>(v ^ rows[i]);
                k = static_cast<std::uint16_t>(k ^ comb[i]);
            }
        }
        if (v != 0) {
            rows[rank] = v;
            comb[rank] = k;
            const std::uint16_t newPivot =
                static_cast<std::uint16_t>(1u << (15 - std::countl_zero(v)));
            for (std::uint8_t i = 0; i < rank; ++i) {
                if ((rows[i] & newPivot) != 0) {
                    rows[i] = static_cast<std::uint16_t>(rows[i] ^ v);
                    comb[i] = static_cast<std::uint16_t>(comb[i] ^ k);
                }
            }
            ++rank;
        } else if (k != 0 && kernelN < 16) {
            kernel[kernelN] = k;
            ++kernelN;
        }
    }
    std::uint16_t v = static_cast<std::uint16_t>(grid ^ goal);
    std::uint16_t sol = 0;
    for (std::uint8_t i = 0; i < rank; ++i) {
        const std::uint16_t pivot =
            static_cast<std::uint16_t>(1u << (15 - std::countl_zero(rows[i])));
        if ((v & pivot) != 0) {
            v = static_cast<std::uint16_t>(v ^ rows[i]);
            sol = static_cast<std::uint16_t>(sol ^ comb[i]);
        }
    }
    if (v != 0) return 0;
    if (kernelN <= 8) {
        std::uint16_t best = sol;
        std::uint8_t bestW = static_cast<std::uint8_t>(std::popcount(sol));
        for (std::uint32_t sub = 1u; sub < (1u << kernelN); ++sub) {
            std::uint16_t cand = sol;
            for (std::uint8_t b = 0; b < kernelN; ++b) {
                if ((sub & (1u << b)) != 0u)
                    cand = static_cast<std::uint16_t>(cand ^ kernel[b]);
            }
            const std::uint8_t w = static_cast<std::uint8_t>(std::popcount(cand));
            if (w < bestW) {
                bestW = w;
                best = cand;
            }
        }
        sol = best;
    }
    return sol;
}

namespace {

constexpr std::uint8_t other_seat(std::uint8_t seat) {
    return seat == 0 ? 1 : 0;
}

const ProgramRelayLogicRow& row_of(const Session& s) {
    return kProgramRelayLogicRows[kProgramRow[s.program]];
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

void settle_relay(Session& s, SessionBoard& b, RelayLogicState& d, NpcPool& pool,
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

std::uint8_t relay_forfeit(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    RelayLogicState& d = reg.get<RelayLogicState>(session);
    if (seat >= s.seats) return kProgramNoSaid;
    settle_relay(s, b, d, pool, other_seat(seat));
    return static_cast<std::uint8_t>(RelayLogicLeaveSaid::Lost);
}

void relay_abort(Registry& reg, Entity session) {
    if (Session* s = reg.try_get<Session>(session)) s->phase = SessionPhase::Over;
    if (SessionBoard* b = reg.try_get<SessionBoard>(session)) {
        b->activeSeat = kNoSeat;
        b->winner = kNoSeat;
        b->paid = 0;
        b->endReason = SessionEndReason::SeatDead;
    }
    if (RelayLogicState* d = reg.try_get<RelayLogicState>(session)) {
        d->settled = 1;
        d->winner = kNoSeat;
        d->paid = 0;
    }
}

std::uint8_t relay_outcome_for(const Registry& reg, Entity session, std::uint8_t seat) {
    const RelayLogicState* d = reg.try_get<const RelayLogicState>(session);
    if (d == nullptr || seat >= kProgramSeats) return kProgramNoSaid;
    if (d->winner >= kProgramSeats) return static_cast<std::uint8_t>(RelayLogicToggle0Said::Over);
    return static_cast<std::uint8_t>(d->winner == seat ? RelayLogicToggle0Said::Toggled
                                                       : RelayLogicToggle0Said::Over);
}

} // namespace

std::uint8_t relay_logic_start(Registry& reg, NpcPool& pool, Entity session) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    const ProgramRelayLogicRow& r = row_of(s);
    RelayLogicState& d = reg.emplace_or_replace<RelayLogicState>(session);
    reg.emplace_or_replace<SessionProgramHooks>(
        session,
        SessionProgramHooks{&relay_logic_ai_move, &relay_forfeit, &relay_abort,
                            &relay_outcome_for});
    const std::uint8_t first = b.firstSeat < s.seats ? b.firstSeat : 0;
    const std::uint8_t second = other_seat(first);
    b.activeSeat = kNoSeat;
    const std::int64_t cashFirst = inventory_money(pool.inventory(s.npc[first]));
    const std::int64_t cashSecond = inventory_money(pool.inventory(s.npc[second]));
    if (cashSecond <= 0) return static_cast<std::uint8_t>(RelayLogicStartSaid::PartnerBroke);
    if (cashFirst <= 0) return static_cast<std::uint8_t>(RelayLogicStartSaid::SelfBroke);
    const std::int64_t minCash = cashFirst < cashSecond ? cashFirst : cashSecond;
    const std::int64_t div = r.stake_div > 0 ? r.stake_div : 1;
    std::int64_t stake = minCash / div;
    if (stake < 1) stake = 1;
    if (stake > minCash) stake = minCash;
    if (stake > 0x7FFFFFFF) stake = 0x7FFFFFFF;
    d.stake = static_cast<std::int32_t>(stake);
    d.side = static_cast<std::uint8_t>(clamp_i32(r.side, 2, 4));
    const std::uint8_t cells = static_cast<std::uint8_t>(d.side * d.side);
    const std::uint16_t fullMask =
        cells >= 16u ? static_cast<std::uint16_t>(0xFFFFu)
                     : static_cast<std::uint16_t>((1u << cells) - 1u);
    d.goal = static_cast<std::uint16_t>(static_cast<std::uint32_t>(r.goal) & fullMask);
    const std::int32_t maxMoves = r.moves > 1 ? r.moves : 2;
    const std::int32_t lo = clamp_i32(r.scramble_lo, 2, maxMoves);
    const std::int32_t hi = clamp_i32(r.scramble_hi, lo, maxMoves);
    std::uint16_t bestGrid = d.goal;
    std::uint8_t bestW = 0;
    for (std::uint8_t tries = 0; tries < 32; ++tries) {
        const std::uint8_t k = static_cast<std::uint8_t>(
            lo + draw_u8(s, static_cast<std::uint32_t>(hi - lo + 1)));
        std::uint8_t perm[16];
        for (std::uint8_t i = 0; i < cells; ++i) perm[i] = i;
        std::uint16_t grid = d.goal;
        const std::uint8_t picks = k < cells ? k : cells;
        for (std::uint8_t i = 0; i < picks; ++i) {
            const std::uint8_t j =
                static_cast<std::uint8_t>(i + draw_u8(s, static_cast<std::uint32_t>(cells - i)));
            const std::uint8_t cell = perm[j];
            perm[j] = perm[i];
            perm[i] = cell;
            grid = relay_press(grid, cell, d.side);
        }
        if (grid == d.goal) continue;
        const std::uint16_t sol = relay_solution(grid, d.goal, d.side);
        const std::uint8_t w = static_cast<std::uint8_t>(std::popcount(sol));
        if (w >= static_cast<std::uint8_t>(lo) && w <= static_cast<std::uint8_t>(maxMoves)) {
            bestGrid = grid;
            bestW = w;
            break;
        }
        if (w > bestW && w <= static_cast<std::uint8_t>(maxMoves)) {
            bestGrid = grid;
            bestW = w;
        }
    }
    if (bestGrid == d.goal) {
        bestGrid = relay_press(d.goal, 0, d.side);
        if (cells > 1u) bestGrid = relay_press(bestGrid, static_cast<std::uint8_t>(cells - 1u), d.side);
    }
    d.grid = bestGrid;
    d.moves_left = maxMoves;
    d.winner = kNoSeat;
    d.settled = 0;
    b.activeSeat = first;
    b.winner = kNoSeat;
    b.paid = 0;
    b.endReason = SessionEndReason::None;
    s.phase = SessionPhase::Live;
    return static_cast<std::uint8_t>(RelayLogicStartSaid::Ready);
}

std::uint8_t relay_logic_move(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat,
                              std::uint8_t move) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    RelayLogicState& d = reg.get<RelayLogicState>(session);
    if (s.phase != SessionPhase::Live || seat >= s.seats || d.settled != 0) return kProgramNoSaid;
    const std::uint8_t cells = static_cast<std::uint8_t>(d.side * d.side);
    if (move >= relay_toggle_base && move < static_cast<std::uint8_t>(relay_toggle_base + cells)) {
        if (seat != b.activeSeat) return kProgramNoSaid;
        d.grid = relay_press(d.grid, static_cast<std::uint8_t>(move - relay_toggle_base), d.side);
        --d.moves_left;
        if (d.grid == d.goal) {
            settle_relay(s, b, d, pool, seat);
            return static_cast<std::uint8_t>(RelayLogicToggle0Said::Toggled);
        }
        const bool lastMove = d.moves_left <= 0;
        if (lastMove) settle_relay(s, b, d, pool, other_seat(seat));
        else b.activeSeat = other_seat(seat);
        return static_cast<std::uint8_t>(lastMove ? RelayLogicToggle0Said::Over
                                                  : RelayLogicToggle0Said::Toggled);
    }
    switch (static_cast<RelayLogicMove>(move)) {
        case RelayLogicMove::Leave:
            settle_relay(s, b, d, pool, other_seat(seat));
            return static_cast<std::uint8_t>(RelayLogicLeaveSaid::Lost);
        case RelayLogicMove::Start:
        case RelayLogicMove::Count: break;
        default: break;
    }
    return kProgramNoSaid;
}

std::uint8_t relay_logic_ai_move(const Registry& reg, const NpcPool& pool, Entity session,
                                 std::uint8_t seat) {
    const Session* s = reg.try_get<const Session>(session);
    const SessionBoard* b = reg.try_get<const SessionBoard>(session);
    const RelayLogicState* d = reg.try_get<const RelayLogicState>(session);
    if (s == nullptr || b == nullptr || d == nullptr) return kNoMove;
    if (s->phase != SessionPhase::Live || seat >= s->seats || seat != b->activeSeat) return kNoMove;
    const std::uint8_t cells = static_cast<std::uint8_t>(d->side * d->side);
    const std::uint16_t sol = relay_solution(d->grid, d->goal, d->side);
    const std::uint8_t solW = static_cast<std::uint8_t>(std::popcount(sol));
    const NpcId npc = s->npc[seat];
    const std::uint32_t h =
        hash_u32(s->rng ^ static_cast<std::uint32_t>(d->grid) ^ static_cast<std::uint32_t>(npc) ^
                 static_cast<std::uint32_t>(d->moves_left));
    if (solW == 1u) {
        return static_cast<std::uint8_t>(relay_toggle_base + std::countr_zero(sol));
    }
    std::uint32_t greedyPct = 18u;
    if (pool.valid(npc)) {
        switch (pool.faction(npc)) {
            case 3u: greedyPct = 10u; break;
            case 1u: greedyPct = 14u; break;
            case 4u: greedyPct = 26u; break;
            default: greedyPct = 20u; break;
        }
    }
    if (solW >= 2u && (solW == 2u || (h % 100u) >= greedyPct)) {
        const std::uint8_t pick = static_cast<std::uint8_t>((h >> 8u) % solW);
        std::uint8_t seen = 0;
        for (std::uint8_t c = 0; c < cells; ++c) {
            if ((sol & static_cast<std::uint16_t>(1u << c)) == 0u) continue;
            if (seen == pick) return static_cast<std::uint8_t>(relay_toggle_base + c);
            ++seen;
        }
    }
    std::uint8_t bestCell = 0;
    int bestDiff = 32;
    for (std::uint8_t c = 0; c < cells; ++c) {
        const std::uint16_t next = relay_press(d->grid, c, d->side);
        const int nd = std::popcount(static_cast<std::uint16_t>(next ^ d->goal));
        if (nd < bestDiff) {
            bestDiff = nd;
            bestCell = c;
        }
    }
    return static_cast<std::uint8_t>(relay_toggle_base + bestCell);
}

std::int32_t relay_logic_slot(const Registry& reg, Entity session, std::uint8_t seat,
                              std::uint8_t slot) {
    const RelayLogicState* d = reg.try_get<const RelayLogicState>(session);
    if (d == nullptr || seat >= kProgramSeats) return 0;
    switch (static_cast<RelayLogicSlot>(slot)) {
        case RelayLogicSlot::RelayWager:  return d->stake;
        case RelayLogicSlot::RelayGrid:   return d->grid;
        case RelayLogicSlot::RelayGoal:   return d->goal;
        case RelayLogicSlot::RelayMoves:  return d->moves_left;
        case RelayLogicSlot::RelayClosed: return relay_open_count(d->grid);
        case RelayLogicSlot::RelayPayout: return d->paid;
        case RelayLogicSlot::RelaySide:   return d->side;
        case RelayLogicSlot::Count: break;
    }
    return 0;
}

} // namespace giga::game
