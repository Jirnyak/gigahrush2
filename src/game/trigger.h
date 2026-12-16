#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core/row_law.h"
#include "core/math.h"
#include "game/anomaly_table.h"
#include "game/condition.h"
#include "game/event_bus.h"
#include "game/object_ref.h"
#include "game/samosbor.h"
#include "world/level_stack.h"

namespace giga::game {

class Chronicle;
struct NoiseField;

// Словарь дверей: enum в коде — двери API, не контент; имя в CSV —
// перечислитель. Словарь растёт вместе с проводкой: не заведённая — не зовётся.
enum class TriggerDoor : std::uint8_t {
    SamosborPhase = 0, // форс фазы самосбора (samosbor_force_phase)
    SoundNow,          // «звук сейчас» — noise_publish профилем таблицы звуков
    FileFact,          // запись факта в летопись (Chronicle::file)
    Count
};

// Откуда триггер узнаёт. macro: НЕ ЗАВЕДЕН (решение владельца В3).
enum class TriggerSource : std::uint8_t { Bus = 0, Poll, At };

// Повтор. Журнал нужен Once и Cooldown; Every не пишет в журнал.
enum class TriggerRepeat : std::uint8_t { Every = 0, Once, Cooldown };

// Где. Для Bus-строк место берётся из payload события (этаж уже в событии,
// row law event_bus.h); Poll/At место объявляет строка.
enum class TriggerWhere : std::uint8_t {
    None = 0, // без места (шина)
    Floor,    // весь этаж строки
    Noise,    // в радиусе radiusCells от якоря контекста живёт шум
};

// Журнал срабатываний: rowId → тик последнего выстрела. Ключ — id строки:
// hash имени общих строк или hash параметров дефолтных — стабилен между запусками.
struct TriggerJournalEntry {
    std::uint32_t rowId = 0;
    std::uint32_t pad_ = 0;
    std::uint64_t lastTick = 0;
};
static_assert(sizeof(TriggerJournalEntry) == 16);

// Строка триггера: тяжёлое (atTick, args, фильтр) рядом с горячим, не внутри.
// Дефолтные самосборные строки рождаются при загрузке этажа (trigger_samosbor_rows).
inline constexpr std::size_t kTriggerArgsBytes = 16;

struct TriggerRow {
    std::uint64_t atTick = 0;              // At: окно срабатывания
    std::uint32_t id = 0;                  // FNV-1a32 имени (ключ журнала)
    std::uint32_t pollPeriod = 0;          // Poll: раз в N тиков
    ObjectRef anchor{};                    // Radius/Noise: якорь; floor — этаж
    std::uint32_t cooldownTicks = 0;       // Cooldown
    std::uint16_t condId = 0;              // kNoCond — безусловный
    std::uint16_t radiusCells = 0;         // Noise: радиус в клетках
    std::uint8_t source = 0;               // TriggerSource
    std::uint8_t eventType = 0;            // Bus: EventType
    std::uint8_t filterMask = 0;           // Bus: бит i — поле i события задано
    std::uint8_t where = 0;                // TriggerWhere
    std::uint8_t door = 0;                 // TriggerDoor
    std::uint8_t repeat = 0;               // TriggerRepeat
    std::uint8_t enabled = 0;
    std::uint8_t pad_ = 0;
    std::uint32_t filterA = 0;             // Bus: предикат payload a
    std::uint32_t filterB = 0;             // Bus: предикат payload b
    std::uint32_t filterC = 0;             // Bus: предикат payload c
    std::array<std::uint8_t, kTriggerArgsBytes> args = {};
};
GIGA_ROW_BYTES(TriggerRow, 72);

// Плейсхолдеры args дверей (раскладка аргументов — часть словаря дверей).
inline constexpr std::size_t kTriggerArgsSamosborBeat = 0;
inline constexpr std::size_t kTriggerArgsSamosborVariant = 1;
inline constexpr std::size_t kTriggerArgsSamosborWarnMs = 4;    // u32
inline constexpr std::size_t kTriggerArgsSamosborActiveMs = 8;  // u32
inline constexpr std::size_t kTriggerArgsSamosborAfterMs = 12;  // u32
inline constexpr std::size_t kTriggerArgsSoundRow = 0;          // u8 SoundRow
inline constexpr std::size_t kTriggerArgsSoundSource = 1;       // u8 NoiseSource
inline constexpr std::size_t kTriggerArgsFactVerb = 0;          // u16 VerbId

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

// Расписание самосбора как источник строк: чистая функция floorSeed×floorZ×slot
// → волна — единственная правда о временах: её читают и строки, и синк-проекция.
inline constexpr std::uint32_t kSamosborScheduleSlots = 4u; // горизонт строк

struct TriggerSamosborWave {
    std::uint64_t waveStartTick = 0;
    std::uint64_t activeStartTick = 0;
    std::uint64_t sealTick = 0;
    std::uint64_t activeEndTick = 0;
    std::uint64_t cycleEndTick = 0;
    std::uint32_t warnMs = 0;
    std::uint32_t activeMs = 0;
    std::uint32_t afterMs = 0;
    SamosborVariant variant = SamosborVariant::Classic;
    bool hasWave = false;
};

// Одна волна слота. Детерминизм от floorSeed — тот же, что у снесённого
// slot_wave; читатели: генератор дефолтных строк и samosbor_sample_at.
void trigger_samosbor_wave(std::uint32_t floorSeed, int floorZ,
                           std::uint64_t slot, TriggerSamosborWave& out);

// Дефолтные самосборные строки ОДНОГО слота (до 5 границ волны). Рождаются
// при загрузке этажа внутри триггерной системы, а не хардкодом аномалий.
std::size_t trigger_samosbor_rows(std::uint32_t floorSeed, int floorZ,
                                  std::uint64_t slot, TriggerRow* out,
                                  std::size_t cap);

// Стабильный id строки из имени (общие CSV-строки; совпадает с генератором).
constexpr std::uint32_t trigger_row_id(const char* name) {
    std::uint32_t h = 0x811c9dc5u;
    while (*name != '\0') {
        h ^= static_cast<std::uint8_t>(*name++);
        h *= 0x01000193u;
    }
    return h;
}

// Вся память преаллоцирована при init — после него ни одной аллокации
// (закон горячего этажа). Дрен — один вызов в кадре до bus.clear().
inline constexpr std::size_t kTriggerRowsMax = 512;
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

private:
    bool fired(std::uint32_t rowId) const;
    void mark_fired(std::uint32_t rowId, std::uint64_t tick);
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

} // namespace giga::game
