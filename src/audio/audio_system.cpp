#include "audio/audio_system.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_frame.h"
#include "game/noise.h"
#include "game/sound_field.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/subfield.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <string>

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

constexpr float kEarWindowDb = 40.0f - 8.0f;
constexpr float kDirectBubbleFullM = 6.0f;
constexpr float kDirectBubbleFadeM = 12.0f;

vec3 resolve_actor_pos(const Registry& reg, LayerId layer, std::uint32_t actor,
                       const GravityFrame& gf, bool isVoice, const vec3& fallback,
                       bool& resolved) {
    resolved = false;
    if (actor == 0u) return fallback;
    const Entity e = static_cast<Entity>(actor - 1u);
    if (!reg.valid(e)) return fallback;
    const auto* tr = reg.try_get<const Transform>(e);
    if (!tr || tr->layer != layer) return fallback;
    resolved = true;
    const auto* box = reg.try_get<const AABB>(e);
    if (!box) return tr->pos;
    if (isVoice) return game::body_eye(tr->pos, box->half, gf);
    const float h = gf.axis == 0 ? box->half.x : gf.axis == 1 ? box->half.y : box->half.z;
    const float lift = static_cast<float>(gf.upSign) * (h * 0.55f);
    vec3 out = tr->pos;
    if (gf.axis == 0) out.x += lift;
    else if (gf.axis == 1) out.y += lift;
    else out.z += lift;
    return out;
}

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
    const bool unobstructed =
        !h.ev.viaAir && h.ev.wall.runs == 0u && !(h.ev.wall.limpKgM2 > 0.0f);
    float directMix = 0.0f;
    if (unobstructed) {
        if (h.ev.directDistM <= kDirectBubbleFullM) {
            directMix = 1.0f;
        } else if (h.ev.directDistM < kDirectBubbleFadeM) {
            directMix = (kDirectBubbleFadeM - h.ev.directDistM) /
                        (kDirectBubbleFadeM - kDirectBubbleFullM);
        }
    }
    const float lowBand = std::max(h.band[3], 1e-4f);
    const float hiBand = h.band[12];
    const float ratio = std::clamp(hiBand / lowBand, 0.0f, 1.0f);
    v.acoustic.directMix = directMix;
    v.acoustic.directGain = h.peak;
    v.acoustic.voiceCutoffHz = unobstructed ? 20000.0f : (420.0f + ratio * ratio * 14500.0f);
    v.acoustic.valid = true;
}

bool can_reach_floor(float sourceDb, float directM) {
    return sourceDb - 20.0f * std::log10(std::max(directM, 1.0f)) > game::kHearingFloorDb;
}

}

AudioSystem::AudioSystem() {
}

AudioSystem::~AudioSystem() {
    shutdown();
}

bool AudioSystem::init(const char* soundDir, const char* voiceDir, const char* lang) {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "[audio] SDL_InitSubSystem(SDL_INIT_AUDIO) failed: %s (running headless/silent)\n",
                     SDL_GetError());
        deviceOpen_ = false;
        return true;
    }

    load_sound_files(soundDir);
    (void)voiceBank_.mount_auto(voiceDir, SDL_GetBasePath(), lang);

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

void AudioSystem::load_sound_files(const char* soundDir) {
    int named = 0;
    for (const game::SoundDef& snd : game::kSoundDefs) named += snd.takeCount;
    if (named == 0) return;
    const std::string dir = (soundDir != nullptr) ? std::string(soundDir) : std::string{};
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
                 "PCM %.1f МиБ, пиков без слота %llu, разложено за %.0f мс\n",
                 loaded, named, static_cast<double>(samples) / kAudioSampleRate,
                 mixer_.bank_frames(),
                 static_cast<double>(mixer_.bank_frames() * sizeof(BasisFrame)) / (1 << 20),
                 static_cast<double>(mixer_.pcm_bank_bytes()) / (1 << 20),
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
    voiceBank_.shutdown();
    voiceDecodeTmp_.clear();
    mixer_.reset();
}

bool AudioSystem::play_decoded_voice(const std::vector<std::int16_t>& pcm, const vec3& srcPos,
                                     float levelDb, std::uint32_t actor, float pitchScale,
                                     const MacroGrid& grid, const game::SoundField* soundField,
                                     const SubField<CellType>* subMat, float gain) {
    if (!stream_ || !deviceOpen_ || pcm.empty()) return false;
    static const game::SoundField kEmptySf{};
    const game::SoundField& sf = soundField ? *soundField : kEmptySf;
    Heard h{};
    hear(mixer_,
         game::sound_eval_point(&sf, grid, subMat, srcPos, listenerPos_, levelDb, 1.0f,
                                game::kSoundLowHz),
         h);
    if (!(h.peak > 0.0f)) return false;
    const std::uint32_t delaySamples =
        h.ev.flightS > 0.0f ? static_cast<std::uint32_t>(h.ev.flightS * kAudioSampleRate) : 0u;
    SDL_LockAudioStream(stream_);
    const int slot = mixer_.play_voice_pcm(pcm.data(), pcm.size(), srcPos, gain, h.peak,
                                           levelDb, delaySamples, actor, pitchScale);
    if (slot >= 0) apply_eval(mixer_.voice(slot), h);
    SDL_UnlockAudioStream(stream_);
    return slot >= 0;
}

bool AudioSystem::play_speech(const char* utf8Text, const vec3& srcPos, float levelDb,
                              std::uint32_t actor, float pitchScale, const MacroGrid& grid,
                              const game::SoundField* soundField,
                              const SubField<CellType>* subMat, float gain) {
    if (!stream_ || !deviceOpen_ || !voiceBank_.ready() || !utf8Text || !*utf8Text) return false;
    const float direct = wrap_dist(listenerPos_, srcPos, kWorldExtent);
    if (!can_reach_floor(levelDb, direct)) return false;
    if (!voiceBank_.decode_by_text(utf8Text, voiceDecodeTmp_)) return false;
    return play_decoded_voice(voiceDecodeTmp_, srcPos, levelDb, actor, pitchScale, grid,
                              soundField, subMat, gain);
}

bool AudioSystem::play_speech_key(std::uint64_t clipKey, const vec3& srcPos, float levelDb,
                                  std::uint32_t actor, float pitchScale, const MacroGrid& grid,
                                  const game::SoundField* soundField,
                                  const SubField<CellType>* subMat, float gain) {
    if (!stream_ || !deviceOpen_ || !voiceBank_.ready() || clipKey == 0u) return false;
    const float direct = wrap_dist(listenerPos_, srcPos, kWorldExtent);
    if (!can_reach_floor(levelDb, direct)) return false;
    if (!voiceBank_.decode_by_key(clipKey, voiceDecodeTmp_)) return false;
    return play_decoded_voice(voiceDecodeTmp_, srcPos, levelDb, actor, pitchScale, grid,
                              soundField, subMat, gain);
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
                         const GravityFrame* gravityFrame,
                         const Registry* reg,
                         std::uint32_t listenerActor) {
    if (!stream_ || !deviceOpen_) return;
    takeStatS_ += dt;
    if (takeStatS_ >= 10.0f) print_take_stats();

    static const game::SoundField kEmptySoundField{};
    const game::SoundField& sf = soundField ? *soundField : kEmptySoundField;
    const GravityFrame gf = gravityFrame ? *gravityFrame : regime_frame(GravityRegime::NegZ);

    struct Fresh {
        game::Noise n;
        vec3 pos;
        Heard heard;
        float level;
        std::uint32_t delaySamples;
        bool followActor;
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
            const bool follow = sound_follows_actor(static_cast<game::SoundRow>(n.sound)) &&
                                n.actor != 0u;
            vec3 srcPos{n.x, n.y, n.z};
            bool tracked = false;
            if (follow && reg != nullptr) {
                srcPos = resolve_actor_pos(*reg, activeLayer, n.actor, gf, false, srcPos, tracked);
            }
            const float direct = wrap_dist(listenerPos, srcPos, kWorldExtent);
            if (!can_reach_floor(n.levelDb, direct)) continue;
            Fresh& f = fresh[freshCount];
            f.n = n;
            f.pos = srcPos;
            f.followActor = follow;
            if (tracked) {
                hear(mixer_,
                     game::sound_eval_point(&sf, grid, subMat, srcPos, listenerPos, n.levelDb,
                                            1.0f, game::kSoundLowHz),
                     f.heard);
            } else {
                hear(mixer_,
                     game::sound_eval_noise(sf, grid, subMat, noiseField, ni, listenerPos, 1.0f),
                     f.heard);
            }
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
        std::uint32_t actor;
        vec3 pos;
        float sourceDb;
        bool followActor;
        bool isVoice;
        Heard heard;
    };
    Live live[kMaxSpatialVoices];
    SDL_LockAudioStream(stream_);
    for (int i = 0; i < kMaxSpatialVoices; ++i) {
        const SpatialVoice& v = mixer_.voice(i);
        live[i].serial = v.active ? v.serial : 0u;
        live[i].noiseId = v.noiseId;
        live[i].actor = v.actor;
        live[i].pos = v.pos;
        live[i].sourceDb = v.sourceDb;
        live[i].followActor = v.followActor;
        live[i].isVoice = v.isVoice;
    }
    SDL_UnlockAudioStream(stream_);

    (void)listenerActor;
    for (Live& l : live) {
        if (l.serial == 0u) continue;
        bool tracked = false;
        if (l.followActor && l.actor != 0u && reg != nullptr) {
            l.pos = resolve_actor_pos(*reg, activeLayer, l.actor, gf, l.isVoice, l.pos, tracked);
        }
        if (tracked || l.isVoice) {
            hear(mixer_,
                 game::sound_eval_point(&sf, grid, subMat, l.pos, listenerPos, l.sourceDb, 1.0f,
                                        game::kSoundLowHz),
                 l.heard);
            continue;
        }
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

    const CameraBasis basis = camera_basis(listenerYaw, listenerPitch, gf);

    SDL_LockAudioStream(stream_);
    for (int i = 0; i < kMaxSpatialVoices; ++i) {
        SpatialVoice& v = mixer_.voice(i);
        if (live[i].serial != 0u && v.active && v.serial == live[i].serial) {
            v.pos = live[i].pos;
            apply_eval(v, live[i].heard);
        }
    }
    for (std::size_t k = 0; k < freshCount; ++k) {
        const game::Noise& n = fresh[k].n;
        const int slot = mixer_.play_spatial_sound(n.sound, fresh[k].pos, 1.0f,
                                                   fresh[k].level, n.levelDb,
                                                   fresh[k].delaySamples, n.id,
                                                   n.actor, fresh[k].followActor);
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

}
