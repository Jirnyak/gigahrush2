#include "game/floors/conduit/conduit.h"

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

struct CnMats {
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_hermetic;
    CellType factory_wall;
    CellType glass;
    CellType lino;
    CellType methane;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType rubber_floor;
    CellType rust;
    CellType terrazzo;
    CellType tin;
    CellType toxic_gas;
    CellType tread;
    CellType white_ceramic_tile;
};

const CnMats& cn_mats() {
    static const CnMats m{
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_hermetic"),
        material_row("factory_wall"),
        material_row("glass"),
        material_row("lino"),
        material_row("methane"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("rubber_floor"),
        material_row("rust"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("toxic_gas"),
        material_row("tread"),
        material_row("white_ceramic_tile")};
    return m;
}

inline constexpr int kCnDim = kMacroDim;
inline constexpr int kCnTierCount = 2;
inline constexpr int kCnTierWalkZ[kCnTierCount] = {3, 13};
inline constexpr int kCnRoomH = 3;
inline constexpr int kCnVaultZ = 27;
inline constexpr int kCnTowerHalf = 4;
inline constexpr int kCnTowerIn = 3;

inline constexpr std::uint64_t kCnAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kCnGrateBars = 0x5555555555555555ull;
inline constexpr std::uint64_t kCnWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kCnWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kCnEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kCnEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kCnEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kCnEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kCnMidY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kCnFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kCnConduit2x2 = 0x0000001818000000ull;
inline constexpr std::uint64_t kCnPostsY0 = 0x0000000000000099ull;
inline constexpr std::uint64_t kCnPostsY7 = 0x9900000000000000ull;
inline constexpr std::uint64_t kCnPostsX0 = 0x0100000101000001ull;
inline constexpr std::uint64_t kCnPostsX7 = 0x8000008080000080ull;

inline constexpr int kCnStepH[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    3, 3, 3, 3, 4, 5, 6, 7,
    8, 8, 9, 9, 10, 10, 11, 11,
    11, 11, 11, 11, 12, 13, 14, 15,
};

inline std::uint8_t cn_w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask cn_wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kCnWallX34 : kCnWallY34;
    for (std::size_t wz = 0u; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

inline bool cn_is_lift_tower(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

enum : std::uint8_t {
    kCnRoleCascadeAirlock = 0,
    kCnRoleTransformerPost = 1,
    kCnRoleValveWorkshop = 2,
    kCnRoleDeconSanitary = 3,
    kCnRoleDutyGuardPost = 4,
    kCnRoleShelterCanteen = 5,
    kCnRoleShiftBarracks = 6,
};

struct CnBayPlan {
    bool isCaisson = false;
    std::uint8_t annexRole[kCnTierCount] = {};
};

struct CnPlan {
    std::uint32_t salt = 0u;
    std::uint8_t towerRole[kLatticeDim][kLatticeDim][kCnTierCount] = {};
    CnBayPlan bays[kLatticeDim][kLatticeDim];
};

void cn_build_plan(CnPlan& p, std::uint32_t seed, int number) {
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0xC04D0171u);
    if (p.salt == 0u) p.salt = 0xC04D0171u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const bool lift = cn_is_lift_tower(nx, ny);
            for (int t = 0; t < kCnTierCount; ++t) {
                if (lift) {
                    p.towerRole[ny][nx][t] = kCnRoleCascadeAirlock;
                    continue;
                }
                const std::uint32_t h = hash_u32(
                    p.salt ^
                    static_cast<std::uint32_t>((ny * 23 + nx * 37 + t * 53) *
                                               2654435761u));
                const int slot = (nx + ny + static_cast<int>(h & 3u)) % 3;
                if (t == 0) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kCnRoleTransformerPost
                        : (slot == 1 ? kCnRoleValveWorkshop
                                     : kCnRoleDeconSanitary);
                } else {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kCnRoleDutyGuardPost
                        : (slot == 1 ? kCnRoleShelterCanteen
                                     : kCnRoleShiftBarracks);
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            CnBayPlan& bp = p.bays[by][bx];
            const std::uint32_t h = hash_u32(
                p.salt ^ 0x1A6B90E3u ^
                static_cast<std::uint32_t>((by * 29 + bx * 13) * 0x85EBCA6Bu));
            bp.isCaisson = ((bx + by) & 1) == 0;
            for (int t = 0; t < kCnTierCount; ++t) {
                const std::uint32_t rh =
                    hash_u32(h ^ (static_cast<std::uint32_t>(t) * 0x27220A95u));
                if (t == 0) {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kCnRoleTransformerPost
                                                      : kCnRoleValveWorkshop;
                } else {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kCnRoleDutyGuardPost
                                                      : kCnRoleShiftBarracks;
                }
            }
        }
    }
}

void cn_clear_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int wz = wrap_macro(z);
    g.clear_cell(wx, wy, wz);
    sm.drop_page(macro_index(wx, wy, wz));
}

void cn_fill_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                  CellType mat) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int wz = wrap_macro(z);
    sm.drop_page(macro_index(wx, wy, wz));
    g.fill_cell(wx, wy, wz, mat);
}

void cn_fill_medium_cell(World& world, int x, int y, int z, CellType mat) {
    if (!world.grid().mask(wrap_macro(x), wrap_macro(y), wrap_macro(z)).empty())
        return;
    for (int b = 0; b < kSubVoxels; ++b)
        put_atom(world, x, y, z, b & 7, (b >> 3) & 7, b >> 6, mat);
}

void cn_stamp_bunker_slit_wall(MacroGrid& g, SubField<CellType>& sm, int x,
                               int y, int z, int axis, int wz0, int d,
                               int inW) {
    const std::uint64_t pat = axis == 0 ? kCnWallX34 : kCnWallY34;
    if (d == -inW || d == inW) {
        if (z == wz0 + 1) {
            for (int wz = 0; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, pat,
                         (wz == 0 || wz == 7) ? cn_mats().door_hermetic
                                              : cn_mats().pipe_metal);
        } else {
            for (int wz = 0; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, pat,
                         (wz <= 1 || wz >= 6) ? cn_mats().painted_concrete
                                              : cn_mats().concrete);
        }
        return;
    }
    if (d == 0) {
        for (int wz = 0; wz <= 3; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, cn_mats().door_hermetic);
        for (int wz = 4; wz <= 5; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, cn_mats().pipe_metal);
        for (int wz = 6; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, cn_mats().concrete);
        return;
    }
    if (z == wz0) {
        for (int wz = 0; wz <= 4; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, cn_mats().door_hermetic);
        put_bits(g, sm, x, y, z, 5, pat, cn_mats().tread);
        for (int wz = 6; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, cn_mats().glass);
    } else if (z == wz0 + 1) {
        for (int wz = 0; wz <= 5; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, cn_mats().glass);
        for (int wz = 6; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, cn_mats().door_hermetic);
    } else {
        for (int wz = 0; wz <= 3; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, cn_mats().painted_concrete);
        for (int wz = 4; wz <= 5; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, cn_mats().pipe_metal);
        for (int wz = 6; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, cn_mats().concrete);
    }
}

void cn_stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                        int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kCnWallX34 : kCnWallY34;
    for (int wz = 0; wz < kSubDim; ++wz) put_bits(g, sm, x, y, z, wz, pat, mat);
}

void cn_stamp_viewport_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                            int z, int axis, CellType frameMat) {
    const std::uint64_t pat = axis == 0 ? kCnWallX34 : kCnWallY34;
    put_bits(g, sm, x, y, z, 0, pat, frameMat);
    for (int wz = 1; wz < 6; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, cn_mats().glass);
    for (int wz = 6; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, frameMat);
}

void cn_stamp_catwalk_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int walkZ, bool solidDeck) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidDeck ? kCnAllBits : kCnGrateBars;
    const std::uint64_t subBits = solidDeck
        ? kCnAllBits
        : (kCnGrateBars & (kCnEdgeY0 | kCnEdgeY7 | kCnMidY34));
    put_bits(g, sm, x, y, fz, 6, subBits, cn_mats().rust);
    put_bits(g, sm, x, y, fz, 7, topBits, cn_mats().tread);
}

void cn_stamp_bunker_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                          int walkZ, std::uint64_t edgeBits,
                          std::uint64_t postBits) {
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, cn_mats().rust);
    put_bits(g, sm, x, y, walkZ, 1, postBits, cn_mats().rust);
    put_bits(g, sm, x, y, walkZ, 2, postBits, cn_mats().rust);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, cn_mats().tin);
}

void cn_stamp_pendant_boom(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int lampBaseZ, int topAnchorZ) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampBaseZ, wz, kCnFixture4x4, cn_mats().tin);
    for (int z = lampBaseZ + 1; z < topAnchorZ; ++z) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kCnConduit2x2, cn_mats().pipe_metal);
    }
}

void cn_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm) {
    const CellType baseMat = cn_mats().concrete;
    for (int z = 0; z < kCnDim; ++z) {
        if (z <= 2 || z >= kCnVaultZ) {
            for (int y = 0; y < kCnDim; ++y)
                for (int x = 0; x < kCnDim; ++x) g.fill_cell(x, y, z, baseMat);
        } else {
            for (int y = 0; y < kCnDim; ++y)
                for (int x = 0; x < kCnDim; ++x) g.clear_cell(x, y, z);
        }
    }
    for (int y = 0; y < kCnDim; ++y) {
        for (int x = 0; x < kCnDim; ++x) {
            const bool seam = ((x & 7) == 0) || ((y & 7) == 0);
            put_bits(g, sm, x, y, 2, 7, kCnAllBits,
                     seam ? cn_mats().tread : cn_mats().dirty_concrete);
        }
    }
}

void cn_stamp_caisson_coffers(MacroGrid& g, SubField<CellType>& sm) {
    const CellType concMat = cn_mats().concrete;
    const CellType beamMat = cn_mats().painted_concrete;
    const CellType pipeMat = cn_mats().pipe_metal;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);

            for (int v = 5; v <= 27; ++v) {
                const bool beamV =
                    (v == 8 || v == 12 || v == 16 || v == 20 || v == 24);
                for (int u = 5; u <= 27; ++u) {
                    const bool beamU =
                        (u == 8 || u == 12 || u == 16 || u == 20 || u == 24);
                    const bool edge = (u <= 6 || u >= 26 || v <= 6 || v >= 26);
                    const int lowZ = edge ? 22 : ((beamU || beamV) ? 23 : 25);
                    for (int z = lowZ; z < kCnVaultZ; ++z) {
                        const CellType mat =
                            (z == lowZ && (beamU || beamV)) ? beamMat : concMat;
                        cn_fill_cell(g, sm, ox + u, oy + v, z, mat);
                    }
                }
            }

            for (int u : {7, 25}) {
                for (int v = 5; v <= 27; ++v) {
                    cn_fill_cell(g, sm, ox + u, oy + v, 21, pipeMat);
                }
            }
            for (int v : {7, 25}) {
                for (int u = 5; u <= 27; ++u) {
                    cn_fill_cell(g, sm, ox + u, oy + v, 21, pipeMat);
                }
            }
        }
    }

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);

            for (int u = 5; u <= 27; ++u) {
                const bool isRib =
                    (u == 8 || u == 12 || u == 16 || u == 20 || u == 24);
                for (int dy = -2; dy <= 2; ++dy) {
                    const int ady = dy < 0 ? -dy : dy;
                    const int botZ = ady == 2 ? 22 : (ady == 1 ? 24 : 25);
                    const int lowZ = isRib ? (botZ - 1) : botZ;
                    for (int z = lowZ; z < kCnVaultZ; ++z) {
                        cn_fill_cell(g, sm, cx + u, cy + dy, z,
                                     (isRib && z == lowZ) ? beamMat : concMat);
                    }
                }
            }

            for (int v = 5; v <= 27; ++v) {
                const bool isRib =
                    (v == 8 || v == 12 || v == 16 || v == 20 || v == 24);
                for (int dx = -2; dx <= 2; ++dx) {
                    const int adx = dx < 0 ? -dx : dx;
                    const int botZ = adx == 2 ? 22 : (adx == 1 ? 24 : 25);
                    const int lowZ = isRib ? (botZ - 1) : botZ;
                    for (int z = lowZ; z < kCnVaultZ; ++z) {
                        cn_fill_cell(g, sm, cx + dx, cy + v, z,
                                     (isRib && z == lowZ) ? beamMat : concMat);
                    }
                }
            }
        }
    }
}

void cn_stamp_tower(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                    int halfW, bool hasLiftCenter, bool eastDoor, bool westDoor,
                    bool northDoor, bool southDoor,
                    const std::uint8_t (&roles)[kCnTierCount]) {
    const int inW = halfW - 1;
    const CellType coreMat = cn_mats().concrete;
    const CellType ribMat = cn_mats().painted_concrete;
    const CellType hermMat = cn_mats().door_hermetic;

    for (int z = 2; z < kCnVaultZ; ++z) {
        int activeTier = -1;
        for (int t = 0; t < kCnTierCount; ++t) {
            if (z >= kCnTierWalkZ[t] && z < kCnTierWalkZ[t] + kCnRoomH) {
                activeTier = t;
                break;
            }
        }

        if (activeTier < 0) {
            for (int dy = -inW; dy <= inW; ++dy) {
                for (int dx = -inW; dx <= inW; ++dx) {
                    cn_fill_cell(g, sm, cx + dx, cy + dy, z,
                                 (z == 2 || z == 12) ? coreMat : ribMat);
                }
            }
        } else {
            const std::uint8_t role = roles[activeTier];
            const int wz0 = kCnTierWalkZ[activeTier];
            for (int dy = -inW; dy <= inW; ++dy) {
                for (int dx = -inW; dx <= inW; ++dx) {
                    if (hasLiftCenter && dx >= -kFastShaftR &&
                        dx <= kFastShaftR && dy >= -kFastShaftR &&
                        dy <= kFastShaftR) {
                        const bool outerShaft =
                            dx == -kFastShaftR || dx == kFastShaftR ||
                            dy == -kFastShaftR || dy == kFastShaftR;
                        cn_fill_cell(g, sm, cx + dx, cy + dy, z,
                                     (outerShaft && z == wz0 + 1) ? ribMat
                                                                  : coreMat);
                        if (outerShaft && z == wz0) {
                            for (int wz = 0; wz <= 2; ++wz)
                                put_bits(g, sm, cx + dx, cy + dy, z, wz,
                                         kCnAllBits, hermMat);
                        } else if (outerShaft && z == wz0 + 2) {
                            for (int wz = 5; wz < kSubDim; ++wz)
                                put_bits(g, sm, cx + dx, cy + dy, z, wz,
                                         kCnAllBits, hermMat);
                        }
                    } else {
                        cn_clear_cell(g, sm, cx + dx, cy + dy, z);
                    }
                }
            }
            if (hasLiftCenter) {
                for (int sy : {-inW, inW}) {
                    for (int sx : {-inW, inW}) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool clamp =
                                (z == wz0 && (wz == 0 || wz == 6)) ||
                                (z == wz0 + 2 && (wz == 1 || wz == 6));
                            put_bits(g, sm, cx + sx, cy + sy, z, wz,
                                     kCnFixture4x4,
                                     clamp ? hermMat : cn_mats().pipe_metal);
                        }
                    }
                }
                if (z == wz0 + 2) {
                    for (int d = -(inW - 1); d <= (inW - 1); ++d) {
                        for (int wz = 6; wz < kSubDim; ++wz) {
                            put_bits(g, sm, cx + inW, cy + d, z, wz,
                                     kCnWallX34, cn_mats().pipe_metal);
                            put_bits(g, sm, cx - inW, cy + d, z, wz,
                                     kCnWallX34, cn_mats().pipe_metal);
                            put_bits(g, sm, cx + d, cy + inW, z, wz,
                                     kCnWallY34, cn_mats().pipe_metal);
                            put_bits(g, sm, cx + d, cy - inW, z, wz,
                                     kCnWallY34, cn_mats().pipe_metal);
                        }
                    }
                }
            }
            if (z == wz0) {
                CellType flMat = cn_mats().dirty_concrete;
                if (role == kCnRoleCascadeAirlock ||
                    role == kCnRoleTransformerPost ||
                    role == kCnRoleDutyGuardPost)
                    flMat = cn_mats().rubber_floor;
                else if (role == kCnRoleDeconSanitary)
                    flMat = cn_mats().ceramic_tile;
                else if (role == kCnRoleShelterCanteen ||
                         role == kCnRoleShiftBarracks)
                    flMat = cn_mats().lino;
                for (int dy = -inW; dy <= inW; ++dy) {
                    for (int dx = -inW; dx <= inW; ++dx) {
                        if (hasLiftCenter && dx >= -kFastShaftR &&
                            dx <= kFastShaftR && dy >= -kFastShaftR &&
                            dy <= kFastShaftR)
                            continue;
                        CellType cellFl = flMat;
                        if (hasLiftCenter &&
                            (dx == 0 || dy == 0 || dx == -inW || dx == inW ||
                             dy == -inW || dy == inW))
                            cellFl = cn_mats().tread;
                        put_bits(g, sm, cx + dx, cy + dy, wz0 - 1, 7,
                                 kCnAllBits, cellFl);
                    }
                }
            }
        }

        for (int sy : {-halfW, halfW}) {
            for (int sx : {-halfW, halfW}) {
                cn_fill_cell(g, sm, cx + sx, cy + sy, z,
                             (z & 3) == 0 ? hermMat : coreMat);
            }
        }

        const bool isFloorSlabZ = (z == 2 || z == 12);
        if (isFloorSlabZ) {
            const CellType trimMat = (z == 2 && !hasLiftCenter)
                ? cn_mats().terrazzo
                : cn_mats().tread;
            for (int d = -inW; d <= inW; ++d) {
                cn_fill_cell(g, sm, cx + halfW, cy + d, z, coreMat);
                put_bits(g, sm, cx + halfW, cy + d, z, 7, kCnAllBits, trimMat);
                cn_fill_cell(g, sm, cx - halfW, cy + d, z, coreMat);
                put_bits(g, sm, cx - halfW, cy + d, z, 7, kCnAllBits, trimMat);
                cn_fill_cell(g, sm, cx + d, cy + halfW, z, coreMat);
                put_bits(g, sm, cx + d, cy + halfW, z, 7, kCnAllBits, trimMat);
                cn_fill_cell(g, sm, cx + d, cy - halfW, z, coreMat);
                put_bits(g, sm, cx + d, cy - halfW, z, 7, kCnAllBits, trimMat);
            }
            continue;
        }

        const bool inDoorZ = activeTier >= 0 &&
                             (z == kCnTierWalkZ[activeTier] ||
                              z == kCnTierWalkZ[activeTier] + 1);
        const bool inWinZ =
            activeTier >= 0 && (z == kCnTierWalkZ[activeTier] + 1);
        const bool inLintelZ =
            activeTier >= 0 && (z == kCnTierWalkZ[activeTier] + 2);
        const CellType skinMat = activeTier >= 0
            ? (roles[activeTier] == kCnRoleTransformerPost
                   ? cn_mats().factory_wall
                   : (roles[activeTier] == kCnRoleDeconSanitary
                          ? cn_mats().white_ceramic_tile
                          : (roles[activeTier] == kCnRoleCascadeAirlock ||
                                     roles[activeTier] == kCnRoleDutyGuardPost
                                 ? cn_mats().painted_concrete
                                 : cn_mats().dirty_concrete)))
            : ((z & 3) == 0 ? ribMat : coreMat);
        const bool isHermRole = activeTier >= 0 &&
                                (roles[activeTier] == kCnRoleCascadeAirlock ||
                                 roles[activeTier] == kCnRoleTransformerPost ||
                                 roles[activeTier] == kCnRoleDutyGuardPost ||
                                 roles[activeTier] == kCnRoleShelterCanteen);
        const bool liftBunker = hasLiftCenter && activeTier >= 0;

        for (int d = -inW; d <= inW; ++d) {
            const bool isEdgeRiser = (d == -inW || d == inW) &&
                                     activeTier < 0 && (z != 2 && z != 12);
            CellType wMat = isEdgeRiser ? cn_mats().pipe_metal : skinMat;
            if (inLintelZ && d == 0 && isHermRole) {
                wMat = hermMat;
            }
            const bool winSlot = inWinZ && (d == -2 || d == 2);

            if (eastDoor && d == 0 && inDoorZ) {
                cn_clear_cell(g, sm, cx + halfW, cy + d, z);
            } else if (liftBunker) {
                cn_clear_cell(g, sm, cx + halfW, cy + d, z);
                cn_stamp_bunker_slit_wall(g, sm, cx + halfW, cy + d, z, 0,
                                          kCnTierWalkZ[activeTier], d, inW);
            } else if (winSlot) {
                cn_clear_cell(g, sm, cx + halfW, cy + d, z);
                cn_stamp_viewport_wall(g, sm, cx + halfW, cy + d, z, 0,
                                       hermMat);
            } else {
                cn_clear_cell(g, sm, cx + halfW, cy + d, z);
                cn_stamp_thin_wall(g, sm, cx + halfW, cy + d, z, 0, wMat);
            }

            if (westDoor && d == 0 && inDoorZ) {
                cn_clear_cell(g, sm, cx - halfW, cy + d, z);
            } else if (liftBunker) {
                cn_clear_cell(g, sm, cx - halfW, cy + d, z);
                cn_stamp_bunker_slit_wall(g, sm, cx - halfW, cy + d, z, 0,
                                          kCnTierWalkZ[activeTier], d, inW);
            } else if (winSlot) {
                cn_clear_cell(g, sm, cx - halfW, cy + d, z);
                cn_stamp_viewport_wall(g, sm, cx - halfW, cy + d, z, 0,
                                       hermMat);
            } else {
                cn_clear_cell(g, sm, cx - halfW, cy + d, z);
                cn_stamp_thin_wall(g, sm, cx - halfW, cy + d, z, 0, wMat);
            }

            if (northDoor && d == 0 && inDoorZ) {
                cn_clear_cell(g, sm, cx + d, cy + halfW, z);
            } else if (liftBunker) {
                cn_clear_cell(g, sm, cx + d, cy + halfW, z);
                cn_stamp_bunker_slit_wall(g, sm, cx + d, cy + halfW, z, 1,
                                          kCnTierWalkZ[activeTier], d, inW);
            } else if (winSlot) {
                cn_clear_cell(g, sm, cx + d, cy + halfW, z);
                cn_stamp_viewport_wall(g, sm, cx + d, cy + halfW, z, 1,
                                       hermMat);
            } else {
                cn_clear_cell(g, sm, cx + d, cy + halfW, z);
                cn_stamp_thin_wall(g, sm, cx + d, cy + halfW, z, 1, wMat);
            }

            if (southDoor && d == 0 && inDoorZ) {
                cn_clear_cell(g, sm, cx + d, cy - halfW, z);
            } else if (liftBunker) {
                cn_clear_cell(g, sm, cx + d, cy - halfW, z);
                cn_stamp_bunker_slit_wall(g, sm, cx + d, cy - halfW, z, 1,
                                          kCnTierWalkZ[activeTier], d, inW);
            } else if (winSlot) {
                cn_clear_cell(g, sm, cx + d, cy - halfW, z);
                cn_stamp_viewport_wall(g, sm, cx + d, cy - halfW, z, 1,
                                       hermMat);
            } else {
                cn_clear_cell(g, sm, cx + d, cy - halfW, z);
                cn_stamp_thin_wall(g, sm, cx + d, cy - halfW, z, 1, wMat);
            }
        }
    }
}

void cn_stamp_armored_arteries(MacroGrid& g, SubField<CellType>& sm) {
    const int wz = kCnTierWalkZ[1];
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);

            for (int u = 5; u <= 27; ++u) {
                const int x = cx + u;
                put_bits(g, sm, x, cy - 1, 2, 7, kCnAllBits, cn_mats().tread);
                put_bits(g, sm, x, cy, 2, 7, kCnAllBits,
                         cn_mats().rubber_floor);
                put_bits(g, sm, x, cy + 1, 2, 7, kCnAllBits,
                         cn_mats().rubber_floor);
                put_bits(g, sm, x, cy + 2, 2, 7, kCnAllBits, cn_mats().tread);

                const bool branchOpen =
                    (u == 12 || u == 13 || u == 15 || u == 16);
                const bool beamSlot = (u == 10 || u == 16 || u == 22);
                const bool solidDeck = (u == 5 || u == 27 || beamSlot);
                cn_stamp_catwalk_cell(g, sm, x, cy, wz, solidDeck);
                cn_stamp_catwalk_cell(g, sm, x, cy + 1, wz, solidDeck);
                if (!branchOpen) {
                    cn_stamp_bunker_rail(g, sm, x, cy, wz, kCnEdgeY0,
                                         kCnPostsY0);
                    cn_stamp_bunker_rail(g, sm, x, cy + 1, wz, kCnEdgeY7,
                                         kCnPostsY7);
                }
                if (beamSlot) {
                    cn_stamp_pendant_boom(g, sm, x, cy, 7, 12);
                    cn_stamp_pendant_boom(g, sm, x, cy + 1, 18, 24);
                }
            }

            for (int v = 5; v <= 27; ++v) {
                const int y = cy + v;
                put_bits(g, sm, cx - 1, y, 2, 7, kCnAllBits, cn_mats().tread);
                put_bits(g, sm, cx, y, 2, 7, kCnAllBits,
                         cn_mats().rubber_floor);
                put_bits(g, sm, cx + 1, y, 2, 7, kCnAllBits,
                         cn_mats().rubber_floor);
                put_bits(g, sm, cx + 2, y, 2, 7, kCnAllBits, cn_mats().tread);

                const bool sideOpen =
                    (v == 15 || v == 16 || v == 19 || v == 20);
                const bool beamSlot = (v == 10 || v == 16 || v == 22);
                const bool solidDeck = (v == 5 || v == 27 || beamSlot);
                cn_stamp_catwalk_cell(g, sm, cx, y, wz, solidDeck);
                cn_stamp_catwalk_cell(g, sm, cx + 1, y, wz, solidDeck);
                if (!sideOpen) {
                    cn_stamp_bunker_rail(g, sm, cx, y, wz, kCnEdgeX0,
                                         kCnPostsX0);
                    cn_stamp_bunker_rail(g, sm, cx + 1, y, wz, kCnEdgeX7,
                                         kCnPostsX7);
                }
                if (beamSlot) {
                    cn_stamp_pendant_boom(g, sm, cx, y, 7, 12);
                    cn_stamp_pendant_boom(g, sm, cx + 1, y, 18, 24);
                }
            }
        }
    }
}

void cn_stamp_pipe_riser(MacroGrid& g, SubField<CellType>& sm, int ox, int oy,
                         int cu, int cv) {
    for (int z = 3; z <= 25; ++z) {
        const CellType m =
            (z & 3) == 0 ? cn_mats().door_hermetic : cn_mats().pipe_metal;
        cn_fill_cell(g, sm, ox + cu, oy + cv, z, m);
        if ((z & 3) == 0) {
            put_bits(g, sm, ox + cu + 1, oy + cv, z, 3, kCnEdgeX0,
                     cn_mats().rust);
            put_bits(g, sm, ox + cu - 1, oy + cv, z, 3, kCnEdgeX7,
                     cn_mats().rust);
        }
    }
}

void cn_stamp_caisson_shaft_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                                int oy) {
    for (int v = 5; v <= 27; ++v) {
        for (int u = 5; u <= 27; ++u) {
            const bool inObsRing =
                (u >= 10 && u <= 22 && v >= 10 && v <= 22);
            const bool onCross = (u >= 14 && u <= 18) || (v >= 14 && v <= 18);
            const CellType flMat = inObsRing
                ? cn_mats().tread
                : (onCross ? cn_mats().rubber_floor : cn_mats().dirty_concrete);
            put_bits(g, sm, ox + u, oy + v, 2, 7, kCnAllBits, flMat);
        }
    }

    for (int v = 13; v <= 19; ++v) {
        for (int u = 13; u <= 19; ++u) {
            const int x = ox + u;
            const int y = oy + v;
            const bool edgeU = (u == 13 || u == 19);
            const bool edgeV = (v == 13 || v == 19);
            const bool corner = edgeU && edgeV;
            const bool winU = edgeU && (v >= 15 && v <= 17);
            const bool winV = edgeV && (u >= 15 && u <= 17);

            for (int z = 3; z <= 26; ++z) {
                if (corner) {
                    cn_fill_cell(g, sm, x, y, z,
                                 (z & 3) == 0 ? cn_mats().door_hermetic
                                              : cn_mats().concrete);
                } else if (edgeU || edgeV) {
                    const bool inWinZ =
                        (z == 4 || z == 5 || z == 14 || z == 15);
                    if (inWinZ && (winU || winV)) {
                        cn_clear_cell(g, sm, x, y, z);
                        cn_stamp_thin_wall(g, sm, x, y, z, edgeU ? 0 : 1,
                                           cn_mats().glass);
                    } else if (z == 3 || z == 10 || z == 11 || z == 12 ||
                               z == 20) {
                        cn_fill_cell(g, sm, x, y, z, cn_mats().door_hermetic);
                    } else {
                        cn_fill_cell(g, sm, x, y, z,
                                     (z & 3) == 0 ? cn_mats().painted_concrete
                                                  : cn_mats().concrete);
                    }
                } else {
                    if (z == 3 || (z >= 10 && z <= 12) || z >= 20) {
                        cn_fill_cell(g, sm, x, y, z, cn_mats().concrete);
                    } else {
                        cn_clear_cell(g, sm, x, y, z);
                    }
                }
            }
        }
    }

    cn_stamp_pipe_riser(g, sm, ox, oy, 8, 8);
    cn_stamp_pipe_riser(g, sm, ox, oy, 24, 8);
    cn_stamp_pipe_riser(g, sm, ox, oy, 8, 24);
    cn_stamp_pipe_riser(g, sm, ox, oy, 24, 24);

    const int wz = kCnTierWalkZ[1];
    for (int v = 10; v <= 22; ++v) {
        for (int u = 10; u <= 22; ++u) {
            if (u >= 13 && u <= 19 && v >= 13 && v <= 19) continue;
            const bool outerEdge =
                (u == 10 || u == 22 || v == 10 || v == 22);
            cn_stamp_catwalk_cell(g, sm, ox + u, oy + v, wz, !outerEdge);
            if (u == 10 && v != 15 && v != 16)
                cn_stamp_bunker_rail(g, sm, ox + u, oy + v, wz, kCnEdgeX0,
                                     kCnPostsX0);
            if (u == 22 && v != 15 && v != 16)
                cn_stamp_bunker_rail(g, sm, ox + u, oy + v, wz, kCnEdgeX7,
                                     kCnPostsX7);
            if (v == 10 && u != 15 && u != 16)
                cn_stamp_bunker_rail(g, sm, ox + u, oy + v, wz, kCnEdgeY0,
                                     kCnPostsY0);
            if (v == 22 && u != 15 && u != 16)
                cn_stamp_bunker_rail(g, sm, ox + u, oy + v, wz, kCnEdgeY7,
                                     kCnPostsY7);
        }
    }

    for (int u = 2; u <= 9; ++u) {
        cn_stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz, u >= 8);
        cn_stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz, u >= 8);
        cn_stamp_bunker_rail(g, sm, ox + u, oy + 15, wz, kCnEdgeY0, kCnPostsY0);
        cn_stamp_bunker_rail(g, sm, ox + u, oy + 16, wz, kCnEdgeY7, kCnPostsY7);
    }
    for (int u = 23; u <= 31; ++u) {
        cn_stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz, u <= 24);
        cn_stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz, u <= 24);
        cn_stamp_bunker_rail(g, sm, ox + u, oy + 15, wz, kCnEdgeY0, kCnPostsY0);
        cn_stamp_bunker_rail(g, sm, ox + u, oy + 16, wz, kCnEdgeY7, kCnPostsY7);
    }
    for (int v = 2; v <= 9; ++v) {
        cn_stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz, v >= 8);
        cn_stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz, v >= 8);
        cn_stamp_bunker_rail(g, sm, ox + 15, oy + v, wz, kCnEdgeX0, kCnPostsX0);
        cn_stamp_bunker_rail(g, sm, ox + 16, oy + v, wz, kCnEdgeX7, kCnPostsX7);
    }
    for (int v = 23; v <= 31; ++v) {
        cn_stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz, v <= 24);
        cn_stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz, v <= 24);
        cn_stamp_bunker_rail(g, sm, ox + 15, oy + v, wz, kCnEdgeX0, kCnPostsX0);
        cn_stamp_bunker_rail(g, sm, ox + 16, oy + v, wz, kCnEdgeX7, kCnPostsX7);
    }

    for (int p : {11, 21}) {
        cn_stamp_pendant_boom(g, sm, ox + p, oy + 11, 7, 12);
        cn_stamp_pendant_boom(g, sm, ox + p, oy + 21, 7, 12);
        cn_stamp_pendant_boom(g, sm, ox + p, oy + 11, 18, 24);
        cn_stamp_pendant_boom(g, sm, ox + p, oy + 21, 18, 24);
    }
}

void cn_stamp_cascade_stair_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                                int oy) {
    for (int v = 5; v <= 27; ++v) {
        for (int u = 5; u <= 27; ++u) {
            const bool isDeck =
                (u >= 15 && u <= 24 && v >= 13 && v <= 18);
            const CellType flMat = isDeck
                ? cn_mats().rubber_floor
                : (((u + v) & 3) == 0 ? cn_mats().tread
                                      : cn_mats().dirty_concrete);
            put_bits(g, sm, ox + u, oy + v, 2, 7, kCnAllBits, flMat);
        }
    }

    for (int v = 6; v <= 11; ++v) {
        for (int u = 15; u <= 20; ++u) {
            const int x = ox + u;
            const int y = oy + v;
            const bool edgeU = (u == 15 || u == 20);
            const bool edgeV = (v == 6 || v == 11);
            const bool corner = edgeU && edgeV;
            const bool frontSlit = (v == 11 && (u == 17 || u == 18));

            for (int z = 3; z <= 16; ++z) {
                if (corner) {
                    cn_fill_cell(g, sm, x, y, z,
                                 (z & 3) == 0 ? cn_mats().door_hermetic
                                              : cn_mats().concrete);
                } else if (edgeU || edgeV) {
                    if (frontSlit && (z == 4 || z == 5 || z == 13 || z == 14)) {
                        cn_clear_cell(g, sm, x, y, z);
                        cn_stamp_thin_wall(g, sm, x, y, z, 1, cn_mats().glass);
                    } else if (z == 3 || z == 8 || z == 9 || z == 10 ||
                               z >= 15) {
                        cn_fill_cell(g, sm, x, y, z, cn_mats().door_hermetic);
                    } else {
                        cn_fill_cell(g, sm, x, y, z, cn_mats().concrete);
                    }
                } else {
                    if (z == 3 || (z >= 8 && z <= 10) || z >= 15) {
                        cn_fill_cell(g, sm, x, y, z, cn_mats().concrete);
                    } else {
                        cn_clear_cell(g, sm, x, y, z);
                    }
                }
            }
        }
    }

    const int x0 = ox + 6;
    const int y0 = oy + 14;
    for (int f = 0; f < 5; ++f) {
        const int wz = kCnTierWalkZ[0] + 2 * f;
        const bool goPosX = (f & 1) == 0;
        const int landX = goPosX ? x0 : (x0 + 6);

        for (int dy = 0; dy < 4; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6, kCnAllBits,
                         cn_mats().concrete);
                put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7, kCnAllBits,
                         cn_mats().tread);
            }
        }

        const int laneY = goPosX ? y0 : (y0 + 2);
        for (int t = 0; t < 32; ++t) {
            const int topH = wz * kSubDim + kCnStepH[t];
            const int cs = t >> 3;
            const int inC = t & 7;
            const int fx = goPosX ? (x0 + 2 + cs) : (x0 + 5 - cs);
            const int sx = goPosX ? inC : (7 - inC);
            std::uint64_t colMask = 0ull;
            for (int sy = 0; sy < kSubDim; ++sy)
                colMask |= std::uint64_t{1} << (sy * kSubDim + sx);

            for (int row = 0; row < 2; ++row) {
                for (int th = topH - 1; th <= topH; ++th) {
                    const CellType mat = th == topH ? cn_mats().tread
                                                    : cn_mats().dirty_concrete;
                    put_bits(g, sm, fx, laneY + row, wrap_macro(th >> 3),
                             th & 7, colMask, mat);
                }
            }
        }
    }

    const int topZ = kCnTierWalkZ[1];
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 6, kCnAllBits,
                     cn_mats().concrete);
            put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 7, kCnAllBits,
                     cn_mats().tread);
        }
    }

    for (int v = 2; v <= 13; ++v) {
        cn_stamp_catwalk_cell(g, sm, ox + 12, oy + v, topZ, v == 6 || v == 11);
        cn_stamp_catwalk_cell(g, sm, ox + 13, oy + v, topZ, v == 6 || v == 11);
        cn_stamp_bunker_rail(g, sm, ox + 12, oy + v, topZ, kCnEdgeX0,
                             kCnPostsX0);
        cn_stamp_bunker_rail(g, sm, ox + 13, oy + v, topZ, kCnEdgeX7,
                             kCnPostsX7);
    }
    for (int v = 18; v <= 31; ++v) {
        cn_stamp_catwalk_cell(g, sm, ox + 12, oy + v, topZ, v == 19 || v == 20);
        cn_stamp_catwalk_cell(g, sm, ox + 13, oy + v, topZ, v == 19 || v == 20);
        if (v != 19 && v != 20) {
            cn_stamp_bunker_rail(g, sm, ox + 12, oy + v, topZ, kCnEdgeX0,
                                 kCnPostsX0);
            cn_stamp_bunker_rail(g, sm, ox + 13, oy + v, topZ, kCnEdgeX7,
                                 kCnPostsX7);
        }
    }
    for (int u = 14; u <= 31; ++u) {
        cn_stamp_catwalk_cell(g, sm, ox + u, oy + 15, topZ, u == 17 || u == 24);
        cn_stamp_catwalk_cell(g, sm, ox + u, oy + 16, topZ, u == 17 || u == 24);
        cn_stamp_bunker_rail(g, sm, ox + u, oy + 15, topZ, kCnEdgeY0,
                             kCnPostsY0);
        cn_stamp_bunker_rail(g, sm, ox + u, oy + 16, topZ, kCnEdgeY7,
                             kCnPostsY7);
    }
    for (int u = 2; u <= 11; ++u) {
        cn_stamp_catwalk_cell(g, sm, ox + u, oy + 19, topZ, u == 6);
        cn_stamp_catwalk_cell(g, sm, ox + u, oy + 20, topZ, u == 6);
        cn_stamp_bunker_rail(g, sm, ox + u, oy + 19, topZ, kCnEdgeY0,
                             kCnPostsY0);
        cn_stamp_bunker_rail(g, sm, ox + u, oy + 20, topZ, kCnEdgeY7,
                             kCnPostsY7);
    }
    for (int u = 14; u <= 26; ++u) {
        cn_stamp_catwalk_cell(g, sm, ox + u, oy + 19, topZ, u >= 21);
        cn_stamp_catwalk_cell(g, sm, ox + u, oy + 20, topZ, u >= 21);
        if (u < 21) {
            cn_stamp_bunker_rail(g, sm, ox + u, oy + 19, topZ, kCnEdgeY0,
                                 kCnPostsY0);
            cn_stamp_bunker_rail(g, sm, ox + u, oy + 20, topZ, kCnEdgeY7,
                                 kCnPostsY7);
        }
    }

    for (int v : {10, 22}) {
        cn_stamp_pendant_boom(g, sm, ox + 12, oy + v, 18, 24);
    }
    cn_stamp_pendant_boom(g, sm, ox + 17, oy + 15, 7, 12);
    cn_stamp_pendant_boom(g, sm, ox + 17, oy + 20, 7, 12);
    cn_stamp_pendant_boom(g, sm, ox + 17, oy + 16, 18, 24);
}

void cn_fill_sealed_chambers(World& world, const CnPlan& plan) {
    const CellType cToxic = cn_mats().toxic_gas;
    const CellType cMethane = cn_mats().methane;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const CnBayPlan& bp = plan.bays[by][bx];
            if (bp.isCaisson) {
                for (int z = 4; z <= 8; ++z) {
                    for (int v = 14; v <= 18; ++v) {
                        for (int u = 14; u <= 18; ++u) {
                            cn_fill_medium_cell(world, ox + u, oy + v, z,
                                                cToxic);
                        }
                    }
                }
                for (int z = 14; z <= 19; ++z) {
                    for (int v = 14; v <= 18; ++v) {
                        for (int u = 14; u <= 18; ++u) {
                            cn_fill_medium_cell(world, ox + u, oy + v, z,
                                                cMethane);
                        }
                    }
                }
            } else {
                for (int z = 4; z <= 7; ++z) {
                    for (int v = 7; v <= 10; ++v) {
                        for (int u = 16; u <= 19; ++u) {
                            cn_fill_medium_cell(world, ox + u, oy + v, z,
                                                cToxic);
                        }
                    }
                }
                for (int z = 11; z <= 14; ++z) {
                    for (int v = 7; v <= 10; ++v) {
                        for (int u = 16; u <= 19; ++u) {
                            cn_fill_medium_cell(world, ox + u, oy + v, z,
                                                cMethane);
                        }
                    }
                }
            }
        }
    }
}

void cn_fill_declared(std::uint8_t role, std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0u; i < kVerbCount; ++i) decl[i] = 0;
    switch (role) {
        case kCnRoleCascadeAirlock:
            decl[kVerbShelter] = 22;
            decl[kVerbStore] = 10;
            break;
        case kCnRoleTransformerPost:
            decl[kVerbShelter] = 16;
            decl[kVerbStore] = 16;
            break;
        case kCnRoleValveWorkshop:
            decl[kVerbStore] = 20;
            decl[kVerbSocial] = 8;
            break;
        case kCnRoleDeconSanitary:
            decl[kVerbDrink] = 18;
            decl[kVerbToilet] = 20;
            break;
        case kCnRoleDutyGuardPost:
            decl[kVerbShelter] = 18;
            decl[kVerbSocial] = 14;
            decl[kVerbStore] = 12;
            break;
        case kCnRoleShelterCanteen:
            decl[kVerbShelter] = 14;
            decl[kVerbEat] = 18;
            decl[kVerbDrink] = 14;
            decl[kVerbSocial] = 10;
            break;
        case kCnRoleShiftBarracks:
            decl[kVerbSleep] = 22;
            decl[kVerbSocial] = 10;
            break;
        default:
            decl[kVerbStore] = 10;
            break;
    }
}

bool cn_role_hermetic(std::uint8_t role) {
    return role == kCnRoleCascadeAirlock || role == kCnRoleTransformerPost ||
           role == kCnRoleDutyGuardPost || role == kCnRoleShelterCanteen;
}

}

void conduit_declare_rules(World& world, int, const FloorSpec&, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kConduitGravity;
}

void conduit_apply_rules(World& world, int number, const FloorSpec&,
                         std::uint32_t seed) {
    CnPlan plan;
    cn_build_plan(plan, seed, number);
    cn_fill_sealed_chambers(world, plan);
}

void generate_conduit_floor(World& world, int number, const FloorSpec&,
                            std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();

    CnPlan plan;
    cn_build_plan(plan, seed, number);

    sm.reserve_pages(240000);
    cn_stamp_base_strata(g, sm);
    cn_stamp_caisson_coffers(g, sm);

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            cn_stamp_tower(g, sm, cx, cy, kCnTowerHalf,
                           cn_is_lift_tower(nx, ny), true, true, true, true,
                           plan.towerRole[ny][nx]);
        }
    }

    cn_stamp_armored_arteries(g, sm);

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const CnBayPlan& bp = plan.bays[by][bx];
            if (bp.isCaisson) {
                cn_stamp_caisson_shaft_bay(g, sm, ox, oy);
            } else {
                cn_stamp_cascade_stair_bay(g, sm, ox, oy);
                cn_stamp_tower(g, sm, ox + 23, oy + 24, 3, false, false, false,
                               false, true, bp.annexRole);
            }
        }
    }
}

std::uint32_t conduit_doorways(int number, std::uint32_t seed,
                               std::vector<Doorway>& out) {
    CnPlan plan;
    cn_build_plan(plan, seed, number);

    const SubMask leafX = cn_wall_section(0);
    const SubMask leafY = cn_wall_section(1);
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            for (int t = 0; t < kCnTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kCnTierWalkZ[t]);
                out.push_back(Doorway{cn_w8(cx + kCnTowerHalf), cn_w8(cy), cz,
                                      2u, 0u, leafX});
                out.push_back(Doorway{cn_w8(cx - kCnTowerHalf), cn_w8(cy), cz,
                                      2u, 0u, leafX});
                out.push_back(Doorway{cn_w8(cx), cn_w8(cy + kCnTowerHalf), cz,
                                      2u, 1u, leafY});
                out.push_back(Doorway{cn_w8(cx), cn_w8(cy - kCnTowerHalf), cz,
                                      2u, 1u, leafY});
                n += 4u;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (plan.bays[by][bx].isCaisson) continue;
            for (int t = 0; t < kCnTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kCnTierWalkZ[t]);
                out.push_back(Doorway{cn_w8(ox + 23), cn_w8(oy + 21), cz, 2u,
                                      1u, leafY});
                ++n;
            }
        }
    }
    return n;
}

std::uint32_t conduit_rooms(int number, std::uint32_t seed, FloorRooms& out,
                            const FloorSpec* spec) {
    CnPlan plan;
    cn_build_plan(plan, seed, number);

    std::int16_t decl[kVerbCount] = {};
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const bool lift = cn_is_lift_tower(nx, ny);
            for (int t = 0; t < kCnTierCount; ++t) {
                const std::uint8_t role = plan.towerRole[ny][nx][t];
                cn_fill_declared(role, decl);
                const std::uint16_t tag =
                    cn_role_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kCnTierWalkZ[t]);
                if (lift) {
                    const RoomBox ring[4] = {
                        RoomBox{cn_w8(cx - 3), cn_w8(cy - 3), z0, 7u, 2u,
                                kCnRoomH},
                        RoomBox{cn_w8(cx - 3), cn_w8(cy + 2), z0, 7u, 2u,
                                kCnRoomH},
                        RoomBox{cn_w8(cx - 3), cn_w8(cy - 1), z0, 2u, 3u,
                                kCnRoomH},
                        RoomBox{cn_w8(cx + 2), cn_w8(cy - 1), z0, 2u, 3u,
                                kCnRoomH},
                    };
                    if (room_declare(out, ring, 4, tag, owner, decl) != kNoRoom)
                        ++n;
                } else {
                    const RoomBox box{cn_w8(cx - kCnTowerIn),
                                      cn_w8(cy - kCnTowerIn), z0, 7u, 7u,
                                      kCnRoomH};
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
            const CnBayPlan& bp = plan.bays[by][bx];
            if (bp.isCaisson) continue;
            for (int t = 0; t < kCnTierCount; ++t) {
                const std::uint8_t role = bp.annexRole[t];
                cn_fill_declared(role, decl);
                const std::uint16_t tag =
                    cn_role_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kCnTierWalkZ[t]);
                const RoomBox box{cn_w8(ox + 21), cn_w8(oy + 22), z0, 5u, 5u,
                                  kCnRoomH};
                if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                    ++n;
            }
        }
    }
    return n;
}

}
