#include "game/floors/laundry/laundry.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/stain.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr int kLdDim = kMacroDim;
inline constexpr int kLdGroundZ = 3;
inline constexpr int kLdSlabZ = 8;
inline constexpr int kLdDeckSlabZ = 12;
inline constexpr int kLdDeckZ = 13;
inline constexpr int kLdLoftSlabZ = 20;
inline constexpr int kLdLoftZ = 21;
inline constexpr int kLdVaultZ = 27;
inline constexpr int kLdCapZ = 29;

inline constexpr std::uint64_t kLdAllBits = ~std::uint64_t{0};

inline constexpr std::uint64_t ld_rect_mask(int x0, int x1, int y0, int y1) {
    std::uint64_t m = 0ull;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            m |= std::uint64_t{1} << (y * kSubDim + x);
    return m;
}

inline constexpr std::uint64_t kLdLeafX = ld_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kLdLeafY = ld_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kLdPaneX = ld_rect_mask(3, 3, 0, 7);
inline constexpr std::uint64_t kLdPaneY = ld_rect_mask(0, 7, 3, 3);
inline constexpr std::uint64_t kLdEdgeX0 = ld_rect_mask(0, 0, 0, 7);
inline constexpr std::uint64_t kLdEdgeX7 = ld_rect_mask(7, 7, 0, 7);
inline constexpr std::uint64_t kLdEdgeY0 = ld_rect_mask(0, 7, 0, 0);
inline constexpr std::uint64_t kLdEdgeY7 = ld_rect_mask(0, 7, 7, 7);

struct LdMats {
    CellType concrete;
    CellType dirty_concrete;
    CellType painted_concrete;
    CellType white_tile;
    CellType ceramic_tile;
    CellType terrazzo;
    CellType tread;
    CellType pipe_metal;
    CellType rust;
    CellType glass;
    CellType plaster;
    CellType rubble;
    CellType water;
    CellType acid;
    CellType smoke;
    CellType asphalt;
};

const LdMats& ld_mats() {
    static const LdMats m{
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("painted_concrete"),
        material_row("white_ceramic_tile"),
        material_row("ceramic_tile"),
        material_row("terrazzo"),
        material_row("tread"),
        material_row("pipe_metal"),
        material_row("rust"),
        material_row("glass"),
        material_row("plaster"),
        material_row("rubble"),
        material_row("water"),
        material_row("acid"),
        material_row("smoke"),
        material_row("asphalt"),
    };
    return m;
}

struct LdRect {
    int x0, y0, x1, y1;
};

inline bool ld_in_rect(int x, int y, const LdRect& r) {
    return x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1;
}

inline constexpr LdRect kLdHalls[4] = {
    {24, 24, 39, 39},
    {88, 24, 103, 39},
    {24, 88, 39, 103},
    {88, 88, 103, 103},
};

inline constexpr LdRect kLdShowers[2] = {
    {50, 10, 75, 17},
    {50, 110, 75, 117},
};

inline constexpr LdRect kLdSteam[2] = {
    {44, 58, 55, 69},
    {72, 58, 83, 69},
};

inline constexpr LdRect kLdS1Cands[3] = {
    {54, 20, 59, 27},
    {54, 96, 59, 103},
    {108, 44, 113, 51},
};

inline constexpr LaundryRect kLdS2Cands[3] = {
    {110, 54, 116, 58},
    {10, 69, 16, 73},
    {70, 80, 76, 84},
};

inline constexpr LdRect kLdTanks[2] = {
    {60, 60, 63, 63},
    {64, 64, 67, 67},
};

struct LdTower {
    int x0;
    int y0;
    int flights;
};

inline constexpr LdTower kLdTowers[6] = {
    {44, 28, 9},
    {44, 92, 9},
    {108, 28, 5},
    {108, 92, 5},
    {52, 52, 9},
    {52, 72, 9},
};

inline constexpr int kLdHubXY[4][2] = {{16, 16}, {80, 16}, {16, 80}, {80, 80}};

inline constexpr std::uint8_t kLdStepH[32] = {
    0,  0,  1,  1,  2,  2,  3,  3,  4,  4,  5,  5,  6,  6,  7,  7,
    8,  8,  9,  9,  10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15,
};

inline bool ld_in_lift_shaft(int x, int y) {
    for (const auto& h : kLdHubXY) {
        if (x >= h[0] - kFastShaftR && x <= h[0] + kFastShaftR &&
            y >= h[1] - kFastShaftR && y <= h[1] + kFastShaftR)
            return true;
    }
    return false;
}

inline bool ld_in_tower(int x, int y) {
    for (const LdTower& t : kLdTowers) {
        if (x >= t.x0 && x <= t.x0 + 7 && y >= t.y0 - 1 && y <= t.y0 + 4)
            return true;
    }
    return false;
}

inline bool ld_in_channel(int x, int y) {
    return (x >= 60 && x <= 67) || (y >= 60 && y <= 67);
}

inline bool ld_in_hall(int x, int y) {
    for (const LdRect& r : kLdHalls)
        if (ld_in_rect(x, y, r)) return true;
    return false;
}

inline bool ld_in_shower(int x, int y) {
    for (const LdRect& r : kLdShowers)
        if (ld_in_rect(x, y, r)) return true;
    return false;
}

inline bool ld_in_s2_pad(int x, int y, const LaundryRect& s2) {
    return x >= s2.x0 - 4 && x <= s2.x1 && y >= s2.y0 - 1 && y <= s2.y1 + 1;
}

inline int ld_trench_y(const LdRect& r) {
    return (r.y0 == 10) ? r.y0 + 3 : r.y1 - 3;
}

inline bool ld_in_trench(int x, int y) {
    for (const LdRect& r : kLdShowers) {
        if (x >= r.x0 + 2 && x <= r.x1 - 2 && y == ld_trench_y(r)) return true;
    }
    return false;
}

int ld_pick_collapsed(int number, std::uint32_t seed) {
    return static_cast<int>(
        hash3(static_cast<std::uint32_t>(number), seed, 0x1A11u) % 3u);
}

LdRect ld_pick_s1(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0x1A51u) % 3u;
    return kLdS1Cands[ix];
}

LaundryRect ld_pick_s2(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0x1A52u) % 3u;
    return kLdS2Cands[ix];
}

void ld_column(MacroGrid& g, SubField<CellType>& sm, int x, int y, int topH,
               CellType mat) {
    for (int h = 8; h < topH; ++h)
        put_bits(g, sm, x, y, h >> 3, h & 7, kLdAllBits, mat);
}

void ld_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm,
                          const LaundryRect& s2) {
    const LdMats& m = ld_mats();
    for (int y = 0; y < kLdDim; ++y) {
        for (int x = 0; x < kLdDim; ++x) {
            put_cell(g, sm, x, y, 0, m.concrete);
            if (ld_in_channel(x, y)) {
                const bool weirX =
                    (x == 53 || x == 74) && (y >= 60 && y <= 67);
                const bool weirY =
                    (y == 53 || y == 74) && (x >= 60 && x <= 67);
                if (weirX || weirY)
                    put_cell(g, sm, x, y, 1, m.dirty_concrete);
                continue;
            }
            put_cell(g, sm, x, y, 1, m.dirty_concrete);
            if (ld_in_trench(x, y)) {
                for (int wz = 0; wz < 6; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kLdAllBits, m.white_tile);
                continue;
            }
            if (ld_in_s2_pad(x, y, s2)) {
                put_cell(g, sm, x, y, 2, m.asphalt);
                continue;
            }
            put_cell(g, sm, x, y, 2, m.concrete);

            CellType surf = m.ceramic_tile;
            if (ld_in_hall(x, y) || ld_in_shower(x, y)) {
                surf = m.white_tile;
            } else if (ld_in_lift_shaft(x, y)) {
                surf = m.terrazzo;
            } else {
                for (const auto& h : kLdHubXY) {
                    const int dx = x - h[0] > 0 ? x - h[0] : h[0] - x;
                    const int dy = y - h[1] > 0 ? y - h[1] : h[1] - y;
                    const int d = dx > dy ? dx : dy;
                    if (d <= kFastLobbyR) surf = m.terrazzo;
                }
                if (surf != m.terrazzo && (x & 3) == 0) surf = m.tread;
            }
            put_bits(g, sm, x, y, 2, 7, kLdAllBits, surf);
        }
    }
}

bool ld_in_deck_band(int x, int y) {
    if (x >= 60 && x <= 67) return true;
    if (y >= 60 && y <= 67) return true;
    if (x >= 52 && x <= 59 &&
        ((y >= 27 && y <= 29) || (y >= 57 && y <= 59) ||
         (y >= 68 && y <= 70) || (y >= 91 && y <= 93)))
        return true;
    if (x >= 68 && x <= 107 &&
        ((y >= 27 && y <= 29) || (y >= 91 && y <= 93)))
        return true;
    return false;
}

bool ld_in_hall_ring(int x, int y, const LdRect& r) {
    if (x < r.x0 + 2 || x > r.x1 - 2 || y < r.y0 + 2 || y > r.y1 - 2)
        return false;
    if (y >= r.y0 + 2 && y <= r.y0 + 4) return true;
    if (y >= r.y1 - 4 && y <= r.y1 - 2) return true;
    if (x >= r.x0 + 2 && x <= r.x0 + 4) return true;
    if (x >= r.x1 - 4 && x <= r.x1 - 2) return true;
    return false;
}

bool ld_in_deck_gap(int x, int y, int number, std::uint32_t seed,
                    const LdRect& r) {
    const std::uint32_t h =
        hash3(static_cast<std::uint32_t>(number), seed, 0x1A0Du);
    const bool flip = ((h >> 4) & 1u) != 0u;
    const LdRect gapA{r.x0 + 5, r.y1 - 4, r.x0 + 8, r.y1 - 2};
    const LdRect gapB{r.x1 - 8, r.y0 + 2, r.x1 - 5, r.y0 + 4};
    return flip ? ld_in_rect(x, y, gapA) : ld_in_rect(x, y, gapB);
}

void ld_stamp_decks(MacroGrid& g, SubField<CellType>& sm, int number,
                    std::uint32_t seed) {
    const LdMats& m = ld_mats();
    const int collapsed = ld_pick_collapsed(number, seed);
    for (int y = 0; y < kLdDim; ++y) {
        for (int x = 0; x < kLdDim; ++x) {
            if (ld_in_lift_shaft(x, y) || ld_in_tower(x, y)) continue;
            bool slab = ld_in_deck_band(x, y);
            std::uint64_t railMask = 0ull;
            if (!slab) {
                for (int hi = 0; hi < 4; ++hi) {
                    if (hi == collapsed) continue;
                    const LdRect& r = kLdHalls[hi];
                    if (!ld_in_hall_ring(x, y, r)) continue;
                    if (ld_in_deck_gap(x, y, number, seed, r)) continue;
                    slab = true;
                    if (y == r.y0 + 2) railMask |= kLdEdgeY0;
                    if (y == r.y1 - 2) railMask |= kLdEdgeY7;
                    if (x == r.x0 + 2) railMask |= kLdEdgeX0;
                    if (x == r.x1 - 2) railMask |= kLdEdgeX7;
                    break;
                }
                if (!slab) continue;
            }
            put_bits(g, sm, x, y, kLdDeckSlabZ, 6, kLdAllBits, m.rust);
            put_bits(g, sm, x, y, kLdDeckSlabZ, 7, kLdAllBits, m.tread);
            if (railMask != 0ull) {
                for (int rz = 0; rz < 4; ++rz)
                    put_bits(g, sm, x, y, kLdDeckZ, rz, railMask,
                             rz == 3 ? m.pipe_metal : m.rust);
            }
        }
    }
}

void ld_stamp_loft(MacroGrid& g, SubField<CellType>& sm) {
    const LdMats& m = ld_mats();
    for (int y = 0; y < kLdDim; ++y) {
        for (int x = 0; x < kLdDim; ++x) {
            if (ld_in_lift_shaft(x, y) || ld_in_tower(x, y)) continue;
            const bool band = ld_in_deck_band(x, y);
            bool steamFloor = false;
            for (const LdRect& s : kLdSteam)
                if (ld_in_rect(x, y, s)) steamFloor = true;
            bool tankBase = false;
            for (const LdRect& t : kLdTanks) {
                if (x >= t.x0 - 1 && x <= t.x1 + 1 &&
                    y >= t.y0 - 1 && y <= t.y1 + 1)
                    tankBase = true;
            }
            if (!band && !steamFloor) continue;
            if (tankBase) {
                put_cell(g, sm, x, y, kLdLoftSlabZ, m.asphalt);
                continue;
            }
            put_bits(g, sm, x, y, kLdLoftSlabZ, 6, kLdAllBits, m.rust);
            put_bits(g, sm, x, y, kLdLoftSlabZ, 7, kLdAllBits,
                     steamFloor ? m.white_tile : m.tread);
            if (band && !steamFloor) {
                std::uint64_t railMask = 0ull;
                if (x == 60 && (y < 60 || y > 67)) railMask |= kLdEdgeX0;
                if (x == 67 && (y < 60 || y > 67)) railMask |= kLdEdgeX7;
                if (y == 60 && (x < 60 || x > 67)) railMask |= kLdEdgeY0;
                if (y == 67 && (x < 60 || x > 67)) railMask |= kLdEdgeY7;
                if ((y == 27 || y == 91) && x >= 52 && (x < 60 || x > 67))
                    railMask |= kLdEdgeY0;
                if ((y == 29 || y == 93) && x >= 52 && (x < 60 || x > 67))
                    railMask |= kLdEdgeY7;
                if ((y == 57 || y == 68) && x >= 52 && x <= 59)
                    railMask |= kLdEdgeY0;
                if ((y == 59 || y == 70) && x >= 52 && x <= 59)
                    railMask |= kLdEdgeY7;
                if (railMask != 0ull) {
                    for (int rz = 0; rz < 4; ++rz)
                        put_bits(g, sm, x, y, kLdLoftZ, rz, railMask,
                                 rz == 3 ? m.pipe_metal : m.rust);
                }
            }
        }
    }
}

void ld_stamp_ceiling(MacroGrid& g, SubField<CellType>& sm) {
    const LdMats& m = ld_mats();
    for (int y = 0; y < kLdDim; ++y) {
        for (int x = 0; x < kLdDim; ++x) {
            const bool open = ld_in_lift_shaft(x, y) || ld_in_tower(x, y);
            if (!open) {
                for (int z = kLdSlabZ; z <= 11; ++z)
                    put_cell(g, sm, x, y, z, m.concrete);
                for (int z = 16; z <= 19; ++z)
                    put_cell(g, sm, x, y, z, m.concrete);
            }
            const bool rib = ((x & 7) == 0 || (y & 7) == 0);
            if (rib) {
                put_cell(g, sm, x, y, 26, m.concrete);
                put_cell(g, sm, x, y, kLdVaultZ, m.dirty_concrete);
            } else {
                for (int wz = 4; wz < kSubDim; ++wz)
                    put_bits(g, sm, x, y, kLdVaultZ, wz, kLdAllBits,
                             m.concrete);
            }
            for (int z = kLdVaultZ + 1; z <= kLdCapZ; ++z)
                put_cell(g, sm, x, y, z, m.concrete);
        }
    }
}

bool ld_hall_door(int x, int y, const LdRect& r) {
    if (x == r.x1 + 1 && y >= r.y0 + 6 && y <= r.y0 + 7) return true;
    if (x == r.x0 - 1 && y >= r.y1 - 7 && y <= r.y1 - 6) return true;
    if (y == r.y1 + 1 && x >= r.x0 + 6 && x <= r.x0 + 7) return true;
    if (y == r.y0 - 1 && x >= r.x1 - 7 && x <= r.x1 - 6) return true;
    return false;
}

void ld_stamp_halls(MacroGrid& g, SubField<CellType>& sm) {
    const LdMats& m = ld_mats();
    for (const LdRect& r : kLdHalls) {
        for (int y = r.y0 - 1; y <= r.y1 + 1; ++y) {
            for (int x = r.x0 - 1; x <= r.x1 + 1; ++x) {
                const bool onW = (x == r.x0 - 1 || x == r.x1 + 1);
                const bool onS = (y == r.y0 - 1 || y == r.y1 + 1);
                if (!onW && !onS) continue;
                const bool door = ld_hall_door(x, y, r);
                for (int z = kLdGroundZ; z <= 7; ++z) {
                    if (door && z <= kLdGroundZ + 1) continue;
                    put_cell(g, sm, x, y, z,
                             z <= kLdGroundZ + 1 ? m.white_tile
                                                 : m.painted_concrete);
                }
            }
        }
        const int midY = (r.y0 + r.y1) / 2;
        for (int dx = 4; dx <= 11; ++dx) {
            if (dx == 7 || dx == 8) continue;
            for (int wz = 0; wz < 4; ++wz) {
                put_bits(g, sm, r.x0 + dx, midY - 3, kLdGroundZ, wz, kLdAllBits,
                         wz == 3 ? m.pipe_metal : m.white_tile);
                put_bits(g, sm, r.x0 + dx, midY + 4, kLdGroundZ, wz, kLdAllBits,
                         wz == 3 ? m.pipe_metal : m.white_tile);
            }
        }
    }
}

void ld_stamp_showers(MacroGrid& g, SubField<CellType>& sm) {
    const LdMats& m = ld_mats();
    for (const LdRect& r : kLdShowers) {
        const int doorY = (r.y0 == 10) ? r.y1 + 1 : r.y0 - 1;
        for (int x = r.x0 - 1; x <= r.x1 + 1; ++x) {
            const bool door = (x >= 61 && x <= 62);
            for (int z = kLdGroundZ; z <= 7; ++z) {
                if (!(door && z <= kLdGroundZ + 1)) {
                    put_cell(g, sm, x, doorY, z,
                             z <= kLdGroundZ + 1 ? m.white_tile
                                                 : m.painted_concrete);
                }
                put_cell(g, sm, x, (r.y0 == 10) ? r.y0 - 1 : r.y1 + 1, z,
                         z <= kLdGroundZ + 1 ? m.white_tile
                                             : m.painted_concrete);
            }
        }
        for (int y = r.y0; y <= r.y1; ++y) {
            for (int z = kLdGroundZ; z <= 7; ++z) {
                put_cell(g, sm, r.x0 - 1, y, z,
                         z <= kLdGroundZ + 1 ? m.white_tile
                                             : m.painted_concrete);
                put_cell(g, sm, r.x1 + 1, y, z,
                         z <= kLdGroundZ + 1 ? m.white_tile
                                             : m.painted_concrete);
            }
        }
    }
}

void ld_stamp_service_rooms(MacroGrid& g, SubField<CellType>& sm) {
    const LdMats& m = ld_mats();
    const LdRect rooms[2] = {{12, 24, 19, 31}, {69, 69, 77, 77}};
    for (int ri = 0; ri < 2; ++ri) {
        const LdRect& r = rooms[ri];
        for (int y = r.y0; y <= r.y1; ++y) {
            for (int x = r.x0; x <= r.x1; ++x) {
                const bool border =
                    (x == r.x0 || x == r.x1 || y == r.y0 || y == r.y1);
                if (!border) continue;
                const bool gap =
                    (ri == 0 && x == r.x1 && (y == 27 || y == 28)) ||
                    (ri == 1 && x == r.x0 && (y == 73 || y == 74));
                const bool plasterCut =
                    (ri == 0 && y == r.y1 && (x == 15 || x == 16)) ||
                    (ri == 1 && y == r.y0 && (x == 73 || x == 74));
                for (int z = kLdGroundZ; z <= 7; ++z) {
                    if (gap && z <= kLdGroundZ + 1) continue;
                    if (plasterCut && z <= kLdGroundZ + 1) {
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, x, y, z, wz, kLdLeafY, m.plaster);
                        continue;
                    }
                    put_cell(g, sm, x, y, z,
                             z <= kLdGroundZ + 1 ? m.white_tile
                                                 : m.painted_concrete);
                }
            }
        }
    }
}

void ld_stamp_channel_exits(MacroGrid& g, SubField<CellType>& sm) {
    const LdMats& m = ld_mats();
    static constexpr int kRamps[4][5] = {
        {62, 8, 63, 15, 1},
        {62, 112, 63, 119, 0},
        {8, 62, 15, 63, 1},
        {112, 62, 119, 63, 0},
    };
    for (const auto& rp : kRamps) {
        const int spanX = rp[2] - rp[0];
        const int spanY = rp[3] - rp[1];
        for (int y = rp[1]; y <= rp[3]; ++y) {
            for (int x = rp[0]; x <= rp[2]; ++x) {
                const int span = (spanX > spanY) ? (x - rp[0]) : (y - rp[1]);
                const int len = (spanX > spanY) ? spanX : spanY;
                const int along = (rp[4] == 1) ? span : (len - span);
                ld_column(g, sm, x, y, 10 + 2 * along, m.tread);
            }
        }
    }
    static constexpr int kBridges[8][4] = {
        {60, 15, 67, 15},
        {60, 112, 67, 112},
        {15, 60, 15, 67},
        {112, 60, 112, 67},
        {60, 34, 67, 35},
        {60, 92, 67, 93},
        {34, 60, 35, 67},
        {92, 60, 93, 67},
    };
    for (const auto& b : kBridges) {
        for (int y = b[1]; y <= b[3]; ++y)
            for (int x = b[0]; x <= b[2]; ++x) {
                put_bits(g, sm, x, y, 2, 6, kLdAllBits, m.rust);
                put_bits(g, sm, x, y, 2, 7, kLdAllBits, m.tread);
            }
    }
}

bool ld_in_ramp(int x, int y) {
    static constexpr int kRamps[4][4] = {
        {62, 8, 63, 15},
        {62, 112, 63, 119},
        {8, 62, 15, 63},
        {112, 62, 119, 63},
    };
    for (const auto& rp : kRamps)
        if (x >= rp[0] && x <= rp[2] && y >= rp[1] && y <= rp[3]) return true;
    return false;
}

void ld_stamp_hubs(MacroGrid& g, SubField<CellType>& sm) {
    const LdMats& m = ld_mats();
    for (const auto& h : kLdHubXY) {
        const int cx = h[0];
        const int cy = h[1];
        for (int y = cy - 3; y <= cy + 3; ++y) {
            for (int x = cx - 3; x <= cx + 3; ++x) {
                const int dx = x - cx > 0 ? x - cx : cx - x;
                const int dy = y - cy > 0 ? y - cy : cy - y;
                if ((dx != 3 || dy > 3) && (dy != 3 || dx > 3)) continue;
                bool gap = false;
                if (y == cy - 3 && (x == cx - 1 || x == cx)) gap = true;
                if (y == cy + 3 && (x == cx - 1 || x == cx)) gap = true;
                if (x == cx - 3 && (y == cy - 1 || y == cy)) gap = true;
                if (x == cx + 3 && (y == cy - 1 || y == cy)) gap = true;
                for (int z = kLdGroundZ; z <= 7; ++z) {
                    if (gap && z <= kLdGroundZ + 1) continue;
                    put_cell(g, sm, x, y, z, m.concrete);
                }
            }
        }
        for (int x = cx - 4; x <= cx + 4; ++x) {
            for (int z = kLdGroundZ; z <= 5; ++z)
                put_cell(g, sm, x, cy - 5, z, m.concrete);
            put_cell(g, sm, x, cy - 4, 6, m.concrete);
        }
    }
}

void ld_stamp_crawl(MacroGrid& g, SubField<CellType>& sm) {
    const LdMats& m = ld_mats();
    for (int x = 36; x <= 92; ++x) {
        for (int z = kLdGroundZ; z <= 7; ++z) {
            put_cell(g, sm, x, 47, z, m.concrete);
            put_cell(g, sm, x, 50, z, m.concrete);
        }
        for (int y = 48; y <= 49; ++y) {
            for (int z = 4; z <= 7; ++z)
                put_cell(g, sm, x, y, z, m.concrete);
        }
        if ((x & 1) == 0 && x >= 38 && x <= 90) {
            put_bits(g, sm, x, 48, kLdGroundZ, 0, ld_rect_mask(0, 7, 0, 1),
                     m.pipe_metal);
            put_bits(g, sm, x, 49, kLdGroundZ, 1, ld_rect_mask(0, 7, 6, 7),
                     m.pipe_metal);
        }
    }
}

void ld_stamp_s1(MacroGrid& g, SubField<CellType>& sm, const LdRect& s1) {
    const LdMats& m = ld_mats();
    for (int y = s1.y0 - 1; y <= s1.y1 + 1; ++y) {
        for (int x = s1.x0 - 1; x <= s1.x1 + 1; ++x) {
            const bool border = (x == s1.x0 - 1 || x == s1.x1 + 1 ||
                                 y == s1.y0 - 1 || y == s1.y1 + 1);
            if (!border) continue;
            const bool frontWest = (x == s1.x0 - 1 && y >= s1.y0 + 1 && y <= s1.y1 - 1);
            for (int z = kLdGroundZ; z <= 7; ++z) {
                if (frontWest && z == kLdGroundZ + 2) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kLdLeafX, m.glass);
                    continue;
                }
                if (frontWest && z <= kLdGroundZ + 1) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kLdLeafX, m.plaster);
                    continue;
                }
                put_cell(g, sm, x, y, z, m.plaster);
            }
        }
    }
}

void ld_stamp_s2(MacroGrid& g, SubField<CellType>& sm, const LaundryRect& s2) {
    const LdMats& m = ld_mats();
    const int midY = (s2.y0 + s2.y1) / 2;
    for (int y = s2.y0 - 1; y <= s2.y1 + 1; ++y) {
        for (int x = s2.x0 - 1; x <= s2.x1 + 1; ++x) {
            const bool border = (x == s2.x0 - 1 || x == s2.x1 + 1 ||
                                 y == s2.y0 - 1 || y == s2.y1 + 1);
            if (!border) continue;
            const bool rustFace =
                (x == s2.x0 - 1 && y >= midY - 1 && y <= midY + 1);
            for (int z = kLdGroundZ; z <= 7; ++z) {
                if (rustFace && z <= kLdGroundZ + 1) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kLdLeafX, m.rust);
                    continue;
                }
                if (rustFace && z == kLdGroundZ + 2) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kLdLeafX, m.glass);
                    continue;
                }
                put_cell(g, sm, x, y, z,
                         z <= kLdGroundZ + 1 ? m.asphalt : m.concrete);
            }
        }
    }
}

void ld_stamp_steam_chambers(MacroGrid& g, SubField<CellType>& sm) {
    const LdMats& m = ld_mats();
    for (int si = 0; si < 2; ++si) {
        const LdRect& r = kLdSteam[si];
        const int doorX = (si == 0) ? r.x1 + 1 : r.x0 - 1;
        for (int y = r.y0 - 1; y <= r.y1 + 1; ++y) {
            for (int x = r.x0 - 1; x <= r.x1 + 1; ++x) {
                const bool onW = (x == r.x0 - 1 || x == r.x1 + 1);
                const bool onS = (y == r.y0 - 1 || y == r.y1 + 1);
                if (!onW && !onS) continue;
                const bool door = (x == doorX && y >= 63 && y <= 64);
                for (int z = kLdLoftZ; z <= 24; ++z) {
                    if (door && z <= kLdLoftZ + 1) continue;
                    CellType mat = m.concrete;
                    if (!door && z >= 22 && z <= 23 &&
                        ((onW && (y & 3) == 1) || (onS && (x & 3) == 1)))
                        mat = m.glass;
                    put_cell(g, sm, x, y, z, mat);
                }
            }
        }
        for (int y = r.y0; y <= r.y1; ++y)
            for (int x = r.x0; x <= r.x1; ++x)
                put_cell(g, sm, x, y, 25, m.concrete);
    }
}

void ld_stamp_tanks(MacroGrid& g, SubField<CellType>& sm) {
    const LdMats& m = ld_mats();
    for (const LdRect& t : kLdTanks) {
        for (int y = t.y0; y <= t.y1; ++y) {
            for (int x = t.x0; x <= t.x1; ++x) {
                const bool edgeX = (x == t.x0 || x == t.x1);
                const bool edgeY = (y == t.y0 || y == t.y1);
                const bool corner = edgeX && edgeY;
                if (corner) {
                    for (int z = kLdLoftZ; z <= kLdLoftZ + 1; ++z)
                        put_cell(g, sm, x, y, z, m.asphalt);
                } else if (edgeX || edgeY) {
                    const std::uint64_t pm = edgeX ? kLdPaneX : kLdPaneY;
                    for (int z = kLdLoftZ; z <= kLdLoftZ + 1; ++z)
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, x, y, z, wz, pm, m.glass);
                } else {
                    put_cell(g, sm, x, y, kLdLoftZ + 1, m.glass);
                }
            }
        }
    }
}

void ld_stamp_towers(MacroGrid& g, SubField<CellType>& sm) {
    const LdMats& m = ld_mats();
    for (const LdTower& t : kLdTowers) {
        const int x0 = t.x0;
        const int y0 = t.y0;
        for (int z = kLdGroundZ; z <= 24; ++z) {
            put_cell(g, sm, x0, y0 - 1, z, (z & 3) == 0 ? m.rust : m.concrete);
            put_cell(g, sm, x0, y0 + 4, z, (z & 3) == 0 ? m.rust : m.concrete);
            put_cell(g, sm, x0 + 7, y0 - 1, z,
                     (z & 3) == 0 ? m.rust : m.concrete);
            put_cell(g, sm, x0 + 7, y0 + 4, z,
                     (z & 3) == 0 ? m.rust : m.concrete);
        }
        for (int f = 0; f < t.flights; ++f) {
            const int wz = kLdGroundZ + 2 * f;
            const bool goPosX = (f & 1) == 0;
            const int landX = goPosX ? x0 : (x0 + 6);
            if (f > 0) {
                for (int dy = 0; dy < 4; ++dy) {
                    for (int dx = 0; dx < 2; ++dx) {
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6,
                                 kLdAllBits, m.rust);
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7,
                                 kLdAllBits, m.tread);
                    }
                }
            }
            const int laneY = goPosX ? y0 : (y0 + 2);
            for (int tt = 0; tt < 32; ++tt) {
                const int topH = wz * kSubDim + kLdStepH[tt];
                const int cs = tt >> 3;
                const int inC = tt & 7;
                const int fx = goPosX ? (x0 + 2 + cs) : (x0 + 5 - cs);
                const int sx = goPosX ? inC : (7 - inC);
                std::uint64_t colMask = 0ull;
                for (int sy = 0; sy < kSubDim; ++sy)
                    colMask |= std::uint64_t{1} << (sy * kSubDim + sx);
                for (int dy = 0; dy < 2; ++dy) {
                    for (int d = 0; d < 2; ++d) {
                        const int h = topH - d;
                        if (h < 0) continue;
                        put_bits(g, sm, fx, laneY + dy, h >> 3, h & 7, colMask,
                                 d == 0 ? m.tread : m.rust);
                    }
                }
            }
        }
    }
}

void ld_stamp_collapsed_hall(MacroGrid& g, SubField<CellType>& sm, int hall) {
    const LdMats& m = ld_mats();
    const LdRect& r = kLdHalls[hall];
    for (int y = r.y0 + 1; y <= r.y0 + 6; ++y) {
        for (int x = r.x0 + 1; x <= r.x0 + 6; ++x) {
            const int d = (x - r.x0) + (y - r.y0);
            if (d > 8) continue;
            put_bits(g, sm, x, y, kLdGroundZ, 0, kLdAllBits, m.rubble);
            if (d <= 5) put_bits(g, sm, x, y, kLdGroundZ, 1, kLdAllBits, m.rubble);
        }
    }

    const LdRect& hero = kLdHalls[3];
    for (int x = hero.x0; x <= hero.x1; ++x) {
        put_bits(g, sm, x, 92, 2, 7, kLdAllBits, m.tread);
        const bool rib = (x == 93 || x == 96 || x == 99 || x == 102);
        if (rib) {
            for (int y = hero.y0; y <= hero.y1; ++y) {
                put_bits(g, sm, x, y, 7, 6, kLdAllBits, m.pipe_metal);
                put_bits(g, sm, x, y, 7, 7, kLdAllBits, m.concrete);
            }
        }
        put_bits(g, sm, x, hero.y0, 6, 4, ld_rect_mask(0, 7, 0, 2), m.pipe_metal);
        put_bits(g, sm, x, hero.y0, 6, 5, ld_rect_mask(0, 7, 0, 2), m.pipe_metal);
        put_bits(g, sm, x, hero.y1, 6, 4, ld_rect_mask(0, 7, 5, 7), m.pipe_metal);
        put_bits(g, sm, x, hero.y1, 6, 5, ld_rect_mask(0, 7, 5, 7), m.pipe_metal);
    }
    for (int y : {89, 92, 95, 98}) {
        for (int z = kLdGroundZ; z <= 7; ++z) {
            for (int wz = 0; wz < kSubDim; ++wz) {
                put_bits(g, sm, hero.x1, y, z, wz, ld_rect_mask(6, 7, 2, 5),
                         m.pipe_metal);
            }
        }
    }
}

inline constexpr std::uint8_t kLdHome = 0u;
inline constexpr std::uint8_t kLdTech = 1u;
inline constexpr int kLdAtoms = kLdDim * kSubDim;
inline constexpr int kLdHomeBlock = 3;
inline constexpr int kLdMobSector = 16;
inline constexpr int kLdMobTries = 24;
inline constexpr int kLdLiftClear = 8;
inline constexpr int kLdMobLevelCount = 6;
inline constexpr int kLdMobLevels[kLdMobLevelCount] = {
    1, kLdGroundZ, kLdDeckSlabZ, kLdDeckZ, kLdLoftSlabZ, kLdLoftZ,
};
inline constexpr int kLdAtomTries = 9;
inline constexpr int kLdAtomTry[kLdAtomTries][2] = {
    {4, 4}, {2, 2}, {6, 6}, {2, 6}, {6, 2}, {4, 2}, {4, 6}, {2, 4}, {6, 4},
};

struct LdPlanned {
    RoomBox box;
    std::uint8_t use;
};

RoomBox ld_box(int x, int y, int z, int sx, int sy, int sz) {
    RoomBox b;
    b.x = static_cast<std::uint8_t>(wrap_macro(x));
    b.y = static_cast<std::uint8_t>(wrap_macro(y));
    b.z = static_cast<std::uint8_t>(z);
    b.sx = static_cast<std::uint8_t>(sx);
    b.sy = static_cast<std::uint8_t>(sy);
    b.sz = static_cast<std::uint8_t>(sz);
    return b;
}


template <typename F>
void ld_room_plan(int number, std::uint32_t seed, F&& decl) {
    std::array<std::int16_t, kVerbCount> vWash{};
    vWash[kVerbStore] = 20;
    vWash[kVerbDrink] = 8;
    vWash[kVerbShelter] = 8;

    std::array<std::int16_t, kVerbCount> vDry{};
    vDry[kVerbShelter] = 24;
    vDry[kVerbStore] = 12;

    std::array<std::int16_t, kVerbCount> vShower{};
    vShower[kVerbShelter] = 16;
    vShower[kVerbToilet] = 10;
    vShower[kVerbSocial] = 6;

    std::array<std::int16_t, kVerbCount> vSteam{};
    vSteam[kVerbShelter] = 16;
    vSteam[kVerbSocial] = 6;

    std::array<std::int16_t, kVerbCount> vSan{};
    vSan[kVerbShelter] = 48;
    vSan[kVerbStore] = 20;
    vSan[kVerbDrink] = 10;
    vSan[kVerbToilet] = 14;

    std::array<std::int16_t, kVerbCount> vStash{};
    vStash[kVerbStore] = 24;

    std::array<std::int16_t, kVerbCount> vPost{};
    vPost[kVerbStore] = 20;
    vPost[kVerbEat] = 8;
    vPost[kVerbDrink] = 10;
    vPost[kVerbToilet] = 14;
    vPost[kVerbSleep] = 6;

    std::array<std::int16_t, kVerbCount> vCrawl{};
    vCrawl[kVerbStore] = 12;

    std::array<std::int16_t, kVerbCount> vDrain{};
    vDrain[kVerbStore] = 10;

    decl(ld_box(28, 28, kLdGroundZ, 11, 11, 4), 0u, vWash, kLdHome);
    decl(ld_box(92, 28, kLdGroundZ, 11, 11, 4), 0u, vWash, kLdHome);
    decl(ld_box(28, 92, kLdGroundZ, 11, 11, 4), 0u, vWash, kLdHome);
    decl(ld_box(92, 92, kLdGroundZ, 11, 11, 4), 0u, vWash, kLdHome);
    decl(ld_box(28, 28, kLdDeckZ, 10, 10, 3), 0u, vDry, kLdHome);
    decl(ld_box(51, 11, kLdGroundZ, 24, 6, 4), 0u, vShower, kLdHome);
    decl(ld_box(51, 110, kLdGroundZ, 24, 6, 4), 0u, vShower, kLdHome);
    decl(ld_box(45, 59, kLdLoftZ, 10, 10, 3), 0u, vSteam, kLdHome);
    decl(ld_box(73, 59, kLdLoftZ, 10, 10, 3), 0u, vSteam, kLdHome);
    decl(ld_box(13, 25, kLdGroundZ, 6, 6, 4), kRoomTagHermetic, vSan, kLdHome);
    decl(ld_box(70, 70, kLdGroundZ, 7, 7, 4), 0u, vPost, kLdHome);
    decl(ld_box(38, 48, kLdGroundZ, 54, 2, 1), 0u, vCrawl, kLdTech);
    decl(ld_box(61, 61, 1, 6, 6, 2), 0u, vDrain, kLdTech);

    const LdRect s1 = ld_pick_s1(number, seed);
    decl(ld_box(s1.x0, s1.y0, kLdGroundZ, s1.x1 - s1.x0 + 1, s1.y1 - s1.y0 + 1, 4), 0u,
         vStash, kLdHome);
    const LaundryRect s2 = ld_pick_s2(number, seed);
    decl(ld_box(s2.x0, s2.y0, kLdGroundZ, s2.x1 - s2.x0 + 1, s2.y1 - s2.y0 + 1, 4), 0u,
         vStash, kLdHome);
}

bool ld_atom_solid(const MacroGrid& g, const GravityFrame& f, const int (&p)[3],
                   int da, int db, int up) {
    int q[3] = {p[0], p[1], p[2]};
    q[f.tanA] += da;
    q[f.tanB] += db;
    q[f.axis] += up * f.upSign;
    const int x = wrapi(q[0], kLdAtoms);
    const int y = wrapi(q[1], kLdAtoms);
    const int z = wrapi(q[2], kLdAtoms);
    const SubMask& m = g.mask(x / kSubDim, y / kSubDim, z / kSubDim);
    const int bit = sub_bit(x % kSubDim, y % kSubDim, z % kSubDim);
    return ((m.words[bit / 64] >> (bit % 64)) & 1u) != 0u;
}

bool ld_slab_free(const MacroGrid& g, const GravityFrame& f, const int (&p)[3],
                  int up, int w) {
    for (int db = -w / 2; db <= w / 2; ++db)
        for (int da = -w / 2; da <= w / 2; ++da)
            if (ld_atom_solid(g, f, p, da, db, up)) return false;
    return true;
}

bool ld_supported(const MacroGrid& g, const GravityFrame& f, const int (&p)[3]) {
    for (int sb = -2; sb <= -1; ++sb)
        for (int sa = -2; sa <= -1; ++sa) {
            int solid = 0;
            for (int db = sb; db < sb + 4; ++db)
                for (int da = sa; da < sa + 4; ++da)
                    if (ld_atom_solid(g, f, p, da, db, -1)) ++solid;
            if (solid < 12) return false;
        }
    return true;
}

bool ld_atom_wet(const World& w, const int (&p)[3]) {
    const int x = wrapi(p[0], kLdAtoms);
    const int y = wrapi(p[1], kLdAtoms);
    const int z = wrapi(p[2], kLdAtoms);
    const std::size_t ci = macro_index(x / kSubDim, y / kSubDim, z / kSubDim);
    const SubField<CellType>* sm = w.cached_sub_material();
    CellType mat = kCellAir;
    if (sm != nullptr && sm->paged(ci))
        mat = sm->page(ci)[sub_bit(x % kSubDim, y % kSubDim, z % kSubDim)];
    else if (w.grid().masks()[ci].empty())
        mat = w.grid().types()[ci];
    return mat != kCellAir && material_phase(mat) == MatPhase::Liquid;
}

bool ld_find_foot(const World& w, const GravityFrame& f, int (&p)[3]) {
    for (int k = 0; k < kSubDim; ++k, p[f.axis] += f.upSign)
        if (!ld_atom_solid(w.grid(), f, p, 0, 0, 0) && ld_supported(w.grid(), f, p))
            return !ld_atom_wet(w, p);
    return false;
}

bool ld_home_fits(const MacroGrid& g, const GravityFrame& f, const int (&p)[3]) {
    for (int k = 0; k < kSubDim; ++k)
        if (!ld_slab_free(g, f, p, k, 4)) return false;
    return true;
}

std::uint16_t ld_mob_fit(const MacroGrid& g, const GravityFrame& f, const int (&p)[3]) {
    int bestW = 0;
    int bestH = 0;
    for (int w = 8; w >= 4; --w) {
        int h = 0;
        while (h < 16 && ld_slab_free(g, f, p, h, w)) ++h;
        if (h > bestH) {
            bestH = h;
            bestW = w;
        }
    }
    return bestH >= 4 ? spawn_fit(bestW, bestH) : 0u;
}

void ld_atom_cell(const int (&p)[3], int (&c)[3]) {
    for (int i = 0; i < 3; ++i) c[i] = wrapi(p[i], kLdAtoms) / kSubDim;
}

Place ld_place_at(const int (&p)[3]) {
    return place_of_atoms(wrapi(p[0], kLdAtoms), wrapi(p[1], kLdAtoms),
                          wrapi(p[2], kLdAtoms));
}

bool ld_box_holds(const RoomBox& b, const int (&c)[3]) {
    const int o[3] = {b.x, b.y, b.z};
    const int s[3] = {b.sx, b.sy, b.sz};
    for (int i = 0; i < 3; ++i)
        if (wrapi(c[i] - o[i], kLdDim) >= s[i]) return false;
    return true;
}

int ld_level_atom(const GravityFrame& f, int cell) {
    return f.upSign > 0 ? cell * kSubDim : cell * kSubDim + kSubDim - 1;
}

void ld_box_atom(const GravityFrame& f, const RoomBox& b, int ia, int ib, int k,
                 int (&p)[3]) {
    const int o[3] = {b.x, b.y, b.z};
    const int s[3] = {b.sx, b.sy, b.sz};
    p[f.tanA] = (o[f.tanA] + ia) * kSubDim + kLdAtomTry[k][0];
    p[f.tanB] = (o[f.tanB] + ib) * kSubDim + kLdAtomTry[k][1];
    p[f.axis] = ld_level_atom(f, f.upSign > 0 ? o[f.axis] : o[f.axis] + s[f.axis] - 1);
}

bool ld_far_from_lifts(const GravityFrame& f, const int (&c)[3]) {
    for (int node = 0; node < kFastHubsPerFloor; ++node) {
        std::uint8_t ca = 0;
        std::uint8_t cb = 0;
        fast_hub_cell(node, ca, cb);
        if (std::abs(wrap_delta(ca, c[f.tanA], kLdDim)) < kLdLiftClear &&
            std::abs(wrap_delta(cb, c[f.tanB], kLdDim)) < kLdLiftClear)
            return false;
    }
    return true;
}

bool ld_mob_point(const World& w, const GravityFrame& f,
                  const std::vector<LdPlanned>& plan, int (&p)[3], SpawnPoints& out) {
    if (!ld_find_foot(w, f, p)) return false;
    int c[3];
    ld_atom_cell(p, c);
    if (!ld_far_from_lifts(f, c)) return false;
    for (const LdPlanned& r : plan)
        if (r.use == kLdHome && ld_box_holds(r.box, c)) return false;
    const std::uint16_t fit = ld_mob_fit(w.grid(), f, p);
    return fit != 0u && spawn_point(out, ld_place_at(p), SpawnWho::Mob, fit);
}

std::uint32_t ld_home_points(const World& w, const GravityFrame& f, const RoomBox& b,
                             std::uint32_t salt, SpawnPoints& out) {
    const int s[3] = {b.sx, b.sy, b.sz};
    const int na = s[f.tanA];
    const int nb = s[f.tanB];
    std::uint32_t placed = 0u;
    for (int ba = 0; ba < na; ba += kLdHomeBlock) {
        for (int bb = 0; bb < nb; bb += kLdHomeBlock) {
            const int wa = na - ba < kLdHomeBlock ? na - ba : kLdHomeBlock;
            const int wb = nb - bb < kLdHomeBlock ? nb - bb : kLdHomeBlock;
            const int cells = wa * wb;
            const int start = static_cast<int>(
                hash3(salt, static_cast<std::uint32_t>(ba),
                      static_cast<std::uint32_t>(bb)) %
                static_cast<std::uint32_t>(cells));
            bool done = false;
            for (int n = 0; n < cells && !done; ++n) {
                const int c = (start + n) % cells;
                for (int k = 0; k < kLdAtomTries && !done; ++k) {
                    int p[3];
                    ld_box_atom(f, b, ba + c % wa, bb + c / wa, k, p);
                    if (!ld_find_foot(w, f, p) || !ld_home_fits(w.grid(), f, p)) continue;
                    int cell[3];
                    ld_atom_cell(p, cell);
                    if (!ld_box_holds(b, cell)) continue;
                    done = true;
                    if (spawn_point(out, ld_place_at(p), SpawnWho::Resident)) ++placed;
                }
            }
        }
    }
    return placed;
}

std::uint32_t ld_tech_point(const World& w, const GravityFrame& f,
                            const std::vector<LdPlanned>& plan, const RoomBox& b,
                            std::uint32_t salt, SpawnPoints& out) {
    const int s[3] = {b.sx, b.sy, b.sz};
    const int na = s[f.tanA];
    const int cells = na * s[f.tanB];
    const int start = static_cast<int>(salt % static_cast<std::uint32_t>(cells));
    for (int n = 0; n < cells; ++n) {
        const int c = (start + n) % cells;
        for (int k = 0; k < kLdAtomTries; ++k) {
            int p[3];
            ld_box_atom(f, b, c % na, c / na, k, p);
            if (ld_mob_point(w, f, plan, p, out)) return 1u;
        }
    }
    return 0u;
}

std::uint32_t ld_sector_points(const World& w, const GravityFrame& f,
                               const std::vector<LdPlanned>& plan, std::uint32_t salt,
                               SpawnPoints& out) {
    std::uint32_t placed = 0u;
    for (int sb = 0; sb < kLdDim; sb += kLdMobSector) {
        for (int sa = 0; sa < kLdDim; sa += kLdMobSector) {
            for (int t = 0; t < kLdMobTries; ++t) {
                const std::uint32_t h =
                    hash3(salt, static_cast<std::uint32_t>(sb * kLdDim + sa),
                          static_cast<std::uint32_t>(t));
                const int k = static_cast<int>((h >> 16) % kLdAtomTries);
                int p[3];
                p[f.tanA] = (sa + static_cast<int>(h % kLdMobSector)) * kSubDim +
                            kLdAtomTry[k][0];
                p[f.tanB] = (sb + static_cast<int>((h >> 8) % kLdMobSector)) * kSubDim +
                            kLdAtomTry[k][1];
                p[f.axis] = ld_level_atom(f, kLdMobLevels[(h >> 24) % kLdMobLevelCount]);
                if (ld_mob_point(w, f, plan, p, out)) {
                    ++placed;
                    break;
                }
            }
        }
    }
    return placed;
}

}

LaundryRect laundry_s2_rect(int number, std::uint32_t seed) {
    return ld_pick_s2(number, seed);
}

void laundry_declare_rules(World& world, int, std::uint32_t) {
    world.gravity().regime = kLaundryGravity;
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
}

void laundry_apply_rules(World& world, int number, std::uint32_t seed) {
    const LdMats& m = ld_mats();
    const MacroGrid& g = world.grid();
    const std::uint32_t h =
        hash3(static_cast<std::uint32_t>(number), seed, 0x1AA7u);

    for (int y = 54; y <= 73; ++y) {
        for (int x = 54; x <= 73; ++x) {
            const bool inCross =
                (x >= 60 && x <= 67) || (y >= 60 && y <= 67);
            if (!inCross || ld_in_ramp(x, y)) continue;
            if (!g.mask(x, y, 1).empty()) continue;
            for (int sz = 0; sz < 3; ++sz)
                for (int sy = 0; sy < kSubDim; ++sy)
                    for (int sx = 0; sx < kSubDim; ++sx)
                        put_atom(world, x, y, 1, sx, sy, sz, m.water);
        }
    }

    for (const LdRect& r : kLdShowers) {
        const int ty = ld_trench_y(r);
        for (int x = r.x0 + 2; x <= r.x1 - 2; ++x) {
            for (int sx = 0; sx < kSubDim; ++sx)
                for (int sy = 0; sy < kSubDim; ++sy)
                    for (int sz = 6; sz < kSubDim; ++sz)
                        put_atom(world, x, ty, 2, sx, sy, sz, m.water);
        }
    }

    for (const LdRect& s : kLdSteam) {
        const int cx = (s.x0 + s.x1) / 2;
        const int cy = (s.y0 + s.y1) / 2;
        for (int y = cy - 1; y <= cy + 2; ++y) {
            for (int x = cx - 1; x <= cx + 2; ++x) {
                for (int sz = 5; sz < kSubDim; ++sz)
                    for (int sy = 0; sy < kSubDim; ++sy)
                        for (int sx = 0; sx < kSubDim; ++sx)
                            put_atom(world, x, y, kLdLoftZ + 3, sx, sy, sz,
                                     m.smoke);
            }
        }
    }

    for (int ti = 0; ti < 2; ++ti) {
        const LdRect& t = kLdTanks[ti];
        const bool soured = ((h >> ti) & 1u) != 0u;
        const CellType fill = soured ? m.acid : m.water;
        for (int y = t.y0 + 1; y <= t.y1 - 1; ++y) {
            for (int x = t.x0 + 1; x <= t.x1 - 1; ++x) {
                for (int sz = 0; sz < 4; ++sz)
                    for (int sy = 0; sy < kSubDim; ++sy)
                        for (int sx = 0; sx < kSubDim; ++sx)
                            put_atom(world, x, y, kLdLoftZ, sx, sy, sz, fill);
            }
        }
    }
}

void generate_laundry_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kLdDim; ++z)
        for (int y = 0; y < kLdDim; ++y)
            for (int x = 0; x < kLdDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    const LdRect s1 = ld_pick_s1(number, seed);
    const LaundryRect s2 = ld_pick_s2(number, seed);
    sm.reserve_pages(240000);
    ld_stamp_base_strata(g, sm, s2);
    ld_stamp_ceiling(g, sm);
    ld_stamp_halls(g, sm);
    ld_stamp_showers(g, sm);
    ld_stamp_service_rooms(g, sm);
    ld_stamp_channel_exits(g, sm);
    ld_stamp_hubs(g, sm);
    ld_stamp_crawl(g, sm);
    ld_stamp_s1(g, sm, s1);
    ld_stamp_s2(g, sm, s2);
    ld_stamp_steam_chambers(g, sm);
    ld_stamp_tanks(g, sm);
    ld_stamp_decks(g, sm, number, seed);
    ld_stamp_loft(g, sm);
    ld_stamp_towers(g, sm);
    ld_stamp_collapsed_hall(g, sm, ld_pick_collapsed(number, seed));
}

std::uint32_t laundry_doorways(int, std::uint32_t, std::vector<Doorway>& out) {
    out.clear();
    SubMask leafX;
    SubMask leafY;
    for (int wz = 0; wz < kSubDim; ++wz) {
        leafX.words[wz] = kLdLeafX;
        leafY.words[wz] = kLdLeafY;
    }
    const auto push = [&](int x, int y, int z, std::uint8_t axis) {
        Doorway d;
        d.cx = static_cast<std::uint8_t>(wrap_macro(x));
        d.cy = static_cast<std::uint8_t>(wrap_macro(y));
        d.cz = static_cast<std::uint8_t>(z);
        d.h = 2u;
        d.axis = axis;
        d.leaf = (axis == 0u) ? leafX : leafY;
        out.push_back(d);
    };

    for (const LdRect& r : kLdHalls) {
        push(r.x1 + 1, r.y0 + 6, kLdGroundZ, 0u);
        push(r.x0 - 1, r.y1 - 6, kLdGroundZ, 0u);
        push(r.x0 + 6, r.y1 + 1, kLdGroundZ, 1u);
        push(r.x1 - 6, r.y0 - 1, kLdGroundZ, 1u);
    }
    for (const auto& h : kLdHubXY) {
        push(h[0] - 1, h[1] - 3, kLdGroundZ, 1u);
        push(h[0], h[1] + 3, kLdGroundZ, 1u);
        push(h[0] - 3, h[1] - 1, kLdGroundZ, 0u);
        push(h[0] + 3, h[1], kLdGroundZ, 0u);
    }
    for (int si = 0; si < 2; ++si) {
        const LdRect& r = kLdSteam[si];
        push((si == 0) ? r.x1 + 1 : r.x0 - 1, 63, kLdLoftZ, 0u);
        push((si == 0) ? r.x1 + 1 : r.x0 - 1, 64, kLdLoftZ, 0u);
    }
    push(61, 18, kLdGroundZ, 1u);
    push(61, 109, kLdGroundZ, 1u);
    push(19, 27, kLdGroundZ, 0u);
    push(69, 73, kLdGroundZ, 0u);
    push(36, 48, kLdGroundZ, 0u);
    push(92, 49, kLdGroundZ, 0u);

    return static_cast<std::uint32_t>(out.size());
}

std::uint32_t laundry_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t count = 0u;
    std::uint32_t idx = 0u;
    ld_room_plan(number, seed,
                 [&](const RoomBox& b, std::uint16_t tags,
                     const std::array<std::int16_t, kVerbCount>& v, std::uint8_t) {
                     const std::uint16_t owner =
                         floor_room_owner(seed, number, idx++, tags);
                     if (room_declare(out, &b, 1, tags, owner, v.data()) != kNoRoom)
                         ++count;
                 });
    return count;
}

std::uint32_t laundry_points(const World& world, int number, std::uint32_t seed,
                             SpawnPoints& out) {
    const GravityFrame f = regime_frame(kLaundryGravity);
    std::vector<LdPlanned> plan;
    ld_room_plan(number, seed,
                 [&](const RoomBox& b, std::uint16_t,
                     const std::array<std::int16_t, kVerbCount>&, std::uint8_t use) {
                     plan.push_back(LdPlanned{b, use});
                 });
    const std::uint32_t salt = hash2(seed, static_cast<std::uint32_t>(number));
    std::uint32_t placed = 0u;
    for (std::size_t i = 0; i < plan.size(); ++i) {
        const std::uint32_t rs = hash2(salt, static_cast<std::uint32_t>(i));
        placed += plan[i].use == kLdHome
                      ? ld_home_points(world, f, plan[i].box, rs, out)
                      : ld_tech_point(world, f, plan, plan[i].box, rs, out);
    }
    return placed + ld_sector_points(world, f, plan, salt, out);
}

}
