#include "game/floors/archive/archive.h"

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

struct ArchiveMats {
    CellType acid;
    CellType asphalt;
    CellType ceramic_tile;
    CellType concrete;
    CellType door_hermetic;
    CellType glass;
    CellType neon_tube;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType plastic;
    CellType rubber;
    CellType rubber_floor;
    CellType slab_tan;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
    CellType white_ceramic_tile;
};

const ArchiveMats& mats() {
    static const ArchiveMats m{
        material_row("acid"),
        material_row("asphalt"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("door_hermetic"),
        material_row("glass"),
        material_row("neon_tube"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("plastic"),
        material_row("rubber"),
        material_row("rubber_floor"),
        material_row("slab_tan"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water"),
        material_row("white_ceramic_tile")};
    return m;
}

inline constexpr int kDim = kMacroDim;
inline constexpr int kTierCount = 2;
inline constexpr int kTierWalkZ[kTierCount] = {3, 13};
inline constexpr int kRoomH = 3;
inline constexpr int kVaultCeilZ = 28;
inline constexpr int kTowerHalf = 4;
inline constexpr int kTowerIn = 3;

inline constexpr std::uint64_t kAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kGrateBars = 0x5555555555555555ull;
inline constexpr std::uint64_t kWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kMidY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kConduit2x2 = 0x0000001818000000ull;
inline constexpr std::uint64_t kNeonStripX = 0x0000003C3C000000ull;
inline constexpr std::uint64_t kFlushWallXNeg = 0xC0C0C0C0C0C0C0C0ull;
inline constexpr std::uint64_t kFlushWallXPos = 0x0303030303030303ull;
inline constexpr std::uint64_t kFlushWallYNeg = 0xFFFF000000000000ull;
inline constexpr std::uint64_t kFlushWallYPos = 0x000000000000FFFFull;

inline constexpr int kStepH[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    3, 3, 3, 3, 4, 5, 6, 7,
    8, 8, 9, 9, 10, 10, 11, 11,
    11, 11, 11, 11, 12, 13, 14, 15,
};

inline std::uint8_t w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

inline bool is_lift_tower(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

enum : std::uint8_t {
    kRoleLiftVault = 0,
    kRoleTapeVault = 1,
    kRoleComputeDispatch = 2,
    kRoleCryoLab = 3,
    kRoleCleanSanitary = 4,
    kRoleOperatorCanteen = 5,
    kRoleShiftQuarters = 6,
};

struct ArchiveBayPlan {
    bool isMainframeHall = false;
    std::uint8_t tankFluid = 0;
    std::uint8_t trenchStyle = 0;
    std::uint8_t annexRole[kTierCount] = {};
};

struct ArchivePlan {
    std::uint32_t salt = 0;
    std::uint8_t towerRole[kLatticeDim][kLatticeDim][kTierCount] = {};
    ArchiveBayPlan bays[kLatticeDim][kLatticeDim];
};

void build_archive_plan(ArchivePlan& p, std::uint32_t seed, int number) {
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0xA4C417Eu);
    if (p.salt == 0u) p.salt = 0xA4C417Eu;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const bool lift = is_lift_tower(nx, ny);
            for (int t = 0; t < kTierCount; ++t) {
                if (lift) {
                    p.towerRole[ny][nx][t] = kRoleLiftVault;
                    continue;
                }
                const std::uint32_t h = hash_u32(
                    p.salt ^
                    static_cast<std::uint32_t>((ny * 23 + nx * 11 + t * 37) *
                                               2654435761u));
                const int slot = (nx + ny + static_cast<int>(h & 3u)) % 3;
                if (t == 0) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kRoleTapeVault
                        : (slot == 1 ? kRoleCryoLab : kRoleCleanSanitary);
                } else {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kRoleComputeDispatch
                        : (slot == 1 ? kRoleOperatorCanteen : kRoleShiftQuarters);
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            ArchiveBayPlan& bp = p.bays[by][bx];
            const std::uint32_t h = hash_u32(
                p.salt ^ 0xE5E8408u ^
                static_cast<std::uint32_t>((by * 19 + bx * 13) * 0x85EBCA6Bu));
            bp.isMainframeHall = ((bx + by) & 1) == 0;
            bp.tankFluid = static_cast<std::uint8_t>((bx + by + static_cast<int>(h & 1u)) & 1);
            bp.trenchStyle = static_cast<std::uint8_t>((h >> 2) & 1u);
            for (int t = 0; t < kTierCount; ++t) {
                const std::uint32_t rh =
                    hash_u32(h ^ (static_cast<std::uint32_t>(t) * 0x27220A95u));
                if (t == 0) {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kRoleTapeVault
                                                      : kRoleCryoLab;
                } else {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kRoleComputeDispatch
                                                      : kRoleShiftQuarters;
                }
            }
        }
    }
}

void clear_cell_and_page(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int wz = wrap_macro(z);
    g.clear_cell(wx, wy, wz);
    sm.drop_page(macro_index(wx, wy, wz));
}

void fill_cell_clean(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                     CellType mat) {
    put_cell(g, sm, x, y, z, mat);
}

void fill_liquid_cell(World& world, int x, int y, int z, CellType mat) {
    if (!world.grid().mask(wrap_macro(x), wrap_macro(y), wrap_macro(z)).empty())
        return;
    for (int b = 0; b < kSubVoxels; ++b)
        put_atom(world, x, y, z, b & 7, (b >> 3) & 7, b >> 6, mat);
}

void fill_liquid_layers(World& world, int x, int y, int z, int szLo,
                        int szHi, CellType mat) {
    const SubMask& m =
        world.grid().mask(wrap_macro(x), wrap_macro(y), wrap_macro(z));
    for (int sz = szLo; sz <= szHi; ++sz)
        for (int i = 0; i < 64; ++i)
            if (((m.words[sz] >> i) & 1ull) == 0ull)
                put_atom(world, x, y, z, i & 7, i >> 3, sz, mat);
}

void stamp_thin_wall_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                          int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    for (int wz = 0; wz < kSubDim; ++wz) put_bits(g, sm, x, y, z, wz, pat, mat);
}

void stamp_flush_wall_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int z, std::uint64_t pat, CellType mat) {
    for (int wz = 0; wz < kSubDim; ++wz) put_bits(g, sm, x, y, z, wz, pat, mat);
}

void stamp_archive_portal_wall(MacroGrid& g, SubField<CellType>& sm, int x,
                               int y, int z, int axis, int wz0, int d,
                               int inW) {
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    const int ad = d < 0 ? -d : d;
    if (z == wz0) {
        const int curbTop = ad == inW ? 2 : 1;
        for (int wz = 0; wz < curbTop; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().ceramic_tile);
        put_bits(g, sm, x, y, z, curbTop, pat, mats().terrazzo);
        for (int wz = curbTop + 1; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
    } else if (z == wz0 + 1) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
    } else if (d == 0) {
        for (int wz = 0; wz <= 4; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
        put_bits(g, sm, x, y, z, 5, pat, mats().door_hermetic);
        for (int wz = 6; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().painted_concrete);
    } else {
        const int glassTop = ad == 1 ? 4 : (ad == 2 ? 3 : 1);
        for (int wz = 0; wz <= glassTop; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
        put_bits(g, sm, x, y, z, glassTop + 1, pat, mats().ceramic_tile);
        for (int wz = glassTop + 2; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().painted_concrete);
    }
}

void stamp_archive_open_portal(MacroGrid& g, SubField<CellType>& sm, int x,
                               int y, int z, int axis, int wz0, int d, int inW,
                               bool hasDoor) {
    const int ad = d < 0 ? -d : d;
    if (ad == inW) {
        stamp_archive_portal_wall(g, sm, x, y, z, axis, wz0, d, inW);
        return;
    }
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    if (d == 0 && hasDoor) {
        if (z == wz0 + 2) {
            put_bits(g, sm, x, y, z, 5, pat, mats().tin);
            for (int wz = 6; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, pat, mats().painted_concrete);
        }
        return;
    }
    if (z == wz0) {
        put_bits(g, sm, x, y, z, 0, pat, mats().ceramic_tile);
        put_bits(g, sm, x, y, z, 1, pat, mats().terrazzo);
    } else if (z == wz0 + 2) {
        const int beamBot = ad <= 1 ? 5 : 4;
        put_bits(g, sm, x, y, z, beamBot, pat, mats().tin);
        for (int wz = beamBot + 1; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().painted_concrete);
    }
}

void stamp_mezzanine_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                          int walkZ, bool solidTerrazzo) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidTerrazzo ? kAllBits : kGrateBars;
    const std::uint64_t subBits = solidTerrazzo
        ? kAllBits
        : (kGrateBars & (kEdgeY0 | kEdgeY7 | kMidY34));
    put_bits(g, sm, x, y, fz, 6, subBits, mats().painted_concrete);
    put_bits(g, sm, x, y, fz, 7, topBits,
             solidTerrazzo ? mats().terrazzo : mats().tread);
}

void stamp_glass_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                      int walkZ, std::uint64_t edgeBits) {
    for (int sz = 0; sz < 3; ++sz)
        put_bits(g, sm, x, y, walkZ, sz, edgeBits, mats().glass);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, mats().tin);
}

void stamp_pendant_boom(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                        int lampBaseZ, int topAnchorZ, bool withNeon) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampBaseZ, wz, kFixture4x4, mats().tin);
    if (withNeon) {
        put_bits(g, sm, x, y, lampBaseZ, 0, kNeonStripX, mats().neon_tube);
    }
    for (int z = lampBaseZ + 1; z < topAnchorZ; ++z) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kConduit2x2, mats().pipe_metal);
    }
}

void stamp_sealed_trench_cell(MacroGrid& g, SubField<CellType>& sm, int x,
                              int y, bool rib) {
    constexpr std::uint64_t kRim = kEdgeX0 | kEdgeX7 | kEdgeY0 | kEdgeY7;
    constexpr std::uint64_t kInner = kAllBits & ~kRim;
    clear_cell_and_page(g, sm, x, y, 2);
    put_bits(g, sm, x, y, 1, 7, kAllBits, mats().white_ceramic_tile);
    for (int sz = 0; sz < 6; ++sz)
        put_bits(g, sm, x, y, 2, sz, kRim, mats().concrete);
    put_bits(g, sm, x, y, 2, 0, kNeonStripX & kInner, mats().neon_tube);
    put_bits(g, sm, x, y, 2, 6, kRim, mats().terrazzo);
    put_bits(g, sm, x, y, 2, 6, kInner, mats().glass);
    put_bits(g, sm, x, y, 2, 7, kRim, mats().terrazzo);
    put_bits(g, sm, x, y, 2, 7, kInner, rib ? mats().tread : mats().glass);
}

void stamp_base_strata(MacroGrid& g, SubField<CellType>& sm) {
    const CellType baseMat = mats().concrete;
    const CellType ceilMat = mats().painted_concrete;
    for (int z = 0; z < kDim; ++z) {
        if (z <= 2) {
            for (int y = 0; y < kDim; ++y)
                for (int x = 0; x < kDim; ++x) g.fill_cell(x, y, z, baseMat);
        } else if (z >= kVaultCeilZ) {
            for (int y = 0; y < kDim; ++y)
                for (int x = 0; x < kDim; ++x) g.fill_cell(x, y, z, ceilMat);
        } else {
            for (int y = 0; y < kDim; ++y)
                for (int x = 0; x < kDim; ++x) g.clear_cell(x, y, z);
        }
    }
    for (int y = 0; y < kDim; ++y) {
        for (int x = 0; x < kDim; ++x) {
            const bool gridLine = ((x & 7) == 0) || ((y & 7) == 0);
            put_bits(g, sm, x, y, 2, 7, kAllBits,
                     gridLine ? mats().terrazzo : mats().rubber_floor);
        }
    }
}

void stamp_coffered_vault(MacroGrid& g, SubField<CellType>& sm) {
    const CellType ribMat = mats().painted_concrete;
    const CellType panelMat = mats().white_ceramic_tile;
    const CellType trimMat = mats().ceramic_tile;
    const CellType ductMat = mats().tin;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);

            for (int u = 5; u <= 27; ++u) {
                const int du = u - 16;
                const int adu = du < 0 ? -du : du;
                const int ribBot = adu >= 9 ? 24 : (adu >= 5 ? 25 : 26);
                for (int rv : {8, 16, 24}) {
                    for (int z = ribBot; z < kVaultCeilZ; ++z) {
                        fill_cell_clean(g, sm, ox + u, oy + rv, z,
                                        z == ribBot ? trimMat : ribMat);
                    }
                    if (rv == 16 && (u == 10 || u == 14 || u == 18 || u == 22)) {
                        put_bits(g, sm, ox + u, oy + rv, ribBot, 0,
                                 kNeonStripX, mats().neon_tube);
                    }
                }
                for (int dv : {12, 20}) {
                    fill_cell_clean(g, sm, ox + u, oy + dv, kVaultCeilZ - 1,
                                    ductMat);
                }
            }

            for (int v = 5; v <= 27; ++v) {
                const int dv = v - 16;
                const int adv = dv < 0 ? -dv : dv;
                const int ribBot = adv >= 9 ? 24 : (adv >= 5 ? 25 : 26);
                for (int ru : {8, 16, 24}) {
                    for (int z = ribBot; z < kVaultCeilZ; ++z) {
                        fill_cell_clean(g, sm, ox + ru, oy + v, z,
                                        z == ribBot ? trimMat : ribMat);
                    }
                    if (ru == 16 && (v == 10 || v == 14 || v == 18 || v == 22)) {
                        put_bits(g, sm, ox + ru, oy + v, ribBot, 0,
                                 kNeonStripX, mats().neon_tube);
                    }
                }
                for (int du : {12, 20}) {
                    fill_cell_clean(g, sm, ox + du, oy + v, kVaultCeilZ - 1,
                                    ductMat);
                }
            }

            for (int v = 5; v <= 27; ++v) {
                for (int u = 5; u <= 27; ++u) {
                    if (u == 5 || u == 27 || v == 5 || v == 27) {
                        fill_cell_clean(g, sm, ox + u, oy + v, kVaultCeilZ - 1,
                                        panelMat);
                    }
                }
            }
        }
    }
}

void stamp_room_shell_tower(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                            int halfW, bool hasLiftCenter, bool eastDoor,
                            bool westDoor, bool northDoor, bool southDoor,
                            bool glassWin,
                            const std::uint8_t (&roles)[kTierCount]) {
    const int inW = halfW - 1;
    const CellType wallMat = mats().painted_concrete;
    const CellType coreMat = mats().concrete;
    const CellType ductMat = mats().tin;

    for (int z = 2; z < kVaultCeilZ; ++z) {
        int activeTier = -1;
        for (int t = 0; t < kTierCount; ++t) {
            if (z >= kTierWalkZ[t] && z < kTierWalkZ[t] + kRoomH) {
                activeTier = t;
                break;
            }
        }

        if (activeTier < 0) {
            const bool isTierCeil = (z == 6 || z == 16);
            const bool isSubFloor = (z == 2 || z == 12);
            for (int dy = -inW; dy <= inW; ++dy) {
                for (int dx = -inW; dx <= inW; ++dx) {
                    if (hasLiftCenter && dx >= -kFastShaftR &&
                        dx <= kFastShaftR && dy >= -kFastShaftR &&
                        dy <= kFastShaftR) {
                        fill_cell_clean(g, sm, cx + dx, cy + dy, z, coreMat);
                        continue;
                    }
                    if (isSubFloor) {
                        fill_cell_clean(g, sm, cx + dx, cy + dy, z, coreMat);
                    } else if (isTierCeil) {
                        const int adx = dx < 0 ? -dx : dx;
                        const int ady = dy < 0 ? -dy : dy;
                        const bool beam = (dx == 0 || dy == 0 || adx == inW ||
                                           ady == inW);
                        fill_cell_clean(g, sm, cx + dx, cy + dy, z,
                                        beam ? wallMat : mats().glass);
                    } else {
                        clear_cell_and_page(g, sm, cx + dx, cy + dy, z);
                    }
                }
            }
        } else {
            const std::uint8_t role = roles[activeTier];
            const int wz0 = kTierWalkZ[activeTier];
            for (int dy = -inW; dy <= inW; ++dy) {
                for (int dx = -inW; dx <= inW; ++dx) {
                    if (hasLiftCenter && dx >= -kFastShaftR && dx <= kFastShaftR &&
                        dy >= -kFastShaftR && dy <= kFastShaftR) {
                        fill_cell_clean(g, sm, cx + dx, cy + dy, z, coreMat);
                    } else {
                        clear_cell_and_page(g, sm, cx + dx, cy + dy, z);
                    }
                }
            }
            if (z == wz0) {
                CellType flMat = mats().rubber_floor;
                if (role == kRoleLiftVault || role == kRoleComputeDispatch)
                    flMat = mats().terrazzo;
                else if (role == kRoleCryoLab || role == kRoleCleanSanitary)
                    flMat = mats().ceramic_tile;
                else if (role == kRoleOperatorCanteen)
                    flMat = mats().slab_tan;
                for (int dy = -inW; dy <= inW; ++dy) {
                    for (int dx = -inW; dx <= inW; ++dx) {
                        if (hasLiftCenter && dx >= -kFastShaftR &&
                            dx <= kFastShaftR && dy >= -kFastShaftR &&
                            dy <= kFastShaftR)
                            continue;
                        put_bits(g, sm, cx + dx, cy + dy, wz0 - 1, 7, kAllBits,
                                 flMat);
                    }
                }
            }
        }

        for (int sy : {-halfW, halfW}) {
            for (int sx : {-halfW, halfW}) {
                fill_cell_clean(g, sm, cx + sx, cy + sy, z, coreMat);
                if (z == 2 || z == 12) {
                    put_bits(g, sm, cx + sx, cy + sy, z, 7, kAllBits,
                             mats().terrazzo);
                }
            }
        }

        const bool inDoorZ = activeTier >= 0 &&
                             (z == kTierWalkZ[activeTier] ||
                              z == kTierWalkZ[activeTier] + 1);
        const bool isHermRole = activeTier >= 0 &&
                                (roles[activeTier] == kRoleLiftVault ||
                                 roles[activeTier] == kRoleComputeDispatch);
        (void)glassWin;

        const bool isFloorSlabZ = (z == 2 || z == 12);
        if (isFloorSlabZ) {
            for (int d = -inW; d <= inW; ++d) {
                fill_cell_clean(g, sm, cx + halfW, cy + d, z, coreMat);
                put_bits(g, sm, cx + halfW, cy + d, z, 7, kAllBits, mats().terrazzo);
                fill_cell_clean(g, sm, cx - halfW, cy + d, z, coreMat);
                put_bits(g, sm, cx - halfW, cy + d, z, 7, kAllBits, mats().terrazzo);
                fill_cell_clean(g, sm, cx + d, cy + halfW, z, coreMat);
                put_bits(g, sm, cx + d, cy + halfW, z, 7, kAllBits, mats().terrazzo);
                fill_cell_clean(g, sm, cx + d, cy - halfW, z, coreMat);
                put_bits(g, sm, cx + d, cy - halfW, z, 7, kAllBits, mats().terrazzo);
            }
        } else if (activeTier < 0) {
            const bool isBandZ = (z == 6 || z == 11 || z == 16 || z == 27);
            for (int d = -inW; d <= inW; ++d) {
                clear_cell_and_page(g, sm, cx + halfW, cy + d, z);
                clear_cell_and_page(g, sm, cx - halfW, cy + d, z);
                clear_cell_and_page(g, sm, cx + d, cy + halfW, z);
                clear_cell_and_page(g, sm, cx + d, cy - halfW, z);
                if (isBandZ) {
                    const CellType bandMat =
                        (z & 3) == 0 ? mats().ceramic_tile : ductMat;
                    stamp_thin_wall_cell(g, sm, cx + halfW, cy + d, z, 0,
                                         bandMat);
                    stamp_thin_wall_cell(g, sm, cx - halfW, cy + d, z, 0,
                                         bandMat);
                    stamp_thin_wall_cell(g, sm, cx + d, cy + halfW, z, 1,
                                         bandMat);
                    stamp_thin_wall_cell(g, sm, cx + d, cy - halfW, z, 1,
                                         bandMat);
                }
            }
        } else {
            const int wz0 = kTierWalkZ[activeTier];
            const bool useVitrine = hasLiftCenter || isHermRole;

            for (int d = -inW; d <= inW; ++d) {
                auto stamp_side = [&](int wx, int wy, int axis, bool hasDoor) {
                    clear_cell_and_page(g, sm, wx, wy, z);
                    if (hasDoor && d == 0 && inDoorZ) return;
                    if (useVitrine) {
                        stamp_archive_portal_wall(g, sm, wx, wy, z, axis, wz0,
                                                  d, inW);
                    } else {
                        stamp_archive_open_portal(g, sm, wx, wy, z, axis, wz0,
                                                  d, inW, hasDoor);
                    }
                };
                stamp_side(cx + halfW, cy + d, 0, eastDoor);
                stamp_side(cx - halfW, cy + d, 0, westDoor);
                stamp_side(cx + d, cy + halfW, 1, northDoor);
                stamp_side(cx + d, cy - halfW, 1, southDoor);
            }
        }

        for (int t = 0; t < kTierCount; ++t) {
            if (z != kTierWalkZ[t] - 1) continue;
            if (eastDoor) {
                put_bits(g, sm, cx + halfW, cy, z, 6, kAllBits, coreMat);
                put_bits(g, sm, cx + halfW, cy, z, 7, kAllBits, mats().terrazzo);
            }
            if (westDoor) {
                put_bits(g, sm, cx - halfW, cy, z, 6, kAllBits, coreMat);
                put_bits(g, sm, cx - halfW, cy, z, 7, kAllBits, mats().terrazzo);
            }
            if (northDoor) {
                put_bits(g, sm, cx, cy + halfW, z, 6, kAllBits, coreMat);
                put_bits(g, sm, cx, cy + halfW, z, 7, kAllBits, mats().terrazzo);
            }
            if (southDoor) {
                put_bits(g, sm, cx, cy - halfW, z, 6, kAllBits, coreMat);
                put_bits(g, sm, cx, cy - halfW, z, 7, kAllBits, mats().terrazzo);
            }
        }
    }
}

void stamp_main_arteries(MacroGrid& g, SubField<CellType>& sm) {
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);

            for (int u = 5; u <= 27; ++u) {
                const int x = cx + u;
                put_bits(g, sm, x, cy, 2, 7, kAllBits, mats().terrazzo);
                put_bits(g, sm, x, cy + 1, 2, 7, kAllBits, mats().rubber_floor);

                const bool branchOpen =
                    (u == 12 || u == 13 || u == 15 || u == 16);
                const bool beamSlot = (u == 10 || u == 16 || u == 22);
                const int wz = kTierWalkZ[1];
                const bool solidDeck = (u == 5 || u == 27 || beamSlot);
                stamp_mezzanine_cell(g, sm, x, cy, wz, solidDeck);
                stamp_mezzanine_cell(g, sm, x, cy + 1, wz, solidDeck);
                if (!branchOpen) {
                    stamp_glass_rail(g, sm, x, cy, wz, kEdgeY0);
                    stamp_glass_rail(g, sm, x, cy + 1, wz, kEdgeY7);
                }
                if (beamSlot) {
                    stamp_pendant_boom(g, sm, x, cy, 7, 12, u == 16);
                    stamp_pendant_boom(g, sm, x, cy + 1, 18, kVaultCeilZ, u == 16);
                }
            }

            for (int v = 5; v <= 27; ++v) {
                const int y = cy + v;
                put_bits(g, sm, cx, y, 2, 7, kAllBits, mats().terrazzo);
                put_bits(g, sm, cx + 1, y, 2, 7, kAllBits, mats().rubber_floor);

                const bool sideOpen =
                    (v == 15 || v == 16 || v == 19 || v == 20);
                const bool beamSlot = (v == 10 || v == 16 || v == 22);
                const int wz = kTierWalkZ[1];
                const bool solidDeck = (v == 5 || v == 27 || beamSlot);
                stamp_mezzanine_cell(g, sm, cx, y, wz, solidDeck);
                stamp_mezzanine_cell(g, sm, cx + 1, y, wz, solidDeck);
                if (!sideOpen) {
                    stamp_glass_rail(g, sm, cx, y, wz, kEdgeX0);
                    stamp_glass_rail(g, sm, cx + 1, y, wz, kEdgeX7);
                }
                if (beamSlot) {
                    stamp_pendant_boom(g, sm, cx, y, 7, 12, v == 16);
                    stamp_pendant_boom(g, sm, cx + 1, y, 18, kVaultCeilZ, v == 16);
                }
            }
        }
    }
}

void stamp_mainframe_monolith(MacroGrid& g, SubField<CellType>& sm, int ox,
                              int oy, int u0, int v0, int w, int d) {
    for (int z = 3; z <= 18; ++z) {
        const bool isPlinth = (z == 3);
        const bool isTapeBay = (z == 6 || z == 7 || z == 14 || z == 15);
        const bool isNeonBand = (z == 5 || z == 9 || z == 13 || z == 16);
        const bool isCrown = (z == 18);
        for (int dv = 0; dv < d; ++dv) {
            for (int du = 0; du < w; ++du) {
                const int x = ox + u0 + du;
                const int y = oy + v0 + dv;
                if (isPlinth) {
                    fill_cell_clean(g, sm, x, y, z, mats().painted_concrete);
                    put_bits(g, sm, x, y, z, 7, kAllBits, mats().ceramic_tile);
                } else if (isCrown) {
                    fill_cell_clean(g, sm, x, y, z, mats().pipe_metal);
                } else if (isTapeBay && (dv == 1 || dv == d - 2)) {
                    fill_cell_clean(g, sm, x, y, z, mats().tin);
                    if (du == 0) {
                        for (int wz = 1; wz <= 6; ++wz)
                            put_bits(g, sm, x, y, z, wz, kEdgeX0, mats().glass);
                    }
                    if (du == w - 1) {
                        for (int wz = 1; wz <= 6; ++wz)
                            put_bits(g, sm, x, y, z, wz, kEdgeX7, mats().glass);
                    }
                } else {
                    fill_cell_clean(g, sm, x, y, z,
                                    (z & 1) == 0 ? mats().tin : mats().painted_concrete);
                }
                if (isNeonBand && z == 16) {
                    if (du == 0)
                        put_bits(g, sm, x, y, z, 4, kEdgeX0, mats().neon_tube);
                    if (du == w - 1)
                        put_bits(g, sm, x, y, z, 4, kEdgeX7, mats().neon_tube);
                    if (dv == 0)
                        put_bits(g, sm, x, y, z, 4, kEdgeY0, mats().neon_tube);
                    if (dv == d - 1)
                        put_bits(g, sm, x, y, z, 4, kEdgeY7, mats().neon_tube);
                }
            }
        }
    }
    for (int z = 19; z < kVaultCeilZ; ++z) {
        fill_cell_clean(g, sm, ox + u0, oy + v0 + 1, z, mats().pipe_metal);
        fill_cell_clean(g, sm, ox + u0 + w - 1, oy + v0 + d - 2, z,
                        mats().pipe_metal);
    }
}

void stamp_cryo_tower(MacroGrid& g, SubField<CellType>& sm, int ox, int oy,
                      int cu, int cv, bool isAcid) {
    for (int dv = -1; dv <= 1; ++dv) {
        for (int du = -1; du <= 1; ++du) {
            const int x = ox + cu + du;
            const int y = oy + cv + dv;
            const bool corner = (du != 0 && dv != 0);
            const bool center = (du == 0 && dv == 0);

            if (corner) {
                for (int z = 2; z < kVaultCeilZ; ++z) {
                    CellType cMat =
                        (z & 3) == 0 ? mats().pipe_metal : mats().tin;
                    if (isAcid) {
                        if (z <= 15) {
                            cMat = (z >= 3 && (z & 3) == 0) ? mats().plastic
                                                            : mats().asphalt;
                        }
                    } else if (z <= 3) {
                        cMat = mats().painted_concrete;
                    }
                    fill_cell_clean(g, sm, x, y, z, cMat);
                }
            } else if (center) {
                const CellType baseMat =
                    isAcid ? mats().asphalt : mats().concrete;
                const CellType linerMat =
                    isAcid ? mats().rubber : mats().ceramic_tile;
                const CellType capMat = isAcid ? mats().rubber : mats().tin;
                fill_cell_clean(g, sm, x, y, 2, baseMat);
                fill_cell_clean(g, sm, x, y, 3, baseMat);
                put_bits(g, sm, x, y, 3, 7, kAllBits, linerMat);
                for (int z = 4; z <= 14; ++z)
                    clear_cell_and_page(g, sm, x, y, z);
                fill_cell_clean(g, sm, x, y, 15, capMat);
                for (int z = 16; z < kVaultCeilZ; ++z) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kConduit2x2,
                                 mats().pipe_metal);
                }
            } else {
                const CellType plinthMat =
                    isAcid ? mats().asphalt : mats().painted_concrete;
                const CellType midBand = isAcid ? mats().plastic : mats().tin;
                fill_cell_clean(g, sm, x, y, 2, plinthMat);
                fill_cell_clean(g, sm, x, y, 3, plinthMat);
                const std::uint64_t flushPat = du == -1
                    ? kFlushWallXNeg
                    : (du == 1 ? kFlushWallXPos
                               : (dv == -1 ? kFlushWallYNeg : kFlushWallYPos));
                for (int z = 4; z <= 14; ++z) {
                    clear_cell_and_page(g, sm, x, y, z);
                    stamp_flush_wall_cell(g, sm, x, y, z, flushPat,
                                          z == 9 ? midBand : mats().glass);
                }
                fill_cell_clean(g, sm, x, y, 15, plinthMat);
                if (du == -1)
                    put_bits(g, sm, x, y, 15, 4, kEdgeX0, mats().neon_tube);
                else if (du == 1)
                    put_bits(g, sm, x, y, 15, 4, kEdgeX7, mats().neon_tube);
                else if (dv == -1)
                    put_bits(g, sm, x, y, 15, 4, kEdgeY0, mats().neon_tube);
                else
                    put_bits(g, sm, x, y, 15, 4, kEdgeY7, mats().neon_tube);
            }
        }
    }
}

void stamp_mainframe_hall_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                              int oy, const ArchiveBayPlan& bp) {
    for (int v = 5; v <= 27; ++v) {
        for (int u = 5; u <= 27; ++u) {
            const bool onAisle =
                (u >= 14 && u <= 18) || (v >= 14 && v <= 18);
            const bool isTrench =
                (u == 11 || u == 21) && (v >= 6 && v <= 26) &&
                !(v >= 14 && v <= 18);
            if (isTrench) {
                stamp_sealed_trench_cell(g, sm, ox + u, oy + v,
                                         ((v + bp.trenchStyle) & 3) == 0);
            } else if (onAisle) {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits, mats().terrazzo);
            } else {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits,
                         mats().rubber_floor);
            }
        }
    }

    stamp_mainframe_monolith(g, sm, ox, oy, 12, 8, 2, 5);
    stamp_mainframe_monolith(g, sm, ox, oy, 19, 8, 2, 5);
    stamp_mainframe_monolith(g, sm, ox, oy, 12, 19, 2, 5);
    stamp_mainframe_monolith(g, sm, ox, oy, 19, 19, 2, 5);

    stamp_cryo_tower(g, sm, ox, oy, 8, 8, false);
    stamp_cryo_tower(g, sm, ox, oy, 24, 8, true);
    stamp_cryo_tower(g, sm, ox, oy, 8, 24, true);
    stamp_cryo_tower(g, sm, ox, oy, 24, 24, false);

    const int wz = kTierWalkZ[1];
    for (int v = 14; v <= 18; ++v) {
        for (int u = 14; u <= 18; ++u) {
            stamp_mezzanine_cell(g, sm, ox + u, oy + v, wz, true);
        }
    }
    for (int u = 2; u <= 13; ++u) {
        stamp_mezzanine_cell(g, sm, ox + u, oy + 15, wz, u == 2 || u >= 11);
        stamp_mezzanine_cell(g, sm, ox + u, oy + 16, wz, u == 2 || u >= 11);
        if (u != 10) {
            stamp_glass_rail(g, sm, ox + u, oy + 15, wz, kEdgeY0);
            stamp_glass_rail(g, sm, ox + u, oy + 16, wz, kEdgeY7);
        }
    }
    for (int u = 19; u <= 31; ++u) {
        stamp_mezzanine_cell(g, sm, ox + u, oy + 15, wz, u <= 21 || u == 31);
        stamp_mezzanine_cell(g, sm, ox + u, oy + 16, wz, u <= 21 || u == 31);
        if (u != 22) {
            stamp_glass_rail(g, sm, ox + u, oy + 15, wz, kEdgeY0);
            stamp_glass_rail(g, sm, ox + u, oy + 16, wz, kEdgeY7);
        }
    }
    for (int v = 2; v <= 13; ++v) {
        stamp_mezzanine_cell(g, sm, ox + 15, oy + v, wz, v == 2 || v >= 11);
        stamp_mezzanine_cell(g, sm, ox + 16, oy + v, wz, v == 2 || v >= 11);
        stamp_glass_rail(g, sm, ox + 15, oy + v, wz, kEdgeX0);
        stamp_glass_rail(g, sm, ox + 16, oy + v, wz, kEdgeX7);
    }
    for (int v = 19; v <= 31; ++v) {
        stamp_mezzanine_cell(g, sm, ox + 15, oy + v, wz, v <= 21 || v == 31);
        stamp_mezzanine_cell(g, sm, ox + 16, oy + v, wz, v <= 21 || v == 31);
        stamp_glass_rail(g, sm, ox + 15, oy + v, wz, kEdgeX0);
        stamp_glass_rail(g, sm, ox + 16, oy + v, wz, kEdgeX7);
    }

    for (int u : {10, 22}) {
        for (int v = 10; v <= 22; ++v) {
            if (v == 15 || v == 16) continue;
            stamp_mezzanine_cell(g, sm, ox + u, oy + v, wz, false);
            stamp_glass_rail(g, sm, ox + u, oy + v, wz, kEdgeX0 | kEdgeX7);
        }
        stamp_glass_rail(g, sm, ox + u, oy + 10, wz, kEdgeY0);
        stamp_glass_rail(g, sm, ox + u, oy + 22, wz, kEdgeY7);
    }

    for (int p : {10, 22}) {
        stamp_pendant_boom(g, sm, ox + p, oy + 15, 7, 12, true);
        stamp_pendant_boom(g, sm, ox + 15, oy + p, 7, 12, false);
        stamp_pendant_boom(g, sm, ox + p, oy + 16, 19, kVaultCeilZ, true);
        stamp_pendant_boom(g, sm, ox + 16, oy + p, 19, kVaultCeilZ, false);
    }
}

void stamp_atrium_vault_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                            int oy, const ArchiveBayPlan& bp) {
    for (int v = 5; v <= 27; ++v) {
        for (int u = 5; u <= 27; ++u) {
            const bool isTrench =
                (u >= 16 && u <= 18) && (v >= 6 && v <= 26) &&
                !(v == 15 || v == 16 || v == 23 || v == 24);
            if (isTrench) {
                stamp_sealed_trench_cell(g, sm, ox + u, oy + v,
                                         ((v + bp.trenchStyle) & 3) == 0);
            } else if ((u == 14 || u == 20) || (v == 14 || v == 18)) {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits,
                         mats().ceramic_tile);
            } else {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits, mats().terrazzo);
            }
        }
    }

    for (int u : {15, 19}) {
        for (int v : {6, 11}) {
            for (int z = 2; z <= 16; ++z)
                fill_cell_clean(g, sm, ox + u, oy + v, z, mats().painted_concrete);
        }
    }

    const bool isAcidTank = bp.tankFluid != 0;
    const CellType tankFrameMat =
        isAcidTank ? mats().asphalt : mats().painted_concrete;
    const CellType tankCornerMat =
        isAcidTank ? mats().plastic : mats().pipe_metal;
    const CellType tankCapMat = isAcidTank ? mats().rubber : mats().tin;
    for (int v = 6; v <= 11; ++v) {
        for (int u = 15; u <= 19; ++u) {
            const bool edge = (u == 15 || u == 19 || v == 6 || v == 11);
            const bool corner = (u == 15 || u == 19) && (v == 6 || v == 11);
            if (edge) {
                fill_cell_clean(g, sm, ox + u, oy + v, 12, tankFrameMat);
                fill_cell_clean(g, sm, ox + u, oy + v, 16, tankFrameMat);
                if (!corner && v == 11)
                    put_bits(g, sm, ox + u, oy + v, 16, 4, kEdgeY7,
                             mats().neon_tube);
                else if (!corner && u == 15)
                    put_bits(g, sm, ox + u, oy + v, 16, 4, kEdgeX0,
                             mats().neon_tube);
            } else {
                clear_cell_and_page(g, sm, ox + u, oy + v, 12);
                put_bits(g, sm, ox + u, oy + v, 12, 6, kAllBits, mats().glass);
                put_bits(g, sm, ox + u, oy + v, 12, 7, kAllBits, mats().glass);
                clear_cell_and_page(g, sm, ox + u, oy + v, 16);
                put_bits(g, sm, ox + u, oy + v, 16, 0, kAllBits, tankCapMat);
            }
            for (int z = 13; z <= 15; ++z) {
                if (corner) {
                    fill_cell_clean(g, sm, ox + u, oy + v, z, tankCornerMat);
                } else if (u == 15 || u == 19) {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                    stamp_flush_wall_cell(
                        g, sm, ox + u, oy + v, z,
                        u == 15 ? kFlushWallXNeg : kFlushWallXPos,
                        mats().glass);
                } else if (v == 6 || v == 11) {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                    stamp_flush_wall_cell(
                        g, sm, ox + u, oy + v, z,
                        v == 6 ? kFlushWallYNeg : kFlushWallYPos,
                        mats().glass);
                } else {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                }
            }
        }
    }

    const int x0 = ox + 6;
    const int y0 = oy + 14;
    for (int f = 0; f < 5; ++f) {
        const int wz = kTierWalkZ[0] + 2 * f;
        const bool goPosX = (f & 1) == 0;
        const int landX = goPosX ? x0 : (x0 + 6);

        for (int dy = 0; dy < 4; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6, kAllBits,
                         mats().painted_concrete);
                put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7, kAllBits,
                         mats().terrazzo);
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
                    const CellType mat =
                        th == topH ? mats().terrazzo : mats().painted_concrete;
                    put_bits(g, sm, fx, laneY + row, wrap_macro(th >> 3),
                             th & 7, colMask, mat);
                }
            }
        }
    }

    const int topZ = kTierWalkZ[1];
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 6, kAllBits,
                     mats().painted_concrete);
            put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 7, kAllBits,
                     mats().terrazzo);
        }
    }

    for (int v = 2; v <= 13; ++v) {
        const bool sol = (v == 2 || v == 6 || v == 11 || v == 13);
        stamp_mezzanine_cell(g, sm, ox + 12, oy + v, topZ, sol);
        stamp_mezzanine_cell(g, sm, ox + 13, oy + v, topZ, sol);
        stamp_glass_rail(g, sm, ox + 12, oy + v, topZ, kEdgeX0);
        stamp_glass_rail(g, sm, ox + 13, oy + v, topZ, kEdgeX7);
    }
    for (int v = 18; v <= 31; ++v) {
        const bool sol = (v == 18 || v == 19 || v == 20 || v == 31);
        stamp_mezzanine_cell(g, sm, ox + 12, oy + v, topZ, sol);
        stamp_mezzanine_cell(g, sm, ox + 13, oy + v, topZ, sol);
        if (v != 19 && v != 20) {
            stamp_glass_rail(g, sm, ox + 12, oy + v, topZ, kEdgeX0);
            stamp_glass_rail(g, sm, ox + 13, oy + v, topZ, kEdgeX7);
        }
    }
    for (int u = 14; u <= 31; ++u) {
        stamp_mezzanine_cell(g, sm, ox + u, oy + 15, topZ, u == 17 || u == 24);
        stamp_mezzanine_cell(g, sm, ox + u, oy + 16, topZ, u == 17 || u == 24);
        stamp_glass_rail(g, sm, ox + u, oy + 15, topZ, kEdgeY0);
        stamp_glass_rail(g, sm, ox + u, oy + 16, topZ, kEdgeY7);
    }
    for (int u = 2; u <= 11; ++u) {
        stamp_mezzanine_cell(g, sm, ox + u, oy + 19, topZ, u == 6);
        stamp_mezzanine_cell(g, sm, ox + u, oy + 20, topZ, u == 6);
        stamp_glass_rail(g, sm, ox + u, oy + 19, topZ, kEdgeY0);
        stamp_glass_rail(g, sm, ox + u, oy + 20, topZ, kEdgeY7);
    }
    for (int u = 14; u <= 26; ++u) {
        stamp_mezzanine_cell(g, sm, ox + u, oy + 19, topZ, u >= 21);
        stamp_mezzanine_cell(g, sm, ox + u, oy + 20, topZ, u >= 21);
        if (u < 21) {
            stamp_glass_rail(g, sm, ox + u, oy + 19, topZ, kEdgeY0);
            stamp_glass_rail(g, sm, ox + u, oy + 20, topZ, kEdgeY7);
        }
    }

    for (int v : {10, 22}) {
        stamp_pendant_boom(g, sm, ox + 12, oy + v, 19, kVaultCeilZ, true);
    }
    stamp_pendant_boom(g, sm, ox + 17, oy + 15, 7, 12, true);
    stamp_pendant_boom(g, sm, ox + 17, oy + 20, 7, 12, false);
    stamp_pendant_boom(g, sm, ox + 17, oy + 16, 19, kVaultCeilZ, true);
}

void pour_archive_coolant(World& world, const ArchivePlan& plan) {

    const CellType cWater = mats().water;
    const CellType cAcid = mats().acid;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const ArchiveBayPlan& bp = plan.bays[by][bx];

            if (bp.isMainframeHall) {
                for (int v = 6; v <= 26; ++v) {
                    if (v >= 14 && v <= 18) continue;
                    fill_liquid_layers(world, ox + 11, oy + v, 2, 0, 5, cWater);
                    fill_liquid_layers(world, ox + 21, oy + v, 2, 0, 5, cWater);
                }

                struct TowerSeed {
                    int cu, cv;
                    bool acid;
                };
                const TowerSeed towers[4] = {
                    { 8,  8, false},
                    {24,  8, true},
                    { 8, 24, true},
                    {24, 24, false},
                };
                for (const TowerSeed& ts : towers) {
                    const CellType mat = ts.acid ? cAcid : cWater;
                    for (int z = 4; z <= 13; ++z) {
                        fill_liquid_cell(world, ox + ts.cu, oy + ts.cv, z, mat);
                    }
                }
            } else {
                for (int v = 6; v <= 26; ++v) {
                    if (v == 15 || v == 16 || v == 23 || v == 24) continue;
                    for (int u = 16; u <= 18; ++u) {
                        fill_liquid_layers(world, ox + u, oy + v, 2, 0, 5,
                                           cWater);
                    }
                }
                const CellType tankMat = bp.tankFluid == 0 ? cWater : cAcid;
                for (int z = 13; z <= 14; ++z) {
                    for (int v = 7; v <= 10; ++v) {
                        for (int u = 16; u <= 18; ++u) {
                            fill_liquid_cell(world, ox + u, oy + v, z, tankMat);
                        }
                    }
                }
            }
        }
    }
}

void fill_declared_for_role(std::uint8_t role,
                            std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
    switch (role) {
        case kRoleLiftVault:
            decl[kVerbShelter] = 16;
            decl[kVerbStore] = 10;
            break;
        case kRoleTapeVault:
            decl[kVerbShelter] = 14;
            decl[kVerbStore] = 16;
            break;
        case kRoleComputeDispatch:
            decl[kVerbShelter] = 12;
            decl[kVerbSocial] = 14;
            decl[kVerbStore] = 12;
            break;
        case kRoleCryoLab:
            decl[kVerbDrink] = 16;
            decl[kVerbStore] = 14;
            break;
        case kRoleCleanSanitary:
            decl[kVerbDrink] = 16;
            decl[kVerbToilet] = 20;
            break;
        case kRoleOperatorCanteen:
            decl[kVerbEat] = 16;
            decl[kVerbDrink] = 14;
            decl[kVerbSocial] = 12;
            break;
        case kRoleShiftQuarters:
            decl[kVerbSleep] = 22;
            decl[kVerbSocial] = 10;
            break;
        default:
            decl[kVerbStore] = 10;
            break;
    }
}

bool role_is_hermetic(std::uint8_t role) {
    return role == kRoleLiftVault || role == kRoleTapeVault ||
           role == kRoleComputeDispatch;
}

}

void archive_declare_rules(World& world, int, const FloorSpec&,
                           std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kArchiveGravity;
}

void archive_apply_rules(World& world, int number, const FloorSpec&,
                         std::uint32_t seed) {
    ArchivePlan plan;
    build_archive_plan(plan, seed, number);
    pour_archive_coolant(world, plan);
}

void generate_archive_floor(World& world, int number, const FloorSpec&,
                            std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();

    ArchivePlan plan;
    build_archive_plan(plan, seed, number);

    sm.reserve_pages(240000);
    stamp_base_strata(g, sm);
    stamp_coffered_vault(g, sm);

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            stamp_room_shell_tower(g, sm, cx, cy, kTowerHalf,
                                   is_lift_tower(nx, ny), true, true, true,
                                   true, !is_lift_tower(nx, ny),
                                   plan.towerRole[ny][nx]);
        }
    }

    stamp_main_arteries(g, sm);

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const ArchiveBayPlan& bp = plan.bays[by][bx];
            if (bp.isMainframeHall) {
                stamp_mainframe_hall_bay(g, sm, ox, oy, bp);
            } else {
                stamp_atrium_vault_bay(g, sm, ox, oy, bp);
                stamp_room_shell_tower(g, sm, ox + 23, oy + 24, 3, false,
                                       false, false, false, true, true,
                                       bp.annexRole);
            }
        }
    }
}

std::uint32_t archive_doorways(int number, std::uint32_t seed,
                               std::vector<Doorway>& out) {
    ArchivePlan plan;
    build_archive_plan(plan, seed, number);

    const SubMask leafX = wall_section(0);
    const SubMask leafY = wall_section(1);
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            for (int t = 0; t < kTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kTierWalkZ[t]);
                out.push_back(
                    Doorway{w8(cx + kTowerHalf), w8(cy), cz, 2u, 0u, leafX});
                out.push_back(
                    Doorway{w8(cx - kTowerHalf), w8(cy), cz, 2u, 0u, leafX});
                out.push_back(
                    Doorway{w8(cx), w8(cy + kTowerHalf), cz, 2u, 1u, leafY});
                out.push_back(
                    Doorway{w8(cx), w8(cy - kTowerHalf), cz, 2u, 1u, leafY});
                n += 4u;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (plan.bays[by][bx].isMainframeHall) continue;
            for (int t = 0; t < kTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kTierWalkZ[t]);
                out.push_back(
                    Doorway{w8(ox + 23), w8(oy + 21), cz, 2u, 1u, leafY});
                ++n;
            }
        }
    }
    return n;
}

std::uint32_t archive_rooms(int number, std::uint32_t seed, FloorRooms& out,
                            const FloorSpec* spec) {
    ArchivePlan plan;
    build_archive_plan(plan, seed, number);

    std::int16_t decl[kVerbCount] = {};
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const bool lift = is_lift_tower(nx, ny);
            for (int t = 0; t < kTierCount; ++t) {
                const std::uint8_t role = plan.towerRole[ny][nx][t];
                fill_declared_for_role(role, decl);
                const std::uint16_t tag =
                    role_is_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kTierWalkZ[t]);
                if (lift) {
                    const RoomBox ring[4] = {
                        RoomBox{w8(cx - 3), w8(cy - 3), z0, 7u, 2u, kRoomH},
                        RoomBox{w8(cx - 3), w8(cy + 2), z0, 7u, 2u, kRoomH},
                        RoomBox{w8(cx - 3), w8(cy - 1), z0, 2u, 3u, kRoomH},
                        RoomBox{w8(cx + 2), w8(cy - 1), z0, 2u, 3u, kRoomH},
                    };
                    if (room_declare(out, ring, 4, tag, owner, decl) != kNoRoom)
                        ++n;
                } else {
                    const RoomBox box{w8(cx - kTowerIn), w8(cy - kTowerIn), z0,
                                      7u, 7u, kRoomH};
                    if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                        ++n;
                }
            }
        }
    }

    std::int16_t hallDecl[kVerbCount] = {};
    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const ArchiveBayPlan& bp = plan.bays[by][bx];
            if (bp.isMainframeHall) {
                const RoomBox sectors[9] = {
                    RoomBox{w8(ox +  6), w8(oy + 14), 3u, 7u, 5u, kRoomH},
                    RoomBox{w8(ox + 14), w8(oy + 14), 3u, 5u, 5u, kRoomH},
                    RoomBox{w8(ox + 20), w8(oy + 14), 3u, 7u, 5u, kRoomH},
                    RoomBox{w8(ox + 14), w8(oy + 19), 3u, 5u, 7u, kRoomH},
                    RoomBox{w8(ox + 14), w8(oy +  7), 3u, 5u, 7u, kRoomH},
                    RoomBox{w8(ox +  5), w8(oy + 10), 3u, 5u, 4u, kRoomH},
                    RoomBox{w8(ox + 23), w8(oy + 19), 3u, 5u, 4u, kRoomH},
                    RoomBox{w8(ox +  5), w8(oy + 19), 3u, 5u, 4u, kRoomH},
                    RoomBox{w8(ox + 23), w8(oy + 10), 3u, 5u, 4u, kRoomH},
                };
                for (const RoomBox& sb : sectors) {
                    const std::uint16_t owner =
                        floor_room_owner(spec, seed, number, n, 0u);
                    if (room_declare(out, &sb, 1, 0u, owner, hallDecl) !=
                        kNoRoom)
                        ++n;
                }
                continue;
            }
            for (int t = 0; t < kTierCount; ++t) {
                const std::uint8_t role = bp.annexRole[t];
                fill_declared_for_role(role, decl);
                const std::uint16_t tag =
                    role_is_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kTierWalkZ[t]);
                const RoomBox box{w8(ox + 21), w8(oy + 22), z0, 5u, 5u, kRoomH};
                if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                    ++n;
            }
            const RoomBox atriumSectors[5] = {
                RoomBox{w8(ox +  6), w8(oy +  6), 3u, 8u, 7u, kRoomH},
                RoomBox{w8(ox +  6), w8(oy + 19), 3u, 8u, 8u, kRoomH},
                RoomBox{w8(ox + 14), w8(oy + 13), 3u, 6u, 7u, kRoomH},
                RoomBox{w8(ox + 21), w8(oy +  6), 3u, 6u, 7u, kRoomH},
                RoomBox{w8(ox + 21), w8(oy + 13), 3u, 6u, 7u, kRoomH},
            };
            for (const RoomBox& sb : atriumSectors) {
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, 0u);
                if (room_declare(out, &sb, 1, 0u, owner, hallDecl) != kNoRoom)
                    ++n;
            }
        }
    }
    return n;
}

}
