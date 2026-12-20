#include "audio/audio_mixer.h"
#include "audio/spatial_audio.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace giga::audio {

namespace {

constexpr float kInvSampleRate = 1.0f / kAudioSampleRate;
static_assert(kMaxSpatialVoices * kVoiceSlots <= 0x10000, "order_ indexes candidates in u16");
// 2^14 samples = 30 decay constants of the lowest band stage (48 Hz, Q 1.71)
constexpr int kBandImpulseSamples = 1 << 14;
// two equal stages give -3 dB on the band edge when each has Q = sqrt(sqrt(2) - 1) / edge
constexpr float kBandStageQScale = 0.64359425f;
// uniform [-1, 1] has rms 1/sqrt(3)
constexpr float kUnitRmsWhite = 1.7320508f;

void add_sine(float* outL, float* outR, float freqHz, float& phase, float fromL,
              float fromR, float toL, float toR) {
    const float w = kTwoPi * freqHz * kInvSampleRate;
    float c = std::cos(phase);
    float s = std::sin(phase);
    const float cw = std::cos(w);
    const float sw = std::sin(w);
    float aL = fromL;
    float aR = fromR;
    const float dL = (toL - fromL) * (1.0f / kBasisHop);
    const float dR = (toR - fromR) * (1.0f / kBasisHop);
    for (int n = 0; n < kBasisHop; ++n) {
        outL[n] += aL * s;
        outR[n] += aR * s;
        aL += dL;
        aR += dR;
        const float c2 = c * cw - s * sw;
        s = s * cw + c * sw;
        c = c2;
    }
    phase = std::fmod(phase + w * kBasisHop, kTwoPi);
}

}

AudioMixer::AudioMixer()
    : voices_(std::make_unique<SpatialVoice[]>(kMaxSpatialVoices)),
      cand_(std::make_unique<Candidate[]>(kCandidates)),
      picked_(std::make_unique<bool[]>(kCandidates)),
      order_(std::make_unique<std::uint16_t[]>(kCandidates)) {
    init_bands();
    std::fill(std::begin(lastTake_), std::end(lastTake_), game::kSoundTakeMax);
    reset();
}

void AudioMixer::init_bands() {
    const float ratio = std::pow(kBasisBandHiHz / kBasisBandLoHz, 1.0f / kBasisBands);
    const float edge = std::sqrt(ratio) - 1.0f / std::sqrt(ratio);
    const float q = kBandStageQScale / edge;
    bandInvLogStep_ = 1.0f / std::log(ratio);
    for (int b = 0; b < kBasisBands; ++b) {
        const float lo = kBasisBandLoHz * std::pow(ratio, static_cast<float>(b));
        const float hi = lo * ratio;
        bandCentreHz_[b] = lo * std::sqrt(ratio);
        bandWhite_[b] = std::sqrt((hi - lo) / (0.5f * kAudioSampleRate));
        StateVariableFilter* f = bandFilter_[b];
        for (int k = 0; k < 4; ++k) {
            f[k].set_params(bandCentreHz_[b], q);
            f[k].reset();
        }
        double energy = 0.0;
        for (int n = 0; n < kBandImpulseSamples; ++n) {
            const double h = f[1].process_bp(f[0].process_bp(n == 0 ? 1.0f : 0.0f));
            energy += h * h;
        }
        f[0].reset();
        f[1].reset();
        bandNorm_[b] = static_cast<float>(1.0 / std::sqrt(energy));
    }
}

void AudioMixer::clear_spatial_voices() {
    for (int i = 0; i < kMaxSpatialVoices; ++i) voices_[i] = SpatialVoice{};
    for (int b = 0; b < kBasisBands; ++b) {
        for (StateVariableFilter& f : bandFilter_[b]) f.reset();
        bandLastL_[b] = 0.0f;
        bandLastR_[b] = 0.0f;
        bandLastX_[b] = 0.0f;
    }
    std::fill(std::begin(hopL_), std::end(hopL_), 0.0f);
    std::fill(std::begin(hopR_), std::end(hopR_), 0.0f);
    hopPos_ = kBasisHop;
    for (int i = 0; i < kMaxSpeechVoices; ++i) speechVoices_[i] = SpeechVoice{};
}

void AudioMixer::reset() {
    clear_spatial_voices();
}

int AudioMixer::active_voice_count() const {
    int count = 0;
    for (int i = 0; i < kMaxSpatialVoices; ++i) {
        if (voices_[i].active) ++count;
    }
    return count;
}

int AudioMixer::play_spatial_sound(std::uint8_t row, const vec3& pos, float gain,
                                   float level, float sourceDb, std::uint32_t delaySamples,
                                   std::uint32_t noiseId, std::uint32_t actorToken,
                                   bool followActor, float dryTarget) {
    if (row >= game::kSoundCount || !(gain > 1e-4f)) return -1;

    int bestSlot = -1;
    float quietest = level;
    for (int i = 0; i < kMaxSpatialVoices; ++i) {
        const SpatialVoice& o = voices_[i];
        if (!o.active) {
            bestSlot = i;
            break;
        }
        const float left = 1.0f - static_cast<float>(o.ageSamples) /
                                      static_cast<float>(std::max(o.totalSamples, 1u));
        const float priority = o.level * left;
        if (priority < quietest) {
            quietest = priority;
            bestSlot = i;
        }
    }
    if (bestSlot < 0) return -1;

    SpatialVoice& v = voices_[bestSlot];
    v = SpatialVoice{};
    v.pos = pos;
    v.gain = gain;
    v.level = level;
    v.sourceDb = sourceDb;
    v.delaySamples = delaySamples;
    v.noiseId = noiseId;
    v.actorToken = actorToken;
    v.followActor = followActor;
    v.row = row;
    v.active = true;
    v.serial = ++serial_;
    const game::SoundDef& snd = game::kSoundDefs[row];
    std::uint32_t pick = v.serial;
    v.pitch = 1.0f + snd.pitchVar * (2.0f * splitmix32_f01(pick) - 1.0f);
    const float varDb = snd.levelVarDb * (2.0f * splitmix32_f01(pick) - 1.0f);
    v.gain *= std::pow(10.0f, varDb / 20.0f);
    takeStats_.pitchLo = std::min(takeStats_.pitchLo, v.pitch);
    takeStats_.pitchHi = std::max(takeStats_.pitchHi, v.pitch);
    takeStats_.varDbLo = std::min(takeStats_.varDbLo, varDb);
    takeStats_.varDbHi = std::max(takeStats_.varDbHi, varDb);
    if (takeCount_[row] > 0) {
        const std::uint8_t n = takeCount_[row];
        const std::uint8_t last = lastTake_[row];
        const bool avoid = n > 1 && last < n;
        std::uint8_t t = static_cast<std::uint8_t>(splitmix32(pick) % (avoid ? n - 1u : n));
        if (avoid && t >= last) ++t;
        ++takeStats_.picks;
        if (t == last) ++takeStats_.repeats;
        lastTake_[row] = t;
        const BasisClip& c = take_[row][t];
        const TakePcm& tp = takePcm_[row][t];
        v.clip = c.first;
        v.pcmOffset = tp.offset;
        v.pcmCount = tp.count;
        v.pcmCursor = 0.0;
        const float clampedDry = (tp.count > 0u) ? std::clamp(dryTarget, 0.0f, 1.0f) : 0.0f;
        v.dryMix = clampedDry;
        v.dryTarget = clampedDry;
        const std::uint32_t basisLen = (c.frames - 1u) * static_cast<std::uint32_t>(kBasisHop);
        const std::uint32_t pcmLen =
            tp.count > 0u ? static_cast<std::uint32_t>(static_cast<double>(tp.count) /
                                                       std::max(static_cast<double>(v.pitch), 0.5))
                          : 0u;
        v.totalSamples = std::max(basisLen, pcmLen);
    } else {
        v.totalSamples = static_cast<std::uint32_t>(snd.lenMs) *
                         static_cast<std::uint32_t>(kAudioSampleRate / 1000.0f);
    }
    return bestSlot;
}

void AudioMixer::prepare_speech_pool() {
    if (speechPoolReady_) return;
    for (int i = 0; i < kMaxSpeechVoices; ++i) {
        speechPcm_[i] = std::make_unique<std::int16_t[]>(kMaxSpeechSamples);
    }
    speechPoolReady_ = true;
}

int AudioMixer::play_speech_pcm(const std::int16_t* pcm, std::size_t sampleCount,
                                const vec3& pos, float gain, float level, float sourceDb,
                                float pitch, std::uint32_t actorId, std::uint8_t priority,
                                bool muffled) {
    if (!speechPoolReady_ || !pcm || sampleCount == 0u || !(gain > 1e-4f)) return -1;

    int bestSlot = -1;
    if (actorId != 0u) {
        for (int i = 0; i < kMaxSpeechVoices; ++i) {
            if (speechVoices_[i].active && speechVoices_[i].actorId == actorId) {
                bestSlot = i;
                break;
            }
        }
    }
    if (bestSlot < 0) {
        for (int i = 0; i < kMaxSpeechVoices; ++i) {
            if (!speechVoices_[i].active) {
                bestSlot = i;
                break;
            }
        }
    }
    if (bestSlot < 0) {
        std::uint8_t lowestPrio = priority;
        float lowestScore = level + 1e6f;
        for (int i = 0; i < kMaxSpeechVoices; ++i) {
            const SpeechVoice& o = speechVoices_[i];
            if (o.priority > priority) continue;
            const float rem =
                1.0f - static_cast<float>(o.cursor) /
                           static_cast<float>(std::max<std::size_t>(o.sampleCount, 1u));
            const float score = o.level * std::max(rem, 0.05f);
            if (bestSlot < 0 || o.priority < lowestPrio ||
                (o.priority == lowestPrio && score < lowestScore)) {
                lowestPrio = o.priority;
                lowestScore = score;
                bestSlot = i;
            }
        }
    }
    if (bestSlot < 0) return -1;

    const std::size_t n = std::min(sampleCount, kMaxSpeechSamples);
    std::memcpy(speechPcm_[bestSlot].get(), pcm, n * sizeof(std::int16_t));

    SpeechVoice& sv = speechVoices_[bestSlot];
    sv = SpeechVoice{};
    sv.pos = pos;
    sv.apparentPos = pos;
    sv.gain = gain;
    sv.level = level;
    sv.sourceDb = sourceDb;
    sv.pitch = std::clamp(pitch, 0.75f, 1.35f);
    sv.cursor = 0.0;
    sv.sampleCount = n;
    sv.actorId = actorId;
    sv.serial = ++serial_;
    sv.priority = priority;
    sv.active = true;
    sv.audible = level > 0.0f;
    sv.muffled = muffled;
    sv.stopping = false;
    sv.fadeOutRem = 0u;
    sv.lpState = 0.0f;
    return bestSlot;
}

void AudioMixer::set_speech_eval(int slot, std::uint32_t serial, const vec3& apparentPos,
                                 float level) {
    if (slot < 0 || slot >= kMaxSpeechVoices) return;
    SpeechVoice& sv = speechVoices_[slot];
    if (!sv.active || sv.serial != serial) return;
    sv.apparentPos = apparentPos;
    sv.level = level;
    sv.audible = level > 0.0f;
}

void AudioMixer::stop_speech_actor(std::uint32_t actorId) {
    if (actorId == 0u) return;
    constexpr std::size_t kKillFadeSamples = 720u;
    for (int i = 0; i < kMaxSpeechVoices; ++i) {
        SpeechVoice& sv = speechVoices_[i];
        if (sv.active && sv.actorId == actorId && !sv.stopping) {
            sv.stopping = true;
            sv.fadeOutRem = kKillFadeSamples;
        }
    }
}

int AudioMixer::active_speech_actors(std::uint32_t* outIds, int maxIds) const {
    if (!outIds || maxIds <= 0) return 0;
    int n = 0;
    for (int i = 0; i < kMaxSpeechVoices && n < maxIds; ++i) {
        const SpeechVoice& sv = speechVoices_[i];
        if (sv.active && !sv.stopping && sv.actorId != 0u) outIds[n++] = sv.actorId;
    }
    return n;
}

AudioMixer::TakeStats AudioMixer::take_stats_take() {
    const TakeStats out = takeStats_;
    takeStats_ = {};
    return out;
}

BasisTranscodeStats AudioMixer::load_take(std::uint8_t row, const float* pcm,
                                          std::size_t samples) {
    if (row >= game::kSoundCount || takeCount_[row] >= game::kSoundTakeMax) return {};
    const std::size_t first = bank_.size();
    const BasisTranscodeStats st = basis_transcode(pcm, samples, bank_);
    if (st.frames < 2) {
        bank_.resize(first);
        return {};
    }
    const std::uint8_t slot = takeCount_[row]++;
    take_[row][slot] = BasisClip{static_cast<std::uint32_t>(first), st.frames};
    if (pcm && samples > 0u && pcmBank_.size() + samples <= 0x7FFFFFFFu) {
        const std::uint32_t pcmOff = static_cast<std::uint32_t>(pcmBank_.size());
        pcmBank_.resize(pcmOff + samples);
        for (std::size_t i = 0; i < samples; ++i) {
            const float x = std::clamp(pcm[i], -1.0f, 1.0f);
            pcmBank_[pcmOff + i] = static_cast<std::int16_t>(std::lrintf(x * 32767.0f));
        }
        takePcm_[row][slot] = TakePcm{pcmOff, static_cast<std::uint32_t>(samples)};
    } else {
        takePcm_[row][slot] = TakePcm{0u, 0u};
    }
    return st;
}

float AudioMixer::band_gain_at(const float* band, float freqHz) const {
    if (!(freqHz > bandCentreHz_[0])) return band[0];
    const float x = std::log(freqHz / bandCentreHz_[0]) * bandInvLogStep_;
    if (!(x < static_cast<float>(kBasisBands - 1))) return band[kBasisBands - 1];
    const int i = static_cast<int>(x);
    const float t = x - static_cast<float>(i);
    return band[i] + (band[i + 1] - band[i]) * t;
}

void AudioMixer::render_hop() {
    std::fill(std::begin(hopL_), std::end(hopL_), 0.0f);
    std::fill(std::begin(hopR_), std::end(hopR_), 0.0f);

    float powL[kBasisBands]{};
    float powR[kBasisBands]{};
    float startL[kBasisBands]{};
    float startR[kBasisBands]{};
    float crossEnd[kBasisBands]{};
    float crossStart[kBasisBands]{};
    int nc = 0;

    const auto add_noise = [&](const SpatialVoice& v, int b, float end, float start) {
        const float eL = end * v.gainL;
        const float eR = end * v.gainR;
        powL[b] += eL * eL;
        powR[b] += eR * eR;
        crossEnd[b] += eL * eR;
        const float sL = start * v.gainL;
        const float sR = start * v.gainR;
        startL[b] += sL * sL;
        startR[b] += sR * sR;
        crossStart[b] += sL * sR;
    };

    for (int i = 0; i < kMaxSpatialVoices; ++i) {
        SpatialVoice& v = voices_[i];
        if (!v.active || v.delaySamples > 0) continue;
        const bool first = v.ageSamples == 0;
        if (v.clip != kNoClip) {
            const float wet = 1.0f - v.dryMix;
            if (!(wet > 1e-4f)) continue;
            const std::uint32_t h = v.ageSamples / kBasisHop;
            const std::uint32_t clipFrames =
                static_cast<std::uint32_t>(bank_.size() > v.clip ? bank_.size() - v.clip : 0u);
            if (h + 1u >= clipFrames) continue;
            const BasisFrame& from = bank_[v.clip + h];
            const BasisFrame& to = bank_[v.clip + h + 1];
            for (int s = 0; s < kClipSlots; ++s) {
                const int ci = i * kVoiceSlots + s;
                Candidate& c = cand_[ci];
                c.freq = to.freq[s] * v.pitch;
                const float a1 = to.amp[s];
                const float a0 = first ? from.amp[s] : 0.0f;
                if (!(a1 > 0.0f || a0 > 0.0f)) {
                    c.aL = c.aR = c.a0L = c.a0R = 0.0f;
                    continue;
                }
                const float g = v.gain * wet * band_gain_at(v.band, c.freq);
                c.aL = a1 * g * v.gainL;
                c.aR = a1 * g * v.gainR;
                c.a0L = a0 * g * v.gainL;
                c.a0R = a0 * g * v.gainR;
                order_[nc++] = static_cast<std::uint16_t>(ci);
            }
            for (int b = 0; b < kBasisBands; ++b) {
                const float w = v.gain * wet * v.band[b];
                add_noise(v, b, to.band[b] * w, first ? from.band[b] * w : 0.0f);
            }
            continue;
        }
        const game::SoundDef& snd = game::kSoundDefs[v.row];
        const bool last = v.ageSamples + kBasisHop >= v.totalSamples;
        const float tEnd = static_cast<float>(v.ageSamples + kBasisHop) * kInvSampleRate;
        const float tMid = static_cast<float>(v.ageSamples + kBasisHop / 2) * kInvSampleRate;
        const float glide =
            std::pow(snd.glide, std::min(tMid / (static_cast<float>(snd.lenMs) * 0.001f), 1.0f));
        for (int p = 0; p < snd.partialCount; ++p) {
            const game::SoundPartial& sp = snd.partial[p];
            Candidate& c = cand_[i * kVoiceSlots + p];
            c.freq = snd.f0Hz * sp.mult * glide * v.pitch;
            const float amp = sp.weight * v.gain * band_gain_at(v.band, c.freq);
            const float end = last ? 0.0f : amp * std::exp(-tEnd * 1000.0f / sp.decayMs);
            c.aL = end * v.gainL;
            c.aR = end * v.gainR;
            c.a0L = first ? amp * v.gainL : 0.0f;
            c.a0R = first ? amp * v.gainR : 0.0f;
            order_[nc++] = static_cast<std::uint16_t>(i * kVoiceSlots + p);
        }
        if (snd.noiseRms > 0.0f) {
            const float nEnd =
                last ? 0.0f
                     : snd.noiseRms * v.gain * std::exp(-tEnd * 1000.0f / snd.noiseDecayMs);
            const float n0 = first ? snd.noiseRms * v.gain : 0.0f;
            for (int b = 0; b < kBasisBands; ++b) {
                const float w = bandWhite_[b] * v.band[b];
                add_noise(v, b, nEnd * w, n0 * w);
            }
        }
    }

    const auto loud = [this](std::uint16_t k) {
        const Candidate& c = cand_[k];
        return std::max(c.aL * c.aL + c.aR * c.aR, c.a0L * c.a0L + c.a0R * c.a0R);
    };
    const int keep = std::min(nc, kBasisSines);
    if (nc > keep)
        std::nth_element(order_.get(), order_.get() + keep, order_.get() + nc,
                         [&](std::uint16_t a, std::uint16_t b) { return loud(a) > loud(b); });
    std::fill_n(picked_.get(), kCandidates, false);
    for (int k = 0; k < keep; ++k) picked_[order_[k]] = true;

    for (int i = 0; i < kMaxSpatialVoices; ++i) {
        SpatialVoice& v = voices_[i];
        if (!v.active || v.delaySamples > 0) continue;
        const bool first = v.ageSamples == 0;
        const int slots =
            v.clip != kNoClip ? kClipSlots : game::kSoundDefs[v.row].partialCount;
        for (int p = 0; p < slots; ++p) {
            const int ci = i * kVoiceSlots + p;
            const Candidate& c = cand_[ci];
            const bool on = picked_[ci];
            const float fromL = on && first ? c.a0L : v.lastL[p];
            const float fromR = on && first ? c.a0R : v.lastR[p];
            const float toL = on ? c.aL : 0.0f;
            const float toR = on ? c.aR : 0.0f;
            if (fromL != 0.0f || fromR != 0.0f || toL != 0.0f || toR != 0.0f)
                add_sine(hopL_, hopR_, c.freq, v.phase[p], fromL, fromR, toL, toR);
            v.lastL[p] = toL;
            v.lastR[p] = toR;
        }
    }

    const auto mix_coeffs = [](float pl, float pr, float x, float& l, float& rs, float& ro) {
        l = std::sqrt(std::max(pl, 0.0f));
        rs = l > 0.0f ? x / l : 0.0f;
        ro = std::sqrt(std::max(pr - rs * rs, 0.0f));
    };
    float curL[kBasisBands];
    float curRS[kBasisBands];
    float curRO[kBasisBands];
    float stepL[kBasisBands];
    float stepRS[kBasisBands];
    float stepRO[kBasisBands];
    bool any = false;
    for (int b = 0; b < kBasisBands; ++b) {
        const float lastPL = bandLastL_[b] * bandLastL_[b];
        const float lastPR = bandLastR_[b] * bandLastR_[b];
        mix_coeffs(lastPL + startL[b], lastPR + startR[b], bandLastX_[b] + crossStart[b],
                   curL[b], curRS[b], curRO[b]);
        float toL = 0.0f;
        float toRS = 0.0f;
        float toRO = 0.0f;
        mix_coeffs(powL[b], powR[b], crossEnd[b], toL, toRS, toRO);
        stepL[b] = (toL - curL[b]) * (1.0f / kBasisHop);
        stepRS[b] = (toRS - curRS[b]) * (1.0f / kBasisHop);
        stepRO[b] = (toRO - curRO[b]) * (1.0f / kBasisHop);
        any = any || curL[b] > 0.0f || curRS[b] != 0.0f || curRO[b] > 0.0f || toL > 0.0f ||
              toRS != 0.0f || toRO > 0.0f;
        bandLastL_[b] = std::sqrt(powL[b]);
        bandLastR_[b] = std::sqrt(powR[b]);
        bandLastX_[b] = crossEnd[b];
    }
    if (any) {
        for (int n = 0; n < kBasisHop; ++n) {
            float l = 0.0f;
            float r = 0.0f;
            for (int b = 0; b < kBasisBands; ++b) {
                StateVariableFilter* f = bandFilter_[b];
                const float w1 = splitmix32_fsym(noiseRng_) * kUnitRmsWhite;
                const float w2 = splitmix32_fsym(noiseRng_) * kUnitRmsWhite;
                const float y1 = f[1].process_bp(f[0].process_bp(w1)) * bandNorm_[b];
                const float y2 = f[3].process_bp(f[2].process_bp(w2)) * bandNorm_[b];
                l += curL[b] * y1;
                r += curRS[b] * y1 + curRO[b] * y2;
                curL[b] += stepL[b];
                curRS[b] += stepRS[b];
                curRO[b] += stepRO[b];
            }
            hopL_[n] += l;
            hopR_[n] += r;
        }
    }

    for (int i = 0; i < kMaxSpatialVoices; ++i) {
        SpatialVoice& v = voices_[i];
        if (!v.active) continue;
        if (v.delaySamples > 0) {
            v.delaySamples = v.delaySamples > kBasisHop ? v.delaySamples - kBasisHop : 0u;
            continue;
        }
        v.ageSamples += kBasisHop;
        if (v.ageSamples >= v.totalSamples) v.active = false;
    }
}

void AudioMixer::mix_frames(float* outStereo, int numFrames,
                            const vec3& listenerPos, const CameraBasis& basis) {
    if (numFrames <= 0) return;
    if (!live_.enabled) {
        std::fill_n(outStereo, numFrames * 2, 0.0f);
        return;
    }

    for (int vIdx = 0; vIdx < kMaxSpatialVoices; ++vIdx) {
        SpatialVoice& v = voices_[vIdx];
        if (!v.active) continue;
        spatial_pan_gain(listenerPos, basis, v.acoustic.apparentPos,
                         v.acoustic.valid && v.acoustic.audible ? 1.0f : 0.0f, v.gainL,
                         v.gainR);
        std::copy(std::begin(v.acoustic.band), std::end(v.acoustic.band), v.band);
    }

    for (int sIdx = 0; sIdx < kMaxSpeechVoices; ++sIdx) {
        SpeechVoice& sv = speechVoices_[sIdx];
        if (!sv.active) continue;
        spatial_pan_gain(listenerPos, basis, sv.apparentPos,
                         sv.audible ? sv.level : 0.0f, sv.gainL, sv.gainR);
    }

    constexpr double kFadeSamples = 240.0;
    constexpr float kKillFadeInv = 1.0f / 720.0f;
    constexpr float kInvInt16 = 1.0f / 32768.0f;
    constexpr float kDryFadePerSample = 1.0f / (0.012f * kAudioSampleRate);
    constexpr float kMuffleAlpha = 0.22f;

    int done = 0;
    while (done < numFrames) {
        const int chunk = std::min(numFrames - done, kAudioBlockFrames);
        for (int n = 0; n < chunk; ++n) {
            if (hopPos_ == kBasisHop) {
                render_hop();
                hopPos_ = 0;
            }
            float sumL = hopL_[hopPos_] * live_.sfxGain;
            float sumR = hopR_[hopPos_] * live_.sfxGain;
            ++hopPos_;
            if (!pcmBank_.empty()) {
                for (int vIdx = 0; vIdx < kMaxSpatialVoices; ++vIdx) {
                    SpatialVoice& v = voices_[vIdx];
                    if (!v.active || v.delaySamples > 0u || v.pcmCount == 0u) continue;
                    if (v.dryMix < v.dryTarget)
                        v.dryMix = std::min(v.dryTarget, v.dryMix + kDryFadePerSample);
                    else if (v.dryMix > v.dryTarget)
                        v.dryMix = std::max(v.dryTarget, v.dryMix - kDryFadePerSample);
                    if (v.pcmCursor < static_cast<double>(v.pcmCount)) {
                        if (v.dryMix > 1e-4f && v.acoustic.valid && v.acoustic.audible) {
                            const std::size_t i0 = static_cast<std::size_t>(v.pcmCursor);
                            const std::size_t i1 =
                                std::min<std::size_t>(i0 + 1u, static_cast<std::size_t>(v.pcmCount) - 1u);
                            const float frac =
                                static_cast<float>(v.pcmCursor - static_cast<double>(i0));
                            const float s0 = static_cast<float>(pcmBank_[v.pcmOffset + i0]);
                            const float s1 = static_cast<float>(pcmBank_[v.pcmOffset + i1]);
                            const float dry =
                                (s0 + (s1 - s0) * frac) * kInvInt16 * v.dryMix * v.level * live_.sfxGain;
                            sumL += dry * v.gainL;
                            sumR += dry * v.gainR;
                        }
                        v.pcmCursor += static_cast<double>(v.pitch);
                    }
                }
            }
            if (speechPoolReady_) {
                for (int sIdx = 0; sIdx < kMaxSpeechVoices; ++sIdx) {
                    SpeechVoice& sv = speechVoices_[sIdx];
                    if (!sv.active) continue;
                    if (sv.cursor >= static_cast<double>(sv.sampleCount) || sv.sampleCount == 0u) {
                        sv.active = false;
                        continue;
                    }
                    const std::int16_t* buf = speechPcm_[sIdx].get();
                    const std::size_t i0 = static_cast<std::size_t>(sv.cursor);
                    const std::size_t i1 = std::min(i0 + 1u, sv.sampleCount - 1u);
                    const float frac = static_cast<float>(sv.cursor - static_cast<double>(i0));
                    const float s0 = static_cast<float>(buf[i0]);
                    const float s1 = static_cast<float>(buf[i1]);
                    float pcmSample = (s0 + (s1 - s0) * frac) * kInvInt16;
                    if (sv.muffled) {
                        sv.lpState += kMuffleAlpha * (pcmSample - sv.lpState);
                        pcmSample = sv.lpState;
                    }
                    const double rem = static_cast<double>(sv.sampleCount) - sv.cursor;
                    float env = 1.0f;
                    if (sv.cursor < kFadeSamples)
                        env = static_cast<float>(sv.cursor * (1.0 / kFadeSamples));
                    if (rem < kFadeSamples)
                        env = std::min(env,
                                       static_cast<float>(std::max(rem, 0.0) * (1.0 / kFadeSamples)));
                    if (sv.stopping) {
                        env *= static_cast<float>(sv.fadeOutRem) * kKillFadeInv;
                        if (sv.fadeOutRem <= 1u) {
                            sv.active = false;
                            continue;
                        }
                        --sv.fadeOutRem;
                    }
                    const float scaled = pcmSample * env * sv.gain * live_.sfxGain;
                    sumL += scaled * sv.gainL;
                    sumR += scaled * sv.gainR;
                    sv.cursor += static_cast<double>(sv.pitch);
                    if (sv.cursor >= static_cast<double>(sv.sampleCount)) sv.active = false;
                }
            }
            outStereo[(done + n) * 2 + 0] = master_limiter(sumL * live_.masterGain);
            outStereo[(done + n) * 2 + 1] = master_limiter(sumR * live_.masterGain);
        }
        done += chunk;
    }
}

} // namespace giga::audio
