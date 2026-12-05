#include "game/session.h"

#include <cstring>

#include "core/rng.h"
#include "game/embody.h"
#include "game/program_modules.h"
#include "game/session_types.h"

namespace giga::game {

namespace {

const ProgramModule& module_of(const Session& s) {
    return kProgramModules[kProgramModule[s.program]];
}

bool seats_alive(const Registry& reg, const NpcPool& pool, const Session& s) {
    for (std::uint8_t i = 0; i < s.seats; ++i)
        if (!reg.valid(s.body[i]) || !pool.valid(s.npc[i]) || !pool.alive(s.npc[i]))
            return false;
    return true;
}

} // namespace

SessionStart session_start(Registry& reg, NpcPool& pool, ProgramId program,
                           const Entity* bodies, std::uint8_t n, std::uint32_t seed) {
    SessionStart out;
    if (program >= kProgramCount || n != kProgramSeatCount[program]) return out;
    Session s;
    s.program = program;
    s.seats = n;
    s.rng = hash_u32(seed);
    for (std::uint8_t i = 0; i < kProgramSeats; ++i) {
        s.body[i] = i < n ? bodies[i] : entt::null;
        s.npc[i] = kInvalidNpc;
        if (i >= n || !reg.valid(bodies[i])) continue;
        if (const NpcRef* nr = reg.try_get<NpcRef>(bodies[i])) s.npc[i] = nr->id;
    }
    if (!seats_alive(reg, pool, s)) return out;
    out.session = reg.create();
    reg.emplace<Session>(out.session, s);
    out.said = module_of(s).start(reg, pool, out.session);
    return out;
}

std::uint8_t session_move(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat,
                          std::uint8_t move) {
    if (!session_live(reg, session)) return kProgramNoSaid;
    const Session& s = reg.get<Session>(session);
    if (seat >= s.seats || !seats_alive(reg, pool, s)) return kProgramNoSaid;
    return module_of(s).move(reg, pool, session, seat, move);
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
    return session_move(reg, pool, session, seat, kProgramLeave[kProgramModule[s.program]]);
}

void session_end(Registry& reg, Entity session) {
    if (reg.valid(session) && reg.all_of<Session>(session)) reg.destroy(session);
}

} // namespace giga::game
