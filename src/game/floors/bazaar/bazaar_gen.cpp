#include "game/floors/bazaar/bazaar.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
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

inline constexpr int kBazDim = kMacroDim;
inline constexpr int kBazTierCount = 5;
inline constexpr int kBazTierWalkZ[kBazTierCount] = {3, 8, 13, 18, 23};
inline constexpr int kBazVaultZ = 31;
inline constexpr int kBazRoofCapZ = 34;

inline constexpr std::uint64_t kBazAllBits = ~std::uint64_t{0};

inline constexpr std::uint64_t baz_rect_mask(int x0, int x1, int y0, int y1) {
    std::uint64_t m = 0ull;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            m |= std::uint64_t{1} << (y * kSubDim + x);
    return m;
}

inline constexpr std::uint64_t kBazPost2x2 = baz_rect_mask(3, 4, 3, 4);
inline constexpr std::uint64_t kBazPost4x4 = baz_rect_mask(2, 5, 2, 5);
inline constexpr std::uint64_t kBazWallW1 = baz_rect_mask(0, 0, 0, 7);
inline constexpr std::uint64_t kBazWallE1 = baz_rect_mask(7, 7, 0, 7);
inline constexpr std::uint64_t kBazWallS1 = baz_rect_mask(0, 7, 0, 0);
inline constexpr std::uint64_t kBazWallN1 = baz_rect_mask(0, 7, 7, 7);
inline constexpr std::uint64_t kBazWireX = baz_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kBazWireY = baz_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kBazLeafX = baz_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kBazLeafY = baz_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kBazVentSlit =
    baz_rect_mask(0, 0, 1, 2) | baz_rect_mask(0, 0, 5, 6);

struct BazMats {
    CellType concrete;
    CellType dirty_concrete;
    CellType asphalt;
    CellType terrazzo;
    CellType brick;
    CellType wood;
    CellType painted_wood;
    CellType burlap;
    CellType asbestos_slate;
    CellType shop_shutter;
    CellType tread;
    CellType pipe_metal;
    CellType rubber;
    CellType tin;
    CellType rust;
    CellType plaster;
    CellType glass;
    CellType rubble;
    CellType water;
};

const BazMats& baz_mats() {
    static const BazMats m{
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("asphalt"),
        material_row("terrazzo"),
        material_row("brick"),
        material_row("wood"),
        material_row("painted_wood"),
        material_row("burlap"),
        material_row("asbestos_slate"),
        material_row("shop_shutter"),
        material_row("tread"),
        material_row("pipe_metal"),
        material_row("rubber"),
        material_row("tin"),
        material_row("rust"),
        material_row("plaster"),
        material_row("glass"),
        material_row("rubble"),
        material_row("water"),
    };
    return m;
}

struct BazRect {
    int x0, y0, x1, y1;
};

inline bool baz_in_rect(int x, int y, const BazRect& r) {
    return x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1;
}

struct BazWell {
    BazRect outer;
    BazRect pit;
};

inline constexpr BazWell kBazWells[2] = {
    {{26, 26, 66, 66}, {38, 38, 54, 54}},
    {{86, 86, 122, 122}, {96, 96, 112, 112}},
};

inline constexpr BazRect kBazSecretS1Cands[3] = {
    {28, 56, 35, 62},
    {100, 4, 107, 10},
    {57, 28, 64, 34},
};

inline BazRect baz_pick_s1(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0xB451u) % 3u;
    return kBazSecretS1Cands[ix];
}

inline bool baz_in_ramp_gap(int x, int y, const BazWell& w, int side) {
    if (side == 0)
        return x >= w.pit.x0 && x <= w.pit.x0 + 9 && y >= w.pit.y0 - 2 &&
               y <= w.pit.y0 - 1;
    if (side == 1)
        return x >= w.pit.x1 + 1 && x <= w.pit.x1 + 2 && y >= w.pit.y0 &&
               y <= w.pit.y0 + 9;
    if (side == 2)
        return x >= w.pit.x1 - 9 && x <= w.pit.x1 && y >= w.pit.y1 + 1 &&
               y <= w.pit.y1 + 2;
    return x >= w.pit.x0 - 2 && x <= w.pit.x0 - 1 && y >= w.pit.y1 - 9 &&
           y <= w.pit.y1;
}

inline void baz_pick_ramp_sides(int wi, std::uint32_t seed, int out[5]) {
    out[0] = 0;
    for (int ti = 1; ti < kBazTierCount; ++ti) {
        const std::uint32_t rh =
            hash3(static_cast<std::uint32_t>(wi * 131 + ti * 17), seed, 0xB4F6u);
        const int step = 1 + static_cast<int>((rh >> (ti * 2)) % 3u);
        out[ti] = (out[ti - 1] + step) % 4;
    }
}

inline constexpr BazRect kBazWorkshopA{64, 74, 74, 84};
inline constexpr BazRect kBazWorkshopB{96, 18, 108, 30};
inline constexpr BazRect kBazBackroomS1{24, 6, 32, 12};
inline constexpr BazRect kBazCageS2{86, 48, 94, 56};

struct BazHubInfo {
    int cx;
    int cy;
    BazRect shelter;
    int doorX;
    int doorY;
    std::uint8_t doorAxis;
};

inline constexpr BazHubInfo kBazHubs[4] = {
    {16, 16, {4, 12, 9, 20}, 9, 16, 0u},
    {80, 16, {68, 12, 73, 20}, 73, 16, 0u},
    {16, 80, {4, 76, 9, 84}, 9, 80, 0u},
    {80, 80, {76, 68, 84, 73}, 80, 73, 1u},
};

inline bool baz_in_any_pit(int x, int y) {
    for (const BazWell& w : kBazWells)
        if (baz_in_rect(x, y, w.pit)) return true;
    return false;
}

inline bool baz_in_any_well(int x, int y) {
    for (const BazWell& w : kBazWells)
        if (baz_in_rect(x, y, w.outer)) return true;
    return false;
}

inline bool baz_is_hub_plaza(int x, int y) {
    for (const BazHubInfo& h : kBazHubs) {
        if (x >= h.cx - 6 && x <= h.cx + 6 && y >= h.cy - 6 && y <= h.cy + 6)
            return true;
    }
    return false;
}

inline bool baz_is_alley(int x, int y) {
    if (x >= 14 && x <= 18) return true;
    if (x >= 78 && x <= 82) return true;
    if (y >= 14 && y <= 18) return true;
    if (y >= 78 && y <= 82) return true;
    if (y >= 88 && y <= 92 && x >= 84 && x <= 116) return true;
    return false;
}

void baz_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm) {
    const BazMats& m = baz_mats();
    for (int y = 0; y < kBazDim; ++y) {
        for (int x = 0; x < kBazDim; ++x) {
            put_cell(g, sm, x, y, 0, m.concrete);

            if (baz_in_any_pit(x, y)) {
                put_bits(g, sm, x, y, 0, 7, kBazAllBits, m.asphalt);
                for (const BazWell& w : kBazWells) {
                    const int my = (w.pit.y0 + w.pit.y1) / 2;
                    if (y >= my && y <= my + 1) {
                        if (x == w.pit.x0) {
                            for (int wz = 0; wz <= 3; ++wz)
                                put_bits(g, sm, x, y, 1, wz,
                                         baz_rect_mask(0, 3, 0, 7),
                                         wz == 3 ? m.tread : m.concrete);
                            for (int wz = 0; wz <= 7; ++wz)
                                put_bits(g, sm, x, y, 1, wz,
                                         baz_rect_mask(0, 1, 0, 7),
                                         wz == 7 ? m.tread : m.concrete);
                        } else if (x == w.pit.x0 + 1) {
                            for (int wz = 0; wz <= 1; ++wz)
                                put_bits(g, sm, x, y, 1, wz,
                                         baz_rect_mask(0, 3, 0, 7),
                                         wz == 1 ? m.tread : m.concrete);
                        } else if (x == w.pit.x1) {
                            for (int wz = 0; wz <= 3; ++wz)
                                put_bits(g, sm, x, y, 1, wz,
                                         baz_rect_mask(4, 7, 0, 7),
                                         wz == 3 ? m.tread : m.concrete);
                            for (int wz = 0; wz <= 7; ++wz)
                                put_bits(g, sm, x, y, 1, wz,
                                         baz_rect_mask(6, 7, 0, 7),
                                         wz == 7 ? m.tread : m.concrete);
                        } else if (x == w.pit.x1 - 1) {
                            for (int wz = 0; wz <= 1; ++wz)
                                put_bits(g, sm, x, y, 1, wz,
                                         baz_rect_mask(4, 7, 0, 7),
                                         wz == 1 ? m.tread : m.concrete);
                        }
                    }
                }
                continue;
            }

            put_cell(g, sm, x, y, 1, m.dirty_concrete);
            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kBazAllBits, m.concrete);

            CellType surf = m.asphalt;
            if (baz_is_hub_plaza(x, y)) {
                surf = ((x + y) & 1) == 0 ? m.terrazzo : m.asphalt;
            } else if (baz_in_any_well(x, y)) {
                surf = ((x ^ y) & 1) == 0 ? m.wood : m.painted_wood;
            } else if (baz_in_rect(x, y, kBazWorkshopA) ||
                       baz_in_rect(x, y, kBazWorkshopB)) {
                surf = m.dirty_concrete;
            } else if (baz_is_alley(x, y)) {
                surf = ((x + y) & 3) == 0 ? m.tread : m.asphalt;
            } else {
                surf = ((x + y) & 1) == 0 ? m.wood : m.asphalt;
            }
            put_bits(g, sm, x, y, 2, 7, kBazAllBits, surf);
        }
    }
}

void baz_stamp_vault_roof(MacroGrid& g, SubField<CellType>& sm) {
    const BazMats& m = baz_mats();
    for (int y = 0; y < kBazDim; ++y) {
        for (int x = 0; x < kBazDim; ++x) {
            const bool rib = ((x % 10) == 0 || (y % 10) == 0);
            if (rib) {
                put_cell(g, sm, x, y, kBazVaultZ - 1, m.dirty_concrete);
                put_cell(g, sm, x, y, kBazVaultZ, m.concrete);
            } else {
                put_bits(g, sm, x, y, kBazVaultZ, 0, kBazAllBits,
                         m.asbestos_slate);
                for (int wz = 1; wz < kSubDim; ++wz)
                    put_bits(g, sm, x, y, kBazVaultZ, wz, kBazAllBits,
                             m.concrete);
            }
            for (int z = kBazVaultZ + 1; z <= kBazRoofCapZ; ++z)
                put_cell(g, sm, x, y, z, m.concrete);
        }
    }
}

void baz_stamp_ramp_run(MacroGrid& g, SubField<CellType>& sm, int x0, int y0,
                        int dx, int dy, int baseZ, int cells, CellType mat) {
    const BazMats& m = baz_mats();
    const int totalSubSteps = cells * kSubDim;
    const int riseSub = 5 * kSubDim;
    for (int s = 0; s < totalSubSteps; ++s) {
        const int h = (s * riseSub) / totalSubSteps;
        const int cellStep = s >> 3;
        const int inCell = s & 7;
        const int cx = x0 + dx * cellStep;
        const int cy = y0 + dy * cellStep;
        const int sx = (dx > 0) ? inCell : ((dx < 0) ? (7 - inCell) : 0);
        const int sy = (dy > 0) ? inCell : ((dy < 0) ? (7 - inCell) : 0);

        std::uint64_t strip = 0ull;
        if (dx != 0) {
            for (int ty = 0; ty < kSubDim; ++ty)
                strip |= std::uint64_t{1} << (ty * kSubDim + sx);
        } else {
            for (int tx = 0; tx < kSubDim; ++tx)
                strip |= std::uint64_t{1} << (sy * kSubDim + tx);
        }
        for (int w = 0; w < 2; ++w) {
            const int px = cx + (dy != 0 ? w : 0);
            const int py = cy + (dx != 0 ? w : 0);
            const int topH = baseZ * kSubDim + h;
            for (int d = 0; d < 2; ++d) {
                const int hz = topH - d;
                if (hz < 0) continue;
                put_bits(g, sm, px, py, hz >> 3, hz & 7, strip,
                         d == 0 ? mat : m.painted_wood);
            }
        }
    }
}

void baz_stamp_shanghai_wells(MacroGrid& g, SubField<CellType>& sm,
                              std::uint32_t seed) {
    const BazMats& m = baz_mats();

    for (int wi = 0; wi < 2; ++wi) {
        const BazWell& w = kBazWells[wi];
        int rampSide[kBazTierCount] = {0, 0, 0, 0, 0};
        baz_pick_ramp_sides(wi, seed, rampSide);

        for (int ti = 1; ti < kBazTierCount; ++ti) {
            const int walkZ = kBazTierWalkZ[ti];
            const int slabZ = walkZ - 1;
            const int indent = (ti & 1);
            const int innerX0 = w.pit.x0 - 2 + indent;
            const int innerX1 = w.pit.x1 + 2 - indent;
            const int innerY0 = w.pit.y0 - 2 + indent;
            const int innerY1 = w.pit.y1 + 2 - indent;

            for (int y = w.outer.y0; y <= w.outer.y1; ++y) {
                for (int x = w.outer.x0; x <= w.outer.x1; ++x) {
                    if (x > innerX0 && x < innerX1 && y > innerY0 &&
                        y < innerY1)
                        continue;

                    const bool isRampGap =
                        baz_in_ramp_gap(x, y, w, rampSide[ti]) ||
                        baz_in_ramp_gap(x, y, w, (rampSide[ti] + 2) % 4);
                    if (isRampGap) continue;

                    const bool fragileEdge =
                        (x == innerX0 || x == innerX1 || y == innerY0 ||
                         y == innerY1);
                    if (fragileEdge) {
                        put_bits(g, sm, x, y, slabZ, 7, kBazAllBits, m.wood);
                    } else {
                        put_bits(g, sm, x, y, slabZ, 6, kBazAllBits,
                                 m.painted_wood);
                        put_bits(g, sm, x, y, slabZ, 7, kBazAllBits,
                                 ((x + y) & 1) == 0 ? m.wood : m.tread);
                    }

                    if (fragileEdge && ((x + y) % 5) != 0) {
                        const std::uint64_t rm =
                            (x == innerX0)
                                ? kBazWallE1
                                : ((x == innerX1)
                                       ? kBazWallW1
                                       : ((y == innerY0) ? kBazWallN1
                                                         : kBazWallS1));
                        for (int rz = 0; rz < 4; ++rz)
                            put_bits(g, sm, x, y, walkZ, rz, rm,
                                     rz == 3 ? m.wood : m.painted_wood);
                    }
                }
            }
        }

        for (int ti = 1; ti < kBazTierCount; ++ti) {
            const int baseZ = kBazTierWalkZ[ti - 1];
            for (int pair = 0; pair < 2; ++pair) {
                const int side = (rampSide[ti] + pair * 2) % 4;
                int rx = 0, ry = 0, dx = 0, dy = 0;
                if (side == 0) {
                    rx = w.pit.x0;
                    ry = w.pit.y0 - 2;
                    dx = +1;
                } else if (side == 1) {
                    rx = w.pit.x1 + 1;
                    ry = w.pit.y0;
                    dy = +1;
                } else if (side == 2) {
                    rx = w.pit.x1;
                    ry = w.pit.y1 + 1;
                    dx = -1;
                } else {
                    rx = w.pit.x0 - 2;
                    ry = w.pit.y1;
                    dy = -1;
                }
                baz_stamp_ramp_run(g, sm, rx, ry, dx, dy, baseZ, 10,
                                   pair == 0 ? m.wood : m.tread);
            }
        }

        for (int ti = 1; ti < kBazTierCount; ++ti) {
            const int bz = kBazTierWalkZ[ti] - 1;
            const bool alongX = ((ti & 1) == 1);
            const int midX = (w.pit.x0 + w.pit.x1) / 2 + ((ti == 3) ? 2 : -2);
            const int midY = (w.pit.y0 + w.pit.y1) / 2 + ((ti == 2) ? 2 : -2);
            if (alongX) {
                for (int x = w.pit.x0 - 1; x <= w.pit.x1 + 1; ++x) {
                    put_bits(g, sm, x, midY, bz, 7, kBazAllBits, m.wood);
                    put_bits(g, sm, x, midY + 1, bz, 7, kBazAllBits,
                             m.painted_wood);
                }
            } else {
                for (int y = w.pit.y0 - 1; y <= w.pit.y1 + 1; ++y) {
                    put_bits(g, sm, midX, y, bz, 7, kBazAllBits, m.wood);
                    put_bits(g, sm, midX + 1, y, bz, 7, kBazAllBits,
                             m.painted_wood);
                }
            }
        }

        const int stiltXs[4] = {w.outer.x0 + 2, w.pit.x0 - 2, w.pit.x1 + 2,
                                w.outer.x1 - 2};
        const int stiltYs[4] = {w.outer.y0 + 2, w.pit.y0 - 2, w.pit.y1 + 2,
                                w.outer.y1 - 2};
        for (int sy : stiltYs) {
            for (int sx : stiltXs) {
                for (int z = 3; z <= 27; ++z)
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, sx, sy, z, wz, kBazPost4x4,
                                 (z & 3) == 0 ? m.rust : m.wood);
            }
        }

        for (int ti = 0; ti < kBazTierCount; ++ti) {
            const int wz0 = kBazTierWalkZ[ti];
            for (int side = 0; side < 4; ++side) {
                for (int slot = 0; slot < 4; ++slot) {
                    const std::uint32_t h =
                        hash3(static_cast<std::uint32_t>(wi * 97 + ti * 23),
                              static_cast<std::uint32_t>(side * 17 + slot * 7),
                              seed);
                    const int jitter = static_cast<int>(h & 1u);
                    const int stallH = 2 + static_cast<int>((h >> 1) & 1u);
                    const CellType wallMat =
                        ((h & 4u) == 0u)
                            ? m.plaster
                            : (((h & 8u) == 0u) ? m.shop_shutter
                                                : m.painted_wood);
                    const CellType roofMat =
                        ((h & 16u) == 0u) ? m.burlap : m.asbestos_slate;
                    const bool hasGlassCase = ((h >> 3) & 1u) != 0u;
                    const bool hasRustGrate = ((h >> 6) & 3u) == 0u;

                    int sx0 = 0, sy0 = 0;
                    if (side == 0) {
                        sx0 = w.outer.x0 + 4 + slot * 8 + jitter;
                        sy0 = w.outer.y0 + 1;
                    } else if (side == 1) {
                        sx0 = w.outer.x0 + 4 + slot * 8 + jitter;
                        sy0 = w.outer.y1 - 4;
                    } else if (side == 2) {
                        sx0 = w.outer.x0 + 1;
                        sy0 = w.outer.y0 + 4 + slot * 8 + jitter;
                    } else {
                        sx0 = w.outer.x1 - 4;
                        sy0 = w.outer.y0 + 4 + slot * 8 + jitter;
                    }
                    if (sx0 + 4 >= w.outer.x1 || sy0 + 4 >= w.outer.y1)
                        continue;
                    if (ti == 0 && (baz_in_rect(sx0, sy0, kBazSecretS1Cands[0]) ||
                                    baz_in_rect(sx0, sy0, kBazSecretS1Cands[1]) ||
                                    baz_in_rect(sx0, sy0, kBazSecretS1Cands[2])))
                        continue;

                    for (int dy = 0; dy <= 3; ++dy) {
                        for (int dx = 0; dx <= 3; ++dx) {
                            const int cx = sx0 + dx;
                            const int cy = sy0 + dy;
                            const bool back =
                                (side == 0 && dy == 0) ||
                                (side == 1 && dy == 3) ||
                                (side == 2 && dx == 0) ||
                                (side == 3 && dx == 3);
                            const bool sideW =
                                ((side <= 1) && (dx == 0 || dx == 3)) ||
                                ((side >= 2) && (dy == 0 || dy == 3));
                            const bool counter =
                                (side == 0 && dy == 3) ||
                                (side == 1 && dy == 0) ||
                                (side == 2 && dx == 3) ||
                                (side == 3 && dx == 0);
                            if (back || sideW) {
                                const CellType panelMat =
                                    back ? (((slot & 1) == 0) ? m.plaster : m.rust)
                                         : wallMat;
                                for (int dz = 0; dz < stallH; ++dz) {
                                    const std::uint64_t wm =
                                        (dx == 0)
                                            ? kBazWallW1
                                            : ((dx == 3)
                                                   ? kBazWallE1
                                                   : ((dy == 0) ? kBazWallS1
                                                                : kBazWallN1));
                                    for (int wz = 0; wz < kSubDim; ++wz) {
                                        const bool slit =
                                            back && dz == 1 && (wz == 2 || wz == 3);
                                        put_bits(g, sm, cx, cy, wz0 + dz, wz, wm,
                                                 slit ? m.glass : panelMat);
                                    }
                                }
                            } else if (counter) {
                                const bool shuttered =
                                    (((h >> 5) & 3u) ==
                                     static_cast<std::uint32_t>(slot));
                                if (shuttered || hasRustGrate) {
                                    for (int dz = 0; dz < 2; ++dz) {
                                        const std::uint64_t smask =
                                            (side == 0)
                                                ? kBazWallN1
                                                : ((side == 1)
                                                       ? kBazWallS1
                                                       : ((side == 2)
                                                              ? kBazWallE1
                                                              : kBazWallW1));
                                        for (int wz = 0; wz < kSubDim; ++wz)
                                            put_bits(g, sm, cx, cy, wz0 + dz,
                                                     wz, smask,
                                                     hasRustGrate ? m.rust
                                                                  : m.shop_shutter);
                                    }
                                } else {
                                    for (int wz = 0; wz < 4; ++wz)
                                        put_bits(g, sm, cx, cy, wz0, wz,
                                                 baz_rect_mask(1, 6, 1, 6),
                                                 m.painted_wood);
                                    if (hasGlassCase) {
                                        for (int wz = 4; wz < 7; ++wz)
                                            put_bits(g, sm, cx, cy, wz0, wz,
                                                     baz_rect_mask(2, 5, 2, 5),
                                                     m.glass);
                                    }
                                }
                            }
                            put_bits(g, sm, cx, cy, wz0 + stallH, 0,
                                     kBazAllBits, roofMat);
                            put_bits(g, sm, cx, cy, wz0 + stallH, 1,
                                     kBazAllBits, roofMat);
                        }
                    }
                }
            }
        }

        for (int ti = 1; ti < kBazTierCount; ++ti) {
            const int wireZ = kBazTierWalkZ[ti] + 3;
            const int midX = (w.pit.x0 + w.pit.x1) / 2;
            const int midY = (w.pit.y0 + w.pit.y1) / 2;
            for (int x = w.pit.x0 - 2; x <= w.pit.x1 + 2; ++x) {
                const int sag = (x >= midX - 4 && x <= midX + 4) ? -1 : 0;
                put_bits(g, sm, x, midY, wireZ + sag, 4, kBazWireX, m.rubber);
            }
            for (int y = w.pit.y0 - 2; y <= w.pit.y1 + 2; ++y) {
                const int sag = (y >= midY - 4 && y <= midY + 4) ? -1 : 0;
                put_bits(g, sm, midX, y, wireZ + sag, 5, kBazWireY, m.rubber);
            }
        }
    }
}

void baz_stamp_sky_bridges(MacroGrid& g, SubField<CellType>& sm) {
    const BazMats& m = baz_mats();
    const BazWell& a = kBazWells[0];
    const BazWell& b = kBazWells[1];
    const int walkZs[2] = {kBazTierWalkZ[2], kBazTierWalkZ[4]};
    const int yLegA = a.outer.y1 - 8;
    const int yLegB = b.outer.y0 + 4;
    const int xMid0 = b.outer.x0 - 8;
    for (int bi = 0; bi < 2; ++bi) {
        const int wz = walkZs[bi];
        const int dz = wz - 1;
        for (int x = a.outer.x1 - 2; x <= xMid0 + 1; ++x) {
            for (int y = yLegA; y <= yLegA + 1; ++y) {
                put_bits(g, sm, x, y, dz, 6, kBazAllBits, m.painted_wood);
                put_bits(g, sm, x, y, dz, 7, kBazAllBits,
                         ((x + y) & 1) == 0 ? m.wood : m.tread);
                const std::uint64_t rm =
                    (y == yLegA) ? kBazWallS1 : kBazWallN1;
                put_bits(g, sm, x, y, wz, 0, rm, m.painted_wood);
                put_bits(g, sm, x, y, wz, 1, rm, m.painted_wood);
            }
        }
        for (int y = yLegA; y <= yLegB + 1; ++y) {
            for (int x = xMid0; x <= xMid0 + 1; ++x) {
                put_bits(g, sm, x, y, dz, 6, kBazAllBits, m.painted_wood);
                put_bits(g, sm, x, y, dz, 7, kBazAllBits,
                         ((x + y) & 1) == 0 ? m.wood : m.tread);
                const std::uint64_t rm =
                    (x == xMid0) ? kBazWallW1 : kBazWallE1;
                put_bits(g, sm, x, y, wz, 0, rm, m.painted_wood);
                put_bits(g, sm, x, y, wz, 1, rm, m.painted_wood);
            }
        }
        for (int x = xMid0 + 2; x <= b.outer.x0 + 4; ++x) {
            for (int y = yLegB; y <= yLegB + 1; ++y) {
                put_bits(g, sm, x, y, dz, 6, kBazAllBits, m.painted_wood);
                put_bits(g, sm, x, y, dz, 7, kBazAllBits,
                         ((x + y) & 1) == 0 ? m.wood : m.tread);
                const std::uint64_t rm =
                    (y == yLegB) ? kBazWallS1 : kBazWallN1;
                put_bits(g, sm, x, y, wz, 0, rm, m.painted_wood);
                put_bits(g, sm, x, y, wz, 1, rm, m.painted_wood);
            }
        }
        const int posts[3][2] = {{xMid0, yLegA},
                                 {xMid0, (yLegA + yLegB) / 2},
                                 {xMid0 + 4, yLegB}};
        for (const auto& p : posts) {
            for (int z = 3; z < wz; ++z)
                for (int wzs = 0; wzs < kSubDim; ++wzs)
                    put_bits(g, sm, p[0], p[1], z, wzs, kBazPost2x2, m.wood);
        }
    }
}

void baz_stamp_street_stalls_workshops_and_s1(MacroGrid& g,
                                              SubField<CellType>& sm,
                                              const BazRect& s1, int number,
                                              std::uint32_t seed) {
    const BazMats& m = baz_mats();

    for (const BazHubInfo& h : kBazHubs) {
        for (int y = h.shelter.y0; y <= h.shelter.y1; ++y) {
            for (int x = h.shelter.x0; x <= h.shelter.x1; ++x) {
                const bool border = (x == h.shelter.x0 || x == h.shelter.x1 ||
                                     y == h.shelter.y0 || y == h.shelter.y1);
                if (!border) continue;
                const bool isDoor = (x == h.doorX && y == h.doorY);
                for (int z = 3; z <= 6; ++z) {
                    if (isDoor && (z == 3 || z == 4)) continue;
                    put_cell(g, sm, x, y, z, m.brick);
                }
            }
        }
        for (int y = h.shelter.y0; y <= h.shelter.y1; ++y)
            for (int x = h.shelter.x0; x <= h.shelter.x1; ++x)
                put_cell(g, sm, x, y, 7, m.concrete);
    }

    const BazRect workshops[2] = {kBazWorkshopA, kBazWorkshopB};
    for (const BazRect& ws : workshops) {
        const int midX = (ws.x0 + ws.x1) / 2;
        const int midY = (ws.y0 + ws.y1) / 2;
        for (int y = ws.y0; y <= ws.y1; ++y) {
            for (int x = ws.x0; x <= ws.x1; ++x) {
                const bool border =
                    (x == ws.x0 || x == ws.x1 || y == ws.y0 || y == ws.y1);
                if (!border) continue;
                const bool open =
                    ((x == ws.x0 || x == ws.x1) && y >= midY - 1 &&
                     y <= midY + 1) ||
                    ((y == ws.y0 || y == ws.y1) && x >= midX - 1 &&
                     x <= midX + 1);
                for (int z = 3; z <= 6; ++z) {
                    if (open && (z == 3 || z == 4)) continue;
                    const bool sideWin = !open && (z == 4) &&
                                         ((x == ws.x0 || x == ws.x1) &&
                                          ((y & 1) == 0));
                    if (sideWin) {
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, x, y, z, wz,
                                     x == ws.x0 ? kBazWallW1 : kBazWallE1,
                                     m.glass);
                    } else {
                        put_cell(g, sm, x, y, z,
                                 z == 3 ? m.brick
                                        : ((z == 5) ? m.plaster : m.rust));
                    }
                }
            }
        }
        for (int y = ws.y0; y <= ws.y1; ++y)
            for (int x = ws.x0; x <= ws.x1; ++x)
                put_bits(g, sm, x, y, 7, 0, kBazAllBits, m.asbestos_slate);
    }

    const int s1MidY = (s1.y0 + s1.y1) / 2;
    for (int y = s1.y0; y <= s1.y1; ++y) {
        for (int x = s1.x0; x <= s1.x1; ++x) {
            const bool border =
                (x == s1.x0 || x == s1.x1 || y == s1.y0 || y == s1.y1);
            if (!border) continue;
            const bool hiddenPanel =
                (x == s1.x0 && (y == s1MidY - 1 || y == s1MidY));
            for (int z = 3; z <= 5; ++z) {
                if (hiddenPanel && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        if (z == 4 && wz == 6) {
                            put_bits(g, sm, x, y, z, wz, kBazVentSlit, m.wood);
                        } else {
                            put_bits(g, sm, x, y, z, wz, kBazWallW1, m.wood);
                            put_bits(g, sm, x, y, z, wz,
                                     baz_rect_mask(1, 1, 0, 7), m.plaster);
                        }
                    }
                } else {
                    put_cell(g, sm, x, y, z, m.brick);
                }
            }
        }
    }
    const int s2WallY = s1MidY + 1;
    for (int x = s1.x0 + 1; x <= s1.x1 - 1; ++x) {
        const bool melted = (x == s1.x0 + 3) || (x == s1.x0 + 4);
        for (int z = 3; z <= 5; ++z) {
            if (melted && z == 3) continue;
            put_cell(g, sm, x, s2WallY, z,
                     ((x & 3) == 0 || (z & 1) == 1) ? m.rust : m.tin);
        }
    }
    for (int x = s1.x0 + 3; x <= s1.x0 + 4; ++x)
        for (int y = s1MidY; y <= s2WallY + 1; ++y)
            put_bits(g, sm, x, y, 2, 7, kBazAllBits, m.rust);
    for (int y = s1.y0; y <= s1.y1; ++y)
        for (int x = s1.x0; x <= s1.x1; ++x)
            put_cell(g, sm, x, y, 6, m.wood);

    const BazRect& br = kBazBackroomS1;
    const int brMidY = (br.y0 + br.y1) / 2;
    for (int y = br.y0; y <= br.y1; ++y) {
        for (int x = br.x0; x <= br.x1; ++x) {
            const bool border =
                (x == br.x0 || x == br.x1 || y == br.y0 || y == br.y1);
            if (!border) continue;
            const bool s1Wall = (x == br.x0 && (y == brMidY - 1 || y == brMidY));
            const bool sideWin = (y == br.y1 && x >= br.x0 + 2 && x <= br.x1 - 2);
            for (int z = 3; z <= 5; ++z) {
                if (s1Wall && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        if (z == 4 && (wz == 1 || wz == 2)) {
                            put_bits(g, sm, x, y, z, wz, kBazWallW1, m.glass);
                        } else if (z == 4 && wz == 6) {
                            put_bits(g, sm, x, y, z, wz, kBazVentSlit, m.rust);
                        } else {
                            put_bits(g, sm, x, y, z, wz, kBazWallW1, m.plaster);
                        }
                    }
                } else if (sideWin && z == 4) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kBazWallN1, m.glass);
                } else {
                    put_cell(g, sm, x, y, z, m.brick);
                }
            }
        }
    }
    for (int y = br.y0; y <= br.y1; ++y)
        for (int x = br.x0; x <= br.x1; ++x)
            put_cell(g, sm, x, y, 6, m.wood);
    put_bits(g, sm, br.x0 - 1, brMidY, 3, 0, baz_rect_mask(4, 7, 2, 5), m.rubble);

    const BazRect& cg = kBazCageS2;
    const int cgMidY = (cg.y0 + cg.y1) / 2;
    for (int y = cg.y0; y <= cg.y1; ++y) {
        for (int x = cg.x0; x <= cg.x1; ++x) {
            const bool border =
                (x == cg.x0 || x == cg.x1 || y == cg.y0 || y == cg.y1);
            if (!border) continue;
            const bool rustGrate = (x == cg.x0 && y >= cgMidY - 1 && y <= cgMidY + 1);
            const bool sideGlass = (x == cg.x1 && y >= cg.y0 + 2 && y <= cg.y1 - 2);
            for (int z = 3; z <= 5; ++z) {
                if (rustGrate && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        const bool bar = ((wz & 1) == 0);
                        put_bits(g, sm, x, y, z, wz,
                                 bar ? kBazWallW1 : kBazVentSlit, m.rust);
                    }
                } else if (sideGlass && z == 4) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kBazWallE1, m.glass);
                } else {
                    put_cell(g, sm, x, y, z, z == 3 ? m.brick : m.plaster);
                }
            }
        }
    }
    for (int y = cg.y0; y <= cg.y1; ++y)
        for (int x = cg.x0; x <= cg.x1; ++x)
            put_cell(g, sm, x, y, 6, m.asbestos_slate);

    static constexpr int kAlleyCanopies[8][2] = {
        {16, 36}, {16, 56}, {16, 102}, {80, 36},
        {80, 56}, {46, 16}, {46, 80},  {108, 16},
    };
    for (int i = 0; i < 8; ++i) {
        const int cx = kAlleyCanopies[i][0];
        const int cy = kAlleyCanopies[i][1];
        const std::uint32_t h =
            hash3(static_cast<std::uint32_t>(cx), static_cast<std::uint32_t>(cy),
                  seed);
        const CellType cmat = ((h & 1u) == 0u) ? m.burlap : m.asbestos_slate;
        const int roofZ = 6;
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                put_bits(g, sm, cx + dx, cy + dy, roofZ, 0, kBazAllBits, cmat);
                if ((dx == -2 || dx == 2) && (dy == -2 || dy == 2)) {
                    for (int z = 3; z < roofZ; ++z)
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, cx + dx, cy + dy, z, wz,
                                     kBazPost2x2, m.wood);
                }
            }
        }
    }

    const std::uint32_t dh =
        hash3(static_cast<std::uint32_t>(number), seed, 0xB4D1u);
    for (int wi = 0; wi < 2; ++wi) {
        const BazWell& w = kBazWells[wi];
        const bool flip = ((dh >> wi) & 1u) != 0u;
        const int span = w.pit.x1 - w.pit.x0 + 2;
        const int diagZs[2] = {10, 20};
        for (int di = 0; di < 2; ++di) {
            const int dz = diagZs[di];
            const bool dirFlip = flip ^ (di == 1);
            const int collapseStep =
                static_cast<int>((dh >> (4 + wi * 2 + di)) % 5u) + 5;
            for (int step = 0; step <= span; ++step) {
                const int cx = w.pit.x0 - 1 + step;
                const int cy =
                    dirFlip ? (w.pit.y1 + 1 - step) : (w.pit.y0 - 1 + step);
                if (step == collapseStep && di == 0) {
                    put_bits(g, sm, cx, cy, dz - 1, 7,
                             baz_rect_mask(0, 3, 0, 3), m.rust);
                    continue;
                }
                for (int bw = 0; bw <= 1; ++bw) {
                    put_bits(g, sm, cx, cy + bw, dz - 1, 7, kBazAllBits,
                             (step & 1) == 0 ? m.wood : m.painted_wood);
                }
                if ((step & 1) == 0) {
                    put_bits(g, sm, cx, cy, dz + 3, 0, kBazAllBits,
                             (di == 0) ? m.burlap : m.asbestos_slate);
                }
            }
        }
        for (int cx = w.outer.x0 + 5; cx <= w.outer.x1 - 5; cx += 8) {
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, cx, w.pit.y0 - 3, 3, wz,
                         baz_rect_mask(1, 6, 2, 5),
                         wz == 3 ? m.burlap : m.wood);
        }
    }

    static constexpr int kAlleyDebris[3][2] = {
        {16, 46}, {80, 46}, {54, 16},
    };
    const int dIx = static_cast<int>((dh >> 10) % 3u);
    for (int dx = -1; dx <= 1; ++dx) {
        if (dx == 0) continue;
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, kAlleyDebris[dIx][0] + dx, kAlleyDebris[dIx][1], 3,
                     wz, baz_rect_mask(1, 6, 1, 6),
                     wz == 3 ? m.wood : m.rubble);
    }
}

template <class Visit>
void baz_room_plan(Visit&& visit) {
    auto decl = [&](int x, int y, int z, int sx, int sy, int sz,
                    std::uint16_t tags,
                    const std::array<std::int16_t, kVerbCount>& v) {
        RoomBox b;
        b.x = static_cast<std::uint8_t>(wrap_macro(x));
        b.y = static_cast<std::uint8_t>(wrap_macro(y));
        b.z = static_cast<std::uint8_t>(z);
        b.sx = static_cast<std::uint8_t>(sx);
        b.sy = static_cast<std::uint8_t>(sy);
        b.sz = static_cast<std::uint8_t>(sz);
        visit(b, tags, v);
    };

    std::array<std::int16_t, kVerbCount> vShelter{};
    vShelter[kVerbShelter] = 44;
    vShelter[kVerbStore] = 20;
    vShelter[kVerbDrink] = 10;

    std::array<std::int16_t, kVerbCount> vMarket{};
    vMarket[kVerbSocial] = 24;
    vMarket[kVerbEat] = 14;
    vMarket[kVerbDrink] = 14;
    vMarket[kVerbStore] = 24;

    std::array<std::int16_t, kVerbCount> vWorkshop{};
    vWorkshop[kVerbStore] = 28;
    vWorkshop[kVerbSocial] = 8;

    std::array<std::int16_t, kVerbCount> vService{};
    vService[kVerbDrink] = 14;
    vService[kVerbToilet] = 16;
    vService[kVerbSocial] = 12;

    for (const BazHubInfo& h : kBazHubs) {
        decl(h.shelter.x0 + 1, h.shelter.y0 + 1, 3,
             h.shelter.x1 - h.shelter.x0 - 1,
             h.shelter.y1 - h.shelter.y0 - 1, 3, kRoomTagHermetic, vShelter);
    }

    decl(26, 70, 3, 36, 5, 5, 0u, vMarket);
    decl(68, 30, 3, 18, 34, 5, 0u, vMarket);

    for (const BazWell& w : kBazWells) {
        const int sideSy = (w.outer.y1 - 8) - (w.outer.y0 + 8) + 1;
        for (int ti = 0; ti < kBazTierCount; ++ti) {
            const int z = kBazTierWalkZ[ti];
            decl(w.outer.x0 + 2, w.outer.y0 + 2, z, w.outer.x1 - w.outer.x0 - 4,
                 6, 3, 0u, vMarket);
            decl(w.outer.x0 + 2, w.outer.y1 - 7, z, w.outer.x1 - w.outer.x0 - 4,
                 6, 3, 0u, vMarket);
            decl(w.outer.x0 + 2, w.outer.y0 + 8, z, 6, sideSy, 3, 0u,
                 (ti & 1) == 0 ? vWorkshop : vMarket);
            decl(w.outer.x1 - 7, w.outer.y0 + 8, z, 6, sideSy, 3, 0u,
                 (ti & 1) == 0 ? vService : vMarket);
        }
    }

    decl(65, 75, 3, 8, 8, 4, 0u, vWorkshop);
    decl(97, 19, 3, 10, 10, 4, 0u, vWorkshop);
    decl(36, 86, 3, 18, 18, 5, 0u, vService);
    decl(36, 4, 3, 18, 16, 5, 0u, vMarket);
    decl(96, 40, 3, 17, 17, 5, 0u, vMarket);
    decl(4, 40, 3, 17, 17, 5, 0u, vService);
    decl(kBazBackroomS1.x0 + 1, kBazBackroomS1.y0 + 1, 3,
         kBazBackroomS1.x1 - kBazBackroomS1.x0 - 1,
         kBazBackroomS1.y1 - kBazBackroomS1.y0 - 1, 3, 0u, vWorkshop);
    decl(kBazCageS2.x0 + 1, kBazCageS2.y0 + 1, 3,
         kBazCageS2.x1 - kBazCageS2.x0 - 1,
         kBazCageS2.y1 - kBazCageS2.y0 - 1, 3, 0u, vWorkshop);
}

inline constexpr int kBazFootSub = 4;
inline constexpr int kBazBodyR = 2;
inline constexpr int kBazBodyH = 8;
inline constexpr int kBazSupportMin = 12;
inline constexpr int kBazMobMinH = 4;
inline constexpr int kBazMobMaxH = 16;
inline constexpr int kBazMobLiftClear = 8;
inline constexpr std::uint32_t kBazResidentPoints = 2u * 92u;
inline constexpr std::uint32_t kBazMobPoints = 32u;

struct BazMobZone {
    BazRect r;
    int z;
};

void baz_atom_xyz(const GravityFrame& f, int a, int b, int u, int w[3]) {
    constexpr int n = kMacroDim * kSubDim;
    w[f.tanA] = wrapi(a, n);
    w[f.tanB] = wrapi(b, n);
    w[f.axis] = wrapi(f.upSign * u, n);
}

bool baz_solid(const World& world, const GravityFrame& f, int a, int b, int u) {
    int w[3];
    baz_atom_xyz(f, a, b, u, w);
    const SubMask& m =
        world.grid().mask(w[0] / kSubDim, w[1] / kSubDim, w[2] / kSubDim);
    const int bit = sub_bit(w[0] % kSubDim, w[1] % kSubDim, w[2] % kSubDim);
    return (m.words[bit / 64] >> (bit % 64)) & 1u;
}

bool baz_clear(const World& world, const GravityFrame& f, int a, int b, int u) {
    if (baz_solid(world, f, a, b, u)) return false;
    int w[3];
    baz_atom_xyz(f, a, b, u, w);
    return sub_material_at(world, w[0] / kSubDim, w[1] / kSubDim, w[2] / kSubDim,
                           w[0] % kSubDim, w[1] % kSubDim,
                           w[2] % kSubDim) == kCellAir;
}

bool baz_supported(const World& world, const GravityFrame& f, int a, int b, int u) {
    int solid = 0;
    for (int db = -2; db < 2; ++db)
        for (int da = -2; da < 2; ++da)
            if (baz_solid(world, f, a + da, b + db, u - 1)) ++solid;
    return solid >= kBazSupportMin;
}

int baz_free_height(const World& world, const GravityFrame& f, int a, int b, int u,
                    int r, int maxH) {
    for (int h = 0; h < maxH; ++h)
        for (int db = -r; db <= r; ++db)
            for (int da = -r; da <= r; ++da)
                if (baz_solid(world, f, a + da, b + db, u + h)) return h;
    return maxH;
}

std::uint16_t baz_mob_fit(const World& world, const GravityFrame& f, int a, int b,
                          int u) {
    std::uint16_t best = 0;
    int bestVolume = 0;
    for (int w = 8; w >= 4; w -= 2) {
        const int h = baz_free_height(world, f, a, b, u, w / 2, kBazMobMaxH);
        if (h >= kBazMobMinH && w * w * h > bestVolume) {
            bestVolume = w * w * h;
            best = spawn_fit(w, h);
        }
    }
    return best;
}

bool baz_foot_in_cell(const World& world, const GravityFrame& f, const int cell[3],
                      int bodyR, int bodyH, int foot[3]) {
    const int a = cell[f.tanA] * kSubDim + kBazFootSub;
    const int b = cell[f.tanB] * kSubDim + kBazFootSub;
    const int u0 = f.upSign > 0 ? cell[f.axis] * kSubDim
                                : -(cell[f.axis] * kSubDim + kSubDim - 1);
    for (int u = u0; u < u0 + kSubDim; ++u) {
        if (!baz_clear(world, f, a, b, u)) continue;
        if (!baz_solid(world, f, a, b, u - 1)) continue;
        if (!baz_supported(world, f, a, b, u)) continue;
        if (baz_free_height(world, f, a, b, u, bodyR, bodyH) < bodyH) continue;
        foot[0] = a;
        foot[1] = b;
        foot[2] = u;
        return true;
    }
    return false;
}

Place baz_foot_place(const GravityFrame& f, const int foot[3]) {
    int w[3];
    baz_atom_xyz(f, foot[0], foot[1], foot[2], w);
    return place_of_atoms(w[0], w[1], w[2]);
}

int baz_lift_distance(const GravityFrame& f, const int cell[3]) {
    int best = kMacroDim;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0u, hb = 0u;
        fast_hub_cell(hub, ha, hb);
        const int da = std::abs(wrap_delta(ha, cell[f.tanA], kMacroDim));
        const int db = std::abs(wrap_delta(hb, cell[f.tanB], kMacroDim));
        best = std::min(best, std::max(da, db));
    }
    return best;
}

bool baz_in_doorway(const std::vector<Doorway>& doors, const int cell[3]) {
    for (const Doorway& d : doors)
        if (d.cx == cell[0] && d.cy == cell[1] && cell[2] >= d.cz &&
            cell[2] < d.cz + d.h)
            return true;
    return false;
}

bool baz_sealed(const BazRect& s1, const int cell[3]) {
    if (cell[2] < kBazTierWalkZ[0] || cell[2] >= kBazTierWalkZ[1]) return false;
    return baz_in_rect(cell[0], cell[1], s1) ||
           baz_in_rect(cell[0], cell[1], kBazBackroomS1) ||
           baz_in_rect(cell[0], cell[1], kBazCageS2);
}

bool baz_in_box(const RoomBox& b, const int cell[3]) {
    return wrap_macro(cell[0] - b.x) < b.sx && wrap_macro(cell[1] - b.y) < b.sy &&
           wrap_macro(cell[2] - b.z) < b.sz;
}

std::uint32_t baz_resident_points(const World& world, const GravityFrame& f,
                                  const std::vector<RoomBox>& boxes,
                                  const std::vector<Doorway>& doors, const BazRect& s1,
                                  int number, std::uint32_t seed, SpawnPoints& out) {
    std::vector<Place> cands;
    std::vector<std::uint32_t> first(boxes.size() + 1, 0u);
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        first[i] = static_cast<std::uint32_t>(cands.size());
        const RoomBox& b = boxes[i];
        for (int dz = 0; dz < b.sz; ++dz)
            for (int dy = 0; dy < b.sy; ++dy)
                for (int dx = 0; dx < b.sx; ++dx) {
                    const int cell[3] = {wrap_macro(b.x + dx), wrap_macro(b.y + dy),
                                         wrap_macro(b.z + dz)};
                    bool claimed = false;
                    for (std::size_t j = 0; j < i && !claimed; ++j)
                        claimed = baz_in_box(boxes[j], cell);
                    if (claimed || baz_in_doorway(doors, cell) || baz_sealed(s1, cell) ||
                        baz_lift_distance(f, cell) <= kFastShaftR)
                        continue;
                    int foot[3];
                    if (baz_foot_in_cell(world, f, cell, kBazBodyR, kBazBodyH, foot))
                        cands.push_back(baz_foot_place(f, foot));
                }
    }
    first[boxes.size()] = static_cast<std::uint32_t>(cands.size());
    if (cands.empty()) return 0u;

    const std::uint64_t area = cands.size();
    std::vector<std::uint32_t> quota(boxes.size(), 0u);
    std::vector<std::uint64_t> rest(boxes.size(), 0u);
    std::uint32_t sum = 0u;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const std::uint32_t n = first[i + 1] - first[i];
        if (n == 0u) continue;
        const std::uint64_t share = std::uint64_t{kBazResidentPoints} * n;
        quota[i] = std::min<std::uint32_t>(
            n, std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(share / area)));
        rest[i] = share % area;
        sum += quota[i];
    }
    while (sum < kBazResidentPoints) {
        std::size_t best = boxes.size();
        for (std::size_t i = 0; i < boxes.size(); ++i)
            if (quota[i] < first[i + 1] - first[i] &&
                (best == boxes.size() || rest[i] > rest[best]))
                best = i;
        if (best == boxes.size()) break;
        ++quota[best];
        rest[best] = 0u;
        ++sum;
    }

    std::uint32_t placed = 0u;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const std::uint32_t n = first[i + 1] - first[i];
        if (quota[i] == 0u) continue;
        const std::uint32_t off =
            hash3(static_cast<std::uint32_t>(number), seed,
                  static_cast<std::uint32_t>(i)) % n;
        for (std::uint32_t k = 0; k < quota[i]; ++k) {
            const std::uint32_t j = static_cast<std::uint32_t>(
                (off + std::uint64_t{k} * n / quota[i]) % n);
            if (spawn_point(out, cands[first[i] + j], SpawnWho::Resident)) ++placed;
        }
    }
    return placed;
}

std::uint32_t baz_mob_points(const World& world, const GravityFrame& f,
                             const std::vector<RoomBox>& boxes,
                             const std::vector<Doorway>& doors, const BazRect& s1,
                             SpawnPoints& out) {
    std::vector<BazMobZone> zones;
    zones.push_back({{0, 0, kBazDim - 1, kBazDim - 1}, kBazTierWalkZ[0]});
    for (const BazWell& w : kBazWells)
        for (int ti = 1; ti < kBazTierCount; ++ti)
            zones.push_back({w.outer, kBazTierWalkZ[ti]});
    const BazRect bridges{kBazWells[0].outer.x1 - 2, kBazWells[0].outer.y1 - 8,
                          kBazWells[1].outer.x0 + 4, kBazWells[1].outer.y0 + 5};
    zones.push_back({bridges, kBazTierWalkZ[2]});
    zones.push_back({bridges, kBazTierWalkZ[4]});

    std::vector<std::uint64_t> seen(kMacroCells / 64, 0u);
    std::vector<std::array<int, 3>> cells;
    std::vector<Place> cands;
    for (const BazMobZone& zn : zones)
        for (int y = zn.r.y0; y <= zn.r.y1; ++y)
            for (int x = zn.r.x0; x <= zn.r.x1; ++x) {
                const int cell[3] = {wrap_macro(x), wrap_macro(y), wrap_macro(zn.z)};
                const std::size_t ci = macro_index(cell[0], cell[1], cell[2]);
                if ((seen[ci / 64] >> (ci % 64)) & 1u) continue;
                seen[ci / 64] |= std::uint64_t{1} << (ci % 64);
                if (baz_in_doorway(doors, cell)) continue;
                if (baz_sealed(s1, cell)) continue;
                if (baz_lift_distance(f, cell) < kBazMobLiftClear) continue;
                bool inRoom = false;
                for (const RoomBox& b : boxes) inRoom = inRoom || baz_in_box(b, cell);
                if (inRoom) continue;
                int foot[3];
                if (!baz_foot_in_cell(world, f, cell, kBazBodyR, kBazMobMinH, foot))
                    continue;
                cells.push_back({cell[0], cell[1], cell[2]});
                cands.push_back(baz_foot_place(f, foot));
            }

    std::vector<std::uint32_t> far(cands.size());
    for (std::size_t i = 0; i < cands.size(); ++i) {
        const int d = baz_lift_distance(f, cells[i].data());
        far[i] = static_cast<std::uint32_t>(d * d);
    }
    std::uint32_t placed = 0u;
    for (std::uint32_t k = 0; k < kBazMobPoints; ++k) {
        std::size_t pick = cands.size();
        for (std::size_t i = 0; i < cands.size(); ++i)
            if (far[i] > 0u && (pick == cands.size() || far[i] > far[pick])) pick = i;
        if (pick == cands.size()) break;
        int foot[3];
        baz_foot_in_cell(world, f, cells[pick].data(), kBazBodyR, kBazMobMinH, foot);
        if (spawn_point(out, cands[pick], SpawnWho::Mob,
                        baz_mob_fit(world, f, foot[0], foot[1], foot[2])))
            ++placed;
        for (std::size_t i = 0; i < cands.size(); ++i) {
            int d2 = 0;
            for (int ax = 0; ax < 3; ++ax) {
                const int d = wrap_delta(cells[pick][ax], cells[i][ax], kMacroDim);
                d2 += d * d;
            }
            far[i] = std::min(far[i], static_cast<std::uint32_t>(d2));
        }
    }
    return placed;
}

}

void bazaar_declare_rules(World& world, int, std::uint32_t) {
    world.gravity().regime = kBazaarGravity;
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
}

void bazaar_apply_rules(World& world, int, std::uint32_t) {
    const CellType water = baz_mats().water;
    for (const BazWell& w : kBazWells) {
        for (int y = w.pit.y0; y <= w.pit.y1; ++y) {
            for (int x = w.pit.x0; x <= w.pit.x1; ++x) {
                for (int sz = 0; sz < 3; ++sz)
                    for (int sy = 0; sy < kSubDim; sy += 2)
                        for (int sx = 0; sx < kSubDim; sx += 2)
                            put_atom(world, x, y, 1, sx, sy, sz, water);
            }
        }
    }
}

void generate_bazaar_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kBazDim; ++z)
        for (int y = 0; y < kBazDim; ++y)
            for (int x = 0; x < kBazDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    const BazRect s1 = baz_pick_s1(number, seed);
    sm.reserve_pages(240000);
    baz_stamp_base_strata(g, sm);
    baz_stamp_vault_roof(g, sm);
    baz_stamp_shanghai_wells(g, sm, seed);
    baz_stamp_sky_bridges(g, sm);
    baz_stamp_street_stalls_workshops_and_s1(g, sm, s1, number, seed);
}

std::uint32_t bazaar_doorways(int, std::uint32_t, std::vector<Doorway>& out) {
    out.clear();
    const auto make_leaf = [](std::uint8_t axis) {
        SubMask m;
        const std::uint64_t bits = axis == 0u ? kBazLeafX : kBazLeafY;
        for (int wz = 0; wz < kSubDim; ++wz) m.words[wz] = bits;
        return m;
    };
    for (const BazHubInfo& h : kBazHubs) {
        Doorway d;
        d.cx = static_cast<std::uint8_t>(h.doorX);
        d.cy = static_cast<std::uint8_t>(h.doorY);
        d.cz = 3u;
        d.h = 2u;
        d.axis = h.doorAxis;
        d.leaf = make_leaf(h.doorAxis);
        out.push_back(d);
    }
    const BazRect workshops[2] = {kBazWorkshopA, kBazWorkshopB};
    for (const BazRect& ws : workshops) {
        Doorway d;
        d.cx = static_cast<std::uint8_t>(ws.x0);
        d.cy = static_cast<std::uint8_t>((ws.y0 + ws.y1) / 2);
        d.cz = 3u;
        d.h = 2u;
        d.axis = 0u;
        d.leaf = make_leaf(0u);
        out.push_back(d);
    }
    return static_cast<std::uint32_t>(out.size());
}

std::uint32_t bazaar_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t count = 0u;
    std::uint32_t idx = 0u;
    baz_room_plan([&](const RoomBox& b, std::uint16_t tags,
                      const std::array<std::int16_t, kVerbCount>& v) {
        const std::uint16_t owner = floor_room_owner(seed, number, idx++, tags);
        if (room_declare(out, &b, 1, tags, owner, v.data()) != kNoRoom) ++count;
    });
    return count;
}

std::uint32_t bazaar_points(const World& world, int number, std::uint32_t seed,
                            SpawnPoints& out) {
    std::vector<RoomBox> boxes;
    baz_room_plan([&](const RoomBox& b, std::uint16_t,
                      const std::array<std::int16_t, kVerbCount>&) {
        boxes.push_back(b);
    });
    const GravityFrame f = regime_frame(kBazaarGravity);
    std::vector<Doorway> doors;
    bazaar_doorways(number, seed, doors);
    const BazRect s1 = baz_pick_s1(number, seed);
    const std::uint32_t residents =
        baz_resident_points(world, f, boxes, doors, s1, number, seed, out);
    const std::uint32_t mobs = baz_mob_points(world, f, boxes, doors, s1, out);
    std::printf("[bazaar] точки: жителей %u, мобов %u\n", residents, mobs);
    return residents + mobs;
}

}
