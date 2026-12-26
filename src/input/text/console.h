#pragma once

#include <cstddef>
#include <cstdint>

#include "input/text/console_ctx.h"

namespace giga::game {

inline constexpr std::size_t kConsoleMaxArgs = 8;

using ConsoleRunFn = bool (*)(ConsoleContext& ctx, int argc,
                              const char* const* argv, char* out,
                              std::size_t cap);

using ConsoleCompleteFn = std::uint32_t (*)(const ConsoleContext& ctx,
                                            int argIndex, const char* prefix,
                                            const char** out, std::uint32_t cap);

struct ConsoleCommand {
    const char* name = "";
    const char* usage = "";
    const char* help = "";
    ConsoleRunFn run = nullptr;
    ConsoleCompleteFn complete = nullptr;
};

class Console {
public:
    static constexpr std::size_t kMaxCommands = 64;

    bool add(const ConsoleCommand& cmd);

    bool exec(ConsoleContext& ctx, const char* line, char* out, std::size_t cap);

    std::uint32_t complete(const ConsoleContext& ctx, const char* line,
                           const char** out, std::uint32_t cap) const;

    std::size_t count() const { return count_; }
    const ConsoleCommand& at(std::size_t i) const { return commands_[i]; }

private:
    const ConsoleCommand* find(const char* name) const;

    ConsoleCommand commands_[kMaxCommands] = {};
    std::size_t count_ = 0;
};

bool console_register_defaults(Console& con);

struct ExecScript {
    const char* rest = nullptr;
    std::uint64_t resumeTick = 0;
    std::uint32_t said = 0;
    std::uint32_t refused = 0;

    bool over() const { return rest == nullptr || *rest == '\0'; }
};

// не больше одной команды за вызов: деяние ложится в пакет ввода по одному на тик
bool script_step(Console& con, ConsoleContext& ctx, ExecScript& script, char* line,
                 std::size_t lineCap, char* out, std::size_t cap);

bool use_cell(ConsoleContext& ctx, std::uint32_t cell, char* out, std::size_t cap);

void seat_print(const Core& core, ConsoleContext& ctx);

}
