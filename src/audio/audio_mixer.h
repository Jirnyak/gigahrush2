#pragma once

#include "audio/audio_types.h"
#include "audio/basis_transcode.h"
#include "audio/dsp_math.h"
#include <memory>

namespace giga {
struct CameraBasis;
}

namespace giga::audio {

class AudioMixer {
public:
    AudioMixer();

    void reset();
    void clear_spatial_voices();

    int play_spatial_sound(std::uint8_t row, const vec3& pos, float gain, float level,
                           float sourceDb, std::uint32_t delaySamples, std::uint32_t noiseId,
                           std::uint32_t actor = 0u, bool followActor = false);

    int play_voice_pcm(const std::int16_t* pcm, std::size_t samples, const vec3& pos,
                       float gain, float level, float sourceDb, std::uint32_t delaySamples,
                       std::uint32_t actor, float pitch);

    AudioConfig& config() { return config_; }

    const AudioConfig& config() const { return config_; }
    void latch_config() { live_ = config_; }

    int active_voice_count() const;
    SpatialVoice& voice(int index) { return voices_[index]; }
    const SpatialVoice& voice(int index) const { return voices_[index]; }

    void mix_frames(float* outStereo, int numFrames,
                    const vec3& listenerPos, const CameraBasis& basis);

    float band_centre_hz(int band) const { return bandCentreHz_[band]; }

    BasisTranscodeStats load_take(std::uint8_t row, const float* pcm, std::size_t samples);
    std::uint8_t take_count(std::uint8_t row) const { return takeCount_[row]; }
    struct TakeStats {
        std::uint32_t picks = 0;
        std::uint32_t repeats = 0;
        float pitchLo = 1.0f;
        float pitchHi = 1.0f;
        float varDbLo = 0.0f;
        float varDbHi = 0.0f;
    };
    TakeStats take_stats_take();
    std::size_t bank_frames() const { return bank_.size(); }
    std::size_t pcm_bank_bytes() const { return pcmBank_.size() * sizeof(std::int16_t); }

private:
    struct PcmClip {
        std::uint32_t first = 0;
        std::uint32_t samples = 0;
    };

    struct Candidate {
        float freq;
        float aL;
        float aR;
        float a0L;
        float a0R;
    };

    AudioConfig config_;
    AudioConfig live_;
    std::uint32_t serial_ = 0;
    std::unique_ptr<SpatialVoice[]> voices_;


    std::uint32_t noiseRng_ = 0x543210feu;

    StateVariableFilter bandFilter_[kBasisBands][4]{};
    float bandNorm_[kBasisBands]{};
    float bandWhite_[kBasisBands]{};
    float bandCentreHz_[kBasisBands]{};
    float bandInvLogStep_ = 0.0f;
    float bandLastL_[kBasisBands]{};
    float bandLastR_[kBasisBands]{};
    float bandLastX_[kBasisBands]{};

    std::vector<BasisFrame> bank_;
    std::vector<std::int16_t> pcmBank_;
    BasisClip take_[game::kSoundCount][game::kSoundTakeMax]{};
    PcmClip pcmTake_[game::kSoundCount][game::kSoundTakeMax]{};
    std::uint8_t takeCount_[game::kSoundCount]{};
    std::uint8_t lastTake_[game::kSoundCount]{};
    TakeStats takeStats_{};

    std::unique_ptr<std::int16_t[]> voicePool_;
    std::uint32_t voicePoolLen_[kMaxVoiceBuffers]{};
    std::uint8_t nextVoiceBuf_ = 0;

    static constexpr int kCandidates = kMaxSpatialVoices * kVoiceSlots;
    std::unique_ptr<Candidate[]> cand_;
    std::unique_ptr<bool[]> picked_;
    std::unique_ptr<std::uint16_t[]> order_;

    float hopL_[kBasisHop]{};
    float hopR_[kBasisHop]{};
    int hopPos_ = kBasisHop;


    void init_bands();
    float band_gain_at(const float* band, float freqHz) const;
    void render_hop();
};

}
