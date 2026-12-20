#pragma once

#include <cstddef>
#include <cstdint>

namespace giga {

constexpr std::uint32_t hash_u32(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

constexpr std::uint32_t spatial_hash(int x, int y, int z, std::uint32_t seed) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 73856093u ^
                      static_cast<std::uint32_t>(y) * 19349663u ^
                      static_cast<std::uint32_t>(z) * 83492791u ^ seed;
    h = (h ^ (h >> 16)) * 0x45d9f3bu;
    h = (h ^ (h >> 16)) * 0x45d9f3bu;
    return h ^ (h >> 16);
}

// splitmix64 finalizer — for 64-bit mixing / combining wide keys.
constexpr std::uint64_t hash_u64(std::uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ull;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebull;
    x ^= x >> 31;
    return x;
}

inline constexpr std::uint64_t kFnv64Basis = 14695981039346656037ull;

constexpr std::uint64_t fnv64_step(std::uint64_t h, std::uint64_t v) {
    return (h ^ v) * 1099511628211ull;
}

inline std::uint64_t fnv64_bytes(std::uint64_t h, const void* data, std::size_t n) {
    const auto* p = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < n; ++i) h = fnv64_step(h, p[i]);
    return h;
}

constexpr std::uint32_t hash2(std::uint32_t a, std::uint32_t b) {
    return hash_u32(a ^ (hash_u32(b) * 0x9e3779b9u + 0x85ebca6bu));
}
constexpr std::uint32_t hash3(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
    return hash2(hash2(a, b), c);
}

// Uniform float in [0, 1) from a hash word (top 24 bits -> exact 2^-24 spacing).
constexpr float rand01(std::uint32_t h) {
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

// Uniform integer in [0, n) from a hash word (0 when n == 0). Modulo bias is
// negligible for the small n these callers use (factions, directions, budgets).
constexpr std::uint32_t rand_below(std::uint32_t h, std::uint32_t n) {
    return n ? (h % n) : 0u;
}

} // namespace giga
