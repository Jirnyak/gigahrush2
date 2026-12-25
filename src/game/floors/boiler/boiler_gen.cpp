#include "game/floors/boiler/boiler.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/lattice.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

namespace giga::game {

namespace {

struct BoilerMats {
    CellType alcohol;
    CellType asbestos_slate;
    CellType asphalt;
    CellType blood;
    CellType brick;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_steel;
    CellType fire;
    CellType fuel;
    CellType glass;
    CellType lino;
    CellType methane;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType plaster;
    CellType rubble;
    CellType rubble_concrete;
    CellType rubble_glass;
    CellType rubber_floor;
    CellType rust;
    CellType slab_tan;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
};

const BoilerMats& mats() {
    static const BoilerMats m{
        material_row("alcohol"),
        material_row("asbestos_slate"),
        material_row("asphalt"),
        material_row("blood"),
        material_row("brick"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_steel"),
        material_row("fire"),
        material_row("fuel"),
        material_row("glass"),
        material_row("lino"),
        material_row("methane"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("rubble"),
        material_row("rubble_concrete"),
        material_row("rubble_glass"),
        material_row("rubber_floor"),
        material_row("rust"),
        material_row("slab_tan"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water")};
    return m;
}

inline constexpr int kDim = kMacroDim;
inline constexpr int kTierCount = 3;
inline constexpr int kTierWalkZ[kTierCount] = {3, 15, 27};
inline constexpr int kRoomH = 3;
inline constexpr int kVaultCeilZ = 48;
inline constexpr int kMainBoilerX = 48;
inline constexpr int kMainBoilerY = 48;
inline constexpr int kSatEastX = 112;
inline constexpr int kSatEastY = 48;
inline constexpr int kSatNorthX = 48;
inline constexpr int kSatNorthY = 112;
inline constexpr int kTurbineX = 112;
inline constexpr int kTurbineY = 112;

inline constexpr int kBoRampCorners[4][2] = {
    {-11, -11}, { 11, -11}, { 11,  11}, {-11,  11},
};
inline constexpr int kBoRampEdgeDir[4][2] = {
    { 1,  0}, { 0,  1}, {-1,  0}, { 0, -1},
};
inline constexpr int kBoRampOutDir[4][2] = {
    { 0, -1}, { 1,  0}, { 0,  1}, {-1,  0},
};

inline constexpr std::uint64_t kAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kGrateBars = 0x5555555555555555ull;
inline constexpr std::uint64_t kGrateCross = 0xAA55AA55AA55AA55ull;
inline constexpr std::uint64_t kWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kMidY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kVentGrateY = 0x0000005555000000ull;

inline constexpr int kStepH[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    3, 3, 3, 3, 4, 5, 6, 7,
    8, 8, 9, 9, 10, 10, 11, 11,
    11, 11, 11, 11, 12, 13, 14, 15,
};

inline std::uint8_t w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline std::uint32_t bo_seed_salt(std::uint32_t seed, int number) {
    const std::uint32_t s =
        hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                 0xB017E4u);
    return s == 0u ? 0xB017E4u : s;
}

struct BoSeedLayout {
    int quadRot;
    int s1Idx;
    int s2Idx;
    int brokenBridge;
    std::uint32_t gasBits;
    int dioramaHub;
    int satBurst;
    int rampCollapse;
};

inline BoSeedLayout bo_layout_of(std::uint32_t seed, int number) {
    const std::uint32_t s = bo_seed_salt(seed, number);
    return BoSeedLayout{
        static_cast<int>(s & 3u),
        static_cast<int>((s >> 2) % 3u),
        static_cast<int>((s >> 4) % 3u),
        static_cast<int>((s >> 6) & 3u),
        (s >> 8) | 5u,
        static_cast<int>((s >> 12) & 3u),
        static_cast<int>((s >> 16) & 1u),
        static_cast<int>((s >> 17) & 3u),
    };
}

inline int bo_abs(int v) { return v < 0 ? -v : v; }

inline int bo_dispatch_sign(int cy) {
    return cy <= kMainBoilerY ? -1 : 1;
}

inline SubMask wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

void stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                     int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    for (int wz = 0; wz < kSubDim; ++wz) put_bits(g, sm, x, y, z, wz, pat, mat);
}

void stamp_catwalk_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                        int walkZ, bool solidDeck, bool thinBreachable) {
    const int fz = walkZ - 1;
    if (thinBreachable) {
        put_bits(g, sm, x, y, fz, 7, kGrateBars, mats().tread);
        return;
    }
    const std::uint64_t topBits = solidDeck ? kAllBits : kGrateBars;
    const std::uint64_t subBits = solidDeck
        ? kAllBits
        : (kGrateBars & (kEdgeY0 | kEdgeY7 | kMidY34));
    put_bits(g, sm, x, y, fz, 6, subBits, mats().dirty_concrete);
    put_bits(g, sm, x, y, fz, 7, topBits, mats().tread);
}

void stamp_rail_bits(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                     int walkZ, std::uint64_t edgeBits) {
    for (int sz = 0; sz < 4; ++sz)
        put_bits(g, sm, x, y, walkZ, sz, edgeBits, mats().pipe_metal);
}

inline bool bo_in_turbine_pit(int x, int y) {
    return bo_abs(x - kTurbineX) <= 6 && bo_abs(y - kTurbineY) <= 6;
}

void stamp_base_strata_and_vault(MacroGrid& g, SubField<CellType>& sm) {
    const CellType baseMat = mats().dirty_concrete;
    const CellType ceilMat = mats().concrete;
    for (int z = 0; z < kDim; ++z) {
        if (z <= 2) {
            for (int y = 0; y < kDim; ++y)
                for (int x = 0; x < kDim; ++x) {
                    if (z >= 1 && bo_in_turbine_pit(x, y)) continue;
                    put_cell(g, sm, x, y, z, baseMat);
                }
        } else if (z >= kVaultCeilZ) {
            for (int y = 0; y < kDim; ++y)
                for (int x = 0; x < kDim; ++x)
                    put_cell(g, sm, x, y, z, ceilMat);
        }
    }

    for (int y = 0; y < kDim; ++y) {
        for (int x = 0; x < kDim; ++x) {
            if (bo_in_turbine_pit(x, y)) continue;
            const bool rib = ((x & 7) == 0) || ((y & 7) == 0);
            if (rib) put_bits(g, sm, x, y, 2, 7, kAllBits, mats().slab_tan);
        }
    }

    for (int a = 0; a < kDim; ++a) {
        for (int line : {0, 32, 64, 96}) {
            const int local = a & 31;
            const int d = bo_abs(local - 16);
            const int archBot = d >= 12 ? 43 : (d >= 7 ? 45 : 46);
            for (int z = archBot; z < kVaultCeilZ; ++z) {
                const CellType ribMat = z == archBot ? mats().brick : mats().concrete;
                put_cell(g, sm, a, line, z, ribMat);
                put_cell(g, sm, line, a, z, ribMat);
            }
        }
        for (int pipeLine : {10, 22, 74, 86}) {
            for (int wz = 2; wz <= 5; ++wz) {
                put_bits(g, sm, a, pipeLine, 42, wz, kWallY34, mats().pipe_metal);
                put_bits(g, sm, pipeLine, a, 42, wz, kWallX34, mats().pipe_metal);
            }
        }
        for (int waterLine : {12, 20, 76, 84}) {
            for (int zPipe : {6, 18, 30}) {
                for (int wz = 3; wz <= 5; ++wz) {
                    put_bits(g, sm, a, waterLine, zPipe, wz, kEdgeY0, mats().pipe_metal);
                    put_bits(g, sm, waterLine, a, zPipe, wz, kEdgeX0, mats().pipe_metal);
                }
            }
        }
    }

    for (int dy = -12; dy <= 12; ++dy) {
        for (int dx = -12; dx <= 12; ++dx) {
            const int r2 = dx * dx + dy * dy;
            if (r2 >= 121 && r2 <= 144) {
                put_cell(g, sm, kMainBoilerX + dx, kMainBoilerY + dy, 43,
                         mats().asbestos_slate);
                put_cell(g, sm, kMainBoilerX + dx, kMainBoilerY + dy, 44,
                         mats().concrete);
            }
            if (r2 <= 144) {
                put_cell(g, sm, kMainBoilerX + dx, kMainBoilerY + dy, 45,
                         mats().dirty_concrete);
            }
        }
    }
}

void stamp_cylinder_boiler(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                           int rBotSub, int rMidSub, int rTopSub, int zMid,
                           int zTop, int zCeil, bool fourFireboxes,
                           bool alongYOnly) {
    const int cSubX = 4;
    const int cSubY = 4;
    const int fbOuterD = (rBotSub + 4) / kSubDim;
    const int fbInnerD0 = fbOuterD - 2;
    const bool fbAxisX = fourFireboxes || !alongYOnly;
    const bool fbAxisY = fourFireboxes || alongYOnly;
    auto in_firebox = [&](int du, int dv) -> bool {
        if (fbAxisX && bo_abs(dv) <= 1 && bo_abs(du) >= fbInnerD0 &&
            bo_abs(du) <= fbOuterD + 1)
            return true;
        if (fbAxisY && bo_abs(du) <= 1 && bo_abs(dv) >= fbInnerD0 &&
            bo_abs(dv) <= fbOuterD + 1)
            return true;
        return false;
    };
    for (int z = 2; z < zCeil; ++z) {
        const int rSub = z < zMid ? rBotSub : (z < zTop ? rMidSub : rTopSub);
        const int r2 = rSub * rSub;
        const int rCells = (rSub + kSubDim - 1) / kSubDim + 1;
        CellType mat = mats().brick;
        if (z < zMid) {
            mat = (z == 2 || z == 7 || z == 13 || z == 19)
                ? mats().dirty_concrete
                : ((z == 10 || z == 16) ? mats().pipe_metal : mats().brick);
        } else if (z < zTop) {
            mat = (z % 4 == 0) ? mats().pipe_metal
                               : ((z & 1) == 0 ? mats().tin : mats().rust);
        } else {
            mat = (z & 3) == 0 ? mats().pipe_metal : mats().rust;
        }

        for (int dv = -rCells; dv <= rCells; ++dv) {
            for (int du = -rCells; du <= rCells; ++du) {
                if (z >= 3 && z <= 5 && in_firebox(du, dv)) continue;
                const int minDx = du * kSubDim - cSubX;
                const int maxDx = minDx + 7;
                const int minDy = dv * kSubDim - cSubY;
                const int maxDy = minDy + 7;
                const int farX = (minDx * minDx > maxDx * maxDx) ? minDx : maxDx;
                const int farY = (minDy * minDy > maxDy * maxDy) ? minDy : maxDy;
                const int rInner = rSub > 10 ? (rSub - 8) : 0;
                const bool waterBand = (z >= 7 && z <= 18 && rInner > 0);
                const bool glassAxis =
                    z >= 7 && z <= 9 && rInner > 0 && (bo_abs(du) == 0 || bo_abs(dv) == 0);
                if (farX * farX + farY * farY <= r2) {
                    if (waterBand &&
                        farX * farX + farY * farY <= rInner * rInner) {
                        put_cell(g, sm, cx + du, cy + dv, z, mats().water);
                    } else if (glassAxis) {
                        put_cell(g, sm, cx + du, cy + dv, z, mats().glass);
                    } else {
                        put_cell(g, sm, cx + du, cy + dv, z, mat);
                    }
                    continue;
                }
                const int nearX = (minDx <= 0 && maxDx >= 0) ? 0
                                                             : (minDx > 0 ? minDx : maxDx);
                const int nearY = (minDy <= 0 && maxDy >= 0) ? 0
                                                             : (minDy > 0 ? minDy : maxDy);
                if (nearX * nearX + nearY * nearY > r2) continue;

                std::uint64_t slice = 0ull;
                for (int sy = 0; sy < kSubDim; ++sy) {
                    const int dsy = dv * kSubDim + sy - cSubY;
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        const int dsx = du * kSubDim + sx - cSubX;
                        if (dsx * dsx + dsy * dsy <= r2)
                            slice |= std::uint64_t{1} << (sy * kSubDim + sx);
                    }
                }
                if (slice != 0ull) {
                    const CellType rimMat = glassAxis ? mats().glass : mat;
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, cx + du, cy + dv, z, wz, slice, rimMat);
                }
            }
        }
    }

    auto carve_firebox = [&](int axis, int side) {
        const int outerD = (rBotSub + 4) / kSubDim;
        const int innerD0 = outerD - 2;
        const int innerD1 = outerD - 1;
        for (int w = -1; w <= 1; ++w) {
            for (int d = innerD0; d <= innerD1; ++d) {
                const int px = axis == 0 ? (cx + side * d) : (cx + w);
                const int py = axis == 1 ? (cy + side * d) : (cy + w);
                put_bits(g, sm, px, py, 2, 7, kAllBits, mats().rubble);
            }
        }
        const std::uint64_t faceBits = axis == 1
            ? (side > 0 ? kEdgeY7 : kEdgeY0)
            : (side > 0 ? kEdgeX7 : kEdgeX0);
        const std::uint64_t gratePat = axis == 1
            ? (faceBits & kGrateBars)
            : (faceBits & 0x00FF00FF00FF00FFull);
        for (int z = 3; z <= 4; ++z) {
            const int gx = axis == 0 ? (cx + side * outerD) : cx;
            const int gy = axis == 1 ? (cy + side * outerD) : cy;
            for (int wz = 0; wz < kSubDim; ++wz) {
                if ((wz & 1) == 0)
                    put_bits(g, sm, gx, gy, z, wz, gratePat, mats().tread);
            }
        }
        for (int w : {-1, 1}) {
            const int px = axis == 0 ? (cx + side * outerD) : (cx + w);
            const int py = axis == 1 ? (cy + side * outerD) : (cy + w);
            for (int wz = 0; wz < kSubDim; ++wz) {
                put_bits(g, sm, px, py, 5, wz, faceBits, mats().brick);
            }
        }
    };

    if (fourFireboxes) {
        carve_firebox(0, +1);
        carve_firebox(0, -1);
        carve_firebox(1, +1);
        carve_firebox(1, -1);
    } else if (alongYOnly) {
        carve_firebox(1, +1);
        carve_firebox(1, -1);
    } else {
        carve_firebox(0, +1);
        carve_firebox(0, -1);
    }
}

void stamp_spiral_ramp(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                       int brokenBridge, int rampCollapse) {
    const int (*kCorners)[2] = kBoRampCorners;
    const int (*kEdgeDir)[2] = kBoRampEdgeDir;
    const int (*kOutDir)[2] = kBoRampOutDir;

    for (int ci = 0; ci < 4; ++ci) {
        const int pcx = cx + kCorners[ci][0];
        const int pcy = cy + kCorners[ci][1];
        for (int z = 2; z <= 40; ++z) {
            for (int wz = 0; wz < kSubDim; ++wz)
                put_bits(g, sm, pcx, pcy, z, wz, kFixture4x4, mats().pipe_metal);
        }
    }

    for (int turn = 0; turn < 3; ++turn) {
        for (int leg = 0; leg < 4; ++leg) {
            const int zStart = 3 + turn * 12 + leg * 3;
            const int c0x = cx + kCorners[leg][0];
            const int c0y = cy + kCorners[leg][1];

            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    stamp_catwalk_cell(g, sm, c0x + dx, c0y + dy, zStart, true,
                                       false);
                }
            }

            const int dxStep = kEdgeDir[leg][0];
            const int dyStep = kEdgeDir[leg][1];
            const int outX = kOutDir[leg][0];
            const int outY = kOutDir[leg][1];
            const int startX = c0x + dxStep * 2;
            const int startY = c0y + dyStep * 2;
            const int lenCells = 18;
            const int totalSub = lenCells * kSubDim;
            const bool collapsedLeg =
                (rampCollapse == leg && turn == 1);

            for (int s = 0; s < totalSub; ++s) {
                const int topH = zStart * kSubDim + (s * 24) / totalSub;
                const int cellOff = s >> 3;
                const int subOff = s & 7;
                const int bx = startX + dxStep * cellOff;
                const int by = startY + dyStep * cellOff;
                const bool breachSeg = ((cellOff % 5) == 2 || (cellOff % 5) == 3);

                std::uint64_t sliceMask = 0ull;
                if (dxStep != 0) {
                    const int sx = dxStep > 0 ? subOff : (7 - subOff);
                    for (int sy = 0; sy < kSubDim; ++sy) {
                        if (!breachSeg || ((sy & 1) == 0))
                            sliceMask |= std::uint64_t{1} << (sy * kSubDim + sx);
                    }
                } else {
                    const int sy = dyStep > 0 ? subOff : (7 - subOff);
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        if (!breachSeg || ((sx & 1) == 0))
                            sliceMask |= std::uint64_t{1} << (sy * kSubDim + sx);
                    }
                }

                const int lowTh = breachSeg ? topH : (topH - 1);
                for (int lane = 0; lane <= 1; ++lane) {
                    const int lx = bx - outX * lane;
                    const int ly = by - outY * lane;
                    if (collapsedLeg && cellOff >= 6 && cellOff <= 11) {
                        for (int th = lowTh; th <= topH; ++th)
                            put_bits(g, sm, lx, ly, wrap_macro(th >> 3), th & 7,
                                     sliceMask, mats().rubble_concrete);
                        continue;
                    }
                    for (int th = lowTh; th <= topH; ++th) {
                        const CellType mat = th == topH ? mats().tread : mats().dirty_concrete;
                        put_bits(g, sm, lx, ly, wrap_macro(th >> 3), th & 7,
                                 sliceMask, mat);
                    }
                }

                if ((s & 7) == 0) {
                    const std::uint64_t railEdge = outY < 0 ? kEdgeY0
                        : (outY > 0 ? kEdgeY7 : (outX > 0 ? kEdgeX7 : kEdgeX0));
                    for (int rh = 1; rh <= 4; ++rh) {
                        const int th = topH + rh;
                        put_bits(g, sm, bx, by, wrap_macro(th >> 3), th & 7,
                                 railEdge & sliceMask, mats().pipe_metal);
                    }
                }
            }
        }
    }

    const int topDeckZ = 39;
    const int tcX = cx + kCorners[0][0];
    const int tcY = cy + kCorners[0][1];
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) continue;
            stamp_catwalk_cell(g, sm, tcX + dx, tcY + dy, topDeckZ, true, false);
        }
    }
    for (int d = -9; d <= 9; ++d) {
        const bool breach = (bo_abs(d) >= 3 && bo_abs(d) <= 6);
        stamp_catwalk_cell(g, sm, cx + d, cy - 11, topDeckZ, !breach, breach);
        stamp_catwalk_cell(g, sm, cx - 11, cy + d, topDeckZ, !breach, breach);
    }

    for (int t = 1; t < kTierCount; ++t) {
        const int wz = kTierWalkZ[t];
        const bool brW = (t == 1 && brokenBridge == 0);
        const bool brE = (t == 1 && brokenBridge == 1);
        const bool brS = (t == 1 && brokenBridge == 2);
        const bool brN = (t == 1 && brokenBridge == 3);
        for (int u = 22; u <= 36; ++u) {
            const bool breach = (u >= 26 && u <= 32) || (brW && u >= 25 && u <= 33);
            stamp_catwalk_cell(g, sm, u, cy - 11, wz, !breach, breach);
            stamp_catwalk_cell(g, sm, u, cy - 10, wz, !breach, breach);
        }
        for (int u = 60; u <= 74; ++u) {
            const bool breach = (u >= 64 && u <= 70) || (brE && u >= 63 && u <= 71);
            stamp_catwalk_cell(g, sm, u, cy + 10, wz, !breach, breach);
            stamp_catwalk_cell(g, sm, u, cy + 11, wz, !breach, breach);
        }
        for (int v = 22; v <= 36; ++v) {
            const bool breach = (v >= 26 && v <= 32) || (brS && v >= 25 && v <= 33);
            stamp_catwalk_cell(g, sm, cx - 11, v, wz, !breach, breach);
            stamp_catwalk_cell(g, sm, cx - 10, v, wz, !breach, breach);
        }
        for (int v = 60; v <= 74; ++v) {
            const bool breach = (v >= 64 && v <= 70) || (brN && v >= 63 && v <= 71);
            stamp_catwalk_cell(g, sm, cx + 10, v, wz, !breach, breach);
            stamp_catwalk_cell(g, sm, cx + 11, v, wz, !breach, breach);
        }
    }
}

void stamp_lift_vestibule(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                          int hub) {
    const int halfW = 5;
    const CellType hubAccent[4] = {
        mats().ceramic_tile,
        mats().lino,
        mats().door_steel,
        mats().rust,
    };
    const CellType pillarMat = hubAccent[hub & 3];
    const CellType deckMat = hub == 0 ? mats().ceramic_tile
        : (hub == 1 ? mats().slab_tan
                    : (hub == 2 ? mats().rubber_floor : mats().terrazzo));
    for (int z = 2; z < kVaultCeilZ; ++z) {
        for (int dy = -kFastShaftR; dy <= kFastShaftR; ++dy) {
            for (int dx = -kFastShaftR; dx <= kFastShaftR; ++dx) {
                const bool outer = dx == -kFastShaftR || dx == kFastShaftR ||
                                   dy == -kFastShaftR || dy == kFastShaftR;
                put_cell(g, sm, cx + dx, cy + dy, z,
                         outer ? pillarMat : mats().concrete);
            }
        }
        for (int sy : {-halfW, halfW}) {
            for (int sx : {-halfW, halfW}) {
                put_cell(g, sm, cx + sx, cy + sy, z,
                         (z & 3) == 0 ? pillarMat : mats().dirty_concrete);
            }
        }
    }

    for (int d = halfW + 1; d <= halfW + 8; ++d) {
        put_bits(g, sm, cx + d, cy, 2, 7, kWallY34, pillarMat);
        put_bits(g, sm, cx - d, cy, 2, 7, kWallY34, pillarMat);
        put_bits(g, sm, cx, cy + d, 2, 7, kWallX34, pillarMat);
        put_bits(g, sm, cx, cy - d, 2, 7, kWallX34, pillarMat);
    }

    for (int t = 0; t < kTierCount; ++t) {
        const int wz = kTierWalkZ[t];
        const int fz = wz - 1;
        for (int dy = -halfW; dy <= halfW; ++dy) {
            for (int dx = -halfW; dx <= halfW; ++dx) {
                if (dx >= -kFastShaftR && dx <= kFastShaftR &&
                    dy >= -kFastShaftR && dy <= kFastShaftR)
                    continue;
                put_cell(g, sm, cx + dx, cy + dy, fz, mats().dirty_concrete);
                const CellType top = (dx == 0 || dy == 0) ? mats().tread : deckMat;
                put_bits(g, sm, cx + dx, cy + dy, fz, 7, kAllBits, top);
                if (t == 0) {
                    put_cell(g, sm, cx + dx, cy + dy, 7, mats().concrete);
                    put_bits(g, sm, cx + dx, cy + dy, 7, 0, kAllBits,
                             mats().painted_concrete);
                }
            }
        }
        for (int d = -(halfW - 1); d <= (halfW - 1); ++d) {
            put_bits(g, sm, cx + d, cy + halfW, wz + 4, 7, kWallY34, mats().pipe_metal);
            put_bits(g, sm, cx + d, cy - halfW, wz + 4, 7, kWallY34, mats().pipe_metal);
            put_bits(g, sm, cx + halfW, cy + d, wz + 4, 7, kWallX34, mats().pipe_metal);
            put_bits(g, sm, cx - halfW, cy + d, wz + 4, 7, kWallX34, mats().pipe_metal);
            if (t == 0) {
                const int archBot = (bo_abs(d) >= 3) ? 3 : 5;
                for (int az = archBot; az <= 6; ++az) {
                    const CellType am =
                        (az == 3) ? mats().brick : mats().painted_concrete;
                    put_cell(g, sm, cx + d, cy + halfW, az, am);
                    put_cell(g, sm, cx + halfW, cy + d, az, am);
                    put_cell(g, sm, cx + d, cy - halfW, az, am);
                    put_cell(g, sm, cx - halfW, cy + d, az, am);
                }
            }
            if (t > 0 && bo_abs(d) >= 2) {
                stamp_rail_bits(g, sm, cx + d, cy + halfW, wz, kEdgeY7);
                stamp_rail_bits(g, sm, cx + d, cy - halfW, wz, kEdgeY0);
                stamp_rail_bits(g, sm, cx + halfW, cy + d, wz, kEdgeX7);
                stamp_rail_bits(g, sm, cx - halfW, cy + d, wz, kEdgeX0);
            }
        }
    }
}

void stamp_tactical_cover_and_dioramas(MacroGrid& g, SubField<CellType>& sm,
                                       const BoSeedLayout& lay) {
    static constexpr int kArenaCovers[8][3] = {
        {kMainBoilerX + 14, kMainBoilerY - 6, 0},
        {kMainBoilerX + 14, kMainBoilerY + 6, 0},
        {kMainBoilerX - 14, kMainBoilerY - 6, 0},
        {kMainBoilerX - 14, kMainBoilerY + 6, 0},
        {kMainBoilerX - 6, kMainBoilerY + 14, 1},
        {kMainBoilerX + 6, kMainBoilerY + 14, 1},
        {kMainBoilerX - 6, kMainBoilerY - 14, 1},
        {kMainBoilerX + 6, kMainBoilerY - 14, 1},
    };
    for (const auto& c : kArenaCovers) {
        const std::uint64_t pat = c[2] == 0 ? kWallX34 : kWallY34;
        for (int s = -1; s <= 1; ++s) {
            const int px = c[2] == 0 ? c[0] : (c[0] + s);
            const int py = c[2] == 0 ? (c[1] + s) : c[1];
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, px, py, 3, wz, pat,
                         wz == 3 ? mats().tread : mats().brick);
        }
    }

    static constexpr int kDiagShields[4][2] = {
        { 9,  9}, {-9,  9}, { 9, -9}, {-9, -9},
    };
    for (const auto& ds : kDiagShields) {
        const int sx = kMainBoilerX + ds[0];
        const int sy = kMainBoilerY + ds[1];
        for (int wz = 0; wz < 4; ++wz) {
            const CellType smat = wz == 3 ? mats().pipe_metal : mats().brick;
            put_bits(g, sm, sx, sy, 3, wz, kWallX34 | kWallY34, smat);
        }
    }

    std::uint8_t dhx = 0u, dhy = 0u;
    fast_hub_cell(lay.dioramaHub, dhx, dhy);
    const int dcx = static_cast<int>(dhx);
    const int dcy = static_cast<int>(dhy) - 6;
    for (int dx = -1; dx <= 1; ++dx) {
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, dcx + dx, dcy, 3, wz, kWallY34, mats().dirty_concrete);
    }

    const int s1cx = lay.s1Idx == 2 ? 114 : 64;
    const int s1LeadY = lay.s1Idx == 1 ? 74 : 18;
    const int s1LeadDir = lay.s1Idx == 1 ? -1 : 1;
    for (int dx = -1; dx <= 1; ++dx) {
        put_bits(g, sm, s1cx + dx, s1LeadY, 3, 0, kGrateCross, mats().rubble);
        if (dx == 0)
            put_bits(g, sm, s1cx, s1LeadY + s1LeadDir, 3, 0, kFixture4x4,
                     mats().rubble);
    }
}

void stamp_hermetic_dispatch(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                             int dSign) {
    const int doorDy = -dSign * 3;
    for (int dy = -3; dy <= 3; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            const bool isWall = (dx == -4 || dx == 4 || dy == -3 || dy == 3);
            put_bits(g, sm, cx + dx, cy + dy, 2, 7, kAllBits, mats().terrazzo);
            put_cell(g, sm, cx + dx, cy + dy, 6, mats().concrete);
            for (int z = 3; z <= 5; ++z) {
                if (!isWall) {
                    if (z == 5 && (dx == 0 || dy == 0))
                        put_bits(g, sm, cx + dx, cy + dy, 5, 7,
                                 dx == 0 ? kWallX34 : kWallY34, mats().pipe_metal);
                    if (z == 3 && (dx == -3 || dx == 3) && (dy == -2 || dy == 2)) {
                        for (int wz = 0; wz < 2; ++wz)
                            put_bits(g, sm, cx + dx, cy + dy, 3, wz,
                                     kFixture4x4, mats().rust);
                    }
                    continue;
                }
                if (dy == doorDy && dx == 0 && (z == 3 || z == 4)) {
                    continue;
                }
                const bool window = (dy == doorDy && bo_abs(dx) >= 1 && bo_abs(dx) <= 2 && z == 4);
                if (window) {
                    stamp_thin_wall(g, sm, cx + dx, cy + dy, z, 1, mats().glass);
                } else {
                    put_cell(g, sm, cx + dx, cy + dy, z,
                             z == 3 ? mats().brick : mats().painted_concrete);
                    if (z == 3) {
                        put_bits(g, sm, cx + dx, cy + dy, 3, 0, kAllBits, mats().rust);
                    }
                }
            }
        }
    }
}

void stamp_main_arteries(MacroGrid& g, SubField<CellType>& sm) {
    for (int a = 0; a < kDim; ++a) {
        for (int line : {16, 80}) {
            const int nearA = a & 63;
            const bool inLift = (nearA >= 11 && nearA <= 21);
            if (!inLift) {
                put_bits(g, sm, a, line, 2, 7, kAllBits, mats().rubber_floor);
                put_bits(g, sm, a, line + 1, 2, 7, kGrateBars, mats().tread);
                put_bits(g, sm, line, a, 2, 7, kAllBits, mats().rubber_floor);
                put_bits(g, sm, line + 1, a, 2, 7, kGrateBars, mats().tread);

                const bool breachSpan = (nearA >= 42 && nearA <= 52);
                const bool sideOpen = (nearA >= 28 && nearA <= 38) || (nearA >= 56 && nearA <= 62);
                for (int t = 1; t < kTierCount; ++t) {
                    const int wz = kTierWalkZ[t];
                    stamp_catwalk_cell(g, sm, a, line, wz, false, breachSpan);
                    stamp_catwalk_cell(g, sm, a, line + 1, wz, false, breachSpan);
                    stamp_catwalk_cell(g, sm, line, a, wz, false, breachSpan);
                    stamp_catwalk_cell(g, sm, line + 1, a, wz, false, breachSpan);
                    if (!sideOpen) {
                        stamp_rail_bits(g, sm, a, line, wz, kEdgeY0);
                        stamp_rail_bits(g, sm, a, line + 1, wz, kEdgeY7);
                        stamp_rail_bits(g, sm, line, a, wz, kEdgeX0);
                        stamp_rail_bits(g, sm, line + 1, a, wz, kEdgeX7);
                    }
                }
            }
        }
    }
}

void stamp_satellite_galleries(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                               int satBurst) {
    for (int t = 1; t < kTierCount; ++t) {
        const int wz = kTierWalkZ[t];
        for (int dv = -8; dv <= 8; ++dv) {
            for (int du = -8; du <= 8; ++du) {
                const int adx = bo_abs(du);
                const int ady = bo_abs(dv);
                const int m = adx > ady ? adx : ady;
                if (m == 7 || m == 8) {
                    const bool breach = (m == 7) && ((du + dv) & 3) == 0;
                    stamp_catwalk_cell(g, sm, cx + du, cy + dv, wz, !breach, breach);
                }
            }
        }
        for (int u = 9; u <= 22; ++u) {
            const bool breach = (u >= 13 && u <= 18);
            stamp_catwalk_cell(g, sm, cx - u, cy, wz, !breach, breach);
            stamp_catwalk_cell(g, sm, cx - u, cy + 1, wz, !breach, breach);
            stamp_catwalk_cell(g, sm, cx, cy - u, wz, !breach, breach);
            stamp_catwalk_cell(g, sm, cx + 1, cy - u, wz, !breach, breach);
        }
    }

    const int burstLeg = satBurst & 3;
    const int (*kCorners)[2] = kBoRampCorners;
    const int bx = cx + kCorners[burstLeg][0];
    const int by = cy + kCorners[burstLeg][1];
    for (int z = 30; z <= 44; ++z) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0) continue;
                put_cell(g, sm, bx + dx, by + dy, z, mats().rubble);
            }
        }
    }
}

void stamp_turbine_pit_and_coal(MacroGrid& g, SubField<CellType>& sm) {
    for (int dy = -6; dy <= 6; ++dy) {
        for (int dx = -6; dx <= 6; ++dx) {
            const int px = kTurbineX + dx;
            const int py = kTurbineY + dy;
            put_cell(g, sm, px, py, 0, mats().asphalt);
        }
    }

    auto stamp_pit_stairs = [&](int x0, int y0, int dxStep, int dyStep) {
        for (int s = 0; s < 16; ++s) {
            const int topH = 8 + s;
            const int cellOff = s >> 3;
            const int subOff = s & 7;
            const int bx = x0 + dxStep * cellOff;
            const int by = y0 + dyStep * cellOff;
            std::uint64_t mask = 0ull;
            if (dxStep != 0) {
                const int sx = dxStep > 0 ? subOff : (7 - subOff);
                for (int sy = 0; sy < kSubDim; ++sy)
                    mask |= std::uint64_t{1} << (sy * kSubDim + sx);
            } else {
                const int sy = dyStep > 0 ? subOff : (7 - subOff);
                for (int sx = 0; sx < kSubDim; ++sx)
                    mask |= std::uint64_t{1} << (sy * kSubDim + sx);
            }
            for (int lane = 0; lane < 2; ++lane) {
                const int lx = dxStep != 0 ? bx : (bx + lane);
                const int ly = dyStep != 0 ? (by + lane) : by;
                for (int h = 8; h <= topH; ++h) {
                    const CellType mat = h == topH ? mats().tread : mats().dirty_concrete;
                    put_bits(g, sm, lx, ly, h >> 3, h & 7, mask, mat);
                }
            }
        }
    };
    stamp_pit_stairs(kTurbineX - 5, kTurbineY - 1, -1, 0);
    stamp_pit_stairs(kTurbineX + 5, kTurbineY - 1, +1, 0);
    stamp_pit_stairs(kTurbineX - 1, kTurbineY - 5, 0, -1);

    for (int dx = -4; dx <= 4; ++dx) {
        for (int dy = -2; dy <= 2; ++dy) {
            const bool core = (bo_abs(dy) <= 1);
            const int maxZ = core ? 5 : 4;
            for (int z = 1; z <= maxZ; ++z) {
                const CellType mat = (dx == 0 || dx == -4 || dx == 4)
                    ? mats().pipe_metal
                    : (z == maxZ ? mats().rust : mats().tin);
                put_cell(g, sm, kTurbineX + dx, kTurbineY + dy, z, mat);
            }
        }
    }
    for (int dx = -6; dx <= 6; ++dx) {
        stamp_catwalk_cell(g, sm, kTurbineX + dx, kTurbineY - 4, 3, false, false);
        stamp_catwalk_cell(g, sm, kTurbineX + dx, kTurbineY + 4, 3, false, false);
    }

    for (int y = 92; y <= 102; ++y) {
        for (int x = 92; x <= 102; ++x) {
            const bool border = (x == 92 || x == 102 || y == 92 || y == 102);
            if (border) {
                if (x == 97 && y == 102) continue;
                put_cell(g, sm, x, y, 3, mats().asbestos_slate);
                put_cell(g, sm, x, y, 4, mats().rust);
                continue;
            }
            const int dx = bo_abs(x - 97);
            const int dy = bo_abs(y - 97);
            const int m = dx > dy ? dx : dy;
            const int h = m <= 1 ? 6 : (m <= 2 ? 5 : (m <= 3 ? 4 : 3));
            for (int z = 3; z <= h; ++z)
                put_cell(g, sm, x, y, z, mats().rubble);
        }
    }
    for (int y = 95; y <= 99; ++y) {
        for (int x = 95; x <= 99; ++x) {
            if (x == 95 || x == 99 || y == 95 || y == 99) {
                for (int z = 10; z <= 14; ++z)
                    put_cell(g, sm, x, y, z, mats().rust);
            }
        }
    }

    for (int y = 57; y <= 104; ++y) {
        const bool breach = (y >= 72 && y <= 76);
        for (int x = 111; x <= 113; ++x) {
            stamp_catwalk_cell(g, sm, x, y, kTierWalkZ[1], !breach, breach);
        }
        if (y != 80 && y != 81) {
            stamp_rail_bits(g, sm, 111, y, kTierWalkZ[1], kEdgeX0);
        }
        stamp_rail_bits(g, sm, 113, y, kTierWalkZ[1], kEdgeX7);
    }
    for (int x = 99; x <= 110; ++x) {
        stamp_catwalk_cell(g, sm, x, 80, kTierWalkZ[1], true, false);
        stamp_catwalk_cell(g, sm, x, 81, kTierWalkZ[1], true, false);
        stamp_rail_bits(g, sm, x, 80, kTierWalkZ[1], kEdgeY0);
        stamp_rail_bits(g, sm, x, 81, kTierWalkZ[1], kEdgeY7);
    }
}

void stamp_methane_traps(MacroGrid& g, SubField<CellType>& sm) {
    for (int y0 : {23, 68}) {
        for (int y = y0; y <= y0 + 5; ++y) {
            for (int x = 35; x <= 61; ++x) {
                put_cell(g, sm, x, y, 14, mats().dirty_concrete);
                put_bits(g, sm, x, y, 14, 7, kAllBits, mats().tread);
                const bool skirt = (x == 35 || x == 61 || y == y0 || y == y0 + 5);
                if (skirt) put_cell(g, sm, x, y, 13, mats().asbestos_slate);
            }
        }
    }
    for (int x0 : {23, 68}) {
        for (int y = 35; y <= 61; ++y) {
            for (int x = x0; x <= x0 + 5; ++x) {
                put_cell(g, sm, x, y, 26, mats().dirty_concrete);
                put_bits(g, sm, x, y, 26, 7, kAllBits, mats().tread);
                const bool skirt = (x == x0 || x == x0 + 5 || y == 35 || y == 61);
                if (skirt) put_cell(g, sm, x, y, 25, mats().asbestos_slate);
            }
        }
    }
    for (const auto& sc : {std::pair<int, int>{kSatEastX, kSatEastY},
                           std::pair<int, int>{kSatNorthX, kSatNorthY}}) {
        for (int dy = -8; dy <= 8; ++dy) {
            for (int dx = -8; dx <= 8; ++dx) {
                const int r2 = dx * dx + dy * dy;
                if (r2 <= 64)
                    put_cell(g, sm, sc.first + dx, sc.second + dy, 40,
                             mats().dirty_concrete);
                if (r2 >= 49 && r2 <= 64)
                    put_cell(g, sm, sc.first + dx, sc.second + dy, 39,
                             mats().asbestos_slate);
            }
        }
    }
}

void stamp_switchback_tower(MacroGrid& g, SubField<CellType>& sm, int x0, int y0) {
    for (int z = 2; z <= kTierWalkZ[2]; ++z) {
        for (int px : {x0, x0 + 7}) {
            for (int py : {y0, y0 + 3}) {
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, px, py, z, wz, kFixture4x4, mats().pipe_metal);
            }
        }
    }

    for (int f = 0; f < 12; ++f) {
        const int wz = kTierWalkZ[0] + 2 * f;
        const bool goPosX = (f & 1) == 0;
        const int landX = goPosX ? x0 : (x0 + 6);

        for (int dy = 0; dy < 4; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6, kAllBits,
                         mats().dirty_concrete);
                put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7, kAllBits,
                         mats().tread);
            }
        }

        const int laneY = goPosX ? y0 : (y0 + 2);
        for (int t = 0; t < 32; ++t) {
            const int topH = wz * kSubDim + kStepH[t];
            const int cs = t >> 3;
            const int inC = t & 7;
            const int fx = goPosX ? (x0 + 2 + cs) : (x0 + 5 - cs);
            const int sx = goPosX ? inC : (7 - inC);
            std::uint64_t colMask = 0ull;
            for (int sy = 0; sy < kSubDim; ++sy)
                colMask |= std::uint64_t{1} << (sy * kSubDim + sx);

            for (int row = 0; row < 2; ++row) {
                for (int th = topH - 1; th <= topH; ++th) {
                    const CellType mat = th == topH ? mats().tread : mats().dirty_concrete;
                    put_bits(g, sm, fx, laneY + row, wrap_macro(th >> 3), th & 7,
                             colMask, mat);
                }
            }
        }
    }

    const int topZ = kTierWalkZ[2];
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 6, kAllBits,
                     mats().dirty_concrete);
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 7, kAllBits, mats().tread);
        }
    }
}

void stamp_secrets(MacroGrid& g, SubField<CellType>& sm,
                   const BoSeedLayout& lay) {
    const int s1x0 = lay.s1Idx == 2 ? 111 : 61;
    const int s1y0 = lay.s1Idx == 1 ? 75 : 11;
    const int s1FrontY = lay.s1Idx == 1 ? s1y0 : (s1y0 + 6);
    const int s1VentX = s1x0 + 3;
    for (int y = s1y0; y <= s1y0 + 6; ++y) {
        for (int x = s1x0; x <= s1x0 + 6; ++x) {
            const bool outer = (x == s1x0 || x == s1x0 + 6 || y == s1y0 || y == s1y0 + 6);
            put_cell(g, sm, x, y, 6, mats().dirty_concrete);
            if (!outer) {
                put_bits(g, sm, x, y, 2, 7, kAllBits, mats().terrazzo);
            } else if (y == s1FrontY && x > s1x0 && x < s1x0 + 6) {
                for (int z = 3; z <= 5; ++z) {
                    if (x == s1VentX && z == 5) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            if ((wz & 1) == 0)
                                put_bits(g, sm, x, y, z, wz, kVentGrateY,
                                         mats().tread);
                        }
                    } else if (x == s1VentX && z == 4) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            put_bits(g, sm, x, y, z, wz, kWallY34,
                                     (wz == 2 || wz == 3) ? mats().glass
                                                          : mats().plaster);
                        }
                    } else {
                        const CellType thinMat = ((x + z) & 1) == 0
                            ? mats().plaster
                            : mats().brick;
                        stamp_thin_wall(g, sm, x, y, z, 1, thinMat);
                    }
                }
            } else {
                for (int z = 3; z <= 5; ++z)
                    put_cell(g, sm, x, y, z,
                             z == 3 ? mats().brick : mats().concrete);
            }
        }
    }

    if (lay.s2Idx == 2) {
        for (int x = 42; x <= 54; ++x) {
            for (int y = 13; y <= 19; ++y) {
                const bool sideWall = (y == 13 || y == 19);
                put_cell(g, sm, x, y, 6, mats().dirty_concrete);
                if (sideWall) {
                    for (int z = 3; z <= 5; ++z)
                        put_cell(g, sm, x, y, z, mats().asphalt);
                    continue;
                }
                put_bits(g, sm, x, y, 2, 7, kAllBits, mats().asphalt);
                for (int z = 3; z <= 5; ++z) {
                    if (x == 48 && y >= 14 && y <= 18) {
                        const CellType acidWall = ((y + z) & 1) == 0 ? mats().rust
                                                                     : mats().tin;
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool eyeSlit =
                                (y == 16 && z == 4 && (wz == 2 || wz == 3));
                            put_bits(g, sm, x, y, z, wz, kWallX34,
                                     eyeSlit ? mats().glass : acidWall);
                        }
                    }
                }
            }
        }
        put_bits(g, sm, 45, 16, 3, 0, 0x0042240000244200ull,
                 mats().rubble_glass);
        put_bits(g, sm, 44, 16, 3, 0, 0x00000000000000FFull,
                 mats().pipe_metal);
    } else {
        const int s2x0 = lay.s2Idx == 1 ? 77 : 13;
        for (int y = 42; y <= 54; ++y) {
            for (int x = s2x0; x <= s2x0 + 6; ++x) {
                const bool sideWall = (x == s2x0 || x == s2x0 + 6);
                put_cell(g, sm, x, y, 6, mats().dirty_concrete);
                if (sideWall) {
                    for (int z = 3; z <= 5; ++z)
                        put_cell(g, sm, x, y, z, mats().asphalt);
                    continue;
                }
                put_bits(g, sm, x, y, 2, 7, kAllBits, mats().asphalt);
                for (int z = 3; z <= 5; ++z) {
                    if (y == 48 && x > s2x0 && x < s2x0 + 6) {
                        const CellType acidWall = ((x + z) & 1) == 0 ? mats().rust
                                                                     : mats().tin;
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool eyeSlit =
                                (x == s2x0 + 3 && z == 4 && (wz == 2 || wz == 3));
                            put_bits(g, sm, x, y, z, wz, kWallY34,
                                     eyeSlit ? mats().glass : acidWall);
                        }
                    }
                }
            }
        }
        put_bits(g, sm, s2x0 + 3, 45, 3, 0, 0x0042240000244200ull,
                 mats().rubble_glass);
        put_bits(g, sm, s2x0 + 3, 44, 3, 0, 0x0101010101010101ull,
                 mats().pipe_metal);
    }
    static constexpr int kGlassChoke[4][2] = {
        {48, 22}, {48, 74}, {22, 48}, {74, 48},
    };
    for (const auto& gc : kGlassChoke) {
        if (g.mask(gc[0], gc[1], 3).empty()) {
            put_bits(g, sm, gc[0], gc[1], 3, 0, 0x0042240000244200ull,
                     mats().rubble_glass);
        }
    }
}

void stamp_workshop_and_pump(MacroGrid& g, SubField<CellType>& sm) {
    for (int y = 100; y <= 112; ++y) {
        for (int x = 74; x <= 86; ++x) {
            put_bits(g, sm, x, y, 2, 7, kAllBits, mats().slab_tan);
            const bool lowBorder = (x == 74 || x == 86 || y == 100 || y == 112);
            if (lowBorder && bo_abs(x - 80) > 2 && bo_abs(y - 106) > 2) {
                for (int wz = 0; wz < 4; ++wz)
                    put_bits(g, sm, x, y, 3, wz, kAllBits, mats().brick);
            }
        }
    }
    for (int y = 3; y <= 9; ++y) {
        for (int x = 28; x <= 36; ++x) {
            put_bits(g, sm, x, y, 2, 7, kAllBits, mats().ceramic_tile);
        }
    }
    for (int x = 68; x <= 73; ++x) {
        for (int z = 3; z <= 5; ++z) {
            put_cell(g, sm, x, 9, z,
                     z == 3 ? mats().ceramic_tile : mats().painted_concrete);
        }
        for (int y = 10; y <= 15; ++y) {
            put_bits(g, sm, x, y, 2, 7, kAllBits, mats().ceramic_tile);
        }
    }
}

void stamp_upper_east_collector(MacroGrid& g, SubField<CellType>& sm) {
    const int wz = kTierWalkZ[2];
    const int fz = wz - 1;
    for (int x = 71; x <= 93; ++x) {
        for (int y = 32; y <= 38; ++y) {
            put_cell(g, sm, x, y, fz, mats().dirty_concrete);
            const CellType topMat = (y == 35) ? mats().tread : mats().slab_tan;
            put_bits(g, sm, x, y, fz, 7, kAllBits, topMat);
        }
        stamp_rail_bits(g, sm, x, 32, wz, kEdgeY0);
        stamp_rail_bits(g, sm, x, 38, wz, kEdgeY7);
    }

    for (int x = 71; x <= 93; ++x) {
        const bool pillar = (x == 73 || x == 77 || x == 81 || x == 85 ||
                             x == 89 || x == 93);
        for (int z = 23; z <= 36; ++z) {
            const bool breachPanel =
                (x == 79 || x == 80) && (z >= 27 && z <= 29);
            const bool windowGap =
                !pillar && !breachPanel && (z == 28 || z == 29) && ((x & 1) == 0);
            if (breachPanel) {
                if (x == 79 && z == 28) {
                    for (int wzs = 0; wzs < kSubDim; ++wzs)
                        put_bits(g, sm, x, 30, z, wzs, kWallY34,
                                 (wzs == 2 || wzs == 3) ? mats().glass
                                                        : mats().plaster);
                } else {
                    stamp_thin_wall(g, sm, x, 30, z, 1, mats().plaster);
                }
            } else if (!windowGap) {
                const CellType wm =
                    (z == 26 || z == 31) ? mats().pipe_metal
                                         : (z <= 28 ? mats().brick
                                                    : mats().dirty_concrete);
                put_cell(g, sm, x, 30, z, wm);
            } else {
                stamp_thin_wall(g, sm, x, 30, z, 1, mats().glass);
            }
            if (pillar) {
                put_cell(g, sm, x, 31, z,
                         (z & 3) == 0 ? mats().pipe_metal : mats().brick);
                put_cell(g, sm, x, 39, z,
                         (z & 3) == 0 ? mats().pipe_metal : mats().brick);
            }
        }
        if (pillar) {
            for (int y = 31; y <= 39; ++y) {
                put_cell(g, sm, x, y, 32, mats().dirty_concrete);
                put_bits(g, sm, x, y, 32, 0, kAllBits, mats().pipe_metal);
            }
        }
        for (int wzPipe = 2; wzPipe <= 5; ++wzPipe) {
            put_bits(g, sm, x, 31, 30, wzPipe, kWallY34, mats().pipe_metal);
            put_bits(g, sm, x, 39, 30, wzPipe, kWallY34, mats().pipe_metal);
        }
    }

    for (int y = 29; y <= 41; ++y) {
        for (int z = 23; z <= 36; ++z) {
            const bool ductPass = (y >= 34 && y <= 36 && z >= 27 && z <= 29);
            if (ductPass) continue;
            const CellType bm =
                (z == 26 || z == 30 || z == 34) ? mats().pipe_metal
                                                : ((y & 3) == 0 ? mats().brick
                                                                : mats().concrete);
            put_cell(g, sm, 93, y, z, bm);
        }
    }

    for (int z = 24; z <= 35; ++z) {
        for (int y = 33; y <= 37; ++y) {
            for (int x = 83; x <= 88; ++x) {
                const bool edge = (x == 83 || x == 88 || y == 33 || y == 37);
                const bool sight = (x == 83 && y == 35 && z == 28);
                if (sight) {
                    stamp_thin_wall(g, sm, x, y, z, 0, mats().glass);
                    continue;
                }
                if (!edge && z >= 27 && z <= 33) continue;
                const CellType cm =
                    (z == 27 || z == 31 || z == 35) ? mats().pipe_metal
                                                    : ((x + z) & 1 ? mats().rust
                                                                   : mats().tin);
                put_cell(g, sm, x, y, z, cm);
            }
        }
    }
    for (int y = 31; y <= 39; ++y) {
        for (int x = 71; x <= 93; ++x) {
            put_cell(g, sm, x, y, 36, mats().concrete);
        }
    }
}

}

void boiler_declare_rules(World& world, int, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kBoilerGravity;
}

void boiler_apply_rules(World& world, int number, std::uint32_t seed) {
    const BoSeedLayout lay = bo_layout_of(seed, number);
    const MacroGrid& g = world.grid();
    const CellType fireMat = mats().fire;
    const CellType methaneMat = mats().methane;
    const CellType waterMat = mats().water;
    const CellType bloodMat = mats().blood;

    auto pour_firebox = [&](int cx, int cy, int axis, int side, int innerD0) {
        const int px = wrap_macro(axis == 0 ? (cx + side * innerD0) : cx);
        const int py = wrap_macro(axis == 1 ? (cy + side * innerD0) : cy);
        for (int sz = 0; sz < 2; ++sz) {
            for (int sy = 2; sy < 6; ++sy) {
                for (int sx = 2; sx < 6; ++sx) {
                    const int b = (sz << 6) | (sy << 3) | sx;
                    if (g.mask(px, py, 3).test(b)) continue;
                    put_atom(world, px, py, 3, sx, sy, sz, fireMat);
                }
            }
        }
    };

    pour_firebox(kMainBoilerX, kMainBoilerY, 0, +1, 5);
    pour_firebox(kMainBoilerX, kMainBoilerY, 0, -1, 5);
    pour_firebox(kMainBoilerX, kMainBoilerY, 1, +1, 5);
    pour_firebox(kMainBoilerX, kMainBoilerY, 1, -1, 5);

    auto pour_gas_cell = [&](int x, int y, int z) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        if (!g.mask(wx, wy, wz).empty()) return;
        for (int sz = 4; sz < kSubDim; ++sz) {
            for (int sy = 0; sy < kSubDim; ++sy) {
                for (int sx = 0; sx < kSubDim; ++sx) {
                    put_atom(world, wx, wy, wz, sx, sy, sz, methaneMat);
                }
            }
        }
    };

    if ((lay.gasBits & 1u) != 0u) {
        for (int y = 24; y <= 27; ++y)
            for (int x = 42; x <= 54; ++x) pour_gas_cell(x, y, 13);
    } else {
        for (int y = 69; y <= 72; ++y)
            for (int x = 42; x <= 54; ++x) pour_gas_cell(x, y, 13);
    }
    if ((lay.gasBits & 4u) != 0u) {
        for (int y = 42; y <= 54; ++y)
            for (int x = 69; x <= 72; ++x) pour_gas_cell(x, y, 25);
    } else {
        for (int y = 42; y <= 54; ++y)
            for (int x = 24; x <= 27; ++x) pour_gas_cell(x, y, 25);
    }
    for (int dy = -9; dy <= 9; ++dy) {
        for (int dx = -9; dx <= 9; ++dx) {
            const int r2 = dx * dx + dy * dy;
            if (r2 >= 36 && r2 <= 81)
                pour_gas_cell(kMainBoilerX + dx, kMainBoilerY + dy, 44);
        }
    }

    for (int dy = -6; dy <= 6; ++dy) {
        for (int dx = -6; dx <= 6; ++dx) {
            const int px = wrap_macro(kTurbineX + dx);
            const int py = wrap_macro(kTurbineY + dy);
            if (!g.mask(px, py, 1).empty()) continue;
            for (int sz = 0; sz < 2; ++sz) {
                for (int sy = 0; sy < kSubDim; ++sy) {
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        put_atom(world, px, py, 1, sx, sy, sz, waterMat);
                    }
                }
            }
        }
    }

    std::uint8_t dhx = 0u, dhy = 0u;
    fast_hub_cell(lay.dioramaHub, dhx, dhy);
    const int dcx = static_cast<int>(dhx);
    const int dcy = static_cast<int>(dhy) - 7;
    for (int sy = 2; sy <= 5; ++sy) {
        for (int sx = 2; sx <= 5; ++sx) {
            put_atom(world, dcx - 1, dcy, 3, sx, sy, 0, bloodMat);
            put_atom(world, dcx + 1, dcy, 3, sx, sy, 0, bloodMat);
        }
    }
    const int s1cx = lay.s1Idx == 2 ? 114 : 64;
    const int s1LeadY = lay.s1Idx == 1 ? 74 : 18;
    const int s1LeadDir = lay.s1Idx == 1 ? -1 : 1;
    for (int sy = 1; sy <= 6; ++sy) {
        put_atom(world, s1cx, s1LeadY, 3, 3, sy, 0, bloodMat);
        put_atom(world, s1cx, s1LeadY + s1LeadDir, 3, 4, sy, 0, bloodMat);
    }

    auto pour_slick = [&](int tx, int ty, int tz, CellType liquid) {
        const int wx = wrap_macro(tx);
        const int wy = wrap_macro(ty);
        if (g.mask(wx, wy, tz - 1).empty()) return;
        const SubMask& m = g.mask(wx, wy, tz);
        for (int sy = 2; sy <= 5; ++sy) {
            for (int sx = 2; sx <= 5; ++sx) {
                if (((sx + sy) & 1) != 0) continue;
                const int b = (sy << 3) | sx;
                if (m.test(b)) continue;
                put_atom(world, wx, wy, tz, sx, sy, 0, liquid);
            }
        }
    };

    for (int fy = 36; fy <= 38; ++fy)
        for (int fx = 72; fx <= 74; ++fx)
            pour_slick(fx, fy, 3, mats().fuel);
    pour_slick(kSatEastX - 10, kSatEastY, 3, mats().fuel);
    pour_slick(kSatNorthX, kSatNorthY - 10, 3, mats().fuel);

    if (lay.s2Idx == 2) {
        pour_slick(45, 16, 3, mats().blood);
        pour_slick(46, 16, 3, mats().alcohol);
    } else {
        const int s2cx = lay.s2Idx == 1 ? 80 : 16;
        pour_slick(s2cx, 45, 3, mats().blood);
        pour_slick(s2cx, 46, 3, mats().alcohol);
    }
    pour_slick(79, 32, kTierWalkZ[2], mats().alcohol);
}

void generate_boiler_floor(World& world, int number, std::uint32_t seed) {
    const BoSeedLayout lay = bo_layout_of(seed, number);
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();

    sm.reserve_pages(240000);
    for (int z = 0; z < kDim; ++z)
        for (int y = 0; y < kDim; ++y)
            for (int x = 0; x < kDim; ++x) put_cell(g, sm, x, y, z, kCellAir);
    stamp_base_strata_and_vault(g, sm);

    stamp_cylinder_boiler(g, sm, kMainBoilerX, kMainBoilerY, 56, 44, 28, 20, 34,
                          kVaultCeilZ, true, false);
    stamp_spiral_ramp(g, sm, kMainBoilerX, kMainBoilerY, lay.brokenBridge,
                      lay.rampCollapse);

    stamp_cylinder_boiler(g, sm, kSatEastX, kSatEastY, 38, 30, 22, 16, 28, 40,
                          false, false);
    stamp_cylinder_boiler(g, sm, kSatNorthX, kSatNorthY, 38, 30, 22, 16, 28, 40,
                          false, true);
    stamp_satellite_galleries(g, sm, kSatEastX, kSatEastY, lay.satBurst);
    stamp_satellite_galleries(g, sm, kSatNorthX, kSatNorthY, lay.satBurst);

    stamp_turbine_pit_and_coal(g, sm);
    stamp_methane_traps(g, sm);
    stamp_main_arteries(g, sm);

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        stamp_lift_vestibule(g, sm, cx, cy, hub);
        const int dSign = bo_dispatch_sign(cy);
        stamp_hermetic_dispatch(g, sm, cx, cy + dSign * 11, dSign);
    }

    stamp_switchback_tower(g, sm, 28, 14);
    stamp_switchback_tower(g, sm, 92, 14);
    stamp_switchback_tower(g, sm, 28, 78);
    stamp_switchback_tower(g, sm, 92, 78);

    stamp_workshop_and_pump(g, sm);
    stamp_upper_east_collector(g, sm);
    stamp_secrets(g, sm, lay);
    stamp_tactical_cover_and_dioramas(g, sm, lay);
}

std::uint32_t boiler_doorways(int, std::uint32_t, std::vector<Doorway>& out) {
    const SubMask leafY = wall_section(1);
    std::uint32_t n = 0u;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        const int dSign = bo_dispatch_sign(cy);
        out.push_back(Doorway{w8(cx), w8(cy + dSign * 8), 3u, 2u, 1u, leafY});
        ++n;
    }
    return n;
}

namespace {

template <class Plan>
void bo_room_plan(int number, std::uint32_t seed, Plan&& plan) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);

        for (int t = 0; t < kTierCount; ++t) {
            std::int16_t declLift[kVerbCount] = {};
            declLift[kVerbStore] = 10;
            declLift[kVerbSocial] = 6;
            const std::uint8_t z0 = static_cast<std::uint8_t>(kTierWalkZ[t]);
            const RoomBox ring[4] = {
                RoomBox{w8(cx - 4), w8(cy - 4), z0, 9u, 3u, kRoomH},
                RoomBox{w8(cx - 4), w8(cy + 2), z0, 9u, 3u, kRoomH},
                RoomBox{w8(cx - 4), w8(cy - 1), z0, 3u, 3u, kRoomH},
                RoomBox{w8(cx + 2), w8(cy - 1), z0, 3u, 3u, kRoomH},
            };
            plan(ring, 4, 0u, declLift);
        }

        std::int16_t declHerm[kVerbCount] = {};
        declHerm[kVerbShelter] = 16;
        declHerm[kVerbSocial] = 10;
        declHerm[kVerbStore] = 10;
        const int dSign = bo_dispatch_sign(cy);
        const RoomBox hermBox{w8(cx - 3), w8(cy + dSign * 11 - 2), 3u, 7u, 5u,
                              kRoomH};
        plan(&hermBox, 1, kRoomTagHermetic, declHerm);
    }

    std::int16_t declHall[kVerbCount] = {};
    declHall[kVerbStore] = 12;
    declHall[kVerbSocial] = 8;
    for (int t = 0; t < kTierCount; ++t) {
        const std::uint8_t tz = static_cast<std::uint8_t>(kTierWalkZ[t]);
        const RoomBox mainGalleries[4] = {
            RoomBox{34u, 26u, tz, 29u, 8u, kRoomH},
            RoomBox{34u, 63u, tz, 29u, 8u, kRoomH},
            RoomBox{26u, 34u, tz, 8u, 29u, kRoomH},
            RoomBox{63u, 34u, tz, 8u, 29u, kRoomH},
        };
        for (const RoomBox& gb : mainGalleries) plan(&gb, 1, 0u, declHall);
    }

    const RoomBox satBoxes[2] = {
        RoomBox{96u, 38u, 3u, 9u, 21u, kRoomH},
        RoomBox{38u, 96u, 3u, 21u, 9u, kRoomH},
    };
    for (const RoomBox& sb : satBoxes) plan(&sb, 1, 0u, declHall);

    std::int16_t declShop[kVerbCount] = {};
    declShop[kVerbStore] = 20;
    const RoomBox shopBox{74u, 100u, 3u, 13u, 13u, kRoomH};
    plan(&shopBox, 1, 0u, declShop);

    std::int16_t declTurb[kVerbCount] = {};
    declTurb[kVerbStore] = 14;
    declTurb[kVerbDrink] = 10;
    const RoomBox turbBox{96u, 108u, 3u, 8u, 13u, kRoomH};
    plan(&turbBox, 1, 0u, declTurb);

    std::int16_t declPump[kVerbCount] = {};
    declPump[kVerbDrink] = 14;
    declPump[kVerbToilet] = 18;
    const RoomBox pumpBox{28u, 3u, 3u, 9u, 7u, kRoomH};
    plan(&pumpBox, 1, 0u, declPump);

    const BoSeedLayout lay = bo_layout_of(seed, number);
    std::int16_t declZone[kVerbCount] = {};
    declZone[kVerbWork] = 12;
    declZone[kVerbStore] = 10;

    const RoomBox machBox{34u, 34u, 3u, 6u, 6u, kRoomH};
    plan(&machBox, 1, 0u, declZone);

    const RoomBox satThird{119u, 106u, 3u, 7u, 13u, kRoomH};
    plan(&satThird, 1, 0u, declZone);

    std::int16_t declDisp[kVerbCount] = {};
    declDisp[kVerbSocial] = 12;
    declDisp[kVerbWork] = 10;
    declDisp[kVerbEat] = 8;
    const RoomBox dispBox{26u, 71u, 3u, 8u, 6u, kRoomH};
    plan(&dispBox, 1, 0u, declDisp);

    const RoomBox pumpHall{38u, 3u, 3u, 8u, 7u, kRoomH};
    plan(&pumpHall, 1, 0u, declZone);

    const RoomBox fuelStore{71u, 34u, 3u, 5u, 10u, kRoomH};
    plan(&fuelStore, 1, 0u, declZone);

    const RoomBox locksmith{88u, 104u, 3u, 7u, 7u, kRoomH};
    plan(&locksmith, 1, 0u, declZone);

    std::int16_t declSan[kVerbCount] = {};
    declSan[kVerbToilet] = 20;
    declSan[kVerbDrink] = 8;
    const RoomBox sanBlock{68u, 10u, 3u, 6u, 6u, kRoomH};
    plan(&sanBlock, 1, 0u, declSan);

    static constexpr int kAirlockCorners[4][2] = {
        {28, 18}, {92, 18}, {28, 82}, {92, 82},
    };
    for (const auto& al : kAirlockCorners) {
        const RoomBox airlock{w8(al[0]), w8(al[1]), 3u, 5u, 4u, kRoomH};
        plan(&airlock, 1, 0u, declZone);
    }

    std::int16_t declS1[kVerbCount] = {};
    declS1[kVerbStore] = 16;
    declS1[kVerbShelter] = 8;
    const int s1x0 = lay.s1Idx == 2 ? 111 : 61;
    const int s1y0 = lay.s1Idx == 1 ? 75 : 11;
    const RoomBox s1Box{w8(s1x0 + 1), w8(s1y0 + 1), 3u, 5u, 5u, kRoomH};
    plan(&s1Box, 1, 0u, declS1);
}

inline constexpr GravityFrame kBoFrame = regime_frame(kBoilerGravity);
inline constexpr int kBoResidentStride = 4;
inline constexpr int kBoBodyW = 4;
inline constexpr int kBoBodyH = 8;
inline constexpr int kBoMobMinW = 4;
inline constexpr int kBoMobMaxW = 8;
inline constexpr int kBoMobMinH = 4;
inline constexpr int kBoMobMaxH = 16;
inline constexpr int kBoMobBin = 16;
inline constexpr int kBoLiftClear = 8;

struct BoPlanBox {
    RoomBox box;
    std::uint32_t room = 0;
};

bool bo_atom_solid(const MacroGrid& g, int u, int v, int h) {
    const int n = kMacroDim * kSubDim;
    int a[3];
    a[kBoFrame.tanA] = wrapi(u, n);
    a[kBoFrame.tanB] = wrapi(v, n);
    a[kBoFrame.axis] = wrapi(h, n);
    const SubMask& m = g.mask(a[0] / kSubDim, a[1] / kSubDim, a[2] / kSubDim);
    const int bit = sub_bit(a[0] % kSubDim, a[1] % kSubDim, a[2] % kSubDim);
    return (m.words[bit / 64] >> (bit % 64)) & 1u;
}

bool bo_foot(const World& world, int u, int v, int h) {
    const MacroGrid& g = world.grid();
    const int below = h - kBoFrame.upSign;
    if (bo_atom_solid(g, u, v, h) || !bo_atom_solid(g, u, v, below)) return false;
    const int n = kMacroDim * kSubDim;
    int a[3];
    a[kBoFrame.tanA] = wrapi(u, n);
    a[kBoFrame.tanB] = wrapi(v, n);
    a[kBoFrame.axis] = wrapi(h, n);
    if (sub_material_at(world, a[0] / kSubDim, a[1] / kSubDim, a[2] / kSubDim,
                        a[0] % kSubDim, a[1] % kSubDim, a[2] % kSubDim) != kCellAir)
        return false;
    int solid = 0;
    for (int dv = -2; dv < 2; ++dv)
        for (int du = -2; du < 2; ++du)
            if (bo_atom_solid(g, u + du, v + dv, below)) ++solid;
    return solid >= 12;
}

int bo_free_height(const MacroGrid& g, int u, int v, int h, int w, int cap) {
    const int lo = -(w / 2);
    for (int k = 0; k < cap; ++k)
        for (int dv = lo; dv < lo + w; ++dv)
            for (int du = lo; du < lo + w; ++du)
                if (bo_atom_solid(g, u + du, v + dv, h + k * kBoFrame.upSign))
                    return k;
    return cap;
}

std::uint16_t bo_mob_fit(const MacroGrid& g, int u, int v, int h) {
    int bestW = 0, bestH = 0, bestScore = 0;
    for (int w = kBoMobMaxW; w >= kBoMobMinW; --w) {
        const int hh = bo_free_height(g, u, v, h, w, kBoMobMaxH);
        const int score = std::min(2 * w, hh);
        if (hh >= kBoMobMinH && score > bestScore) {
            bestW = w;
            bestH = hh;
            bestScore = score;
        }
    }
    return bestW == 0 ? 0u : spawn_fit(bestW, bestH);
}

bool bo_in_box(const RoomBox& b, const int c[3]) {
    const int lo[3] = {b.x, b.y, b.z};
    const int sz[3] = {b.sx, b.sy, b.sz};
    for (int i = 0; i < 3; ++i)
        if (wrapi(c[i] - lo[i], kMacroDim) >= sz[i]) return false;
    return true;
}

bool bo_in_rooms(const std::vector<BoPlanBox>& plan, const int c[3],
                 std::uint32_t before) {
    for (const BoPlanBox& pb : plan)
        if (pb.room < before && bo_in_box(pb.box, c)) return true;
    return false;
}

int bo_lift_gap(int a, int b) {
    int best = kMacroDim;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0u, hb = 0u;
        fast_hub_cell(hub, ha, hb);
        const int da = std::abs(wrap_delta(static_cast<int>(ha), a, kMacroDim));
        const int db = std::abs(wrap_delta(static_cast<int>(hb), b, kMacroDim));
        best = std::min(best, std::max(da, db));
    }
    return best;
}

Place bo_place(int u, int v, int h) {
    int a[3];
    a[kBoFrame.tanA] = u;
    a[kBoFrame.tanB] = v;
    a[kBoFrame.axis] = h;
    return place_of_atoms(a[0], a[1], a[2]);
}

int bo_cell_of(int h) { return wrapi(h, kMacroDim * kSubDim) / kSubDim; }

}

std::uint32_t boiler_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t n = 0u;
    bo_room_plan(number, seed,
                 [&](const RoomBox* boxes, int count, std::uint16_t tags,
                     const std::int16_t* v) {
                     const std::uint16_t owner = floor_room_owner(seed, number, n, tags);
                     if (room_declare(out, boxes, count, tags, owner, v) != kNoRoom)
                         ++n;
                 });
    return n;
}

std::uint32_t boiler_points(const World& world, int number, std::uint32_t seed,
                            SpawnPoints& out) {
    const MacroGrid& g = world.grid();
    std::vector<BoPlanBox> plan;
    std::vector<std::uint16_t> roomTags;
    std::uint32_t rooms = 0u;
    bo_room_plan(number, seed,
                 [&](const RoomBox* boxes, int count, std::uint16_t tags,
                     const std::int16_t*) {
                     for (int b = 0; b < count; ++b) plan.push_back(BoPlanBox{boxes[b], rooms});
                     roomTags.push_back(tags);
                     ++rooms;
                 });
    const std::uint32_t salt =
        hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^ 0x50544E53u);
    const int ta = kBoFrame.tanA, tb = kBoFrame.tanB, ax = kBoFrame.axis;
    std::uint32_t placed = 0u;
    bool sgtPut = false;

    std::vector<Place> spots;
    for (std::uint32_t r = 0; r < rooms; ++r) {
        spots.clear();
        for (const BoPlanBox& pb : plan) {
            if (pb.room != r) continue;
            const int lo[3] = {pb.box.x, pb.box.y, pb.box.z};
            const int sz[3] = {pb.box.sx, pb.box.sy, pb.box.sz};
            for (int j = 0; j < sz[tb]; ++j)
                for (int i = 0; i < sz[ta]; ++i) {
                    int c[3];
                    c[ta] = wrap_macro(lo[ta] + i);
                    c[tb] = wrap_macro(lo[tb] + j);
                    if (fast_hub_near(c[ta], c[tb]) >= 0) continue;
                    const int u = c[ta] * kSubDim + kSubDim / 2;
                    const int v = c[tb] * kSubDim + kSubDim / 2;
                    const int span = sz[ax] * kSubDim;
                    const int h0 = kBoFrame.upSign > 0 ? lo[ax] * kSubDim
                                                       : (lo[ax] + sz[ax]) * kSubDim - 1;
                    for (int k = 0; k < span; ++k) {
                        const int h = h0 + k * kBoFrame.upSign;
                        if (!bo_foot(world, u, v, h)) continue;
                        if (bo_free_height(g, u, v, h, kBoBodyW, kBoBodyH) < kBoBodyH) continue;
                        c[ax] = bo_cell_of(h);
                        if (bo_in_rooms(plan, c, r)) continue;
                        spots.push_back(bo_place(u, v, h));
                        break;
                    }
                }
        }
        const std::size_t valid = spots.size();
        if (valid == 0) continue;
        const std::size_t quota = (valid + kBoResidentStride - 1) / kBoResidentStride;
        for (std::size_t q = 0; q < quota; ++q) {
            const std::size_t a = q * valid / quota;
            const std::size_t b = (q + 1) * valid / quota;
            const std::uint32_t h =
                hash_u32(salt ^ (r * 0x85EBCA6Bu) ^ (static_cast<std::uint32_t>(q) * 0x27220A95u));
            const bool sgt =
                (q == 0u && !sgtPut && (roomTags[r] & kRoomTagHermetic) != 0u);
            if (spawn_point(out, spots[a + h % (b - a)],
                            sgt ? SpawnWho::ResidentCond : SpawnWho::Resident,
                            sgt ? spawn_cond("is_sergeant_garrison") : std::uint16_t{0})) {
                if (sgt) sgtPut = true;
                ++placed;
            }
        }
    }

    bool walk[kMacroDim] = {};
    for (const BoPlanBox& pb : plan) {
        const int lo[3] = {pb.box.x, pb.box.y, pb.box.z};
        const int sz[3] = {pb.box.sx, pb.box.sy, pb.box.sz};
        for (int k = 0; k < sz[ax]; ++k) walk[wrap_macro(lo[ax] + k)] = true;
    }
    const int bins = kMacroDim / kBoMobBin;
    const int binCells = kBoMobBin * kBoMobBin;
    for (int c0 = 0; c0 < kMacroDim; ++c0) {
        if (!walk[c0] || (c0 > 0 && walk[c0 - 1])) continue;
        int c1 = c0;
        while (c1 + 1 < kMacroDim && walk[c1 + 1]) ++c1;
        const int span = (c1 - c0 + 1) * kSubDim;
        const int h0 = kBoFrame.upSign > 0 ? c0 * kSubDim : (c1 + 1) * kSubDim - 1;
        for (int bv = 0; bv < bins; ++bv)
            for (int bu = 0; bu < bins; ++bu) {
                const std::uint32_t bh = hash_u32(
                    salt ^ (static_cast<std::uint32_t>(c0) * 0x9E3779B9u) ^
                    (static_cast<std::uint32_t>(bv * bins + bu) * 0x85EBCA6Bu));
                bool done = false;
                for (int t = 0; t < binCells && !done; ++t) {
                    const int cell = static_cast<int>((bh + static_cast<std::uint32_t>(t) * 97u) %
                                                      static_cast<std::uint32_t>(binCells));
                    int c[3];
                    c[ta] = bu * kBoMobBin + cell % kBoMobBin;
                    c[tb] = bv * kBoMobBin + cell / kBoMobBin;
                    if (bo_lift_gap(c[ta], c[tb]) < kBoLiftClear) continue;
                    const int u = c[ta] * kSubDim + kSubDim / 2;
                    const int v = c[tb] * kSubDim + kSubDim / 2;
                    for (int k = 0; k < span && !done; ++k) {
                        const int h = h0 + k * kBoFrame.upSign;
                        if (!bo_foot(world, u, v, h)) continue;
                        c[ax] = bo_cell_of(h);
                        if (bo_in_rooms(plan, c, rooms)) continue;
                        const std::uint16_t fit = bo_mob_fit(g, u, v, h);
                        if (fit == 0u) continue;
                        if (spawn_point(out, bo_place(u, v, h), SpawnWho::Mob, fit)) ++placed;
                        done = true;
                    }
                }
            }
    }
    return placed;
}

}
