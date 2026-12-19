#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "world/destruct.h"
#include "world/material_props.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

// клеток поля на тик у всех аномалий этажа: шар радиусом 31 клетка (62 м, четверть тора) — 124 788
inline constexpr std::uint32_t kAnomalyClaimBudget = 1u << 17;

// атомов вещества на тик у всех аномалий этажа: одна клетка, 8³
inline constexpr std::uint32_t kAnomalyAtomBudget = kSubVoxels;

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

inline std::uint32_t anomaly_pour(AnomalyCall& a, const vec3& pos, CellType mat,
                                  std::uint32_t atoms) {
    AnomalyWrites& w = *a.writes;
    const std::uint32_t grant = atoms < w.atomsLeft ? atoms : w.atomsLeft;
    w.refused += atoms - grant;
    if (grant == 0) return 0;
    std::vector<std::uint32_t>& cells = *w.matter;
    const std::size_t first = cells.size();
    // твёрдое вытесняет среду, среда льётся только в воздух: иначе туман запер бы наросты
    const MatterWriteMode mode = material_phase(mat) == MatPhase::Solid
                                     ? MatterWriteMode::ReplaceAirAndMedium
                                     : MatterWriteMode::AirOnly;
    const MatterWriteResult res = write_matter_point(*w.world, pos, mat,
                                                     static_cast<int>(grant), grant, mode,
                                                     cells);
    if (res.maskChanged) {
        w.geometry->insert(w.geometry->end(), cells.begin() + static_cast<std::ptrdiff_t>(first),
                           cells.end());
        cells.resize(first);
    }
    w.atomsLeft -= res.written;
    w.written += res.written;
    return res.written;
}

} // namespace giga::game
