#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/po2.h"
#include "core/calendar.h"
#include "core/tick.h"
#include "game/floor_column.h"
#include "game/npc_pool.h"

namespace giga::game {

inline constexpr std::uint32_t kMacroPeriodTicks =
    static_cast<std::uint32_t>(kMacroStepTicks);
inline constexpr std::uint32_t kMacroAgeUnitsPerYear =
    static_cast<std::uint32_t>(kMacroStepsPerYear);
static_assert(kMacroAgeUnitsPerYear <= 65535u,
              "sub-year age accumulator must fit uint16_t");

struct MacroParams {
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

    std::uint32_t demoBudgetPerTick = 4096u;
    float accidentRatePerYear = 0.004f;
    float familyRatePerYear = 0.25f;
    float liveXpPerYear = 180.0f;
    float incomePerYearRub = 240.0f;

    static constexpr MacroParams world_calendar(std::uint32_t seedVal = 0x9e3779b9u) {
        MacroParams p{};
        p.seed = seedVal;
        return p;
    }
};

struct MacroStats {
    std::uint32_t living = 0;
    std::uint32_t deaths = 0;
    std::uint32_t births = 0;
    std::uint32_t birthsBlocked = 0;
    std::uint32_t reserveRemaining = 0;
    std::uint32_t target = 0;
    std::uint64_t tick = 0;
    std::uint64_t dayTenths = 0;
    std::uint64_t worldTick = 0;
    std::uint32_t year = 0;
    std::uint32_t marriages = 0;
    std::uint32_t levelUps = 0;
    std::uint32_t accidentDeaths = 0;
};

class MacroSim {
public:
    void init();

    MacroStats step_world(NpcPool& pool, std::uint64_t simTick, const MacroParams& params);

    void dump(const NpcPool& pool, const FloorColumn& floors, std::vector<std::uint8_t>& out) const;
    bool raise(NpcPool& pool, FloorColumn& floors, const std::uint8_t* bytes, std::size_t n);

private:
    friend struct MacroStep;

    std::uint32_t dump_layout(const NpcPool& pool, std::size_t& rowBytes) const;
    template <class P, class F>
    static void for_each_column(P& p, F&& f) {
        f(p.ageUnits_);
        f(p.lastVisitUnits_);
        f(p.seenGen_);
    }

    // Отдельно от NpcPool, чтобы таблица демографии не несла субгодовые остатки
    std::unique_ptr<void, NpcBlockFree> block_;
    NpcColumn<std::uint16_t> ageUnits_;
    NpcColumn<std::uint32_t> lastVisitUnits_;
    NpcColumn<std::uint16_t> seenGen_;
    std::uint32_t rows_ = 0;

    std::uint32_t demoCursor_ = 0;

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

    MacroStats stats_;
};

}

GIGA_PO2(giga::game::kMacroPeriodTicks);
GIGA_PO2(giga::game::kMacroAgeUnitsPerYear);
