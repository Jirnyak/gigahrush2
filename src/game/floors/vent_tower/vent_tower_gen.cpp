#include "game/floors/vent_tower/vent_tower.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/lattice.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace giga::game {

namespace {

struct VtMats {
    CellType asbestos_slate;
    CellType asphalt;
    CellType brick;
    CellType concrete;
    CellType dirty_concrete;
    CellType glass;
    CellType methane;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType plaster;
    CellType rubble;
    CellType rust;
    CellType slab_tan;
    CellType terrazzo;
    CellType tin;
    CellType toxic_gas;
    CellType tread;
    CellType water;
};

const VtMats& mats() {
    static const VtMats m{
        material_row("asbestos_slate"),
        material_row("asphalt"),
        material_row("brick"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("glass"),
        material_row("methane"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("rubble"),
        material_row("rust"),
        material_row("slab_tan"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("toxic_gas"),
        material_row("tread"),
        material_row("water")};
    return m;
}

inline constexpr int kDim = kMacroDim;
inline constexpr int kTierCount = 4;
inline constexpr int kTierWalkZ[kTierCount] = {3, 15, 27, 39};
inline constexpr int kShaftCz = 64;
inline constexpr int kShaftR = 14;
inline constexpr int kRingIn = 12;
inline constexpr int kRingOut = 13;
inline constexpr int kMachEastX = 112;
inline constexpr int kMachWestX = 16;
inline constexpr int kMachY = 64;
inline constexpr int kBaseZ = 2;
inline constexpr int kCapZ = 120;

inline constexpr std::uint64_t kAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kGrateBars = 0x5555555555555555ull;
inline constexpr std::uint64_t kGrateCross = 0xAA55AA55AA55AA55ull;
inline constexpr std::uint64_t kWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kPaneY3 = 0x00000000FF000000ull;
inline constexpr std::uint64_t kPaneX3 = 0x0808080808080808ull;
inline constexpr std::uint64_t kEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kEdgeX7 = 0x8080808080808080ull;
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

inline std::uint32_t vt_seed_salt(std::uint32_t seed, int number) {
    const std::uint32_t s =
        hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                 0x7E17D0Du);
    return s == 0u ? 0x7E17D0Du : s;
}

struct VtSeedLayout {
    int quadRot;
    int s1Idx;
    int s3Idx;
    int brokenSpan;
    std::uint32_t gasBits;
    int dioramaHub;
};

inline VtSeedLayout vt_layout_of(std::uint32_t seed, int number) {
    const std::uint32_t s = vt_seed_salt(seed, number);
    return VtSeedLayout{
        static_cast<int>(s & 3u),
        static_cast<int>((s >> 2) % 3u),
        static_cast<int>((s >> 4) % 3u),
        static_cast<int>((s >> 6) & 3u),
        (s >> 8) | 5u,
        static_cast<int>((s >> 12) & 3u),
    };
}

inline int vt_abs(int v) { return v < 0 ? -v : v; }

inline int vt_dispatch_sign(int cy) {
    return cy <= 48 ? -1 : 1;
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
                        int walkZ, bool solidDeck) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidDeck ? kAllBits : kGrateBars;
    const std::uint64_t subBits = solidDeck
        ? kAllBits
        : (kEdgeY0 | kEdgeY7 | kWallY34);
    put_bits(g, sm, x, y, fz, 6, subBits, mats().dirty_concrete);
    put_bits(g, sm, x, y, fz, 7, topBits, mats().tread);
}

void stamp_rail_bits(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                     int walkZ, std::uint64_t edgeBits) {
    for (int sz = 0; sz < 4; ++sz)
        put_bits(g, sm, x, y, walkZ, sz, edgeBits, mats().pipe_metal);
}

void stamp_base_and_shell(MacroGrid& g, SubField<CellType>& sm) {
    const CellType baseMat = mats().dirty_concrete;
    const CellType shellMat = mats().concrete;
    for (int z = 0; z < kDim; ++z) {
        for (int y = 0; y < kDim; ++y) {
            for (int x = 0; x < kDim; ++x) {
                const int dx = vt_abs(x - kShaftCz);
                const int dy = vt_abs(y - kShaftCz);
                const int m = dx > dy ? dx : dy;
                if (z <= kBaseZ) {
                    put_cell(g, sm, x, y, z, baseMat);
                    continue;
                }
                if (z >= kCapZ) {
                    put_cell(g, sm, x, y, z, shellMat);
                    continue;
                }
                if (m == kShaftR + 1) {
                    const bool inHub80 = (x >= 75 && x <= 85 && y >= 75 && y <= 85);
                    const bool arch = z <= kBaseZ + 5 && (dx <= 2 || dy <= 2);
                    const bool s2Portal = (x == kShaftCz - kShaftR - 1) &&
                                          (y == kShaftCz + 9 || y == kShaftCz + 10) &&
                                          (z >= kBaseZ + 1 && z <= kBaseZ + 3);
                    if (inHub80 || arch || s2Portal) continue;
                    bool obsWin = false;
                    for (int t = 0; t < kTierCount; ++t) {
                        const int wz = kTierWalkZ[t];
                        if ((z == wz + 1 || z == wz + 2) &&
                            ((dx == kShaftR + 1 && dy >= 5 && dy <= 8) ||
                             (dy == kShaftR + 1 && dx >= 5 && dx <= 8))) {
                            obsWin = true;
                            break;
                        }
                    }
                    if (obsWin) {
                        const int ax = dx == kShaftR + 1 ? 0 : 1;
                        const std::uint64_t pane = ax == 0 ? kPaneX3 : kPaneY3;
                        for (int wz = 1; wz < kSubDim - 1; ++wz)
                            put_bits(g, sm, x, y, z, wz, pane, mats().glass);
                        put_bits(g, sm, x, y, z, 0,
                                 ax == 0 ? kWallX34 : kWallY34,
                                 mats().pipe_metal);
                        put_bits(g, sm, x, y, z, 7,
                                 ax == 0 ? kWallX34 : kWallY34,
                                 mats().pipe_metal);
                        continue;
                    }
                    bool ringBand = false;
                    for (int t = 0; t < kTierCount; ++t) {
                        if (z == kTierWalkZ[t] - 1) {
                            ringBand = true;
                            break;
                        }
                    }
                    const bool pilaster = (dx == kShaftR + 1 && (dy % 6) == 0) ||
                                          (dy == kShaftR + 1 && (dx % 6) == 0);
                    CellType mat = shellMat;
                    if (ringBand) mat = mats().dirty_concrete;
                    else if (pilaster) mat = mats().asbestos_slate;
                    put_cell(g, sm, x, y, z, mat);
                    continue;
                }
            }
        }
    }

    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            for (int z = 0; z < kDim; ++z) {
                const bool band = (z % 12) == 2 || (z % 12) == 3;
                put_cell(g, sm, kShaftCz + dx, kShaftCz + dy, z,
                         band ? mats().dirty_concrete : mats().concrete);
            }
        }
    }
}

void stamp_central_turbines(MacroGrid& g, SubField<CellType>& sm,
                            const VtSeedLayout& lay) {
    static constexpr int kRotorZ[4] = {9, 21, 33, 45};
    for (int ri = 0; ri < 4; ++ri) {
        const int rz = kRotorZ[ri];
        const bool diag = ((ri + lay.quadRot) & 1) != 0;
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                if (vt_abs(dx) <= 1 && vt_abs(dy) <= 1) continue;
                if (vt_abs(dx) == 2 && vt_abs(dy) == 2) continue;
                put_bits(g, sm, kShaftCz + dx, kShaftCz + dy, rz, 3, kAllBits,
                         mats().rust);
                put_bits(g, sm, kShaftCz + dx, kShaftCz + dy, rz, 4, kAllBits,
                         mats().pipe_metal);
            }
        }
        static constexpr int kAxisDirs[4][2] = {
            { 1,  0}, {-1,  0}, { 0,  1}, { 0, -1},
        };
        static constexpr int kDiagDirs[4][2] = {
            { 1,  1}, {-1,  1}, {-1, -1}, { 1, -1},
        };
        for (int b = 0; b < 4; ++b) {
            const int ux = diag ? kDiagDirs[b][0] : kAxisDirs[b][0];
            const int uy = diag ? kDiagDirs[b][1] : kAxisDirs[b][1];
            const int px = -uy;
            const int py = ux;
            const int rMax = diag ? 7 : 9;
            for (int r = 2; r <= rMax; ++r) {
                const int bx = kShaftCz + ux * r;
                const int by = kShaftCz + uy * r;
                const int pitch = (r - 2) / 3;
                put_bits(g, sm, bx, by, rz, 3 + pitch, kAllBits, mats().tread);
                put_bits(g, sm, bx, by, rz, 2 + pitch, kGrateCross, mats().rust);
                if (r >= 3 && r <= rMax - 1) {
                    put_bits(g, sm, bx + px, by + py, rz, 4 + pitch,
                             kGrateBars, mats().tin);
                }
            }
        }
    }
}

void stamp_lift_vestibule(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                          int hub) {
    const int halfW = 5;
    const CellType hubAccent[4] = {
        mats().terrazzo,
        mats().slab_tan,
        mats().asbestos_slate,
        mats().painted_concrete,
    };
    const CellType pillarMat = hubAccent[hub & 3];
    for (int z = kBaseZ + 1; z < kCapZ; ++z) {
        for (int dy = -kFastShaftR; dy <= kFastShaftR; ++dy) {
            for (int dx = -kFastShaftR; dx <= kFastShaftR; ++dx) {
                const bool outer = dx == -kFastShaftR || dx == kFastShaftR ||
                                   dy == -kFastShaftR || dy == kFastShaftR;
                put_cell(g, sm, cx + dx, cy + dy, z,
                         outer ? pillarMat : mats().concrete);
            }
        }
    }

    for (int d = halfW + 1; d <= halfW + 8; ++d) {
        put_bits(g, sm, cx + d, cy, kBaseZ, 7, kWallY34, pillarMat);
        put_bits(g, sm, cx - d, cy, kBaseZ, 7, kWallY34, pillarMat);
        put_bits(g, sm, cx, cy + d, kBaseZ, 7, kWallX34, pillarMat);
        put_bits(g, sm, cx, cy - d, kBaseZ, 7, kWallX34, pillarMat);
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
                const CellType top = (dx == 0 || dy == 0) ? mats().tread
                                                          : pillarMat;
                put_bits(g, sm, cx + dx, cy + dy, fz, 7, kAllBits, top);
            }
        }
        for (int d = -(halfW - 1); d <= (halfW - 1); ++d) {
            if (t > 0) {
                stamp_rail_bits(g, sm, cx + d, cy + halfW, wz, kEdgeY7);
                stamp_rail_bits(g, sm, cx + d, cy - halfW, wz, kEdgeY0);
                stamp_rail_bits(g, sm, cx + halfW, cy + d, wz, kEdgeX7);
                stamp_rail_bits(g, sm, cx - halfW, cy + d, wz, kEdgeX0);
            }
            put_bits(g, sm, cx + d, cy + halfW, wz + 3, 6, kEdgeY7,
                     mats().pipe_metal);
            put_bits(g, sm, cx + d, cy - halfW, wz + 3, 6, kEdgeY0,
                     mats().pipe_metal);
            put_bits(g, sm, cx + halfW, cy + d, wz + 3, 6, kEdgeX7,
                     mats().pipe_metal);
            put_bits(g, sm, cx - halfW, cy + d, wz + 3, 6, kEdgeX0,
                     mats().pipe_metal);
        }
        for (int z = wz; z <= wz + 2; ++z) {
            for (int sz = 0; sz < kSubDim; ++sz) {
                put_bits(g, sm, cx + 4, cy + 3, z, sz, kEdgeX0,
                         z == wz ? mats().rust : mats().pipe_metal);
                put_bits(g, sm, cx - 4, cy + 3, z, sz, kEdgeX7,
                         z == wz ? mats().rust : mats().pipe_metal);
            }
        }
    }
}

void stamp_base_deck(MacroGrid& g, SubField<CellType>& sm) {
    for (int dy = -kShaftR; dy <= kShaftR; ++dy) {
        for (int dx = -kShaftR; dx <= kShaftR; ++dx) {
            const int r2 = dx * dx + dy * dy;
            if (r2 > kShaftR * kShaftR) continue;
            const int px = kShaftCz + dx;
            const int py = kShaftCz + dy;
            put_bits(g, sm, px, py, kBaseZ, 7, kAllBits, mats().asphalt);
            const bool drain = vt_abs(dx) <= 1 || vt_abs(dy) <= 1;
            if (drain && ((dx + dy) & 1) == 0) {
                put_bits(g, sm, px, py, kBaseZ, 7, kGrateCross, mats().tread);
            }
        }
    }
}

void stamp_tier_catwalks(World& world, MacroGrid& g, SubField<CellType>& sm,
                         const VtSeedLayout& lay) {
    for (int t = 1; t < kTierCount; ++t) {
        const int walkZ = kTierWalkZ[t];
        for (int d = -kRingOut; d <= kRingOut; ++d) {
            stamp_catwalk_cell(g, sm, kShaftCz + d, kShaftCz - kRingIn, walkZ,
                               true);
            stamp_catwalk_cell(g, sm, kShaftCz + d, kShaftCz + kRingIn, walkZ,
                               true);
            stamp_catwalk_cell(g, sm, kShaftCz - kRingIn, kShaftCz + d, walkZ,
                               true);
            stamp_catwalk_cell(g, sm, kShaftCz + kRingIn, kShaftCz + d, walkZ,
                               true);
        }
        for (int d = -kRingIn; d <= kRingIn; ++d) {
            if (vt_abs(d) > 1) {
                stamp_rail_bits(g, sm, kShaftCz + d, kShaftCz - kRingIn, walkZ,
                                kEdgeY7);
                stamp_rail_bits(g, sm, kShaftCz + d, kShaftCz + kRingIn, walkZ,
                                kEdgeY0);
                stamp_rail_bits(g, sm, kShaftCz - kRingIn, kShaftCz + d, walkZ,
                                kEdgeX7);
                stamp_rail_bits(g, sm, kShaftCz + kRingIn, kShaftCz + d, walkZ,
                                kEdgeX0);
            }
        }

        static constexpr int kSpokeDirs[4][2] = {
            { 1,  0}, {-1,  0}, { 0,  1}, { 0, -1},
        };
        for (const auto& sd : kSpokeDirs) {
            const std::uint64_t sideRails =
                sd[0] != 0 ? (kEdgeY0 | kEdgeY7) : (kEdgeX0 | kEdgeX7);
            for (int r = 4; r < kRingIn; ++r) {
                const int sx = kShaftCz + sd[0] * r;
                const int sy = kShaftCz + sd[1] * r;
                stamp_catwalk_cell(g, sm, sx, sy, walkZ, false);
                if ((r & 1) == 0)
                    stamp_rail_bits(g, sm, sx, sy, walkZ, sideRails);
            }
        }

        const int leg = (t + lay.quadRot) & 3;
        const int dirA = leg & 1;
        const int sign = leg < 2 ? 1 : -1;
        const int off = 9;
        for (int a = -kRingIn; a <= kRingIn; ++a) {
            const bool breach = (t == lay.brokenSpan) &&
                                (a >= -3 && a <= 3);
            if (breach) continue;
            const int px = dirA == 0 ? kShaftCz + sign * off : kShaftCz + a;
            const int py = dirA == 0 ? kShaftCz + a : kShaftCz + sign * off;
            stamp_catwalk_cell(g, sm, px, py, walkZ, false);
            if (vt_abs(a) % 4 == 0) {
                const std::uint64_t railEdge = dirA == 0
                    ? (sign > 0 ? kEdgeX7 : kEdgeX0)
                    : (sign > 0 ? kEdgeY7 : kEdgeY0);
                stamp_rail_bits(g, sm, px, py, walkZ, railEdge);
            }
        }
    }

    static constexpr int kDiagSigns[4][2] = {
        {-1, -1}, { 1, -1}, { 1,  1}, {-1,  1},
    };
    for (int t = 0; t + 1 < kTierCount; ++t) {
        const int zLo = kTierWalkZ[t];
        const int zHi = kTierWalkZ[t + 1];
        const int q = (t + lay.quadRot) & 3;
        const int sx = kDiagSigns[q][0];
        const int sy = kDiagSigns[q][1];
        const int steps = zHi - zLo;
        for (int s = 0; s <= steps; ++s) {
            const int wz = zLo + s;
            const int px = kShaftCz + sx * (kRingIn - s);
            const int py = kShaftCz + sy * (kRingIn - (steps - s));
            stamp_catwalk_cell(g, sm, px, py, wz, true);
            if (s > 0 && s < steps) {
                stamp_catwalk_cell(g, sm, px, py - sy, wz, false);
                stamp_rail_bits(g, sm, px, py, wz,
                                sx > 0 ? kEdgeX7 : kEdgeX0);
            }
        }
    }
    for (const auto& ds : kDiagSigns) {
        for (int s = 0; s < 40; ++s) {
            const int sx = ds[0] * (6 * kSubDim + s);
            const int sy = ds[1] * (6 * kSubDim + s);
            const int sz = 5 * kSubDim + (s * 3) / 2;
            for (int w = -1; w <= 1; ++w) {
                put_atom(world, kShaftCz, kShaftCz, kBaseZ, sx + w, sy, sz,
                         mats().pipe_metal);
                put_atom(world, kShaftCz, kShaftCz, kBaseZ, sx, sy + w, sz - 1,
                         mats().rust);
            }
        }
    }

    const int rubX = lay.brokenSpan == 0 ? kShaftCz : kShaftCz + 12;
    const int rubY = lay.brokenSpan == 1 ? kShaftCz : kShaftCz - 12;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int h = (dx == 0 && dy == 0) ? 5 : 2;
            for (int wz = 0; wz < h; ++wz)
                put_bits(g, sm, rubX + dx, rubY + dy, kBaseZ + 1, wz,
                         kGrateCross,
                         wz == h - 1 ? mats().rust : mats().rubble);
        }
    }

    const int topWalkZ = kTierWalkZ[kTierCount - 1];
    for (int x = 68; x <= 77; ++x) {
        stamp_catwalk_cell(g, sm, x, 52, topWalkZ, true);
        stamp_catwalk_cell(g, sm, x, 53, topWalkZ, true);
        stamp_rail_bits(g, sm, x, 52, topWalkZ, kEdgeY0);
        stamp_rail_bits(g, sm, x, 53, topWalkZ, kEdgeY7);
    }
    for (int ax : {73, 77}) {
        for (int z = topWalkZ; z <= topWalkZ + 3; ++z) {
            for (int wz = 0; wz < kSubDim; ++wz) {
                put_bits(g, sm, ax, 51, z, wz, kFixture4x4, mats().pipe_metal);
                put_bits(g, sm, ax, 54, z, wz, kFixture4x4, mats().pipe_metal);
            }
        }
        for (int y = 51; y <= 54; ++y) {
            put_cell(g, sm, ax, y, topWalkZ + 3, mats().dirty_concrete);
            put_bits(g, sm, ax, y, topWalkZ + 3, 0, kAllBits, mats().pipe_metal);
        }
    }
}

void stamp_switchback_tower(MacroGrid& g, SubField<CellType>& sm, int x0,
                            int y0) {
    for (int z = kBaseZ + 1; z <= kTierWalkZ[kTierCount - 1]; ++z) {
        for (int px : {x0, x0 + 1}) {
            for (int py : {y0, y0 + 3}) {
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, px, py, z, wz, kFixture4x4,
                             mats().pipe_metal);
            }
        }
    }

    for (int f = 0; f < 19; ++f) {
        const int wz = kTierWalkZ[0] + 2 * f;
        const bool goPosX = (f & 1) == 0;
        const int landX = goPosX ? x0 : (x0 - 4);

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
            const int fx = goPosX ? (x0 + 2 + cs) : (x0 + 1 - cs);
            const int sx = goPosX ? inC : (7 - inC);
            std::uint64_t colMask = 0ull;
            for (int sy = 0; sy < kSubDim; ++sy)
                colMask |= std::uint64_t{1} << (sy * kSubDim + sx);

            for (int row = 0; row < 2; ++row) {
                for (int th = topH - 1; th <= topH; ++th) {
                    const CellType mat = th == topH ? mats().tread
                                                    : mats().dirty_concrete;
                    put_bits(g, sm, fx, laneY + row, wrap_macro(th >> 3),
                             th & 7, colMask, mat);
                }
            }
        }
    }

    const int topZ = kTierWalkZ[kTierCount - 1];
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 6, kAllBits,
                     mats().dirty_concrete);
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 7, kAllBits,
                     mats().tread);
        }
    }
}

void stamp_hermetic_dispatch(MacroGrid& g, SubField<CellType>& sm, int cx,
                             int cy, int dSign) {
    const int doorDy = -dSign * 3;
    for (int dy = -3; dy <= 3; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            const bool isWall = (dx == -4 || dx == 4 || dy == -3 || dy == 3);
            put_bits(g, sm, cx + dx, cy + dy, kBaseZ, 7, kAllBits,
                     mats().terrazzo);
            put_cell(g, sm, cx + dx, cy + dy, kBaseZ + 4, mats().concrete);
            if (!isWall) {
                if ((dx == 0 || dy == 0) && !(dx == 0 && dy == 0))
                    put_bits(g, sm, cx + dx, cy + dy, kBaseZ + 3, 7,
                             dx == 0 ? kWallX34 : kWallY34, mats().pipe_metal);
                continue;
            }
            for (int z = kBaseZ + 1; z <= kBaseZ + 3; ++z) {
                if (dy == doorDy && dx == 0 && z <= kBaseZ + 2) continue;
                const bool window = (dy == doorDy && vt_abs(dx) >= 1 &&
                                     vt_abs(dx) <= 2 && z == kBaseZ + 2);
                if (window) {
                    stamp_thin_wall(g, sm, cx + dx, cy + dy, z, 1,
                                    mats().glass);
                } else {
                    put_cell(g, sm, cx + dx, cy + dy, z,
                             z == kBaseZ + 1 ? mats().dirty_concrete
                                             : mats().painted_concrete);
                }
            }
        }
    }
    const std::uint64_t frontDeskEdge = dSign > 0 ? kEdgeY7 : kEdgeY0;
    const std::uint64_t backDeskEdge = dSign > 0 ? kEdgeY0 : kEdgeY7;
    for (int wz = 0; wz < 5; ++wz) {
        const CellType dm = wz == 4 ? mats().pipe_metal : mats().painted_concrete;
        put_bits(g, sm, cx - 2, cy - dSign * 2, kBaseZ + 1, wz, frontDeskEdge,
                 dm);
        put_bits(g, sm, cx + 2, cy - dSign * 2, kBaseZ + 1, wz, frontDeskEdge,
                 dm);
        put_bits(g, sm, cx, cy + dSign, kBaseZ + 1, wz, backDeskEdge, dm);
    }
}

void stamp_mach_rooms(MacroGrid& g, SubField<CellType>& sm) {
    static constexpr int kMachPiers[9][2] = {
        { 3,  4}, { 3, -4}, {-5,  4}, {-5, -4},
        { 4,  2}, { 4, -2}, {-6, -2}, {-6,  2},
        { 1, -6},
    };
    for (int mx : {kMachWestX, kMachEastX}) {
        for (int dy = -8; dy <= 8; ++dy) {
            for (int dx = -8; dx <= 8; ++dx) {
                const bool border = vt_abs(dx) == 8 || vt_abs(dy) == 8;
                const int px = mx + dx;
                const int py = kMachY + dy;
                put_bits(g, sm, px, py, kBaseZ, 7, kAllBits, mats().terrazzo);
                put_cell(g, sm, px, py, kBaseZ + 4, mats().concrete);
                if (!border) continue;
                for (int z = kBaseZ + 1; z <= kBaseZ + 3; ++z) {
                    const bool door = z <= kBaseZ + 2 &&
                        ((vt_abs(dy) <= 1 && vt_abs(dx) == 8) ||
                         (vt_abs(dx) <= 1 && vt_abs(dy) == 8));
                    if (door) continue;
                    put_cell(g, sm, px, py, z,
                             z == kBaseZ + 1 ? mats().dirty_concrete
                                             : mats().painted_concrete);
                }
            }
        }
        for (const auto& mp : kMachPiers) {
            for (int z = kBaseZ + 1; z <= kBaseZ + 2; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    put_bits(g, sm, mx + mp[0], kMachY + mp[1], z, wz, kEdgeX7,
                             z == kBaseZ + 1 ? mats().rust
                                             : mats().pipe_metal);
                }
            }
        }
        for (int z = kBaseZ + 1; z <= 26; ++z) {
            put_cell(g, sm, mx, kMachY, z,
                     (z & 3) == 0 ? mats().pipe_metal : mats().concrete);
        }
    }
}

void stamp_shop_and_pump(MacroGrid& g, SubField<CellType>& sm) {
    struct BoxSpec {
        int x0, y0, x1, y1, doorX, doorY;
    };
    static constexpr BoxSpec kBoxes[2] = {
        {73, 99, 87, 113, 80, 99},
        {27, 2, 37, 10, 32, 10},
    };
    for (const BoxSpec& b : kBoxes) {
        for (int y = b.y0; y <= b.y1; ++y) {
            for (int x = b.x0; x <= b.x1; ++x) {
                const bool wall =
                    (x == b.x0 || x == b.x1 || y == b.y0 || y == b.y1);
                put_cell(g, sm, x, y, kBaseZ + 4, mats().concrete);
                if (!wall) {
                    put_bits(g, sm, x, y, kBaseZ, 7, kAllBits, mats().terrazzo);
                    continue;
                }
                for (int z = kBaseZ + 1; z <= kBaseZ + 3; ++z) {
                    if (x == b.doorX && y == b.doorY && z <= kBaseZ + 2)
                        continue;
                    put_cell(g, sm, x, y, z,
                             z == kBaseZ + 1 ? mats().dirty_concrete
                                             : mats().painted_concrete);
                }
            }
        }
    }
}

void stamp_gas_pockets(MacroGrid& g, SubField<CellType>& sm,
                       const VtSeedLayout& lay) {
    auto stamp_toxic_basin_and_bypass = [&](int bx0, int by0, int walkZ) {
        const int fz = walkZ - 1;
        for (int dy = 0; dy <= 3; ++dy) {
            for (int dx = 0; dx <= 4; ++dx) {
                const int px = bx0 + dx;
                const int py = by0 + dy;
                put_cell(g, sm, px, py, fz, mats().dirty_concrete);
                put_bits(g, sm, px, py, fz, 7, kAllBits, mats().asphalt);
                const bool rim = (dx == 0 || dx == 4 || dy == 0 || dy == 3);
                if (rim) {
                    for (int wz = 0; wz < 3; ++wz)
                        put_bits(g, sm, px, py, walkZ, wz, kAllBits,
                                 wz == 2 ? mats().tread : mats().asbestos_slate);
                }
            }
        }
        const int bypassZ = walkZ + 2;
        for (int dx = 0; dx <= 4; ++dx) {
            stamp_catwalk_cell(g, sm, bx0 + dx, by0 + 1, bypassZ, true);
            stamp_catwalk_cell(g, sm, bx0 + dx, by0 + 2, bypassZ, true);
            stamp_rail_bits(g, sm, bx0 + dx, by0 + 1, bypassZ, kEdgeY0);
            stamp_rail_bits(g, sm, bx0 + dx, by0 + 2, bypassZ, kEdgeY7);
        }
        for (int side : {-1, 1}) {
            const int sxBase = side < 0 ? (bx0 - 2) : (bx0 + 5);
            for (int step = 0; step < 16; ++step) {
                const int topH = walkZ * kSubDim + (side < 0 ? step : (15 - step));
                const int cx = sxBase + (step >> 3);
                const int sx = step & 7;
                std::uint64_t col = 0ull;
                for (int sy = 0; sy < kSubDim; ++sy)
                    col |= std::uint64_t{1} << (sy * kSubDim + sx);
                for (int row = 1; row <= 2; ++row) {
                    for (int th = topH - 1; th <= topH; ++th) {
                        put_bits(g, sm, cx, by0 + row, wrap_macro(th >> 3),
                                 th & 7, col,
                                 th == topH ? mats().tread : mats().dirty_concrete);
                    }
                }
            }
        }
    };

    for (int q = 0; q < 4; ++q) {
        if (((lay.gasBits >> q) & 1u) == 0u) continue;
        if ((q & 1) == 0) {
            const int sx = -1;
            const int sy = q < 2 ? -1 : 1;
            const int capZ = kTierWalkZ[q] + 6;
            for (int dy = -5; dy <= 5; ++dy) {
                for (int dx = -5; dx <= 5; ++dx) {
                    const int r2 = dx * dx + dy * dy;
                    if (r2 > 25) continue;
                    const int px = kShaftCz + sx * 8 + dx;
                    const int py = kShaftCz + sy * 8 + dy;
                    put_cell(g, sm, px, py, capZ, mats().concrete);
                    if (r2 >= 16) {
                        const bool shootSlot = (dx == 0 || dy == 0);
                        put_cell(g, sm, px, py, capZ - 1,
                                 shootSlot ? mats().glass
                                           : mats().asbestos_slate);
                    }
                }
            }
        } else {
            const int by0 = q == 1 ? 58 : 67;
            stamp_toxic_basin_and_bypass(69, by0, kTierWalkZ[q]);
        }
    }
    stamp_toxic_basin_and_bypass(54, 66, kTierWalkZ[0]);
}

void stamp_secret_s1(MacroGrid& g, SubField<CellType>& sm,
                     const VtSeedLayout& lay) {
    const int s1x0 = lay.s1Idx == 2 ? 111 : 61;
    const int s1y0 = lay.s1Idx == 1 ? 96 : 11;
    const int s1FrontY = lay.s1Idx == 1 ? s1y0 : (s1y0 + 6);
    const int s1VentX = s1x0 + 3;
    for (int y = s1y0; y <= s1y0 + 6; ++y) {
        for (int x = s1x0; x <= s1x0 + 6; ++x) {
            const bool outer = (x == s1x0 || x == s1x0 + 6 || y == s1y0 ||
                                y == s1y0 + 6);
            put_cell(g, sm, x, y, 6, mats().dirty_concrete);
            if (!outer) {
                put_bits(g, sm, x, y, kBaseZ, 7, kAllBits, mats().terrazzo);
            } else if (y == s1FrontY && x > s1x0 && x < s1x0 + 6) {
                for (int z = kBaseZ + 1; z <= kBaseZ + 3; ++z) {
                    if (x == s1VentX && z == kBaseZ + 3) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            if ((wz & 1) == 0)
                                put_bits(g, sm, x, y, z, wz, kVentGrateY,
                                         mats().tread);
                        }
                    } else if (x == s1VentX && z == kBaseZ + 2) {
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
                for (int z = kBaseZ + 1; z <= kBaseZ + 3; ++z)
                    put_cell(g, sm, x, y, z,
                             z == kBaseZ + 1 ? mats().brick : mats().concrete);
            }
        }
    }
    const int s1cx = lay.s1Idx == 2 ? 114 : 64;
    const int s1cy = lay.s1Idx == 1 ? 99 : 14;
    const int s1LeadY = lay.s1Idx == 1 ? 94 : 19;
    for (int wz = 0; wz < kSubDim; ++wz) {
        put_bits(g, sm, s1x0 + 1, s1cy - 1, kBaseZ + 1, wz, kEdgeX7,
                 mats().brick);
        put_bits(g, sm, s1x0 + 5, s1cy - 1, kBaseZ + 1, wz, kEdgeX0,
                 mats().brick);
    }
    for (int wz = 0; wz < 5; ++wz) {
        put_bits(g, sm, s1cx - 1, s1LeadY - 1, kBaseZ + 1, wz, kEdgeY7,
                 wz == 4 ? mats().pipe_metal : mats().dirty_concrete);
    }

    std::uint8_t dhx = 0u, dhy = 0u;
    fast_hub_cell(lay.dioramaHub, dhx, dhy);
    const int dcx = static_cast<int>(dhx);
    const int dcy = static_cast<int>(dhy) - 6;
    for (int wz = 0; wz < 4; ++wz) {
        const CellType bm = wz == 3 ? mats().pipe_metal : mats().dirty_concrete;
        put_bits(g, sm, dcx - 1, dcy - 1, kBaseZ + 1, wz, kEdgeY7, bm);
        put_bits(g, sm, dcx + 1, dcy - 1, kBaseZ + 1, wz, kEdgeY7, bm);
    }
}

void stamp_secret_s2_sluice(MacroGrid& g, SubField<CellType>& sm) {
    const int x0 = kShaftCz - kShaftR - 5;
    const int y0 = kShaftCz + 8;
    for (int dy = 0; dy <= 3; ++dy) {
        for (int dx = 0; dx <= 6; ++dx) {
            const int x = x0 + dx;
            const int y = y0 + dy;
            put_bits(g, sm, x, y, kBaseZ, 7, kAllBits, mats().asphalt);
            if (dx <= 4) put_cell(g, sm, x, y, kBaseZ + 4, mats().concrete);
            const bool wall = (dx == 0 || (dx <= 4 && (dy == 0 || dy == 3)));
            if (wall) {
                for (int z = kBaseZ + 1; z <= kBaseZ + 3; ++z)
                    put_cell(g, sm, x, y, z, mats().dirty_concrete);
            } else if (dx == 4 && (dy == 1 || dy == 2)) {
                for (int z = kBaseZ + 1; z <= kBaseZ + 3; ++z) {
                    const CellType grateMat =
                        ((z + dy) & 1) == 0 ? mats().rust : mats().tin;
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        const bool eyeSlit =
                            (dy == 1 && z == kBaseZ + 2 && (wz == 2 || wz == 3));
                        put_bits(g, sm, x, y, z, wz, kWallX34,
                                 eyeSlit ? mats().glass : grateMat);
                    }
                }
            }
        }
    }
}

void stamp_secret_s3(MacroGrid& g, SubField<CellType>& sm,
                     const VtSeedLayout& lay) {
    const int y0 = lay.s3Idx == 1 ? 100 : 20;
    const int x0 = lay.s3Idx == 2 ? 100 : 20;
    for (int y = y0; y <= y0 + 4; ++y) {
        for (int x = x0; x <= x0 + 4; ++x) {
            const bool side = (x == x0 || x == x0 + 4);
            put_bits(g, sm, x, y, kBaseZ, 7, kAllBits, mats().slab_tan);
            if (!side) continue;
            for (int z = kBaseZ + 1; z <= kBaseZ + 2; ++z) {
                const CellType cableMat = ((x + y + z) & 1) == 0
                    ? mats().pipe_metal
                    : mats().rust;
                stamp_thin_wall(g, sm, x, y, z, 0, cableMat);
            }
        }
    }
    for (int y = y0 + 1; y <= y0 + 3; ++y) {
        for (int x = x0 + 1; x <= x0 + 3; ++x) {
            for (int wz = 0; wz < kSubDim; ++wz) {
                if ((wz & 3) == 0)
                    put_bits(g, sm, x, y, kBaseZ + 1, wz, kWallY34,
                             mats().pipe_metal);
            }
        }
    }
}

void stamp_hanging_cylinders(MacroGrid& g, SubField<CellType>& sm,
                             const VtSeedLayout& lay) {
    for (int t = 1; t < kTierCount; ++t) {
        const int walkZ = kTierWalkZ[t];
        const int leg = (t + lay.quadRot) & 3;
        const int dirA = leg & 1;
        const int sign = leg < 2 ? 1 : -1;
        for (int k = 0; k < 3; ++k) {
            const int along = -6 + k * 6;
            const int px = dirA == 0 ? kShaftCz + sign * 9
                                     : kShaftCz + along;
            const int py = dirA == 0 ? kShaftCz + along
                                     : kShaftCz + sign * 9;
            const int consZ = walkZ + 3;
            for (int w = -2; w <= 2; ++w) {
                put_bits(g, sm, dirA == 0 ? px : px + w,
                         dirA == 0 ? py + w : py, consZ, 7, kFixture4x4,
                         mats().pipe_metal);
            }
            put_bits(g, sm, px, py, consZ - 1, 6, kFixture4x4, mats().rust);
            put_bits(g, sm, px, py, consZ - 1, 5, kFixture4x4, mats().tin);
        }
    }
}

void stamp_cable_trunks(MacroGrid& g, SubField<CellType>& sm) {
    for (int a = 0; a < kDim; ++a) {
        for (int line : {kShaftCz - kShaftR - 1, kShaftCz + kShaftR + 1}) {
            for (int wz = 2; wz <= 5; ++wz) {
                put_bits(g, sm, a, line, 10, wz, kWallY34, mats().pipe_metal);
                put_bits(g, sm, line, a, 10, wz, kWallX34, mats().pipe_metal);
            }
        }
        for (int pipeLine : {10, 22, 74, 86}) {
            for (int wz = 2; wz <= 5; ++wz) {
                put_bits(g, sm, a, pipeLine, 22, wz, kWallY34,
                         mats().pipe_metal);
                put_bits(g, sm, pipeLine, a, 22, wz, kWallX34,
                         mats().pipe_metal);
            }
        }
    }
}

}

void vent_tower_declare_rules(World& world, int, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kVent_towerGravity;
}

void vent_tower_apply_rules(World& world, int number, std::uint32_t seed) {
    const VtSeedLayout lay = vt_layout_of(seed, number);
    const MacroGrid& g = world.grid();
    const CellType methaneMat = mats().methane;
    const CellType toxicMat = mats().toxic_gas;
    const CellType waterMat = mats().water;

    auto pour_layer = [&](int x, int y, int z, int szLo, int szHi, CellType mat) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        if (!g.mask(wx, wy, wz).empty()) return;
        for (int sz = szLo; sz <= szHi; ++sz) {
            for (int sy = 0; sy < kSubDim; ++sy) {
                for (int sx = 0; sx < kSubDim; ++sx) {
                    put_atom(world, wx, wy, wz, sx, sy, sz, mat);
                }
            }
        }
    };

    for (int q = 0; q < 4; ++q) {
        if (((lay.gasBits >> q) & 1u) == 0u) continue;
        if ((q & 1) == 0) {
            const int sx = -1;
            const int sy = q < 2 ? -1 : 1;
            const int capZ = kTierWalkZ[q] + 6;
            for (int dy = -3; dy <= 3; ++dy) {
                for (int dx = -3; dx <= 3; ++dx) {
                    if (dx * dx + dy * dy > 10) continue;
                    pour_layer(kShaftCz + sx * 8 + dx, kShaftCz + sy * 8 + dy,
                               capZ - 1, 5, 7, methaneMat);
                }
            }
        } else {
            const int by0 = q == 1 ? 58 : 67;
            for (int dy = 1; dy <= 2; ++dy) {
                for (int dx = 1; dx <= 3; ++dx)
                    pour_layer(69 + dx, by0 + dy, kTierWalkZ[q], 0, 1, toxicMat);
            }
        }
    }
    for (int dy = 1; dy <= 2; ++dy) {
        for (int dx = 1; dx <= 3; ++dx)
            pour_layer(54 + dx, 66 + dy, kTierWalkZ[0], 0, 1, toxicMat);
    }

    for (int dy = -4; dy <= 4; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            if (vt_abs(dx) <= 1 && vt_abs(dy) <= 1) continue;
            if (dx * dx + dy * dy > 16) continue;
            pour_layer(kShaftCz + dx, kShaftCz + dy, kBaseZ + 1, 0, 0, waterMat);
        }
    }
}

void generate_vent_tower_floor(World& world, int number, std::uint32_t seed) {
    const VtSeedLayout lay = vt_layout_of(seed, number);
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();

    sm.reserve_pages(240000);
    for (int z = 0; z < kDim; ++z)
        for (int y = 0; y < kDim; ++y)
            for (int x = 0; x < kDim; ++x) put_cell(g, sm, x, y, z, kCellAir);
    stamp_base_and_shell(g, sm);

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        stamp_lift_vestibule(g, sm, cx, cy, hub);
        const int dSign = vt_dispatch_sign(cy);
        stamp_hermetic_dispatch(g, sm, cx, cy + dSign * 11, dSign);
    }

    stamp_base_deck(g, sm);
    stamp_central_turbines(g, sm, lay);
    stamp_tier_catwalks(world, g, sm, lay);
    stamp_switchback_tower(g, sm, kShaftCz - kRingIn - 1, kShaftCz - 2);
    stamp_switchback_tower(g, sm, kShaftCz + kRingIn, kShaftCz - 2);
    stamp_mach_rooms(g, sm);
    stamp_shop_and_pump(g, sm);
    stamp_gas_pockets(g, sm, lay);
    stamp_secret_s1(g, sm, lay);
    stamp_secret_s2_sluice(g, sm);
    stamp_secret_s3(g, sm, lay);
    stamp_hanging_cylinders(g, sm, lay);
    stamp_cable_trunks(g, sm);
}

std::uint32_t vent_tower_doorways(int, std::uint32_t, std::vector<Doorway>& out) {
    const SubMask leafY = wall_section(1);
    std::uint32_t n = 0u;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        const int dSign = vt_dispatch_sign(cy);
        out.push_back(Doorway{w8(cx), w8(cy + dSign * 8), 3u, 2u, 1u, leafY});
        ++n;
    }
    return n;
}

}
