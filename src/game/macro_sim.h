#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

#include "core/po2.h"
#include "core/tick.h"
#include "core/tick.h"
#include "game/npc_pool.h"

namespace giga::game {

class FloorRegistry;

// 2^8 = 256 тиков = 2048 мс = 2^11 мс при 125 Гц (шаг 8 мс = 2^3)
inline constexpr int kMacroStepShift = 8;
inline constexpr std::uint64_t kMacroStepTicks = 1ull << kMacroStepShift;
inline constexpr std::uint32_t kMacroPeriodTicks =
    static_cast<std::uint32_t>(kMacroStepTicks);

// 2^22 = 4 194 304 тиков ≈ 9.3207 ч при 125 Гц = 16 смен по 2^18 = 8 циклов по 2^19
inline constexpr int kMacroShiftShift = 18;
inline constexpr int kMacroCycleShift = kMacroShiftShift + 1;
inline constexpr int kYearShift = kMacroCycleShift + 3;
inline constexpr std::uint64_t kMacroShiftTicks = 1ull << kMacroShiftShift;
inline constexpr std::uint64_t kYearTicks = 1ull << kYearShift;

inline constexpr std::uint64_t kMacroStepsPerShift = kMacroShiftTicks >> kMacroStepShift;
inline constexpr std::uint64_t kMacroStepsPerCycle = (1ull << kMacroCycleShift) >> kMacroStepShift;
inline constexpr std::uint64_t kMacroStepsPerYear = kYearTicks >> kMacroStepShift;
inline constexpr std::uint32_t kShiftsPerYear =
    static_cast<std::uint32_t>(kYearTicks >> kMacroShiftShift);
inline constexpr std::uint32_t kCyclesPerYear =
    static_cast<std::uint32_t>(kYearTicks >> kMacroCycleShift);
inline constexpr std::uint32_t kMacroAgeUnitsPerYear =
    static_cast<std::uint32_t>(kMacroStepsPerYear);

inline constexpr float kMacroStepSeconds =
    static_cast<float>(kMacroStepTicks) / static_cast<float>(kSimHz);
inline constexpr float kYearSeconds =
    static_cast<float>(kYearTicks) / static_cast<float>(kSimHz);
inline constexpr float kMacroStepYearFrac =
    1.0f / static_cast<float>(kMacroStepsPerYear);

static_assert(kMacroStepTicks * static_cast<std::uint64_t>(kSimStepMs) == 2048ull,
              "macro step must be 2^11 ms at 125 Hz");
static_assert(kYearShift == 22, "world year is 2^22 ticks");
static_assert(kMacroShiftTicks * static_cast<std::uint64_t>(kShiftsPerYear) == kYearTicks,
              "shifts must tile the world year exactly");
static_assert((1ull << kMacroCycleShift) * static_cast<std::uint64_t>(kCyclesPerYear) == kYearTicks,
              "cycles must tile the world year exactly");
static_assert(kMacroStepTicks * kMacroStepsPerYear == kYearTicks,
              "macro steps must tile the world year exactly");
static_assert(kMacroAgeUnitsPerYear <= 65535u,
              "sub-year age accumulator must fit uint16_t");

inline constexpr std::uint32_t kMacroEventCap = 64u;

struct WorldCalendar {
    std::uint64_t simTick = 0;
    std::uint64_t macroStep = 0;
    std::uint64_t shift = 0;
    std::uint64_t cycle = 0;
    std::uint32_t year = 0;
    std::uint16_t stepInShift = 0;
    std::uint16_t stepInYear = 0;
    std::uint8_t shiftInYear = 0;
    std::uint8_t cycleInYear = 0;
    std::uint8_t shiftInCycle = 0;
    std::uint8_t pad = 0;
};
static_assert(std::is_trivially_copyable_v<WorldCalendar>);

inline constexpr std::uint64_t calendar_macro_index(std::uint64_t tick) {
    return tick >> kMacroStepShift;
}
inline constexpr std::uint64_t calendar_shift(std::uint64_t tick) {
    return tick >> kMacroShiftShift;
}
inline constexpr std::uint64_t calendar_cycle(std::uint64_t tick) {
    return tick >> kMacroCycleShift;
}
inline constexpr std::uint64_t calendar_year(std::uint64_t tick) {
    return tick >> kYearShift;
}
inline constexpr bool calendar_macro_border(std::uint64_t prev, std::uint64_t now) {
    return calendar_macro_index(prev) != calendar_macro_index(now);
}
inline constexpr bool calendar_shift_border(std::uint64_t prev, std::uint64_t now) {
    return calendar_shift(prev) != calendar_shift(now);
}
inline constexpr bool calendar_year_border(std::uint64_t prev, std::uint64_t now) {
    return calendar_year(prev) != calendar_year(now);
}
inline constexpr float calendar_year_frac(std::uint64_t deltaTicks) {
    return static_cast<float>(deltaTicks) / static_cast<float>(kYearTicks);
}
inline constexpr std::uint64_t calendar_day_tenths(std::uint64_t simTick) {
    constexpr std::uint64_t kTenthsPerYear = 3650ull;
    const std::uint64_t yrs = simTick >> kYearShift;
    const std::uint64_t rem = simTick & (kYearTicks - 1ull);
    return yrs * kTenthsPerYear + ((rem * kTenthsPerYear) >> kYearShift);
}
inline constexpr WorldCalendar calendar_at(std::uint64_t simTick) {
    WorldCalendar c{};
    c.simTick = simTick;
    c.macroStep = calendar_macro_index(simTick);
    c.shift = calendar_shift(simTick);
    c.cycle = calendar_cycle(simTick);
    c.year = static_cast<std::uint32_t>(calendar_year(simTick));
    c.stepInShift = static_cast<std::uint16_t>(c.macroStep & (kMacroStepsPerShift - 1ull));
    c.stepInYear = static_cast<std::uint16_t>(c.macroStep & (kMacroStepsPerYear - 1ull));
    c.shiftInYear = static_cast<std::uint8_t>(c.shift & (kShiftsPerYear - 1u));
    c.cycleInYear = static_cast<std::uint8_t>(c.cycle & (kCyclesPerYear - 1u));
    c.shiftInCycle = static_cast<std::uint8_t>(c.shift & 1ull);
    return c;
}

enum class MacroEventKind : std::uint8_t {
    None = 0,
    Birth,
    DeathOldAge,
    DeathAccident,
    Marriage,
    Migration,
    LevelMilestone,
    YearTurned,
};

struct MacroEvent {
    std::uint64_t simTick = 0;
    NpcHandle subject = kInvalidHandle;
    NpcHandle object = kInvalidHandle;
    std::int16_t floor = kNoFloorLabel;
    std::int16_t auxFloor = kNoFloorLabel;
    std::uint16_t param = 0;
    MacroEventKind kind = MacroEventKind::None;
    std::uint8_t pad = 0;
};
static_assert(sizeof(MacroEvent) == 24);
static_assert(std::is_trivially_copyable_v<MacroEvent>);

struct MacroParams {
    std::int32_t daysPerTick = 7;
    std::uint8_t maxAge = 100;
    std::uint8_t mortalityOnset = 55;
    std::uint8_t fertileLo = 18;
    std::uint8_t fertileHi = 45;
    float mortalityPeak = 0.6f;
    std::uint32_t seed = 0x9e3779b9u;

    std::uint32_t targetPopulation = 0;
    float recoverGainPerYear = 0.5f;
    float growthRatePerYear = 0.0f;
    float maxGrowthPerYear = 0.05f;

    std::uint32_t reserveFloor = 16384;

    std::uint32_t migrateRecordsPerTick = 64;
    float migrateRatePerYear = 0.5f;
    float travelBaseDays = 0.5f;
    float travelPerFloorDays = 0.25f;
    std::uint32_t maxJourneys = 8192;

    std::uint64_t stepTicks = 0;
    std::uint32_t demoBudgetPerTick = 4096u;
    float accidentRatePerYear = 0.004f;
    float familyRatePerYear = 0.25f;
    float liveXpPerYear = 180.0f;
    std::uint32_t travelXpPerTrip = 15u;
    float incomePerYearRub = 240.0f;

    static constexpr MacroParams world_calendar(std::uint32_t seedVal = 0x9e3779b9u) {
        MacroParams p{};
        p.daysPerTick = 0;
        p.stepTicks = kMacroStepTicks;
        p.seed = seedVal;
        return p;
    }
};

struct MacroStats {
    std::uint32_t living = 0;
    std::uint32_t deaths = 0;
    std::uint32_t births = 0;
    std::uint32_t birthsBlocked = 0;
    std::uint32_t departures = 0;
    std::uint32_t arrivals = 0;
    std::uint32_t inTransit = 0;
    std::uint32_t reserveRemaining = 0;
    std::uint32_t target = 0;
    std::uint64_t tick = 0;
    std::uint64_t dayTenths = 0;
    std::uint64_t worldTick = 0;
    std::uint32_t year = 0;
    std::uint32_t marriages = 0;
    std::uint32_t levelUps = 0;
    std::uint32_t accidentDeaths = 0;
    std::uint32_t eventsEmitted = 0;
};

struct MacroDemographics {
    WorldCalendar calendar{};
    std::uint32_t living = 0;
    std::uint32_t totalSlots = 0;
    std::uint32_t embodied = 0;
    std::uint32_t storyPinned = 0;
    std::uint32_t inTransit = 0;
    std::uint32_t reserveRemaining = 0;
    std::uint32_t target = 0;
    std::uint32_t children = 0;
    std::uint32_t adults = 0;
    std::uint32_t elders = 0;
    std::uint32_t maxAgeSeen = 0;
    float avgAge = 0.0f;
    float avgLevel = 0.0f;
    float avgAccountRub = 0.0f;
    std::uint32_t maxLevel = 0;
    std::uint32_t totalPerks = 0;
    std::uint32_t married = 0;
    std::uint32_t families = 0;
    std::uint32_t parentLinks = 0;
    std::uint32_t childLinks = 0;
    std::uint64_t cumBirths = 0;
    std::uint64_t cumDeaths = 0;
    std::uint64_t cumOldAgeDeaths = 0;
    std::uint64_t cumAccidentDeaths = 0;
    std::uint64_t cumMarriages = 0;
    std::uint64_t cumLevelUps = 0;
    std::uint64_t cumArrivals = 0;
    float elapsedYears = 0.0f;
    float birthRatePer1kYear = 0.0f;
    float deathRatePer1kYear = 0.0f;
};

class MacroSim {
public:
    // Сбрасывает и набор этажей: set_floors() звать только ПОСЛЕ init()
    void init();

    void set_floors(const std::int16_t* labels, std::uint32_t count);

    void set_floors_from(const FloorRegistry& reg);

    std::uint32_t floor_count() const {
        return static_cast<std::uint32_t>(floors_.size());
    }

    MacroStats step(NpcPool& pool, const MacroParams& params);

    MacroStats step_world(NpcPool& pool, std::uint64_t simTick,
                          const MacroParams& params);

    // Набор этажей в сейв не едет: после load_state зови set_floors_from()
    void save_state(std::vector<std::uint8_t>& out) const;
    bool load_state(const std::uint8_t* bytes, std::size_t n);

    const MacroStats& stats() const { return stats_; }
    std::uint64_t tick() const { return tick_; }
    std::uint64_t world_clock() const { return worldTick_; }
    WorldCalendar calendar() const { return calendar_at(worldTick_); }
    std::uint64_t day_tenths() const { return dayTenths_; }
    double day() const { return static_cast<double>(dayTenths_) * 0.1; }
    std::uint32_t in_transit() const {
        return static_cast<std::uint32_t>(journeys_.size());
    }

    const MacroEvent* last_events() const { return stepEvents_; }
    std::uint32_t last_event_count() const { return stepEventCount_; }
    std::uint32_t recent_event_count() const { return recentCount_; }
    const MacroEvent* recent_event_at(std::uint32_t i) const;

    std::uint64_t cum_births() const { return cumBirths_; }
    std::uint64_t cum_deaths() const { return cumDeaths_; }
    std::uint64_t cum_old_age_deaths() const { return cumOldAgeDeaths_; }
    std::uint64_t cum_accident_deaths() const { return cumAccidentDeaths_; }
    std::uint64_t cum_marriages() const { return cumMarriages_; }
    std::uint64_t cum_level_ups() const { return cumLevelUps_; }
    std::uint64_t cum_arrivals() const { return cumArrivals_; }
    std::uint64_t elapsed_year_units() const { return elapsedYearUnits_; }
    std::uint32_t latched_target() const { return latchedTarget_; }

private:
    MacroStats step_impl(NpcPool& pool, const MacroParams& params,
                         std::uint64_t deltaTicks, std::uint32_t stepUnits,
                         std::uint64_t tenthsAdvance, float stepYearFrac,
                         bool worldClock);

    void ensure_rows(std::uint32_t rows);
    void emit_event(const MacroEvent& e);
    int floor_index(std::int16_t label) const;

    // Отдельно от NpcPool, чтобы таблица демографии не несла субгодовые остатки
    std::vector<std::uint16_t> ageUnits_;
    std::vector<std::uint32_t> lastVisitUnits_;
    std::vector<std::uint16_t> seenGen_;

    struct Journey {
        NpcId id;
        std::int16_t toFloor;
        std::uint16_t gen;
        std::uint64_t etaTenths;
        std::uint64_t etaWorldTick;
    };
    std::vector<Journey> journeys_;
    std::vector<std::uint8_t> traveling_;
    std::vector<NpcId> staleScratch_;
    std::uint32_t migCursor_ = 0;
    std::uint32_t demoCursor_ = 0;

    std::vector<std::int16_t> floors_;
    std::vector<std::int16_t> floorIdx_;

    std::uint32_t latchedTarget_ = 0;
    std::uint32_t clockUnits_ = 0;

    std::uint64_t tick_ = 0;
    std::uint64_t worldTick_ = 0;
    std::uint64_t dayTenths_ = 0;
    std::uint64_t elapsedYearUnits_ = 0;

    std::uint64_t cumBirths_ = 0;
    std::uint64_t cumDeaths_ = 0;
    std::uint64_t cumOldAgeDeaths_ = 0;
    std::uint64_t cumAccidentDeaths_ = 0;
    std::uint64_t cumMarriages_ = 0;
    std::uint64_t cumLevelUps_ = 0;
    std::uint64_t cumArrivals_ = 0;

    MacroEvent stepEvents_[kMacroEventCap] = {};
    std::uint32_t stepEventCount_ = 0;
    MacroEvent recentEvents_[kMacroEventCap] = {};
    std::uint32_t recentHead_ = 0;
    std::uint32_t recentCount_ = 0;

    MacroStats stats_;
};

MacroDemographics macro_collect_demographics(const NpcPool& pool,
                                             const MacroSim& sim);

std::size_t macro_format_summary(const MacroDemographics& d, char* out,
                                 std::size_t cap);

void macro_probe_print(const NpcPool& pool, const MacroSim& sim);

} // namespace giga::game

GIGA_PO2(giga::game::kMacroPeriodTicks);
GIGA_PO2(giga::game::kMacroAgeUnitsPerYear);
GIGA_PO2(giga::game::kMacroEventCap);
