#include "audio/audio_system.h"
#include "audio/spatial_audio.h"
#include "core/wrap.h"
#include "game/noise.h"
#include "game/sound_field.h"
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

void SDLCALL audio_feed(void* user, SDL_AudioStream*, int additional, int) {
    static_cast<AudioSystem*>(user)->feed(additional);
}

struct Heard {
    game::SoundEval ev;
    float band[kBasisBands];
};

void hear(const AudioMixer& m, const game::SoundEval& ev, Heard& out) {
    out.ev = ev;
    for (int b = 0; b < kBasisBands; ++b)
        out.band[b] = game::sound_band_gain(ev, m.band_centre_hz(b));
}

float heard_level(const game::SoundEval& ev, float gain, float refDist, float rangeM) {
    return ev.audible ? gain * spatial_distance_gain(ev.effectiveDistM, refDist, rangeM) : 0.0f;
}

void apply_eval(SpatialVoice& v, const Heard& h, float rangeM) {
    v.level = heard_level(h.ev, v.gain, v.refDist, rangeM);
    v.acoustic.apparentPos = h.ev.apparentPos;
    v.acoustic.distM = h.ev.effectiveDistM;
    v.acoustic.rangeM = rangeM;
    v.acoustic.audible = h.ev.audible;
    std::copy(std::begin(h.band), std::end(h.band), v.acoustic.band);
    v.acoustic.valid = true;
}

double band_db(const game::SoundEval& ev, float freqHz) {
    return 20.0 * std::log10(static_cast<double>(game::sound_band_gain(ev, freqHz)) + 1e-12);
}

float noise_gain(const game::Noise& n) {
    return std::clamp(static_cast<float>(n.severity) / 5.0f, 0.2f, 1.0f);
}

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
        return true;
    }

    SDL_AudioSpec spec;
    spec.format = SDL_AUDIO_F32;
    spec.channels = kAudioChannels;
    spec.freq = static_cast<int>(kAudioSampleRate);

    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_feed, this);
    if (!stream_) {
        std::fprintf(stderr, "[audio] SDL_OpenAudioDeviceStream failed: %s (running headless/silent)\n",
                     SDL_GetError());
        deviceOpen_ = false;
        return true;
    }

    deviceOpen_ = true;
    std::fprintf(stderr, "[audio] AudioSystem initialized: 48 kHz stereo 32-bit float, сборка в потоке устройства\n");
    return true;
}

void AudioSystem::shutdown() {
    if (stream_) {
        SDL_DestroyAudioStream(stream_);
        stream_ = nullptr;
    }
    deviceOpen_ = false;
    resumed_ = false;
    lastProcessedNoiseId_ = 0;
    mixer_.reset();
}

void AudioSystem::feed(int bytes) {
    constexpr int kFrameBytes = static_cast<int>(sizeof(float)) * kAudioChannels;
    int frames = (bytes + kFrameBytes - 1) / kFrameBytes;
    while (frames > 0) {
        const int n = std::min(frames, kAudioBlockFrames);
        mixer_.mix_frames(renderBuffer_, n, listenerPos_, listenerBasis_);
        if (!SDL_PutAudioStreamData(stream_, renderBuffer_, n * kFrameBytes)) return;
        frames -= n;
    }
}

void AudioSystem::stop_spatial() {
    if (stream_) SDL_LockAudioStream(stream_);
    mixer_.clear_spatial_voices();
    if (stream_) SDL_UnlockAudioStream(stream_);
}

void AudioSystem::update(float dt, const vec3& listenerPos, float listenerYaw, float listenerPitch,
                         const MacroGrid& grid, const Field<float>* dangerField,
                         const game::NoiseField& noiseField, float hudBrightness,
                         LayerId activeLayer,
                         const game::SoundField* soundField,
                         const SubField<CellType>* subMat,
                         const GravityFrame* gravityFrame) {
    (void)dt;
    if (!stream_ || !deviceOpen_) return;

    float dangerSample = 0.0f;
    if (dangerField) {
        int cx = wrap_macro(static_cast<int>(std::floor(listenerPos.x / kCellSize)));
        int cy = wrap_macro(static_cast<int>(std::floor(listenerPos.y / kCellSize)));
        int cz = wrap_macro(static_cast<int>(std::floor(listenerPos.z / kCellSize)));
        dangerSample = dangerField->at(cx, cy, cz);
    }

    static const game::SoundField kEmptySoundField{};
    const game::SoundField& sf = soundField ? *soundField : kEmptySoundField;

    struct Fresh {
        game::Noise n;
        Heard heard;
        float level;
    };
    Fresh fresh[game::kNoiseCap];
    std::size_t freshCount = 0;
    if (!noiseField.quiet()) {
        if (noiseField.nextId <= lastProcessedNoiseId_) lastProcessedNoiseId_ = 0;
        std::uint32_t maxId = lastProcessedNoiseId_;
        for (const game::Noise& n : noiseField.slot) {
            if (n.id == 0 || n.id <= lastProcessedNoiseId_) continue;
            maxId = std::max(maxId, n.id);
            if (n.layer != activeLayer || n.sound >= game::kSoundCount) continue;
            const vec3 srcPos{n.x, n.y, n.z};
            const float maxRange = n.radius + 4.0f;
            if (wrap_dist2(listenerPos, srcPos, kWorldExtent) > maxRange * maxRange) continue;
            Fresh& f = fresh[freshCount];
            f.n = n;
            hear(mixer_, game::sound_eval_noise(sf, grid, subMat, n, listenerPos, 1.0f), f.heard);
            const game::SoundEval& ev = f.heard.ev;
            f.level = heard_level(ev, noise_gain(n), kRefDistanceM, n.radius);
            if (f.level > 0.0f) ++freshCount;
            if (ev.audible && n.sound != static_cast<std::uint8_t>(game::SoundRow::Step))
                std::fprintf(stderr,
                             "[ухо] %s: прямо %.1f м, путь поля %.1f м, дальность %.0f м, "
                             "громкость %.3f (сила %.2f), %s, полосы 1 кГц %.0f дБ, 8 кГц %.0f дБ\n",
                             game::kSoundDefs[n.sound].id,
                             static_cast<double>(wrap_dist(listenerPos, srcPos, kWorldExtent)),
                             static_cast<double>(ev.effectiveDistM),
                             static_cast<double>(n.radius),
                             static_cast<double>(spatial_distance_gain(ev.effectiveDistM,
                                                                       kRefDistanceM, n.radius) *
                                                 noise_gain(n)),
                             static_cast<double>(noise_gain(n)),
                             ev.viaAir ? "воздух" : (ev.surfaceMassKgM2 > 0.0f ? "стена" : "прямо"),
                             band_db(ev, 1000.0f),
                             band_db(ev, 8000.0f));
        }
        lastProcessedNoiseId_ = maxId;
        std::sort(fresh, fresh + freshCount,
                  [](const Fresh& a, const Fresh& b) { return a.level > b.level; });
    }

    struct Live {
        std::uint32_t serial;
        std::uint32_t noiseId;
        vec3 pos;
        float maxDist;
        float rangeM;
        Heard heard;
    };
    Live live[kMaxSpatialVoices];
    SDL_LockAudioStream(stream_);
    for (int i = 0; i < kMaxSpatialVoices; ++i) {
        const SpatialVoice& v = mixer_.voice(i);
        live[i].serial = v.active ? v.serial : 0u;
        live[i].noiseId = v.noiseId;
        live[i].pos = v.pos;
        live[i].maxDist = v.maxDist;
    }
    SDL_UnlockAudioStream(stream_);

    for (Live& l : live) {
        if (l.serial == 0u) continue;
        const game::Noise* rec = nullptr;
        if (l.noiseId != 0u && !noiseField.quiet()) {
            for (const game::Noise& n : noiseField.slot) {
                if (n.id == l.noiseId && n.layer == activeLayer) {
                    rec = &n;
                    break;
                }
            }
        }
        if (rec) {
            hear(mixer_, game::sound_eval_noise(sf, grid, subMat, *rec, listenerPos, 1.0f),
                 l.heard);
            l.rangeM = rec->radius;
        } else {
            hear(mixer_,
                 game::sound_eval_point(&sf, grid, subMat, l.pos, listenerPos, l.maxDist, 1.0f),
                 l.heard);
            l.rangeM = l.maxDist;
        }
    }

    const GravityFrame gf = gravityFrame ? *gravityFrame : regime_frame(GravityRegime::NegZ);
    const CameraBasis basis = camera_basis(listenerYaw, listenerPitch, gf);

    SDL_LockAudioStream(stream_);
    for (int i = 0; i < kMaxSpatialVoices; ++i) {
        SpatialVoice& v = mixer_.voice(i);
        if (live[i].serial != 0u && v.active && v.serial == live[i].serial)
            apply_eval(v, live[i].heard, live[i].rangeM);
    }
    for (std::size_t k = 0; k < freshCount; ++k) {
        const game::Noise& n = fresh[k].n;
        const int slot =
            mixer_.play_spatial_sound(n.sound, vec3{n.x, n.y, n.z}, noise_gain(n),
                                      fresh[k].level, kRefDistanceM, n.radius, n.id);
        if (slot >= 0) apply_eval(mixer_.voice(slot), fresh[k].heard, n.radius);
    }
    mixer_.geiger().set_radiation(dangerSample, 0.0f);
    mixer_.ambient().set_hud_brightness(hudBrightness);
    mixer_.latch_config();
    listenerPos_ = listenerPos;
    listenerBasis_ = basis;
    SDL_UnlockAudioStream(stream_);
    if (!resumed_) {
        resumed_ = true;
        if (!SDL_ResumeAudioStreamDevice(stream_))
            std::fprintf(stderr, "[audio] SDL_ResumeAudioStreamDevice warning: %s\n", SDL_GetError());
    }
}

} // namespace giga::audio
