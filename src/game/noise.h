#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/math.h"
#include "game/sound_table.h"
#include "world/level_stack.h"

namespace giga::game {

enum class NoiseSource : std::uint8_t {
    None = 0,
    WeaponFire,
    Melee,
    Footstep,
    Door,
    Container,
    Body,
    Siren,
    Explosion,
    Decoy,
    Count
};

struct Noise {
    //  0  world metres; x/y/z all wrap toroidally
    float x = 0.0f;
    //  4
    float y = 0.0f;
    //  8
    float z = 0.0f;
    // 12  sound pressure level at 1 m; the judge derives the range
    float levelDb = 0.0f;
    // 16  monotonic, never reused; 0 means "empty slot"
    std::uint32_t id = 0;
    // 20
    std::uint32_t actor = 0;
    // 24  remaining life — this is the fade
    std::uint16_t ttlMs = 0;
    // 26  life at publish, so age = lifeMs - ttlMs
    std::uint16_t lifeMs = 0;
    // 28  LayerId, truncated; see kNoiseLayerMax
    std::uint8_t layer = 0;
    // 29  NoiseSource
    std::uint8_t source = 0;
    // 30
    std::uint8_t pad_ = 0;
    // 31
    std::uint8_t sound = static_cast<std::uint8_t>(SoundRow::Count);
};
static_assert(static_cast<std::size_t>(SoundRow::Count) < 0xFFu,
              "the u8 row of Noise needs Count as its own sentinel");
static_assert(sizeof(Noise) == 32, "Noise must stay a tight 32-byte row");
static_assert(alignof(Noise) == 4);
static_assert(std::is_trivially_copyable_v<Noise>);

inline constexpr LayerId kNoiseLayerMax = 255u;

inline constexpr std::size_t kNoiseCap = 64;

struct NoiseField {
    std::array<Noise, kNoiseCap> slot{};
    // 0 is reserved for "no noise"
    std::uint32_t nextId = 1;
    // refused publishes since construction
    std::uint32_t dropped = 0;
    // maintained by publish/sweep, so quiet() is O(1)
    std::uint16_t liveCount = 0;
    std::uint16_t pad_ = 0;

    bool quiet() const { return liveCount == 0; }
    std::size_t live() const { return liveCount; }
};
static_assert(std::is_trivially_copyable_v<NoiseField>);
static_assert(sizeof(NoiseField) == kNoiseCap * sizeof(Noise) + 12,
              "NoiseField is a flat POD; a hidden member would break memcpy/serialise");

struct NoiseProfile {
    float levelDb = 0.0f;
    std::uint16_t ttlMs = 0;
    SoundRow sound = SoundRow::Count;
};

inline constexpr std::uint32_t kNoiseAnonActor = 0u;

inline constexpr std::uint32_t noise_actor_token(std::uint32_t rawEntityId) noexcept {
    return rawEntityId == 0xFFFFFFFFu ? kNoiseAnonActor
                                      : static_cast<std::uint32_t>(rawEntityId + 1u);
}

std::uint32_t noise_publish(NoiseField& field, LayerId layer, const vec3& pos,
                            const NoiseProfile& p, std::uint32_t actor);

std::uint32_t noise_step(NoiseField& field, std::uint32_t dtMs);

// Drop everything. For a floor change: a gunshot on floor -14 must not be audible
// to the crowd on floor 0, and layer ids are recycled by the streamer.
void noise_clear(NoiseField& field);

NoiseProfile sound_noise(SoundRow r);

NoiseProfile sound_noise_energy(SoundRow r, float joules);

}
