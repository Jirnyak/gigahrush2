#include "game/session.h"

#include <cstring>

#include "core/rng.h"
#include "game/embody.h"
#include "game/program_modules.h"
#include "game/session_types.h"

namespace giga::game {

namespace {

// Upper bound for single-shot AI completion in legacy dialogue mode
constexpr std::uint32_t kAutoAiTurnGuard = 64;

const ProgramModule& module_of(const Session& s) {
    return kProgramModules[kProgramModule[s.program]];
}

bool seat_alive(const Registry& reg, const NpcPool& pool, const Session& s, std::uint8_t i) {
    return i < s.seats && reg.valid(s.body[i]) && pool.valid(s.npc[i]) && pool.alive(s.npc[i]);
}

bool seats_alive(const Registry& reg, const NpcPool& pool, const Session& s) {
    for (std::uint8_t i = 0; i < s.seats; ++i)
        if (!seat_alive(reg, pool, s, i)) return false;
    return true;
}

bool seats_distinct(const Session& s) {
    for (std::uint8_t i = 0; i < s.seats; ++i) {
        for (std::uint8_t j = static_cast<std::uint8_t>(i + 1u); j < s.seats; ++j) {
            if (s.body[i] == s.body[j] || s.npc[i] == s.npc[j]) return false;
        }
    }
    return true;
}

bool abort_if_seat_dead(Registry& reg, const NpcPool& pool, Entity session) {
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    if (seats_alive(reg, pool, s)) return false;
    if (const SessionProgramHooks* h = reg.try_get<SessionProgramHooks>(session);
        h != nullptr && h->abort != nullptr) {
        h->abort(reg, session);
    }
    s.phase = SessionPhase::Over;
    b.activeSeat = kNoSeat;
    b.winner = kNoSeat;
    b.paid = 0;
    b.endReason = SessionEndReason::SeatDead;
    return true;
}

SessionActResult reject_result(const Registry& reg, Entity session) {
    SessionActResult r;
    if (!reg.valid(session)) return r;
    if (const SessionBoard* b = reg.try_get<const SessionBoard>(session)) {
        r.nextSeat = session_live(reg, session) ? b->activeSeat : kNoSeat;
        r.winner = b->winner;
        r.paid = b->paid;
    }
    return r;
}

} // namespace

SessionStart session_open(Registry& reg, NpcPool& pool, ProgramId program,
                          const SessionSeat* seats, std::uint8_t n, std::uint32_t seed,
                          std::uint64_t startTick, std::uint64_t timeoutTicks,
                          std::uint8_t firstSeat) {
    SessionStart out;
    if (program >= kProgramCount || seats == nullptr || n != kProgramSeatCount[program] ||
        n == 0 || n > kProgramSeats || firstSeat >= n)
        return out;
    Session s;
    s.program = program;
    s.seats = n;
    s.rng = hash_u32(seed);
    SessionBoard board;
    board.turnStartTick = startTick;
    board.timeoutTicks = timeoutTicks;
    board.activeSeat = firstSeat;
    board.firstSeat = firstSeat;
    board.winner = kNoSeat;
    board.endReason = SessionEndReason::None;
    board.paid = 0;
    board.autoFinishAi = 0;
    for (std::uint8_t i = 0; i < kProgramSeats; ++i) {
        s.body[i] = i < n ? seats[i].body : entt::null;
        s.npc[i] = kInvalidNpc;
        board.control[i] = i < n ? seats[i].control : SeatControl::External;
        if (i >= n || !reg.valid(seats[i].body)) continue;
        if (const NpcRef* nr = reg.try_get<NpcRef>(seats[i].body)) s.npc[i] = nr->id;
    }
    if (!seats_alive(reg, pool, s) || !seats_distinct(s)) return out;
    out.session = reg.create();
    reg.emplace<Session>(out.session, s);
    reg.emplace<SessionBoard>(out.session, board);
    out.said = module_of(s).start(reg, pool, out.session);
    return out;
}

SessionStart session_start(Registry& reg, NpcPool& pool, ProgramId program,
                           const Entity* bodies, std::uint8_t n, std::uint32_t seed) {
    SessionStart out;
    if (bodies == nullptr || n == 0 || n > kProgramSeats) return out;
    SessionSeat seats[kProgramSeats]{};
    for (std::uint8_t i = 0; i < n; ++i) {
        seats[i].body = bodies[i];
        seats[i].control = i == 0 ? SeatControl::External : SeatControl::Ai;
    }
    out = session_open(reg, pool, program, seats, n, seed, 0, 0, 0);
    if (reg.valid(out.session)) reg.get<SessionBoard>(out.session).autoFinishAi = 1;
    return out;
}

SessionActResult session_poll(Registry& reg, NpcPool& pool, Entity session,
                              std::uint64_t nowTick) {
    if (!session_live(reg, session) || !reg.all_of<SessionBoard>(session))
        return reject_result(reg, session);
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    if (abort_if_seat_dead(reg, pool, session)) {
        return SessionActResult{SessionActStatus::Aborted, kProgramNoSaid, kNoSeat, kNoSeat, 0};
    }
    if (b.timeoutTicks > 0 && nowTick >= b.turnStartTick &&
        (nowTick - b.turnStartTick) >= b.timeoutTicks) {
        const std::uint8_t timedOut = b.activeSeat;
        std::uint8_t said = kProgramNoSaid;
        if (const SessionProgramHooks* h = reg.try_get<SessionProgramHooks>(session);
            h != nullptr && h->forfeit != nullptr && timedOut < s.seats) {
            said = h->forfeit(reg, pool, session, timedOut);
        } else if (timedOut < s.seats) {
            said = module_of(s).move(reg, pool, session, timedOut,
                                     kProgramLeave[kProgramModule[s.program]]);
        }
        s.phase = SessionPhase::Over;
        b.activeSeat = kNoSeat;
        b.endReason = SessionEndReason::Timeout;
        return SessionActResult{SessionActStatus::Aborted, said, kNoSeat, b.winner, b.paid};
    }
    return SessionActResult{SessionActStatus::TurnContinues, kProgramNoSaid, b.activeSeat, kNoSeat,
                            0};
}

SessionActResult session_act(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat,
                             std::uint8_t move, std::uint64_t nowTick) {
    if (!session_live(reg, session) || !reg.all_of<SessionBoard>(session))
        return reject_result(reg, session);
    const SessionActResult polled = session_poll(reg, pool, session, nowTick);
    if (polled.status == SessionActStatus::Aborted) return polled;
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    if (seat >= s.seats) return reject_result(reg, session);
    const std::uint8_t leaveMove = kProgramLeave[kProgramModule[s.program]];
    if (move == leaveMove) {
        const std::uint8_t said = module_of(s).move(reg, pool, session, seat, move);
        s.phase = SessionPhase::Over;
        b.activeSeat = kNoSeat;
        b.endReason = SessionEndReason::Leave;
        return SessionActResult{SessionActStatus::Finished, said, kNoSeat, b.winner, b.paid};
    }
    if (seat != b.activeSeat) return reject_result(reg, session);
    const std::uint8_t prevSeat = b.activeSeat;
    const std::uint8_t said = module_of(s).move(reg, pool, session, seat, move);
    if (s.phase != SessionPhase::Live) {
        b.activeSeat = kNoSeat;
        if (b.endReason == SessionEndReason::None) b.endReason = SessionEndReason::Normal;
        return SessionActResult{SessionActStatus::Finished, said, kNoSeat, b.winner, b.paid};
    }
    if (b.activeSeat != prevSeat) {
        b.turnStartTick = nowTick;
        return SessionActResult{SessionActStatus::TurnPassed, said, b.activeSeat, kNoSeat, 0};
    }
    if (said != kProgramNoSaid) {
        b.turnStartTick = nowTick;
        return SessionActResult{SessionActStatus::TurnContinues, said, b.activeSeat, kNoSeat, 0};
    }
    return reject_result(reg, session);
}

std::uint8_t session_ai_pick(const Registry& reg, const NpcPool& pool, Entity session,
                             std::uint8_t seat) {
    if (!session_live(reg, session)) return kNoMove;
    const Session& s = reg.get<const Session>(session);
    if (seat >= s.seats) return kNoMove;
    const SessionProgramHooks* h = reg.try_get<const SessionProgramHooks>(session);
    if (h == nullptr || h->ai_move == nullptr) return kNoMove;
    return h->ai_move(reg, pool, session, seat);
}

SessionActResult session_ai_turn(Registry& reg, NpcPool& pool, Entity session,
                                 std::uint64_t nowTick) {
    const SessionActResult polled = session_poll(reg, pool, session, nowTick);
    if (polled.status != SessionActStatus::TurnContinues) return polled;
    const Session& s = reg.get<const Session>(session);
    const SessionBoard& b = reg.get<const SessionBoard>(session);
    const std::uint8_t seat = b.activeSeat;
    if (seat >= s.seats || b.control[seat] != SeatControl::Ai)
        return reject_result(reg, session);
    const std::uint8_t mv = session_ai_pick(reg, pool, session, seat);
    if (mv == kNoMove) return reject_result(reg, session);
    return session_act(reg, pool, session, seat, mv, nowTick);
}

std::uint8_t session_move(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat,
                          std::uint8_t move) {
    const SessionActResult r = session_act(reg, pool, session, seat, move, 0);
    if (r.status == SessionActStatus::TurnPassed && reg.valid(session)) {
        const SessionBoard* b = reg.try_get<const SessionBoard>(session);
        if (b != nullptr && b->autoFinishAi != 0) {
            for (std::uint32_t step = 0; step < kAutoAiTurnGuard && session_live(reg, session);
                 ++step) {
                const Session& s = reg.get<const Session>(session);
                const SessionBoard& cb = reg.get<const SessionBoard>(session);
                if (cb.activeSeat >= s.seats || cb.control[cb.activeSeat] != SeatControl::Ai)
                    break;
                const SessionActResult ar = session_ai_turn(reg, pool, session, 0);
                if (ar.status == SessionActStatus::Rejected ||
                    ar.status == SessionActStatus::Aborted)
                    break;
            }
            if (!session_live(reg, session)) {
                if (const SessionProgramHooks* h = reg.try_get<const SessionProgramHooks>(session);
                    h != nullptr && h->outcome_for != nullptr) {
                    return h->outcome_for(reg, session, seat);
                }
            }
        }
    }
    return r.said;
}

std::uint8_t session_active_seat(const Registry& reg, Entity session) {
    if (!session_live(reg, session)) return kNoSeat;
    const SessionBoard* b = reg.try_get<const SessionBoard>(session);
    return b != nullptr ? b->activeSeat : kNoSeat;
}

std::uint8_t session_seat_of(const Registry& reg, Entity session, Entity body) {
    if (!reg.valid(session) || body == entt::null) return kNoSeat;
    const Session* s = reg.try_get<const Session>(session);
    if (s == nullptr) return kNoSeat;
    for (std::uint8_t i = 0; i < s->seats; ++i)
        if (s->body[i] == body) return i;
    return kNoSeat;
}

SeatControl session_seat_control(const Registry& reg, Entity session, std::uint8_t seat) {
    if (!reg.valid(session) || seat >= kProgramSeats) return SeatControl::External;
    const SessionBoard* b = reg.try_get<const SessionBoard>(session);
    return b != nullptr ? b->control[seat] : SeatControl::External;
}

SessionEndReason session_end_reason(const Registry& reg, Entity session) {
    if (!reg.valid(session)) return SessionEndReason::None;
    const SessionBoard* b = reg.try_get<const SessionBoard>(session);
    return b != nullptr ? b->endReason : SessionEndReason::None;
}

std::uint8_t session_winner(const Registry& reg, Entity session) {
    if (!reg.valid(session)) return kNoSeat;
    const SessionBoard* b = reg.try_get<const SessionBoard>(session);
    return b != nullptr ? b->winner : kNoSeat;
}

std::int32_t session_paid(const Registry& reg, Entity session) {
    if (!reg.valid(session)) return 0;
    const SessionBoard* b = reg.try_get<const SessionBoard>(session);
    return b != nullptr ? b->paid : 0;
}

bool session_slot(const Registry& reg, Entity session, std::uint8_t seat, const char* name,
                  std::size_t len, std::int32_t& value) {
    if (!reg.valid(session)) return false;
    const Session* s = reg.try_get<const Session>(session);
    if (s == nullptr) return false;
    const std::uint8_t m = kProgramModule[s->program];
    for (std::uint16_t i = kProgramSlotAt[m]; i < kProgramSlotAt[m + 1u]; ++i) {
        const char* slot = kProgramSlotNames[i];
        if (std::strlen(slot) != len || std::strncmp(slot, name, len) != 0) continue;
        value = module_of(*s).slot(reg, session, seat,
                                   static_cast<std::uint8_t>(i - kProgramSlotAt[m]));
        return true;
    }
    return false;
}

bool session_live(const Registry& reg, Entity session) {
    if (!reg.valid(session)) return false;
    const Session* s = reg.try_get<const Session>(session);
    return s != nullptr && s->phase == SessionPhase::Live;
}

std::uint8_t session_leave(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat) {
    if (!session_live(reg, session)) return kProgramNoSaid;
    const Session& s = reg.get<Session>(session);
    const std::uint8_t leaveMove = kProgramLeave[kProgramModule[s.program]];
    return session_act(reg, pool, session, seat, leaveMove, 0).said;
}

void session_end(Registry& reg, Entity session) {
    if (reg.valid(session) && reg.all_of<Session>(session)) reg.destroy(session);
}

} // namespace giga::game
