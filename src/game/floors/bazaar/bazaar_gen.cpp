#include "game/floors/bazaar/bazaar.h"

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

struct BazMats {
    CellType asbestos_slate;
    CellType asphalt;
    CellType brick;
    CellType burlap;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_steel;
    CellType glass;
    CellType lino;
    CellType neon_tube;
    CellType painted_concrete;
    CellType painted_wood;
    CellType parquet;
    CellType pipe_metal;
    CellType plaster;
    CellType rust;
    CellType shop_shutter;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType wallpaper;
    CellType water;
    CellType wood;
};

const BazMats& baz_mats() {
    static const BazMats m{
        material_row("asbestos_slate"),
        material_row("asphalt"),
        material_row("brick"),
        material_row("burlap"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_steel"),
        material_row("glass"),
        material_row("lino"),
        material_row("neon_tube"),
        material_row("painted_concrete"),
        material_row("painted_wood"),
        material_row("parquet"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("rust"),
        material_row("shop_shutter"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("wallpaper"),
        material_row("water"),
        material_row("wood")};
    return m;
}

inline constexpr int kBazDim = kMacroDim;
inline constexpr int kBazTierCount = 2;
inline constexpr int kBazTierWalkZ[kBazTierCount] = {3, 12};
inline constexpr int kBazRoomH = 3;
inline constexpr int kBazVaultCeilZ = 24;
inline constexpr int kBazRoofTopZ = 27;
inline constexpr int kBazLiftHalf = 6;
inline constexpr int kBazTowerHalf = 4;

inline constexpr std::uint64_t kBazAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kBazWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kBazWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kBazEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kBazEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kBazEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kBazEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kBazPostsY0 = 0x0000000000000099ull;
inline constexpr std::uint64_t kBazPostsY7 = 0x9900000000000000ull;
inline constexpr std::uint64_t kBazPostsX0 = 0x0100000101000001ull;
inline constexpr std::uint64_t kBazPostsX7 = 0x8000008080000080ull;
inline constexpr std::uint64_t kBazFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kBazRod2x2 = 0x0000001818000000ull;

inline constexpr int kBazStepH[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    4, 4, 5, 5, 6, 6, 7, 8,
    9, 9, 10, 10, 11, 11, 12, 12,
    13, 13, 14, 14, 15, 16, 17, 17,
};

inline std::uint8_t baz_w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask baz_wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kBazWallX34 : kBazWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

inline bool baz_is_lift_tower(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

inline int baz_tower_half(int nx, int ny) {
    return baz_is_lift_tower(nx, ny) ? kBazLiftHalf : kBazTowerHalf;
}

enum : std::uint8_t {
    kBazRoleLiftPassage = 0,
    kBazRolePawnShop = 1,
    kBazRoleMarketCanteen = 2,
    kBazRoleWashHouse = 3,
    kBazRoleCommandantBunker = 4,
    kBazRoleMerchantQuarters = 5,
    kBazRoleBackStorage = 6,
};

struct BazBayPlan {
    bool isMarketStalls = false;
    std::uint8_t variant = 0;
    std::int8_t stallU[4] = {};
    std::int8_t stallV[4] = {};
    std::uint8_t stallRoofZ[4] = {};
    bool stallDoorEast[4] = {};
    std::uint8_t annexRole[kBazTierCount] = {};
};

struct BazPlan {
    std::uint32_t salt = 0;
    std::uint8_t towerRole[kLatticeDim][kLatticeDim][kBazTierCount] = {};
    BazBayPlan bays[kLatticeDim][kLatticeDim];
};

void baz_build_plan(BazPlan& p, std::uint32_t seed, int number) {
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0xBA2AA120u);
    if (p.salt == 0u) p.salt = 0xBA2AA120u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const bool lift = baz_is_lift_tower(nx, ny);
            for (int t = 0; t < kBazTierCount; ++t) {
                if (lift) {
                    p.towerRole[ny][nx][t] = kBazRoleLiftPassage;
                    continue;
                }
                const std::uint32_t h = hash_u32(
                    p.salt ^
                    static_cast<std::uint32_t>((ny * 37 + nx * 17 + t * 53) *
                                               2654435761u));
                const int slot = (nx + ny + static_cast<int>(h & 3u)) % 3;
                if (t == 0) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kBazRolePawnShop
                        : (slot == 1 ? kBazRoleMarketCanteen
                                     : kBazRoleWashHouse);
                } else {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kBazRoleCommandantBunker
                        : (slot == 1 ? kBazRoleMerchantQuarters
                                     : kBazRoleBackStorage);
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            BazBayPlan& bp = p.bays[by][bx];
            const std::uint32_t h = hash_u32(
                p.salt ^ 0x62A7E193u ^
                static_cast<std::uint32_t>((by * 29 + bx * 13) * 0x85EBCA6Bu));
            bp.isMarketStalls = ((bx + by) & 1) == 0;
            bp.variant = static_cast<std::uint8_t>((h >> 2) & 7u);
            static constexpr std::int8_t kBaseU[4] = {10, 22, 10, 22};
            static constexpr std::int8_t kBaseV[4] = {10, 10, 22, 22};
            for (int i = 0; i < 4; ++i) {
                const std::uint32_t sh = hash_u32(
                    h ^ (static_cast<std::uint32_t>(i + 1) * 0x9E3779B9u));
                const bool westCol = (i == 0 || i == 2);
                const bool southRow = (i < 2);
                const int du = westCol ? -static_cast<int>(sh % 2u)
                                       : static_cast<int>(sh % 2u);
                const int dv = southRow ? -static_cast<int>((sh >> 4) % 2u)
                                        : static_cast<int>((sh >> 4) % 2u);
                bp.stallU[i] = static_cast<std::int8_t>(kBaseU[i] + du);
                bp.stallV[i] = static_cast<std::int8_t>(kBaseV[i] + dv);
                bp.stallRoofZ[i] = static_cast<std::uint8_t>(6 + ((sh >> 8) % 2u));
                bp.stallDoorEast[i] = westCol;
            }
            for (int t = 0; t < kBazTierCount; ++t) {
                const std::uint32_t rh =
                    hash_u32(h ^ (static_cast<std::uint32_t>(t) * 0x27220A95u));
                if (t == 0) {
                    bp.annexRole[t] = (rh & 1u) == 0u
                        ? kBazRoleBackStorage
                        : kBazRoleCommandantBunker;
                } else {
                    bp.annexRole[t] = (rh & 1u) == 0u
                        ? kBazRoleCommandantBunker
                        : kBazRoleMerchantQuarters;
                }
            }
        }
    }
}

void baz_stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kBazWallX34 : kBazWallY34;
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, mat);
}

void baz_stamp_dado_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z, int axis, CellType lowMat, CellType highMat) {
    const std::uint64_t pat = axis == 0 ? kBazWallX34 : kBazWallY34;
    for (int wz = 0; wz < 4; ++wz) put_bits(g, sm, x, y, z, wz, pat, lowMat);
    for (int wz = 4; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, highMat);
}

void baz_stamp_showcase_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                             int z, int axis, bool withNeonFrieze,
                             CellType frameMat) {
    const std::uint64_t pat = axis == 0 ? kBazWallX34 : kBazWallY34;
    for (int wz = 0; wz < 6; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, baz_mats().glass);
    if (withNeonFrieze) {
        put_bits(g, sm, x, y, z, 6, pat, baz_mats().neon_tube);
        put_bits(g, sm, x, y, z, 7, pat, frameMat);
    } else {
        put_bits(g, sm, x, y, z, 6, pat, frameMat);
        put_bits(g, sm, x, y, z, 7, pat, frameMat);
    }
}

void baz_stamp_neon_fascia(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int z, int axis, CellType baseMat) {
    const std::uint64_t pat = axis == 0 ? kBazWallX34 : kBazWallY34;
    for (int wz = 0; wz < 3; ++wz) put_bits(g, sm, x, y, z, wz, pat, baseMat);
    put_bits(g, sm, x, y, z, 3, pat, baz_mats().neon_tube);
    put_bits(g, sm, x, y, z, 4, pat, baz_mats().neon_tube);
    for (int wz = 5; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, baseMat);
}

void baz_stamp_mezzanine_deck(MacroGrid& g, SubField<CellType>& sm, int x,
                              int y, int walkZ) {
    const int fz = walkZ - 1;
    put_bits(g, sm, x, y, fz, 5, kBazAllBits, baz_mats().concrete);
    put_bits(g, sm, x, y, fz, 6, kBazAllBits, baz_mats().painted_wood);
    put_bits(g, sm, x, y, fz, 7, kBazAllBits, baz_mats().wood);
}

void baz_stamp_market_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int walkZ, std::uint64_t edgeBits,
                           std::uint64_t postBits) {
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, baz_mats().brick);
    put_bits(g, sm, x, y, walkZ, 1, postBits, baz_mats().painted_wood);
    put_bits(g, sm, x, y, walkZ, 2, postBits, baz_mats().painted_wood);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, baz_mats().wood);
}

void baz_stamp_pendant_boom(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                            int lampBaseZ, int topAnchorZ) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampBaseZ, wz, kBazFixture4x4, baz_mats().tin);
    for (int z = lampBaseZ + 1; z < topAnchorZ; ++z) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kBazRod2x2, baz_mats().pipe_metal);
    }
}

void baz_pour_liquid_layers(World& world, int x, int y, int z, int szLo,
                            int szHi, CellType mat) {
    for (int sz = szLo; sz <= szHi; ++sz) {
        for (int sy = 0; sy < kSubDim; ++sy) {
            for (int sx = 0; sx < kSubDim; ++sx) {
                put_atom(world, x, y, z, sx, sy, sz, mat);
            }
        }
    }
}

bool baz_in_drain_channel(const BazPlan& plan, int x, int y) {
    const int bx = lattice_axis_of(x);
    const int by = lattice_axis_of(y);
    const int ox = lattice_coord(bx);
    const int oy = lattice_coord(by);
    int u = wrap_delta(ox, x, kBazDim);
    int v = wrap_delta(oy, y, kBazDim);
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
    if (plan.bays[qby][qbx].isMarketStalls) return false;
    return (u >= 19 && u <= 21) && (v >= 9 && v <= 10);
}

void baz_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm,
                           const BazPlan& plan) {
    const CellType conc = baz_mats().concrete;
    const CellType ter = baz_mats().terrazzo;
    const CellType asph = baz_mats().asphalt;
    const CellType ctile = baz_mats().ceramic_tile;

    for (int z = 0; z <= 1; ++z) {
        for (int y = 0; y < kBazDim; ++y)
            for (int x = 0; x < kBazDim; ++x) put_cell(g, sm, x, y, z, conc);
    }
    for (int y = 0; y < kBazDim; ++y) {
        for (int x = 0; x < kBazDim; ++x) {
            if (baz_in_drain_channel(plan, x, y)) {
                for (int wz = 0; wz <= 4; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kBazAllBits, conc);
                put_bits(g, sm, x, y, 2, 5, kBazAllBits, ctile);
            } else {
                const bool band = ((x & 3) == 0) || ((y & 3) == 0);
                for (int wz = 0; wz < 7; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kBazAllBits, conc);
                put_bits(g, sm, x, y, 2, 7, kBazAllBits, band ? ter : asph);
            }
        }
    }
    for (int z = kBazVaultCeilZ; z <= kBazRoofTopZ; ++z) {
        for (int y = 0; y < kBazDim; ++y)
            for (int x = 0; x < kBazDim; ++x) put_cell(g, sm, x, y, z, conc);
    }
}

void baz_stamp_market_vault(MacroGrid& g, SubField<CellType>& sm) {
    const CellType brick = baz_mats().brick;
    const CellType dconc = baz_mats().dirty_concrete;
    const CellType pconc = baz_mats().painted_concrete;
    const CellType rust = baz_mats().rust;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            for (int v = 7; v <= 25; ++v) {
                const bool isArch =
                    (v == 8 || v == 12 || v == 16 || v == 20 || v == 24);
                for (int u = 7; u <= 25; ++u) {
                    const int du = u - 16;
                    const int adu = du < 0 ? -du : du;
                    const int botZ = adu >= 8 ? 21 : (adu >= 5 ? 22 : 23);
                    const int lowZ = isArch ? (botZ - 1) : botZ;
                    for (int z = lowZ; z < kBazVaultCeilZ; ++z) {
                        const CellType mat =
                            (isArch && z == lowZ) ? brick : pconc;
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
            const int u0 = baz_tower_half(nx, ny) + 1;
            const int u1 = kLatticeSpacing -
                           baz_tower_half((nx + 1) & (kLatticeDim - 1), ny) - 1;
            for (int u = u0; u <= u1; ++u) {
                const bool isRib = (u == 10 || u == 16 || u == 22);
                for (int dy = -1; dy <= 2; ++dy) {
                    const int lowZ =
                        (dy == -1 || dy == 2) ? 21 : (isRib ? 22 : 23);
                    for (int z = lowZ; z < kBazVaultCeilZ; ++z) {
                        put_cell(g, sm, cx + u, cy + dy, z,
                                 (isRib && z == lowZ) ? rust : dconc);
                    }
                }
            }
            const int v0 = baz_tower_half(nx, ny) + 1;
            const int v1 = kLatticeSpacing -
                           baz_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) - 1;
            for (int v = v0; v <= v1; ++v) {
                const bool isRib = (v == 10 || v == 16 || v == 22);
                for (int dx = -1; dx <= 2; ++dx) {
                    const int lowZ =
                        (dx == -1 || dx == 2) ? 21 : (isRib ? 22 : 23);
                    for (int z = lowZ; z < kBazVaultCeilZ; ++z) {
                        put_cell(g, sm, cx + dx, cy + v, z,
                                 (isRib && z == lowZ) ? rust : dconc);
                    }
                }
            }
        }
    }
}

void baz_stamp_lift_passage(MacroGrid& g, SubField<CellType>& sm, int cx,
                            int cy) {
    const int hw = kBazLiftHalf;
    const int inW = hw - 1;
    const CellType conc = baz_mats().concrete;
    const CellType brick = baz_mats().brick;
    const CellType ter = baz_mats().terrazzo;
    const CellType ctile = baz_mats().ceramic_tile;
    const CellType dsteel = baz_mats().door_steel;
    const CellType plaster = baz_mats().plaster;
    const CellType wood = baz_mats().wood;

    for (int z = 2; z < kBazVaultCeilZ; ++z) {
        for (int sy : {-hw, hw}) {
            for (int sx : {-hw, hw}) {
                put_cell(g, sm, cx + sx, cy + sy, z,
                         (z & 3) == 0 ? ter : brick);
            }
        }
    }

    for (int dy = -inW; dy <= inW; ++dy) {
        for (int dx = -inW; dx <= inW; ++dx) {
            if (dx >= -kFastShaftR && dx <= kFastShaftR &&
                dy >= -kFastShaftR && dy <= kFastShaftR) {
                continue;
            }
            const bool cross = (dx >= -2 && dx <= 2) || (dy >= -2 && dy <= 2);
            const bool rim =
                (dx == -inW || dx == inW || dy == -inW || dy == inW);
            put_bits(g, sm, cx + dx, cy + dy, 2, 7, kBazAllBits,
                     cross ? ter : (rim ? brick : ctile));

            for (int wz = 0; wz < 6; ++wz)
                put_bits(g, sm, cx + dx, cy + dy, 11, wz, kBazAllBits, conc);
            put_bits(g, sm, cx + dx, cy + dy, 11, 6, kBazAllBits, plaster);
            put_bits(g, sm, cx + dx, cy + dy, 11, 7, kBazAllBits,
                     cross ? ter : wood);

            put_bits(g, sm, cx + dx, cy + dy, 15, 0, kBazAllBits, plaster);
            for (int wz = 1; wz < kSubDim; ++wz)
                put_bits(g, sm, cx + dx, cy + dy, 15, wz, kBazAllBits, conc);
        }
    }

    for (int sy : {-3, 3}) {
        for (int sx : {-3, 3}) {
            for (int z = 10; z <= 14; ++z) {
                put_cell(g, sm, cx + sx, cy + sy, z, z == 10 || z == 12 ? ter : brick);
            }
        }
    }

    for (int d : {-2, -1, 0, 1, 2}) {
        put_cell(g, sm, cx + d, cy + 3, 10, brick);
        put_cell(g, sm, cx + d, cy - 3, 10, brick);
        put_cell(g, sm, cx + 3, cy + d, 10, brick);
        put_cell(g, sm, cx - 3, cy + d, 10, brick);
    }

    baz_stamp_pendant_boom(g, sm, cx + 3, cy, 7, 11);
    baz_stamp_pendant_boom(g, sm, cx - 3, cy, 7, 11);
    baz_stamp_pendant_boom(g, sm, cx, cy + 3, 7, 11);
    baz_stamp_pendant_boom(g, sm, cx, cy - 3, 7, 11);
    baz_stamp_pendant_boom(g, sm, cx + 4, cy + 4, 7, 11);
    baz_stamp_pendant_boom(g, sm, cx - 4, cy - 4, 7, 11);
    baz_stamp_pendant_boom(g, sm, cx + 4, cy - 4, 7, 11);
    baz_stamp_pendant_boom(g, sm, cx - 4, cy + 4, 7, 11);

    for (int t = 0; t < kBazTierCount; ++t) {
        const int fz = kBazTierWalkZ[t] - 1;
        put_bits(g, sm, cx + hw, cy, fz, 5, kBazAllBits, conc);
        put_bits(g, sm, cx + hw, cy, fz, 6, kBazAllBits, conc);
        put_bits(g, sm, cx + hw, cy, fz, 7, kBazAllBits, ter);
        put_bits(g, sm, cx - hw, cy, fz, 5, kBazAllBits, conc);
        put_bits(g, sm, cx - hw, cy, fz, 6, kBazAllBits, conc);
        put_bits(g, sm, cx - hw, cy, fz, 7, kBazAllBits, ter);
        put_bits(g, sm, cx, cy + hw, fz, 5, kBazAllBits, conc);
        put_bits(g, sm, cx, cy + hw, fz, 6, kBazAllBits, conc);
        put_bits(g, sm, cx, cy + hw, fz, 7, kBazAllBits, ter);
        put_bits(g, sm, cx, cy - hw, fz, 5, kBazAllBits, conc);
        put_bits(g, sm, cx, cy - hw, fz, 6, kBazAllBits, conc);
        put_bits(g, sm, cx, cy - hw, fz, 7, kBazAllBits, ter);
    }

    for (int z = 3; z <= 10; ++z) {
        const bool isDoorZ = (z == 3 || z == 4);
        const bool isLintelZ = (z == 5);
        const bool isNeonZ = (z == 6);
        const bool isClerestoryZ = (z >= 7 && z <= 9);

        for (int d = -inW; d <= inW; ++d) {
            const bool isArcadeSpan = (d >= -2 && d <= 2);
            const bool isGlassSpan = (d >= -4 && d <= -3) || (d >= 3 && d <= 4);

            auto stamp_low = [&](int wx, int wy, int axis) {
                if (isArcadeSpan && isDoorZ) {
                    return;
                } else if (d == 0 && isLintelZ) {
                    baz_stamp_thin_wall(g, sm, wx, wy, z, axis, dsteel);
                } else if (isArcadeSpan && isLintelZ) {
                    baz_stamp_neon_fascia(g, sm, wx, wy, z, axis, brick);
                } else if (isNeonZ && (isGlassSpan || isArcadeSpan)) {
                    baz_stamp_neon_fascia(g, sm, wx, wy, z, axis, brick);
                } else if (isNeonZ) {
                    baz_stamp_thin_wall(g, sm, wx, wy, z, axis, brick);
                } else if (isClerestoryZ && isGlassSpan) {
                    baz_stamp_showcase_wall(g, sm, wx, wy, z, axis, false,
                                            brick);
                } else if (z == 3 && isGlassSpan) {
                    baz_stamp_dado_wall(g, sm, wx, wy, z, axis, ctile, brick);
                } else if ((z == 4 || z == 5) && isGlassSpan) {
                    baz_stamp_showcase_wall(g, sm, wx, wy, z, axis, z == 5,
                                            brick);
                } else if (z == 3) {
                    baz_stamp_dado_wall(g, sm, wx, wy, z, axis, ter, brick);
                } else {
                    baz_stamp_thin_wall(g, sm, wx, wy, z, axis, brick);
                }
            };

            stamp_low(cx + hw, cy + d, 0);
            stamp_low(cx - hw, cy + d, 0);
            stamp_low(cx + d, cy + hw, 1);
            stamp_low(cx + d, cy - hw, 1);
        }
    }

    for (int d = -inW; d <= inW; ++d) {
        if (d == 0) continue;
        baz_stamp_thin_wall(g, sm, cx + hw, cy + d, 11, 0, conc);
        baz_stamp_thin_wall(g, sm, cx - hw, cy + d, 11, 0, conc);
        baz_stamp_thin_wall(g, sm, cx + d, cy + hw, 11, 1, conc);
        baz_stamp_thin_wall(g, sm, cx + d, cy - hw, 11, 1, conc);
    }

    for (int z = 12; z <= 15; ++z) {
        const bool isDoorZ = (z == 12 || z == 13);
        const bool isLintelZ = (z == 14);
        const bool isCeilSlab = (z == 15);

        for (int d = -inW; d <= inW; ++d) {
            const bool isGlassSpan =
                (d >= -4 && d <= -2) || (d >= 2 && d <= 4);

            auto stamp_hi = [&](int wx, int wy, int axis) {
                if (isCeilSlab) {
                    baz_stamp_thin_wall(g, sm, wx, wy, z, axis, conc);
                } else if (d == 0 && isDoorZ) {
                    return;
                } else if (d == 0 && isLintelZ) {
                    baz_stamp_thin_wall(g, sm, wx, wy, z, axis, dsteel);
                } else if (z == 12) {
                    baz_stamp_dado_wall(g, sm, wx, wy, z, axis, ter, brick);
                } else if (isGlassSpan) {
                    baz_stamp_showcase_wall(g, sm, wx, wy, z, axis, z == 14,
                                            brick);
                } else {
                    baz_stamp_thin_wall(g, sm, wx, wy, z, axis, brick);
                }
            };

            stamp_hi(cx + hw, cy + d, 0);
            stamp_hi(cx - hw, cy + d, 0);
            stamp_hi(cx + d, cy + hw, 1);
            stamp_hi(cx + d, cy - hw, 1);
        }
    }

    for (int z = 16; z < kBazVaultCeilZ; ++z) {
        for (int d = -inW; d <= inW; ++d) {
            const bool isNeonBand =
                (z == 16) && ((d >= -3 && d <= -1) || (d >= 1 && d <= 3));
            if (isNeonBand) {
                baz_stamp_neon_fascia(g, sm, cx + hw, cy + d, z, 0, brick);
                baz_stamp_neon_fascia(g, sm, cx - hw, cy + d, z, 0, brick);
                baz_stamp_neon_fascia(g, sm, cx + d, cy + hw, z, 1, brick);
                baz_stamp_neon_fascia(g, sm, cx + d, cy - hw, z, 1, brick);
            } else {
                const CellType fascia =
                    (z & 3) == 0 ? ter : baz_mats().painted_concrete;
                baz_stamp_thin_wall(g, sm, cx + hw, cy + d, z, 0, fascia);
                baz_stamp_thin_wall(g, sm, cx - hw, cy + d, z, 0, fascia);
                baz_stamp_thin_wall(g, sm, cx + d, cy + hw, z, 1, fascia);
                baz_stamp_thin_wall(g, sm, cx + d, cy - hw, z, 1, fascia);
            }
        }
    }
}

void baz_stamp_trade_tower(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                           int halfW, bool eastDoor, bool westDoor,
                           bool northDoor, bool southDoor,
                           const std::uint8_t (&roles)[kBazTierCount]) {
    const int inW = halfW - 1;
    const CellType conc = baz_mats().concrete;
    const CellType brick = baz_mats().brick;
    const CellType ter = baz_mats().terrazzo;
    const CellType dsteel = baz_mats().door_steel;

    for (int t = 0; t < kBazTierCount; ++t) {
        const int wz0 = kBazTierWalkZ[t];
        const int fz = wz0 - 1;
        const int ceilZ = wz0 + kBazRoomH;
        const std::uint8_t role = roles[t];
        const bool isHerm =
            (role == kBazRoleCommandantBunker || role == kBazRoleBackStorage);

        CellType flMat = ter;
        if (role == kBazRoleMerchantQuarters)
            flMat = baz_mats().parquet;
        else if (role == kBazRoleMarketCanteen)
            flMat = baz_mats().lino;
        else if (role == kBazRoleWashHouse)
            flMat = baz_mats().ceramic_tile;
        else if (role == kBazRoleBackStorage)
            flMat = baz_mats().dirty_concrete;

        CellType wallSkin = brick;
        if (role == kBazRoleMerchantQuarters)
            wallSkin = baz_mats().wallpaper;
        else if (role == kBazRoleMarketCanteen)
            wallSkin = baz_mats().plaster;
        else if (role == kBazRoleWashHouse)
            wallSkin = baz_mats().ceramic_tile;
        else if (role == kBazRoleCommandantBunker)
            wallSkin = baz_mats().painted_concrete;

        for (int dy = -inW; dy <= inW; ++dy) {
            for (int dx = -inW; dx <= inW; ++dx) {
                if (t == 1) {
                    for (int wz = 0; wz < 7; ++wz)
                        put_bits(g, sm, cx + dx, cy + dy, fz, wz, kBazAllBits,
                                 conc);
                }
                put_bits(g, sm, cx + dx, cy + dy, fz, 7, kBazAllBits, flMat);
                put_bits(g, sm, cx + dx, cy + dy, ceilZ, 0, kBazAllBits,
                         baz_mats().plaster);
                for (int wz = 1; wz < kSubDim; ++wz)
                    put_bits(g, sm, cx + dx, cy + dy, ceilZ, wz, kBazAllBits,
                             conc);
            }
        }

        if (eastDoor) {
            put_bits(g, sm, cx + halfW, cy, fz, 6, kBazAllBits, conc);
            put_bits(g, sm, cx + halfW, cy, fz, 7, kBazAllBits, ter);
        }
        if (westDoor) {
            put_bits(g, sm, cx - halfW, cy, fz, 6, kBazAllBits, conc);
            put_bits(g, sm, cx - halfW, cy, fz, 7, kBazAllBits, ter);
        }
        if (northDoor) {
            put_bits(g, sm, cx, cy + halfW, fz, 6, kBazAllBits, conc);
            put_bits(g, sm, cx, cy + halfW, fz, 7, kBazAllBits, ter);
        }
        if (southDoor) {
            put_bits(g, sm, cx, cy - halfW, fz, 6, kBazAllBits, conc);
            put_bits(g, sm, cx, cy - halfW, fz, 7, kBazAllBits, ter);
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
                        baz_stamp_thin_wall(g, sm, wx, wy, z, axis, conc);
                    } else if (hasDoor && d == 0 && isDoorZ) {
                        return;
                    } else if (hasDoor && d == 0 && isLintelZ) {
                        baz_stamp_thin_wall(g, sm, wx, wy, z, axis, dsteel);
                    } else if (isRibbonWin && !isHerm) {
                        baz_stamp_showcase_wall(g, sm, wx, wy, z, axis, false,
                                                brick);
                    } else if (isRibbonWin && isHerm) {
                        baz_stamp_thin_wall(g, sm, wx, wy, z, axis,
                                            baz_mats().shop_shutter);
                    } else if (z == wz0) {
                        baz_stamp_dado_wall(g, sm, wx, wy, z, axis, brick,
                                            wallSkin);
                    } else {
                        baz_stamp_thin_wall(g, sm, wx, wy, z, axis, wallSkin);
                    }
                };

                stamp_side(cx + halfW, cy + d, 0, eastDoor);
                stamp_side(cx - halfW, cy + d, 0, westDoor);
                stamp_side(cx + d, cy + halfW, 1, northDoor);
                stamp_side(cx + d, cy - halfW, 1, southDoor);
            }
        }
    }

    for (int z = 2; z < kBazVaultCeilZ; ++z) {
        for (int sy : {-halfW, halfW}) {
            for (int sx : {-halfW, halfW}) {
                put_cell(g, sm, cx + sx, cy + sy, z,
                         (z & 3) == 0 ? ter : brick);
            }
        }
        if ((z >= 7 && z <= 10) || z >= 16) {
            const CellType band = (z & 3) == 0 ? ter : brick;
            for (int d = -inW; d <= inW; ++d) {
                baz_stamp_thin_wall(g, sm, cx + halfW, cy + d, z, 0, band);
                baz_stamp_thin_wall(g, sm, cx - halfW, cy + d, z, 0, band);
                baz_stamp_thin_wall(g, sm, cx + d, cy + halfW, z, 1, band);
                baz_stamp_thin_wall(g, sm, cx + d, cy - halfW, z, 1, band);
            }
        }
    }
}

void baz_stamp_arteries(MacroGrid& g, SubField<CellType>& sm) {
    const int wz1 = kBazTierWalkZ[1];
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int u0 = baz_tower_half(nx, ny) + 1;
            const int u1 = kLatticeSpacing -
                           baz_tower_half((nx + 1) & (kLatticeDim - 1), ny) - 1;
            for (int u = u0; u <= u1; ++u) {
                const int x = cx + u;
                put_bits(g, sm, x, cy - 1, 2, 7, kBazAllBits, baz_mats().brick);
                put_bits(g, sm, x, cy, 2, 7, kBazAllBits, baz_mats().terrazzo);
                put_bits(g, sm, x, cy + 1, 2, 7, kBazAllBits,
                         baz_mats().terrazzo);
                put_bits(g, sm, x, cy + 2, 2, 7, kBazAllBits, baz_mats().brick);

                baz_stamp_mezzanine_deck(g, sm, x, cy, wz1);
                baz_stamp_mezzanine_deck(g, sm, x, cy + 1, wz1);
                const bool branchOpen = (u == 15 || u == 16);
                if (!branchOpen) {
                    baz_stamp_market_rail(g, sm, x, cy, wz1, kBazEdgeY0,
                                          kBazPostsY0);
                    baz_stamp_market_rail(g, sm, x, cy + 1, wz1, kBazEdgeY7,
                                          kBazPostsY7);
                }
                if (u == 10 || u == 16 || u == 22) {
                    baz_stamp_pendant_boom(g, sm, x, cy, 7, 11);
                    baz_stamp_pendant_boom(g, sm, x, cy + 1, 17, 22);
                }
            }

            const int v0 = baz_tower_half(nx, ny) + 1;
            const int v1 = kLatticeSpacing -
                           baz_tower_half(nx, (ny + 1) & (kLatticeDim - 1)) - 1;
            for (int v = v0; v <= v1; ++v) {
                const int y = cy + v;
                put_bits(g, sm, cx - 1, y, 2, 7, kBazAllBits, baz_mats().brick);
                put_bits(g, sm, cx, y, 2, 7, kBazAllBits, baz_mats().terrazzo);
                put_bits(g, sm, cx + 1, y, 2, 7, kBazAllBits,
                         baz_mats().terrazzo);
                put_bits(g, sm, cx + 2, y, 2, 7, kBazAllBits, baz_mats().brick);

                baz_stamp_mezzanine_deck(g, sm, cx, y, wz1);
                baz_stamp_mezzanine_deck(g, sm, cx + 1, y, wz1);
                const bool sideOpen = (v == 15 || v == 16);
                if (!sideOpen) {
                    baz_stamp_market_rail(g, sm, cx, y, wz1, kBazEdgeX0,
                                          kBazPostsX0);
                    baz_stamp_market_rail(g, sm, cx + 1, y, wz1, kBazEdgeX7,
                                          kBazPostsX7);
                }
                if (v == 10 || v == 16 || v == 22) {
                    baz_stamp_pendant_boom(g, sm, cx, y, 7, 11);
                    baz_stamp_pendant_boom(g, sm, cx + 1, y, 17, 22);
                }
            }
        }
    }
}

void baz_stamp_stall_pavilion(MacroGrid& g, SubField<CellType>& sm, int ox,
                              int oy, int cu, int cv, bool doorEast,
                              bool isPawnVault, int roofZ, CellType roofMat) {
    const CellType brick = baz_mats().brick;
    const CellType wood = baz_mats().wood;
    const CellType pwood = baz_mats().painted_wood;
    const CellType shutter = baz_mats().shop_shutter;
    const CellType burlap = baz_mats().burlap;
    const CellType slate = baz_mats().asbestos_slate;
    const CellType tin = baz_mats().tin;
    const CellType dsteel = baz_mats().door_steel;

    for (int dv = -1; dv <= 1; ++dv) {
        for (int du = -1; du <= 1; ++du) {
            put_bits(g, sm, ox + cu + du, oy + cv + dv, 2, 7, kBazAllBits,
                     isPawnVault ? baz_mats().terrazzo : wood);
            put_bits(g, sm, ox + cu + du, oy + cv + dv, roofZ, 0, kBazAllBits,
                     pwood);
            for (int wz = 1; wz < 5; ++wz)
                put_bits(g, sm, ox + cu + du, oy + cv + dv, roofZ, wz,
                         kBazAllBits, slate);
            for (int wz = 5; wz < kSubDim; ++wz)
                put_bits(g, sm, ox + cu + du, oy + cv + dv, roofZ, wz,
                         kBazAllBits, roofMat);
        }
    }

    for (int sy : {-2, 2}) {
        for (int sx : {-2, 2}) {
            for (int z = 3; z <= roofZ; ++z)
                put_cell(g, sm, ox + cu + sx, oy + cv + sy, z,
                         z == roofZ ? tin : brick);
        }
    }

    for (int z = 3; z <= roofZ; ++z) {
        for (int d = -1; d <= 1; ++d) {
            auto side = [&](int wx, int wy, int axis, bool isDoorSide) {
                if (z == roofZ) {
                    baz_stamp_thin_wall(g, sm, wx, wy, z, axis,
                                        isDoorSide ? burlap : roofMat);
                } else if (isDoorSide && d == 0 && (z == 3 || z == 4)) {
                    return;
                } else if (isDoorSide && d == 0 && z == 5) {
                    baz_stamp_thin_wall(g, sm, wx, wy, z, axis, dsteel);
                } else if (z == 3 || z == 4) {
                    if (isPawnVault && !isDoorSide && z == 3) {
                        baz_stamp_dado_wall(g, sm, wx, wy, z, axis, brick,
                                            pwood);
                    } else {
                        baz_stamp_showcase_wall(g, sm, wx, wy, z, axis, false,
                                                pwood);
                    }
                } else if (z == 5) {
                    if (isDoorSide) {
                        baz_stamp_neon_fascia(g, sm, wx, wy, z, axis, pwood);
                    } else {
                        baz_stamp_thin_wall(g, sm, wx, wy, z, axis, shutter);
                    }
                } else {
                    baz_stamp_thin_wall(g, sm, wx, wy, z, axis, slate);
                }
            };
            side(ox + cu + 2, oy + cv + d, 0, doorEast);
            side(ox + cu - 2, oy + cv + d, 0, !doorEast);
            side(ox + cu + d, oy + cv + 2, 1, false);
            side(ox + cu + d, oy + cv - 2, 1, false);
        }
    }
}

void baz_stamp_shanty_canopy(MacroGrid& g, SubField<CellType>& sm, int x0,
                             int y0, int sx, int sy, int z, CellType mat) {
    for (int dy = 0; dy < sy; ++dy) {
        for (int dx = 0; dx < sx; ++dx) {
            if (!g.mask(x0 + dx, y0 + dy, z).empty()) continue;
            put_bits(g, sm, x0 + dx, y0 + dy, z, 0, kBazAllBits, mat);
            put_bits(g, sm, x0 + dx, y0 + dy, z, 1, kBazAllBits, mat);
        }
    }
}

void baz_stamp_market_stalls_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                                 int oy, const BazBayPlan& bp) {
    const CellType burlap = baz_mats().burlap;
    const CellType slate = baz_mats().asbestos_slate;
    const CellType pwood = baz_mats().painted_wood;
    const CellType pipe = baz_mats().pipe_metal;

    for (int v = 7; v <= 25; ++v) {
        for (int u = 7; u <= 25; ++u) {
            const bool cross = (u >= 14 && u <= 18) || (v >= 14 && v <= 18);
            put_bits(g, sm, ox + u, oy + v, 2, 7, kBazAllBits,
                     cross ? baz_mats().terrazzo : baz_mats().asphalt);
        }
    }

    for (int i = 0; i < 4; ++i) {
        const bool isVault = (i == 0 || i == 3);
        const CellType rMat = (i == 0) ? slate : ((i & 1) == 0 ? burlap : baz_mats().tin);
        baz_stamp_stall_pavilion(g, sm, ox, oy, bp.stallU[i], bp.stallV[i],
                                 bp.stallDoorEast[i], isVault,
                                 bp.stallRoofZ[i], rMat);
    }

    const int zCanopyA = 5 + static_cast<int>(bp.variant & 1u);
    const int zCanopyB = 6 + static_cast<int>((bp.variant >> 1) & 1u);
    baz_stamp_shanty_canopy(g, sm, ox + 13, oy + 9, 5, 4, zCanopyA, burlap);
    baz_stamp_shanty_canopy(g, sm, ox + 14, oy + 18, 5, 4, zCanopyB, slate);
    baz_stamp_shanty_canopy(g, sm, ox + 9, oy + 14, 4, 3, zCanopyB, pwood);
    baz_stamp_shanty_canopy(g, sm, ox + 19, oy + 14, 4, 3, zCanopyA, burlap);

    for (int u = 13; u <= 18; ++u) {
        put_bits(g, sm, ox + u, oy + 13, 6, 4, kBazWallY34, pipe);
        put_bits(g, sm, ox + u, oy + 19, 6, 4, kBazWallY34, pipe);
    }

    for (int z = 3; z <= 10; ++z) {
        put_cell(g, sm, ox + 16, oy + 16, z,
                 (z == 3 || z == 10) ? baz_mats().terrazzo : baz_mats().brick);
    }

    const int wz1 = kBazTierWalkZ[1];
    for (int v = 15; v <= 16; ++v) {
        for (int u = 15; u <= 16; ++u)
            baz_stamp_mezzanine_deck(g, sm, ox + u, oy + v, wz1);
    }
    for (int u = 2; u <= 14; ++u) {
        baz_stamp_mezzanine_deck(g, sm, ox + u, oy + 15, wz1);
        baz_stamp_mezzanine_deck(g, sm, ox + u, oy + 16, wz1);
        baz_stamp_market_rail(g, sm, ox + u, oy + 15, wz1, kBazEdgeY0,
                              kBazPostsY0);
        baz_stamp_market_rail(g, sm, ox + u, oy + 16, wz1, kBazEdgeY7,
                              kBazPostsY7);
    }
    for (int u = 17; u <= 31; ++u) {
        baz_stamp_mezzanine_deck(g, sm, ox + u, oy + 15, wz1);
        baz_stamp_mezzanine_deck(g, sm, ox + u, oy + 16, wz1);
        baz_stamp_market_rail(g, sm, ox + u, oy + 15, wz1, kBazEdgeY0,
                              kBazPostsY0);
        baz_stamp_market_rail(g, sm, ox + u, oy + 16, wz1, kBazEdgeY7,
                              kBazPostsY7);
    }
    for (int v = 2; v <= 14; ++v) {
        baz_stamp_mezzanine_deck(g, sm, ox + 15, oy + v, wz1);
        baz_stamp_mezzanine_deck(g, sm, ox + 16, oy + v, wz1);
        baz_stamp_market_rail(g, sm, ox + 15, oy + v, wz1, kBazEdgeX0,
                              kBazPostsX0);
        baz_stamp_market_rail(g, sm, ox + 16, oy + v, wz1, kBazEdgeX7,
                              kBazPostsX7);
    }
    for (int v = 17; v <= 31; ++v) {
        baz_stamp_mezzanine_deck(g, sm, ox + 15, oy + v, wz1);
        baz_stamp_mezzanine_deck(g, sm, ox + 16, oy + v, wz1);
        baz_stamp_market_rail(g, sm, ox + 15, oy + v, wz1, kBazEdgeX0,
                              kBazPostsX0);
        baz_stamp_market_rail(g, sm, ox + 16, oy + v, wz1, kBazEdgeX7,
                              kBazPostsX7);
    }

    for (int p : {10, 22}) {
        baz_stamp_pendant_boom(g, sm, ox + p, oy + 15, 7, 11);
        baz_stamp_pendant_boom(g, sm, ox + 15, oy + p, 7, 11);
        baz_stamp_pendant_boom(g, sm, ox + p, oy + 16, 17, 22);
        baz_stamp_pendant_boom(g, sm, ox + 16, oy + p, 17, 22);
    }
}

void baz_stamp_freight_yard_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                                int oy) {
    const CellType conc = baz_mats().concrete;
    const CellType brick = baz_mats().brick;
    const CellType ter = baz_mats().terrazzo;
    const CellType tread = baz_mats().tread;

    for (int v = 7; v <= 25; ++v) {
        for (int u = 7; u <= 25; ++u) {
            if ((u >= 19 && u <= 21) && (v >= 9 && v <= 10)) continue;
            const bool curb = ((u == 18 || u == 22) && (v >= 8 && v <= 11)) ||
                              ((v == 8 || v == 11) && (u >= 18 && u <= 22));
            put_bits(g, sm, ox + u, oy + v, 2, 7, kBazAllBits,
                     curb ? brick : ter);
        }
    }

    const int x0 = ox + 7;
    const int y0 = oy + 14;
    for (int z = 2; z <= 11; ++z) {
        put_cell(g, sm, x0 - 1, y0, z, (z & 3) == 0 ? ter : brick);
        put_cell(g, sm, x0 - 1, y0 + 3, z, (z & 3) == 0 ? ter : brick);
    }
    for (int z = 2; z <= 9; ++z) {
        put_cell(g, sm, x0 + 7, y0 - 1, z, (z & 3) == 0 ? ter : brick);
        put_cell(g, sm, x0 + 7, y0 + 4, z, (z & 3) == 0 ? ter : brick);
    }

    for (int f = 0; f < 4; ++f) {
        const int baseSub = kBazTierWalkZ[0] * kSubDim + 18 * f;
        const bool goPosX = (f & 1) == 0;
        const int landX = goPosX ? x0 : (x0 + 6);

        if (f > 0) {
            const int platTop = baseSub - 1;
            for (int dy = 0; dy < 4; ++dy) {
                for (int dx = 0; dx < 2; ++dx) {
                    for (int th = platTop - 1; th <= platTop; ++th) {
                        const CellType mat = th == platTop ? tread : conc;
                        put_bits(g, sm, landX + dx, y0 + dy,
                                 wrap_macro(th >> 3), th & 7, kBazAllBits, mat);
                    }
                }
            }
        }

        const int laneY = goPosX ? y0 : (y0 + 2);
        for (int t = 0; t < 32; ++t) {
            const int topH = baseSub + kBazStepH[t];
            const int cs = t >> 3;
            const int inC = t & 7;
            const int fx = goPosX ? (x0 + 2 + cs) : (x0 + 5 - cs);
            const int sx = goPosX ? inC : (7 - inC);
            std::uint64_t colMask = 0ull;
            for (int sy = 0; sy < kSubDim; ++sy)
                colMask |= std::uint64_t{1} << (sy * kSubDim + sx);

            for (int row = 0; row < 2; ++row) {
                for (int th = topH - 1; th <= topH; ++th) {
                    const CellType mat = th == topH ? tread : conc;
                    put_bits(g, sm, fx, laneY + row, wrap_macro(th >> 3),
                             th & 7, colMask, mat);
                }
            }
        }
    }

    const int topZ = kBazTierWalkZ[1];
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 5, kBazAllBits, conc);
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 6, kBazAllBits,
                     baz_mats().painted_wood);
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 7, kBazAllBits, ter);
        }
    }

    for (int u = 2; u <= 6; ++u) {
        baz_stamp_mezzanine_deck(g, sm, ox + u, oy + 15, topZ);
        baz_stamp_mezzanine_deck(g, sm, ox + u, oy + 16, topZ);
        baz_stamp_market_rail(g, sm, ox + u, oy + 15, topZ, kBazEdgeY0,
                              kBazPostsY0);
        baz_stamp_market_rail(g, sm, ox + u, oy + 16, topZ, kBazEdgeY7,
                              kBazPostsY7);
    }
    for (int u = 7; u <= 14; ++u) {
        baz_stamp_mezzanine_deck(g, sm, ox + u, oy + 18, topZ);
        baz_stamp_mezzanine_deck(g, sm, ox + u, oy + 19, topZ);
        if (u > 8)
            baz_stamp_market_rail(g, sm, ox + u, oy + 18, topZ, kBazEdgeY0,
                                  kBazPostsY0);
        baz_stamp_market_rail(g, sm, ox + u, oy + 19, topZ, kBazEdgeY7,
                              kBazPostsY7);
    }
    for (int v = 2; v <= 31; ++v) {
        baz_stamp_mezzanine_deck(g, sm, ox + 15, oy + v, topZ);
        baz_stamp_mezzanine_deck(g, sm, ox + 16, oy + v, topZ);
        const bool westOpen = (v == 18 || v == 19);
        const bool eastOpen = (v == 15 || v == 16 || v == 18);
        if (!westOpen)
            baz_stamp_market_rail(g, sm, ox + 15, oy + v, topZ, kBazEdgeX0,
                                  kBazPostsX0);
        if (!eastOpen)
            baz_stamp_market_rail(g, sm, ox + 16, oy + v, topZ, kBazEdgeX7,
                                  kBazPostsX7);
    }
    for (int u = 17; u <= 31; ++u) {
        baz_stamp_mezzanine_deck(g, sm, ox + u, oy + 15, topZ);
        baz_stamp_mezzanine_deck(g, sm, ox + u, oy + 16, topZ);
        baz_stamp_market_rail(g, sm, ox + u, oy + 15, topZ, kBazEdgeY0,
                              kBazPostsY0);
        if (u < 21 || u > 23)
            baz_stamp_market_rail(g, sm, ox + u, oy + 16, topZ, kBazEdgeY7,
                                  kBazPostsY7);
    }
    for (int u = 17; u <= 23; ++u) {
        baz_stamp_mezzanine_deck(g, sm, ox + u, oy + 18, topZ);
        if (u < 21 || u > 23)
            baz_stamp_market_rail(g, sm, ox + u, oy + 18, topZ, kBazEdgeY0,
                                  kBazPostsY0);
    }
    for (int u = 21; u <= 23; ++u) {
        baz_stamp_mezzanine_deck(g, sm, ox + u, oy + 17, topZ);
    }

    baz_stamp_pendant_boom(g, sm, ox + 16, oy + 10, 17, 22);
    baz_stamp_pendant_boom(g, sm, ox + 16, oy + 22, 17, 22);
    baz_stamp_pendant_boom(g, sm, ox + 20, oy + 15, 7, 11);
}

void baz_pour_drain_water(World& world, const BazPlan& plan) {
    const CellType cWater = baz_mats().water;
    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (plan.bays[by][bx].isMarketStalls) continue;
            for (int v = 9; v <= 10; ++v) {
                for (int u = 19; u <= 21; ++u) {
                    baz_pour_liquid_layers(world, ox + u, oy + v, 2, 6, 7,
                                           cWater);
                }
            }
        }
    }
}

void baz_fill_declared(std::uint8_t role, std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
    switch (role) {
        case kBazRoleLiftPassage:
            decl[kVerbSocial] = 20;
            decl[kVerbStore] = 18;
            decl[kVerbDrink] = 14;
            break;
        case kBazRolePawnShop:
            decl[kVerbStore] = 22;
            decl[kVerbSocial] = 14;
            break;
        case kBazRoleMarketCanteen:
            decl[kVerbEat] = 22;
            decl[kVerbDrink] = 16;
            decl[kVerbSocial] = 14;
            break;
        case kBazRoleWashHouse:
            decl[kVerbDrink] = 18;
            decl[kVerbToilet] = 20;
            break;
        case kBazRoleCommandantBunker:
            decl[kVerbShelter] = 22;
            decl[kVerbStore] = 18;
            decl[kVerbSocial] = 10;
            break;
        case kBazRoleMerchantQuarters:
            decl[kVerbSleep] = 22;
            decl[kVerbSocial] = 12;
            decl[kVerbStore] = 10;
            break;
        case kBazRoleBackStorage:
            decl[kVerbShelter] = 18;
            decl[kVerbStore] = 24;
            break;
        default:
            decl[kVerbStore] = 12;
            break;
    }
}

bool baz_role_hermetic(std::uint8_t role) {
    return role == kBazRoleCommandantBunker || role == kBazRoleBackStorage;
}

}

void bazaar_declare_rules(World& world, int, const FloorSpec&, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kBazaarGravity;
}

void bazaar_apply_rules(World& world, int number, const FloorSpec&,
                        std::uint32_t seed) {
    BazPlan plan;
    baz_build_plan(plan, seed, number);
    baz_pour_drain_water(world, plan);
}

void generate_bazaar_floor(World& world, int number, const FloorSpec&,
                           std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kBazDim; ++z)
        for (int y = 0; y < kBazDim; ++y)
            for (int x = 0; x < kBazDim; ++x) g.clear_cell(x, y, z);

    BazPlan plan;
    baz_build_plan(plan, seed, number);

    sm.reserve_pages(240000);
    baz_stamp_base_strata(g, sm, plan);
    baz_stamp_market_vault(g, sm);

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            if (baz_is_lift_tower(nx, ny)) {
                baz_stamp_lift_passage(g, sm, cx, cy);
            } else {
                baz_stamp_trade_tower(g, sm, cx, cy, kBazTowerHalf, true, true,
                                      true, true, plan.towerRole[ny][nx]);
            }
        }
    }

    baz_stamp_arteries(g, sm);

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const BazBayPlan& bp = plan.bays[by][bx];
            if (bp.isMarketStalls) {
                baz_stamp_market_stalls_bay(g, sm, ox, oy, bp);
            } else {
                baz_stamp_freight_yard_bay(g, sm, ox, oy);
                baz_stamp_shanty_canopy(g, sm, ox + 9, oy + 9, 5, 3, 5,
                                        baz_mats().burlap);
                baz_stamp_shanty_canopy(g, sm, ox + 19, oy + 17, 4, 3, 6,
                                        baz_mats().asbestos_slate);
                baz_stamp_trade_tower(g, sm, ox + 22, oy + 22, 3, false, false,
                                      false, true, bp.annexRole);
            }
        }
    }
}

std::uint32_t bazaar_doorways(int number, std::uint32_t seed,
                              std::vector<Doorway>& out) {
    BazPlan plan;
    baz_build_plan(plan, seed, number);

    const SubMask leafX = baz_wall_section(0);
    const SubMask leafY = baz_wall_section(1);
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const int hw = baz_tower_half(nx, ny);
            for (int t = 0; t < kBazTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kBazTierWalkZ[t]);
                out.push_back(
                    Doorway{baz_w8(cx + hw), baz_w8(cy), cz, 2u, 0u, leafX});
                out.push_back(
                    Doorway{baz_w8(cx - hw), baz_w8(cy), cz, 2u, 0u, leafX});
                out.push_back(
                    Doorway{baz_w8(cx), baz_w8(cy + hw), cz, 2u, 1u, leafY});
                out.push_back(
                    Doorway{baz_w8(cx), baz_w8(cy - hw), cz, 2u, 1u, leafY});
                n += 4u;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const BazBayPlan& bp = plan.bays[by][bx];
            if (bp.isMarketStalls) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kBazTierWalkZ[0]);
                for (int i = 0; i < 4; ++i) {
                    const int dx = bp.stallDoorEast[i] ? 2 : -2;
                    out.push_back(Doorway{baz_w8(ox + bp.stallU[i] + dx),
                                          baz_w8(oy + bp.stallV[i]), cz, 2u, 0u,
                                          leafX});
                }
                n += 4u;
            } else {
                for (int t = 0; t < kBazTierCount; ++t) {
                    const std::uint8_t cz =
                        static_cast<std::uint8_t>(kBazTierWalkZ[t]);
                    out.push_back(
                        Doorway{baz_w8(ox + 22), baz_w8(oy + 19), cz, 2u, 1u,
                                leafY});
                    ++n;
                }
            }
        }
    }
    return n;
}

std::uint32_t bazaar_rooms(int number, std::uint32_t seed, FloorRooms& out,
                           const FloorSpec* spec) {
    BazPlan plan;
    baz_build_plan(plan, seed, number);

    std::int16_t decl[kVerbCount] = {};
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const bool lift = baz_is_lift_tower(nx, ny);
            for (int t = 0; t < kBazTierCount; ++t) {
                const std::uint8_t role = plan.towerRole[ny][nx][t];
                baz_fill_declared(role, decl);
                const std::uint16_t tag =
                    baz_role_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kBazTierWalkZ[t]);
                if (lift) {
                    const RoomBox ring[4] = {
                        RoomBox{baz_w8(cx - 5), baz_w8(cy - 5), z0, 11u, 4u,
                                kBazRoomH},
                        RoomBox{baz_w8(cx - 5), baz_w8(cy + 2), z0, 11u, 4u,
                                kBazRoomH},
                        RoomBox{baz_w8(cx - 5), baz_w8(cy - 1), z0, 4u, 3u,
                                kBazRoomH},
                        RoomBox{baz_w8(cx + 2), baz_w8(cy - 1), z0, 4u, 3u,
                                kBazRoomH},
                    };
                    if (room_declare(out, ring, 4, tag, owner, decl) != kNoRoom)
                        ++n;
                } else {
                    const RoomBox box{baz_w8(cx - 3), baz_w8(cy - 3), z0, 7u,
                                      7u, kBazRoomH};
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
            const BazBayPlan& bp = plan.bays[by][bx];
            if (bp.isMarketStalls) {
                for (int bi = 0; bi < 4; ++bi) {
                    const bool isVault = (bi == 0 || bi == 3);
                    baz_fill_declared(
                        isVault ? kBazRoleBackStorage : kBazRolePawnShop, decl);
                    const std::uint16_t tag = 0u;
                    const std::uint16_t owner = 0u;
                    const RoomBox box{
                        baz_w8(ox + bp.stallU[bi] - 1),
                        baz_w8(oy + bp.stallV[bi] - 1),
                        static_cast<std::uint8_t>(kBazTierWalkZ[0]), 3u, 3u,
                        kBazRoomH};
                    if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                        ++n;
                }
            } else {
                for (int t = 0; t < kBazTierCount; ++t) {
                    const std::uint8_t role = bp.annexRole[t];
                    baz_fill_declared(role, decl);
                    const std::uint16_t tag =
                        baz_role_hermetic(role) ? kRoomTagHermetic : 0u;
                    const std::uint16_t owner =
                        floor_room_owner(spec, seed, number, n, tag);
                    const std::uint8_t z0 =
                        static_cast<std::uint8_t>(kBazTierWalkZ[t]);
                    const RoomBox box{baz_w8(ox + 20), baz_w8(oy + 20), z0, 5u,
                                      5u, kBazRoomH};
                    if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                        ++n;
                }
            }
        }
    }
    return n;
}

}
