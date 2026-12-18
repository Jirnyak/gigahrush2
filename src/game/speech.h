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

inline constexpr std::uint8_t kSpeechFlagLoud         = 1u << 0;
inline constexpr std::uint8_t kSpeechFlagWhisper      = 1u << 1;
inline constexpr std::uint8_t kSpeechFlagExpectReply  = 1u << 2;
inline constexpr std::uint8_t kSpeechFlagOncePerFloor = 1u << 3;

inline constexpr float kSpeechWhisperDb = 44.0f;
inline constexpr float kSpeechTalkDb    = 60.0f;
inline constexpr float kSpeechLoudDb    = 86.0f;

inline constexpr std::uint8_t kSpeechVoiceCastCount = 28u;
inline constexpr std::size_t kSpeechBanterCap = 8u;
inline constexpr std::uint8_t kSpeechBanterMaxHops = 2u;
inline constexpr std::size_t kSpeechOnceFloorCap = 32u;
inline constexpr std::uint32_t kSpeechBanterMinDelayTicks = 100u;
inline constexpr std::uint32_t kSpeechBanterMaxDelayTicks = 220u;
inline constexpr std::uint32_t kSpeechBanterPairCooldownTicks = 1500u;

struct SpeechMeta {
    CondId when = kNoCond;
    std::uint8_t onVerb = kVerbNone;
    std::uint8_t afterVerb = kVerbNone;
    std::uint8_t prio = 0;
    std::uint8_t flags = 0;
    std::uint16_t pad_ = 0;
};
static_assert(sizeof(SpeechMeta) == 8, "speech meta row must stay 8 bytes");

inline constexpr std::uint16_t kSpeechNoLine = 0xFFFFu;

extern const std::array<const char*, kSpeechLineCount> kSpeechText;
extern const std::array<SpeechMeta, kSpeechLineCount> kSpeechMeta;
extern const std::array<SpeechBucket, kSpeechSituationCount * kSpeechFactionSlots>
    kSpeechBuckets;
extern const std::array<std::uint16_t, kSpeechSituationCount * kSpeechFactionSlots>
    kSpeechCondCount;

struct SpeechBanterSlot {
    NpcId targetNpc = kInvalidNpc;
    NpcId partnerNpc = kInvalidNpc;
    std::uint64_t fireAtTick = 0;
    std::uint8_t triggerVerb = kVerbNone;
    std::uint8_t hop = 0;
    std::uint8_t active = 0;
    std::uint8_t pad_ = 0;
};
static_assert(sizeof(SpeechBanterSlot) == 24, "banter slot stays 24-byte POD");

struct SpeechBanterQueue {
    std::array<SpeechBanterSlot, kSpeechBanterCap> slots{};
    std::uint32_t pairHash[kSpeechBanterCap] = {};
    std::uint64_t pairUntilTick[kSpeechBanterCap] = {};
    std::uint8_t pairCursor = 0;
    std::uint8_t pad_[7] = {};
};

struct SpeechVoiceIdentity {
    std::uint8_t voiceIdx = 0;
    std::int8_t pitchOffsetCents = 0;
};

struct SpeechOutcome {
    std::uint16_t lineIdx = kSpeechNoLine;
    std::uint8_t afterVerb = kVerbNone;
    std::uint8_t flags = 0;
    float levelDb = kSpeechTalkDb;
    SpeechVoiceIdentity voice{};
};

inline constexpr float speech_level_db(std::uint8_t flags) noexcept {
    if ((flags & kSpeechFlagLoud) != 0u) return kSpeechLoudDb;
    if ((flags & kSpeechFlagWhisper) != 0u) return kSpeechWhisperDb;
    return kSpeechTalkDb;
}

inline SpeechVoiceIdentity speech_voice_identity(const NpcPool& pool, NpcId id) noexcept {
    SpeechVoiceIdentity out{};
    if (!pool.valid(id)) return out;
    const std::uint16_t fac = pool.faction(id);
    const std::uint8_t sex = pool.sex(id);
    const std::uint8_t age = pool.age(id);
    const std::uint32_t look = pool.look(id);
    std::uint32_t h = (look ^ (id * 2654435761u)) * 0x45d9f3bu;
    h ^= h >> 16;
    const bool female = (sex == SexFemale);
    const bool elder = (age >= 55u);
    const bool young = (age > 0u && age <= 26u);
    if (fac == static_cast<std::uint16_t>(Faction::Citizens)) {
        if (female) {
            out.voiceIdx = elder ? 3u : (young ? 5u : ((h & 1u) != 0u ? 1u : 5u));
        } else {
            out.voiceIdx = elder ? 2u : (young ? 4u : ((h & 1u) != 0u ? 0u : 6u));
        }
    } else if (fac == static_cast<std::uint16_t>(Faction::Liquidators)) {
        out.voiceIdx = female ? ((h & 1u) != 0u ? 9u : 11u)
                              : (young ? 10u : ((h & 1u) != 0u ? 7u : 8u));
    } else if (fac == static_cast<std::uint16_t>(Faction::Scientists)) {
        out.voiceIdx = female ? (young ? 15u : 13u)
                              : (elder ? 14u : ((h & 1u) != 0u ? 12u : 16u));
    } else if (fac == static_cast<std::uint16_t>(Faction::Cultists)) {
        out.voiceIdx = female ? (elder ? 20u : 18u)
                              : (elder ? 19u : (young ? 21u : 17u));
    } else if (fac == static_cast<std::uint16_t>(Faction::Wild)) {
        out.voiceIdx = female ? (elder ? 25u : 23u)
                              : (young ? 24u : 22u);
    } else {
        out.voiceIdx = female ? (elder ? 3u : 1u) : (young ? 4u : 0u);
    }
    const std::int32_t cents = static_cast<std::int32_t>((h >> 8) % 91u) - 45;
    out.pitchOffsetCents = static_cast<std::int8_t>(cents);
    return out;
}

inline SpeechOutcome speech_outcome_of(const NpcPool& pool, NpcId speaker,
                                       std::uint16_t lineIdx) noexcept {
    SpeechOutcome out{};
    out.lineIdx = lineIdx;
    out.voice = speech_voice_identity(pool, speaker);
    if (lineIdx < kSpeechLineCount) {
        const SpeechMeta& m = kSpeechMeta[lineIdx];
        out.afterVerb = m.afterVerb;
        out.flags = m.flags;
        out.levelDb = speech_level_db(m.flags);
    }
    return out;
}

inline bool speech_banter_enqueue(SpeechBanterQueue& q, NpcId targetNpc,
                                  NpcId partnerNpc, std::uint8_t triggerVerb,
                                  std::uint64_t nowTick, std::uint8_t hop,
                                  std::uint32_t seed) noexcept {
    if (targetNpc == kInvalidNpc || partnerNpc == kInvalidNpc ||
        targetNpc == partnerNpc || triggerVerb == kVerbNone ||
        hop >= kSpeechBanterMaxHops)
        return false;
    const std::uint32_t lo = targetNpc < partnerNpc ? targetNpc : partnerNpc;
    const std::uint32_t hi = targetNpc < partnerNpc ? partnerNpc : targetNpc;
    const std::uint32_t ph = ((lo * 2654435761u) ^ (hi * 2246822519u)) | 1u;
    for (std::size_t i = 0; i < kSpeechBanterCap; ++i) {
        if (q.pairHash[i] == ph && nowTick < q.pairUntilTick[i]) return false;
        if (q.slots[i].active != 0u && q.slots[i].targetNpc == targetNpc)
            return false;
    }
    for (std::size_t i = 0; i < kSpeechBanterCap; ++i) {
        if (q.slots[i].active == 0u) {
            const std::uint32_t span =
                kSpeechBanterMaxDelayTicks - kSpeechBanterMinDelayTicks + 1u;
            const std::uint32_t delay =
                kSpeechBanterMinDelayTicks + ((seed ^ ph) % span);
            q.slots[i] = {targetNpc, partnerNpc, nowTick + delay, triggerVerb,
                          static_cast<std::uint8_t>(hop + 1u), 1u, 0u};
            const std::size_t pc = q.pairCursor % kSpeechBanterCap;
            q.pairHash[pc] = ph;
            q.pairUntilTick[pc] = nowTick + kSpeechBanterPairCooldownTicks;
            q.pairCursor = static_cast<std::uint8_t>((pc + 1u) % kSpeechBanterCap);
            return true;
        }
    }
    return false;
}

inline bool speech_banter_pop_ready(SpeechBanterQueue& q, std::uint64_t nowTick,
                                    SpeechBanterSlot& out) noexcept {
    for (std::size_t i = 0; i < kSpeechBanterCap; ++i) {
        if (q.slots[i].active != 0u && nowTick >= q.slots[i].fireAtTick) {
            out = q.slots[i];
            q.slots[i].active = 0u;
            return true;
        }
    }
    return false;
}

// Row-major: [situation][factionSlot]. Bounds-tolerant, mirroring `item_def`.
const SpeechBucket& speech_bucket(SpeechSituation s, std::uint8_t factionSlot);

std::uint16_t speech_line_count(SpeechSituation s, std::uint16_t faction);

// Human-readable situation name, for the HUD and for test failure messages. ASCII.
const char* speech_situation_name(SpeechSituation s);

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
    std::uint16_t onceFloor[kSpeechOnceFloorCap] = {};
    std::int16_t onceFloorZ = kNoFloorLabel;
    std::uint8_t onceFloorCursor = 0;
    std::uint8_t onceFloorCount = 0;
    SpeechBanterQueue banter{};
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
