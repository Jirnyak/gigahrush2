#pragma once
#include <algorithm>
#include <cstdint>
#include <numbers>
#include <vector>

#include "core/math.h"
#include "world/material_props.h"
#include "world/subfield.h"
#include "world/world.h"

namespace giga {

// Absolute sub-voxel grid: 128 cells x 8 = 1024 per axis, a power of two, so
// toroidal wrap is a mask.
inline constexpr int kSubGridDim = kMacroDim * kSubDim;
inline constexpr int kSubGridMask = kSubGridDim - 1;

// One removed sub-voxel: packed cell index + sub bit, and the material it was.
// 8 bytes; `cell` is the flat macro_index, `bit` the sub_bit.
struct CarvedVoxel {
    std::uint32_t cell;
    std::uint16_t bit;
    CellType mat;
};

struct CarveOp {
    float x = 0, y = 0, z = 0;
    float energy = 0;
    std::uint32_t seed = 0;
    std::int32_t detachLimit = kSubVoxels;
};

struct CarveResult {
    std::vector<CarvedVoxel> destroyed;
    std::vector<CarvedVoxel> detached;
    std::vector<std::uint32_t> dirtyCells;
    std::uint32_t shielded = 0;
    void clear() {
        destroyed.clear();
        detached.clear();
        dirtyCells.clear();
        shielded = 0;
    }
};

struct StrikeAtom {
    float d2;
    std::uint32_t tie;
    std::uint32_t cell;
    std::uint32_t bit;
};

struct CarveScratch {
    // open addressing, stores key+1, 0=empty
    std::vector<std::uint32_t> slots;
    // run id per slot (valid where slots!=0)
    std::vector<std::uint32_t> runs;
    // occupied slot indices, for cheap wipe
    std::vector<std::uint32_t> used;

    // --- кэш иерархического судьи (живёт одну развёртку: маски не меняются,
    // конверсия трогает только материалы) --------------------------------

    // open addressing: cell+1
    std::vector<std::uint32_t> cellSlotKey;
    // -> entry-индекс разбиения
    std::vector<std::uint32_t> cellSlotVal;
    std::vector<std::uint32_t> cellSlotUsed;
    // entry -> первый компонент
    std::vector<std::uint32_t> partFirst;
    // entry -> число компонентов
    std::vector<std::uint16_t> partCount;
    // 8 слов маски на компонент
    std::vector<std::uint64_t> compWords;
    // BFS узлов: (cell<<8)|comp
    std::vector<std::uint32_t> nodeQueue;

    std::vector<std::uint32_t> strikeCellCount;
    std::vector<std::uint32_t> strikeCells;
    std::vector<StrikeAtom> strikeAtoms;
};

inline constexpr std::int32_t kDetachNodeBudget = 512;

// The deterministic per-sub-voxel roll hash. Public so tests and future
// consumers (e.g. a client-side predictor) can reproduce the server's rolls.
std::uint32_t carve_hash(std::uint32_t seed, std::uint32_t cell,
                         std::uint32_t bit);

// σ_вын/σ_пр = 1/2
inline constexpr std::uint32_t kCarveEnduranceStressInv = 2;
inline constexpr std::uint32_t kCarveEnduranceInv =
    // по энергии: 1/4
    kCarveEnduranceStressInv * kCarveEnduranceStressInv;

// power — сила, дошедшая до атома (после спада), а не в центре удара: порог — закон материала
bool carve_roll(std::uint32_t h, std::uint16_t power, std::uint16_t hardness);

// d2 — квадрат расстояния в атомах; центр атома не ближе половины атома к точке удара
inline std::uint16_t strike_power(float energy, float d2) {
    const float share = energy / (4.0f * std::numbers::pi_v<float> * std::max(d2, 0.25f));
    return share >= 65535.0f ? std::uint16_t{0xFFFF} : static_cast<std::uint16_t>(share);
}

// Material of one sub-voxel: the sub_material page if the cell is mixed, else
// the cell's uniform CellType.
CellType sub_material_at(const World& w, int cx, int cy, int cz, int sx,
                         int sy, int sz);
CellType atom_at(const World& w, const vec3& p);

inline bool uniform_mask(const SubMask& m) { return m.empty() || m.full(); }

bool settle_sub_page(World& w, std::size_t ci);

inline constexpr std::uint32_t kMatterBudgetUnlimited = 0xFFFFFFFFu;

enum class MatterWriteMode : std::uint8_t {
    AirOnly = 0,
    Replace = 1,
};

enum class MatterAtomStatus : std::uint8_t {
    Written = 0,
    Unchanged,
    Shielded,
    Occupied,
    Invalid,
};

struct MatterWriteResult {
    std::uint32_t written = 0;
    std::uint32_t skippedShield = 0;
    std::uint32_t skippedOccupied = 0;
    std::uint32_t skippedBudget = 0;
    std::uint32_t skippedInvalid = 0;
    bool maskChanged = false;
    bool solidChanged = false;
};

MatterAtomStatus write_matter_atom(World& w, int cx, int cy, int cz, int sx,
                                   int sy, int sz, CellType mat,
                                   MatterWriteMode mode,
                                   std::vector<std::uint32_t>* dirtyCells,
                                   bool* outMaskChanged = nullptr,
                                   bool* outSolidChanged = nullptr);

void write_matter_cell(World& w, const MaskCell& cell, CellType mat,
                       std::vector<std::uint32_t>& dirtyCells);

MatterWriteResult write_matter_sphere(World& w, const vec3& centre,
                                      float radius, CellType mat,
                                      std::uint32_t maxAtoms,
                                      MatterWriteMode mode,
                                      std::vector<std::uint32_t>& dirtyCells);

int pour_matter(World& w, const vec3& pos, CellType mat, int count,
                std::vector<std::uint32_t>& dirtyCells);

std::int32_t carve_sphere(World& w, const CarveOp& op, CarveScratch& scratch,
                          CarveResult& out);

std::int32_t detach_scan(World& w, int cx, int cy, int cz, int sx, int sy,
                         int sz, CarveScratch& scratch, CarveResult& out);

std::int32_t detach_judge_cells(World& w, const std::uint32_t* cells,
                                std::size_t n, CarveScratch& scratch,
                                CarveResult& out);

void collect_mobile_support_cells(const World& w,
                                  std::vector<std::uint32_t>& out);

// Смена этажа: очередь и текущее дело гасятся (мир уехал).
void big_judge_reset();

void big_judge_step(World& w, std::vector<std::uint32_t>& dirtyOut);

}
