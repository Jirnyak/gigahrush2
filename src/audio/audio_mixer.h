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
                           std::uint32_t actorToken = 0u, bool followActor = false,
                           float dryTarget = 0.0f);

    static constexpr int kMaxSpeechVoices = 3;
    static constexpr std::size_t kMaxSpeechSamples = 480000u;

    struct SpeechVoice {
        vec3 pos{0.0f, 0.0f, 0.0f};
        vec3 apparentPos{0.0f, 0.0f, 0.0f};
        float gain = 1.0f;
        float level = 0.0f;
        float sourceDb = 60.0f;
        float pitch = 1.0f;
        float gainL = 0.0f;
        float gainR = 0.0f;
        float lpState = 0.0f;
        double cursor = 0.0;
        std::size_t sampleCount = 0u;
        std::size_t fadeOutRem = 0u;
        std::uint32_t actorId = 0u;
        std::uint32_t serial = 0u;
        std::uint8_t priority = 0u;
        bool active = false;
        bool audible = false;
        bool muffled = false;
        bool stopping = false;
    };

    void prepare_speech_pool();
    int play_speech_pcm(const std::int16_t* pcm, std::size_t sampleCount, const vec3& pos,
                        float gain, float level, float sourceDb, float pitch,
                        std::uint32_t actorId, std::uint8_t priority = 0u,
                        bool muffled = false);
    void set_speech_eval(int slot, std::uint32_t serial, const vec3& apparentPos, float level);
    void stop_speech_actor(std::uint32_t actorId);
    int active_speech_actors(std::uint32_t* outIds, int maxIds) const;
    SpeechVoice& speech_voice(int index) { return speechVoices_[index]; }
    const SpeechVoice& speech_voice(int index) const { return speechVoices_[index]; }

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
    std::size_t pcm_bank_samples() const { return pcmBank_.size(); }

private:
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

    struct TakePcm {
        std::uint32_t offset = 0u;
        std::uint32_t count = 0u;
    };

    std::vector<BasisFrame> bank_;
    std::vector<std::int16_t> pcmBank_;
    BasisClip take_[game::kSoundCount][game::kSoundTakeMax]{};
    TakePcm takePcm_[game::kSoundCount][game::kSoundTakeMax]{};
    std::uint8_t takeCount_[game::kSoundCount]{};
    std::uint8_t lastTake_[game::kSoundCount]{};
    TakeStats takeStats_{};

    static constexpr int kCandidates = kMaxSpatialVoices * kVoiceSlots;
    std::unique_ptr<Candidate[]> cand_;
    std::unique_ptr<bool[]> picked_;
    std::unique_ptr<std::uint16_t[]> order_;

    float hopL_[kBasisHop]{};
    float hopR_[kBasisHop]{};
    int hopPos_ = kBasisHop;

    SpeechVoice speechVoices_[kMaxSpeechVoices]{};
    std::unique_ptr<std::int16_t[]> speechPcm_[kMaxSpeechVoices]{};
    bool speechPoolReady_ = false;


    void init_bands();
    float band_gain_at(const float* band, float freqHz) const;
    void render_hop();
};

} // namespace giga::audio
