#pragma once

#include "game/speech_count.h"

#include <array>
#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/tick.h"
#include "ecs/registry.h"
#include "game/condition_table.h"
#include "game/faction.h"
#include "game/npc_pool.h"
#include "game/verb_table.h"
#include "world/level_stack.h"

namespace giga::game {

struct CondCtx;

// Порядок обязан совпадать с SITUATIONS в tools/gen_speech_table.py: старший индекс корзин
enum class SpeechSituation : std::uint8_t {
    Ambient = 0, // nothing in particular — the bulk of a living floor
    Hunger,      // food reserve low / IntentEat
    Thirst,      // water reserve low / IntentDrink
    Sleep,       // sleep reserve low / IntentSleep
    Relief,      // pee/poo pressure high / IntentToilet
    Wounded,     // hp below kSpeechWoundedHpFrac / IntentHeal
    Fear,        // IntentFlee / IntentSafety — running from the danger field
    Combat,      // IntentCombat / IntentFactionAssault
    Hide,        // SamosborPhase::Warning — the siren is going
    Fog,         // SamosborPhase::Active — it is happening now
    After,       // SamosborPhase::Aftermath
    Social,      // IntentSocial
    Work,        // IntentWork / IntentPatrol
    Count
};
inline constexpr std::size_t kSpeechSituationCount =
    static_cast<std::size_t>(SpeechSituation::Count);
static_assert(kSpeechSituationCount == 13,
              "the bucket table's major dimension is generated against this");

inline constexpr std::uint8_t kSpeechAnySlot = static_cast<std::uint8_t>(kSocietyCount);
inline constexpr std::size_t kSpeechFactionSlots = kSocietyCount + 1u;

inline constexpr float kSpeechWoundedHpFrac = 0.5f;

inline constexpr float kSpeechRange = 6.0f;

inline constexpr std::uint32_t kSpeechCooldownTicks =
    3u * static_cast<std::uint32_t>(kSimHz);   // 375 ticks = 3 s, exactly
static_assert(kSpeechCooldownTicks * static_cast<std::uint32_t>(kSimStepMs) == 3000u,
              "the speech cooldown must be a whole number of game-milliseconds");

struct SpeechBucket {
    std::uint16_t first;  // index into kSpeechText
    std::uint16_t count;  // 0 is legal for a faction slot, never for the wildcard
};
static_assert(sizeof(SpeechBucket) == 4, "bucket row must stay 4 bytes");

struct SpeechMeta {
    CondId when = kNoCond;
    std::uint8_t onVerb = kVerbNone;
    std::uint8_t afterVerb = kVerbNone;
    std::uint8_t prio = 0;
    std::uint8_t flags = 0;
    std::uint16_t pad_ = 0;
};
static_assert(sizeof(SpeechMeta) == 8, "speech meta row must stay 8 bytes");

extern const std::array<const char*, kSpeechLineCount> kSpeechText;
extern const std::array<SpeechMeta, kSpeechLineCount> kSpeechMeta;
extern const std::array<SpeechBucket, kSpeechSituationCount * kSpeechFactionSlots>
    kSpeechBuckets;
extern const std::array<std::uint16_t, kSpeechSituationCount * kSpeechFactionSlots>
    kSpeechCondCount;

// Row-major: [situation][factionSlot]. Bounds-tolerant, mirroring `item_def`.
const SpeechBucket& speech_bucket(SpeechSituation s, std::uint8_t factionSlot);

std::uint16_t speech_line_count(SpeechSituation s, std::uint16_t faction);

// Human-readable situation name, for the HUD and for test failure messages. ASCII.
const char* speech_situation_name(SpeechSituation s);

// Sentinel for "no line" — returned only if the bank were empty for a situation,
// which the generator's gate makes unreachable.
inline constexpr std::uint16_t kSpeechNoLine = 0xFFFFu;

// Pure, allocation-free, deterministic in all four arguments. Index into `kSpeechText`.
std::uint16_t speech_line_index(NpcId speaker, SpeechSituation s,
                                std::uint16_t faction, std::uint32_t seed);

const char* speech_text(std::uint16_t index);

struct SpeechContext {
    // Глагол вместо IntentId; kVerbNone — «назначенного нет».
    std::uint8_t verb = kVerbNone;
    // `SamosborPhase`. 0 == Idle, which is what a caller with no clock should pass.
    std::uint8_t samosborPhase = 0;
    std::int16_t hp = 1;
    std::int16_t maxHp = 1;
    Needs needs{};
    std::uint16_t psi = 100;
    std::uint16_t maxPsi = 100;
    std::int16_t floorZ = 0;
    std::uint8_t envFlags = 0;
};

enum SpeechEnvBit : std::uint8_t {
    SpeechEnvGas      = 1u << 0,
    SpeechEnvDark     = 1u << 1,
    SpeechEnvBarter   = 1u << 2,
    SpeechEnvPostRaid = 1u << 3,
    SpeechEnvArmed    = 1u << 4,
};

inline constexpr std::size_t kSpeechComposeCap = 240;

struct SpeechComposeInfo {
    SpeechSituation situation = SpeechSituation::Ambient;
    std::uint8_t rhythm = 0;
    std::uint8_t madness = 0;
    std::uint8_t clauses = 0;
    bool echoed = false;
};

SpeechContext speech_context(const Registry& reg, const NpcPool& pool, NpcId speaker,
                             std::uint8_t samosborPhase);

SpeechSituation speech_situation(const SpeechContext& c);

inline constexpr std::size_t kSpeechMemorySlots = 64;
static_assert((kSpeechMemorySlots & (kSpeechMemorySlots - 1)) == 0,
              "slot count must be a power of two — the index is a mask, not a modulo");

struct SpeechMemory {
    std::uint32_t owner[kSpeechMemorySlots] = {};  // NpcId + 1; 0 == empty
    std::uint16_t last[kSpeechMemorySlots] = {};   // last index this owner spoke
    std::uint16_t recent[kSpeechMemorySlots][3] = {};
};

const char* speech_say(SpeechMemory& mem, NpcId speaker, SpeechSituation s,
                       std::uint16_t faction, std::uint32_t seed,
                       std::uint16_t* outIndex = nullptr);

NpcId nearest_speaker(const Registry& reg, LayerId layer, const vec3& earPos,
                      Entity self = entt::null);

const char* speech_say(SpeechMemory& mem, const NpcPool& pool, NpcId speaker,
                       const SpeechContext& ctx, std::uint32_t seed,
                       SpeechSituation* outSituation = nullptr,
                       const CondCtx* cond = nullptr,
                       std::uint8_t triggerVerb = kVerbNone,
                       std::uint16_t* outIndex = nullptr);

std::size_t speech_compose(SpeechMemory& mem, NpcId speaker,
                           const SpeechContext& ctx, std::uint16_t faction,
                           std::uint32_t seed, char* out, std::size_t cap,
                           SpeechComposeInfo* outInfo = nullptr);

} // namespace giga::game
