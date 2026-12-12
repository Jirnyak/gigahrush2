#include "audio/audio_system.h"
#include "core/wrap.h"
#include "game/noise.h"
#include "game/sound_field.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/subfield.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <system_error>

namespace giga::audio {

static_assert(kBasisBandLoHz == game::kSoundLowHz);

namespace {

void SDLCALL audio_feed(void* user, SDL_AudioStream*, int additional, int) {
    static_cast<AudioSystem*>(user)->feed(additional);
}

struct Heard {
    game::SoundEval ev;
    float band[kBasisBands];
    float peak;
};

// слышно между −8 и −40 dBFS: путь источника до порога слуха сжимается в это окно, а короче окна — нет
constexpr float kEarWindowDb = 40.0f - 8.0f;

void hear(const AudioMixer& m, const game::SoundEval& ev, Heard& out) {
    out.ev = ev;
    out.peak = 0.0f;
    float db[kBasisBands];
    for (int b = 0; b < kBasisBands; ++b) db[b] = game::sound_band_db(ev, m.band_centre_hz(b));
    const float eventDb = std::max(game::sound_band_db(ev, game::kBodyBandHz), game::kHearingFloorDb);
    const float span = ev.sourceDb - game::kHearingFloorDb;
    const float share = span > kEarWindowDb ? kEarWindowDb / span : 1.0f;
    const float liftDb = (1.0f - share) * (ev.sourceDb - eventDb);
    for (int b = 0; b < kBasisBands; ++b) {
        out.band[b] = 0.0f;
        if (!(db[b] > game::kHearingFloorDb)) continue;
        const float aboveFloor = 1.0f - std::pow(10.0f, (game::kHearingFloorDb - db[b]) / 10.0f);
        out.band[b] =
            std::pow(10.0f, (db[b] - ev.sourceDb + liftDb) / 20.0f) * std::sqrt(aboveFloor);
        out.peak = std::max(out.peak, out.band[b]);
    }
}

void apply_eval(SpatialVoice& v, const Heard& h) {
    v.level = v.gain * h.peak;
    v.acoustic.apparentPos = h.ev.apparentPos;
    v.acoustic.audible = h.peak > 0.0f;
    std::copy(std::begin(h.band), std::end(h.band), v.acoustic.band);
    v.acoustic.valid = true;
}

bool can_reach_floor(float sourceDb, float directM) {
    return sourceDb - 20.0f * std::log10(std::max(directM, 1.0f)) > game::kHearingFloorDb;
}

bool is_dir(const std::string& utf8) {
    std::error_code ec;
    const std::u8string u8(utf8.begin(), utf8.end());
    return std::filesystem::is_directory(std::filesystem::path(u8), ec);
}

std::string resolve_sound_dir() {
    if (const char* env = std::getenv("GIGA_SOUND_DIR"); env && *env && is_dir(env)) return env;
    if (const char* base = SDL_GetBasePath(); base && *base) {
        for (const char* rel : {"data/sounds", "../data/sounds"}) {
            const std::string p = std::string(base) + rel;
            if (is_dir(p)) return p;
        }
    }
    for (const char* rel : {"data/sounds", "../data/sounds", "../../data/sounds"}) {
        if (is_dir(rel)) return rel;
    }
    return {};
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

    load_sound_files();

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

void AudioSystem::load_sound_files() {
    int named = 0;
    for (const game::SoundDef& snd : game::kSoundDefs) named += snd.takeCount;
    if (named == 0) return;
    const std::string dir = resolve_sound_dir();
    if (dir.empty()) {
        std::fprintf(stderr, "[звук] каталог data/sounds не найден — %d файлов не загружено, "
                             "звучит синтез строк\n", named);
        return;
    }
    const Uint64 t0 = SDL_GetTicksNS();
    const SDL_AudioSpec want{SDL_AUDIO_F32, 1, static_cast<int>(kAudioSampleRate)};
    int loaded = 0;
    std::uint64_t samples = 0;
    std::uint64_t dropped = 0;
    for (std::uint8_t row = 0; row < game::kSoundCount; ++row) {
        const game::SoundDef& snd = game::kSoundDefs[row];
        for (int t = 0; t < snd.takeCount; ++t) {
            const std::string path = dir + "/" + snd.take[t];
            SDL_AudioSpec spec{};
            Uint8* wav = nullptr;
            Uint32 wavLen = 0;
            if (!SDL_LoadWAV(path.c_str(), &spec, &wav, &wavLen)) {
                std::fprintf(stderr, "[звук] %s: %s не прочитан: %s\n", snd.id, path.c_str(),
                             SDL_GetError());
                continue;
            }
            Uint8* pcm = nullptr;
            int pcmLen = 0;
            const bool ok = SDL_ConvertAudioSamples(&spec, wav, static_cast<int>(wavLen), &want,
                                                    &pcm, &pcmLen);
            SDL_free(wav);
            if (!ok) {
                std::fprintf(stderr, "[звук] %s: %s не переведён в моно 48 кГц: %s\n", snd.id,
                             path.c_str(), SDL_GetError());
                continue;
            }
            const std::size_t n = static_cast<std::size_t>(pcmLen) / sizeof(float);
            const BasisTranscodeStats st =
                mixer_.load_take(row, reinterpret_cast<const float*>(pcm), n);
            SDL_free(pcm);
            if (st.frames == 0) continue;
            ++loaded;
            samples += n;
            dropped += st.droppedPeaks;
        }
    }
    const double ms = static_cast<double>(SDL_GetTicksNS() - t0) * 1e-6;
    std::fprintf(stderr,
                 "[звук] файлов %d из %d, %.1f с звука, кадров базиса %zu (%.1f МиБ), "
                 "пиков без слота %llu, разложено за %.0f мс\n",
                 loaded, named, static_cast<double>(samples) / kAudioSampleRate,
                 mixer_.bank_frames(),
                 static_cast<double>(mixer_.bank_frames() * sizeof(BasisFrame)) / (1 << 20),
                 static_cast<unsigned long long>(dropped), ms);
}

void AudioSystem::print_take_stats() {
    const AudioMixer::TakeStats ts = mixer_.take_stats_take();
    if (ts.picks == 0) {
        takeStatS_ = 0.0f;
        return;
    }
    std::fprintf(stderr,
                 "[дубли] за %.0f с: голосов из файлов %u, тот же дубль подряд %u; "
                 "высота ×%.3f…×%.3f, громкость %+.1f…%+.1f дБ\n",
                 static_cast<double>(takeStatS_), ts.picks, ts.repeats,
                 static_cast<double>(ts.pitchLo), static_cast<double>(ts.pitchHi),
                 static_cast<double>(ts.varDbLo), static_cast<double>(ts.varDbHi));
    takeStatS_ = 0.0f;
}

void AudioSystem::shutdown() {
    if (deviceOpen_) print_take_stats();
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
                         const MacroGrid& grid, const game::NoiseField& noiseField,
                         LayerId activeLayer,
                         const game::SoundField* soundField,
                         const SubField<CellType>* subMat,
                         const GravityFrame* gravityFrame) {
    if (!stream_ || !deviceOpen_) return;
    takeStatS_ += dt;
    if (takeStatS_ >= 10.0f) print_take_stats();

    static const game::SoundField kEmptySoundField{};
    const game::SoundField& sf = soundField ? *soundField : kEmptySoundField;

    struct Fresh {
        game::Noise n;
        Heard heard;
        float level;
        std::uint32_t delaySamples;
    };
    Fresh fresh[game::kNoiseCap];
    std::size_t freshCount = 0;
    if (!noiseField.quiet()) {
        if (noiseField.nextId <= lastProcessedNoiseId_) lastProcessedNoiseId_ = 0;
        std::uint32_t maxId = lastProcessedNoiseId_;
        for (std::size_t ni = 0; ni < game::kNoiseCap; ++ni) {
            const game::Noise& n = noiseField.slot[ni];
            if (n.id == 0 || n.id <= lastProcessedNoiseId_) continue;
            maxId = std::max(maxId, n.id);
            if (n.layer != activeLayer || n.sound >= game::kSoundCount) continue;
            const vec3 srcPos{n.x, n.y, n.z};
            const float direct = wrap_dist(listenerPos, srcPos, kWorldExtent);
            if (!can_reach_floor(n.levelDb, direct)) continue;
            Fresh& f = fresh[freshCount];
            f.n = n;
            hear(mixer_, game::sound_eval_noise(sf, grid, subMat, noiseField, ni, listenerPos, 1.0f),
                 f.heard);
            const game::SoundEval& ev = f.heard.ev;
            f.level = f.heard.peak;
            const float flightS = ev.flightS - static_cast<float>(n.lifeMs - n.ttlMs) * 0.001f;
            f.delaySamples = flightS > 0.0f
                                 ? static_cast<std::uint32_t>(flightS * kAudioSampleRate)
                                 : 0u;
            if (f.level > 0.0f) ++freshCount;
            if (f.level > 0.0f && n.source != static_cast<std::uint8_t>(game::NoiseSource::Footstep))
                std::fprintf(stderr,
                             "[ухо] %s: прямо %.1f м, путь %.1f м (%s), источник %.0f дБ, "
                             "у уха 100 Гц %.0f, 500 Гц %.0f, 1 кГц %.0f, 8 кГц %.0f дБ, "
                             "громкость %.4f, придёт через %.0f мс, %s\n",
                             game::kSoundDefs[n.sound].id, static_cast<double>(direct),
                             static_cast<double>(ev.pathM),
                             ev.viaAir ? "воздух" : (ev.wall.runs > 0u || ev.wall.limpKgM2 > 0.0f ? "стена" : "прямо"),
                             static_cast<double>(ev.sourceDb),
                             static_cast<double>(game::sound_band_db(ev, 100.0f)),
                             static_cast<double>(game::sound_band_db(ev, 500.0f)),
                             static_cast<double>(game::sound_band_db(ev, 1000.0f)),
                             static_cast<double>(game::sound_band_db(ev, 8000.0f)),
                             static_cast<double>(f.level),
                             static_cast<double>(f.delaySamples) * 1000.0 / kAudioSampleRate,
                             mixer_.take_count(n.sound) > 0 ? "файл" : "синтез строки");
        }
        lastProcessedNoiseId_ = maxId;
        std::sort(fresh, fresh + freshCount,
                  [](const Fresh& a, const Fresh& b) { return a.level > b.level; });
    }

    struct Live {
        std::uint32_t serial;
        std::uint32_t noiseId;
        vec3 pos;
        float sourceDb;
        Heard heard;
    };
    Live live[kMaxSpatialVoices];
    SDL_LockAudioStream(stream_);
    for (int i = 0; i < kMaxSpatialVoices; ++i) {
        const SpatialVoice& v = mixer_.voice(i);
        live[i].serial = v.active ? v.serial : 0u;
        live[i].noiseId = v.noiseId;
        live[i].pos = v.pos;
        live[i].sourceDb = v.sourceDb;
    }
    SDL_UnlockAudioStream(stream_);

    for (Live& l : live) {
        if (l.serial == 0u) continue;
        const game::Noise* rec = nullptr;
        std::size_t recSlot = game::kNoiseCap;
        if (l.noiseId != 0u && !noiseField.quiet()) {
            for (std::size_t ni = 0; ni < game::kNoiseCap; ++ni) {
                const game::Noise& n = noiseField.slot[ni];
                if (n.id == l.noiseId && n.layer == activeLayer) {
                    rec = &n;
                    recSlot = ni;
                    break;
                }
            }
        }
        if (rec) {
            hear(mixer_,
                 game::sound_eval_noise(sf, grid, subMat, noiseField, recSlot, listenerPos, 1.0f),
                 l.heard);
        } else {
            hear(mixer_,
                 game::sound_eval_point(&sf, grid, subMat, l.pos, listenerPos, l.sourceDb, 1.0f,
                                        game::kSoundLowHz),
                 l.heard);
        }
    }

    const GravityFrame gf = gravityFrame ? *gravityFrame : regime_frame(GravityRegime::NegZ);
    const CameraBasis basis = camera_basis(listenerYaw, listenerPitch, gf);

    SDL_LockAudioStream(stream_);
    for (int i = 0; i < kMaxSpatialVoices; ++i) {
        SpatialVoice& v = mixer_.voice(i);
        if (live[i].serial != 0u && v.active && v.serial == live[i].serial)
            apply_eval(v, live[i].heard);
    }
    for (std::size_t k = 0; k < freshCount; ++k) {
        const game::Noise& n = fresh[k].n;
        const int slot = mixer_.play_spatial_sound(n.sound, vec3{n.x, n.y, n.z}, 1.0f,
                                                   fresh[k].level, n.levelDb,
                                                   fresh[k].delaySamples, n.id);
        if (slot >= 0) apply_eval(mixer_.voice(slot), fresh[k].heard);
    }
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
