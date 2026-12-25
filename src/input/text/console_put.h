#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "input/text/console_ctx.h"

namespace giga {
class World;
}

namespace giga::game {

bool parse_i32(const char* s, int& out);

bool has_player(const ConsoleContext& ctx);

Entity nearest_body(const ConsoleContext& ctx, const char* sel, float& dist);

void describe_body(const ConsoleContext& ctx, Entity e, char* buf, std::size_t cap);

std::uint32_t complete_body(const char* prefix, const char** out, std::uint32_t cap);

struct BodySides {
    std::uint8_t cell[4][3] = {};
    std::uint32_t count = 0;
};
BodySides open_sides(const World& w, const vec3& at);

inline constexpr const char* kPutUsage =
    "put <table>:<row> [ahead | cx cy cz | self | npc | mob | mob row] [count] [item charge]";

bool cmd_put(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
             std::size_t cap);

std::uint32_t complete_put(const ConsoleContext& ctx, int argIndex, const char* prefix,
                           const char** out, std::uint32_t cap);

}
