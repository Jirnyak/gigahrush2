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

struct CarvedVoxel {
    std::uint32_t cell;
    std::uint16_t bit;
    CellType mat;
};

struct CarveOp {
    float x = 0, y = 0, z = 0;
    float energy = 0;
    std::uint32_t seed = 0;
};

struct CarveResult {
    std::vector<CarvedVoxel> destroyed;
    std::vector<std::uint32_t> dirtyCells;
    void clear() {
        destroyed.clear();
        dirtyCells.clear();
    }
};

struct StrikeAtom {
    float d2;
    std::uint32_t tie;
    std::uint32_t cell;
    std::uint32_t bit;
};

struct CarveScratch {
    std::vector<std::uint32_t> strikeCellCount;
    std::vector<std::uint32_t> strikeCells;
    std::vector<StrikeAtom> strikeAtoms;
};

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

CellType sub_material_at(const World& w, int cx, int cy, int cz, int sx,
                         int sy, int sz);
CellType atom_at(const World& w, const vec3& p);

inline bool uniform_mask(const SubMask& m) { return m.empty() || m.full(); }

bool settle_sub_page(World& w, std::size_t ci);

bool write_matter_atom(World& w, int cx, int cy, int cz, int sx, int sy, int sz,
                       CellType mat, std::vector<std::uint32_t>* dirtyCells,
                       bool* outMaskChanged = nullptr,
                       bool* outSolidChanged = nullptr);

void write_matter_cell(World& w, const MaskCell& cell, CellType mat,
                       std::vector<std::uint32_t>& dirtyCells);

int pour_matter(World& w, const vec3& pos, CellType mat, int count,
                std::vector<std::uint32_t>& dirtyCells);

std::int32_t carve_sphere(World& w, const CarveOp& op, CarveScratch& scratch,
                          CarveResult& out);

}
