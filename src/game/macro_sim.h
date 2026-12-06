#pragma once

#include <cstdint>
#include <vector>

#include "core/tick.h"
#include "game/npc_pool.h"

namespace giga::game {

class FloorRegistry;

inline constexpr std::uint32_t kMacroPeriodTicks = static_cast<std::uint32_t>(kSimHz) * 2u;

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

    // Набор этажей в сейв не едет: после load_state зови set_floors_from()
    void save_state(std::vector<std::uint8_t>& out) const;
    bool load_state(const std::uint8_t* bytes, std::size_t n);

    const MacroStats& stats() const { return stats_; }
    std::uint64_t tick() const { return tick_; }
    std::uint64_t day_tenths() const { return dayTenths_; }
    double day() const { return static_cast<double>(dayTenths_) * 0.1; }
    std::uint32_t in_transit() const {
        return static_cast<std::uint32_t>(journeys_.size());
    }

private:
    void ensure_rows(std::uint32_t rows);

    int floor_index(std::int16_t label) const;

    // Отдельно от NpcPool, чтобы таблица демографии не несла субгодовые остатки
    std::vector<std::uint16_t> ageDays_;

    struct Journey {
        NpcId id;
        std::int16_t toFloor;
        std::uint16_t gen;
        std::uint64_t etaTenths;
    };
    std::vector<Journey> journeys_;
    std::vector<std::uint8_t> traveling_;
    std::uint32_t migCursor_ = 0;

    std::vector<std::int16_t> floors_;
    std::vector<std::int16_t> floorIdx_;

    std::uint32_t latchedTarget_ = 0;

    std::uint64_t tick_ = 0;
    std::uint64_t dayTenths_ = 0;
    MacroStats stats_;
};

} // namespace giga::game
