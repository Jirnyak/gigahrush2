#pragma once

#include <cstdint>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/mob_spawn.h"
#include "game/faction.h"
#include "game/guide.h"
#include "game/brain_table.h"
#include "game/npc_pool.h"
#include "game/zone_nav.h"
#include "world/level_stack.h"
#include "world/types.h"

// Pointer/reference parameters need only a declaration, so the header stays
// light; ai.cpp includes world/field.h + world/macro_grid.h for the definitions.
namespace giga {
template <class T> class Field;
class MacroGrid;
class World;
} // namespace giga

namespace giga::game {

// Решения ключуются VerbId (data/verbs.csv) — дорожка одна.

// Решающий словарь score_verbs: деяния и плановые дела мозгу не подчиняются — их ведут взаимодействия и квесты.
inline constexpr VerbId kDecisionVerbs[] = {
    kVerbSafety, kVerbCombat, kVerbFlee, kVerbToilet, kVerbDrink, kVerbEat,
    kVerbSleep,  kVerbWork,   kVerbHeal,  kVerbSocial, kVerbPatrol, kVerbWander,
};
inline constexpr std::size_t kDecisionVerbCount = sizeof(kDecisionVerbs);

struct AiBrain {
    std::uint8_t currentVerb = kVerbNone;
    // байт 1 — дыра выравнивания за u8: следующее узкое поле класть сюда, хвост раздует 16 Б
    std::uint16_t decisions = 0; // re-plan count
    std::uint16_t switches = 0;  // times currentVerb actually CHANGED
    // тип как у NpcPool::hp; ноль не сентинел: первый визит читает hp > 0 как лечение и лишь запоминает
    std::int16_t lastHp = 0;
    float stateTimer = 0.0f;     // seconds committed to currentVerb
    float nextDecisionAt = 0.0f; // absolute sim time of the next re-plan
};
static_assert(sizeof(AiBrain) == 16, "the whole brain is 16 bytes per body");

enum class Decider : std::uint8_t {
    Human,    // пульт ввода (Controller): решает человек; автомату делать нечего
    Resident,
    Monster,  // моб: собственное поведение (wander/investigate)
    None,     // труп ИЛИ ВЕЩЬ: решателя НЕТ — занятию тут нечего
};

inline Decider decider_of(const Registry& reg, Entity e) {
    if (reg.all_of<Corpse>(e)) return Decider::None;
    if (reg.all_of<Controller>(e)) return Decider::Human;
    if (reg.all_of<MobRef>(e)) return Decider::Monster;
    if (reg.all_of<NpcRef>(e)) return Decider::Resident;
    return Decider::None;
}

inline constexpr std::uint32_t kFnvPrime = 16777619u;    // FNV-1a 32
inline constexpr std::uint32_t kHashGolden = 0x9e3779b9u; // channel decorrelator

inline void fnv_fold(std::uint32_t& h, const char* s) {
    for (; *s != '\0'; ++s) {
        h ^= static_cast<std::uint32_t>(static_cast<unsigned char>(*s));
        h *= kFnvPrime;
    }
}

// channelSeed(idSeed, channel): fold the channel string into idSeed^golden, then
// finalise with mix32. Matches the reference channelSeed string path.
inline std::uint32_t channel_seed(std::uint32_t idSeed, const char* channel) {
    std::uint32_t h = idSeed ^ kHashGolden;
    fnv_fold(h, channel);
    return hash_u32(h);
}

inline std::uint32_t identity_seed(std::uint32_t npcId) {
    return hash_u32(0xa11fe000u ^ npcId);
}

// Signed jitter in [-amp, amp] (rand01 == the reference jitter01).
inline float jitter_signed(std::uint32_t channelSeed, float amp) {
    return (rand01(channelSeed) * 2.0f - 1.0f) * amp;
}

// Черты мозга — в data/modules.csv (brain_table.h, brain_traits): фракция чертами не занимается, только матрицы отношений.

// ФАКТ ПАМЯТИ: kind = угроза ИЛИ глагол. MemDanger и MemHurt слиты в один FactThreat —
// одно «здесь опасно, мне вредили»; сайты keyed на глагол, который они afford'ят.
enum FactKind : std::uint8_t {
    FactNone = 0,      // empty slot
    FactThreat,        // the danger field was hot here AND/OR I lost HP here
    FactVerbFirst = 2, // FactVerbFirst + v — факт глагола v (сайт или лицо)
};
inline constexpr std::uint8_t fact_of_verb(VerbId v) {
    return static_cast<std::uint8_t>(FactVerbFirst + v);
}
// Глагол факта; kVerbNone для FactNone/FactThreat.
inline constexpr VerbId fact_verb(std::uint8_t kind) {
    return kind >= FactVerbFirst
               ? static_cast<VerbId>(kind - FactVerbFirst)
               : kVerbNone;
}
inline constexpr std::size_t kFactKindCount = FactVerbFirst + kVerbCount;

// Лицо — факт о ЧЕЛОВЕКЕ (payload = NpcId), не о клетке: решает колонка target
// глагола (social/combat ищут npc).
inline constexpr bool fact_is_actor(std::uint8_t kind) {
    const VerbId v = fact_verb(kind);
    return v < kVerbCount && kVerbTarget[v] == VerbTarget::Npc;
}

// TTL факта: угроза — 900 с, у глагольных — колонка mem_ttl_s глагола (verbs.csv).
inline constexpr float kFactThreatTtlSec = 900.0f;
inline constexpr float mem_ttl_sec(std::uint8_t kind) {
    if (kind == FactThreat) return kFactThreatTtlSec;
    const VerbId v = fact_verb(kind);
    return v < kVerbCount ? static_cast<float>(kVerbMemTtlS[v]) : 0.0f;
}

// 30 − ⌊возраст / 30 с⌋ гаснет ровно на 900 с — самом длинном TTL выше; держать согласованными
inline constexpr float kMemFreshnessMax = 30.0f;
inline constexpr float kMemFreshnessStepSec = 30.0f;
inline constexpr float mem_freshness(float ageSec) {
    if (ageSec < 0.0f) return kMemFreshnessMax;
    const float steps =
        static_cast<float>(static_cast<int>(ageSec / kMemFreshnessStepSec));
    const float f = kMemFreshnessMax - steps;
    return f > 0.0f ? f : 0.0f;
}

inline constexpr std::uint32_t kMemPayloadBits = 21;
inline constexpr std::uint32_t kMemPayloadMask = (1u << kMemPayloadBits) - 1u;
inline constexpr std::uint32_t kMemKindShift = kMemPayloadBits;      // 21
// kind 5 битов: FactVerbFirst + 24 глагола помещается в 32; strength ужимается до 6 битов,
// трейс остаётся 8 байт (бюджет 64 Б/житель держится).
inline constexpr std::uint32_t kMemStrengthShift = kMemKindShift + 5; // 26
inline constexpr std::uint32_t kMemStrengthMax = 63;                  // 6 bits

inline constexpr std::uint32_t kMemCellBits = 7; // kMacroDim == 128 -> 7 bits/axis
static_assert(kMemCellBits * 3 <= kMemPayloadBits,
              "a macro cell must fit the packed payload");
static_assert(kNpcPoolBits <= kMemPayloadBits,
              "an NpcId must fit the packed payload");
static_assert(kFactKindCount <= 32,
              "FactKind is stored in 5 bits of MemoryTrace::packed");

inline constexpr std::uint32_t mem_pack_cell(int cx, int cy, int cz) {
    return (static_cast<std::uint32_t>(cx) & 0x7Fu) |
           ((static_cast<std::uint32_t>(cy) & 0x7Fu) << kMemCellBits) |
           ((static_cast<std::uint32_t>(cz) & 0x7Fu) << (kMemCellBits * 2));
}
inline constexpr int mem_cell_x(std::uint32_t payload) {
    return static_cast<int>(payload & 0x7Fu);
}
inline constexpr int mem_cell_y(std::uint32_t payload) {
    return static_cast<int>((payload >> kMemCellBits) & 0x7Fu);
}
inline constexpr int mem_cell_z(std::uint32_t payload) {
    return static_cast<int>((payload >> (kMemCellBits * 2)) & 0x7Fu);
}

// seenAt — float-секунды на часах ai_step: узкий тиковый счётчик обернулся бы и читался «только что»
struct MemoryTrace {
    std::uint32_t packed = 0;  // strength | kind | payload
    float seenAt = 0.0f;       // absolute sim seconds

    std::uint8_t kind() const {
        return static_cast<std::uint8_t>((packed >> kMemKindShift) & 0x1Fu);
    }
    std::uint32_t payload() const { return packed & kMemPayloadMask; }
    // 0..1, the observed magnitude at record time.
    float strength() const {
        return static_cast<float>((packed >> kMemStrengthShift) & kMemStrengthMax) /
               static_cast<float>(kMemStrengthMax);
    }
    bool empty() const { return kind() == FactNone; }
};
static_assert(sizeof(MemoryTrace) == 8, "a trace is 8 bytes; the row width depends on it");
static_assert(alignof(MemoryTrace) == 4);

inline MemoryTrace mem_trace(std::uint8_t kind, std::uint32_t payload,
                             float strength01, float seenAt) {
    const float s = strength01 < 0.0f ? 0.0f : (strength01 > 1.0f ? 1.0f : strength01);
    const std::uint32_t q = static_cast<std::uint32_t>(
        s * static_cast<float>(kMemStrengthMax) + 0.5f);
    MemoryTrace t;
    t.packed = (payload & kMemPayloadMask) |
               (static_cast<std::uint32_t>(kind & 0x1Fu) << kMemKindShift) |
               ((q > kMemStrengthMax ? kMemStrengthMax : q) << kMemStrengthShift);
    t.seenAt = seenAt;
    return t;
}

// The reference's `MAX_OBSERVED_FACTS_PER_NPC`. Changing it changes the row
// width, which the static_assert below makes visible.
inline constexpr int kMemSlots = 8;

struct MemoryRow {
    MemoryTrace slot[kMemSlots];
};
static_assert(sizeof(MemoryRow) == 8 * kMemSlots,
              "64 B/row at kMemSlots == 8, i.e. 64.0 MiB at kNpcPoolSize; the file "
              "banner's whole footprint table is derived from this number");

// Growth floor, deliberately the same 4096 as [npc_pool.h] `kNpcLazyChunk`: one
// resize covers ~10x the demo stack's startup crowd of 420.
inline constexpr std::uint32_t kMemChunk = 4096;

// Read-only blank returned for a record with no row yet, so a caller reads an
// empty memory instead of indexing an empty vector.
inline constexpr MemoryRow kBlankMemoryRow{};

// remember() может нарастить вектор: ссылка из row() умирает на следующем remember()
class AiMemory {
public:
    bool remember(NpcId id, std::uint8_t kind, std::uint32_t payload,
                  float strength01, double now);

    // Read a row. Blank (all MemNone) for an id that has never remembered.
    const MemoryRow& row(NpcId id) const {
        return id < rows_.size() ? rows_[id] : kBlankMemoryRow;
    }

    // Non-expired traces in `id`'s row at `now`. Telemetry and tests; O(kMemSlots).
    std::uint32_t live_traces(NpcId id, double now) const;

    void forget(NpcId id) {
        if (id >= rows_.size()) return;
        rows_[id] = MemoryRow{};
    }

    // Rows the column currently covers. 0 until the first remember().
    std::uint32_t rows() const { return static_cast<std::uint32_t>(rows_.size()); }

    std::size_t resident_bytes() const {
        return rows_.capacity() * sizeof(MemoryRow);
    }

    // Cumulative traces written / coalesced. Distinguishing the two is what
    // proves the ring is not just churning.
    std::uint32_t writes() const { return writes_; }
    std::uint32_t coalesced() const { return coalesced_; }
    std::uint32_t evictions() const { return evictions_; }

private:
    std::vector<MemoryRow> rows_;
    std::uint32_t writes_ = 0;
    std::uint32_t coalesced_ = 0;
    std::uint32_t evictions_ = 0;
};

// в макроклетках: 12 × kCellSize = 24 м
inline constexpr int kMemRecallCells = 12;

// память — улика слабее живого поля (как выстрел 0.75, туман 0.6): в общем max уступает равному живому
inline constexpr float kMemThreatWeight = 0.70f;

inline constexpr float kMemAffordanceCap = 10.0f;

// The reference `targetPenalty` distance term, verbatim: `clamp01(d / 96) * 24`,
// with d in world units — metres here.
inline constexpr float kMemTargetDistSpan = 96.0f;
inline constexpr float kMemTargetDistWeight = 24.0f;

inline constexpr float kMemDangerRecordUnit = 0.20f;

// What one pass over a row concluded. Fixed size, no allocation, and indexed BY
// KIND so a new MemoryKind needs no new field here.
struct MemoryRecall {
    float threat = 0.0f;   // 0..1, strongest remembered danger/hurt near this cell
    float grudge = 0.0f;   // 0..1, strongest remembered foe
    NpcId foe = kInvalidNpc; // who the grudge names (kInvalidNpc if none)
    // Horizontal unit vector pointing AWAY from the remembered danger centroid.
    // Only valid when `haveAway`; z is never set — v.z belongs to gravity.
    float awayX = 0.0f;
    float awayY = 0.0f;
    bool haveAway = false;
    // Nearest live site of each kind: its strength 0..1 and its distance in cells.
    // `siteStrength[v] == 0` means "no live fact for verb v" (индекс — VerbId).
    float siteStrength[kVerbCount] = {};
    float siteDistCells[kVerbCount] = {};
    std::uint32_t live = 0; // non-expired traces seen
};

MemoryRecall ai_recall(const AiMemory& mem, NpcId id, int cx, int cy, int cz,
                       double now);

struct Perception {
    // -- live today --
    std::uint32_t idSeed = 0;  // identity_seed(NpcId)
    std::uint8_t brainId = 0; // -> brain_traits()
    float hp = 0.0f;
    float maxHp = 0.0f;
    float danger = 0.0f; // the diffusion "danger" field at the body's cell

    // -- per-body state from AiBrain, set by the driver --
    std::uint8_t currentVerb = kVerbNone;
    float stickinessAmount = 0.0f; // 0 when hysteresis is disabled

    float visibleHostiles = 0.0f;
    float threatDistance = -1.0f; // metres; -1 == reference `undefined`
    float hostilePower = 0.0f;
    float allyPower = 0.0f;
    bool strongerHostile = false;
    bool armed = false;
    float monster = 0.0f;
    float gunfire = 0.0f;

    float rememberedThreat = 0.0f; // 0..1
    float grudge = 0.0f;

    float localScore[kVerbCount] = {};
    float targetPenalty[kVerbCount] = {};

};

void apply_recall(const MemoryRecall& r, std::uint8_t brainId, Perception& p);

// 7 — отгружаемый порог FSM эталона, не дефолт 8: на 8 выбор расходится на границе гистерезиса
inline constexpr float kSwitchMargin = 7.0f;
inline constexpr float kRethinkBaseSec = 1.5f;   // re-plan cadence lower bound
inline constexpr float kRethinkSpreadSec = 2.5f; // + rand01*spread -> [1.5, 4.0]
inline constexpr float kStickBase = 5.0f;        // stickiness at t=0
inline constexpr float kStickCap = 7.0f;         // max growth of the bonus
inline constexpr float kStickPerSec = 0.18f;     // growth per second held

// The re-plan stagger's jitter channel: a distinct hash stream from the score
// jitter, so cadence phase is uncorrelated with the score nudges.
inline constexpr const char* kRethinkChannel = "utility_rethink";

inline constexpr float kFleeSpeed = kRunSpeedMps;

inline constexpr float kErrandSpeed = kWalkSpeedMps;


// ниже — поле без направления: бегство отдаёт тело прогулке, а не пишет нулевую скорость
inline constexpr float kMinFleeGrad2 = 1e-10f;

// Stickiness bonus for the current intent: 5 + min(7, t*0.18) -> [5, 12].
inline float stickiness_amount(float stateTimer) {
    const float grown = stateTimer * kStickPerSec;
    return kStickBase + (grown < kStickCap ? grown : kStickCap);
}

void score_verbs(const Perception& p, const Needs& needs, float out[kVerbCount]);

inline std::uint8_t select_verb_raw(const float scores[kVerbCount]) {
    std::uint8_t best = 0;
    for (std::uint8_t i = 1; i < kVerbCount; ++i) {
        if (scores[i] > scores[best]) best = i;
    }
    return best;
}

inline std::uint8_t select_verb(const float scores[kVerbCount],
                                std::uint8_t current) {
    const std::uint8_t best = select_verb_raw(scores);
    if (current >= kVerbCount) return best;
    if (best == current) return current;
    if (scores[best] > scores[current] + kSwitchMargin) return best;
    return current;
}

struct AiConfig {
    bool enabled = false;
    bool hysteresis = true;
    bool memory = true;
    float rethinkBaseSec = kRethinkBaseSec;
    float rethinkSpreadSec = kRethinkSpreadSec;
};

// What one `ai_step` did. Returned rather than only published so a HUD or a test
// can print it without re-scanning the registry.
struct AiTick {
    std::uint32_t considered = 0; // bodies in scope on this layer
    std::uint32_t replanned = 0;  // bodies whose deadline came due
    std::uint32_t switches = 0;   // committed intent actually CHANGED
    std::uint32_t aiOwned = 0;    // bodies ai_step steered (wander skipped them)
    std::uint32_t wanderOwned = 0; // bodies delegated to wander_step
    // -- memory --
    std::uint32_t recalled = 0;   // bodies whose memory row was read this tick
    std::uint32_t remembered = 0; // traces filed this tick
    std::uint32_t memoryFled = 0; // bodies steered by a REMEMBERED danger cell
    std::uint32_t byVerb[kVerbCount] = {};
};

std::uint32_t ai_init(Registry& reg, LayerId layer);

class EventBus; // game/event_bus.h — заголовку хватает указателя
AiTick ai_step(Registry& reg, NpcPool& pool, const Field<float>* danger,
               const MacroGrid& grid, LayerId layer, double now, float dt,
               const AiConfig& cfg = {}, AiMemory* mem = nullptr,
               const void* doorsDead = nullptr,
               const World* world = nullptr, EventBus* bus = nullptr,
               std::uint64_t tick = 0, const ZoneNav* zones = nullptr);

} // namespace giga::game

namespace giga {
struct GravityField;
struct DiffusionDriver;
class World;
} // namespace giga

namespace giga::game {

struct PatrolTick {
    std::uint32_t considered = 0;  // тел с IntentPatrol в слое
    std::uint32_t walking = 0;     // тел, которые проход ВЁЛ (забрал токен)
    std::uint32_t arrived = 0;     // ног завершено этим тиком (цель достигнута)
    std::uint32_t unreachable = 0; // целей брошено: маршрута нет
    std::uint32_t repicked = 0;
    std::uint32_t offnav = 0;      // тело вне проходимого множества — вандеру
    std::uint32_t idle = 0;        // тел без хода (делегируют wander_step)
    std::uint32_t zoneDistSum = 0;
    std::uint32_t zoneDistBodies = 0;
};

PatrolTick ai_patrol_step(Registry& reg, const ZoneNav& zones, LayerId layer,
                          const GravityField* gravity, std::uint64_t tick,
                          const MacroGrid* grid = nullptr);

void ai_panic_publish_step(Registry& reg, const NpcPool& pool,
                           DiffusionDriver& driver, World& world,
                           LayerId layer, float dt);

void ai_equip_step(Registry& reg, const NpcPool& pool, LayerId layer,
                   std::uint64_t tick);

std::uint32_t ai_fight_step(Registry& reg, const NpcPool& pool, LayerId layer,
                            std::uint64_t tick, const ZoneNav* zones,
                            const GravityField* gravity, const MacroGrid* grid);

struct BoiCensus {
    std::uint32_t bodies = 0;
    std::uint32_t seeFoe = 0;
    std::uint32_t fight = 0;
    std::uint32_t gunLoaded = 0;
    std::uint32_t gunEmpty = 0;
    std::uint32_t blade = 0;
    std::uint32_t offended = 0;
    std::uint32_t foeIsOffender = 0;
};
BoiCensus boi_census(const Registry& reg, const NpcPool& pool, LayerId layer);

inline bool ai_remember_cell(AiMemory& mem, NpcId id, std::uint8_t kind, int cx, int cy,
                             int cz, float strength01, double now) {
    if (fact_is_actor(kind)) return false;
    return mem.remember(
        id, kind,
        mem_pack_cell(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)),
        strength01, now);
}

} // namespace giga::game
