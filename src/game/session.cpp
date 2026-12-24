#include "game/session.h"

#include <cstring>

#include "core/rng.h"
#include "ecs/components.h"
#include "game/deed.h"
#include "game/embody.h"
#include "game/program_modules.h"
#include "game/session_types.h"

namespace giga::game {

namespace {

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
    s.phase = SessionPhase::Over;
    b.activeSeat = kNoSeat;
    b.winner = kNoSeat;
    b.paid = 0;
    b.endReason = SessionEndReason::SeatDead;
    return true;
}

void session_publish_play(const Registry& reg, const Session& s, const SessionBoard& b,
                          EventBus* bus, std::uint64_t tick) {
    if (bus == nullptr || b.winner >= s.seats || !reg.valid(s.body[b.winner])) return;
    const Transform* tr = reg.try_get<const Transform>(s.body[b.winner]);
    const std::uint32_t won = b.paid > 0 ? static_cast<std::uint32_t>(b.paid) : 0u;
    deed_publish(*bus, Deed{row_ref(RowTable::Programs, s.program), won, kVerbPlay},
                 s.body[b.winner], tr != nullptr ? tr->pos : vec3{}, tick);
}

}

static SessionStart session_open(Registry& reg, NpcPool& pool, ProgramId program,
                          const SessionSeat* seats, std::uint8_t n, std::uint32_t seed) {
    SessionStart out;
    if (program >= kProgramCount || seats == nullptr || n != kProgramSeatCount[program] ||
        n == 0 || n > kProgramSeats)
        return out;
    Session s;
    s.program = program;
    s.seats = n;
    s.rng = hash_u32(seed);
    SessionBoard board;
    for (std::uint8_t i = 0; i < kProgramSeats; ++i) {
        s.body[i] = i < n ? seats[i].body : entt::null;
        s.npc[i] = kInvalidNpc;
        board.control[i] = i < n ? seats[i].control : SeatControl::External;
        if (i >= n || !reg.valid(seats[i].body)) continue;
        if (const NpcRef* nr = reg.try_get<const NpcRef>(seats[i].body)) s.npc[i] = nr->id;
    }
    if (!seats_alive(reg, pool, s) || !seats_distinct(s)) return out;
    out.session = reg.create();
    Session& sRef = reg.emplace<Session>(out.session, s);
    SessionBoard& bRef = reg.emplace<SessionBoard>(out.session, board);
    out.said = module_of(sRef).start(reg, pool, out.session, sRef, bRef);
    return out;
}

SessionStart session_start(Registry& reg, NpcPool& pool, ProgramId program,
                           const Entity* bodies, std::uint8_t n, std::uint32_t seed) {
    if (bodies == nullptr || n == 0 || n > kProgramSeats) return SessionStart{};
    SessionSeat seats[kProgramSeats]{};
    for (std::uint8_t i = 0; i < n; ++i) {
        seats[i].body = bodies[i];
        seats[i].control = i == 0 ? SeatControl::External : SeatControl::Ai;
    }
    return session_open(reg, pool, program, seats, n, seed);
}

static SessionActResult session_poll(Registry& reg, NpcPool& pool, Entity session) {
    if (!session_live(reg, session) || !reg.all_of<SessionBoard>(session)) return {};
    if (abort_if_seat_dead(reg, pool, session))
        return SessionActResult{SessionActStatus::Aborted, kProgramNoSaid};
    return SessionActResult{SessionActStatus::TurnContinues, kProgramNoSaid};
}

static SessionActResult session_act(Registry& reg, NpcPool& pool, EventBus* bus,
                                    std::uint64_t tick, Entity session, std::uint8_t seat,
                                    std::uint8_t move) {
    if (!session_live(reg, session) || !reg.all_of<SessionBoard>(session)) return {};
    const SessionActResult polled = session_poll(reg, pool, session);
    if (polled.status == SessionActStatus::Aborted) return polled;
    Session& s = reg.get<Session>(session);
    SessionBoard& b = reg.get<SessionBoard>(session);
    if (seat >= s.seats) return {};
    const std::uint8_t leaveMove = kProgramLeave[kProgramModule[s.program]];
    if (move == leaveMove) {
        const std::uint8_t said = module_of(s).move(reg, pool, session, s, b, seat, move);
        s.phase = SessionPhase::Over;
        b.activeSeat = kNoSeat;
        b.endReason = SessionEndReason::Leave;
        session_publish_play(reg, s, b, bus, tick);
        return SessionActResult{SessionActStatus::Finished, said};
    }
    if (seat != b.activeSeat) return {};
    const std::uint8_t prevSeat = b.activeSeat;
    const std::uint8_t said = module_of(s).move(reg, pool, session, s, b, seat, move);
    if (s.phase != SessionPhase::Live) {
        b.activeSeat = kNoSeat;
        if (b.endReason == SessionEndReason::None) b.endReason = SessionEndReason::Normal;
        session_publish_play(reg, s, b, bus, tick);
        return SessionActResult{SessionActStatus::Finished, said};
    }
    if (b.activeSeat != prevSeat) return SessionActResult{SessionActStatus::TurnPassed, said};
    if (said != kProgramNoSaid) return SessionActResult{SessionActStatus::TurnContinues, said};
    return {};
}

static std::uint8_t session_ai_pick(const Registry& reg, const NpcPool& pool, Entity session,
                             std::uint8_t seat) {
    if (!session_live(reg, session)) return kNoMove;
    const Session& s = reg.get<const Session>(session);
    if (seat >= s.seats) return kNoMove;
    const ProgramModule& pm = module_of(s);
    if (pm.ai_move == nullptr) return kNoMove;
    return pm.ai_move(reg, pool, session, seat);
}

static SessionActResult session_ai_turn(Registry& reg, NpcPool& pool, EventBus* bus,
                                        std::uint64_t tick, Entity session) {
    const SessionActResult polled = session_poll(reg, pool, session);
    if (polled.status != SessionActStatus::TurnContinues) return polled;
    const Session& s = reg.get<const Session>(session);
    const SessionBoard& b = reg.get<const SessionBoard>(session);
    const std::uint8_t seat = b.activeSeat;
    if (seat >= s.seats || b.control[seat] != SeatControl::Ai) return {};
    const std::uint8_t mv = session_ai_pick(reg, pool, session, seat);
    if (mv == kNoMove) return {};
    return session_act(reg, pool, bus, tick, session, seat, mv);
}

std::uint8_t session_move(Registry& reg, NpcPool& pool, EventBus* bus, std::uint64_t tick,
                          Entity session, std::uint8_t seat, std::uint8_t move) {
    const SessionActResult r = session_act(reg, pool, bus, tick, session, seat, move);
    if (r.status == SessionActStatus::TurnPassed && reg.valid(session)) {
        if (reg.all_of<SessionBoard>(session)) {
            for (std::uint32_t step = 0; step < kAutoAiTurnGuard && session_live(reg, session);
                 ++step) {
                const Session& s = reg.get<const Session>(session);
                const SessionBoard& cb = reg.get<const SessionBoard>(session);
                if (cb.activeSeat >= s.seats || cb.control[cb.activeSeat] != SeatControl::Ai)
                    break;
                const SessionActResult ar = session_ai_turn(reg, pool, bus, tick, session);
                if (ar.status == SessionActStatus::Rejected ||
                    ar.status == SessionActStatus::Aborted)
                    break;
            }
            if (!session_live(reg, session)) {
                if (seat >= kProgramSeats) return kProgramNoSaid;
                const Session& s = reg.get<const Session>(session);
                const SessionBoard& cb = reg.get<const SessionBoard>(session);
                const ProgramModule& pm = module_of(s);
                if (cb.winner >= kProgramSeats) return pm.drawSaid;
                return cb.winner == seat ? pm.winSaid : pm.loseSaid;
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

std::uint8_t session_leave(Registry& reg, NpcPool& pool, EventBus* bus, std::uint64_t tick,
                           Entity session, std::uint8_t seat) {
    if (!session_live(reg, session)) return kProgramNoSaid;
    const Session& s = reg.get<const Session>(session);
    const std::uint8_t leaveMove = kProgramLeave[kProgramModule[s.program]];
    return session_act(reg, pool, bus, tick, session, seat, leaveMove).said;
}

void session_end(Registry& reg, Entity session) {
    if (reg.valid(session) && reg.all_of<Session>(session)) reg.destroy(session);
}

}
