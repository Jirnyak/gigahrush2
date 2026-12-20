#pragma once

#include <cstddef>
#include <cstdint>
#include "core/math.h"
#include "game/sound_table.h"

namespace giga::audio {

inline constexpr float kAudioSampleRate = 48000.0f;
inline constexpr int kAudioChannels = 2;
inline constexpr int kAudioBlockFrames = 512;
inline constexpr int kMaxSpatialVoices = 32;

// 256 samples = 5.33 ms at 48 kHz: the frame of the basis probes the owner judged by ear
inline constexpr int kBasisHop = 256;
// 32 + 16: the cheapest size the owner could not tell from 128 sines + 32 bands
inline constexpr int kBasisSines = 32;
inline constexpr int kBasisBands = 16;
inline constexpr float kBasisBandLoHz = 40.0f;
inline constexpr float kBasisBandHiHz = 16000.0f;
static_assert(kAudioBlockFrames % kBasisHop == 0);

inline constexpr std::uint8_t kNoSound = game::kSoundCount;
// 64 = the 32 live sines of a frame plus a free slot for each, so a fading track never blocks a birth
inline constexpr int kClipSlots = 2 * kBasisSines;
inline constexpr int kVoiceSlots = kClipSlots;
static_assert(kVoiceSlots >= game::kSoundPartialMax);
inline constexpr std::uint32_t kNoClip = 0xFFFFFFFFu;

struct AcousticEval {
    vec3 apparentPos{0.0f, 0.0f, 0.0f};
    float band[kBasisBands]{};
    bool audible = false;
    bool valid = false;
};

struct SpatialVoice {
    vec3 pos{0.0f, 0.0f, 0.0f};
    float gain = 1.0f;
    float level = 0.0f;
    float sourceDb = 0.0f;
    std::uint32_t delaySamples = 0;
    AcousticEval acoustic{};
    std::uint32_t noiseId = 0;
    std::uint32_t serial = 0;
    std::uint32_t ageSamples = 0;
    std::uint32_t totalSamples = 0;
    std::uint32_t clip = kNoClip;
    std::uint32_t pcmOffset = 0u;
    std::uint32_t pcmCount = 0u;
    double pcmCursor = 0.0;
    float dryMix = 0.0f;
    float dryTarget = 0.0f;
    std::uint32_t actorToken = 0u;
    bool followActor = false;
    float pitch = 1.0f;
    std::uint8_t row = kNoSound;
    bool active = false;
    float gainL = 0.0f;
    float gainR = 0.0f;
    float band[kBasisBands]{};
    float phase[kVoiceSlots]{};
    float lastL[kVoiceSlots]{};
    float lastR[kVoiceSlots]{};
};

struct AudioConfig {
    float masterGain = 0.8f;
    float sfxGain = 1.0f;
    float ambientGain = 0.6f;
    bool enabled = true;
};

} // namespace giga::audio
