#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "game/program_table.h"
#include "game/program_window.h"

namespace giga::game {

class EventBus;
struct NoiseField;

struct SessionStart {
    Entity session = entt::null;
    std::uint8_t said = kProgramNoSaid;
};

enum class SessionActStatus : std::uint8_t {
    Rejected = 0,
    TurnContinues,
    TurnPassed,
    Finished,
    Aborted,
};

struct SessionActResult {
    SessionActStatus status = SessionActStatus::Rejected;
    std::uint8_t said = kProgramNoSaid;
    std::uint8_t nextSeat = kNoSeat;
    std::uint8_t winner = kNoSeat;
    std::int32_t paid = 0;
};

SessionStart session_start(Registry& reg, NpcPool& pool, ProgramId program,
                           const Entity* bodies, std::uint8_t n, std::uint32_t seed);

std::uint8_t session_move(Registry& reg, NpcPool& pool, EventBus* bus, std::uint64_t tick,
                          Entity session, std::uint8_t seat, std::uint8_t move,
                          NoiseField* noise = nullptr);

std::uint8_t session_active_seat(const Registry& reg, Entity session);

std::uint8_t session_seat_of(const Registry& reg, Entity session, Entity body);

SessionEndReason session_end_reason(const Registry& reg, Entity session);

std::uint8_t session_winner(const Registry& reg, Entity session);

bool session_slot(const Registry& reg, Entity session, std::uint8_t seat, const char* name,
                  std::size_t len, std::int32_t& value);

bool session_live(const Registry& reg, Entity session);

std::uint8_t session_leave(Registry& reg, NpcPool& pool, EventBus* bus, std::uint64_t tick,
                           Entity session, std::uint8_t seat);

void session_end(Registry& reg, Entity session);

} // namespace giga::game
