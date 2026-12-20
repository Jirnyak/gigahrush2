#pragma once

#include <cmath>
#include <cstdint>
#include <type_traits>

#include "core/math.h"
#include "core/wrap.h"
#include "game/particle_table.h"
#include "world/materials.h"
#include "world/types.h"

namespace giga::game {

inline constexpr std::size_t kMaxParticleBursts = 256;
inline constexpr float kBurstAim = 0.35f;

struct ParticleBurst {
    vec3 pos{};                 // world metres (toroidal)
    vec3 dir{};                 // burst direction, need not be normalised
    std::uint8_t kind = 0;      // ParticleKind ordinal (CSV row — the ABI)
    std::uint8_t count = 0;     // particles to emit
    std::uint16_t matId = 0;    // tint source for colorFromMaterial rows
    std::uint32_t seed = 0;     // deterministic jitter stream
};
static_assert(std::is_trivially_copyable_v<ParticleBurst>,
              "ParticleBurst must stay a pure POD struct");

struct ParticleBurstQueue {
    ParticleBurst items[kMaxParticleBursts] = {};
    std::uint16_t count = 0;

    void clear() { count = 0; }

    bool push(const vec3& pos, const vec3& dir, ParticleKind kind,
              std::uint8_t n, std::uint16_t matId, std::uint32_t seed) {
        if (count >= kMaxParticleBursts) return false;
        if (n == 0) return false;
        if (static_cast<std::uint8_t>(kind) >= kParticleKindCount) return false;
        if (!std::isfinite(pos.x) || !std::isfinite(pos.y) ||
            !std::isfinite(pos.z) || !std::isfinite(dir.x) ||
            !std::isfinite(dir.y) || !std::isfinite(dir.z))
            return false;
        ParticleBurst& b = items[count++];
        b.pos = wrap_pos(pos, kWorldExtent);
        b.dir = dir;
        b.kind = static_cast<std::uint8_t>(kind);
        b.count = n;
        b.matId = matId < kMatCount ? matId : 0;
        b.seed = seed;
        return true;
    }
};
static_assert(std::is_trivially_copyable_v<ParticleBurstQueue>,
              "ParticleBurstQueue must stay a pure POD struct");

inline void push_broken(ParticleBurstQueue& q, std::uint16_t mat, const vec3& at,
                        const vec3& dir, std::uint32_t atoms, std::uint32_t seed) {
    const ParticleKind kind = material_particle(mat);
    if (kind == ParticleKind::Count) return;
    for (std::uint32_t left = atoms, k = 0; left > 0; ++k) {
        const std::uint32_t n = left < 255u ? left : 255u;
        if (!q.push(at, dir, kind, static_cast<std::uint8_t>(n), mat, seed ^ (k * 0x9E3779B9u)))
            return;
        left -= n;
    }
}

} // namespace giga::game
