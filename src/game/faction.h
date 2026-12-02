// Factions — who the population belongs to, and the colour that says so.
//
// This is the one place faction identity and its palette live. It matters more
// than a cosmetic table, because the palette carries a **gameplay read**: at a
// glance, in a dark corridor, the player must be able to tell a person from a
// monster. So the colour space is split down the middle:
//
//   people   green-teal / blue / violet / cyan / amber   (saturated mid-brights)
//   danger   the red axis                                (reserved, see below)
//
// **Red is not a faction.** In the reference `#e64e5c` belongs to *samosbor* —
// the world-restructuring event — which is a territory owner with no diplomacy
// rather than a society. Spending red on a faction is what made a civilian
// indistinguishable from a threat. Monsters own the red/dark axis
// (`mob_spawn.cpp`); nothing here may use it.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"

namespace giga::game {

// The five societies of the building, ported from the reference's faction
// registry, and the player's faction. Anything indexing factions needs
// kFactionCount slots, not the four an earlier `faction & 3` mask assumed.
//
// «СВОИ» — ФРАКЦИЯ ИГРОКА (владелец 2026-12-01, CANON S19, шутер Ш3): «в начале
// он один, но смысл в этом» — настоящая строка перечня, членство НОМЕРОМ в
// записи, как у всех; флаг `is_player` о вражде больше ничего не говорит.
// Население её не рождает (не общество — `kSocietyCount`); в неё входят герой
// новой игры (старт, [floor_stream.cpp]) и те, кого примут потом (спутники — без
// кода). Вселение фракцию не меняет: вселился — стал тем, в кого вселился
// (владелец 2026-12-01; маскировка культистом живёт).
enum class Faction : std::uint8_t {
    Citizens = 0,  // Граждане    — the ordinary population; the civil majority
    Liquidators,   // Ликвидаторы — maintenance/authority; keep the building running
    Cultists,      // Культисты   — live among the citizens, cold-neutral to them
    Scientists,    // Учёные      — the civil bloc's third member
    Wild,          // Дикие       — hostile to everyone, including each other
    Own,           // Свои        — фракция игрока (S19)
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

// Body tint for the render skin: one hue per faction, plus deterministic
// per-record jitter so a crowd does not look like flat clones. The sim never
// reads this — it is purely how the body pass draws the entity.
//
// Hues are the reference's authored faction colours, not invented: they are
// mutually distinguishable AND collectively distinct from both the building's
// greys/tans and from the monster palette.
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

// Russian display names, for the HUD. Parallel to the Faction enum.
//
// Kept here rather than in a table because five strings do not need a CSV, and
// because faction identity is now player-visible: whether monsters hunt you depends
// on which body you are wearing (kMobVsFaction below), so the player
// has to be able to READ their own faction or the mechanic is invisible.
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

// ---------------------------------------------------------------------------
// ЧИСЛА ОТНОШЕНИЙ — словарь, не состояние (срез 6 лестницы S33, 2026-12-01).
// Жили в [faction_relations.h] (ступень фракций), и монстр (ступень тел)
// включал её ради одного неизменного вектора. Матрица — состояние — осталась там.
// ---------------------------------------------------------------------------

// Строка отношений — строка перечня `Faction`: пять обществ и «Свои» (фракция
// игрока, владелец 2026-12-01, CANON S19). До Ш3 строка игрока жила за перечнем
// и членство в ней выдавал флаг `is_player` — второго члена было не принять.
inline constexpr std::size_t kRelFactionCount = kFactionCount;
static_assert(kRelFactionCount == 6, "five societies and the player's own faction");

// Hostile at **-50 or below**, and the boundary is inclusive.
//
// This is the single most breakable line in the file. Every Wild cell in the base
// matrix is exactly -50, so a strict `<` would leave the matrix with **zero**
// hostile pairs and the entire system would silently do nothing at all — no error,
// no warning, just a building where nobody ever fights. `test_faction_relations`
// counts the hostile pairs and asserts exactly 6 for precisely this reason.
inline constexpr std::int8_t kHostileRelation = -50;

// Monsters' fixed disposition toward each faction. Not a matrix row, because it
// never changes. **Cultists are +50** — the one faction monsters never attack,
// which is the reference's fiction rather than a balance knob. «Свои» (-100):
// монстр судит ТЕЛО (`body_row`, [prey.h]), и с Ш3 тело игрока — в этой строке.
inline constexpr std::int8_t kMobVsFaction[kRelFactionCount] = {
    /* Citizens    */ -80,
    /* Liquidators */ -80,
    /* Cultists    */ +50,
    /* Scientists  */ -80,
    /* Wild        */ -60,
    /* Own         */ -100,
};

} // namespace giga::game
