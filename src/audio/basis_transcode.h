#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "audio/audio_types.h"

namespace giga::audio {

struct BasisFrame {
    float freq[kClipSlots];
    float amp[kClipSlots];
    float band[kBasisBands];
};

struct BasisClip {
    std::uint32_t first = 0;
    std::uint32_t frames = 0;
};

struct BasisTranscodeStats {
    std::uint32_t frames = 0;
    std::uint32_t droppedPeaks = 0;
};

BasisTranscodeStats basis_transcode(const float* pcm, std::size_t samples,
                                    std::vector<BasisFrame>& out);

} // namespace giga::audio
