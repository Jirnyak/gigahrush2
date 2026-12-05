#pragma once

#include <cstdint>

#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "game/program_table.h"

namespace giga::game {

enum class SessionPhase : std::uint8_t { Over = 0, Live };

struct Session {
    ProgramId program = kNoProgram;
    SessionPhase phase = SessionPhase::Over;
    std::uint8_t seats = 0;
    Entity body[kProgramSeats]{};
    NpcId npc[kProgramSeats]{};
    std::uint32_t rng = 0;
};

} // namespace giga::game
