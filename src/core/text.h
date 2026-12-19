#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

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

constexpr std::size_t utf8_fit(std::string_view s, std::size_t maxBytes = std::string_view::npos) {
    const std::size_t len = s.size() < maxBytes ? s.size() : maxBytes;
    if (len == 0u) return 0u;
    if (static_cast<unsigned char>(s[len - 1u]) < 0x80u) return len;
    std::size_t i = len - 1u;
    while (i > 0u && utf8_tail(s.data() + i)) --i;
    const unsigned char lead = static_cast<unsigned char>(s[i]);
    std::size_t need = 0u;
    if ((lead & 0xE0u) == 0xC0u) need = 2u;
    else if ((lead & 0xF0u) == 0xE0u) need = 3u;
    else if ((lead & 0xF8u) == 0xF0u) need = 4u;
    return need > 0u && len - i == need ? len : i;
}

constexpr std::size_t utf8_count(std::string_view s) {
    std::size_t n = 0u;
    for (std::size_t i = 0u; i < s.size(); ++i)
        if (!utf8_tail(s.data() + i)) ++n;
    return n;
}

constexpr std::size_t utf8_prefix(std::string_view s, std::size_t chars) {
    if (chars == 0u) return 0u;
    std::size_t n = 0u;
    std::size_t i = 0u;
    for (; i < s.size(); ++i) {
        if (utf8_tail(s.data() + i)) continue;
        if (n == chars) break;
        ++n;
    }
    return i;
}

constexpr bool utf8_valid(std::string_view s) {
    for (std::size_t i = 0u; i < s.size();) {
        const unsigned char b0 = static_cast<unsigned char>(s[i]);
        std::size_t len = 1u;
        if (b0 >= 0xC2u && b0 <= 0xDFu) len = 2u;
        else if (b0 >= 0xE0u && b0 <= 0xEFu) len = 3u;
        else if (b0 >= 0xF0u && b0 <= 0xF4u) len = 4u;
        else if (b0 >= 0x80u) return false;
        if (s.size() - i < len) return false;
        if (len > 1u) {
            const std::uint32_t b1 = static_cast<unsigned char>(s[i + 1u]);
            const std::uint32_t lo = b0 == 0xE0u ? 0xA0u : b0 == 0xF0u ? 0x90u : 0x80u;
            const std::uint32_t hi = b0 == 0xEDu ? 0x9Fu : b0 == 0xF4u ? 0x8Fu : 0xBFu;
            if (b1 < lo || b1 > hi) return false;
        }
        for (std::size_t k = 2u; k < len; ++k)
            if (!utf8_tail(s.data() + i + k)) return false;
        i += len;
    }
    return true;
}

static_assert(utf8_fit("") == 0u && utf8_fit("abc") == 3u && utf8_fit("abc", 2u) == 2u);
static_assert(utf8_fit("Яд") == 4u && utf8_fit("Яд", 3u) == 2u && utf8_fit("Яд", 1u) == 0u);
static_assert(utf8_fit(std::string_view("Яд", 3u)) == 2u && utf8_fit("\xD0") == 0u);
static_assert(utf8_fit("₽", 2u) == 0u && utf8_fit("а₽", 4u) == 2u && utf8_fit("Яд", 0u) == 0u);
static_assert(utf8_count("") == 0u && utf8_count("abc") == 3u && utf8_count("Ёлка") == 4u);
static_assert(utf8_count(std::string_view("Яд", 3u)) == 2u && utf8_count("а₽") == 2u);
static_assert(utf8_prefix("", 3u) == 0u && utf8_prefix("abc", 2u) == 2u && utf8_prefix("abc", 9u) == 3u);
static_assert(utf8_prefix("Яд", 0u) == 0u && utf8_prefix("Яд", 1u) == 2u && utf8_prefix("Яд", 2u) == 4u);
static_assert(utf8_prefix(std::string_view("Яд", 3u), 2u) == 3u && utf8_prefix("а₽b", 2u) == 5u);
static_assert(utf8_valid("") && utf8_valid("abc") && utf8_valid("Ёлка ₽"));
static_assert(!utf8_valid(std::string_view("Яд", 3u)) && !utf8_valid("\x80") && !utf8_valid("\xC0\xAF"));
static_assert(!utf8_valid("\xED\xA0\x80") && !utf8_valid("\xF4\x90\x80\x80") && utf8_valid("\xF0\x9F\x98\x80"));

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
