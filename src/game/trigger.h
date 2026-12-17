#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "game/anomaly_table.h"
#include "game/condition.h"
#include "game/event_bus.h"
#include "game/samosbor.h"
#include "game/trigger_row.h"
#include "world/level_stack.h"

namespace giga::game {

class Chronicle;
struct NoiseField;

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
