#include "game/floors/slaughterhouse/slaughterhouse.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/lattice.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/stain.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace giga::game {

namespace {

struct SlaMats {
    CellType asbestos_slate;
    CellType blood;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_hermetic;
    CellType glass;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType rubber_floor;
    CellType rust;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
    CellType white_ceramic_tile;
};

const SlaMats& sla_mats() {
    static const SlaMats m{
        material_row("asbestos_slate"),
        material_row("blood"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_hermetic"),
        material_row("glass"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("rubber_floor"),
        material_row("rust"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water"),
        material_row("white_ceramic_tile")};
    return m;
}

inline constexpr int kSlaDim = kMacroDim;
inline constexpr int kSlaTierCount = 2;
inline constexpr int kSlaTierWalkZ[kSlaTierCount] = {3, 12};
inline constexpr int kSlaRoomH = 3;
inline constexpr int kSlaVaultCeilZ = 24;
inline constexpr int kSlaRoofTopZ = 27;
inline constexpr int kSlaLiftHalf = 5;
inline constexpr int kSlaTowerHalf = 4;

inline constexpr std::uint64_t kSlaAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kSlaGrateBars = 0xFF81A58181A581FFull;
inline constexpr std::uint64_t kSlaWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kSlaWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kSlaEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kSlaEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kSlaEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kSlaEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kSlaMidY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kSlaPostsY0 = 0x0000000000000099ull;
inline constexpr std::uint64_t kSlaPostsY7 = 0x9900000000000000ull;
inline constexpr std::uint64_t kSlaPostsX0 = 0x0100000101000001ull;
inline constexpr std::uint64_t kSlaPostsX7 = 0x8000008080000080ull;
inline constexpr std::uint64_t kSlaFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kSlaRailX = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kSlaRailY = 0x1818181818181818ull;
inline constexpr std::uint64_t kSlaHook2x2 = 0x0000001818000000ull;

inline constexpr int kSlaStepH[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    4, 4, 5, 5, 6, 6, 7, 8,
    9, 9, 10, 10, 11, 11, 12, 12,
    13, 13, 14, 14, 15, 16, 17, 17,
};

inline std::uint8_t sla_w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask sla_wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kSlaWallX34 : kSlaWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

inline bool sla_is_lift_tower(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

inline int sla_tower_half(int nx, int ny) {
    return sla_is_lift_tower(nx, ny) ? kSlaLiftHalf : kSlaTowerHalf;
}

enum : std::uint8_t {
    kSlaRoleVetAirlock = 0,
    kSlaRoleColdVault = 1,
    kSlaRoleButcherRoom = 2,
    kSlaRoleWashDecontam = 3,
    kSlaRoleVetLab = 4,
    kSlaRoleShiftCanteen = 5,
    kSlaRoleGuardPost = 6,
};

struct SlaBayPlan {
    bool isButcherHall = false;
    std::uint8_t variant = 0;
    std::uint8_t annexRole[kSlaTierCount] = {};
};

struct SlaPlan {
    std::uint32_t salt = 0;
    std::uint8_t towerRole[kLatticeDim][kLatticeDim][kSlaTierCount] = {};
    SlaBayPlan bays[kLatticeDim][kLatticeDim];
};

void sla_build_plan(SlaPlan& p, std::uint32_t seed, int number) {
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0x51A06130u);
    if (p.salt == 0u) p.salt = 0x51A06130u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const bool lift = sla_is_lift_tower(nx, ny);
            for (int t = 0; t < kSlaTierCount; ++t) {
                if (lift) {
                    p.towerRole[ny][nx][t] = kSlaRoleVetAirlock;
                    continue;
                }
                const std::uint32_t h = hash_u32(
                    p.salt ^
                    static_cast<std::uint32_t>((ny * 41 + nx * 23 + t * 59) *
                                               2654435761u));
                const int slot = (nx + ny + static_cast<int>(h & 3u)) % 3;
                if (t == 0) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kSlaRoleColdVault
                        : (slot == 1 ? kSlaRoleButcherRoom
                                     : kSlaRoleWashDecontam);
                } else {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kSlaRoleVetLab
                        : (slot == 1 ? kSlaRoleShiftCanteen
                                     : kSlaRoleGuardPost);
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            SlaBayPlan& bp = p.bays[by][bx];
            const std::uint32_t h = hash_u32(
                p.salt ^ 0x3D91F4A7u ^
                static_cast<std::uint32_t>((by * 19 + bx * 17) * 0x85EBCA6Bu));
            bp.isButcherHall = ((bx + by) & 1) == 0;
            bp.variant = static_cast<std::uint8_t>((h >> 4) & 3u);
            for (int t = 0; t < kSlaTierCount; ++t) {
                const std::uint32_t rh =
                    hash_u32(h ^ (static_cast<std::uint32_t>(t) * 0x27220A95u));
                if (t == 0) {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kSlaRoleGuardPost
                                                      : kSlaRoleColdVault;
                } else {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kSlaRoleVetLab
                                                      : kSlaRoleGuardPost;
                }
            }
        }
    }
}

void sla_stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kSlaWallX34 : kSlaWallY34;
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, mat);
}

void sla_stamp_dado_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z, int axis, CellType lowMat, CellType highMat) {
    const std::uint64_t pat = axis == 0 ? kSlaWallX34 : kSlaWallY34;
    for (int wz = 0; wz < 5; ++wz) put_bits(g, sm, x, y, z, wz, pat, lowMat);
    for (int wz = 5; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, highMat);
}

void sla_stamp_glass_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                          int z, int axis, bool withTopFrame,
                          CellType frameMat) {
    const std::uint64_t pat = axis == 0 ? kSlaWallX34 : kSlaWallY34;
    const int glassTop = withTopFrame ? 6 : kSubDim;
    for (int wz = 0; wz < glassTop; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, sla_mats().glass);
    for (int wz = glassTop; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, frameMat);
}

void sla_stamp_monorail_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                             int z, int axis, bool withHook) {
    const std::uint64_t pat = axis == 0 ? kSlaRailX : kSlaRailY;
    put_bits(g, sm, x, y, z, 6, pat, sla_mats().pipe_metal);
    put_bits(g, sm, x, y, z, 7, pat, sla_mats().rust);
    if (withHook) {
        put_bits(g, sm, x, y, z, 4, kSlaHook2x2, sla_mats().rust);
        put_bits(g, sm, x, y, z, 5, kSlaHook2x2, sla_mats().pipe_metal);
    }
}

void sla_stamp_catwalk_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                            int walkZ, bool solidDeck) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidDeck ? kSlaAllBits : kSlaGrateBars;
    const std::uint64_t subBits = solidDeck
        ? kSlaAllBits
        : (kSlaGrateBars & (kSlaEdgeY0 | kSlaEdgeY7 | kSlaMidY34));
    put_bits(g, sm, x, y, fz, 6, subBits, sla_mats().rust);
    put_bits(g, sm, x, y, fz, 7, topBits, sla_mats().tread);
}

void sla_stamp_steel_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                          int walkZ, std::uint64_t edgeBits,
                          std::uint64_t postBits) {
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, sla_mats().rust);
    put_bits(g, sm, x, y, walkZ, 1, postBits, sla_mats().pipe_metal);
    put_bits(g, sm, x, y, walkZ, 2, postBits, sla_mats().pipe_metal);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, sla_mats().tin);
}

void sla_stamp_pendant_boom(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                            int lampBaseZ, int topAnchorZ) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampBaseZ, wz, kSlaFixture4x4, sla_mats().tin);
    for (int z = lampBaseZ + 1; z < topAnchorZ; ++z) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kSlaHook2x2, sla_mats().pipe_metal);
    }
}

void sla_pour_liquid_layers(World& world, int x, int y, int z, int szLo,
                            int szHi, CellType mat) {
    for (int sz = szLo; sz <= szHi; ++sz) {
        for (int sy = 0; sy < kSubDim; ++sy) {
            for (int sx = 0; sx < kSubDim; ++sx) {
                put_atom(world, x, y, z, sx, sy, sz, mat);
            }
        }
    }
}

bool sla_in_blood_trough(const SlaPlan& plan, int x, int y) {
    const int bx = lattice_axis_of(x);
    const int by = lattice_axis_of(y);
    const int ox = lattice_coord(bx);
    const int oy = lattice_coord(by);
    int u = wrap_delta(ox, x, kSlaDim);
    int v = wrap_delta(oy, y, kSlaDim);
    int qbx = bx;
    int qby = by;
    if (u < 0) {
        u += kLatticeSpacing;
        qbx = (bx + kLatticeDim - 1) & (kLatticeDim - 1);
    }
    if (v < 0) {
        v += kLatticeSpacing;
        qby = (by + kLatticeDim - 1) & (kLatticeDim - 1);
    }
    if (!plan.bays[qby][qbx].isButcherHall) return false;
    return (u == 14 || u == 18) && (v >= 8 && v <= 24);
}

void sla_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm,
                           const SlaPlan& plan) {
    const CellType conc = sla_mats().concrete;
    const CellType dconc = sla_mats().dirty_concrete;
    const CellType wtile = sla_mats().white_ceramic_tile;
    const CellType turq = sla_mats().ceramic_tile;

    for (int z = 0; z <= 1; ++z) {
        for (int y = 0; y < kSlaDim; ++y)
            for (int x = 0; x < kSlaDim; ++x) put_cell(g, sm, x, y, z, conc);
    }
    for (int y = 0; y < kSlaDim; ++y) {
        for (int x = 0; x < kSlaDim; ++x) {
            if (sla_in_blood_trough(plan, x, y)) {
                for (int wz = 0; wz <= 4; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kSlaAllBits, conc);
                put_bits(g, sm, x, y, 2, 5, kSlaAllBits, turq);
            } else {
                const bool seam = ((x & 3) == 0) || ((y & 3) == 0);
                for (int wz = 0; wz < 7; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kSlaAllBits, conc);
                put_bits(g, sm, x, y, 2, 7, kSlaAllBits, seam ? dconc : wtile);
            }
        }
    }
    for (int z = kSlaVaultCeilZ; z <= kSlaRoofTopZ; ++z) {
        for (int y = 0; y < kSlaDim; ++y)
            for (int x = 0; x < kSlaDim; ++x) put_cell(g, sm, x, y, z, conc);
    }
}

void sla_stamp_abattoir_vault(MacroGrid& g, SubField<CellType>& sm) {
    const CellType dconc = sla_mats().dirty_concrete;
    const CellType rust = sla_mats().rust;
    const CellType turq = sla_mats().ceramic_tile;
    const CellType slate = sla_mats().asbestos_slate;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            for (int v = 6; v <= 26; ++v) {
                const bool isTruss =
                    (v == 8 || v == 12 || v == 16 || v == 20 || v == 24);
                for (int u = 6; u <= 26; ++u) {
                    const int du = u - 16;
                    const int adu = du < 0 ? -du : du;
                    const int botZ = adu >= 9 ? 21 : (adu >= 6 ? 22 : 23);
                    const int lowZ = isTruss ? (botZ - 1) : botZ;
                    for (int z = lowZ; z < kSlaVaultCeilZ; ++z) {
                        const CellType mat =
                            (isTruss && z == lowZ) ? rust : slate;
                        put_cell(g, sm, ox + u, oy + v, z, mat);
                    }
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int u0 = sla_tower_half(nx, ny) + 1;
            const int u1 = kLatticeSpacing -
                           sla_tower_half((nx + 1) & (kLatticeDim - 1), ny) - 1;
            for (int u = u0; u <= u1; ++u) {
                const bool isRib = (u == 10 || u == 16 || u == 22);
                for (int dy = -1; dy <= 2; ++dy) {
                    const int lowZ =
                        (dy == -1 || dy == 2) ? 21 : (isRib ? 22 : 23);
                    for (int z = lowZ; z < kSlaVaultCeilZ; ++z) {
                        put_cell(g, sm, cx + u, cy + dy, z,
                                 (isRib && z == lowZ) ? turq : dconc);
                    }
                }
            }
            const int v0 = sla_tower_half(nx, ny) + 1;
            const int v1 = kLatticeSpacing -
                           sla_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) - 1;
            for (int v = v0; v <= v1; ++v) {
                const bool isRib = (v == 10 || v == 16 || v == 22);
                for (int dx = -1; dx <= 2; ++dx) {
                    const int lowZ =
                        (dx == -1 || dx == 2) ? 21 : (isRib ? 22 : 23);
                    for (int z = lowZ; z < kSlaVaultCeilZ; ++z) {
                        put_cell(g, sm, cx + dx, cy + v, z,
                                 (isRib && z == lowZ) ? turq : dconc);
                    }
                }
            }
        }
    }
}

void sla_stamp_lift_airlock(MacroGrid& g, SubField<CellType>& sm, int cx,
                            int cy) {
    const int hw = kSlaLiftHalf;
    const int inW = hw - 1;
    const CellType conc = sla_mats().concrete;
    const CellType wtile = sla_mats().white_ceramic_tile;
    const CellType turq = sla_mats().ceramic_tile;
    const CellType rust = sla_mats().rust;
    const CellType pipe = sla_mats().pipe_metal;
    const CellType tread = sla_mats().tread;
    const CellType herm = sla_mats().door_hermetic;

    for (int t = 0; t < kSlaTierCount; ++t) {
        const int wz0 = kSlaTierWalkZ[t];
        const int fz = wz0 - 1;
        const int ceilZ = wz0 + kSlaRoomH;

        for (int dy = -inW; dy <= inW; ++dy) {
            for (int dx = -inW; dx <= inW; ++dx) {
                if (dx >= -kFastShaftR && dx <= kFastShaftR &&
                    dy >= -kFastShaftR && dy <= kFastShaftR) {
                    continue;
                }
                if (t == 1) {
                    for (int wz = 0; wz < 7; ++wz)
                        put_bits(g, sm, cx + dx, cy + dy, fz, wz, kSlaAllBits,
                                 conc);
                }
                const bool drainAxis = (dx == 0 || dy == 0);
                const bool gutter =
                    (dx == -inW || dx == inW || dy == -inW || dy == inW);
                put_bits(g, sm, cx + dx, cy + dy, fz, 7, kSlaAllBits,
                         drainAxis ? tread : (gutter ? turq : wtile));

                put_bits(g, sm, cx + dx, cy + dy, ceilZ, 0, kSlaAllBits, wtile);
                for (int wz = 1; wz < kSubDim; ++wz)
                    put_bits(g, sm, cx + dx, cy + dy, ceilZ, wz, kSlaAllBits,
                             conc);
            }
        }

        for (int d = -3; d <= 3; ++d) {
            sla_stamp_monorail_cell(g, sm, cx + d, cy + 3, wz0 + 2, 0,
                                    (d & 1) == 0);
            sla_stamp_monorail_cell(g, sm, cx + d, cy - 3, wz0 + 2, 0,
                                    (d & 1) == 0);
            sla_stamp_monorail_cell(g, sm, cx + 3, cy + d, wz0 + 2, 1,
                                    (d & 1) == 0);
            sla_stamp_monorail_cell(g, sm, cx - 3, cy + d, wz0 + 2, 1,
                                    (d & 1) == 0);
        }

        put_bits(g, sm, cx + hw, cy, fz, 6, kSlaAllBits, conc);
        put_bits(g, sm, cx + hw, cy, fz, 7, kSlaAllBits, tread);
        put_bits(g, sm, cx - hw, cy, fz, 6, kSlaAllBits, conc);
        put_bits(g, sm, cx - hw, cy, fz, 7, kSlaAllBits, tread);
        put_bits(g, sm, cx, cy + hw, fz, 6, kSlaAllBits, conc);
        put_bits(g, sm, cx, cy + hw, fz, 7, kSlaAllBits, tread);
        put_bits(g, sm, cx, cy - hw, fz, 6, kSlaAllBits, conc);
        put_bits(g, sm, cx, cy - hw, fz, 7, kSlaAllBits, tread);

        for (int z = wz0; z <= ceilZ; ++z) {
            const bool isFloorLevel = (z == wz0);
            const bool isMidLevel = (z == wz0 + 1);
            const bool isTopLevel = (z == wz0 + 2);
            const bool isDoorZ = isFloorLevel || isMidLevel;
            const bool isCeilSlab = (z == ceilZ);

            for (int d = -inW; d <= inW; ++d) {
                const bool isViewWin = (d == -3 || d == -2 || d == 2 || d == 3);

                auto stamp_side = [&](int wx, int wy, int axis) {
                    if (isCeilSlab) {
                        sla_stamp_thin_wall(g, sm, wx, wy, z, axis, conc);
                    } else if (d == 0 && isDoorZ) {
                        return;
                    } else if (d == 0 && isTopLevel) {
                        sla_stamp_thin_wall(g, sm, wx, wy, z, axis, herm);
                    } else if (isViewWin && isFloorLevel) {
                        const std::uint64_t pat =
                            axis == 0 ? kSlaWallX34 : kSlaWallY34;
                        for (int wz = 0; wz < 3; ++wz)
                            put_bits(g, sm, wx, wy, z, wz, pat, turq);
                        for (int wz = 3; wz < kSubDim; ++wz)
                            put_bits(g, sm, wx, wy, z, wz, pat,
                                     sla_mats().glass);
                    } else if (isViewWin && isMidLevel) {
                        sla_stamp_glass_wall(g, sm, wx, wy, z, axis, false,
                                             rust);
                    } else if (isViewWin && isTopLevel) {
                        sla_stamp_glass_wall(g, sm, wx, wy, z, axis, true,
                                             pipe);
                    } else if ((d == -1 || d == 1) && !isFloorLevel) {
                        sla_stamp_glass_wall(g, sm, wx, wy, z, axis,
                                             isTopLevel, pipe);
                    } else if (isFloorLevel) {
                        sla_stamp_dado_wall(g, sm, wx, wy, z, axis, turq,
                                            wtile);
                    } else {
                        sla_stamp_thin_wall(g, sm, wx, wy, z, axis, wtile);
                    }
                };

                stamp_side(cx + hw, cy + d, 0);
                stamp_side(cx - hw, cy + d, 0);
                stamp_side(cx + d, cy + hw, 1);
                stamp_side(cx + d, cy - hw, 1);
            }
        }
    }

    for (int z = 2; z < kSlaVaultCeilZ; ++z) {
        for (int sy : {-hw, hw}) {
            for (int sx : {-hw, hw}) {
                put_cell(g, sm, cx + sx, cy + sy, z,
                         (z & 3) == 0 ? rust : conc);
            }
        }
        if ((z >= 7 && z <= 10) || z >= 16) {
            const CellType fascia =
                (z & 3) == 0 ? rust : sla_mats().dirty_concrete;
            for (int d = -inW; d <= inW; ++d) {
                sla_stamp_thin_wall(g, sm, cx + hw, cy + d, z, 0, fascia);
                sla_stamp_thin_wall(g, sm, cx - hw, cy + d, z, 0, fascia);
                sla_stamp_thin_wall(g, sm, cx + d, cy + hw, z, 1, fascia);
                sla_stamp_thin_wall(g, sm, cx + d, cy - hw, z, 1, fascia);
            }
        }
    }
}

void sla_stamp_process_tower(MacroGrid& g, SubField<CellType>& sm, int cx,
                             int cy, int halfW, bool eastDoor, bool westDoor,
                             bool northDoor, bool southDoor,
                             const std::uint8_t (&roles)[kSlaTierCount]) {
    const int inW = halfW - 1;
    const CellType conc = sla_mats().concrete;
    const CellType wtile = sla_mats().white_ceramic_tile;
    const CellType turq = sla_mats().ceramic_tile;
    const CellType herm = sla_mats().door_hermetic;

    for (int t = 0; t < kSlaTierCount; ++t) {
        const int wz0 = kSlaTierWalkZ[t];
        const int fz = wz0 - 1;
        const int ceilZ = wz0 + kSlaRoomH;
        const std::uint8_t role = roles[t];
        const bool isHerm =
            (role == kSlaRoleColdVault || role == kSlaRoleVetLab ||
             role == kSlaRoleGuardPost);

        CellType flMat = wtile;
        if (role == kSlaRoleColdVault)
            flMat = sla_mats().tread;
        else if (role == kSlaRoleWashDecontam)
            flMat = turq;
        else if (role == kSlaRoleVetLab)
            flMat = sla_mats().terrazzo;
        else if (role == kSlaRoleShiftCanteen)
            flMat = sla_mats().terrazzo;
        else if (role == kSlaRoleGuardPost)
            flMat = sla_mats().rubber_floor;

        CellType upperSkin = wtile;
        if (role == kSlaRoleColdVault)
            upperSkin = sla_mats().tin;
        else if (role == kSlaRoleWashDecontam)
            upperSkin = turq;
        else if (role == kSlaRoleShiftCanteen)
            upperSkin = sla_mats().painted_concrete;
        else if (role == kSlaRoleGuardPost)
            upperSkin = sla_mats().dirty_concrete;

        for (int dy = -inW; dy <= inW; ++dy) {
            for (int dx = -inW; dx <= inW; ++dx) {
                if (t == 1) {
                    for (int wz = 0; wz < 7; ++wz)
                        put_bits(g, sm, cx + dx, cy + dy, fz, wz, kSlaAllBits,
                                 conc);
                }
                put_bits(g, sm, cx + dx, cy + dy, fz, 7, kSlaAllBits, flMat);
                put_bits(g, sm, cx + dx, cy + dy, ceilZ, 0, kSlaAllBits,
                         role == kSlaRoleColdVault ? sla_mats().tin : wtile);
                for (int wz = 1; wz < kSubDim; ++wz)
                    put_bits(g, sm, cx + dx, cy + dy, ceilZ, wz, kSlaAllBits,
                             conc);
            }
        }

        const CellType thrMat = t == 0 ? sla_mats().terrazzo : sla_mats().tread;
        if (eastDoor) {
            put_bits(g, sm, cx + halfW, cy, fz, 6, kSlaAllBits, conc);
            put_bits(g, sm, cx + halfW, cy, fz, 7, kSlaAllBits, thrMat);
        }
        if (westDoor) {
            put_bits(g, sm, cx - halfW, cy, fz, 6, kSlaAllBits, conc);
            put_bits(g, sm, cx - halfW, cy, fz, 7, kSlaAllBits, thrMat);
        }
        if (northDoor) {
            put_bits(g, sm, cx, cy + halfW, fz, 6, kSlaAllBits, conc);
            put_bits(g, sm, cx, cy + halfW, fz, 7, kSlaAllBits, thrMat);
        }
        if (southDoor) {
            put_bits(g, sm, cx, cy - halfW, fz, 6, kSlaAllBits, conc);
            put_bits(g, sm, cx, cy - halfW, fz, 7, kSlaAllBits, thrMat);
        }

        for (int z = wz0; z <= ceilZ; ++z) {
            const bool isDoorZ = (z == wz0 || z == wz0 + 1);
            const bool isWinZ = (z == wz0 + 1);
            const bool isLintelZ = (z == wz0 + 2);
            const bool isCeilSlab = (z == ceilZ);

            for (int d = -inW; d <= inW; ++d) {
                const bool isRibbonWin =
                    isWinZ && (d == -2 || d == -1 || d == 1 || d == 2);

                auto stamp_side = [&](int wx, int wy, int axis, bool hasDoor) {
                    if (isCeilSlab) {
                        sla_stamp_thin_wall(g, sm, wx, wy, z, axis, conc);
                    } else if (hasDoor && d == 0 && isDoorZ) {
                        return;
                    } else if (hasDoor && d == 0 && isLintelZ && isHerm) {
                        sla_stamp_thin_wall(g, sm, wx, wy, z, axis, herm);
                    } else if (isRibbonWin) {
                        sla_stamp_glass_wall(g, sm, wx, wy, z, axis, true,
                                             sla_mats().tin);
                    } else if (z == wz0) {
                        sla_stamp_dado_wall(g, sm, wx, wy, z, axis, turq,
                                            upperSkin);
                    } else {
                        sla_stamp_thin_wall(g, sm, wx, wy, z, axis, upperSkin);
                    }
                };

                stamp_side(cx + halfW, cy + d, 0, eastDoor);
                stamp_side(cx - halfW, cy + d, 0, westDoor);
                stamp_side(cx + d, cy + halfW, 1, northDoor);
                stamp_side(cx + d, cy - halfW, 1, southDoor);
            }
        }
    }

    for (int z = 2; z < kSlaVaultCeilZ; ++z) {
        for (int sy : {-halfW, halfW}) {
            for (int sx : {-halfW, halfW}) {
                put_cell(g, sm, cx + sx, cy + sy, z,
                         (z & 3) == 0 ? sla_mats().rust : conc);
            }
        }
        if ((z >= 7 && z <= 10) || z >= 16) {
            const CellType band =
                (z & 3) == 0 ? sla_mats().rust : sla_mats().dirty_concrete;
            for (int d = -inW; d <= inW; ++d) {
                sla_stamp_thin_wall(g, sm, cx + halfW, cy + d, z, 0, band);
                sla_stamp_thin_wall(g, sm, cx - halfW, cy + d, z, 0, band);
                sla_stamp_thin_wall(g, sm, cx + d, cy + halfW, z, 1, band);
                sla_stamp_thin_wall(g, sm, cx + d, cy - halfW, z, 1, band);
            }
        }
    }
}

void sla_stamp_arteries(MacroGrid& g, SubField<CellType>& sm) {
    const int wz1 = kSlaTierWalkZ[1];
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int u0 = sla_tower_half(nx, ny) + 1;
            const int u1 = kLatticeSpacing -
                           sla_tower_half((nx + 1) & (kLatticeDim - 1), ny) - 1;
            for (int u = u0; u <= u1; ++u) {
                const int x = cx + u;
                put_bits(g, sm, x, cy - 1, 2, 7, kSlaAllBits,
                         sla_mats().ceramic_tile);
                put_bits(g, sm, x, cy, 2, 7, kSlaAllBits,
                         sla_mats().white_ceramic_tile);
                put_bits(g, sm, x, cy + 1, 2, 7, kSlaAllBits,
                         sla_mats().white_ceramic_tile);
                put_bits(g, sm, x, cy + 2, 2, 7, kSlaAllBits,
                         sla_mats().ceramic_tile);

                sla_stamp_monorail_cell(g, sm, x, cy, 6, 0, (u & 3) == 0);
                sla_stamp_monorail_cell(g, sm, x, cy + 1, 16, 0, (u & 3) == 0);

                const bool branchOpen = (u == 15 || u == 16);
                const bool beamSlot = (u == 10 || u == 16 || u == 22);
                const bool solidDeck = (u == u0 || u == u1 || beamSlot);
                sla_stamp_catwalk_cell(g, sm, x, cy, wz1, solidDeck);
                sla_stamp_catwalk_cell(g, sm, x, cy + 1, wz1, solidDeck);
                if (!branchOpen) {
                    sla_stamp_steel_rail(g, sm, x, cy, wz1, kSlaEdgeY0,
                                         kSlaPostsY0);
                    sla_stamp_steel_rail(g, sm, x, cy + 1, wz1, kSlaEdgeY7,
                                         kSlaPostsY7);
                }
                if (beamSlot) {
                    sla_stamp_pendant_boom(g, sm, x, cy, 7, 11);
                    sla_stamp_pendant_boom(g, sm, x, cy + 1, 17, 22);
                }
            }

            const int v0 = sla_tower_half(nx, ny) + 1;
            const int v1 = kLatticeSpacing -
                           sla_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) - 1;
            for (int v = v0; v <= v1; ++v) {
                const int y = cy + v;
                put_bits(g, sm, cx - 1, y, 2, 7, kSlaAllBits,
                         sla_mats().ceramic_tile);
                put_bits(g, sm, cx, y, 2, 7, kSlaAllBits,
                         sla_mats().white_ceramic_tile);
                put_bits(g, sm, cx + 1, y, 2, 7, kSlaAllBits,
                         sla_mats().white_ceramic_tile);
                put_bits(g, sm, cx + 2, y, 2, 7, kSlaAllBits,
                         sla_mats().ceramic_tile);

                sla_stamp_monorail_cell(g, sm, cx, y, 6, 1, (v & 3) == 0);
                sla_stamp_monorail_cell(g, sm, cx + 1, y, 16, 1, (v & 3) == 0);

                const bool sideOpen = (v == 15 || v == 16);
                const bool beamSlot = (v == 10 || v == 16 || v == 22);
                const bool solidDeck = (v == v0 || v == v1 || beamSlot);
                sla_stamp_catwalk_cell(g, sm, cx, y, wz1, solidDeck);
                sla_stamp_catwalk_cell(g, sm, cx + 1, y, wz1, solidDeck);
                if (!sideOpen) {
                    sla_stamp_steel_rail(g, sm, cx, y, wz1, kSlaEdgeX0,
                                         kSlaPostsX0);
                    sla_stamp_steel_rail(g, sm, cx + 1, y, wz1, kSlaEdgeX7,
                                         kSlaPostsX7);
                }
                if (beamSlot) {
                    sla_stamp_pendant_boom(g, sm, cx, y, 7, 11);
                    sla_stamp_pendant_boom(g, sm, cx + 1, y, 17, 22);
                }
            }
        }
    }
}

void sla_stamp_cold_chamber(MacroGrid& g, SubField<CellType>& sm, int ox,
                            int oy, int cu, int cv, bool doorEast) {
    const CellType conc = sla_mats().concrete;
    const CellType tin = sla_mats().tin;
    const CellType turq = sla_mats().ceramic_tile;
    const CellType tread = sla_mats().tread;
    const CellType herm = sla_mats().door_hermetic;

    for (int dv = -1; dv <= 1; ++dv) {
        for (int du = -1; du <= 1; ++du) {
            put_bits(g, sm, ox + cu + du, oy + cv + dv, 2, 7, kSlaAllBits,
                     tread);
            put_bits(g, sm, ox + cu + du, oy + cv + dv, 6, 0, kSlaAllBits, tin);
            for (int wz = 1; wz < kSubDim; ++wz)
                put_bits(g, sm, ox + cu + du, oy + cv + dv, 6, wz, kSlaAllBits,
                         conc);
        }
    }

    for (int sy : {-2, 2}) {
        for (int sx : {-2, 2}) {
            for (int z = 3; z <= 6; ++z)
                put_cell(g, sm, ox + cu + sx, oy + cv + sy, z,
                         z == 3 ? turq : tin);
        }
    }

    for (int z = 3; z <= 6; ++z) {
        for (int d = -1; d <= 1; ++d) {
            auto side = [&](int wx, int wy, int axis, bool isDoorSide) {
                if (z == 6) {
                    sla_stamp_thin_wall(g, sm, wx, wy, z, axis, conc);
                } else if (isDoorSide && d == 0 && (z == 3 || z == 4)) {
                    return;
                } else if (isDoorSide && d == 0 && z == 5) {
                    sla_stamp_thin_wall(g, sm, wx, wy, z, axis, herm);
                } else if (z == 3) {
                    sla_stamp_dado_wall(g, sm, wx, wy, z, axis, turq, tin);
                } else if (z == 4 && isDoorSide) {
                    sla_stamp_glass_wall(g, sm, wx, wy, z, axis, false, tin);
                } else {
                    sla_stamp_thin_wall(g, sm, wx, wy, z, axis, tin);
                }
            };
            side(ox + cu + 2, oy + cv + d, 0, doorEast);
            side(ox + cu - 2, oy + cv + d, 0, !doorEast);
            side(ox + cu + d, oy + cv + 2, 1, false);
            side(ox + cu + d, oy + cv - 2, 1, false);
        }
    }
}

void sla_stamp_butcher_hall_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                                int oy, std::uint8_t variant) {
    for (int v = 7; v <= 25; ++v) {
        for (int u = 7; u <= 25; ++u) {
            if ((u == 14 || u == 18) && (v >= 8 && v <= 24)) {
                if (v == 10 || v == 16 || v == 22) {
                    put_bits(g, sm, ox + u, oy + v, 2, 7, kSlaGrateBars,
                             sla_mats().tread);
                }
                continue;
            }
            const bool cross = (u >= 15 && u <= 17) || (v >= 15 && v <= 17);
            const bool gutterRim = (u == 13 || u == 15 || u == 17 || u == 19) &&
                                   (v >= 8 && v <= 24);
            put_bits(g, sm, ox + u, oy + v, 2, 7, kSlaAllBits,
                     gutterRim ? sla_mats().dirty_concrete
                               : (cross ? sla_mats().terrazzo
                                        : sla_mats().white_ceramic_tile));
        }
    }

    sla_stamp_cold_chamber(g, sm, ox, oy, 10, 10, true);
    sla_stamp_cold_chamber(g, sm, ox, oy, 22, 10, false);
    sla_stamp_cold_chamber(g, sm, ox, oy, 10, 22, true);
    sla_stamp_cold_chamber(g, sm, ox, oy, 22, 22, false);

    for (int z = 3; z <= 10; ++z) {
        put_cell(g, sm, ox + 16, oy + 16, z,
                 (z & 3) == 0 ? sla_mats().rust : sla_mats().pipe_metal);
    }

    for (int u = 8; u <= 24; ++u) {
        sla_stamp_monorail_cell(g, sm, ox + u, oy + 14, 7, 0, (u & 1) == 0);
        sla_stamp_monorail_cell(g, sm, ox + u, oy + 18, 7, 0, (u & 1) == 0);
        sla_stamp_monorail_cell(g, sm, ox + u, oy + 15, 17, 0, (u & 3) == 0);
    }
    for (int v = 8; v <= 24; ++v) {
        sla_stamp_monorail_cell(g, sm, ox + 14, oy + v, 8, 1, (v & 1) == 0);
        sla_stamp_monorail_cell(g, sm, ox + 18, oy + v, 8, 1, (v & 1) == 0);
        sla_stamp_monorail_cell(g, sm, ox + 16, oy + v, 17, 1, (v & 3) == 0);
    }

    const int wz1 = kSlaTierWalkZ[1];
    for (int v = 15; v <= 16; ++v) {
        for (int u = 15; u <= 16; ++u)
            sla_stamp_catwalk_cell(g, sm, ox + u, oy + v, wz1, true);
    }
    for (int u = 2; u <= 14; ++u) {
        sla_stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz1, u >= 13);
        sla_stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz1, u >= 13);
        sla_stamp_steel_rail(g, sm, ox + u, oy + 15, wz1, kSlaEdgeY0,
                             kSlaPostsY0);
        sla_stamp_steel_rail(g, sm, ox + u, oy + 16, wz1, kSlaEdgeY7,
                             kSlaPostsY7);
    }
    for (int u = 17; u <= 31; ++u) {
        sla_stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz1, u <= 19);
        sla_stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz1, u <= 19);
        sla_stamp_steel_rail(g, sm, ox + u, oy + 15, wz1, kSlaEdgeY0,
                             kSlaPostsY0);
        sla_stamp_steel_rail(g, sm, ox + u, oy + 16, wz1, kSlaEdgeY7,
                             kSlaPostsY7);
    }
    for (int v = 2; v <= 14; ++v) {
        sla_stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz1, v >= 13);
        sla_stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz1, v >= 13);
        sla_stamp_steel_rail(g, sm, ox + 15, oy + v, wz1, kSlaEdgeX0,
                             kSlaPostsX0);
        sla_stamp_steel_rail(g, sm, ox + 16, oy + v, wz1, kSlaEdgeX7,
                             kSlaPostsX7);
    }
    for (int v = 17; v <= 31; ++v) {
        sla_stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz1, v <= 19);
        sla_stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz1, v <= 19);
        sla_stamp_steel_rail(g, sm, ox + 15, oy + v, wz1, kSlaEdgeX0,
                             kSlaPostsX0);
        sla_stamp_steel_rail(g, sm, ox + 16, oy + v, wz1, kSlaEdgeX7,
                             kSlaPostsX7);
    }

    for (int p : {10, 22}) {
        sla_stamp_pendant_boom(g, sm, ox + p, oy + 15, 7, 11);
        sla_stamp_pendant_boom(g, sm, ox + 15, oy + p, 7, 11);
        sla_stamp_pendant_boom(g, sm, ox + p, oy + 16, 17, 22);
        sla_stamp_pendant_boom(g, sm, ox + 16, oy + p, 17, 22);
    }
    if ((variant & 1u) != 0u) {
        for (int u = 13; u <= 19; ++u)
            sla_stamp_monorail_cell(g, sm, ox + u, oy + 16, 10, 0,
                                    (u & 1) == 0);
    }
}

void sla_stamp_sterilization_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                                 int oy, std::uint8_t variant) {
    const CellType conc = sla_mats().concrete;
    const CellType dconc = sla_mats().dirty_concrete;
    const CellType turq = sla_mats().ceramic_tile;
    const CellType wtile = sla_mats().white_ceramic_tile;
    const CellType tread = sla_mats().tread;
    const CellType rust = sla_mats().rust;
    const CellType pipe = sla_mats().pipe_metal;
    const CellType tin = sla_mats().tin;

    for (int v = 7; v <= 25; ++v) {
        for (int u = 7; u <= 25; ++u) {
            const bool curb = ((u == 18 || u == 22) && (v >= 8 && v <= 11)) ||
                              ((v == 8 || v == 11) && (u >= 18 && u <= 22));
            put_bits(g, sm, ox + u, oy + v, 2, 7, kSlaAllBits,
                     curb ? turq : dconc);
        }
    }

    for (int v = 8; v <= 11; ++v) {
        for (int u = 18; u <= 22; ++u) {
            const bool corner = (u == 18 || u == 22) && (v == 8 || v == 11);
            put_cell(g, sm, ox + u, oy + v, 6, tin);
            for (int z = 3; z <= 5; ++z) {
                if (corner) {
                    put_cell(g, sm, ox + u, oy + v, z,
                             z == 4 ? rust : pipe);
                } else if (u == 18 || u == 22) {
                    if (z == 3) {
                        sla_stamp_dado_wall(g, sm, ox + u, oy + v, z, 0, turq,
                                            wtile);
                    } else {
                        sla_stamp_glass_wall(g, sm, ox + u, oy + v, z, 0,
                                             z == 5, pipe);
                    }
                } else if (v == 8 || v == 11) {
                    if (z == 3) {
                        sla_stamp_dado_wall(g, sm, ox + u, oy + v, z, 1, turq,
                                            wtile);
                    } else {
                        sla_stamp_glass_wall(g, sm, ox + u, oy + v, z, 1,
                                             z == 5, pipe);
                    }
                }
            }
        }
    }

    const int x0 = ox + 7;
    const int y0 = oy + 14;
    for (int z = 2; z <= 11; ++z) {
        put_cell(g, sm, x0 - 1, y0, z, (z & 3) == 0 ? rust : conc);
        put_cell(g, sm, x0 - 1, y0 + 3, z, (z & 3) == 0 ? rust : conc);
    }
    for (int z = 2; z <= 9; ++z) {
        put_cell(g, sm, x0 + 7, y0 - 1, z, (z & 3) == 0 ? rust : conc);
        put_cell(g, sm, x0 + 7, y0 + 4, z, (z & 3) == 0 ? rust : conc);
    }

    for (int f = 0; f < 4; ++f) {
        const int baseSub = kSlaTierWalkZ[0] * kSubDim + 18 * f;
        const bool goPosX = (f & 1) == 0;
        const int landX = goPosX ? x0 : (x0 + 6);

        if (f > 0) {
            const int platTop = baseSub - 1;
            for (int dy = 0; dy < 4; ++dy) {
                for (int dx = 0; dx < 2; ++dx) {
                    for (int th = platTop - 1; th <= platTop; ++th) {
                        const CellType mat = th == platTop ? tread : dconc;
                        put_bits(g, sm, landX + dx, y0 + dy,
                                 wrap_macro(th >> 3), th & 7, kSlaAllBits, mat);
                    }
                }
            }
        }

        const int laneY = goPosX ? y0 : (y0 + 2);
        for (int t = 0; t < 32; ++t) {
            const int topH = baseSub + kSlaStepH[t];
            const int cs = t >> 3;
            const int inC = t & 7;
            const int fx = goPosX ? (x0 + 2 + cs) : (x0 + 5 - cs);
            const int sx = goPosX ? inC : (7 - inC);
            std::uint64_t colMask = 0ull;
            for (int sy = 0; sy < kSubDim; ++sy)
                colMask |= std::uint64_t{1} << (sy * kSubDim + sx);

            for (int row = 0; row < 2; ++row) {
                for (int th = topH - 1; th <= topH; ++th) {
                    const CellType mat = th == topH ? tread : dconc;
                    put_bits(g, sm, fx, laneY + row, wrap_macro(th >> 3),
                             th & 7, colMask, mat);
                }
            }
        }
    }

    const int topZ = kSlaTierWalkZ[1];
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 6, kSlaAllBits, rust);
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 7, kSlaAllBits, tread);
        }
    }

    for (int u = 2; u <= 6; ++u) {
        sla_stamp_catwalk_cell(g, sm, ox + u, oy + 15, topZ, true);
        sla_stamp_catwalk_cell(g, sm, ox + u, oy + 16, topZ, true);
        sla_stamp_steel_rail(g, sm, ox + u, oy + 15, topZ, kSlaEdgeY0,
                             kSlaPostsY0);
        sla_stamp_steel_rail(g, sm, ox + u, oy + 16, topZ, kSlaEdgeY7,
                             kSlaPostsY7);
    }
    for (int u = 7; u <= 14; ++u) {
        sla_stamp_catwalk_cell(g, sm, ox + u, oy + 18, topZ, u <= 9);
        sla_stamp_catwalk_cell(g, sm, ox + u, oy + 19, topZ, u <= 9);
        if (u > 8)
            sla_stamp_steel_rail(g, sm, ox + u, oy + 18, topZ, kSlaEdgeY0,
                                 kSlaPostsY0);
        sla_stamp_steel_rail(g, sm, ox + u, oy + 19, topZ, kSlaEdgeY7,
                             kSlaPostsY7);
    }
    for (int v = 2; v <= 31; ++v) {
        sla_stamp_catwalk_cell(g, sm, ox + 15, oy + v, topZ,
                               v == 15 || v == 16 || v == 18 || v == 19);
        sla_stamp_catwalk_cell(g, sm, ox + 16, oy + v, topZ,
                               v == 15 || v == 16 || v == 18 || v == 19);
        const bool westOpen = (v == 18 || v == 19);
        const bool eastOpen = (v == 15 || v == 16 || v == 18);
        if (!westOpen)
            sla_stamp_steel_rail(g, sm, ox + 15, oy + v, topZ, kSlaEdgeX0,
                                 kSlaPostsX0);
        if (!eastOpen)
            sla_stamp_steel_rail(g, sm, ox + 16, oy + v, topZ, kSlaEdgeX7,
                                 kSlaPostsX7);
    }
    for (int u = 17; u <= 31; ++u) {
        sla_stamp_catwalk_cell(g, sm, ox + u, oy + 15, topZ, u == 22);
        sla_stamp_catwalk_cell(g, sm, ox + u, oy + 16, topZ, u == 22);
        sla_stamp_steel_rail(g, sm, ox + u, oy + 15, topZ, kSlaEdgeY0,
                             kSlaPostsY0);
        if (u < 21 || u > 23)
            sla_stamp_steel_rail(g, sm, ox + u, oy + 16, topZ, kSlaEdgeY7,
                                 kSlaPostsY7);
    }
    for (int u = 17; u <= 23; ++u) {
        sla_stamp_catwalk_cell(g, sm, ox + u, oy + 18, topZ, true);
        if (u < 21 || u > 23)
            sla_stamp_steel_rail(g, sm, ox + u, oy + 18, topZ, kSlaEdgeY0,
                                 kSlaPostsY0);
    }
    for (int u = 21; u <= 23; ++u) {
        sla_stamp_catwalk_cell(g, sm, ox + u, oy + 17, topZ, true);
    }

    sla_stamp_pendant_boom(g, sm, ox + 16, oy + 10, 17, 22);
    sla_stamp_pendant_boom(g, sm, ox + 16, oy + 22, 17, 22);
    sla_stamp_pendant_boom(g, sm, ox + 20, oy + 15, 7, 11);
    if ((variant & 1u) != 0u) {
        for (int u = 18; u <= 22; ++u)
            sla_stamp_monorail_cell(g, sm, ox + u, oy + 13, 7, 0,
                                    (u & 1) == 0);
    }
}

void sla_pour_fluids(World& world, const SlaPlan& plan) {
    const CellType cBlood = sla_mats().blood;
    const CellType cWater = sla_mats().water;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (plan.bays[by][bx].isButcherHall) {
                for (int v = 8; v <= 24; ++v) {
                    const int hi = (v == 10 || v == 16 || v == 22) ? 6 : 7;
                    sla_pour_liquid_layers(world, ox + 14, oy + v, 2, 5, hi,
                                           cBlood);
                    sla_pour_liquid_layers(world, ox + 18, oy + v, 2, 5, hi,
                                           cBlood);
                }
            } else {
                for (int z = 3; z <= 4; ++z) {
                    for (int v = 9; v <= 10; ++v) {
                        for (int u = 19; u <= 21; ++u) {
                            sla_pour_liquid_layers(world, ox + u, oy + v, z, 0,
                                                   7, cWater);
                        }
                    }
                }
            }
        }
    }
}

void sla_paint_stains(World& world, const SlaPlan& plan) {
    const StainRGB bloodStain = kStainBlood;
    const StainRGB grimeStain = stain_of(sla_mats().dirty_concrete, 52);
    std::vector<std::uint32_t> dirty;
    dirty.reserve(64);

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const std::uint32_t baySeed = hash_u32(
                plan.salt ^ static_cast<std::uint32_t>(by * 31 + bx * 17));
            if (plan.bays[by][bx].isButcherHall) {
                for (int v = 8; v <= 24; v += 2) {
                    const int side = ((v + static_cast<int>(baySeed)) & 2) ? 13 : 19;
                    const int gx = (ox + side) * kSubDim + 4;
                    const int gy = (oy + v) * kSubDim + 4;
                    (void)stain_paint(world, gx, gy, 2 * kSubDim + 7,
                                      bloodStain);
                    (void)stain_paint(world, gx + 1, gy + 1, 2 * kSubDim + 7,
                                      bloodStain);
                }
                const vec3 centerOrigin{
                    (static_cast<float>(ox + 16) + 0.5f) * kCellSize,
                    (static_cast<float>(oy + 16) + 0.5f) * kCellSize,
                    3.2f * kCellSize};
                (void)stain_splat(world, centerOrigin, vec3{0.0f, 0.0f, -0.6f},
                                  4.8f, 18, bloodStain, baySeed ^ 0xB100Du,
                                  dirty);
                const vec3 drainOrigin{
                    (static_cast<float>(ox + 14) + 0.5f) * kCellSize,
                    (static_cast<float>(oy + 10) + 0.5f) * kCellSize,
                    3.0f * kCellSize};
                (void)stain_splat(world, drainOrigin, vec3{-0.4f, 0.0f, -0.7f},
                                  3.6f, 12, bloodStain, baySeed ^ 0xD4A1u,
                                  dirty);
            } else {
                const vec3 tankOrigin{
                    (static_cast<float>(ox + 20) + 0.5f) * kCellSize,
                    (static_cast<float>(oy + 11) + 0.5f) * kCellSize,
                    3.4f * kCellSize};
                (void)stain_splat(world, tankOrigin, vec3{0.0f, 0.2f, -0.6f},
                                  3.6f, 10, grimeStain, baySeed ^ 0x57E4u,
                                  dirty);
            }
        }
    }
}

void sla_fill_declared(std::uint8_t role, std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
    switch (role) {
        case kSlaRoleVetAirlock:
            decl[kVerbShelter] = 18;
            decl[kVerbStore] = 16;
            decl[kVerbDrink] = 14;
            decl[kVerbSocial] = 10;
            break;
        case kSlaRoleColdVault:
            decl[kVerbShelter] = 20;
            decl[kVerbStore] = 22;
            break;
        case kSlaRoleButcherRoom:
            decl[kVerbStore] = 18;
            decl[kVerbDrink] = 12;
            break;
        case kSlaRoleWashDecontam:
            decl[kVerbDrink] = 18;
            decl[kVerbToilet] = 20;
            break;
        case kSlaRoleVetLab:
            decl[kVerbShelter] = 18;
            decl[kVerbStore] = 18;
            decl[kVerbSocial] = 10;
            break;
        case kSlaRoleShiftCanteen:
            decl[kVerbEat] = 18;
            decl[kVerbDrink] = 14;
            decl[kVerbSocial] = 12;
            break;
        case kSlaRoleGuardPost:
            decl[kVerbShelter] = 22;
            decl[kVerbSleep] = 18;
            decl[kVerbStore] = 16;
            break;
        default:
            decl[kVerbStore] = 10;
            break;
    }
}

bool sla_role_hermetic(std::uint8_t role) {
    return role == kSlaRoleVetAirlock || role == kSlaRoleColdVault ||
           role == kSlaRoleVetLab || role == kSlaRoleGuardPost;
}

}

void slaughterhouse_declare_rules(World& world, int, const FloorSpec&,
                                  std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kSlaughterhouseGravity;
}

void slaughterhouse_apply_rules(World& world, int number, const FloorSpec&,
                                std::uint32_t seed) {
    SlaPlan plan;
    sla_build_plan(plan, seed, number);
    sla_pour_fluids(world, plan);
    sla_paint_stains(world, plan);
}

void generate_slaughterhouse_floor(World& world, int number, const FloorSpec&,
                                   std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kSlaDim; ++z)
        for (int y = 0; y < kSlaDim; ++y)
            for (int x = 0; x < kSlaDim; ++x) g.clear_cell(x, y, z);

    SlaPlan plan;
    sla_build_plan(plan, seed, number);

    sm.reserve_pages(240000);
    sla_stamp_base_strata(g, sm, plan);
    sla_stamp_abattoir_vault(g, sm);

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            if (sla_is_lift_tower(nx, ny)) {
                sla_stamp_lift_airlock(g, sm, cx, cy);
            } else {
                sla_stamp_process_tower(g, sm, cx, cy, kSlaTowerHalf, true,
                                        true, true, true,
                                        plan.towerRole[ny][nx]);
            }
        }
    }

    sla_stamp_arteries(g, sm);

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const SlaBayPlan& bp = plan.bays[by][bx];
            if (bp.isButcherHall) {
                sla_stamp_butcher_hall_bay(g, sm, ox, oy, bp.variant);
            } else {
                sla_stamp_sterilization_bay(g, sm, ox, oy, bp.variant);
                sla_stamp_process_tower(g, sm, ox + 22, oy + 22, 3, false,
                                        false, false, true, bp.annexRole);
            }
        }
    }
}

std::uint32_t slaughterhouse_doorways(int number, std::uint32_t seed,
                                      std::vector<Doorway>& out) {
    SlaPlan plan;
    sla_build_plan(plan, seed, number);

    const SubMask leafX = sla_wall_section(0);
    const SubMask leafY = sla_wall_section(1);
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int hw = sla_tower_half(nx, ny);
            for (int t = 0; t < kSlaTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kSlaTierWalkZ[t]);
                out.push_back(
                    Doorway{sla_w8(cx + hw), sla_w8(cy), cz, 2u, 0u, leafX});
                out.push_back(
                    Doorway{sla_w8(cx - hw), sla_w8(cy), cz, 2u, 0u, leafX});
                out.push_back(
                    Doorway{sla_w8(cx), sla_w8(cy + hw), cz, 2u, 1u, leafY});
                out.push_back(
                    Doorway{sla_w8(cx), sla_w8(cy - hw), cz, 2u, 1u, leafY});
                n += 4u;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (plan.bays[by][bx].isButcherHall) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kSlaTierWalkZ[0]);
                out.push_back(
                    Doorway{sla_w8(ox + 12), sla_w8(oy + 10), cz, 2u, 0u,
                            leafX});
                out.push_back(
                    Doorway{sla_w8(ox + 20), sla_w8(oy + 10), cz, 2u, 0u,
                            leafX});
                out.push_back(
                    Doorway{sla_w8(ox + 12), sla_w8(oy + 22), cz, 2u, 0u,
                            leafX});
                out.push_back(
                    Doorway{sla_w8(ox + 20), sla_w8(oy + 22), cz, 2u, 0u,
                            leafX});
                n += 4u;
            } else {
                for (int t = 0; t < kSlaTierCount; ++t) {
                    const std::uint8_t cz =
                        static_cast<std::uint8_t>(kSlaTierWalkZ[t]);
                    out.push_back(
                        Doorway{sla_w8(ox + 22), sla_w8(oy + 19), cz, 2u, 1u,
                                leafY});
                    ++n;
                }
            }
        }
    }
    return n;
}

std::uint32_t slaughterhouse_rooms(int number, std::uint32_t seed,
                                   FloorRooms& out, const FloorSpec* spec) {
    SlaPlan plan;
    sla_build_plan(plan, seed, number);

    std::int16_t decl[kVerbCount] = {};
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const bool lift = sla_is_lift_tower(nx, ny);
            for (int t = 0; t < kSlaTierCount; ++t) {
                const std::uint8_t role = plan.towerRole[ny][nx][t];
                sla_fill_declared(role, decl);
                const std::uint16_t tag =
                    sla_role_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kSlaTierWalkZ[t]);
                if (lift) {
                    const RoomBox ring[4] = {
                        RoomBox{sla_w8(cx - 4), sla_w8(cy - 4), z0, 9u, 3u,
                                kSlaRoomH},
                        RoomBox{sla_w8(cx - 4), sla_w8(cy + 2), z0, 9u, 3u,
                                kSlaRoomH},
                        RoomBox{sla_w8(cx - 4), sla_w8(cy - 1), z0, 3u, 3u,
                                kSlaRoomH},
                        RoomBox{sla_w8(cx + 2), sla_w8(cy - 1), z0, 3u, 3u,
                                kSlaRoomH},
                    };
                    if (room_declare(out, ring, 4, tag, owner, decl) != kNoRoom)
                        ++n;
                } else {
                    const RoomBox box{sla_w8(cx - 3), sla_w8(cy - 3), z0, 7u,
                                      7u, kSlaRoomH};
                    if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                        ++n;
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const SlaBayPlan& bp = plan.bays[by][bx];
            if (bp.isButcherHall) {
                static constexpr int kChamberCenters[4][2] = {
                    {10, 10}, {22, 10}, {10, 22}, {22, 22},
                };
                for (int bi = 0; bi < 4; ++bi) {
                    sla_fill_declared(kSlaRoleColdVault, decl);
                    const std::uint16_t tag = kRoomTagHermetic;
                    const std::uint16_t owner =
                        floor_room_owner(spec, seed, number, n, tag);
                    const RoomBox box{
                        sla_w8(ox + kChamberCenters[bi][0] - 1),
                        sla_w8(oy + kChamberCenters[bi][1] - 1),
                        static_cast<std::uint8_t>(kSlaTierWalkZ[0]), 3u, 3u,
                        kSlaRoomH};
                    if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                        ++n;
                }
            } else {
                for (int t = 0; t < kSlaTierCount; ++t) {
                    const std::uint8_t role = bp.annexRole[t];
                    sla_fill_declared(role, decl);
                    const std::uint16_t tag =
                        sla_role_hermetic(role) ? kRoomTagHermetic : 0u;
                    const std::uint16_t owner =
                        floor_room_owner(spec, seed, number, n, tag);
                    const std::uint8_t z0 =
                        static_cast<std::uint8_t>(kSlaTierWalkZ[t]);
                    const RoomBox box{sla_w8(ox + 20), sla_w8(oy + 20), z0, 5u,
                                      5u, kSlaRoomH};
                    if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                        ++n;
                }
            }
        }
    }
    return n;
}

}
