#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"
#include "game/npc_pool.h"
#include "game/program_table.h"

namespace giga::game {

struct SessionStart {
    Entity session = entt::null;
    std::uint8_t said = kProgramNoSaid;
};

SessionStart session_start(Registry& reg, NpcPool& pool, ProgramId program,
                           const Entity* bodies, std::uint8_t n, std::uint32_t seed);

std::uint8_t session_move(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat,
                          std::uint8_t move);

bool session_slot(const Registry& reg, Entity session, std::uint8_t seat, const char* name,
                  std::size_t len, std::int32_t& value);

bool session_live(const Registry& reg, Entity session);

std::uint8_t session_leave(Registry& reg, NpcPool& pool, Entity session, std::uint8_t seat);

void session_end(Registry& reg, Entity session);

} // namespace giga::game
