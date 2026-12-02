#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/math.h"
#include "world/level_stack.h"

namespace giga::game {

struct RangedDef;

enum class NoiseSource : std::uint8_t {
    None = 0,
    WeaponFire,   // a gun going off — the loudest thing in the game
    Melee,        // a heavy or metal swing connecting
    Footstep,     // reserved; nothing publishes this yet
    Door,         // reserved; there are no doors yet
    Container,    // a crate/safe being opened
    Body,         // something hitting the floor dead
    Siren,        // samosbor warning; reserved
    Explosion,    // a grenade going off — louder than any gun, and the only
                  // severity-5 source in the tree ([combat.cpp] projectile_step)
    Decoy,        // a thrown noisemaker; reserved
    Count
};

inline constexpr std::uint8_t kNoiseSeverityMax = 5;

// One noise event. POD, exactly 32 bytes, no interior padding, trivially
// copyable — same stance as MobDef and Event.
struct Noise {
    float x = 0.0f;              //  0  world metres; x/y/z all wrap toroidally
    float y = 0.0f;              //  4
    float z = 0.0f;              //  8
    float radius = 0.0f;         // 12  audible where the toroidal distance is <= this
    std::uint32_t id = 0;        // 16  monotonic, never reused; 0 means "empty slot"
    std::uint32_t actor = 0;     // 20
    std::uint16_t ttlMs = 0;     // 24  remaining life — this is the fade
    std::uint16_t lifeMs = 0;    // 26  life at publish, so age = lifeMs - ttlMs
    std::uint8_t layer = 0;      // 28  LayerId, truncated; see kNoiseLayerMax
    std::uint8_t source = 0;     // 29  NoiseSource
    std::uint8_t severity = 0;   // 30  0..kNoiseSeverityMax
    std::uint8_t pad_ = 0;       // 31
};
static_assert(sizeof(Noise) == 32, "Noise must stay a tight 32-byte row");
static_assert(alignof(Noise) == 4);
static_assert(std::is_trivially_copyable_v<Noise>);

inline constexpr LayerId kNoiseLayerMax = 255u;

inline constexpr std::size_t kNoiseCap = 64;

inline constexpr float kNoiseRadiusCap = 48.0f;
inline constexpr float kNoiseRadiusMin = 0.75f;

// The field. Fixed storage, no allocation, trivially copyable.
struct NoiseField {
    std::array<Noise, kNoiseCap> slot{};
    std::uint32_t nextId = 1;      // 0 is reserved for "no noise"
    std::uint32_t dropped = 0;     // refused publishes since construction
    std::uint16_t liveCount = 0;   // maintained by publish/sweep, so quiet() is O(1)
    std::uint16_t pad_ = 0;

    bool quiet() const { return liveCount == 0; }
    std::size_t live() const { return liveCount; }
};
static_assert(std::is_trivially_copyable_v<NoiseField>);
static_assert(sizeof(NoiseField) == kNoiseCap * sizeof(Noise) + 12,
              "NoiseField is a flat POD; a hidden member would break memcpy/serialise");

struct NoiseProfile {
    float radius = 0.0f;
    std::uint16_t ttlMs = 0;
    std::uint8_t severity = 0;
    NoiseSource source = NoiseSource::None;
};

std::uint32_t noise_publish(NoiseField& field, LayerId layer, const vec3& pos,
                            const NoiseProfile& p, std::uint32_t actor);

std::uint32_t noise_step(NoiseField& field, std::uint32_t dtMs);

// Drop everything. For a floor change: a gunshot on floor -14 must not be audible
// to the crowd on floor 0, and layer ids are recycled by the streamer.
void noise_clear(NoiseField& field);

NoiseProfile weapon_fire_noise(const RangedDef& d);

NoiseProfile blast_noise(float blastRadiusM);

NoiseProfile body_fall_noise();

NoiseProfile container_open_noise();

float noise_distance(const Noise& n, const vec3& pos);

bool noise_audible(const Noise& n, const vec3& pos, float hearingMult);

const Noise* loudest_heard(const NoiseField& field, LayerId layer, const vec3& pos,
                           float hearingMult, std::uint8_t minSeverity,
                           std::uint32_t ignoreActor, float* outDist);

const char* noise_source_name(NoiseSource s);

} // namespace giga::game
