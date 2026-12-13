#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdio>

namespace giga::app {

inline void append_fmt(char* buf, std::size_t cap, std::size_t& at, const char* fmt, ...) {
    if (!buf || cap == 0 || at + 1 >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(buf + at, cap - at, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    const std::size_t rem = cap - 1 - at;
    at += static_cast<std::size_t>(n) < rem ? static_cast<std::size_t>(n) : rem;
}

} // namespace giga::app
