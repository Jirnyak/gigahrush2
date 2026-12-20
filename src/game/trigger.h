#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "game/condition.h"
#include "game/event_bus.h"
#include "game/trigger_row.h"

namespace giga::game {

class Chronicle;

// Журнал срабатываний: rowId → тик последнего выстрела. Ключ — id строки:
// hash имени общих строк или hash параметров дефолтных — стабилен между запусками.
struct TriggerJournalEntry {
    std::uint32_t rowId = 0;
    std::uint32_t pad_ = 0;
    std::uint64_t lastTick = 0;
};
static_assert(sizeof(TriggerJournalEntry) == 16);

struct TriggerCtx {
    EventBus* bus = nullptr;
    Chronicle* chron = nullptr;
    const CondView* view = nullptr; // cond_eval общий с Б26
    std::int16_t floor = 0;
    std::uint64_t simTick = 0;
};

// Вся память преаллоцирована при init — после него ни одной аллокации
// (закон горячего этажа). Дрен — один вызов в кадре до bus.clear().
inline constexpr std::size_t kTriggerJournalMax = 512;

class TriggerSystem {
public:
    void init();

    void set_floor(std::int16_t floorZ, std::uint64_t simTick);

    void drain(const TriggerCtx& ctx);

    // Журнал повторов — в сейв забега (В1: минимальная вторая правда).
    void save_journal(TriggerJournalEntry* out, std::size_t cap,
                      std::size_t& count) const;
    bool load_journal(const TriggerJournalEntry* entries, std::size_t count);

private:
    bool fired(std::uint32_t rowId) const {
        for (std::size_t i = 0; i < journalCount_; ++i)
            if (journal_[i].rowId == rowId) return true;
        return false;
    }
    void mark_fired(std::uint32_t rowId, std::uint64_t tick);
    bool repeat_opens(const TriggerRow& r, std::uint64_t now) const;
    void dispatch_bus(const TriggerCtx& ctx, const Event& e);
    void dispatch_cold(const TriggerCtx& ctx);
    void fire(const TriggerCtx& ctx, const TriggerRow& row, std::uint32_t cell);

    std::array<TriggerRow, kTriggerRowsMax> rows_ = {};
    std::array<TriggerJournalEntry, kTriggerJournalMax> journal_ = {};
    std::size_t rowsCount_ = 0;
    std::size_t journalCount_ = 0;
    std::int16_t floorZ_ = 0;
    std::uint64_t lastDrainTick_ = 0;
};

} // namespace giga::game
