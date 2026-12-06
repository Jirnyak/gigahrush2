#include "audio/audio_system.h"
#include "audio/spatial_audio.h"
#include "core/wrap.h"
#include "game/noise.h"
#include "game/sound_field.h"
#include "sim/camera.h"
#include "world/field.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/subfield.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <algorithm>
#include <cmath>

namespace giga::audio {

namespace {

constexpr const char* kSoundName[] = {"—",     "выстрел", "взрыв",  "удар",  "шаг",   "дверь",
                                      "ящик",  "падение", "рык",    "искра", "подбор"};
static_assert(std::size(kSoundName) == static_cast<std::size_t>(SoundId::Count));

}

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

void AudioSystem::process_noise_events(const game::NoiseField& noiseField,
                                       const vec3& listenerPos,
                                       LayerId activeLayer) {
    if (noiseField.quiet()) return;

    if (noiseField.nextId <= lastProcessedNoiseId_) {
        // NoiseField was cleared or reset
        lastProcessedNoiseId_ = 0;
    }

    std::uint32_t maxIdThisFrame = lastProcessedNoiseId_;

    for (std::size_t i = 0; i < game::kNoiseCap; ++i) {
        const game::Noise& n = noiseField.slot[i];
        if (n.id == 0 || n.id <= lastProcessedNoiseId_) continue;

        if (n.id > maxIdThisFrame) {
            maxIdThisFrame = n.id;
        }

        // NoiseField lives on the active layer only; LayerId is a slot index,
        // never a logical floor number, so drop anything not matching it.
        if (n.layer != activeLayer) continue;

        const vec3 srcPos{n.x, n.y, n.z};
        const float maxRange = n.radius + 4.0f;
        if (wrap_dist2(listenerPos, srcPos, kWorldExtent) > maxRange * maxRange) {
            continue;
        }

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
            float gain = std::clamp(static_cast<float>(n.severity) / 5.0f, 0.2f, 1.0f);
            mixer_.play_spatial_sound(mappedSound, srcPos, gain, kRefDistanceM,
                                      n.radius, n.id);
        }
    }

    lastProcessedNoiseId_ = maxIdThisFrame;
}

void AudioSystem::stop_spatial() {
    mixer_.clear_spatial_voices();
}

void AudioSystem::update(float dt, const vec3& listenerPos, float listenerYaw, float listenerPitch,
                         const MacroGrid& grid, const Field<float>* dangerField,
                         const game::NoiseField& noiseField, float hudBrightness,
                         LayerId activeLayer,
                         const game::SoundField* soundField,
                         const SubField<CellType>* subMat,
                         const GravityFrame* gravityFrame) {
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

    // 2. Update Ambient CRT whine and grid hum
    mixer_.ambient().set_hud_brightness(hudBrightness);

    // 3. Ingest semantic noise events and evaluate through the unified SoundField judge
    process_noise_events(noiseField, listenerPos, activeLayer);

    if (stream_ && deviceOpen_) {
        static const game::SoundField kEmptySoundField{};
        const game::SoundField& sf = soundField ? *soundField : kEmptySoundField;
        for (int i = 0; i < kMaxSpatialVoices; ++i) {
            SpatialVoice& v = mixer_.voice(i);
            if (!v.active) continue;

            game::SoundEval ev{};
            float rangeM = v.maxDist;
            bool usedNoise = false;
            if (v.noiseId != 0u && !noiseField.quiet()) {
                for (const game::Noise& n : noiseField.slot) {
                    if (n.id == v.noiseId && n.layer == activeLayer) {
                        ev = game::sound_eval_noise(sf, grid, subMat, n, listenerPos, 1.0f);
                        rangeM = n.radius;
                        usedNoise = true;
                        break;
                    }
                }
            }
            if (!usedNoise) {
                ev = game::sound_eval_point(&sf, grid, subMat, v.pos, listenerPos,
                                            v.maxDist, 1.0f);
            }
            if (!v.acoustic.valid && ev.audible && v.sound != SoundId::Footstep)
                std::fprintf(stderr,
                             "[ухо] %s: прямо %.1f м, путь поля %.1f м, дальность %.0f м, "
                             "громкость %.3f (сила %.2f)\n",
                             kSoundName[static_cast<std::size_t>(v.sound)],
                             static_cast<double>(wrap_dist(listenerPos, v.pos, kWorldExtent)),
                             static_cast<double>(ev.effectiveDistM),
                             static_cast<double>(rangeM),
                             static_cast<double>(
                                 spatial_distance_gain(ev.effectiveDistM, v.refDist, rangeM) *
                                 v.gain),
                             static_cast<double>(v.gain));
            v.acoustic.apparentPos = ev.apparentPos;
            v.acoustic.distM = ev.effectiveDistM;
            v.acoustic.rangeM = rangeM;
            v.acoustic.audible = ev.audible;
            v.acoustic.cutoffHz = ev.cutoffHz;
            v.acoustic.valid = true;
        }

        const GravityFrame gf =
            gravityFrame ? *gravityFrame : regime_frame(GravityRegime::NegZ);
        const CameraBasis basis = camera_basis(listenerYaw, listenerPitch, gf);

        constexpr int kTargetQueuedBytes = 2048 * sizeof(float) * kAudioChannels; // ~42 ms buffer
        int currentQueued = SDL_GetAudioStreamQueued(stream_);

        while (currentQueued < kTargetQueuedBytes) {
            mixer_.mix_frames(renderBuffer_, kAudioBlockFrames, listenerPos, basis);
            int pushBytes = kAudioBlockFrames * kAudioChannels * static_cast<int>(sizeof(float));
            if (!SDL_PutAudioStreamData(stream_, renderBuffer_, pushBytes)) {
                break;
            }
            currentQueued += pushBytes;
        }
    }
}


} // namespace giga::audio
