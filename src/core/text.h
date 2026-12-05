#pragma once

#include <cstdint>

namespace giga {

struct Utf8Step {
    std::uint32_t cp = 0;
    int len = 1;
};

constexpr bool utf8_tail(const char* s) {
    return (static_cast<unsigned char>(*s) & 0xC0u) == 0x80u;
}

constexpr Utf8Step utf8_next(const char* s) {
    const std::uint32_t b0 = static_cast<unsigned char>(s[0]);
    if (b0 < 0x80u) return {b0, 1};
    if ((b0 & 0xE0u) == 0xC0u && utf8_tail(s + 1))
        return {((b0 & 0x1Fu) << 6) | (static_cast<unsigned char>(s[1]) & 0x3Fu), 2};
    if ((b0 & 0xF0u) == 0xE0u && utf8_tail(s + 1) && utf8_tail(s + 2))
        return {((b0 & 0x0Fu) << 12) | ((static_cast<unsigned char>(s[1]) & 0x3Fu) << 6) |
                    (static_cast<unsigned char>(s[2]) & 0x3Fu),
                3};
    if ((b0 & 0xF8u) == 0xF0u && utf8_tail(s + 1) && utf8_tail(s + 2) && utf8_tail(s + 3))
        return {((b0 & 0x07u) << 18) | ((static_cast<unsigned char>(s[1]) & 0x3Fu) << 12) |
                    ((static_cast<unsigned char>(s[2]) & 0x3Fu) << 6) |
                    (static_cast<unsigned char>(s[3]) & 0x3Fu),
                4};
    return {b0, 1};
}

constexpr std::uint32_t fold_cp(std::uint32_t c) {
    if (c >= 'A' && c <= 'Z') return c + 0x20u;
    if (c >= 0x0410u && c <= 0x042Fu) c += 0x20u;
    else if (c >= 0x0400u && c <= 0x040Fu) c += 0x50u;
    return c == 0x0451u ? 0x0435u : c;
}

constexpr bool text_starts(const char* s, const char* prefix) {
    if (prefix == nullptr || *prefix == '\0') return true;
    if (s == nullptr) return false;
    while (*prefix) {
        if (*s == '\0') return false;
        const Utf8Step a = utf8_next(s);
        const Utf8Step b = utf8_next(prefix);
        if (fold_cp(a.cp) != fold_cp(b.cp)) return false;
        s += a.len;
        prefix += b.len;
    }
    return true;
}

constexpr bool text_eq(const char* a, const char* b) {
    if (a == nullptr || b == nullptr) return a == b;
    while (*a && *b) {
        const Utf8Step x = utf8_next(a);
        const Utf8Step y = utf8_next(b);
        if (fold_cp(x.cp) != fold_cp(y.cp)) return false;
        a += x.len;
        b += y.len;
    }
    return *a == *b;
}

constexpr bool text_contains(const char* hay, const char* needle) {
    if (needle == nullptr || *needle == '\0') return true;
    if (hay == nullptr) return false;
    for (; *hay; hay += utf8_next(hay).len)
        if (text_starts(hay, needle)) return true;
    return false;
}

static_assert(text_contains("Изолента", "изол"));
static_assert(text_contains("ИЗОЛЕНТА", "Лент"));
static_assert(text_contains("Ёлочная игрушка", "елоч"));
static_assert(text_contains("bottle_empty", "BOTTLE"));
static_assert(!text_contains("Изолента", "изоп"));
static_assert(text_eq("Ёж", "еж") && !text_eq("ёж", "ежи"));
static_assert(text_starts("liquidators", "LiQ") && !text_starts("li", "liq"));

}
