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

inline constexpr int kBasisHop = 256;
inline constexpr int kBasisSines = 32;
inline constexpr int kBasisBands = 16;
inline constexpr float kBasisBandLoHz = 40.0f;
inline constexpr float kBasisBandHiHz = 16000.0f;
static_assert(kAudioBlockFrames % kBasisHop == 0);

inline constexpr std::uint8_t kNoSound = game::kSoundCount;
inline constexpr int kClipSlots = 2 * kBasisSines;
inline constexpr int kVoiceSlots = kClipSlots;
static_assert(kVoiceSlots >= game::kSoundPartialMax);
inline constexpr std::uint32_t kNoClip = 0xFFFFFFFFu;
inline constexpr int kMaxVoiceBuffers = 4;
inline constexpr std::uint32_t kMaxVoiceSamples = 480000u;
inline constexpr std::uint8_t kNoVoiceBuf = 0xFFu;

inline constexpr bool sound_follows_actor(game::SoundRow r) noexcept {
    switch (r) {
    case game::SoundRow::Shot:
    case game::SoundRow::Shot762x39:
    case game::SoundRow::Shot762x54r:
    case game::SoundRow::ShotShell:
    case game::SoundRow::ShotDoublebarrel:
    case game::SoundRow::ShotSmg:
    case game::SoundRow::ShotPlasma:
    case game::SoundRow::ShotGauss:
    case game::SoundRow::ShotEnergyHeavy:
    case game::SoundRow::MagOut:
    case game::SoundRow::MagIn:
    case game::SoundRow::Bolt:
    case game::SoundRow::DryFire:
    case game::SoundRow::PumpRack:
    case game::SoundRow::MagOutAk:
    case game::SoundRow::MagInAk:
    case game::SoundRow::BoltAk:
    case game::SoundRow::MechAk:
    case game::SoundRow::MagOutPm:
    case game::SoundRow::MagInPm:
    case game::SoundRow::BoltPm:
    case game::SoundRow::MechPm:
    case game::SoundRow::Pouch:
    case game::SoundRow::Eat:
    case game::SoundRow::Drink:
    case game::SoundRow::MedBandage:
    case game::SoundRow::GasmaskBreath:
    case game::SoundRow::GasCough:
    case game::SoundRow::PlayerHurt:
    case game::SoundRow::Scream:
    case game::SoundRow::StepCloth:
    case game::SoundRow::CorpseSearch:
    case game::SoundRow::PsiWhisper:
        return true;
    default:
        return false;
    }
}

struct AcousticEval {
    vec3 apparentPos{0.0f, 0.0f, 0.0f};
    float band[kBasisBands]{};
    float directMix = 0.0f;
    float directGain = 0.0f;
    float voiceCutoffHz = 20000.0f;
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
    std::uint32_t actor = 0;
    std::uint32_t serial = 0;
    std::uint32_t ageSamples = 0;
    std::uint32_t totalSamples = 0;
    std::uint32_t clip = kNoClip;
    std::uint32_t clipFrames = 0;
    std::uint32_t pcmFirst = kNoClip;
    std::uint32_t pcmSamples = 0;
    float pcmCursor = 0.0f;
    float directMixCur = 0.0f;
    float directGainPrevL = 0.0f;
    float directGainPrevR = 0.0f;
    float voiceLpZ = 0.0f;
    float pitch = 1.0f;
    std::uint8_t row = kNoSound;
    std::uint8_t voiceBuf = kNoVoiceBuf;
    bool active = false;
    bool followActor = false;
    bool isVoice = false;
    bool directInit = false;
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

}
