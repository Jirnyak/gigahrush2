#include "game/floors/hydroponics/hydroponics.h"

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

inline constexpr int kHpDim = kMacroDim;
inline constexpr int kHpCatwalkZ = 11;
inline constexpr int kHpDomeCrownZ = 20;
inline constexpr int kHpRoofCapZ = 22;
inline constexpr int kHpSprayerDx = -8;
inline constexpr int kHpSprayerDy = 6;

inline constexpr std::uint64_t kHpAllBits = ~std::uint64_t{0};

inline constexpr std::uint64_t hp_rect_mask(int x0, int x1, int y0, int y1) {
    std::uint64_t m = 0ull;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            m |= std::uint64_t{1} << (y * kSubDim + x);
    return m;
}

inline constexpr std::uint64_t kHpPost4x4 = hp_rect_mask(2, 5, 2, 5);
inline constexpr std::uint64_t kHpGlassX = hp_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kHpGlassY = hp_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kHpPaneX = hp_rect_mask(3, 3, 0, 7);
inline constexpr std::uint64_t kHpPaneY = hp_rect_mask(0, 7, 3, 3);
inline constexpr std::uint64_t kHpRailW = hp_rect_mask(0, 0, 0, 7);
inline constexpr std::uint64_t kHpRailE = hp_rect_mask(7, 7, 0, 7);
inline constexpr std::uint64_t kHpRailS = hp_rect_mask(0, 7, 0, 0);
inline constexpr std::uint64_t kHpRailN = hp_rect_mask(0, 7, 7, 7);
inline constexpr std::uint64_t kHpVentMask =
    hp_rect_mask(0, 1, 1, 2) | hp_rect_mask(0, 1, 5, 6);

inline constexpr std::uint8_t kHpStepH[32] = {
    0,  0,  1,  1,  2,  2,  3,  3,  4,  4,  5,  5,  6,  6,  7,  7,
    8,  8,  9,  9,  10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15,
};

struct HpMats {
    CellType concrete;
    CellType dirty_concrete;
    CellType painted_concrete;
    CellType ceramic_tile;
    CellType white_ceramic_tile;
    CellType terrazzo;
    CellType tread;
    CellType soil;
    CellType glass;
    CellType pipe_metal;
    CellType plastic;
    CellType asphalt;
    CellType plaster;
    CellType rust;
    CellType tin;
    CellType rubble;
    CellType water;
    CellType acid;
    CellType toxic_gas;
    CellType wood;
};

const HpMats& hp_mats() {
    static const HpMats m{
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("painted_concrete"),
        material_row("ceramic_tile"),
        material_row("white_ceramic_tile"),
        material_row("terrazzo"),
        material_row("tread"),
        material_row("soil"),
        material_row("glass"),
        material_row("pipe_metal"),
        material_row("plastic"),
        material_row("asphalt"),
        material_row("plaster"),
        material_row("rust"),
        material_row("tin"),
        material_row("rubble"),
        material_row("water"),
        material_row("acid"),
        material_row("toxic_gas"),
        material_row("wood"),
    };
    return m;
}

struct HpRect {
    int x0, y0, x1, y1;
};

inline bool hp_in_rect(int x, int y, const HpRect& r) {
    return x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1;
}

struct HpDome {
    HpRect outer;
    HpRect sump;
    int midX;
    int midY;
};

inline constexpr HpDome kHpDomes[3] = {
    {{22, 22, 64, 64}, {38, 26, 46, 30}, 43, 43},
    {{86, 4, 124, 42}, {100, 10, 108, 14}, 105, 23},
    {{86, 86, 124, 124}, {100, 92, 108, 96}, 105, 105},
};

inline constexpr HpRect kHpSecretS1Cands[3] = {
    {54, 96, 62, 104},
    {6, 54, 14, 62},
    {96, 56, 104, 64},
};

inline HpRect hp_pick_s1(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0x9951u) % 3u;
    return kHpSecretS1Cands[ix];
}

inline HpRect hp_pick_s2(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0x9951u) % 3u;
    return kHpSecretS1Cands[(ix + 1u) % 3u];
}

struct HpHubInfo {
    int cx;
    int cy;
    HpRect shelter;
    int doorX;
    int doorY;
    std::uint8_t doorAxis;
};

inline constexpr HpHubInfo kHpHubs[4] = {
    {16, 16, {4, 12, 9, 20}, 9, 16, 0u},
    {80, 16, {68, 12, 73, 20}, 73, 16, 0u},
    {16, 80, {4, 76, 9, 84}, 9, 80, 0u},
    {80, 80, {68, 76, 73, 84}, 73, 80, 0u},
};

struct HpStairTower {
    int x0;
    int y0;
};

inline constexpr HpStairTower kHpStairs[6] = {
    {12, 40}, {66, 40}, {76, 34}, {76, 94}, {26, 96}, {68, 112},
};

struct HpPipeRoute {
    int x0;
    int y0;
    int x1;
    int y1;
};

inline constexpr HpPipeRoute kHpPipeRoutes[4][2] = {
    {{16, 16, 43, 16}, {43, 16, 43, 43}},
    {{80, 16, 105, 16}, {105, 16, 105, 23}},
    {{16, 80, 43, 80}, {43, 80, 43, 43}},
    {{80, 80, 105, 80}, {105, 80, 105, 105}},
};

inline bool hp_in_any_dome(int x, int y) {
    for (const HpDome& d : kHpDomes)
        if (hp_in_rect(x, y, d.outer)) return true;
    return false;
}

inline bool hp_in_any_sump(int x, int y) {
    for (const HpDome& d : kHpDomes)
        if (hp_in_rect(x, y, d.sump)) return true;
    return false;
}

inline bool hp_in_any_stair_well(int x, int y) {
    for (const HpStairTower& st : kHpStairs) {
        if (x >= st.x0 && x <= st.x0 + 7 && y >= st.y0 && y <= st.y0 + 3)
            return true;
    }
    return false;
}

inline bool hp_is_sanitary_gallery(int x, int y) {
    if (x >= 14 && x <= 18) return true;
    if (x >= 78 && x <= 82) return true;
    if (y >= 14 && y <= 18) return true;
    if (y >= 78 && y <= 82) return true;
    return false;
}

void hp_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm) {
    const HpMats& m = hp_mats();
    for (int y = 0; y < kHpDim; ++y) {
        for (int x = 0; x < kHpDim; ++x) {
            put_cell(g, sm, x, y, 0, m.concrete);

            if (hp_in_any_sump(x, y)) {
                put_bits(g, sm, x, y, 0, 7, kHpAllBits, m.asphalt);
                for (const HpDome& d : kHpDomes) {
                    if (y >= d.sump.y0 + 1 && y <= d.sump.y0 + 2) {
                        if (x == d.sump.x0) {
                            for (int wz = 0; wz <= 3; ++wz)
                                put_bits(g, sm, x, y, 1, wz,
                                         hp_rect_mask(0, 3, 0, 7),
                                         wz == 3 ? m.tread : m.concrete);
                            for (int wz = 0; wz <= 7; ++wz)
                                put_bits(g, sm, x, y, 1, wz,
                                         hp_rect_mask(0, 1, 0, 7),
                                         wz == 7 ? m.tread : m.concrete);
                        } else if (x == d.sump.x1) {
                            for (int wz = 0; wz <= 3; ++wz)
                                put_bits(g, sm, x, y, 1, wz,
                                         hp_rect_mask(4, 7, 0, 7),
                                         wz == 3 ? m.tread : m.concrete);
                            for (int wz = 0; wz <= 7; ++wz)
                                put_bits(g, sm, x, y, 1, wz,
                                         hp_rect_mask(6, 7, 0, 7),
                                         wz == 7 ? m.tread : m.concrete);
                        }
                    }
                }
                continue;
            }

            put_cell(g, sm, x, y, 1, m.dirty_concrete);
            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kHpAllBits, m.concrete);

            CellType surf = m.terrazzo;
            if (hp_in_any_dome(x, y)) {
                surf = ((x + y) & 1) == 0 ? m.ceramic_tile : m.terrazzo;
            } else if (hp_is_sanitary_gallery(x, y)) {
                surf = ((x + y) & 1) == 0 ? m.white_ceramic_tile
                                          : m.ceramic_tile;
            } else {
                surf = m.terrazzo;
            }
            put_bits(g, sm, x, y, 2, 7, kHpAllBits, surf);
        }
    }
}

void hp_stamp_domes_and_ceilings(MacroGrid& g, SubField<CellType>& sm) {
    const HpMats& m = hp_mats();

    for (int y = 0; y < kHpDim; ++y) {
        for (int x = 0; x < kHpDim; ++x) {
            int roofZ = 10;
            bool inDome = false;
            int edgeDist = 99;
            for (const HpDome& d : kHpDomes) {
                if (hp_in_rect(x, y, d.outer)) {
                    inDome = true;
                    const int dx0 = x - d.outer.x0;
                    const int dx1 = d.outer.x1 - x;
                    const int dy0 = y - d.outer.y0;
                    const int dy1 = d.outer.y1 - y;
                    const int minX = dx0 < dx1 ? dx0 : dx1;
                    const int minY = dy0 < dy1 ? dy0 : dy1;
                    edgeDist = minX < minY ? minX : minY;
                    break;
                }
            }

            if (inDome) {
                int domeZ = kHpDomeCrownZ;
                if (edgeDist <= 2) domeZ = 15;
                else if (edgeDist <= 5) domeZ = 17;
                else if (edgeDist <= 8) domeZ = 19;
                else domeZ = kHpDomeCrownZ;

                const bool archRib = ((x & 3) == 0 || (y & 3) == 0);
                put_bits(g, sm, x, y, domeZ, 0, kHpAllBits,
                         archRib ? m.pipe_metal : m.white_ceramic_tile);
                put_bits(g, sm, x, y, domeZ, 1, kHpAllBits,
                         archRib ? m.concrete : m.glass);
                for (int wz = 2; wz < kSubDim; ++wz)
                    put_bits(g, sm, x, y, domeZ, wz, kHpAllBits, m.concrete);

                for (int z = domeZ + 1; z <= kHpRoofCapZ; ++z)
                    put_cell(g, sm, x, y, z, m.concrete);
            } else {
                const bool stairZone = hp_in_any_stair_well(x, y);
                roofZ = stairZone ? 17 : 10;
                if (!stairZone &&
                    (x >= 11 && x <= 74 && y >= 38 && y <= 46)) {
                    roofZ = 17;
                }
                if (!stairZone && x >= 74 && x <= 86) {
                    roofZ = 17;
                }
                if (!stairZone && x >= 87 && x <= 110 && y >= 41 && y <= 45) {
                    roofZ = 17;
                }
                if (!stairZone && x >= 101 && x <= 109 && y >= 45 && y <= 85) {
                    roofZ = 17;
                }
                put_bits(g, sm, x, y, roofZ, 0, kHpAllBits,
                         m.white_ceramic_tile);
                for (int wz = 1; wz < kSubDim; ++wz)
                    put_bits(g, sm, x, y, roofZ, wz, kHpAllBits, m.concrete);
                for (int z = roofZ + 1; z <= kHpRoofCapZ; ++z)
                    put_cell(g, sm, x, y, z, m.concrete);
            }
        }
    }

    for (const HpDome& d : kHpDomes) {
        for (int y = d.outer.y0; y <= d.outer.y1; ++y) {
            for (int x = d.outer.x0; x <= d.outer.x1; ++x) {
                const bool onW = (x == d.outer.x0);
                const bool onE = (x == d.outer.x1);
                const bool onS = (y == d.outer.y0);
                const bool onN = (y == d.outer.y1);
                if (!onW && !onE && !onS && !onN) continue;

                const bool gateWE =
                    (onW || onE) && (y >= d.midY - 2 && y <= d.midY + 2);
                const bool gateSN =
                    (onS || onN) && (x >= d.midX - 2 && x <= d.midX + 2);
                const bool post =
                    ((onW || onE) && ((y - d.outer.y0) % 4 == 0)) ||
                    ((onS || onN) && ((x - d.outer.x0) % 4 == 0));

                for (int z = 3; z <= 14; ++z) {
                    const bool openWalk =
                        (z == 3 || z == 4 || z == 5 || z == 11 || z == 12);
                    if (openWalk && (gateWE || gateSN)) continue;
                    if (post) {
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, x, y, z, wz, kHpPost4x4,
                                     m.white_ceramic_tile);
                    } else {
                        const std::uint64_t gm =
                            (onW || onE) ? kHpGlassX : kHpGlassY;
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool curb = (z == 3 && wz < 3);
                            put_bits(g, sm, x, y, z, wz, gm,
                                     curb ? m.ceramic_tile : m.glass);
                        }
                    }
                }
            }
        }
    }
}

void hp_stamp_terraces_and_catwalks(MacroGrid& g, SubField<CellType>& sm,
                                    int number, std::uint32_t seed) {
    const HpMats& m = hp_mats();
    const std::uint32_t acidDome =
        hash3(static_cast<std::uint32_t>(number), seed, 0x99A1u) % 3u;

    for (int di = 0; di < 3; ++di) {
        const HpDome& d = kHpDomes[di];
        const int x0 = d.outer.x0 + 4;
        const int x1 = d.outer.x1 - 4;
        const int y0 = d.outer.y0 + 10;
        const int y1 = d.outer.y1 - 4;

        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                if (hp_in_rect(x, y, d.sump)) continue;
                const bool mainWalkX = (y >= d.midY - 2 && y <= d.midY + 2);
                const bool mainWalkY = (x >= d.midX - 2 && x <= d.midX + 2);
                if (mainWalkX || mainWalkY) continue;

                const int ly = y - y0;
                const int row = ly % 6;
                if (row == 0 || row == 5) continue;

                if (row == 3) {
                    const bool isAcidChannel =
                        (static_cast<std::uint32_t>(di) == acidDome)
                            ? (x > d.midX)
                            : ((x > d.midX) && (y > d.midY));
                    put_bits(g, sm, x, y, 2, 7, kHpAllBits,
                             isAcidChannel ? m.asphalt : m.ceramic_tile);
                    put_bits(g, sm, x, y - 1, 3, 0, hp_rect_mask(0, 7, 6, 7),
                             isAcidChannel ? m.plastic : m.ceramic_tile);
                    put_bits(g, sm, x, y + 1, 3, 0, hp_rect_mask(0, 7, 0, 1),
                             isAcidChannel ? m.plastic : m.ceramic_tile);
                    if (isAcidChannel) {
                        put_bits(g, sm, x, y - 1, 3, 1,
                                 hp_rect_mask(0, 7, 6, 7), m.plastic);
                        put_bits(g, sm, x, y + 1, 3, 1,
                                 hp_rect_mask(0, 7, 0, 1), m.plastic);
                        if (x == d.midX + 3) {
                            put_bits(g, sm, x, y, 3, 0,
                                     hp_rect_mask(0, 1, 0, 7), m.plastic);
                            put_bits(g, sm, x, y, 3, 1,
                                     hp_rect_mask(0, 1, 0, 7), m.plastic);
                        }
                        if (x == x1) {
                            put_bits(g, sm, x, y, 3, 0,
                                     hp_rect_mask(6, 7, 0, 7), m.plastic);
                            put_bits(g, sm, x, y, 3, 1,
                                     hp_rect_mask(6, 7, 0, 7), m.plastic);
                        }
                    }
                    continue;
                }

                const int tierH = ((x < d.midX) ? 1 : 2);
                for (int dz = 0; dz < tierH; ++dz) {
                    const int z = 3 + dz;
                    const bool rim = (x == x0 || x == x1 || row == 1 || row == 4);
                    if (rim) {
                        for (int wz = 0; wz < 6; ++wz)
                            put_bits(g, sm, x, y, z, wz, kHpAllBits,
                                     m.ceramic_tile);
                    } else {
                        for (int wz = 0; wz < 6; ++wz)
                            put_bits(g, sm, x, y, z, wz, kHpAllBits, m.soil);
                    }
                }
            }
        }

        for (int x = d.outer.x0; x <= d.outer.x1; ++x) {
            for (int dy = -2; dy <= 2; ++dy) {
                const int y = d.midY + dy;
                put_bits(g, sm, x, y, kHpCatwalkZ - 1, 6, kHpAllBits,
                         m.pipe_metal);
                put_bits(g, sm, x, y, kHpCatwalkZ - 1, 7, kHpAllBits, m.tread);
                if ((dy == -2 || dy == 2) && (x % 6) != 0) {
                    const std::uint64_t rm = dy == -2 ? kHpRailS : kHpRailN;
                    for (int rz = 0; rz < 4; ++rz)
                        put_bits(g, sm, x, y, kHpCatwalkZ, rz, rm,
                                 rz == 3 ? m.pipe_metal : m.glass);
                }
            }
        }

        for (int y = d.outer.y0; y <= d.outer.y1; ++y) {
            for (int dx = -2; dx <= 2; ++dx) {
                const int x = d.midX + dx;
                put_bits(g, sm, x, y, kHpCatwalkZ - 1, 6, kHpAllBits,
                         m.pipe_metal);
                put_bits(g, sm, x, y, kHpCatwalkZ - 1, 7, kHpAllBits, m.tread);
                if ((dx == -2 || dx == 2) && (y % 6) != 0 &&
                    (y < d.midY - 2 || y > d.midY + 2)) {
                    const std::uint64_t rm = dx == -2 ? kHpRailW : kHpRailE;
                    for (int rz = 0; rz < 4; ++rz)
                        put_bits(g, sm, x, y, kHpCatwalkZ, rz, rm,
                                 rz == 3 ? m.pipe_metal : m.glass);
                }
            }
        }

        for (int side : {d.outer.x0 + 2, d.outer.x1 - 3}) {
            for (int y = d.outer.y0 + 3; y <= d.outer.y1 - 3; ++y) {
                for (int dx = 0; dx <= 1; ++dx) {
                    const int x = side + dx;
                    put_bits(g, sm, x, y, kHpCatwalkZ - 1, 6, kHpAllBits,
                             m.pipe_metal);
                    put_bits(g, sm, x, y, kHpCatwalkZ - 1, 7, kHpAllBits,
                             m.tread);
                }
                if ((y % 6) != 0 && (y < d.midY - 2 || y > d.midY + 2)) {
                    const bool westSide = (side == d.outer.x0 + 2);
                    const int rx = westSide ? (side + 1) : side;
                    const std::uint64_t rm = westSide ? kHpRailE : kHpRailW;
                    for (int rz = 0; rz < 4; ++rz)
                        put_bits(g, sm, rx, y, kHpCatwalkZ, rz, rm,
                                 rz == 3 ? m.pipe_metal : m.glass);
                }
            }
        }
        for (int sideY : {d.outer.y0 + 3, d.outer.y1 - 4}) {
            for (int x = d.outer.x0 + 4; x <= d.outer.x1 - 4; ++x) {
                for (int dy = 0; dy <= 1; ++dy) {
                    const int y = sideY + dy;
                    put_bits(g, sm, x, y, kHpCatwalkZ - 1, 6, kHpAllBits,
                             m.pipe_metal);
                    put_bits(g, sm, x, y, kHpCatwalkZ - 1, 7, kHpAllBits,
                             m.tread);
                }
            }
        }

        const int tankPos[2][3] = {
            {d.midX + 6, d.midY + 6, 10},
            {d.midX - 8, d.midY + 6, 11},
        };
        for (int ti = 0; ti < 2; ++ti) {
            const int tx = tankPos[ti][0];
            const int ty = tankPos[ti][1];
            const int floorZ = tankPos[ti][2];
            for (int dy = 0; dy <= 2; ++dy) {
                for (int dx = 0; dx <= 2; ++dx) {
                    const bool wall = (dx == 0 || dx == 2 || dy == 0 || dy == 2);
                    const bool corner =
                        (dx == 0 || dx == 2) && (dy == 0 || dy == 2);
                    put_bits(g, sm, tx + dx, ty + dy, floorZ, 7, kHpAllBits,
                             wall ? m.plastic : m.glass);
                    if (corner) {
                        for (int z = floorZ + 1; z <= floorZ + 3; ++z)
                            put_cell(g, sm, tx + dx, ty + dy, z, m.pipe_metal);
                    } else if (wall) {
                        for (int z = floorZ + 1; z <= floorZ + 3; ++z)
                            for (int wz = 0; wz < kSubDim; ++wz)
                                put_bits(g, sm, tx + dx, ty + dy, z, wz,
                                         (dx == 0 || dx == 2) ? kHpPaneX
                                                              : kHpPaneY,
                                         m.glass);
                    }
                    put_bits(g, sm, tx + dx, ty + dy, floorZ + 4, 0, kHpAllBits,
                             wall ? m.pipe_metal : m.glass);
                }
            }
        }

        const int spX = d.midX + kHpSprayerDx;
        const int spY = d.midY + kHpSprayerDy;
        for (int dy = 0; dy <= 2; ++dy) {
            for (int dx = 0; dx <= 2; ++dx) {
                const bool wall = (dx == 0 || dx == 2 || dy == 0 || dy == 2);
                const bool corner = (dx == 0 || dx == 2) && (dy == 0 || dy == 2);
                put_bits(g, sm, spX + dx, spY + dy, 2, 7, kHpAllBits,
                         m.asphalt);
                if (corner) {
                    for (int z = 3; z <= 6; ++z)
                        put_cell(g, sm, spX + dx, spY + dy, z, m.pipe_metal);
                } else if (wall) {
                    for (int z = 3; z <= 6; ++z)
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, spX + dx, spY + dy, z, wz,
                                     (dx == 0 || dx == 2) ? kHpPaneX
                                                          : kHpPaneY,
                                     (z == 3 && wz < 2) ? m.ceramic_tile
                                                        : m.glass);
                }
                put_bits(g, sm, spX + dx, spY + dy, 7, 0, kHpAllBits,
                         wall ? m.pipe_metal : m.glass);
            }
        }
    }

    for (int x = 14; x <= 86; ++x) {
        for (int y = 41; y <= 45; ++y) {
            if (hp_in_any_stair_well(x, y)) continue;
            put_bits(g, sm, x, y, kHpCatwalkZ - 1, 6, kHpAllBits, m.pipe_metal);
            put_bits(g, sm, x, y, kHpCatwalkZ - 1, 7, kHpAllBits, m.tread);
        }
    }

    for (int x = 87; x <= 108; ++x) {
        for (int y = 41; y <= 45; ++y) {
            if (y == 42 && (x < 103 || x > 107)) continue;
            put_bits(g, sm, x, y, kHpCatwalkZ - 1, 6, kHpAllBits, m.pipe_metal);
            put_bits(g, sm, x, y, kHpCatwalkZ - 1, 7, kHpAllBits, m.tread);
        }
    }
    for (int y = 43; y <= 86; ++y) {
        for (int x = 103; x <= 107; ++x) {
            put_bits(g, sm, x, y, kHpCatwalkZ - 1, 6, kHpAllBits, m.pipe_metal);
            put_bits(g, sm, x, y, kHpCatwalkZ - 1, 7, kHpAllBits, m.tread);
        }
        if (y > 45 && ((y - 46) % 5) == 0) {
            for (int wz = 0; wz < 4; ++wz) {
                put_bits(g, sm, 101, y, kHpCatwalkZ, wz, kHpRailW,
                         wz == 3 ? m.pipe_metal : m.glass);
                put_bits(g, sm, 109, y, kHpCatwalkZ, wz, kHpRailE,
                         wz == 3 ? m.pipe_metal : m.glass);
            }
        }
    }
}

void hp_stamp_hubs_secret_and_stairs(MacroGrid& g, SubField<CellType>& sm,
                                     const HpRect& s, const HpRect& s2) {
    const HpMats& m = hp_mats();

    for (const HpHubInfo& h : kHpHubs) {
        for (int y = h.shelter.y0; y <= h.shelter.y1; ++y) {
            for (int x = h.shelter.x0; x <= h.shelter.x1; ++x) {
                const bool border = (x == h.shelter.x0 || x == h.shelter.x1 ||
                                     y == h.shelter.y0 || y == h.shelter.y1);
                if (!border) continue;
                const bool isDoor = (x == h.doorX && y == h.doorY);
                for (int z = 3; z <= 6; ++z) {
                    if (isDoor && (z == 3 || z == 4)) continue;
                    put_cell(g, sm, x, y, z,
                             z == 3 ? m.ceramic_tile : m.white_ceramic_tile);
                }
            }
        }
        for (int y = h.shelter.y0; y <= h.shelter.y1; ++y)
            for (int x = h.shelter.x0; x <= h.shelter.x1; ++x)
                put_cell(g, sm, x, y, 7, m.concrete);
    }

    const int midY = (s.y0 + s.y1) / 2;
    for (int y = s.y0; y <= s.y1; ++y) {
        for (int x = s.x0; x <= s.x1; ++x) {
            const bool border =
                (x == s.x0 || x == s.x1 || y == s.y0 || y == s.y1);
            if (!border) continue;
            const bool falseWall =
                (x == s.x0 && (y == midY - 1 || y == midY));
            for (int z = 3; z <= 6; ++z) {
                if (falseWall && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        if (z == 4 && (wz == 5 || wz == 6)) {
                            put_bits(g, sm, x, y, z, wz, kHpVentMask, m.tread);
                        } else if (z == 4 && wz == 3) {
                            put_bits(g, sm, x, y, z, wz, kHpGlassX, m.glass);
                        } else {
                            put_bits(g, sm, x, y, z, wz,
                                     hp_rect_mask(0, 0, 0, 7),
                                     m.white_ceramic_tile);
                            put_bits(g, sm, x, y, z, wz,
                                     hp_rect_mask(1, 1, 0, 7), m.plaster);
                        }
                    }
                } else {
                    put_cell(g, sm, x, y, z, m.concrete);
                }
            }
        }
    }
    for (int y = s.y0; y <= s.y1; ++y)
        for (int x = s.x0; x <= s.x1; ++x)
            put_cell(g, sm, x, y, 7, m.concrete);

    const int s2MidY = (s2.y0 + s2.y1) / 2;
    for (int y = s2.y0; y <= s2.y1; ++y)
        for (int x = s2.x0 - 2; x <= s2.x1; ++x)
            for (int wz = 0; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, 2, wz, kHpAllBits, m.asphalt);
    for (int y = s2.y0; y <= s2.y1; ++y) {
        for (int x = s2.x0; x <= s2.x1; ++x) {
            const bool border =
                (x == s2.x0 || x == s2.x1 || y == s2.y0 || y == s2.y1);
            if (!border) continue;
            const bool acidGate =
                (x == s2.x0 && (y == s2MidY - 1 || y == s2MidY));
            for (int z = 3; z <= 6; ++z) {
                if (acidGate && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        const bool slit =
                            (z == 4 && y == s2MidY - 1 && (wz == 3 || wz == 4));
                        put_bits(g, sm, x, y, z, wz, kHpGlassX,
                                 slit ? m.glass : m.rust);
                    }
                } else {
                    put_cell(g, sm, x, y, z, z == 6 ? m.tin : m.asphalt);
                }
            }
        }
    }
    for (int y = s2.y0; y <= s2.y1; ++y)
        for (int x = s2.x0; x <= s2.x1; ++x)
            put_cell(g, sm, x, y, 7, m.asphalt);

    for (const HpStairTower& st : kHpStairs) {
        const int x0 = st.x0;
        const int y0 = st.y0;
        for (int z = 3; z <= 14; ++z) {
            put_cell(g, sm, x0, y0 - 1, z, m.concrete);
            put_cell(g, sm, x0, y0 + 4, z, m.concrete);
            put_cell(g, sm, x0 + 7, y0 - 1, z, m.concrete);
            put_cell(g, sm, x0 + 7, y0 + 4, z, m.concrete);
        }

        for (int f = 0; f < 4; ++f) {
            const int wz = 3 + 2 * f;
            const bool goPosX = (f & 1) == 0;
            const int landX = goPosX ? x0 : (x0 + 6);

            if (f > 0) {
                for (int dy = 0; dy < 4; ++dy) {
                    for (int dx = 0; dx < 2; ++dx) {
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6,
                                 kHpAllBits, m.pipe_metal);
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7,
                                 kHpAllBits, m.tread);
                    }
                }
            }

            const int laneY = goPosX ? y0 : (y0 + 2);
            for (int t = 0; t < 32; ++t) {
                const int topH = wz * kSubDim + kHpStepH[t];
                const int cs = t >> 3;
                const int inC = t & 7;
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
                                 d == 0 ? m.tread : m.dirty_concrete);
                    }
                }
            }
        }
    }
}

}

void hydroponics_declare_rules(World& world, int, std::uint32_t) {
    world.gravity().regime = kHydroponicsGravity;
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
}

void hp_stamp_irrigation_pipes(MacroGrid& g, SubField<CellType>& sm) {
    const HpMats& m = hp_mats();
    for (int ri = 0; ri < 4; ++ri) {
        for (int leg = 0; leg < 2; ++leg) {
            const HpPipeRoute& r = kHpPipeRoutes[ri][leg];
            const int dx = (r.x1 > r.x0) - (r.x1 < r.x0);
            const int dy = (r.y1 > r.y0) - (r.y1 < r.y0);
            const int steps = (r.x1 - r.x0) * dx + (r.y1 - r.y0) * dy;
            const std::uint64_t stripe =
                dx != 0 ? hp_rect_mask(0, 7, 3, 4) : hp_rect_mask(3, 4, 0, 7);
            for (int t = 0; t <= steps; ++t) {
                const int px = r.x0 + dx * t;
                const int py = r.y0 + dy * t;
                bool inHub = false;
                for (const HpHubInfo& h : kHpHubs) {
                    if (px >= h.cx - 2 && px <= h.cx + 2 && py >= h.cy - 2 &&
                        py <= h.cy + 2) {
                        inHub = true;
                        break;
                    }
                }
                if (inHub || hp_in_any_sump(px, py)) continue;
                put_bits(g, sm, px, py, 2, 7, stripe, m.plastic);
            }
        }
    }
}

void hp_stamp_diagonals_and_detail(MacroGrid& g, SubField<CellType>& sm,
                                   int number, std::uint32_t seed) {
    const HpMats& m = hp_mats();
    const std::uint32_t h =
        hash3(static_cast<std::uint32_t>(number), seed, 0x99D1u);

    for (int di = 0; di < 3; ++di) {
        const HpDome& d = kHpDomes[di];
        const bool flip = ((h >> di) & 1u) != 0u;
        const int span = d.outer.x1 - d.outer.x0 - 8;
        for (int step = 0; step <= span; ++step) {
            const int cx = d.outer.x0 + 4 + step;
            const int cy =
                flip ? (d.outer.y1 - 4 - step) : (d.outer.y0 + 4 + step);
            if (cy < d.outer.y0 + 4 || cy > d.outer.y1 - 4) continue;
            for (int w = -1; w <= 1; ++w) {
                put_bits(g, sm, cx, cy + w, kHpCatwalkZ - 1, 6, kHpAllBits,
                         m.pipe_metal);
                put_bits(g, sm, cx, cy + w, kHpCatwalkZ - 1, 7, kHpAllBits,
                         m.tread);
            }
        }
        for (int cx = d.outer.x0 + 6; cx <= d.outer.x1 - 6; cx += 8) {
            if (cx >= d.midX - 2 && cx <= d.midX + 2) continue;
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, cx, d.midY - 2, 3, wz,
                         hp_rect_mask(1, 6, 2, 5),
                         wz == 3 ? m.soil : m.ceramic_tile);
        }
    }

    const int scarDome = static_cast<int>((h >> 4) % 3u);
    const HpDome& sd = kHpDomes[scarDome];
    for (int dx = -1; dx <= 1; ++dx) {
        for (int wz = 0; wz < 3; ++wz)
            put_bits(g, sm, sd.midX + 10 + dx, sd.midY + 3, 3, wz,
                     hp_rect_mask(1, 6, 1, 6), wz == 2 ? m.rust : m.rubble);
    }

    const int ductY = sd.outer.y0 + 10;
    for (int x = sd.outer.x0 + 6; x <= sd.midX - 8; ++x) {
        put_bits(g, sm, x, ductY - 1, 3, 6, kHpAllBits, m.tin);
        put_bits(g, sm, x, ductY - 1, 3, 7, kHpAllBits, m.tin);
        put_bits(g, sm, x, ductY, 4, 7, kHpAllBits,
                 x <= sd.outer.x0 + 7 ? m.wood : m.tread);
    }

    const int roleShift = static_cast<int>((h >> 6) % 3u);
    for (int di = 0; di < 3; ++di) {
        const HpDome& d = kHpDomes[di];
        const int role = (di + roleShift) % 3;
        if (role == 0) {
            for (int bx = d.outer.x0 + 5; bx <= d.outer.x0 + 11; ++bx) {
                for (int wz = 0; wz < 4; ++wz)
                    put_bits(g, sm, bx, d.outer.y0 + 5, 3, wz,
                             hp_rect_mask(1, 6, 1, 6),
                             wz == 3 ? m.soil : m.ceramic_tile);
            }
        } else if (role == 1) {
            for (int dy = -2; dy <= 2; ++dy) {
                if (dy == 0) continue;
                for (int wz = 0; wz < 5; ++wz)
                    put_bits(g, sm, d.outer.x1 - 6, d.midY + 6 + dy, 3, wz,
                             kHpGlassX, wz == 0 ? m.ceramic_tile : m.glass);
            }
        } else {
            for (int dx = -2; dx <= 2; ++dx) {
                for (int wz = 0; wz < 4; ++wz)
                    put_bits(g, sm, d.midX - 8 + dx, d.midY - 6, 3, wz,
                             hp_rect_mask(1, 6, 1, 6),
                             wz == 3 ? m.rust : m.rubble);
            }
            for (int dy = -7; dy <= -6; ++dy)
                for (int dz = 5; dz <= 7; ++dz)
                    put_bits(g, sm, d.midX - 2, d.midY + dy, 10, dz,
                             kHpAllBits, dz == 7 ? m.rubble : m.rust);
        }
    }

    static constexpr int kCorridorDebris[3][2] = {
        {38, 78}, {54, 12}, {114, 62},
    };
    const int debIx = static_cast<int>((h >> 9) % 3u);
    for (int dx = -1; dx <= 1; ++dx) {
        for (int wz = 0; wz < 3; ++wz)
            put_bits(g, sm, kCorridorDebris[debIx][0] + dx,
                     kCorridorDebris[debIx][1], 3, wz,
                     hp_rect_mask(1, 6, 1, 6), wz == 2 ? m.plaster : m.rubble);
    }
}

void hydroponics_apply_rules(World& world, int number, std::uint32_t seed) {
    const HpMats& m = hp_mats();
    const std::uint32_t acidDome =
        hash3(static_cast<std::uint32_t>(number), seed, 0x99A1u) % 3u;

    for (int di = 0; di < 3; ++di) {
        const HpDome& d = kHpDomes[di];
        for (int y = d.sump.y0; y <= d.sump.y1; ++y) {
            for (int x = d.sump.x0; x <= d.sump.x1; ++x) {
                for (int sz = 0; sz < 6; ++sz)
                    for (int sy = 0; sy < kSubDim; sy += 2)
                        for (int sx = 0; sx < kSubDim; sx += 2)
                            put_atom(world, x, y, 1, sx, sy, sz, m.toxic_gas);
            }
        }

        const int x0 = d.outer.x0 + 4;
        const int x1 = d.outer.x1 - 4;
        const int y0 = d.outer.y0 + 10;
        const int y1 = d.outer.y1 - 4;
        for (int y = y0; y <= y1; ++y) {
            if (((y - y0) % 6) != 3) continue;
            if (y >= d.midY - 2 && y <= d.midY + 2) continue;
            for (int x = x0 + 1; x <= x1 - 1; ++x) {
                if (x >= d.midX - 2 && x <= d.midX + 2) continue;
                if (hp_in_rect(x, y, d.sump)) continue;
                const bool acidZone =
                    (static_cast<std::uint32_t>(di) == acidDome)
                        ? (x > d.midX)
                        : (x > d.midX && y > d.midY);
                if (acidZone && (x == d.midX + 3 || x == x1)) continue;
                const CellType liq = acidZone ? m.acid : m.water;
                for (int sy = 1; sy < kSubDim - 1; ++sy)
                    for (int sx = 0; sx < kSubDim; ++sx)
                        put_atom(world, x, y, 3, sx, sy, 0, liq);
            }
        }

        const int tx = d.midX + 7;
        const int ty = d.midY + 7;
        for (int z = 11; z <= 12; ++z)
            for (int sz = 0; sz < kSubDim; sz += 2)
                for (int sy = 0; sy < kSubDim; sy += 2)
                    for (int sx = 0; sx < kSubDim; sx += 2)
                        put_atom(world, tx, ty, z, sx, sy, sz, m.water);

        const int spX = d.midX - 7;
        const int spY = d.midY + 7;
        for (int z = 12; z <= 13; ++z)
            for (int sz = 0; sz < kSubDim; sz += 2)
                for (int sy = 0; sy < kSubDim; sy += 2)
                    for (int sx = 0; sx < kSubDim; sx += 2)
                        put_atom(world, spX, spY, z, sx, sy, sz, m.water);
        for (int z = 5; z <= 6; ++z)
            for (int sz = 0; sz < kSubDim; sz += 2)
                for (int sy = 0; sy < kSubDim; sy += 2)
                    for (int sx = 0; sx < kSubDim; sx += 2)
                        put_atom(world, spX, spY, z, sx, sy, sz, m.toxic_gas);

        const std::uint32_t roleH =
            hash3(static_cast<std::uint32_t>(number), seed, 0x99D1u);
        const int role = (di + static_cast<int>((roleH >> 6) % 3u)) % 3;
        if (role == 1) {
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx)
                    for (int sz = 0; sz < 4; sz += 2)
                        for (int sy = 0; sy < kSubDim; sy += 2)
                            for (int sx = 0; sx < kSubDim; sx += 2)
                                put_atom(world, d.outer.x1 - 8 + dx,
                                         d.midY + 6 + dy, 3, sx, sy, sz,
                                         m.toxic_gas);
        }
    }
}

void generate_hydroponics_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kHpDim; ++z)
        for (int y = 0; y < kHpDim; ++y)
            for (int x = 0; x < kHpDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    const HpRect s1 = hp_pick_s1(number, seed);
    const HpRect s2 = hp_pick_s2(number, seed);
    sm.reserve_pages(240000);
    hp_stamp_base_strata(g, sm);
    hp_stamp_domes_and_ceilings(g, sm);
    hp_stamp_terraces_and_catwalks(g, sm, number, seed);
    hp_stamp_hubs_secret_and_stairs(g, sm, s1, s2);
    hp_stamp_diagonals_and_detail(g, sm, number, seed);
    hp_stamp_irrigation_pipes(g, sm);
}

std::uint32_t hydroponics_doorways(int, std::uint32_t,
                                   std::vector<Doorway>& out) {
    out.clear();
    const auto make_leaf = [](std::uint8_t axis) {
        SubMask m;
        const std::uint64_t bits = axis == 0u ? kHpGlassX : kHpGlassY;
        for (int wz = 0; wz < kSubDim; ++wz) m.words[wz] = bits;
        return m;
    };
    for (const HpHubInfo& h : kHpHubs) {
        Doorway d;
        d.cx = static_cast<std::uint8_t>(h.doorX);
        d.cy = static_cast<std::uint8_t>(h.doorY);
        d.cz = 3u;
        d.h = 2u;
        d.axis = h.doorAxis;
        d.leaf = make_leaf(h.doorAxis);
        out.push_back(d);
    }
    return static_cast<std::uint32_t>(out.size());
}

namespace {

template <class Visit>
void hp_room_plan(int number, std::uint32_t seed, Visit&& visit) {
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
    vShelter[kVerbDrink] = 12;

    std::array<std::int16_t, kVerbCount> vDome{};
    vDome[kVerbEat] = 16;
    vDome[kVerbDrink] = 16;
    vDome[kVerbStore] = 18;

    std::array<std::int16_t, kVerbCount> vGallery{};
    vGallery[kVerbSocial] = 12;
    vGallery[kVerbDrink] = 10;
    vGallery[kVerbToilet] = 12;
    vGallery[kVerbSleep] = 6;

    std::array<std::int16_t, kVerbCount> vLab{};
    vLab[kVerbStore] = 24;
    vLab[kVerbDrink] = 12;
    vLab[kVerbEat] = 8;
    vLab[kVerbSocial] = 8;

    std::array<std::int16_t, kVerbCount> vSanitary{};
    vSanitary[kVerbToilet] = 22;
    vSanitary[kVerbDrink] = 16;
    vSanitary[kVerbSleep] = 6;

    for (const HpHubInfo& h : kHpHubs) {
        decl(h.shelter.x0 + 1, h.shelter.y0 + 1, 3,
             h.shelter.x1 - h.shelter.x0 - 1,
             h.shelter.y1 - h.shelter.y0 - 1, 3, kRoomTagHermetic, vShelter);
    }

    decl(26, 16, 3, 14, 5, 4, 0u, vGallery);
    decl(46, 16, 3, 14, 5, 4, 0u, vGallery);
    decl(34, 92, 3, 16, 6, 4, 0u, vGallery);
    decl(66, 102, 3, 12, 10, 4, 0u, vGallery);

    for (const HpDome& d : kHpDomes) {
        const int w = d.outer.x1 - d.outer.x0 - 4;
        const int h = d.outer.y1 - d.outer.y0 - 12;
        decl(d.outer.x0 + 2, d.outer.y0 + 10, 3, w, h, 7, 0u, vDome);
        decl(d.outer.x0 + 2, d.outer.y0 + 10, kHpCatwalkZ, w, h, 5, 0u, vDome);
        decl(d.outer.x0 + 2, d.outer.y0 + 2, 3, 12, 7, 5, 0u, vLab);
        decl(d.outer.x1 - 13, d.outer.y0 + 2, 3, 12, 7, 5, 0u, vDome);
    }

    decl(26, 74, 3, 16, 14, 5, 0u, vSanitary);
    decl(46, 74, 3, 16, 14, 5, 0u, vLab);
    decl(26, 4, 3, 15, 11, 5, 0u, vSanitary);
    decl(46, 4, 3, 15, 11, 5, 0u, vSanitary);
    decl(88, 52, 3, 7, 22, 5, 0u, vGallery);
    decl(107, 52, 3, 16, 21, 5, 0u, vSanitary);
    decl(66, 58, 3, 12, 12, 5, 0u, vLab);

    const HpRect s1 = hp_pick_s1(number, seed);
    decl(s1.x0 + 1, s1.y0 + 1, 3, s1.x1 - s1.x0 - 1, s1.y1 - s1.y0 - 1, 3, 0u,
         vDome);
    const HpRect s2 = hp_pick_s2(number, seed);
    decl(s2.x0 + 1, s2.y0 + 1, 3, s2.x1 - s2.x0 - 1, s2.y1 - s2.y0 - 1, 3, 0u,
         vLab);
}

inline constexpr int kHpFootSub = 4;
inline constexpr int kHpBodyR = 2;
inline constexpr int kHpBodyH = 8;
inline constexpr int kHpSupportMin = 12;
inline constexpr int kHpMobMinH = 4;
inline constexpr int kHpMobMaxH = 16;
inline constexpr int kHpMobLiftClear = 8;
inline constexpr std::uint32_t kHpResidentPoints = 2u * 84u;
inline constexpr std::uint32_t kHpMobPoints = 32u;

struct HpMobZone {
    HpRect r;
    int z;
};

void hp_atom_xyz(const GravityFrame& f, int a, int b, int u, int w[3]) {
    constexpr int n = kMacroDim * kSubDim;
    w[f.tanA] = wrapi(a, n);
    w[f.tanB] = wrapi(b, n);
    w[f.axis] = wrapi(f.upSign * u, n);
}

bool hp_solid(const World& world, const GravityFrame& f, int a, int b, int u) {
    int w[3];
    hp_atom_xyz(f, a, b, u, w);
    const SubMask& m =
        world.grid().mask(w[0] / kSubDim, w[1] / kSubDim, w[2] / kSubDim);
    const int bit = sub_bit(w[0] % kSubDim, w[1] % kSubDim, w[2] % kSubDim);
    return (m.words[bit / 64] >> (bit % 64)) & 1u;
}

bool hp_clear(const World& world, const GravityFrame& f, int a, int b, int u) {
    if (hp_solid(world, f, a, b, u)) return false;
    int w[3];
    hp_atom_xyz(f, a, b, u, w);
    return sub_material_at(world, w[0] / kSubDim, w[1] / kSubDim, w[2] / kSubDim,
                           w[0] % kSubDim, w[1] % kSubDim,
                           w[2] % kSubDim) == kCellAir;
}

bool hp_supported(const World& world, const GravityFrame& f, int a, int b, int u) {
    int solid = 0;
    for (int db = -2; db < 2; ++db)
        for (int da = -2; da < 2; ++da)
            if (hp_solid(world, f, a + da, b + db, u - 1)) ++solid;
    return solid >= kHpSupportMin;
}

int hp_free_height(const World& world, const GravityFrame& f, int a, int b, int u,
                   int r, int maxH) {
    for (int h = 0; h < maxH; ++h)
        for (int db = -r; db <= r; ++db)
            for (int da = -r; da <= r; ++da)
                if (hp_solid(world, f, a + da, b + db, u + h)) return h;
    return maxH;
}

std::uint16_t hp_mob_fit(const World& world, const GravityFrame& f, int a, int b,
                         int u) {
    std::uint16_t best = 0;
    int bestVolume = 0;
    for (int w = 8; w >= 4; w -= 2) {
        const int h = hp_free_height(world, f, a, b, u, w / 2, kHpMobMaxH);
        if (h >= kHpMobMinH && w * w * h > bestVolume) {
            bestVolume = w * w * h;
            best = spawn_fit(w, h);
        }
    }
    return best;
}

bool hp_foot_in_cell(const World& world, const GravityFrame& f, const int cell[3],
                     int bodyR, int bodyH, int foot[3]) {
    const int a = cell[f.tanA] * kSubDim + kHpFootSub;
    const int b = cell[f.tanB] * kSubDim + kHpFootSub;
    const int u0 = f.upSign > 0 ? cell[f.axis] * kSubDim
                                : -(cell[f.axis] * kSubDim + kSubDim - 1);
    for (int u = u0; u < u0 + kSubDim; ++u) {
        if (!hp_clear(world, f, a, b, u)) continue;
        if (!hp_solid(world, f, a, b, u - 1)) continue;
        if (!hp_supported(world, f, a, b, u)) continue;
        if (hp_free_height(world, f, a, b, u, bodyR, bodyH) < bodyH) continue;
        foot[0] = a;
        foot[1] = b;
        foot[2] = u;
        return true;
    }
    return false;
}

Place hp_foot_place(const GravityFrame& f, const int foot[3]) {
    int w[3];
    hp_atom_xyz(f, foot[0], foot[1], foot[2], w);
    return place_of_atoms(w[0], w[1], w[2]);
}

int hp_lift_distance(const GravityFrame& f, const int cell[3]) {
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

bool hp_sealed(int number, std::uint32_t seed, const int cell[3]) {
    if (hp_in_rect(cell[0], cell[1], hp_pick_s1(number, seed)) ||
        hp_in_rect(cell[0], cell[1], hp_pick_s2(number, seed)))
        return true;
    for (const HpDome& d : kHpDomes)
        if (hp_in_rect(cell[0], cell[1],
                       HpRect{d.midX + kHpSprayerDx, d.midY + kHpSprayerDy,
                              d.midX + kHpSprayerDx + 2, d.midY + kHpSprayerDy + 2}))
            return true;
    return false;
}

bool hp_in_box(const RoomBox& b, const int cell[3]) {
    return wrap_macro(cell[0] - b.x) < b.sx && wrap_macro(cell[1] - b.y) < b.sy &&
           wrap_macro(cell[2] - b.z) < b.sz;
}

std::uint32_t hp_resident_points(const World& world, const GravityFrame& f,
                                 const std::vector<RoomBox>& boxes, int number,
                                 std::uint32_t seed, SpawnPoints& out) {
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
                        claimed = hp_in_box(boxes[j], cell);
                    if (claimed || hp_lift_distance(f, cell) <= kFastShaftR ||
                        hp_sealed(number, seed, cell))
                        continue;
                    int foot[3];
                    if (hp_foot_in_cell(world, f, cell, kHpBodyR, kHpBodyH, foot))
                        cands.push_back(hp_foot_place(f, foot));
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
        const std::uint64_t share = std::uint64_t{kHpResidentPoints} * n;
        quota[i] = std::min<std::uint32_t>(
            n, std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(share / area)));
        rest[i] = share % area;
        sum += quota[i];
    }
    while (sum < kHpResidentPoints) {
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

std::uint32_t hp_mob_points(const World& world, const GravityFrame& f,
                            const std::vector<RoomBox>& boxes, SpawnPoints& out) {
    std::vector<HpMobZone> zones;
    zones.push_back({{0, 0, kHpDim - 1, kHpDim - 1}, kHydroponicsGroundCoord});
    zones.push_back({{0, 0, kHpDim - 1, kHpDim - 1}, kHpCatwalkZ});

    std::vector<std::uint64_t> seen(kMacroCells / 64, 0u);
    std::vector<std::array<int, 3>> cells;
    std::vector<Place> cands;
    for (const HpMobZone& zn : zones)
        for (int y = zn.r.y0; y <= zn.r.y1; ++y)
            for (int x = zn.r.x0; x <= zn.r.x1; ++x) {
                const int cell[3] = {wrap_macro(x), wrap_macro(y), wrap_macro(zn.z)};
                const std::size_t ci = macro_index(cell[0], cell[1], cell[2]);
                if ((seen[ci / 64] >> (ci % 64)) & 1u) continue;
                seen[ci / 64] |= std::uint64_t{1} << (ci % 64);
                if (hp_lift_distance(f, cell) < kHpMobLiftClear) continue;
                bool inRoom = false;
                for (const RoomBox& b : boxes) inRoom = inRoom || hp_in_box(b, cell);
                if (inRoom) continue;
                int foot[3];
                if (!hp_foot_in_cell(world, f, cell, kHpBodyR, kHpMobMinH, foot))
                    continue;
                cells.push_back({cell[0], cell[1], cell[2]});
                cands.push_back(hp_foot_place(f, foot));
            }

    std::vector<std::uint32_t> far(cands.size());
    for (std::size_t i = 0; i < cands.size(); ++i) {
        const int d = hp_lift_distance(f, cells[i].data());
        far[i] = static_cast<std::uint32_t>(d * d);
    }
    std::uint32_t placed = 0u;
    for (std::uint32_t k = 0; k < kHpMobPoints; ++k) {
        std::size_t pick = cands.size();
        for (std::size_t i = 0; i < cands.size(); ++i)
            if (far[i] > 0u && (pick == cands.size() || far[i] > far[pick])) pick = i;
        if (pick == cands.size()) break;
        int foot[3];
        hp_foot_in_cell(world, f, cells[pick].data(), kHpBodyR, kHpMobMinH, foot);
        if (spawn_point(out, cands[pick], SpawnWho::Mob,
                        hp_mob_fit(world, f, foot[0], foot[1], foot[2])))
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

std::uint32_t hydroponics_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t count = 0u;
    std::uint32_t idx = 0u;
    hp_room_plan(number, seed,
                 [&](const RoomBox& b, std::uint16_t tags,
                     const std::array<std::int16_t, kVerbCount>& v) {
                     const std::uint16_t owner =
                         floor_room_owner(seed, number, idx++, tags);
                     if (room_declare(out, &b, 1, tags, owner, v.data()) != kNoRoom)
                         ++count;
                 });
    return count;
}

std::uint32_t hydroponics_points(const World& world, int number, std::uint32_t seed,
                                 SpawnPoints& out) {
    std::vector<RoomBox> boxes;
    hp_room_plan(number, seed,
                 [&](const RoomBox& b, std::uint16_t,
                     const std::array<std::int16_t, kVerbCount>&) {
                     boxes.push_back(b);
                 });
    const GravityFrame f = regime_frame(kHydroponicsGravity);
    const std::uint32_t residents =
        hp_resident_points(world, f, boxes, number, seed, out);
    const std::uint32_t mobs = hp_mob_points(world, f, boxes, out);
    std::printf("[hydroponics] точки: жителей %u, мобов %u\n", residents, mobs);
    return residents + mobs;
}

}
