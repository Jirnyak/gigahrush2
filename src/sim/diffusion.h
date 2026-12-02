#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/math.h"
#include "core/tick.h"
#include "world/field.h"
#include "world/level_stack.h"
#include "world/world.h"

namespace giga {

inline constexpr const char* kDangerField = "danger";

inline constexpr float kDiffusionMinLevel = 1e-4f;

// Явная 6-соседняя схема устойчива лишь при rate·6 ≤ 1; выше шахматная мода расходится
inline constexpr float kDiffusionMaxRate = 1.0f / 6.0f;

inline constexpr int kDiffusionSweepTicks = 25;
inline constexpr int kDiffusionSweepsPerSec = kSimHz / kDiffusionSweepTicks;
static_assert(kDiffusionSweepsPerSec * kDiffusionSweepTicks == kSimHz,
              "the sweep cadence must divide the tick rate exactly, or every decay "
              "figure above is approximate and drifts with the tick");

struct DiffusionParams {
    std::string field = kDangerField;    // which float field to diffuse
    float rate = 0.15f;                  // per-sweep coefficient; clamped to 1/6
    float decay = 0.02f;                 // fraction that evaporates per sweep
    float minLevel = kDiffusionMinLevel; // clamp residues below this to 0
};

struct DiffusionStep {
    bool present = false;        // the field existed; false = nothing to diffuse
    float total = 0.0f;          // summed level AFTER the sweep
    std::uint32_t liveCells = 0; // cells >= minLevel after the sweep
    // Знаменатель нс/клетку (popcount битсета), не исполненная работа: нулевые группы не считаются
    std::uint32_t openCells = 0;
};

struct DiffusionScratch {
    std::vector<float> back;         // 8.00 MiB, sized on first sweep, then reused
    std::vector<std::uint64_t> open; // 256 KiB, 1 = cell can hold the field
    std::vector<std::uint64_t> faceX; // 3 × 256 KiB
    std::vector<std::uint64_t> faceY;
    std::vector<std::uint64_t> faceZ;

    std::vector<std::uint64_t> hotGroups;

    bool geomDirty = false;

    bool walkable_ready() const { return !open.empty() && !faceX.empty(); }
};

void diffusion_refresh_walkable(const MacroGrid& grid, DiffusionScratch& scratch);

void diffusion_mark_cell(const MacroGrid& grid, DiffusionScratch& scratch, int x,
                         int y, int z);

inline void diffusion_mark_geometry_dirty(DiffusionScratch& scratch) {
    scratch.geomDirty = true;
}

// Битсет и обнуление — одним вызовом: слот этажа переиспользуется, а поле реестра переживает этаж
void diffusion_on_floor_built(World& world, DiffusionScratch& scratch,
                              const std::string& field = kDangerField);

float diffusion_add(World& world, int x, int y, int z, float amount,
                    const std::string& field = kDangerField);

float diffusion_add_at(World& world, vec3 pos, float amount,
                       const std::string& field = kDangerField);

DiffusionStep diffusion_step(World& world, DiffusionScratch& scratch,
                             const DiffusionParams& params = {});

DiffusionStep diffusion_step(World& world, const DiffusionParams& params = {});

vec3 diffusion_gradient(const Field<float>& f, const MacroGrid& g, int x, int y, int z);

vec3 diffusion_gradient(const Field<float>& f, const DiffusionScratch& scratch, int x,
                        int y, int z);

float diffusion_at(const World& world, int x, int y, int z,
                   const std::string& field = kDangerField);

inline constexpr float kDangerUnit = 1.0f;

struct DiffusionDriver {
    DiffusionScratch scratch;

    // Which layer `scratch.open` was built from. kInvalidLayer means "never built", so
    // the first tick rebuilds whatever it is handed.
    LayerId layer = kInvalidLayer;

    bool hot = false;

    std::uint64_t sweeps = 0;   // diffusion_step calls made, for a HUD or a test
    std::uint64_t deposits = 0; // sources that TOOK (one refused inside rock is not one)
    DiffusionStep last{};       // the most recent sweep's report; zeroed until the first
};

inline void diffusion_arm(DiffusionDriver& driver) { driver.hot = true; }

float diffusion_driver_add(DiffusionDriver& driver, World& world, int x, int y, int z,
                           float amount, const std::string& field = kDangerField);

// Same, from a world-space position in metres. This is the overload a producer holding
// a Transform wants; the cell conversion is the engine-wide truncate-then-wrap.
float diffusion_driver_add_at(DiffusionDriver& driver, World& world, vec3 pos,
                              float amount,
                              const std::string& field = kDangerField);

void diffusion_driver_on_floor_built(DiffusionDriver& driver, World& world, LayerId layer,
                                     const std::string& field = kDangerField);

bool diffusion_tick(DiffusionDriver& driver, World& world, LayerId layer,
                    std::uint64_t simTick, const DiffusionParams& params = {});

} // namespace giga
