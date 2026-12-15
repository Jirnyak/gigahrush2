#include "game/floors/depot/depot.h"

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

struct DepotMats {
    CellType asphalt;
    CellType brick;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_hermetic;
    CellType factory_wall;
    CellType fuel;
    CellType glass;
    CellType lino;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType rust;
    CellType shop_shutter;
    CellType slab_tan;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
};

const DepotMats& mats() {
    static const DepotMats m{
        material_row("asphalt"),
        material_row("brick"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_hermetic"),
        material_row("factory_wall"),
        material_row("fuel"),
        material_row("glass"),
        material_row("lino"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("rust"),
        material_row("shop_shutter"),
        material_row("slab_tan"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water")};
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
inline constexpr std::uint64_t kRailPostsY0 = 0x0000000000000099ull;
inline constexpr std::uint64_t kRailPostsY7 = 0x9900000000000000ull;
inline constexpr std::uint64_t kRailPostsX0 = 0x0100000101000001ull;
inline constexpr std::uint64_t kRailPostsX7 = 0x8000008080000080ull;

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
    kRoleLiftBunker = 0,
    kRoleRepairDock = 1,
    kRoleFuelPumpRoom = 2,
    kRoleWashSanitary = 3,
    kRoleDispatchBunker = 4,
    kRoleDepotCanteen = 5,
    kRoleCrewBunk = 6,
};

struct DepotBayPlan {
    bool isRailHall = false;
    std::uint8_t fuelSide = 0;
    std::uint8_t annexRole[kTierCount] = {};
};

struct DepotPlan {
    std::uint32_t salt = 0;
    std::uint8_t towerRole[kLatticeDim][kLatticeDim][kTierCount] = {};
    DepotBayPlan bays[kLatticeDim][kLatticeDim];
};

void build_depot_plan(DepotPlan& p, std::uint32_t seed, int number) {
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0xDE907202u);
    if (p.salt == 0u) p.salt = 0xDE907202u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const bool lift = is_lift_tower(nx, ny);
            for (int t = 0; t < kTierCount; ++t) {
                if (lift) {
                    p.towerRole[ny][nx][t] = kRoleLiftBunker;
                    continue;
                }
                const std::uint32_t h = hash_u32(
                    p.salt ^
                    static_cast<std::uint32_t>((ny * 29 + nx * 17 + t * 41) *
                                               2654435761u));
                const int slot = (nx + ny + static_cast<int>(h & 3u)) % 3;
                if (t == 0) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kRoleRepairDock
                        : (slot == 1 ? kRoleFuelPumpRoom : kRoleWashSanitary);
                } else {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kRoleDispatchBunker
                        : (slot == 1 ? kRoleDepotCanteen : kRoleCrewBunk);
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            DepotBayPlan& bp = p.bays[by][bx];
            const std::uint32_t h = hash_u32(
                p.salt ^ 0xD24A810Cu ^
                static_cast<std::uint32_t>((by * 23 + bx * 11) * 0x85EBCA6Bu));
            bp.isRailHall = ((bx + by) & 1) == 0;
            bp.fuelSide = static_cast<std::uint8_t>(h & 1u);
            for (int t = 0; t < kTierCount; ++t) {
                const std::uint32_t rh =
                    hash_u32(h ^ (static_cast<std::uint32_t>(t) * 0x27220A95u));
                if (t == 0) {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kRoleRepairDock
                                                      : kRoleFuelPumpRoom;
                } else {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kRoleDispatchBunker
                                                      : kRoleCrewBunk;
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

void stamp_thin_wall_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                          int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    for (int wz = 0; wz < kSubDim; ++wz) put_bits(g, sm, x, y, z, wz, pat, mat);
}

void stamp_depot_arch_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int z, int axis, int wz0, int d, int inW) {
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    const int ad = d < 0 ? -d : d;
    if (z == wz0) {
        const int curbTop = ad == inW ? 2 : 1;
        for (int wz = 0; wz < curbTop; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().brick);
        put_bits(g, sm, x, y, z, curbTop, pat, mats().concrete);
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
            put_bits(g, sm, x, y, z, wz, pat, mats().brick);
    } else {
        const int glassTop = ad == 1 ? 4 : (ad == 2 ? 3 : 1);
        for (int wz = 0; wz <= glassTop; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
        if (ad == inW) {
            put_bits(g, sm, x, y, z, glassTop + 1, pat, mats().concrete);
            for (int wz = glassTop + 2; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, pat, mats().brick);
        } else {
            for (int wz = glassTop + 1; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, pat, mats().brick);
        }
    }
}

void stamp_depot_open_portal(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                             int z, int axis, int wz0, int d, int inW,
                             bool hasDoor, bool isRepair) {
    const int ad = d < 0 ? -d : d;
    if (ad == inW) {
        stamp_depot_arch_wall(g, sm, x, y, z, axis, wz0, d, inW);
        return;
    }
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    if (d == 0 && hasDoor) {
        if (z == wz0 + 2) {
            put_bits(g, sm, x, y, z, 5, pat,
                     isRepair ? mats().shop_shutter : mats().concrete);
            for (int wz = 6; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, pat, mats().brick);
        }
        return;
    }
    if (z == wz0) {
        put_bits(g, sm, x, y, z, 0, pat, mats().brick);
        put_bits(g, sm, x, y, z, 1, pat, mats().concrete);
    } else if (z == wz0 + 2) {
        const int archBot = ad <= 1 ? 5 : 4;
        for (int wz = archBot; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().brick);
    }
}

void stamp_gantry_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                       int walkZ, bool solidDeck) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidDeck ? kAllBits : kGrateBars;
    const std::uint64_t subBits = solidDeck
        ? kAllBits
        : (kGrateBars & (kEdgeY0 | kEdgeY7 | kMidY34));
    put_bits(g, sm, x, y, fz, 6, subBits, mats().rust);
    put_bits(g, sm, x, y, fz, 7, topBits,
             solidDeck ? mats().tread : mats().tread);
}

void stamp_industrial_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int walkZ, std::uint64_t edgeBits,
                           std::uint64_t postBits) {
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, mats().rust);
    put_bits(g, sm, x, y, walkZ, 1, postBits, mats().rust);
    put_bits(g, sm, x, y, walkZ, 2, postBits, mats().rust);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, mats().tin);
}

void stamp_pendant_boom(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                        int lampBaseZ, int topAnchorZ) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampBaseZ, wz, kFixture4x4, mats().tin);
    for (int z = lampBaseZ + 1; z < topAnchorZ; ++z) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kConduit2x2, mats().pipe_metal);
    }
}

void stamp_service_pit_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                            bool grateBridge) {
    if (grateBridge) {
        put_bits(g, sm, x, y, 2, 6, kAllBits, mats().rust);
        put_bits(g, sm, x, y, 2, 7, kAllBits, mats().tread);
        return;
    }
    clear_cell_and_page(g, sm, x, y, 2);
    for (int sz = 0; sz <= 4; ++sz)
        put_bits(g, sm, x, y, 2, sz, kAllBits, mats().concrete);
    put_bits(g, sm, x, y, 2, 5, kAllBits, mats().dirty_concrete);
}

void stamp_base_strata(MacroGrid& g, SubField<CellType>& sm) {
    const CellType baseMat = mats().concrete;
    const CellType ceilMat = mats().concrete;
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
            const bool seam = ((x & 7) == 0) || ((y & 7) == 0);
            put_bits(g, sm, x, y, 2, 7, kAllBits,
                     seam ? mats().dirty_concrete : mats().asphalt);
        }
    }
}

void stamp_brick_barrel_vault(MacroGrid& g, SubField<CellType>& sm) {
    const CellType brickMat = mats().brick;
    const CellType ribMat = mats().painted_concrete;
    const CellType steelMat = mats().rust;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);

            for (int v = 5; v <= 27; ++v) {
                const bool isRibV =
                    (v == 8 || v == 12 || v == 16 || v == 20 || v == 24);
                for (int u = 5; u <= 27; ++u) {
                    const int du = u - 16;
                    const int adu = du < 0 ? -du : du;
                    const int vaultBot = adu >= 10
                        ? 22
                        : (adu >= 8 ? 24 : (adu >= 5 ? 25 : 26));
                    const int lowZ = isRibV ? (vaultBot - 1) : vaultBot;
                    for (int z = lowZ; z < kVaultCeilZ; ++z) {
                        const CellType mat =
                            (isRibV && z == lowZ) ? ribMat : brickMat;
                        fill_cell_clean(g, sm, ox + u, oy + v, z, mat);
                    }
                }
            }

            for (int u : {7, 25}) {
                for (int v = 5; v <= 27; ++v) {
                    fill_cell_clean(g, sm, ox + u, oy + v, 20, steelMat);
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
                    const int botZ = ady == 2 ? 23 : (ady == 1 ? 25 : 26);
                    const int lowZ = isRib ? (botZ - 1) : botZ;
                    for (int z = lowZ; z < kVaultCeilZ; ++z) {
                        fill_cell_clean(g, sm, cx + u, cy + dy, z,
                                        (isRib && z == lowZ) ? ribMat : brickMat);
                    }
                }
            }

            for (int v = 5; v <= 27; ++v) {
                const bool isRib =
                    (v == 8 || v == 12 || v == 16 || v == 20 || v == 24);
                for (int dx = -2; dx <= 2; ++dx) {
                    const int adx = dx < 0 ? -dx : dx;
                    const int botZ = adx == 2 ? 23 : (adx == 1 ? 25 : 26);
                    const int lowZ = isRib ? (botZ - 1) : botZ;
                    for (int z = lowZ; z < kVaultCeilZ; ++z) {
                        fill_cell_clean(g, sm, cx + dx, cy + v, z,
                                        (isRib && z == lowZ) ? ribMat : brickMat);
                    }
                }
            }
        }
    }
}

void stamp_depot_tower(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                       int halfW, bool hasLiftCenter, bool eastDoor,
                       bool westDoor, bool northDoor, bool southDoor,
                       bool glassWin,
                       const std::uint8_t (&roles)[kTierCount]) {
    const int inW = halfW - 1;
    const CellType wallMat = mats().brick;
    const CellType coreMat = mats().concrete;
    const CellType ribMat = mats().painted_concrete;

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
                        fill_cell_clean(g, sm, cx + dx, cy + dy, z,
                                        isSubFloor ? coreMat : wallMat);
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
                                        beam ? ribMat : mats().glass);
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
                        const bool outerShaft =
                            dx == -kFastShaftR || dx == kFastShaftR ||
                            dy == -kFastShaftR || dy == kFastShaftR;
                        fill_cell_clean(g, sm, cx + dx, cy + dy, z,
                                        outerShaft ? wallMat : coreMat);
                        if (outerShaft && z == wz0) {
                            for (int wz = 0; wz <= 1; ++wz)
                                put_bits(g, sm, cx + dx, cy + dy, z, wz,
                                         kAllBits, coreMat);
                        } else if (outerShaft && z == wz0 + 2) {
                            for (int wz = 6; wz < kSubDim; ++wz)
                                put_bits(g, sm, cx + dx, cy + dy, z, wz,
                                         kAllBits, ribMat);
                        }
                    } else {
                        clear_cell_and_page(g, sm, cx + dx, cy + dy, z);
                    }
                }
            }
            if (z == wz0) {
                CellType flMat = mats().dirty_concrete;
                if (role == kRoleLiftBunker || role == kRoleDispatchBunker)
                    flMat = mats().terrazzo;
                else if (role == kRoleFuelPumpRoom)
                    flMat = mats().asphalt;
                else if (role == kRoleWashSanitary)
                    flMat = mats().ceramic_tile;
                else if (role == kRoleDepotCanteen)
                    flMat = mats().slab_tan;
                else if (role == kRoleCrewBunk)
                    flMat = mats().lino;
                for (int dy = -inW; dy <= inW; ++dy) {
                    for (int dx = -inW; dx <= inW; ++dx) {
                        if (hasLiftCenter && dx >= -kFastShaftR &&
                            dx <= kFastShaftR && dy >= -kFastShaftR &&
                            dy <= kFastShaftR)
                            continue;
                        CellType cellFl = flMat;
                        if (hasLiftCenter &&
                            (dx == -inW || dx == inW || dy == -inW ||
                             dy == inW) &&
                            dx != 0 && dy != 0)
                            cellFl = mats().tread;
                        put_bits(g, sm, cx + dx, cy + dy, wz0 - 1, 7, kAllBits,
                                 cellFl);
                    }
                }
            }
        }

        for (int sy : {-halfW, halfW}) {
            for (int sx : {-halfW, halfW}) {
                fill_cell_clean(g, sm, cx + sx, cy + sy, z,
                                (z & 3) == 0 ? ribMat : coreMat);
            }
        }

        const bool isFloorSlabZ = (z == 2 || z == 12);
        if (isFloorSlabZ) {
            const CellType trimMat = z == 2 ? mats().terrazzo : mats().tread;
            for (int d = -inW; d <= inW; ++d) {
                fill_cell_clean(g, sm, cx + halfW, cy + d, z, coreMat);
                put_bits(g, sm, cx + halfW, cy + d, z, 7, kAllBits, trimMat);
                fill_cell_clean(g, sm, cx - halfW, cy + d, z, coreMat);
                put_bits(g, sm, cx - halfW, cy + d, z, 7, kAllBits, trimMat);
                fill_cell_clean(g, sm, cx + d, cy + halfW, z, coreMat);
                put_bits(g, sm, cx + d, cy + halfW, z, 7, kAllBits, trimMat);
                fill_cell_clean(g, sm, cx + d, cy - halfW, z, coreMat);
                put_bits(g, sm, cx + d, cy - halfW, z, 7, kAllBits, trimMat);
            }
            continue;
        }

        const bool inDoorZ = activeTier >= 0 &&
                             (z == kTierWalkZ[activeTier] ||
                              z == kTierWalkZ[activeTier] + 1);
        const bool isHermRole = activeTier >= 0 &&
                                (roles[activeTier] == kRoleLiftBunker ||
                                 roles[activeTier] == kRoleDispatchBunker);
        const bool isRepairRole = activeTier >= 0 &&
                                  roles[activeTier] == kRoleRepairDock;
        (void)glassWin;

        if (activeTier < 0) {
            const bool isBandZ = (z == 6 || z == 11 || z == 16 || z == 27);
            for (int d = -inW; d <= inW; ++d) {
                clear_cell_and_page(g, sm, cx + halfW, cy + d, z);
                clear_cell_and_page(g, sm, cx - halfW, cy + d, z);
                clear_cell_and_page(g, sm, cx + d, cy + halfW, z);
                clear_cell_and_page(g, sm, cx + d, cy - halfW, z);
                if (isBandZ) {
                    const CellType bandMat = (z & 3) == 0 ? ribMat : wallMat;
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
            continue;
        }

        const int wz0 = kTierWalkZ[activeTier];
        const bool useArch = hasLiftCenter || isHermRole;

        for (int d = -inW; d <= inW; ++d) {
            auto stamp_side = [&](int wx, int wy, int axis, bool hasDoor) {
                clear_cell_and_page(g, sm, wx, wy, z);
                if (hasDoor && d == 0 && inDoorZ) return;
                if (useArch) {
                    stamp_depot_arch_wall(g, sm, wx, wy, z, axis, wz0, d, inW);
                } else {
                    stamp_depot_open_portal(g, sm, wx, wy, z, axis, wz0, d, inW,
                                            hasDoor, isRepairRole);
                }
            };
            stamp_side(cx + halfW, cy + d, 0, eastDoor);
            stamp_side(cx - halfW, cy + d, 0, westDoor);
            stamp_side(cx + d, cy + halfW, 1, northDoor);
            stamp_side(cx + d, cy - halfW, 1, southDoor);
        }
    }
}

void stamp_freight_arteries(MacroGrid& g, SubField<CellType>& sm) {
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);

            for (int u = 5; u <= 27; ++u) {
                const int x = cx + u;
                put_bits(g, sm, x, cy - 1, 2, 7, kAllBits, mats().tread);
                put_bits(g, sm, x, cy, 2, 7, kAllBits, mats().asphalt);
                put_bits(g, sm, x, cy + 1, 2, 7, kAllBits, mats().asphalt);
                put_bits(g, sm, x, cy + 2, 2, 7, kAllBits, mats().tread);

                const bool branchOpen =
                    (u == 12 || u == 13 || u == 15 || u == 16);
                const bool beamSlot = (u == 10 || u == 16 || u == 22);
                const int wz = kTierWalkZ[1];
                const bool solidDeck = (u == 5 || u == 27 || beamSlot);
                stamp_gantry_cell(g, sm, x, cy, wz, solidDeck);
                stamp_gantry_cell(g, sm, x, cy + 1, wz, solidDeck);
                if (!branchOpen) {
                    stamp_industrial_rail(g, sm, x, cy, wz, kEdgeY0,
                                          kRailPostsY0);
                    stamp_industrial_rail(g, sm, x, cy + 1, wz, kEdgeY7,
                                          kRailPostsY7);
                }
                if (beamSlot) {
                    stamp_pendant_boom(g, sm, x, cy, 7, 12);
                    stamp_pendant_boom(g, sm, x, cy + 1, 18, 25);
                }
            }

            for (int v = 5; v <= 27; ++v) {
                const int y = cy + v;
                put_bits(g, sm, cx - 1, y, 2, 7, kAllBits, mats().tread);
                put_bits(g, sm, cx, y, 2, 7, kAllBits, mats().asphalt);
                put_bits(g, sm, cx + 1, y, 2, 7, kAllBits, mats().asphalt);
                put_bits(g, sm, cx + 2, y, 2, 7, kAllBits, mats().tread);

                const bool sideOpen =
                    (v == 15 || v == 16 || v == 19 || v == 20);
                const bool beamSlot = (v == 10 || v == 16 || v == 22);
                const int wz = kTierWalkZ[1];
                const bool solidDeck = (v == 5 || v == 27 || beamSlot);
                stamp_gantry_cell(g, sm, cx, y, wz, solidDeck);
                stamp_gantry_cell(g, sm, cx + 1, y, wz, solidDeck);
                if (!sideOpen) {
                    stamp_industrial_rail(g, sm, cx, y, wz, kEdgeX0,
                                          kRailPostsX0);
                    stamp_industrial_rail(g, sm, cx + 1, y, wz, kEdgeX7,
                                          kRailPostsX7);
                }
                if (beamSlot) {
                    stamp_pendant_boom(g, sm, cx, y, 7, 12);
                    stamp_pendant_boom(g, sm, cx + 1, y, 18, 25);
                }
            }
        }
    }
}

void stamp_freight_railcar_hull(MacroGrid& g, SubField<CellType>& sm, int ox,
                                int oy, int u0, int v0, int w, int d) {
    for (int z = 3; z <= 7; ++z) {
        const bool isBogie = (z == 3);
        const bool isRoof = (z == 7);
        for (int dv = 0; dv < d; ++dv) {
            for (int du = 0; du < w; ++du) {
                const int x = ox + u0 + du;
                const int y = oy + v0 + dv;
                if (isBogie) {
                    fill_cell_clean(g, sm, x, y, z, mats().rust);
                } else if (isRoof) {
                    fill_cell_clean(g, sm, x, y, z, mats().tread);
                } else if (z == 5 && (dv == 1 || dv == d - 2)) {
                    fill_cell_clean(g, sm, x, y, z, mats().shop_shutter);
                } else if (z == 5 && (dv == 0 || dv == d - 1)) {
                    fill_cell_clean(g, sm, x, y, z, mats().tin);
                    if (dv == 0) {
                        for (int wz = 2; wz <= 6; ++wz)
                            put_bits(g, sm, x, y, z, wz, kEdgeY0, mats().glass);
                    }
                    if (dv == d - 1) {
                        for (int wz = 2; wz <= 6; ++wz)
                            put_bits(g, sm, x, y, z, wz, kEdgeY7, mats().glass);
                    }
                } else {
                    fill_cell_clean(g, sm, x, y, z,
                                    z == 4 ? mats().factory_wall
                                           : mats().painted_concrete);
                }
            }
        }
    }
    for (int z = 8; z <= 19; ++z) {
        fill_cell_clean(g, sm, ox + u0, oy + v0 + 1, z,
                        (z & 3) == 0 ? mats().pipe_metal : mats().rust);
        fill_cell_clean(g, sm, ox + u0 + w - 1, oy + v0 + d - 2, z,
                        (z & 3) == 0 ? mats().pipe_metal : mats().rust);
    }
}

void stamp_overhead_cistern(MacroGrid& g, SubField<CellType>& sm, int ox,
                            int oy, int cu, int cv) {
    for (int dv = -1; dv <= 1; ++dv) {
        for (int du = -1; du <= 1; ++du) {
            const int x = ox + cu + du;
            const int y = oy + cv + dv;
            const bool corner = (du != 0 && dv != 0);
            const bool center = (du == 0 && dv == 0);

            if (corner) {
                for (int z = 2; z <= 21; ++z) {
                    fill_cell_clean(g, sm, x, y, z,
                                    (z & 3) == 0 ? mats().pipe_metal
                                                 : mats().rust);
                }
            } else if (center) {
                stamp_service_pit_cell(g, sm, x, y, false);
                clear_cell_and_page(g, sm, x, y, 3);
                clear_cell_and_page(g, sm, x, y, 4);
                fill_cell_clean(g, sm, x, y, 5, mats().tin);
                for (int z = 6; z <= 10; ++z)
                    clear_cell_and_page(g, sm, x, y, z);
                fill_cell_clean(g, sm, x, y, 11, mats().tread);
                for (int z = 12; z <= 23; ++z) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kConduit2x2,
                                 mats().pipe_metal);
                }
            } else {
                put_bits(g, sm, x, y, 2, 7, kAllBits, mats().tread);
                clear_cell_and_page(g, sm, x, y, 3);
                clear_cell_and_page(g, sm, x, y, 4);
                fill_cell_clean(g, sm, x, y, 5, mats().tin);
                const int axis = (du != 0) ? 0 : 1;
                for (int z = 6; z <= 10; ++z) {
                    clear_cell_and_page(g, sm, x, y, z);
                    stamp_thin_wall_cell(g, sm, x, y, z, axis,
                                         z == 8 ? mats().tin : mats().glass);
                }
                fill_cell_clean(g, sm, x, y, 11, mats().tin);
            }
        }
    }
}

void stamp_rail_repair_hall_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                                int oy) {
    for (int v = 5; v <= 27; ++v) {
        for (int u = 5; u <= 27; ++u) {
            const bool onCross = (u >= 14 && u <= 18) || (v >= 14 && v <= 18);
            const bool isPit =
                (u == 11 || u == 21) && (v >= 6 && v <= 26) &&
                !(v >= 14 && v <= 18);
            const bool isRailBeam =
                (u == 10 || u == 12 || u == 20 || u == 22) &&
                (v >= 6 && v <= 26) && !(v >= 14 && v <= 18);
            if (isPit) {
                const bool bridge = (v == 6 || v == 10 || v == 22 || v == 26);
                stamp_service_pit_cell(g, sm, ox + u, oy + v, bridge);
            } else if (isRailBeam) {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits, mats().tread);
            } else if (onCross) {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits,
                         mats().dirty_concrete);
            } else {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits, mats().asphalt);
            }
        }
    }

    stamp_freight_railcar_hull(g, sm, ox, oy, 12, 8, 2, 5);
    stamp_freight_railcar_hull(g, sm, ox, oy, 19, 8, 2, 5);
    stamp_freight_railcar_hull(g, sm, ox, oy, 12, 19, 2, 5);
    stamp_freight_railcar_hull(g, sm, ox, oy, 19, 19, 2, 5);

    stamp_overhead_cistern(g, sm, ox, oy, 8, 8);
    stamp_overhead_cistern(g, sm, ox, oy, 24, 8);
    stamp_overhead_cistern(g, sm, ox, oy, 8, 24);
    stamp_overhead_cistern(g, sm, ox, oy, 24, 24);

    for (int u = 8; u <= 24; ++u) {
        fill_cell_clean(g, sm, ox + u, oy + 14, 20, mats().rust);
        fill_cell_clean(g, sm, ox + u, oy + 17, 20, mats().rust);
    }
    for (int v = 14; v <= 17; ++v) {
        for (int u = 15; u <= 17; ++u) {
            fill_cell_clean(g, sm, ox + u, oy + v, 21, mats().tread);
        }
    }

    const int wz = kTierWalkZ[1];
    for (int v = 14; v <= 18; ++v) {
        for (int u = 14; u <= 18; ++u) {
            stamp_gantry_cell(g, sm, ox + u, oy + v, wz, true);
        }
    }
    for (int u = 2; u <= 13; ++u) {
        stamp_gantry_cell(g, sm, ox + u, oy + 15, wz, u >= 11);
        stamp_gantry_cell(g, sm, ox + u, oy + 16, wz, u >= 11);
        if (u != 10) {
            stamp_industrial_rail(g, sm, ox + u, oy + 15, wz, kEdgeY0,
                                  kRailPostsY0);
            stamp_industrial_rail(g, sm, ox + u, oy + 16, wz, kEdgeY7,
                                  kRailPostsY7);
        }
    }
    for (int u = 19; u <= 31; ++u) {
        stamp_gantry_cell(g, sm, ox + u, oy + 15, wz, u <= 21);
        stamp_gantry_cell(g, sm, ox + u, oy + 16, wz, u <= 21);
        if (u != 22) {
            stamp_industrial_rail(g, sm, ox + u, oy + 15, wz, kEdgeY0,
                                  kRailPostsY0);
            stamp_industrial_rail(g, sm, ox + u, oy + 16, wz, kEdgeY7,
                                  kRailPostsY7);
        }
    }
    for (int v = 2; v <= 13; ++v) {
        stamp_gantry_cell(g, sm, ox + 15, oy + v, wz, v >= 11);
        stamp_gantry_cell(g, sm, ox + 16, oy + v, wz, v >= 11);
        stamp_industrial_rail(g, sm, ox + 15, oy + v, wz, kEdgeX0, kRailPostsX0);
        stamp_industrial_rail(g, sm, ox + 16, oy + v, wz, kEdgeX7, kRailPostsX7);
    }
    for (int v = 19; v <= 31; ++v) {
        stamp_gantry_cell(g, sm, ox + 15, oy + v, wz, v <= 21);
        stamp_gantry_cell(g, sm, ox + 16, oy + v, wz, v <= 21);
        stamp_industrial_rail(g, sm, ox + 15, oy + v, wz, kEdgeX0, kRailPostsX0);
        stamp_industrial_rail(g, sm, ox + 16, oy + v, wz, kEdgeX7, kRailPostsX7);
    }

    for (int u : {10, 22}) {
        for (int v = 10; v <= 22; ++v) {
            if (v == 15 || v == 16) continue;
            stamp_gantry_cell(g, sm, ox + u, oy + v, wz, false);
            stamp_industrial_rail(g, sm, ox + u, oy + v, wz, kEdgeX0 | kEdgeX7,
                                  kRailPostsX0 | kRailPostsX7);
        }
        stamp_industrial_rail(g, sm, ox + u, oy + 10, wz, kEdgeY0,
                              kRailPostsY0);
        stamp_industrial_rail(g, sm, ox + u, oy + 22, wz, kEdgeY7,
                              kRailPostsY7);
    }

    for (int p : {10, 22}) {
        stamp_pendant_boom(g, sm, ox + p, oy + 15, 7, 12);
        stamp_pendant_boom(g, sm, ox + 15, oy + p, 7, 12);
        stamp_pendant_boom(g, sm, ox + p, oy + 16, 18, 24);
        stamp_pendant_boom(g, sm, ox + 16, oy + p, 18, 25);
    }
}

void stamp_switchback_yard_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                               int oy) {
    for (int v = 5; v <= 27; ++v) {
        for (int u = 5; u <= 27; ++u) {
            const bool isDrain =
                (u >= 16 && u <= 18) && (v >= 6 && v <= 11);
            const bool isCurb =
                (u == 15 || u == 19) && (v >= 6 && v <= 11);
            if (isDrain) {
                stamp_service_pit_cell(g, sm, ox + u, oy + v, v == 6 || v == 11);
            } else if (isCurb) {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits, mats().tread);
            } else if ((u >= 20 && v >= 18) || (v == 15 || v == 16)) {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits,
                         mats().dirty_concrete);
            } else {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits, mats().asphalt);
            }
        }
    }

    for (int u : {15, 19}) {
        for (int v : {6, 11}) {
            for (int z = 2; z <= 16; ++z)
                fill_cell_clean(g, sm, ox + u, oy + v, z,
                                (z & 3) == 0 ? mats().painted_concrete
                                             : mats().brick);
        }
    }

    for (int v = 6; v <= 11; ++v) {
        for (int u = 15; u <= 19; ++u) {
            const bool edge = (u == 15 || u == 19 || v == 6 || v == 11);
            const bool corner = (u == 15 || u == 19) && (v == 6 || v == 11);
            const bool divider = (u == 17 && v > 6 && v < 11);
            if (edge) {
                fill_cell_clean(g, sm, ox + u, oy + v, 12,
                                mats().painted_concrete);
                fill_cell_clean(g, sm, ox + u, oy + v, 16, mats().tin);
            } else if (divider) {
                fill_cell_clean(g, sm, ox + u, oy + v, 12, mats().tin);
                fill_cell_clean(g, sm, ox + u, oy + v, 16, mats().tin);
            } else {
                clear_cell_and_page(g, sm, ox + u, oy + v, 12);
                put_bits(g, sm, ox + u, oy + v, 12, 6, kAllBits, mats().glass);
                put_bits(g, sm, ox + u, oy + v, 12, 7, kAllBits, mats().glass);
                clear_cell_and_page(g, sm, ox + u, oy + v, 16);
                put_bits(g, sm, ox + u, oy + v, 16, 0, kAllBits, mats().tread);
            }
            for (int z = 13; z <= 15; ++z) {
                if (corner) {
                    fill_cell_clean(g, sm, ox + u, oy + v, z, mats().rust);
                } else if (divider) {
                    fill_cell_clean(g, sm, ox + u, oy + v, z, mats().tin);
                } else if (u == 15 || u == 19) {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                    stamp_thin_wall_cell(g, sm, ox + u, oy + v, z, 0,
                                         mats().glass);
                } else if (v == 6 || v == 11) {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                    stamp_thin_wall_cell(g, sm, ox + u, oy + v, z, 1,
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
                         mats().dirty_concrete);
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
                        th == topH ? mats().tread : mats().dirty_concrete;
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
                     mats().dirty_concrete);
            put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 7, kAllBits,
                     mats().terrazzo);
        }
    }

    for (int v = 2; v <= 13; ++v) {
        stamp_gantry_cell(g, sm, ox + 12, oy + v, topZ, v == 6 || v == 11);
        stamp_gantry_cell(g, sm, ox + 13, oy + v, topZ, v == 6 || v == 11);
        stamp_industrial_rail(g, sm, ox + 12, oy + v, topZ, kEdgeX0,
                              kRailPostsX0);
        stamp_industrial_rail(g, sm, ox + 13, oy + v, topZ, kEdgeX7,
                              kRailPostsX7);
    }
    for (int v = 18; v <= 31; ++v) {
        stamp_gantry_cell(g, sm, ox + 12, oy + v, topZ, v == 19 || v == 20);
        stamp_gantry_cell(g, sm, ox + 13, oy + v, topZ, v == 19 || v == 20);
        if (v != 19 && v != 20) {
            stamp_industrial_rail(g, sm, ox + 12, oy + v, topZ, kEdgeX0,
                                  kRailPostsX0);
            stamp_industrial_rail(g, sm, ox + 13, oy + v, topZ, kEdgeX7,
                                  kRailPostsX7);
        }
    }
    for (int u = 14; u <= 31; ++u) {
        stamp_gantry_cell(g, sm, ox + u, oy + 15, topZ, u == 17 || u == 24);
        stamp_gantry_cell(g, sm, ox + u, oy + 16, topZ, u == 17 || u == 24);
        stamp_industrial_rail(g, sm, ox + u, oy + 15, topZ, kEdgeY0,
                              kRailPostsY0);
        stamp_industrial_rail(g, sm, ox + u, oy + 16, topZ, kEdgeY7,
                              kRailPostsY7);
    }
    for (int u = 2; u <= 11; ++u) {
        stamp_gantry_cell(g, sm, ox + u, oy + 19, topZ, u == 6);
        stamp_gantry_cell(g, sm, ox + u, oy + 20, topZ, u == 6);
        stamp_industrial_rail(g, sm, ox + u, oy + 19, topZ, kEdgeY0,
                              kRailPostsY0);
        stamp_industrial_rail(g, sm, ox + u, oy + 20, topZ, kEdgeY7,
                              kRailPostsY7);
    }
    for (int u = 14; u <= 26; ++u) {
        stamp_gantry_cell(g, sm, ox + u, oy + 19, topZ, u >= 21);
        stamp_gantry_cell(g, sm, ox + u, oy + 20, topZ, u >= 21);
        if (u < 21) {
            stamp_industrial_rail(g, sm, ox + u, oy + 19, topZ, kEdgeY0,
                                  kRailPostsY0);
            stamp_industrial_rail(g, sm, ox + u, oy + 20, topZ, kEdgeY7,
                                  kRailPostsY7);
        }
    }

    for (int v : {10, 22}) {
        stamp_pendant_boom(g, sm, ox + 12, oy + v, 18, 25);
    }
    stamp_pendant_boom(g, sm, ox + 17, oy + 15, 7, 12);
    stamp_pendant_boom(g, sm, ox + 17, oy + 20, 7, 12);
    stamp_pendant_boom(g, sm, ox + 17, oy + 16, 18, 25);
}

void pour_depot_cisterns(World& world, const DepotPlan& plan) {

    const CellType cFuel = mats().fuel;
    const CellType cWater = mats().water;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const DepotBayPlan& bp = plan.bays[by][bx];

            if (bp.isRailHall) {
                struct CisternSeed {
                    int cu, cv;
                    bool isFuel;
                };
                const CisternSeed cisterns[4] = {
                    { 8,  8, true},
                    {24,  8, false},
                    { 8, 24, false},
                    {24, 24, true},
                };
                for (const CisternSeed& cs : cisterns) {
                    const CellType mat = cs.isFuel ? cFuel : cWater;
                    for (int z = 6; z <= 10; ++z) {
                        fill_liquid_cell(world, ox + cs.cu, oy + cs.cv, z, mat);
                    }
                }
            } else {
                const CellType leftMat = bp.fuelSide == 0 ? cFuel : cWater;
                const CellType rightMat = bp.fuelSide == 0 ? cWater : cFuel;
                for (int z = 13; z <= 14; ++z) {
                    for (int v = 7; v <= 10; ++v) {
                        fill_liquid_cell(world, ox + 16, oy + v, z, leftMat);
                        fill_liquid_cell(world, ox + 18, oy + v, z, rightMat);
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
        case kRoleLiftBunker:
            decl[kVerbShelter] = 18;
            decl[kVerbStore] = 10;
            break;
        case kRoleRepairDock:
            decl[kVerbStore] = 18;
            decl[kVerbSocial] = 8;
            break;
        case kRoleFuelPumpRoom:
            decl[kVerbShelter] = 14;
            decl[kVerbStore] = 14;
            break;
        case kRoleWashSanitary:
            decl[kVerbDrink] = 18;
            decl[kVerbToilet] = 20;
            break;
        case kRoleDispatchBunker:
            decl[kVerbShelter] = 14;
            decl[kVerbSocial] = 14;
            decl[kVerbStore] = 12;
            break;
        case kRoleDepotCanteen:
            decl[kVerbEat] = 18;
            decl[kVerbDrink] = 14;
            decl[kVerbSocial] = 12;
            break;
        case kRoleCrewBunk:
            decl[kVerbSleep] = 22;
            decl[kVerbSocial] = 10;
            break;
        default:
            decl[kVerbStore] = 10;
            break;
    }
}

bool role_is_hermetic(std::uint8_t role) {
    return role == kRoleLiftBunker || role == kRoleFuelPumpRoom ||
           role == kRoleDispatchBunker;
}

}

void depot_declare_rules(World& world, int, const FloorSpec&, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kDepotGravity;
}

void depot_apply_rules(World& world, int number, const FloorSpec&,
                       std::uint32_t seed) {
    DepotPlan plan;
    build_depot_plan(plan, seed, number);
    pour_depot_cisterns(world, plan);
}

void generate_depot_floor(World& world, int number, const FloorSpec&,
                          std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();

    DepotPlan plan;
    build_depot_plan(plan, seed, number);

    sm.reserve_pages(240000);
    stamp_base_strata(g, sm);
    stamp_brick_barrel_vault(g, sm);

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            stamp_depot_tower(g, sm, cx, cy, kTowerHalf,
                              is_lift_tower(nx, ny), true, true, true, true,
                              !is_lift_tower(nx, ny), plan.towerRole[ny][nx]);
        }
    }

    stamp_freight_arteries(g, sm);

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const DepotBayPlan& bp = plan.bays[by][bx];
            if (bp.isRailHall) {
                stamp_rail_repair_hall_bay(g, sm, ox, oy);
            } else {
                stamp_switchback_yard_bay(g, sm, ox, oy);
                stamp_depot_tower(g, sm, ox + 23, oy + 24, 3, false, false,
                                  false, false, true, true, bp.annexRole);
            }
        }
    }
}

std::uint32_t depot_doorways(int number, std::uint32_t seed,
                             std::vector<Doorway>& out) {
    DepotPlan plan;
    build_depot_plan(plan, seed, number);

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
            if (plan.bays[by][bx].isRailHall) continue;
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

std::uint32_t depot_rooms(int number, std::uint32_t seed, FloorRooms& out,
                          const FloorSpec* spec) {
    DepotPlan plan;
    build_depot_plan(plan, seed, number);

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

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const DepotBayPlan& bp = plan.bays[by][bx];
            if (bp.isRailHall) continue;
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
        }
    }
    return n;
}

}
