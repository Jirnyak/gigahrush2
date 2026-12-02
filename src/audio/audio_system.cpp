#include "audio/audio_system.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <algorithm>
#include <cmath>

namespace giga::audio {

AudioSystem::AudioSystem() {
}

AudioSystem::~AudioSystem() {
    shutdown();
}

bool AudioSystem::init() {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "[audio] SDL_InitSubSystem(SDL_INIT_AUDIO) failed: %s (running headless/silent)\n",
                     SDL_GetError());
        deviceOpen_ = false;
        return true; // Non-fatal for headless test suites
    }

    SDL_AudioSpec spec;
    spec.format = SDL_AUDIO_F32;
    spec.channels = kAudioChannels;
    spec.freq = static_cast<int>(kAudioSampleRate);

    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!stream_) {
        std::fprintf(stderr, "[audio] SDL_OpenAudioDeviceStream failed: %s (running headless/silent)\n",
                     SDL_GetError());
        deviceOpen_ = false;
        return true; // Non-fatal
    }

    if (!SDL_ResumeAudioStreamDevice(stream_)) {
        std::fprintf(stderr, "[audio] SDL_ResumeAudioStreamDevice warning: %s\n", SDL_GetError());
    }

    deviceOpen_ = true;
    std::fprintf(stderr, "[audio] AudioSystem initialized: 48 kHz stereo 32-bit float (SDL3 AudioStream)\n");
    return true;
}

void AudioSystem::shutdown() {
    if (stream_) {
        SDL_DestroyAudioStream(stream_);
        stream_ = nullptr;
    }
    deviceOpen_ = false;
    lastProcessedNoiseId_ = 0;
    mixer_.reset();
}

void AudioSystem::process_noise_events(const game::NoiseField& noiseField, LayerId activeLayer) {
    if (noiseField.quiet()) return;

    if (noiseField.nextId <= lastProcessedNoiseId_) {
        // NoiseField was cleared or reset
        lastProcessedNoiseId_ = 0;
    }

    uint32_t maxIdThisFrame = lastProcessedNoiseId_;

    for (std::size_t i = 0; i < game::kNoiseCap; ++i) {
        const game::Noise& n = noiseField.slot[i];
        if (n.id == 0 || n.id <= lastProcessedNoiseId_) continue;

        if (n.id > maxIdThisFrame) {
            maxIdThisFrame = n.id;
        }

        // NoiseField lives on the active layer only; LayerId is a slot index,
        // never a logical floor number, so drop anything not matching it.
        if (n.layer != activeLayer) continue;
        constexpr float layerGainMult = 1.0f;

        SoundId mappedSound = SoundId::None;
        switch (static_cast<game::NoiseSource>(n.source)) {
        case game::NoiseSource::WeaponFire:
            mappedSound = SoundId::Gunshot;
            break;
        case game::NoiseSource::Explosion:
            mappedSound = SoundId::Explosion;
            break;
        case game::NoiseSource::Melee:
            mappedSound = SoundId::MeleeHit;
            break;
        case game::NoiseSource::Container:
        case game::NoiseSource::Decoy:
            mappedSound = SoundId::ContainerOpen;
            break;
        case game::NoiseSource::Body:
            mappedSound = SoundId::BodyFall;
            break;
        case game::NoiseSource::Footstep:
            mappedSound = SoundId::Footstep;
            break;
        case game::NoiseSource::Door:
            mappedSound = SoundId::DoorMove;
            break;
        default:
            break;
        }

        if (mappedSound != SoundId::None) {
            float gain = std::clamp(static_cast<float>(n.severity) / 5.0f, 0.2f, 1.0f) * layerGainMult;
            mixer_.play_spatial_sound(mappedSound, vec3{n.x, n.y, n.z}, gain, kRefDistanceM, n.radius);
        }
    }

    lastProcessedNoiseId_ = maxIdThisFrame;
}

void AudioSystem::stop_spatial() {
    mixer_.clear_spatial_voices();
}

void AudioSystem::update(float dt, const vec3& listenerPos, float listenerYaw, float listenerPitch,
                         const MacroGrid& grid, const Field<float>* dangerField,
                         const game::SamosborState& samosbor,
                         const game::NoiseField& noiseField, float hudBrightness,
                         LayerId activeLayer) {
    (void)dt;

    // 1. Update Geiger counter danger and radiation dose level
    float dangerSample = 0.0f;
    if (dangerField) {
        int cx = wrap_macro(static_cast<int>(std::floor(listenerPos.x / kCellSize)));
        int cy = wrap_macro(static_cast<int>(std::floor(listenerPos.y / kCellSize)));
        int cz = wrap_macro(static_cast<int>(std::floor(listenerPos.z / kCellSize)));
        dangerSample = dangerField->at(cx, cy, cz);
    }
    mixer_.geiger().set_radiation(dangerSample, 0.0f);  // radDose придёт со своей системой

    // 2. Update Samosbor emergency siren with blast door and vertical distance attenuation
    bool sirenActive = (samosbor.phase == static_cast<std::uint8_t>(game::SamosborPhase::Warning) ||
                        samosbor.phase == static_cast<std::uint8_t>(game::SamosborPhase::Active));
    float sirenIntensity = 0.0f;
    if (sirenActive) {
        sirenIntensity = (samosbor.phase == static_cast<std::uint8_t>(game::SamosborPhase::Active)) ? 1.0f : 0.85f;

    }
    mixer_.siren().set_active(sirenActive, sirenIntensity);

    // 3. Update Ambient CRT whine and grid hum
    mixer_.ambient().set_hud_brightness(hudBrightness);

    // 4. Ingest semantic noise events into 3D spatial voices (with voxel wall attenuation)
    process_noise_events(noiseField, activeLayer);

    // 5. Hardware audio streaming pump
    if (stream_ && deviceOpen_) {
        constexpr int kTargetQueuedBytes = 2048 * sizeof(float) * kAudioChannels; // ~42 ms buffer
        int currentQueued = SDL_GetAudioStreamQueued(stream_);

        while (currentQueued < kTargetQueuedBytes) {
            mixer_.mix_frames(renderBuffer_, kAudioBlockFrames, listenerPos, listenerYaw, listenerPitch, &grid);
            int pushBytes = kAudioBlockFrames * kAudioChannels * static_cast<int>(sizeof(float));
            if (!SDL_PutAudioStreamData(stream_, renderBuffer_, pushBytes)) {
                break;
            }
            currentQueued += pushBytes;
        }
    }
}


} // namespace giga::audio
