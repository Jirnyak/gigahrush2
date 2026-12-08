#pragma once

#include <cstdint>

#include "audio/audio_types.h"
#include "audio/audio_mixer.h"
#include "core/math.h"
#include "sim/camera.h"
#include "world/level_stack.h"
#include "world/macro_grid.h"

struct SDL_AudioStream;

namespace giga {
template <class T> class Field;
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

    bool init();

    void update(float dt, const vec3& listenerPos, float listenerYaw, float listenerPitch,
                const MacroGrid& grid, const Field<float>* dangerField,
                const game::NoiseField& noiseField, float hudBrightness = 1.0f,
                LayerId activeLayer = 0,
                const game::SoundField* soundField = nullptr,
                const SubField<CellType>* subMat = nullptr,
                const GravityFrame* gravityFrame = nullptr);

    void shutdown();

    void stop_spatial();

    void feed(int bytes);

    AudioMixer& mixer() { return mixer_; }
    const AudioMixer& mixer() const { return mixer_; }
    bool is_device_open() const { return deviceOpen_; }

private:
    void load_sound_files();

    AudioMixer mixer_;
    SDL_AudioStream* stream_ = nullptr;
    bool deviceOpen_ = false;
    bool resumed_ = false;
    std::uint32_t lastProcessedNoiseId_ = 0;
    vec3 listenerPos_{0.0f, 0.0f, 0.0f};
    CameraBasis listenerBasis_{};

    float renderBuffer_[kAudioBlockFrames * kAudioChannels]{};
};

} // namespace giga::audio
