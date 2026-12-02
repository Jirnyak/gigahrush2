#pragma once

#include "audio/audio_types.h"
#include "audio/audio_mixer.h"
#include "core/math.h"
#include "world/macro_grid.h"
#include "world/field.h"
#include "world/level_stack.h"
#include "game/samosbor.h"
#include "game/noise.h"

struct SDL_AudioStream;

namespace giga::game {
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
                const game::SamosborState& samosbor,
                const game::NoiseField& noiseField, float hudBrightness = 1.0f,
                LayerId activeLayer = 0);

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
    uint32_t lastProcessedNoiseId_ = 0;

    // Fixed staging buffer for hardware stream pushes
    float renderBuffer_[kAudioBlockFrames * kAudioChannels]{};

    void process_noise_events(const game::NoiseField& noiseField, LayerId activeLayer = 0);
};

} // namespace giga::audio
