#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "game/anomaly_table.h"
#include "game/condition.h"
#include "game/event_bus.h"
#include "game/program_window.h"
#include "game/samosbor.h"
#include "game/sound_table.h"
#include "game/trigger_row.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

class Chronicle;
struct Doors;
struct FloorRooms;
struct NetworkField;
struct NoiseField;
class NpcPool;

// Журнал срабатываний: rowId → тик последнего выстрела. Ключ — id строки:
// hash имени общих строк или hash параметров дефолтных — стабилен между запусками.
struct TriggerJournalEntry {
    std::uint32_t rowId = 0;
    std::uint32_t pad_ = 0;
    std::uint64_t lastTick = 0;
};
static_assert(sizeof(TriggerJournalEntry) == 16);

// Контекст дрена: всё, что строке можно читать, и куда дверь может писать.
struct TriggerCtx {
    EventBus* bus = nullptr;
    Chronicle* chron = nullptr;
    NoiseField* noise = nullptr;
    const CondView* view = nullptr; // cond_eval общий с Б26
    SamosborState* samosbor = nullptr;
    // якорь навеса этажа (сирена): клетка ближайшего хаба; where=Noise и
    // дверь sound_now издают отсюда
    const vec3* emitterPos = nullptr;
    LayerId layer = kInvalidLayer;
    std::int16_t floor = 0;
    std::uint64_t simTick = 0;
    Entity self = entt::null;
};

// Итог дрена: какие переходы самосбора случились (главному циклу — автосейв,
// счёт циклов, печать) и сколько строк выстрелило.
struct TriggerDrainReport {
    SamosborTransition samosbor;
    std::uint32_t fired = 0;
};
// Расписание самосбора живёт в samosbor.h (SamosborWave); здесь — только
// генерация строк из волны.

// Дефолтные самосборные строки ОДНОГО слота (до 5 границ волны). Рождаются
// при загрузке этажа внутри триггерной системы, а не хардкодом аномалий.
std::size_t trigger_samosbor_rows(std::uint32_t floorSeed, int floorZ,
                                  std::uint64_t slot, TriggerRow* out,
                                  std::size_t cap);

// Вся память преаллоцирована при init — после него ни одной аллокации
// (закон горячего этажа). Дрен — один вызов в кадре до bus.clear().
inline constexpr std::size_t kTriggerJournalMax = 512;

class TriggerSystem {
public:
    void init();

    // Загрузка этажа: общие строки ядра + дефолтные самосборные от floorSeed;
    // границы, уже прошедшие к simTick, помечены прожитыми — история в синке.
    void set_floor(std::int16_t floorZ, std::uint32_t floorSeed,
                   std::uint64_t simTick);

    // Строки модуля этажа: тот же словарь колонок, дверь — из словаря API.
    bool add_row(const TriggerRow& row);

    // Один вызов в кадре, до bus.clear(): горячий дрен — снапшот пачки событий
    // кадра, холодный планировщик — окна at: и опрос poll:.
    void drain(const TriggerCtx& ctx, TriggerDrainReport& rep);

    // Журнал повторов — в сейв забега (В1: минимальная вторая правда).
    void save_journal(TriggerJournalEntry* out, std::size_t cap,
                      std::size_t& count) const;
    bool load_journal(const TriggerJournalEntry* entries, std::size_t count);

    std::size_t rows() const { return rowsCount_; }
    const TriggerRow* row(std::size_t i) const {
        return i < rowsCount_ ? &rows_[i] : nullptr;
    }
    std::size_t journal_size() const { return journalCount_; }

    bool fired(std::uint32_t rowId) const;
    void mark_fired(std::uint32_t rowId, std::uint64_t tick);

private:
    bool repeat_opens(const TriggerRow& r, std::uint64_t now) const;
    void extend_schedule(std::uint32_t floorSeed, std::uint64_t simTick);
    void dispatch_bus(const TriggerCtx& ctx, const Event& e,
                      TriggerDrainReport& rep);
    void dispatch_cold(const TriggerCtx& ctx, TriggerDrainReport& rep);
    void fire(const TriggerCtx& ctx, const TriggerRow& row,
              TriggerDrainReport& rep);

    std::array<TriggerRow, kTriggerRowsMax> rows_ = {};
    std::array<TriggerJournalEntry, kTriggerJournalMax> journal_ = {};
    std::size_t rowsCount_ = 0;
    std::size_t journalCount_ = 0;
    std::int16_t floorZ_ = 0;
    std::uint32_t floorSeed_ = 0;
    std::uint64_t scheduledThrough_ = 0; // старт слота, до которого строки рождены
};

inline constexpr std::size_t kProgramRecordMax = 64u;
inline constexpr std::uint64_t kProgramFailCooldownTicks = 625u;
inline constexpr std::uint16_t kProgramNoNetworkNode = 0xFFFFu;

struct SamosborForecast {
    std::uint64_t capturedTick = 0;
    std::uint64_t nextWaveTick = 0;
    std::uint64_t activeStartTick = 0;
    std::uint64_t activeEndTick = 0;
    std::int16_t floor = 0;
    SamosborVariant variant = SamosborVariant::Classic;
    bool valid = false;
};
static_assert(std::is_trivially_copyable_v<SamosborForecast>);

struct ProgramTerminalRecord {
    std::uint32_t carrierKey = 0u;
    std::int16_t floor = 0;
    std::uint8_t effect = 0u;
    std::uint8_t solved = 0u;
    std::uint64_t cooldownUntil = 0u;
};
static_assert(std::is_trivially_copyable_v<ProgramTerminalRecord>);

struct ProgramWorldState {
    std::array<ProgramTerminalRecord, kProgramRecordMax> records = {};
    std::size_t recordCount = 0u;
    SamosborForecast forecast{};
    std::uint32_t winsApplied = 0u;
    std::uint32_t failsApplied = 0u;
    std::uint32_t idempotentSkips = 0u;
    std::uint8_t activeDepth = 0u;
    std::uint8_t pad_[3] = {};
};
static_assert(std::is_trivially_copyable_v<ProgramWorldState>);

struct ProgramWorldCtx {
    Registry* reg = nullptr;
    NpcPool* pool = nullptr;
    World* world = nullptr;
    NetworkField* network = nullptr;
    Doors* doors = nullptr;
    const FloorRooms* rooms = nullptr;
    EventBus* bus = nullptr;
    Chronicle* chron = nullptr;
    NoiseField* noise = nullptr;
    TriggerSystem* triggers = nullptr;
    ProgramWorldState* state = nullptr;
    std::vector<std::uint32_t>* dirtyCells = nullptr;
    Entity actor = entt::null;
    Entity carrier = entt::null;
    vec3 pos{0.0f, 0.0f, 0.0f};
    LayerId layer = kInvalidLayer;
    std::int16_t floor = 0;
    std::uint32_t floorSeed = 0u;
    std::uint64_t simTick = 0u;
    std::uint16_t targetNodeId = kProgramNoNetworkNode;
    Entity targetContainer = entt::null;
};

struct ProgramConsequenceReport {
    ProgramOutcome outcome{};
    bool applied = false;
    bool skippedIdempotent = false;
    bool alreadySolved = false;
    bool networkToggled = false;
    bool networkEnabledNow = false;
    std::uint16_t networkNodeId = kProgramNoNetworkNode;
    std::uint32_t gasAtomsVented = 0u;
    bool doorOpened = false;
    bool forecastRecorded = false;
    bool containerUnlocked = false;
    Entity unlockedContainer = entt::null;
    bool chronicleFiled = false;
    bool noisePublished = false;
    SoundRow soundPlayed = SoundRow::Count;
    std::uint32_t xpPublished = 0u;
    std::int16_t operatorDamage = 0;
    std::uint64_t cooldownUntil = 0u;
};

inline std::uint32_t program_carrier_key(Entity carrier, const vec3& pos) {
    const int cx = static_cast<int>(pos.x * 0.5f) & 0x7F;
    const int cy = static_cast<int>(pos.y * 0.5f) & 0x7F;
    const int cz = static_cast<int>(pos.z * 0.5f) & 0x7F;
    const std::uint32_t cellKey = pack_event_cell(cx, cy, cz) | 0x80000000u;
    if (pos.x != 0.0f || pos.y != 0.0f || pos.z != 0.0f) return cellKey;
    if (carrier != entt::null) return static_cast<std::uint32_t>(carrier);
    return cellKey;
}

inline std::uint32_t program_journal_row_id(std::int16_t floor,
                                            std::uint32_t carrierKey,
                                            ProgramEffectKind effect) {
    const std::uint32_t eff = static_cast<std::uint32_t>(effect) & 0xFFu;
    const std::uint32_t fl = static_cast<std::uint32_t>(static_cast<std::uint16_t>(floor));
    std::uint32_t h = 0x50524731u ^ carrierKey;
    h = (h ^ (fl << 16 | eff)) * 0x01000193u;
    h ^= h >> 15;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    return h | 0x80000000u;
}

inline bool program_terminal_solved(const ProgramWorldState& st, std::int16_t floor,
                                    std::uint32_t carrierKey, ProgramEffectKind effect) {
    const std::uint8_t eff = static_cast<std::uint8_t>(effect);
    for (std::size_t i = 0; i < st.recordCount; ++i) {
        const ProgramTerminalRecord& r = st.records[i];
        if (r.floor == floor && r.carrierKey == carrierKey && r.effect == eff)
            return r.solved != 0u;
    }
    return false;
}

inline bool program_terminal_on_cooldown(const ProgramWorldState& st, std::int16_t floor,
                                         std::uint32_t carrierKey, ProgramEffectKind effect,
                                         std::uint64_t nowTick,
                                         std::uint64_t* remainingTicks = nullptr) {
    if (remainingTicks != nullptr) *remainingTicks = 0u;
    const std::uint8_t eff = static_cast<std::uint8_t>(effect);
    for (std::size_t i = 0; i < st.recordCount; ++i) {
        const ProgramTerminalRecord& r = st.records[i];
        if (r.floor == floor && r.carrierKey == carrierKey && r.effect == eff) {
            if (nowTick >= r.cooldownUntil) return false;
            if (remainingTicks != nullptr) *remainingTicks = r.cooldownUntil - nowTick;
            return true;
        }
    }
    return false;
}

ProgramConsequenceReport program_apply_session_consequence(const ProgramWorldCtx& ctx,
                                                           Entity session,
                                                           std::uint8_t actorSeat = 0);

std::size_t program_format_forecast_ru(const SamosborForecast& f,
                                       std::uint64_t nowTick, char* out,
                                       std::size_t cap);

std::size_t program_format_report_ru(const ProgramConsequenceReport& rep,
                                     char* out, std::size_t cap);

} // namespace giga::game
