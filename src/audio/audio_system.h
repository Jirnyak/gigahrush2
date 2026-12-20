#pragma once

#include <cstdint>

#include "audio/audio_types.h"
#include "audio/audio_mixer.h"
#include "audio/vpk_voice.h"
#include "core/math.h"
#include "ecs/registry.h"
#include <vector>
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

    bool init(const char* soundDir = nullptr);
    bool mount_voicepacks(const char* explicitDir, const char* basePathUtf8,
                          const char* lang = "ru");

    bool play_speech(const char* utf8Text, const vec3& pos, std::uint32_t actorId = 0u,
                     float sourceDb = 60.0f, std::uint8_t priority = 0u,
                     bool muffled = false);
    bool play_speech_key(std::uint64_t clipKey, const vec3& pos, std::uint32_t actorId = 0u,
                         float sourceDb = 60.0f, std::uint8_t priority = 0u,
                         bool muffled = false);
    void stop_speech_actor(std::uint32_t actorId);
    int active_speech_actors(std::uint32_t* outIds, int maxIds);
    bool has_voicepacks() const noexcept {
        return voiceBank_.ready() && voiceBank_.can_decode();
    }

    void update(float dt, const vec3& listenerPos, float listenerYaw, float listenerPitch,
                const MacroGrid& grid, const game::NoiseField& noiseField,
                LayerId activeLayer = 0,
                const game::SoundField* soundField = nullptr,
                const SubField<CellType>* subMat = nullptr,
                const GravityFrame* gravityFrame = nullptr,
                const Registry* reg = nullptr);

    void shutdown();

    void stop_spatial();

    void feed(int bytes);

    AudioMixer& mixer() { return mixer_; }
    const AudioMixer& mixer() const { return mixer_; }
    bool is_device_open() const { return deviceOpen_; }

private:
    void load_sound_files(const char* soundDir);
    void print_take_stats();

    AudioMixer mixer_;
    VpkVoiceBank voiceBank_;
    std::vector<VpkReadyClip> readySpeech_;
    SDL_AudioStream* stream_ = nullptr;
    bool deviceOpen_ = false;
    bool resumed_ = false;
    std::uint32_t lastProcessedNoiseId_ = 0;
    float takeStatS_ = 0.0f;
    vec3 listenerPos_{0.0f, 0.0f, 0.0f};
    CameraBasis listenerBasis_{};

    float renderBuffer_[kAudioBlockFrames * kAudioChannels]{};
};

} // namespace giga::audio
