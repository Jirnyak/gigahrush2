#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "game/room.h"
#include "world/destruct.h"
#include "world/material_props.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

// клеток поля на тик у всех аномалий этажа: шар радиусом 31 клетка (62 м, четверть тора) — 124 788
inline constexpr std::uint32_t kAnomalyClaimBudget = 1u << 17;

// атомов вещества на тик у всех аномалий этажа: одна клетка, 8³
inline constexpr std::uint32_t kAnomalyAtomBudget = kSubVoxels;

inline constexpr std::uint32_t kAnomalySpawnBudget = 4;

struct AnomalySpawns {
    SpawnPoint at[kAnomalySpawnBudget] = {};
    std::uint32_t count = 0;
    std::uint32_t refused = 0;
};

inline constexpr std::uint32_t kAnomalyLockBudget = kAnomalySpawnBudget;

struct AnomalyLocks {
    Place near[kAnomalyLockBudget] = {};
    std::uint32_t reach[kAnomalyLockBudget] = {};
    std::uint32_t seed[kAnomalyLockBudget] = {};
    std::uint8_t row[kAnomalyLockBudget] = {};
    std::uint32_t count = 0;
    std::uint32_t refused = 0;
};

struct AnomalyClaims {
    std::uint8_t* field = nullptr;
    std::uint32_t* cells = nullptr;
    std::uint32_t count = 0;
    std::uint32_t refused = 0;
};

struct AnomalyWrites {
    World* world = nullptr;
    std::vector<std::uint32_t>* geometry = nullptr;
    std::vector<std::uint32_t>* matter = nullptr;
    std::uint32_t atomsLeft = 0;
    std::uint32_t written = 0;
    std::uint32_t refused = 0;
};

struct AnomalyCall {
    std::uint64_t tick = 0;
    std::uint64_t elapsed = 0;
    std::uint64_t left = 0;
    std::uint32_t cell = 0;
    std::uint32_t amount = 0;
    std::uint32_t seed = 0;
    int floor = 0;
    std::uint8_t row = 0;
    const World* world = nullptr;
    AnomalyClaims* claims = nullptr;
    AnomalyWrites* writes = nullptr;
    AnomalySpawns* spawns = nullptr;
    AnomalyLocks* locks = nullptr;
};

using AnomalyAct = void (*)(AnomalyCall&);

inline bool anomaly_claim(AnomalyCall& a, int cx, int cy, int cz) {
    AnomalyClaims& c = *a.claims;
    const std::size_t ci = macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
    const std::uint8_t mine = static_cast<std::uint8_t>(a.row + 1u);
    if (c.field[ci] == mine) return true;
    if (c.field[ci] != 0 || c.count >= kAnomalyClaimBudget) {
        ++c.refused;
        return false;
    }
    c.field[ci] = mine;
    c.cells[c.count++] = static_cast<std::uint32_t>(ci);
    return true;
}

inline bool anomaly_spawn(AnomalyCall& a, Place at, std::uint16_t fit) {
    AnomalySpawns& s = *a.spawns;
    if (s.count >= kAnomalySpawnBudget) {
        ++s.refused;
        return false;
    }
    s.at[s.count++] = SpawnPoint{at, fit, SpawnWho::Mob};
    return true;
}

inline bool anomaly_lock(AnomalyCall& a, Place near, std::uint32_t reach) {
    AnomalyLocks& l = *a.locks;
    if (l.count >= kAnomalyLockBudget) {
        ++l.refused;
        return false;
    }
    l.near[l.count] = near;
    l.reach[l.count] = reach;
    l.seed[l.count] = a.seed;
    l.row[l.count++] = a.row;
    return true;
}

inline bool anomaly_put(AnomalyCall& a, Place at, CellType mat) {
    AnomalyWrites& w = *a.writes;
    if (w.atomsLeft == 0) {
        ++w.refused;
        return false;
    }
    const int cell = static_cast<int>(place_cell(at));
    const int atom = place_atom(at);
    std::vector<std::uint32_t>& cells = *w.matter;
    bool mask = false;
    const MatterAtomStatus st = write_matter_atom(
        *w.world, cell % kMacroDim, (cell / kMacroDim) % kMacroDim,
        cell / (kMacroDim * kMacroDim), atom % kSubDim, (atom / kSubDim) % kSubDim,
        atom / (kSubDim * kSubDim), mat, MatterWriteMode::Replace, &cells, &mask);
    if (st != MatterAtomStatus::Written) return false;
    if (mask) {
        w.geometry->push_back(cells.back());
        cells.pop_back();
    }
    --w.atomsLeft;
    ++w.written;
    return true;
}

} // namespace giga::game
