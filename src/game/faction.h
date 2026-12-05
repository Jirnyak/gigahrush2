#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"

namespace giga::game {

enum class Faction : std::uint8_t {
    Citizens = 0,  // Граждане    — the ordinary population; the civil majority
    Liquidators,   // Ликвидаторы — maintenance/authority; keep the building running
    Cultists,      // Культисты   — live among the citizens, cold-neutral to them
    Scientists,    // Учёные      — the civil bloc's third member
    Wild,          // Дикие       — hostile to everyone, including each other
    Own,
    Count
};
inline constexpr std::size_t kFactionCount = static_cast<std::size_t>(Faction::Count);
static_assert(kFactionCount == 6, "five societies and the player's own faction");
// Общества, которые рождает население (доли модулей этажа, хозяева комнат,
// реплики): все строки перечня до «Своих».
inline constexpr std::size_t kSocietyCount = static_cast<std::size_t>(Faction::Own);
inline constexpr std::uint8_t kFactionOwn = static_cast<std::uint8_t>(Faction::Own);

// Reserved for danger, never for a society: samosbor's own colour. Kept here so
// it is visible next to the faction hues and cannot be reused by accident.
inline constexpr vec3 kSamosborRed{0.902f, 0.306f, 0.361f};  // #e64e5c

inline vec3 faction_color(std::uint16_t faction, std::uint32_t jitterKey) {
    static const vec3 kFactionHue[kFactionCount] = {
        {0.290f, 0.745f, 0.569f},  // Citizens    #4abe91 green-teal
        {0.357f, 0.620f, 0.933f},  // Liquidators #5b9eee blue
        {0.737f, 0.349f, 1.000f},  // Cultists    #bc59ff violet
        {0.404f, 0.847f, 0.910f},  // Scientists  #67d8e8 cyan
        {0.878f, 0.655f, 0.271f},  // Wild        #e0a745 amber
        {0.349f, 0.949f, 0.400f},  // Own         #59f266 фосфор интерфейса — «свои»
    };
    // Modulo, not a power-of-two mask: five is not a power of two, and `& 3`
    // silently folded Wild onto Citizens.
    vec3 c = kFactionHue[faction % kFactionCount];
    std::uint32_t h = jitterKey * 0x9e3779b9u;
    h ^= h >> 15;
    float j = (static_cast<float>(h & 0xFFu) / 255.0f - 0.5f) * 0.18f;  // +/-0.09
    return vec3{clamp01(c.x + j), clamp01(c.y + j), clamp01(c.z + j)};
}

inline const char* faction_token(Faction f) {
    switch (f) {
        case Faction::Citizens:    return "citizens";
        case Faction::Liquidators: return "liquidators";
        case Faction::Cultists:    return "cultists";
        case Faction::Scientists:  return "scientists";
        case Faction::Wild:        return "wild";
        case Faction::Own:         return "own";
        case Faction::Count:       break;
    }
    return "?";
}

inline const char* faction_name(Faction f) {
    switch (f) {
        case Faction::Citizens:    return "\xd0\x96\xd0\xb8\xd0\xbb\xd1\x8c\xd1\x86\xd1\x8b";
        case Faction::Liquidators: return "\xd0\x9b\xd0\xb8\xd0\xba\xd0\xb2\xd0\xb8\xd0\xb4\xd0\xb0\xd1\x82\xd0\xbe\xd1\x80\xd1\x8b";
        case Faction::Cultists:    return "\xd0\x9a\xd1\x83\xd0\xbb\xd1\x8c\xd1\x82\xd0\xb8\xd1\x81\xd1\x82\xd1\x8b";
        case Faction::Scientists:  return "\xd0\x9d\xd0\xb0\xd1\x83\xd1\x87\xd0\xbd\xd1\x8b\xd0\xb5";
        case Faction::Wild:        return "\xd0\x94\xd0\xb8\xd0\xba\xd0\xb8\xd0\xb5";
        case Faction::Own:         return "\xd0\xa1\xd0\xb2\xd0\xbe\xd0\xb8";
        default:                   return "?";
    }
}

inline constexpr std::size_t kRelFactionCount = kFactionCount;
static_assert(kRelFactionCount == 6, "five societies and the player's own faction");

// граница включительна: строка диких — ровно −50, строгое < оставило бы ноль враждебных пар
inline constexpr std::int8_t kHostileRelation = -50;

inline constexpr std::int8_t kMobVsFaction[kRelFactionCount] = {
    /* Citizens    */ -80,
    /* Liquidators */ -80,
    /* Cultists    */ +50,
    /* Scientists  */ -80,
    /* Wild        */ -60,
    /* Own         */ -100,
};

} // namespace giga::game
