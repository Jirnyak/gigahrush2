#include "game/speech.h"

#include <cstring>

#include "core/rng.h"
#include "core/text.h"

namespace giga::game {

std::size_t speech_text(const Deed& phrase, std::uint16_t voice, std::uint32_t seed, char* out,
                        std::size_t cap) {
    if (out == nullptr || cap == 0) return 0;
    out[0] = '\0';
    const SpeechBucket& any = speech_bucket(phrase.verb, kSpeechAnySlot);
    const SpeechBucket own = voice < kSocietyCount
                                 ? speech_bucket(phrase.verb, static_cast<std::uint8_t>(voice))
                                 : SpeechBucket{0, 0};
    const std::uint32_t total = static_cast<std::uint32_t>(own.count) + any.count;
    if (total == 0) return 0;
    const std::uint32_t k =
        rand_below(hash3(seed, phrase.verb, phrase.object.id ^ phrase.amount), total);
    const std::uint32_t idx = k < own.count ? own.first + k : any.first + (k - own.count);
    if (idx >= kSpeechLineCount) return 0;
    const char* line = kSpeechText[idx];
    const std::size_t n = utf8_fit(line, cap - 1u);
    std::memcpy(out, line, n);
    out[n] = '\0';
    return n;
}

} // namespace giga::game
