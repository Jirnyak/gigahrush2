#pragma once

#include <cstdint>
#include <vector>

#include "audio/audio_types.h"
#include "audio/audio_mixer.h"
#include "audio/vpk_voice.h"
#include "core/math.h"
#include "ecs/registry.h"
#include "sim/camera.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"

struct SDL_AudioStream;

namespace giga {
template <class T> class SubField;
struct GravityFrame;
}

namespace giga::game {
struct NoiseField;
struct SoundField;
}

namespace giga::audio {

class AudioSystem {
public:
    AudioSystem();
    ~AudioSystem();
    AudioSystem(const AudioSystem&) = delete;
    AudioSystem& operator=(const AudioSystem&) = delete;

    bool init(const char* soundDir = nullptr, const char* voiceDir = nullptr,
              const char* lang = "ru");

    void update(float dt, const vec3& listenerPos, float listenerYaw, float listenerPitch,
                const MacroGrid& grid, const game::NoiseField& noiseField,
                LayerId activeLayer = 0,
                const game::SoundField* soundField = nullptr,
                const SubField<CellType>* subMat = nullptr,
                const GravityFrame* gravityFrame = nullptr,
                const Registry* reg = nullptr,
                std::uint32_t listenerActor = 0u);

    bool play_speech(const char* utf8Text, const vec3& srcPos, float levelDb,
                     std::uint32_t actor, float pitchScale, const MacroGrid& grid,
                     const game::SoundField* soundField = nullptr,
                     const SubField<CellType>* subMat = nullptr,
                     float gain = 1.0f);

    bool play_speech_key(std::uint64_t clipKey, const vec3& srcPos, float levelDb,
                         std::uint32_t actor, float pitchScale, const MacroGrid& grid,
                         const game::SoundField* soundField = nullptr,
                         const SubField<CellType>* subMat = nullptr,
                         float gain = 1.0f);

    void shutdown();

    void stop_spatial();

    void feed(int bytes);

    AudioMixer& mixer() { return mixer_; }
    const AudioMixer& mixer() const { return mixer_; }
    const VpkVoiceBank& voice_bank() const { return voiceBank_; }
    bool is_device_open() const { return deviceOpen_; }

private:
    void load_sound_files(const char* soundDir);
    void print_take_stats();
    bool play_decoded_voice(const std::vector<std::int16_t>& pcm, const vec3& srcPos,
                            float levelDb, std::uint32_t actor, float pitchScale,
                            const MacroGrid& grid, const game::SoundField* soundField,
                            const SubField<CellType>* subMat, float gain);

    AudioMixer mixer_;
    VpkVoiceBank voiceBank_;
    std::vector<std::int16_t> voiceDecodeTmp_;
    SDL_AudioStream* stream_ = nullptr;
    bool deviceOpen_ = false;
    bool resumed_ = false;
    std::uint32_t lastProcessedNoiseId_ = 0;
    float takeStatS_ = 0.0f;
    vec3 listenerPos_{0.0f, 0.0f, 0.0f};
    CameraBasis listenerBasis_{};

    float renderBuffer_[kAudioBlockFrames * kAudioChannels]{};
};

}
