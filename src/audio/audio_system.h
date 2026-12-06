#pragma once

#include <cstdint>

#include "audio/audio_types.h"
#include "audio/audio_mixer.h"
#include "core/math.h"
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

    // Initialize SDL3 audio subsystem and hardware stream. Graceful fallback on headless.
    bool init();

    void update(float dt, const vec3& listenerPos, float listenerYaw, float listenerPitch,
                const MacroGrid& grid, const Field<float>* dangerField,
                const game::NoiseField& noiseField, float hudBrightness = 1.0f,
                LayerId activeLayer = 0,
                const game::SoundField* soundField = nullptr,
                const SubField<CellType>* subMat = nullptr,
                const GravityFrame* gravityFrame = nullptr);

    // Shutdown and release stream
    void shutdown();

    // Stop active world spatial voices and reset noise cursor (pause / floor change / load).
    void stop_spatial();

    AudioMixer& mixer() { return mixer_; }
    const AudioMixer& mixer() const { return mixer_; }
    bool is_device_open() const { return deviceOpen_; }

private:
    AudioMixer mixer_;
    SDL_AudioStream* stream_ = nullptr;
    bool deviceOpen_ = false;
    std::uint32_t lastProcessedNoiseId_ = 0;

    // Fixed staging buffer for hardware stream pushes
    float renderBuffer_[kAudioBlockFrames * kAudioChannels]{};

    void process_noise_events(const game::NoiseField& noiseField,
                              const vec3& listenerPos,
                              LayerId activeLayer = 0);
};

} // namespace giga::audio
