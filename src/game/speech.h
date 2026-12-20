#pragma once

#include "game/speech_count.h"

#include <array>
#include <cstddef>
#include <cstdint>

#include "game/faction.h"
#include "game/object_ref.h"
#include "game/verb_table.h"

namespace giga::game {

inline constexpr std::uint8_t kSpeechAnySlot = static_cast<std::uint8_t>(kSocietyCount);
inline constexpr std::size_t kSpeechFactionSlots = kSocietyCount + 1u;
inline constexpr std::size_t kSpeechVerbRows = kVerbCount + 1u;

// строка таблицы — до 140 байт (MAX_LINE_BYTES gen_speech_table.py); остаток — запас будущему ядру текста
inline constexpr std::size_t kSpeechTextCap = 256;

struct SpeechBucket {
    std::uint16_t first;
    std::uint16_t count;
};
static_assert(sizeof(SpeechBucket) == 4, "bucket row must stay 4 bytes");

extern const std::array<const char*, kSpeechLineCount> kSpeechText;

const SpeechBucket& speech_bucket(VerbId verb, std::uint8_t factionSlot);

std::size_t speech_text(const Deed& phrase, std::uint16_t voice, std::uint32_t seed, char* out,
                        std::size_t cap);

} // namespace giga::game
