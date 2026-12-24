#pragma once

#include <cstddef>
#include <cstdint>

#include "app/console_ctx.h"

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

    bool exec(ConsoleContext& ctx, const char* line, char* out, std::size_t cap);

    std::uint32_t complete(const ConsoleContext& ctx, const char* line,
                           const char** out, std::uint32_t cap) const;

    std::size_t count() const { return count_; }
    const ConsoleCommand& at(std::size_t i) const { return commands_[i]; }

private:
    friend bool console_register_defaults(Console& con);
    bool add(const ConsoleCommand& cmd);
    const ConsoleCommand* find(const char* name) const;

    ConsoleCommand commands_[kMaxCommands] = {};
    std::size_t count_ = 0;
};

bool console_register_defaults(Console& con);

}
