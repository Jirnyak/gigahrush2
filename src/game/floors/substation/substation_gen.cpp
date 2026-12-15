#include "game/floors/substation/substation.h"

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

struct SubMats {
    CellType asbestos_slate;
    CellType brick;
    CellType ceramic;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_steel;
    CellType factory_wall;
    CellType fuel;
    CellType glass;
    CellType neon_tube;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType plaster;
    CellType rubber;
    CellType rubber_floor;
    CellType rust;
    CellType tin;
    CellType tread;
};

const SubMats& sub_mats() {
    static const SubMats m{
        material_row("asbestos_slate"),
        material_row("brick"),
        material_row("ceramic"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_steel"),
        material_row("factory_wall"),
        material_row("fuel"),
        material_row("glass"),
        material_row("neon_tube"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("rubber"),
        material_row("rubber_floor"),
        material_row("rust"),
        material_row("tin"),
        material_row("tread")};
    return m;
}

inline constexpr int kSubDimG = kMacroDim;
inline constexpr int kSubTierCount = 2;
inline constexpr int kSubTierWalkZ[kSubTierCount] = {3, 13};
inline constexpr int kSubRoomH = 3;
inline constexpr int kSubVaultCeilZ = 26;
inline constexpr int kSubRoofTopZ = 29;
inline constexpr int kSubLiftHalf = 5;
inline constexpr int kSubTowerHalf = 4;

inline constexpr std::uint64_t kSubAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kSubGrateBars = 0x5555555555555555ull;
inline constexpr std::uint64_t kSubWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kSubWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kSubEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kSubEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kSubEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kSubEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kSubMidY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kSubFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kSubConduit2x2 = 0x0000001818000000ull;
inline constexpr std::uint64_t kSubRailPostsY0 = 0x0000000000000099ull;
inline constexpr std::uint64_t kSubRailPostsY7 = 0x9900000000000000ull;
inline constexpr std::uint64_t kSubRailPostsX0 = 0x0100000101000001ull;
inline constexpr std::uint64_t kSubRailPostsX7 = 0x8000008080000080ull;
inline constexpr std::uint64_t kSubBusX = 0x000000FF000000FFull;
inline constexpr std::uint64_t kSubBusY = 0x2424242424242424ull;

inline constexpr int kSubStepH[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    3, 3, 3, 3, 4, 5, 6, 7,
    8, 8, 9, 9, 10, 10, 11, 11,
    11, 11, 11, 11, 12, 13, 14, 15,
};

inline std::uint8_t sub_w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask sub_wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kSubWallX34 : kSubWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

inline bool sub_is_lift_tower(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

inline int sub_tower_half(int nx, int ny) {
    return sub_is_lift_tower(nx, ny) ? kSubLiftHalf : kSubTowerHalf;
}

enum : std::uint8_t {
    kSubRoleLiftDispatch = 0,
    kSubRoleRelayBunker = 1,
    kSubRoleMachineShop = 2,
    kSubRoleWashSanitary = 3,
    kSubRoleControlPost = 4,
    kSubRoleShiftCanteen = 5,
    kSubRoleDutyBarracks = 6,
};

struct SubBayPlan {
    bool isTransformerHall = false;
    std::uint8_t annexRole[kSubTierCount] = {};
};

struct SubPlan {
    std::uint32_t salt = 0;
    std::uint8_t towerRole[kLatticeDim][kLatticeDim][kSubTierCount] = {};
    SubBayPlan bays[kLatticeDim][kLatticeDim];
};

void sub_build_plan(SubPlan& p, std::uint32_t seed, int number) {
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0x50B57A11u);
    if (p.salt == 0u) p.salt = 0x50B57A11u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const bool lift = sub_is_lift_tower(nx, ny);
            for (int t = 0; t < kSubTierCount; ++t) {
                if (lift) {
                    p.towerRole[ny][nx][t] = kSubRoleLiftDispatch;
                    continue;
                }
                const std::uint32_t h = hash_u32(
                    p.salt ^
                    static_cast<std::uint32_t>((ny * 29 + nx * 17 + t * 47) *
                                               2654435761u));
                const int slot = (nx + ny + static_cast<int>(h & 3u)) % 3;
                if (t == 0) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kSubRoleRelayBunker
                        : (slot == 1 ? kSubRoleMachineShop
                                     : kSubRoleWashSanitary);
                } else {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kSubRoleControlPost
                        : (slot == 1 ? kSubRoleShiftCanteen
                                     : kSubRoleDutyBarracks);
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            SubBayPlan& bp = p.bays[by][bx];
            const std::uint32_t h = hash_u32(
                p.salt ^ 0x7E4C1B29u ^
                static_cast<std::uint32_t>((by * 19 + bx * 11) * 0x85EBCA6Bu));
            bp.isTransformerHall = ((bx + by) & 1) == 0;
            for (int t = 0; t < kSubTierCount; ++t) {
                const std::uint32_t rh =
                    hash_u32(h ^ (static_cast<std::uint32_t>(t) * 0x27220A95u));
                if (t == 0) {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kSubRoleRelayBunker
                                                      : kSubRoleMachineShop;
                } else {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kSubRoleControlPost
                                                      : kSubRoleDutyBarracks;
                }
            }
        }
    }
}

void sub_stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kSubWallX34 : kSubWallY34;
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, mat);
}

void sub_stamp_window_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int z, int axis, CellType frameMat) {
    const std::uint64_t pat = axis == 0 ? kSubWallX34 : kSubWallY34;
    for (int wz = 0; wz < 6; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, sub_mats().glass);
    for (int wz = 6; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, frameMat);
}

void sub_stamp_catwalk_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                            int walkZ, bool solidDeck) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidDeck ? kSubAllBits : kSubGrateBars;
    const std::uint64_t subBits = solidDeck
        ? kSubAllBits
        : (kSubGrateBars & (kSubEdgeY0 | kSubEdgeY7 | kSubMidY34));
    put_bits(g, sm, x, y, fz, 6, subBits, sub_mats().rust);
    put_bits(g, sm, x, y, fz, 7, topBits, sub_mats().tread);
}

void sub_stamp_industrial_rail(MacroGrid& g, SubField<CellType>& sm, int x,
                               int y, int walkZ, std::uint64_t edgeBits,
                               std::uint64_t postBits) {
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, sub_mats().rust);
    put_bits(g, sm, x, y, walkZ, 1, postBits, sub_mats().rust);
    put_bits(g, sm, x, y, walkZ, 2, postBits, sub_mats().rust);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, sub_mats().tin);
}

void sub_stamp_pendant_boom(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                            int lampBaseZ, int topAnchorZ) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampBaseZ, wz, kSubFixture4x4, sub_mats().tin);
    for (int z = lampBaseZ + 1; z < topAnchorZ; ++z) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kSubConduit2x2,
                     sub_mats().pipe_metal);
    }
}

void sub_stamp_busbar_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int z, int axis, bool insulator, bool neonAccent) {
    const std::uint64_t pat = axis == 0 ? kSubBusX : kSubBusY;
    const CellType mat = insulator ? sub_mats().ceramic : sub_mats().pipe_metal;
    put_bits(g, sm, x, y, z, 3, pat, mat);
    put_bits(g, sm, x, y, z, 4, pat, mat);
    if (neonAccent) {
        put_bits(g, sm, x, y, z, 5, kSubConduit2x2, sub_mats().neon_tube);
    }
}

void sub_pour_liquid_cell(World& world, int x, int y, int z, CellType mat) {
    if (!world.grid().mask(wrap_macro(x), wrap_macro(y), wrap_macro(z)).empty())
        return;
    for (int b = 0; b < kSubVoxels; ++b)
        put_atom(world, x, y, z, b & 7, (b >> 3) & 7, b >> 6, mat);
}

void sub_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm) {
    const CellType conc = sub_mats().concrete;
    const CellType dconc = sub_mats().dirty_concrete;
    const CellType rub = sub_mats().rubber_floor;

    for (int z = 0; z <= 1; ++z) {
        for (int y = 0; y < kSubDimG; ++y)
            for (int x = 0; x < kSubDimG; ++x) put_cell(g, sm, x, y, z, conc);
    }
    for (int y = 0; y < kSubDimG; ++y) {
        for (int x = 0; x < kSubDimG; ++x) {
            const bool seam = ((x & 7) == 0) || ((y & 7) == 0);
            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kSubAllBits, conc);
            put_bits(g, sm, x, y, 2, 7, kSubAllBits, seam ? dconc : rub);
        }
    }
    for (int z = kSubVaultCeilZ; z <= kSubRoofTopZ; ++z) {
        for (int y = 0; y < kSubDimG; ++y)
            for (int x = 0; x < kSubDimG; ++x) put_cell(g, sm, x, y, z, conc);
    }
}

void sub_stamp_industrial_vault(MacroGrid& g, SubField<CellType>& sm) {
    const CellType conc = sub_mats().concrete;
    const CellType dconc = sub_mats().dirty_concrete;
    const CellType rust = sub_mats().rust;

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
                    const int botZ = adu >= 9 ? 23 : (adu >= 6 ? 24 : 25);
                    const int lowZ = isTruss ? (botZ - 1) : botZ;
                    for (int z = lowZ; z < kSubVaultCeilZ; ++z) {
                        const CellType mat =
                            (isTruss && z == lowZ) ? rust : dconc;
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
            const int u0 = sub_tower_half(nx, ny) + 1;
            const int u1 = kLatticeSpacing -
                           sub_tower_half((nx + 1) & (kLatticeDim - 1), ny) - 1;
            for (int u = u0; u <= u1; ++u) {
                const bool isRib = (u == 10 || u == 16 || u == 22);
                for (int dy = -2; dy <= 2; ++dy) {
                    const int ady = dy < 0 ? -dy : dy;
                    const int lowZ = ady == 2 ? 23 : (isRib ? 24 : 25);
                    for (int z = lowZ; z < kSubVaultCeilZ; ++z) {
                        put_cell(g, sm, cx + u, cy + dy, z,
                                 (isRib && z == lowZ) ? rust : conc);
                    }
                }
            }
            const int v0 = sub_tower_half(nx, ny) + 1;
            const int v1 = kLatticeSpacing -
                           sub_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) - 1;
            for (int v = v0; v <= v1; ++v) {
                const bool isRib = (v == 10 || v == 16 || v == 22);
                for (int dx = -2; dx <= 2; ++dx) {
                    const int adx = dx < 0 ? -dx : dx;
                    const int lowZ = adx == 2 ? 23 : (isRib ? 24 : 25);
                    for (int z = lowZ; z < kSubVaultCeilZ; ++z) {
                        put_cell(g, sm, cx + dx, cy + v, z,
                                 (isRib && z == lowZ) ? rust : conc);
                    }
                }
            }
        }
    }
}

void sub_stamp_lift_dispatch_gallery(MacroGrid& g, SubField<CellType>& sm,
                                     int cx, int cy) {
    const int hw = kSubLiftHalf;
    const int inW = hw - 1;
    const CellType conc = sub_mats().concrete;
    const CellType dconc = sub_mats().dirty_concrete;
    const CellType rub = sub_mats().rubber_floor;
    const CellType tread = sub_mats().tread;
    const CellType rust = sub_mats().rust;
    const CellType tin = sub_mats().tin;
    const CellType pipe = sub_mats().pipe_metal;

    for (int z = 2; z < kSubVaultCeilZ; ++z) {
        for (int sy : {-hw, hw}) {
            for (int sx : {-hw, hw}) {
                put_cell(g, sm, cx + sx, cy + sy, z,
                         (z & 3) == 0 ? rust : conc);
            }
        }
    }

    for (int t = 0; t < kSubTierCount; ++t) {
        const int wz0 = kSubTierWalkZ[t];
        const int fz = wz0 - 1;

        for (int dy = -inW; dy <= inW; ++dy) {
            for (int dx = -inW; dx <= inW; ++dx) {
                if (dx >= -kFastShaftR && dx <= kFastShaftR &&
                    dy >= -kFastShaftR && dy <= kFastShaftR) {
                    continue;
                }
                const bool edgeTrim =
                    (dx == -inW || dx == inW || dy == -inW || dy == inW);
                if (t == 1) {
                    for (int wz = 0; wz < 6; ++wz)
                        put_bits(g, sm, cx + dx, cy + dy, fz, wz, kSubAllBits,
                                 conc);
                    put_bits(g, sm, cx + dx, cy + dy, fz, 6, kSubAllBits, rust);
                    put_bits(g, sm, cx + dx, cy + dy, fz, 7, kSubAllBits,
                             edgeTrim ? tread : rub);
                } else {
                    put_bits(g, sm, cx + dx, cy + dy, fz, 7, kSubAllBits,
                             edgeTrim ? tread : rub);
                }
            }
        }

        for (int d = -1; d <= 1; ++d) {
            if (t == 1) {
                sub_stamp_catwalk_cell(g, sm, cx + hw, cy + d, wz0, true);
                sub_stamp_catwalk_cell(g, sm, cx - hw, cy + d, wz0, true);
                sub_stamp_catwalk_cell(g, sm, cx + d, cy + hw, wz0, true);
                sub_stamp_catwalk_cell(g, sm, cx + d, cy - hw, wz0, true);
            } else {
                put_bits(g, sm, cx + hw, cy + d, fz, 7, kSubAllBits, tread);
                put_bits(g, sm, cx - hw, cy + d, fz, 7, kSubAllBits, tread);
                put_bits(g, sm, cx + d, cy + hw, fz, 7, kSubAllBits, tread);
                put_bits(g, sm, cx + d, cy - hw, fz, 7, kSubAllBits, tread);
            }
        }

        for (int d : {-4, -3, 3, 4}) {
            for (int z = wz0; z <= wz0 + 2; ++z) {
                const CellType mat = z == wz0 ? dconc : tin;
                put_cell(g, sm, cx + hw, cy + d, z, mat);
                put_cell(g, sm, cx - hw, cy + d, z, mat);
                put_cell(g, sm, cx + d, cy + hw, z, mat);
                put_cell(g, sm, cx + d, cy - hw, z, mat);
            }
            if (t == 1) {
                put_cell(g, sm, cx + hw, cy + d, fz, conc);
                put_cell(g, sm, cx - hw, cy + d, fz, conc);
                put_cell(g, sm, cx + d, cy + hw, fz, conc);
                put_cell(g, sm, cx + d, cy - hw, fz, conc);
            }
        }

        for (int d : {-2, 2}) {
            sub_stamp_industrial_rail(g, sm, cx + inW, cy + d, wz0, kSubEdgeX7,
                                      kSubRailPostsX7);
            sub_stamp_industrial_rail(g, sm, cx - inW, cy + d, wz0, kSubEdgeX0,
                                      kSubRailPostsX0);
            sub_stamp_industrial_rail(g, sm, cx + d, cy + inW, wz0, kSubEdgeY7,
                                      kSubRailPostsY7);
            sub_stamp_industrial_rail(g, sm, cx + d, cy - inW, wz0, kSubEdgeY0,
                                      kSubRailPostsY0);
            sub_stamp_thin_wall(g, sm, cx + hw, cy + d, wz0 + 2, 0,
                                sub_mats().glass);
            sub_stamp_thin_wall(g, sm, cx - hw, cy + d, wz0 + 2, 0,
                                sub_mats().glass);
            sub_stamp_thin_wall(g, sm, cx + d, cy + hw, wz0 + 2, 1,
                                sub_mats().glass);
            sub_stamp_thin_wall(g, sm, cx + d, cy - hw, wz0 + 2, 1,
                                sub_mats().glass);
        }

        const int beamZ = t == 0 ? 8 : 19;
        for (int d = -inW; d <= inW; ++d) {
            const CellType bMat = (d == 0) ? pipe : rust;
            put_cell(g, sm, cx + hw, cy + d, beamZ, bMat);
            put_cell(g, sm, cx - hw, cy + d, beamZ, bMat);
            put_cell(g, sm, cx + d, cy + hw, beamZ, bMat);
            put_cell(g, sm, cx + d, cy - hw, beamZ, bMat);
        }
        if (t == 1) {
            sub_stamp_pendant_boom(g, sm, cx + 3, cy + 3, 19, kSubVaultCeilZ);
            sub_stamp_pendant_boom(g, sm, cx - 3, cy - 3, 19, kSubVaultCeilZ);
            sub_stamp_pendant_boom(g, sm, cx + 3, cy - 3, 19, kSubVaultCeilZ);
            sub_stamp_pendant_boom(g, sm, cx - 3, cy + 3, 19, kSubVaultCeilZ);
        }
    }
}

void sub_stamp_control_tower(MacroGrid& g, SubField<CellType>& sm, int cx,
                             int cy, int halfW, bool eastDoor, bool westDoor,
                             bool northDoor, bool southDoor,
                             const std::uint8_t (&roles)[kSubTierCount]) {
    const int inW = halfW - 1;
    const CellType conc = sub_mats().concrete;
    const CellType dconc = sub_mats().dirty_concrete;
    const CellType pconc = sub_mats().painted_concrete;
    const CellType rust = sub_mats().rust;

    for (int t = 0; t < kSubTierCount; ++t) {
        const int wz0 = kSubTierWalkZ[t];
        const int fz = wz0 - 1;
        const int ceilZ = wz0 + kSubRoomH;
        const std::uint8_t role = roles[t];

        CellType flMat = conc;
        if (role == kSubRoleMachineShop)
            flMat = dconc;
        else if (role == kSubRoleWashSanitary)
            flMat = sub_mats().ceramic_tile;
        else if (role == kSubRoleLiftDispatch || role == kSubRoleControlPost)
            flMat = sub_mats().rubber_floor;

        CellType wallSkin = pconc;
        if (role == kSubRoleMachineShop)
            wallSkin = sub_mats().factory_wall;
        else if (role == kSubRoleWashSanitary)
            wallSkin = sub_mats().ceramic_tile;
        else if (role == kSubRoleShiftCanteen || role == kSubRoleDutyBarracks)
            wallSkin = sub_mats().plaster;
        else if (role == kSubRoleRelayBunker)
            wallSkin = sub_mats().brick;

        const bool dielectricApron =
            role == kSubRoleLiftDispatch || role == kSubRoleRelayBunker ||
            role == kSubRoleControlPost;
        for (int dy = -inW; dy <= inW; ++dy) {
            for (int dx = -inW; dx <= inW; ++dx) {
                if (t == 1) {
                    for (int wz = 0; wz < 7; ++wz)
                        put_bits(g, sm, cx + dx, cy + dy, fz, wz, kSubAllBits,
                                 conc);
                }
                const bool shieldMat = dielectricApron &&
                                       (dx == -inW || dx == inW) &&
                                       dy >= -2 && dy <= 2;
                put_bits(g, sm, cx + dx, cy + dy, fz, 7, kSubAllBits,
                         shieldMat ? sub_mats().rubber : flMat);
                put_cell(g, sm, cx + dx, cy + dy, ceilZ, conc);
            }
        }

        const CellType thrMat = t == 0 ? sub_mats().rubber_floor
                                       : sub_mats().tread;
        if (eastDoor) {
            put_bits(g, sm, cx + halfW, cy, fz, 6, kSubAllBits, conc);
            put_bits(g, sm, cx + halfW, cy, fz, 7, kSubAllBits, thrMat);
        }
        if (westDoor) {
            put_bits(g, sm, cx - halfW, cy, fz, 6, kSubAllBits, conc);
            put_bits(g, sm, cx - halfW, cy, fz, 7, kSubAllBits, thrMat);
        }
        if (northDoor) {
            put_bits(g, sm, cx, cy + halfW, fz, 6, kSubAllBits, conc);
            put_bits(g, sm, cx, cy + halfW, fz, 7, kSubAllBits, thrMat);
        }
        if (southDoor) {
            put_bits(g, sm, cx, cy - halfW, fz, 6, kSubAllBits, conc);
            put_bits(g, sm, cx, cy - halfW, fz, 7, kSubAllBits, thrMat);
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
                        sub_stamp_thin_wall(g, sm, wx, wy, z, axis, conc);
                    } else if (hasDoor && d == 0 && isDoorZ) {
                        return;
                    } else if (hasDoor && d == 0 && isLintelZ) {
                        sub_stamp_thin_wall(g, sm, wx, wy, z, axis,
                                            sub_mats().door_steel);
                    } else if (isRibbonWin) {
                        sub_stamp_window_wall(g, sm, wx, wy, z, axis, pconc);
                    } else {
                        sub_stamp_thin_wall(g, sm, wx, wy, z, axis, wallSkin);
                    }
                };
                stamp_side(cx + halfW, cy + d, 0, eastDoor);
                stamp_side(cx - halfW, cy + d, 0, westDoor);
                stamp_side(cx + d, cy + halfW, 1, northDoor);
                stamp_side(cx + d, cy - halfW, 1, southDoor);
            }
        }
    }

    for (int z = 2; z < kSubVaultCeilZ; ++z) {
        for (int sy : {-halfW, halfW}) {
            for (int sx : {-halfW, halfW}) {
                put_cell(g, sm, cx + sx, cy + sy, z,
                         (z & 3) == 0 ? rust : conc);
            }
        }
        if ((z >= 7 && z <= 11) || z >= 17) {
            const CellType band = (z & 3) == 0 ? rust : dconc;
            for (int d = -inW; d <= inW; ++d) {
                sub_stamp_thin_wall(g, sm, cx + halfW, cy + d, z, 0, band);
                sub_stamp_thin_wall(g, sm, cx - halfW, cy + d, z, 0, band);
                sub_stamp_thin_wall(g, sm, cx + d, cy + halfW, z, 1, band);
                sub_stamp_thin_wall(g, sm, cx + d, cy - halfW, z, 1, band);
            }
        }
    }
}

void sub_stamp_hv_arteries(MacroGrid& g, SubField<CellType>& sm) {
    const int wz1 = kSubTierWalkZ[1];
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int u0 = sub_tower_half(nx, ny) + 1;
            const int u1 = kLatticeSpacing -
                           sub_tower_half((nx + 1) & (kLatticeDim - 1), ny) - 1;
            for (int u = u0; u <= u1; ++u) {
                const int x = cx + u;
                put_bits(g, sm, x, cy - 1, 2, 7, kSubAllBits, sub_mats().tread);
                put_bits(g, sm, x, cy, 2, 7, kSubAllBits,
                         sub_mats().rubber_floor);
                put_bits(g, sm, x, cy + 1, 2, 7, kSubAllBits,
                         sub_mats().rubber_floor);
                put_bits(g, sm, x, cy + 2, 2, 7, kSubAllBits, sub_mats().tread);

                const bool branchOpen = (u == 15 || u == 16);
                const bool beamSlot = (u == 10 || u == 16 || u == 22);
                const bool solidDeck = (u == u0 || u == u1 || beamSlot);
                sub_stamp_catwalk_cell(g, sm, x, cy, wz1, solidDeck);
                sub_stamp_catwalk_cell(g, sm, x, cy + 1, wz1, solidDeck);
                if (!branchOpen) {
                    sub_stamp_industrial_rail(g, sm, x, cy, wz1, kSubEdgeY0,
                                              kSubRailPostsY0);
                    sub_stamp_industrial_rail(g, sm, x, cy + 1, wz1, kSubEdgeY7,
                                              kSubRailPostsY7);
                }
                sub_stamp_busbar_cell(g, sm, x, cy, 9, 0, beamSlot, u == 16);
                sub_stamp_busbar_cell(g, sm, x, cy + 1, 20, 0, beamSlot,
                                      u == 16);
                if (beamSlot) {
                    sub_stamp_pendant_boom(g, sm, x, cy, 7, 12);
                    sub_stamp_pendant_boom(g, sm, x, cy + 1, 18, 24);
                }
            }

            const int v0 = sub_tower_half(nx, ny) + 1;
            const int v1 = kLatticeSpacing -
                           sub_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) - 1;
            for (int v = v0; v <= v1; ++v) {
                const int y = cy + v;
                put_bits(g, sm, cx - 1, y, 2, 7, kSubAllBits, sub_mats().tread);
                put_bits(g, sm, cx, y, 2, 7, kSubAllBits,
                         sub_mats().rubber_floor);
                put_bits(g, sm, cx + 1, y, 2, 7, kSubAllBits,
                         sub_mats().rubber_floor);
                put_bits(g, sm, cx + 2, y, 2, 7, kSubAllBits, sub_mats().tread);

                const bool sideOpen = (v == 15 || v == 16);
                const bool beamSlot = (v == 10 || v == 16 || v == 22);
                const bool solidDeck = (v == v0 || v == v1 || beamSlot);
                sub_stamp_catwalk_cell(g, sm, cx, y, wz1, solidDeck);
                sub_stamp_catwalk_cell(g, sm, cx + 1, y, wz1, solidDeck);
                if (!sideOpen) {
                    sub_stamp_industrial_rail(g, sm, cx, y, wz1, kSubEdgeX0,
                                              kSubRailPostsX0);
                    sub_stamp_industrial_rail(g, sm, cx + 1, y, wz1, kSubEdgeX7,
                                              kSubRailPostsX7);
                }
                sub_stamp_busbar_cell(g, sm, cx, y, 9, 1, beamSlot, v == 16);
                sub_stamp_busbar_cell(g, sm, cx + 1, y, 20, 1, beamSlot,
                                      v == 16);
                if (beamSlot) {
                    sub_stamp_pendant_boom(g, sm, cx, y, 7, 12);
                    sub_stamp_pendant_boom(g, sm, cx + 1, y, 18, 24);
                }
            }
        }
    }
}

void sub_stamp_transformer_unit(MacroGrid& g, SubField<CellType>& sm, int ox,
                                int oy, int u0, int v0, bool hollowOilCore) {
    const CellType conc = sub_mats().concrete;
    const CellType dconc = sub_mats().dirty_concrete;
    const CellType tin = sub_mats().tin;
    const CellType fwall = sub_mats().factory_wall;
    const CellType rust = sub_mats().rust;
    const CellType pipe = sub_mats().pipe_metal;
    const CellType cer = sub_mats().ceramic;
    const CellType glass = sub_mats().glass;

    for (int dv = 0; dv < 4; ++dv) {
        for (int du = 0; du < 4; ++du) {
            const int x = ox + u0 + du;
            const int y = oy + v0 + dv;
            const bool inner = (du == 1 || du == 2) && (dv == 1 || dv == 2);
            const bool corner = (du == 0 || du == 3) && (dv == 0 || dv == 3);
            put_cell(g, sm, x, y, 3, inner ? conc : dconc);
            for (int z = 4; z <= 10; ++z) {
                if (hollowOilCore && inner && z >= 5 && z <= 8) {
                    continue;
                }
                if (hollowOilCore && du == 0 && dv == 1 && z >= 6 && z <= 7) {
                    sub_stamp_thin_wall(g, sm, x, y, z, 0, glass);
                } else if (corner) {
                    put_cell(g, sm, x, y, z, (z & 1) == 0 ? rust : pipe);
                } else {
                    put_cell(g, sm, x, y, z, (z & 1) == 0 ? tin : fwall);
                }
            }
            if (inner) {
                put_cell(g, sm, x, y, 11, tin);
                for (int z = 12; z <= 14; ++z) {
                    const CellType bMat = (z == 13) ? cer : pipe;
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kSubFixture4x4, bMat);
                }
                put_cell(g, sm, x, y, 15, pipe);
            }
        }
    }
}

void sub_stamp_transformer_hall_bay(MacroGrid& g, SubField<CellType>& sm,
                                    int ox, int oy) {
    for (int v = 6; v <= 26; ++v) {
        for (int u = 6; u <= 26; ++u) {
            const bool onCross = (u >= 14 && u <= 18) || (v >= 14 && v <= 18);
            const bool dielectricRim =
                (u == 14 || u == 18 || v == 14 || v == 18) && onCross;
            const bool trench =
                (u == 13 || u == 19) && (v >= 8 && v <= 24) &&
                !(v >= 14 && v <= 18);
            put_bits(g, sm, ox + u, oy + v, 2, 7, kSubAllBits,
                     trench ? sub_mats().tread
                            : (dielectricRim
                                   ? sub_mats().rubber
                                   : (onCross ? sub_mats().rubber_floor
                                              : sub_mats().dirty_concrete)));
        }
    }

    sub_stamp_transformer_unit(g, sm, ox, oy, 9, 9, true);
    sub_stamp_transformer_unit(g, sm, ox, oy, 20, 9, false);
    sub_stamp_transformer_unit(g, sm, ox, oy, 9, 20, false);
    sub_stamp_transformer_unit(g, sm, ox, oy, 20, 20, true);

    for (int u = 10; u <= 22; ++u) {
        sub_stamp_busbar_cell(g, sm, ox + u, oy + 11, 16, 0,
                              u == 13 || u == 16 || u == 19, u == 16);
        sub_stamp_busbar_cell(g, sm, ox + u, oy + 21, 16, 0,
                              u == 13 || u == 16 || u == 19, u == 16);
    }
    for (int v = 10; v <= 22; ++v) {
        sub_stamp_busbar_cell(g, sm, ox + 11, oy + v, 17, 1,
                              v == 13 || v == 16 || v == 19, v == 16);
        sub_stamp_busbar_cell(g, sm, ox + 21, oy + v, 17, 1,
                              v == 13 || v == 16 || v == 19, v == 16);
    }

    for (int v : {10, 11, 21, 22}) {
        for (int u : {13, 19}) {
            sub_stamp_thin_wall(g, sm, ox + u, oy + v, 3, 0,
                                sub_mats().dirty_concrete);
            sub_stamp_thin_wall(g, sm, ox + u, oy + v, 4, 0, sub_mats().glass);
            sub_stamp_thin_wall(g, sm, ox + u, oy + v, 5, 0, sub_mats().tin);
        }
    }

    const int wz1 = kSubTierWalkZ[1];
    for (int v = 15; v <= 16; ++v) {
        for (int u = 15; u <= 16; ++u)
            sub_stamp_catwalk_cell(g, sm, ox + u, oy + v, wz1, true);
    }
    for (int u = 2; u <= 14; ++u) {
        sub_stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz1, u >= 13);
        sub_stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz1, u >= 13);
        sub_stamp_industrial_rail(g, sm, ox + u, oy + 15, wz1, kSubEdgeY0,
                                  kSubRailPostsY0);
        sub_stamp_industrial_rail(g, sm, ox + u, oy + 16, wz1, kSubEdgeY7,
                                  kSubRailPostsY7);
    }
    for (int u = 17; u <= 31; ++u) {
        sub_stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz1, u <= 19);
        sub_stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz1, u <= 19);
        sub_stamp_industrial_rail(g, sm, ox + u, oy + 15, wz1, kSubEdgeY0,
                                  kSubRailPostsY0);
        sub_stamp_industrial_rail(g, sm, ox + u, oy + 16, wz1, kSubEdgeY7,
                                  kSubRailPostsY7);
    }
    for (int v = 2; v <= 14; ++v) {
        sub_stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz1, v >= 13);
        sub_stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz1, v >= 13);
        sub_stamp_industrial_rail(g, sm, ox + 15, oy + v, wz1, kSubEdgeX0,
                                  kSubRailPostsX0);
        sub_stamp_industrial_rail(g, sm, ox + 16, oy + v, wz1, kSubEdgeX7,
                                  kSubRailPostsX7);
    }
    for (int v = 17; v <= 31; ++v) {
        sub_stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz1, v <= 19);
        sub_stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz1, v <= 19);
        sub_stamp_industrial_rail(g, sm, ox + 15, oy + v, wz1, kSubEdgeX0,
                                  kSubRailPostsX0);
        sub_stamp_industrial_rail(g, sm, ox + 16, oy + v, wz1, kSubEdgeX7,
                                  kSubRailPostsX7);
    }

    for (int p : {10, 22}) {
        sub_stamp_pendant_boom(g, sm, ox + p, oy + 15, 7, 12);
        sub_stamp_pendant_boom(g, sm, ox + 15, oy + p, 7, 12);
        sub_stamp_pendant_boom(g, sm, ox + p, oy + 16, 19, 24);
        sub_stamp_pendant_boom(g, sm, ox + 16, oy + p, 19, 24);
    }
}

void sub_stamp_switchyard_stair_bay(MacroGrid& g, SubField<CellType>& sm,
                                    int ox, int oy) {
    const CellType conc = sub_mats().concrete;
    const CellType dconc = sub_mats().dirty_concrete;
    const CellType tread = sub_mats().tread;
    const CellType rub = sub_mats().rubber_floor;
    const CellType slate = sub_mats().asbestos_slate;
    const CellType tin = sub_mats().tin;
    const CellType rust = sub_mats().rust;

    for (int v = 6; v <= 26; ++v) {
        for (int u = 6; u <= 26; ++u) {
            const bool aisle = (u == 15 || u == 16 || v == 15 || v == 16);
            put_bits(g, sm, ox + u, oy + v, 2, 7, kSubAllBits,
                     aisle ? rub : dconc);
        }
    }

    for (int u = 18; u <= 22; ++u) {
        for (int v = 7; v <= 11; ++v) {
            const bool edge = (u == 18 || u == 22 || v == 7 || v == 11);
            if (!edge && (u == 20)) {
                for (int z = 3; z <= 8; ++z)
                    put_cell(g, sm, ox + u, oy + v, z, slate);
            } else if ((u == 19 || u == 21) && (v == 8 || v == 10)) {
                for (int z = 3; z <= 7; ++z)
                    put_cell(g, sm, ox + u, oy + v, z, z == 3 ? dconc : tin);
                for (int z = 8; z <= 14; ++z) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, ox + u, oy + v, z, wz, kSubFixture4x4,
                                 z == 11 ? sub_mats().ceramic
                                         : sub_mats().pipe_metal);
                }
            }
        }
    }
    for (int u = 18; u <= 22; ++u) {
        sub_stamp_busbar_cell(g, sm, ox + u, oy + 9, 15, 0, u == 20, u == 20);
    }

    const int x0 = ox + 6;
    const int y0 = oy + 14;
    for (int z = 3; z <= 12; ++z) {
        put_cell(g, sm, x0, y0 - 1, z, (z & 3) == 0 ? rust : conc);
        put_cell(g, sm, x0, y0 + 4, z, (z & 3) == 0 ? rust : conc);
        put_cell(g, sm, x0 + 7, y0 - 1, z, (z & 3) == 0 ? rust : conc);
        put_cell(g, sm, x0 + 7, y0 + 4, z, (z & 3) == 0 ? rust : conc);
    }

    for (int f = 0; f < 5; ++f) {
        const int wz = kSubTierWalkZ[0] + 2 * f;
        const bool goPosX = (f & 1) == 0;
        const int landX = goPosX ? x0 : (x0 + 6);

        if (f > 0) {
            for (int dy = 0; dy < 4; ++dy) {
                for (int dx = 0; dx < 2; ++dx) {
                    put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6, kSubAllBits,
                             dconc);
                    put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7, kSubAllBits,
                             tread);
                }
            }
        }

        const int laneY = goPosX ? y0 : (y0 + 2);
        for (int t = 0; t < 32; ++t) {
            const int topH = wz * kSubDim + kSubStepH[t];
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

    const int topZ = kSubTierWalkZ[1];
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 6, kSubAllBits,
                     dconc);
            put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 7, kSubAllBits,
                     tread);
        }
    }
    sub_stamp_catwalk_cell(g, sm, ox + 14, oy + 15, topZ, true);
    sub_stamp_catwalk_cell(g, sm, ox + 14, oy + 16, topZ, true);

    for (int v = 2; v <= 31; ++v) {
        sub_stamp_catwalk_cell(g, sm, ox + 15, oy + v, topZ,
                               v == 15 || v == 16 || v == 19 || v == 20);
        sub_stamp_catwalk_cell(g, sm, ox + 16, oy + v, topZ,
                               v == 15 || v == 16 || v == 19 || v == 20);
        const bool westOpen = (v == 15 || v == 16 || v == 19 || v == 20);
        const bool eastOpen = (v == 15 || v == 16 || v == 19);
        if (!westOpen)
            sub_stamp_industrial_rail(g, sm, ox + 15, oy + v, topZ, kSubEdgeX0,
                                      kSubRailPostsX0);
        if (!eastOpen)
            sub_stamp_industrial_rail(g, sm, ox + 16, oy + v, topZ, kSubEdgeX7,
                                      kSubRailPostsX7);
    }
    for (int u = 17; u <= 31; ++u) {
        sub_stamp_catwalk_cell(g, sm, ox + u, oy + 15, topZ, u == 23);
        sub_stamp_catwalk_cell(g, sm, ox + u, oy + 16, topZ, u == 23);
        sub_stamp_industrial_rail(g, sm, ox + u, oy + 15, topZ, kSubEdgeY0,
                                  kSubRailPostsY0);
        if (u < 22 || u > 24)
            sub_stamp_industrial_rail(g, sm, ox + u, oy + 16, topZ, kSubEdgeY7,
                                      kSubRailPostsY7);
    }
    for (int u = 2; u <= 14; ++u) {
        sub_stamp_catwalk_cell(g, sm, ox + u, oy + 19, topZ, u <= 5);
        sub_stamp_catwalk_cell(g, sm, ox + u, oy + 20, topZ, u <= 5);
        if (u > 5)
            sub_stamp_industrial_rail(g, sm, ox + u, oy + 19, topZ, kSubEdgeY0,
                                      kSubRailPostsY0);
        sub_stamp_industrial_rail(g, sm, ox + u, oy + 20, topZ, kSubEdgeY7,
                                  kSubRailPostsY7);
    }
    for (int v = 15; v <= 18; ++v) {
        sub_stamp_catwalk_cell(g, sm, ox + 2, oy + v, topZ, true);
        sub_stamp_catwalk_cell(g, sm, ox + 3, oy + v, topZ, true);
        sub_stamp_catwalk_cell(g, sm, ox + 4, oy + v, topZ, true);
        sub_stamp_catwalk_cell(g, sm, ox + 5, oy + v, topZ, true);
    }
    for (int u = 17; u <= 24; ++u) {
        sub_stamp_catwalk_cell(g, sm, ox + u, oy + 19, topZ, true);
    }
    for (int u = 22; u <= 24; ++u) {
        sub_stamp_catwalk_cell(g, sm, ox + u, oy + 17, topZ, true);
        sub_stamp_catwalk_cell(g, sm, ox + u, oy + 18, topZ, true);
    }

    sub_stamp_pendant_boom(g, sm, ox + 16, oy + 10, 18, 24);
    sub_stamp_pendant_boom(g, sm, ox + 16, oy + 22, 18, 24);
    sub_stamp_pendant_boom(g, sm, ox + 18, oy + 15, 7, 12);
}

void sub_pour_transformer_oil(World& world, const SubPlan& plan) {
    const CellType cFuel = sub_mats().fuel;
    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (!plan.bays[by][bx].isTransformerHall) continue;
            for (int z = 5; z <= 6; ++z) {
                sub_pour_liquid_cell(world, ox + 10, oy + 10, z, cFuel);
                sub_pour_liquid_cell(world, ox + 21, oy + 21, z, cFuel);
            }
        }
    }
}

void sub_fill_declared(std::uint8_t role, std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
    switch (role) {
        case kSubRoleLiftDispatch:
            decl[kVerbStore] = 16;
            decl[kVerbDrink] = 12;
            decl[kVerbSocial] = 10;
            break;
        case kSubRoleRelayBunker:
            decl[kVerbShelter] = 20;
            decl[kVerbStore] = 16;
            break;
        case kSubRoleMachineShop:
            decl[kVerbStore] = 20;
            decl[kVerbSocial] = 8;
            break;
        case kSubRoleWashSanitary:
            decl[kVerbDrink] = 18;
            decl[kVerbToilet] = 20;
            break;
        case kSubRoleControlPost:
            decl[kVerbShelter] = 18;
            decl[kVerbSocial] = 14;
            decl[kVerbStore] = 14;
            break;
        case kSubRoleShiftCanteen:
            decl[kVerbEat] = 18;
            decl[kVerbDrink] = 14;
            decl[kVerbSocial] = 12;
            break;
        case kSubRoleDutyBarracks:
            decl[kVerbSleep] = 22;
            decl[kVerbSocial] = 10;
            break;
        default:
            decl[kVerbStore] = 10;
            break;
    }
}

bool sub_role_hermetic(std::uint8_t role) {
    return role == kSubRoleRelayBunker || role == kSubRoleControlPost;
}

}

void substation_declare_rules(World& world, int, const FloorSpec&,
                              std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kSubstationGravity;
}

void substation_apply_rules(World& world, int number, const FloorSpec&,
                            std::uint32_t seed) {
    SubPlan plan;
    sub_build_plan(plan, seed, number);
    sub_pour_transformer_oil(world, plan);
}

void generate_substation_floor(World& world, int number, const FloorSpec&,
                               std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kSubDimG; ++z)
        for (int y = 0; y < kSubDimG; ++y)
            for (int x = 0; x < kSubDimG; ++x) g.clear_cell(x, y, z);

    SubPlan plan;
    sub_build_plan(plan, seed, number);

    sm.reserve_pages(240000);
    sub_stamp_base_strata(g, sm);
    sub_stamp_industrial_vault(g, sm);

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            if (sub_is_lift_tower(nx, ny)) {
                sub_stamp_lift_dispatch_gallery(g, sm, cx, cy);
            } else {
                sub_stamp_control_tower(g, sm, cx, cy, kSubTowerHalf, true,
                                        true, true, true,
                                        plan.towerRole[ny][nx]);
            }
        }
    }

    sub_stamp_hv_arteries(g, sm);

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const SubBayPlan& bp = plan.bays[by][bx];
            if (bp.isTransformerHall) {
                sub_stamp_transformer_hall_bay(g, sm, ox, oy);
            } else {
                sub_stamp_switchyard_stair_bay(g, sm, ox, oy);
                sub_stamp_control_tower(g, sm, ox + 23, oy + 23, 3, false,
                                        false, false, true, bp.annexRole);
            }
        }
    }
}

std::uint32_t substation_doorways(int number, std::uint32_t seed,
                                  std::vector<Doorway>& out) {
    SubPlan plan;
    sub_build_plan(plan, seed, number);

    const SubMask leafX = sub_wall_section(0);
    const SubMask leafY = sub_wall_section(1);
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            if (sub_is_lift_tower(nx, ny)) continue;
            const int cx = lattice_coord(nx);
            for (int t = 0; t < kSubTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kSubTierWalkZ[t]);
                out.push_back(Doorway{sub_w8(cx + kSubTowerHalf), sub_w8(cy),
                                      cz, 2u, 0u, leafX});
                out.push_back(Doorway{sub_w8(cx - kSubTowerHalf), sub_w8(cy),
                                      cz, 2u, 0u, leafX});
                out.push_back(Doorway{sub_w8(cx), sub_w8(cy + kSubTowerHalf),
                                      cz, 2u, 1u, leafY});
                out.push_back(Doorway{sub_w8(cx), sub_w8(cy - kSubTowerHalf),
                                      cz, 2u, 1u, leafY});
                n += 4u;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (plan.bays[by][bx].isTransformerHall) continue;
            for (int t = 0; t < kSubTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kSubTierWalkZ[t]);
                out.push_back(Doorway{sub_w8(ox + 23), sub_w8(oy + 20), cz, 2u,
                                      1u, leafY});
                ++n;
            }
        }
    }
    return n;
}

std::uint32_t substation_rooms(int number, std::uint32_t seed, FloorRooms& out,
                               const FloorSpec* spec) {
    SubPlan plan;
    sub_build_plan(plan, seed, number);

    std::int16_t decl[kVerbCount] = {};
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const bool lift = sub_is_lift_tower(nx, ny);
            for (int t = 0; t < kSubTierCount; ++t) {
                const std::uint8_t role = plan.towerRole[ny][nx][t];
                sub_fill_declared(role, decl);
                const std::uint16_t tag =
                    sub_role_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kSubTierWalkZ[t]);
                if (lift) {
                    const RoomBox ring[4] = {
                        RoomBox{sub_w8(cx - 4), sub_w8(cy - 4), z0, 9u, 3u,
                                kSubRoomH},
                        RoomBox{sub_w8(cx - 4), sub_w8(cy + 2), z0, 9u, 3u,
                                kSubRoomH},
                        RoomBox{sub_w8(cx - 4), sub_w8(cy - 1), z0, 3u, 3u,
                                kSubRoomH},
                        RoomBox{sub_w8(cx + 2), sub_w8(cy - 1), z0, 3u, 3u,
                                kSubRoomH},
                    };
                    if (room_declare(out, ring, 4, tag, owner, decl) != kNoRoom)
                        ++n;
                } else {
                    const RoomBox box{sub_w8(cx - 3), sub_w8(cy - 3), z0, 7u,
                                      7u, kSubRoomH};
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
            const SubBayPlan& bp = plan.bays[by][bx];
            if (bp.isTransformerHall) continue;
            for (int t = 0; t < kSubTierCount; ++t) {
                const std::uint8_t role = bp.annexRole[t];
                sub_fill_declared(role, decl);
                const std::uint16_t tag =
                    sub_role_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kSubTierWalkZ[t]);
                const RoomBox box{sub_w8(ox + 21), sub_w8(oy + 21), z0, 5u, 5u,
                                  kSubRoomH};
                if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                    ++n;
            }
        }
    }
    return n;
}

}
