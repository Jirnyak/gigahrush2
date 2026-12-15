#include "game/floors/hydroponics/hydroponics.h"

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

struct HpMats {
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_hermetic;
    CellType factory_wall;
    CellType glass;
    CellType lino;
    CellType neon_tube;
    CellType painted_concrete;
    CellType parquet;
    CellType pipe_metal;
    CellType plaster;
    CellType rust;
    CellType soil;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
    CellType white_ceramic_tile;
};

const HpMats& hp_mats() {
    static const HpMats m{
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_hermetic"),
        material_row("factory_wall"),
        material_row("glass"),
        material_row("lino"),
        material_row("neon_tube"),
        material_row("painted_concrete"),
        material_row("parquet"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("rust"),
        material_row("soil"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water"),
        material_row("white_ceramic_tile")};
    return m;
}

inline constexpr int kHpDim = kMacroDim;
inline constexpr int kHpTierCount = 2;
inline constexpr int kHpTierWalkZ[kHpTierCount] = {3, 11};
inline constexpr int kHpRoomH = 3;
inline constexpr int kHpRoofZ = 24;
inline constexpr int kHpTowerHalf = 4;
inline constexpr int kHpTowerIn = 3;

inline constexpr std::uint64_t kHpAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kHpGrateBars = 0x5555555555555555ull;
inline constexpr std::uint64_t kHpWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kHpWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kHpEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kHpEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kHpEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kHpEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kHpMidY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kHpFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kHpConduit2x2 = 0x0000001818000000ull;
inline constexpr std::uint64_t kHpPostsY0 = 0x0000000000000099ull;
inline constexpr std::uint64_t kHpPostsY7 = 0x9900000000000000ull;
inline constexpr std::uint64_t kHpPostsX0 = 0x0100000101000001ull;
inline constexpr std::uint64_t kHpPostsX7 = 0x8000008080000080ull;
inline constexpr std::uint64_t kHpRimBits =
    kHpEdgeY0 | kHpEdgeY7 | kHpEdgeX0 | kHpEdgeX7;
inline constexpr std::uint64_t kHpCoreBits = ~kHpRimBits;

inline constexpr int kHpStepH[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    3, 3, 3, 3, 4, 5, 6, 7,
    8, 8, 9, 9, 10, 10, 11, 11,
    11, 11, 11, 11, 12, 13, 14, 15,
};

inline std::uint8_t hp_w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask hp_wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kHpWallX34 : kHpWallY34;
    for (std::size_t wz = 0u; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

inline bool hp_is_lift_tower(int nx, int ny) {
    return ((nx & 1) == 0) && ((ny & 1) == 0);
}

enum : std::uint8_t {
    kHpRoleBioAirlock = 0,
    kHpRolePhytoLab = 1,
    kHpRolePumpStation = 2,
    kHpRoleSanitaryBlock = 3,
    kHpRoleAgroDispatch = 4,
    kHpRoleBioCanteen = 5,
    kHpRoleAgronomistBunk = 6,
};

struct HpBayPlan {
    bool isPhytotron = false;
    std::uint8_t annexRole[kHpTierCount] = {};
};

struct HpPlan {
    std::uint32_t salt = 0u;
    std::uint8_t towerRole[kLatticeDim][kLatticeDim][kHpTierCount] = {};
    HpBayPlan bays[kLatticeDim][kLatticeDim];
};

void hp_build_plan(HpPlan& p, std::uint32_t seed, int number) {
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0x91B10F09u);
    if (p.salt == 0u) p.salt = 0x91B10F09u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const bool lift = hp_is_lift_tower(nx, ny);
            for (int t = 0; t < kHpTierCount; ++t) {
                if (lift) {
                    p.towerRole[ny][nx][t] = kHpRoleBioAirlock;
                    continue;
                }
                const std::uint32_t h = hash_u32(
                    p.salt ^
                    static_cast<std::uint32_t>((ny * 31 + nx * 13 + t * 47) *
                                               2654435761u));
                const int slot = (nx + ny + static_cast<int>(h & 3u)) % 3;
                if (t == 0) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kHpRolePhytoLab
                        : (slot == 1 ? kHpRolePumpStation
                                     : kHpRoleSanitaryBlock);
                } else {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kHpRoleAgroDispatch
                        : (slot == 1 ? kHpRoleBioCanteen
                                     : kHpRoleAgronomistBunk);
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            HpBayPlan& bp = p.bays[by][bx];
            const std::uint32_t h = hash_u32(
                p.salt ^ 0x4E83C91Fu ^
                static_cast<std::uint32_t>((by * 19 + bx * 17) * 0x85EBCA6Bu));
            bp.isPhytotron = ((bx + by) & 1) == 0;
            for (int t = 0; t < kHpTierCount; ++t) {
                const std::uint32_t rh =
                    hash_u32(h ^ (static_cast<std::uint32_t>(t) * 0x27220A95u));
                if (t == 0) {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kHpRolePhytoLab
                                                      : kHpRolePumpStation;
                } else {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kHpRoleAgroDispatch
                                                      : kHpRoleAgronomistBunk;
                }
            }
        }
    }
}

void hp_clear_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int wz = wrap_macro(z);
    g.clear_cell(wx, wy, wz);
    sm.drop_page(macro_index(wx, wy, wz));
}

void hp_fill_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                  CellType mat) {
    put_cell(g, sm, x, y, z, mat);
}

void hp_fill_liquid_cell(World& world, int x, int y, int z, CellType mat) {
    if (!world.grid().mask(wrap_macro(x), wrap_macro(y), wrap_macro(z)).empty())
        return;
    for (int b = 0; b < kSubVoxels; ++b)
        put_atom(world, x, y, z, b & 7, (b >> 3) & 7, b >> 6, mat);
}

void hp_fill_liquid_layers(World& world, int x, int y, int z, int szLo,
                           int szHi, CellType mat) {
    const SubMask& m =
        world.grid().mask(wrap_macro(x), wrap_macro(y), wrap_macro(z));
    for (int sz = szLo; sz <= szHi; ++sz)
        for (int i = 0; i < 64; ++i)
            if (((m.words[sz] >> i) & 1ull) == 0ull)
                put_atom(world, x, y, z, i & 7, i >> 3, sz, mat);
}

void hp_stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                        int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kHpWallX34 : kHpWallY34;
    for (int wz = 0; wz < kSubDim; ++wz) put_bits(g, sm, x, y, z, wz, pat, mat);
}

void hp_stamp_greenhouse_wall(MacroGrid& g, SubField<CellType>& sm, int x,
                              int y, int z, int axis, int wz0, int d, int inW) {
    const std::uint64_t pat = axis == 0 ? kHpWallX34 : kHpWallY34;
    const int ad = d < 0 ? -d : d;
    if (z == wz0) {
        const int curbTop = ad == inW ? 2 : 1;
        for (int wz = 0; wz < curbTop; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, hp_mats().ceramic_tile);
        put_bits(g, sm, x, y, z, curbTop, pat, hp_mats().white_ceramic_tile);
        for (int wz = curbTop + 1; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, hp_mats().glass);
    } else if (z == wz0 + 1) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, hp_mats().glass);
    } else if (d == 0) {
        for (int wz = 0; wz <= 4; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, hp_mats().glass);
        put_bits(g, sm, x, y, z, 5, pat, hp_mats().door_hermetic);
        for (int wz = 6; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, hp_mats().white_ceramic_tile);
    } else {
        const int glassTop = ad == 1 ? 5 : (ad == 2 ? 4 : 2);
        for (int wz = 0; wz <= glassTop; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, hp_mats().glass);
        if (ad >= 2) {
            put_bits(g, sm, x, y, z, glassTop + 1, pat, hp_mats().neon_tube);
            for (int wz = glassTop + 2; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, pat,
                         hp_mats().white_ceramic_tile);
        } else {
            for (int wz = glassTop + 1; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, pat,
                         hp_mats().white_ceramic_tile);
        }
    }
}

void hp_stamp_open_gallery_wall(MacroGrid& g, SubField<CellType>& sm, int x,
                                 int y, int z, int axis, int wz0, int d,
                                 int inW, bool hasDoor) {
    const int ad = d < 0 ? -d : d;
    if (ad == inW) {
        hp_stamp_greenhouse_wall(g, sm, x, y, z, axis, wz0, d, inW);
        return;
    }
    const std::uint64_t pat = axis == 0 ? kHpWallX34 : kHpWallY34;
    if (d == 0 && hasDoor) {
        if (z == wz0 + 2) {
            for (int wz = 5; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, pat,
                         hp_mats().white_ceramic_tile);
        }
        return;
    }
    if (z == wz0) {
        put_bits(g, sm, x, y, z, 0, pat, hp_mats().ceramic_tile);
        put_bits(g, sm, x, y, z, 1, pat, hp_mats().white_ceramic_tile);
    } else if (z == wz0 + 2) {
        const int beamBot = ad <= 1 ? 6 : 5;
        if (ad == 2) put_bits(g, sm, x, y, z, 4, pat, hp_mats().neon_tube);
        for (int wz = beamBot; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, hp_mats().white_ceramic_tile);
    }
}

void hp_stamp_mezzanine_deck(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                             int walkZ, bool solidDeck) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidDeck ? kHpAllBits : kHpGrateBars;
    const std::uint64_t subBits = solidDeck
        ? kHpAllBits
        : (kHpGrateBars & (kHpEdgeY0 | kHpEdgeY7 | kHpMidY34));
    put_bits(g, sm, x, y, fz, 6, subBits, hp_mats().painted_concrete);
    put_bits(g, sm, x, y, fz, 7, topBits,
             solidDeck ? hp_mats().terrazzo : hp_mats().tread);
}

void hp_stamp_glass_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int walkZ, std::uint64_t edgeBits,
                         std::uint64_t postBits) {
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, hp_mats().ceramic_tile);
    put_bits(g, sm, x, y, walkZ, 1, edgeBits, hp_mats().glass);
    put_bits(g, sm, x, y, walkZ, 2, edgeBits, hp_mats().glass);
    put_bits(g, sm, x, y, walkZ, 1, postBits, hp_mats().pipe_metal);
    put_bits(g, sm, x, y, walkZ, 2, postBits, hp_mats().pipe_metal);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, hp_mats().tin);
}

void hp_stamp_pendant_boom(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int lampBaseZ, int topAnchorZ) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampBaseZ, wz, kHpFixture4x4, hp_mats().tin);
    for (int z = lampBaseZ + 1; z < topAnchorZ; ++z) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kHpConduit2x2, hp_mats().pipe_metal);
    }
}

void hp_stamp_trough_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                          bool bridge) {
    if (bridge) {
        put_bits(g, sm, x, y, 2, 6, kHpAllBits, hp_mats().concrete);
        put_bits(g, sm, x, y, 2, 7, kHpAllBits, hp_mats().terrazzo);
        return;
    }
    hp_clear_cell(g, sm, x, y, 2);
    for (int sz = 0; sz <= 3; ++sz)
        put_bits(g, sm, x, y, 2, sz, kHpAllBits, hp_mats().concrete);
    put_bits(g, sm, x, y, 2, 4, kHpAllBits, hp_mats().ceramic_tile);
}

void hp_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm) {
    const CellType baseMat = hp_mats().concrete;
    for (int z = 0; z < kHpDim; ++z) {
        if (z <= 2 || z >= kHpRoofZ) {
            for (int y = 0; y < kHpDim; ++y)
                for (int x = 0; x < kHpDim; ++x) g.fill_cell(x, y, z, baseMat);
        } else {
            for (int y = 0; y < kHpDim; ++y)
                for (int x = 0; x < kHpDim; ++x) g.clear_cell(x, y, z);
        }
    }
    for (int y = 0; y < kHpDim; ++y) {
        for (int x = 0; x < kHpDim; ++x) {
            const bool border = ((x & 7) == 0) || ((y & 7) == 0);
            put_bits(g, sm, x, y, 2, 7, kHpAllBits,
                     border ? hp_mats().ceramic_tile
                            : hp_mats().white_ceramic_tile);
        }
    }
}

void hp_stamp_conservatory_vault(MacroGrid& g, SubField<CellType>& sm) {
    const CellType ribMat = hp_mats().white_ceramic_tile;
    const CellType frameMat = hp_mats().painted_concrete;
    const CellType glassMat = hp_mats().glass;
    const CellType neonMat = hp_mats().neon_tube;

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
                        ? 19
                        : (adu >= 7 ? 20 : (adu >= 4 ? 21 : 22));
                    const int lowZ = isRibV ? (vaultBot - 1) : vaultBot;
                    for (int z = lowZ; z < kHpRoofZ; ++z) {
                        CellType mat = frameMat;
                        if (isRibV && z == lowZ) {
                            mat = ribMat;
                        } else if (!isRibV && z == vaultBot && adu <= 6) {
                            mat = (adu == 0 || adu == 4) ? neonMat : glassMat;
                        }
                        hp_fill_cell(g, sm, ox + u, oy + v, z, mat);
                    }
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
                    const int botZ = ady == 2 ? 20 : (ady == 1 ? 21 : 22);
                    const int lowZ = isRib ? (botZ - 1) : botZ;
                    for (int z = lowZ; z < kHpRoofZ; ++z) {
                        const CellType mat = (isRib && z == lowZ)
                            ? ribMat
                            : ((!isRib && ady == 0 && z == botZ)
                                   ? glassMat
                                   : frameMat);
                        hp_fill_cell(g, sm, cx + u, cy + dy, z, mat);
                    }
                }
            }

            for (int v = 5; v <= 27; ++v) {
                const bool isRib =
                    (v == 8 || v == 12 || v == 16 || v == 20 || v == 24);
                for (int dx = -2; dx <= 2; ++dx) {
                    const int adx = dx < 0 ? -dx : dx;
                    const int botZ = adx == 2 ? 20 : (adx == 1 ? 21 : 22);
                    const int lowZ = isRib ? (botZ - 1) : botZ;
                    for (int z = lowZ; z < kHpRoofZ; ++z) {
                        const CellType mat = (isRib && z == lowZ)
                            ? ribMat
                            : ((!isRib && adx == 0 && z == botZ)
                                   ? glassMat
                                   : frameMat);
                        hp_fill_cell(g, sm, cx + dx, cy + v, z, mat);
                    }
                }
            }
        }
    }
}

void hp_stamp_tower(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                    int halfW, bool hasLiftCenter, bool eastDoor, bool westDoor,
                    bool northDoor, bool southDoor,
                    const std::uint8_t (&roles)[kHpTierCount]) {
    const int inW = halfW - 1;
    const CellType coreMat = hp_mats().concrete;
    const CellType tileMat = hp_mats().white_ceramic_tile;
    const CellType ribMat = hp_mats().painted_concrete;

    for (int z = 2; z < kHpRoofZ; ++z) {
        int activeTier = -1;
        for (int t = 0; t < kHpTierCount; ++t) {
            if (z >= kHpTierWalkZ[t] && z < kHpTierWalkZ[t] + kHpRoomH) {
                activeTier = t;
                break;
            }
        }

        if (activeTier < 0) {
            const bool isTierCeil = (z == 6 || z == 14);
            const bool isSubFloor = (z == 2 || z == 10);
            for (int dy = -inW; dy <= inW; ++dy) {
                for (int dx = -inW; dx <= inW; ++dx) {
                    if (hasLiftCenter && dx >= -kFastShaftR &&
                        dx <= kFastShaftR && dy >= -kFastShaftR &&
                        dy <= kFastShaftR) {
                        hp_fill_cell(g, sm, cx + dx, cy + dy, z,
                                     isSubFloor ? coreMat : tileMat);
                        continue;
                    }
                    if (isSubFloor) {
                        hp_fill_cell(g, sm, cx + dx, cy + dy, z, coreMat);
                    } else if (isTierCeil) {
                        const int adx = dx < 0 ? -dx : dx;
                        const int ady = dy < 0 ? -dy : dy;
                        const bool beam = (dx == 0 || dy == 0 || adx == inW ||
                                           ady == inW);
                        hp_fill_cell(g, sm, cx + dx, cy + dy, z,
                                     beam ? ribMat : hp_mats().glass);
                        if (beam) {
                            const bool lightBand =
                                hasLiftCenter &&
                                ((adx == 2 && ady <= 1) ||
                                 (ady == 2 && adx <= 1));
                            put_bits(g, sm, cx + dx, cy + dy, z, 0, kHpAllBits,
                                     lightBand ? hp_mats().neon_tube
                                               : tileMat);
                        }
                    } else {
                        hp_clear_cell(g, sm, cx + dx, cy + dy, z);
                    }
                }
            }
        } else {
            const std::uint8_t role = roles[activeTier];
            const int wz0 = kHpTierWalkZ[activeTier];
            for (int dy = -inW; dy <= inW; ++dy) {
                for (int dx = -inW; dx <= inW; ++dx) {
                    if (hasLiftCenter && dx >= -kFastShaftR &&
                        dx <= kFastShaftR && dy >= -kFastShaftR &&
                        dy <= kFastShaftR) {
                        const bool outerShaft =
                            dx == -kFastShaftR || dx == kFastShaftR ||
                            dy == -kFastShaftR || dy == kFastShaftR;
                        hp_fill_cell(g, sm, cx + dx, cy + dy, z,
                                     outerShaft ? tileMat : coreMat);
                        if (outerShaft && z == wz0) {
                            for (int wz = 0; wz <= 2; ++wz)
                                put_bits(g, sm, cx + dx, cy + dy, z, wz,
                                         kHpAllBits, hp_mats().ceramic_tile);
                        }
                    } else {
                        hp_clear_cell(g, sm, cx + dx, cy + dy, z);
                    }
                }
            }
            if (z == wz0) {
                CellType flMat = hp_mats().white_ceramic_tile;
                if (role == kHpRoleBioAirlock || role == kHpRoleAgroDispatch)
                    flMat = hp_mats().terrazzo;
                else if (role == kHpRolePumpStation ||
                         role == kHpRoleSanitaryBlock)
                    flMat = hp_mats().ceramic_tile;
                else if (role == kHpRoleBioCanteen)
                    flMat = hp_mats().lino;
                else if (role == kHpRoleAgronomistBunk)
                    flMat = hp_mats().parquet;
                for (int dy = -inW; dy <= inW; ++dy) {
                    for (int dx = -inW; dx <= inW; ++dx) {
                        if (hasLiftCenter && dx >= -kFastShaftR &&
                            dx <= kFastShaftR && dy >= -kFastShaftR &&
                            dy <= kFastShaftR)
                            continue;
                        CellType cellFl = flMat;
                        if (hasLiftCenter) {
                            const int adx = dx < 0 ? -dx : dx;
                            const int ady = dy < 0 ? -dy : dy;
                            if ((adx == inW || ady == inW) && dx != 0 &&
                                dy != 0)
                                cellFl = hp_mats().ceramic_tile;
                            else if ((adx == 2 && ady <= 1) ||
                                     (ady == 2 && adx <= 1))
                                cellFl = hp_mats().white_ceramic_tile;
                        }
                        put_bits(g, sm, cx + dx, cy + dy, wz0 - 1, 7,
                                 kHpAllBits, cellFl);
                    }
                }
                if (hasLiftCenter) {
                    for (int sy : {-inW, inW}) {
                        for (int sx : {-inW, inW}) {
                            const int px = cx + sx;
                            const int py = cy + sy;
                            put_bits(g, sm, px, py, z, 0, kHpAllBits,
                                     hp_mats().ceramic_tile);
                            put_bits(g, sm, px, py, z, 1, kHpRimBits, tileMat);
                            put_bits(g, sm, px, py, z, 1, kHpCoreBits,
                                     hp_mats().soil);
                        }
                    }
                }
            } else if (hasLiftCenter && z == wz0 + 2) {
                for (int sy : {-inW, inW}) {
                    for (int sx : {-inW, inW}) {
                        put_bits(g, sm, cx + sx, cy + sy, z, 6, kHpFixture4x4,
                                 hp_mats().neon_tube);
                        put_bits(g, sm, cx + sx, cy + sy, z, 7, kHpFixture4x4,
                                 hp_mats().tin);
                    }
                }
            }
        }

        for (int sy : {-halfW, halfW}) {
            for (int sx : {-halfW, halfW}) {
                hp_fill_cell(g, sm, cx + sx, cy + sy, z,
                             (hasLiftCenter && activeTier >= 0)
                                 ? tileMat
                                 : ((z & 3) == 0 ? tileMat : coreMat));
            }
        }

        const bool isFloorSlabZ = (z == 2 || z == 10);
        if (isFloorSlabZ) {
            const CellType trimMat =
                hasLiftCenter ? hp_mats().terrazzo : hp_mats().ceramic_tile;
            for (int d = -inW; d <= inW; ++d) {
                hp_fill_cell(g, sm, cx + halfW, cy + d, z, coreMat);
                put_bits(g, sm, cx + halfW, cy + d, z, 7, kHpAllBits, trimMat);
                hp_fill_cell(g, sm, cx - halfW, cy + d, z, coreMat);
                put_bits(g, sm, cx - halfW, cy + d, z, 7, kHpAllBits, trimMat);
                hp_fill_cell(g, sm, cx + d, cy + halfW, z, coreMat);
                put_bits(g, sm, cx + d, cy + halfW, z, 7, kHpAllBits, trimMat);
                hp_fill_cell(g, sm, cx + d, cy - halfW, z, coreMat);
                put_bits(g, sm, cx + d, cy - halfW, z, 7, kHpAllBits, trimMat);
            }
            continue;
        }

        const bool inDoorZ = activeTier >= 0 &&
                             (z == kHpTierWalkZ[activeTier] ||
                              z == kHpTierWalkZ[activeTier] + 1);
        const bool isHermRole = activeTier >= 0 &&
                                (roles[activeTier] == kHpRoleBioAirlock ||
                                 roles[activeTier] == kHpRoleAgroDispatch);

        if (activeTier < 0) {
            const bool isBandZ = (z == 6 || z == 9 || z == 14 || z == 23);
            for (int d = -inW; d <= inW; ++d) {
                hp_clear_cell(g, sm, cx + halfW, cy + d, z);
                hp_clear_cell(g, sm, cx - halfW, cy + d, z);
                hp_clear_cell(g, sm, cx + d, cy + halfW, z);
                hp_clear_cell(g, sm, cx + d, cy - halfW, z);
                if (isBandZ) {
                    const CellType bandMat =
                        (z & 3) == 0 ? hp_mats().ceramic_tile : ribMat;
                    hp_stamp_thin_wall(g, sm, cx + halfW, cy + d, z, 0,
                                       bandMat);
                    hp_stamp_thin_wall(g, sm, cx - halfW, cy + d, z, 0,
                                       bandMat);
                    hp_stamp_thin_wall(g, sm, cx + d, cy + halfW, z, 1,
                                       bandMat);
                    hp_stamp_thin_wall(g, sm, cx + d, cy - halfW, z, 1,
                                       bandMat);
                }
            }
            continue;
        }

        const int wz0 = kHpTierWalkZ[activeTier];
        const bool useVitrine = hasLiftCenter || isHermRole;

        for (int d = -inW; d <= inW; ++d) {
            auto stamp_side = [&](int wx, int wy, int axis, bool hasDoor) {
                hp_clear_cell(g, sm, wx, wy, z);
                if (hasDoor && d == 0 && inDoorZ) return;
                if (useVitrine) {
                    hp_stamp_greenhouse_wall(g, sm, wx, wy, z, axis, wz0, d,
                                             inW);
                } else {
                    hp_stamp_open_gallery_wall(g, sm, wx, wy, z, axis, wz0, d,
                                               inW, hasDoor);
                }
            };
            stamp_side(cx + halfW, cy + d, 0, eastDoor);
            stamp_side(cx - halfW, cy + d, 0, westDoor);
            stamp_side(cx + d, cy + halfW, 1, northDoor);
            stamp_side(cx + d, cy - halfW, 1, southDoor);
        }
    }
}

void hp_stamp_sanitary_arteries(MacroGrid& g, SubField<CellType>& sm) {
    const int wz = kHpTierWalkZ[1];
    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);

            for (int u = 5; u <= 27; ++u) {
                const int x = cx + u;
                put_bits(g, sm, x, cy - 1, 2, 7, kHpAllBits,
                         hp_mats().ceramic_tile);
                put_bits(g, sm, x, cy, 2, 7, kHpAllBits, hp_mats().terrazzo);
                put_bits(g, sm, x, cy + 1, 2, 7, kHpAllBits,
                         hp_mats().terrazzo);
                put_bits(g, sm, x, cy + 2, 2, 7, kHpAllBits,
                         hp_mats().ceramic_tile);

                const bool branchOpen =
                    (u == 6 || u == 7 || u == 15 || u == 16);
                const bool beamSlot = (u == 10 || u == 16 || u == 22);
                const bool solidDeck = (u == 5 || u == 27 || beamSlot);
                hp_stamp_mezzanine_deck(g, sm, x, cy, wz, solidDeck);
                hp_stamp_mezzanine_deck(g, sm, x, cy + 1, wz, solidDeck);
                if (!branchOpen) {
                    hp_stamp_glass_rail(g, sm, x, cy, wz, kHpEdgeY0,
                                        kHpPostsY0);
                    hp_stamp_glass_rail(g, sm, x, cy + 1, wz, kHpEdgeY7,
                                        kHpPostsY7);
                }
                if (beamSlot) {
                    hp_stamp_pendant_boom(g, sm, x, cy, 7, 10);
                    hp_stamp_pendant_boom(g, sm, x, cy + 1, 16, 21);
                }
            }

            for (int v = 5; v <= 27; ++v) {
                const int y = cy + v;
                put_bits(g, sm, cx - 1, y, 2, 7, kHpAllBits,
                         hp_mats().ceramic_tile);
                put_bits(g, sm, cx, y, 2, 7, kHpAllBits, hp_mats().terrazzo);
                put_bits(g, sm, cx + 1, y, 2, 7, kHpAllBits,
                         hp_mats().terrazzo);
                put_bits(g, sm, cx + 2, y, 2, 7, kHpAllBits,
                         hp_mats().ceramic_tile);

                const bool sideOpen =
                    (v == 15 || v == 16 || v == 19 || v == 20);
                const bool beamSlot = (v == 10 || v == 16 || v == 22);
                const bool solidDeck = (v == 5 || v == 27 || beamSlot);
                hp_stamp_mezzanine_deck(g, sm, cx, y, wz, solidDeck);
                hp_stamp_mezzanine_deck(g, sm, cx + 1, y, wz, solidDeck);
                if (!sideOpen) {
                    hp_stamp_glass_rail(g, sm, cx, y, wz, kHpEdgeX0,
                                        kHpPostsX0);
                    hp_stamp_glass_rail(g, sm, cx + 1, y, wz, kHpEdgeX7,
                                        kHpPostsX7);
                }
                if (beamSlot) {
                    hp_stamp_pendant_boom(g, sm, cx, y, 7, 10);
                    hp_stamp_pendant_boom(g, sm, cx + 1, y, 16, 21);
                }
            }
        }
    }
}

void hp_stamp_phyto_box(MacroGrid& g, SubField<CellType>& sm, int ox, int oy,
                        int u0, int v0, int w, int d) {
    for (int dv = 0; dv < d; ++dv) {
        for (int du = 0; du < w; ++du) {
            const int x = ox + u0 + du;
            const int y = oy + v0 + dv;
            const bool edgeU = (du == 0 || du == w - 1);
            const bool edgeV = (dv == 0 || dv == d - 1);
            const bool corner = edgeU && edgeV;

            if (corner) {
                for (int z = 3; z <= 8; ++z) {
                    hp_clear_cell(g, sm, x, y, z);
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        put_bits(g, sm, x, y, z, wz, kHpFixture4x4,
                                 (z & 1) == 0 ? hp_mats().pipe_metal
                                              : hp_mats().tin);
                    }
                }
                hp_fill_cell(g, sm, x, y, 9, hp_mats().tin);
                continue;
            }

            hp_clear_cell(g, sm, x, y, 3);
            put_bits(g, sm, x, y, 3, 0, kHpAllBits, hp_mats().ceramic_tile);
            put_bits(g, sm, x, y, 3, 1, kHpRimBits, hp_mats().ceramic_tile);
            put_bits(g, sm, x, y, 3, 2, kHpRimBits, hp_mats().ceramic_tile);
            put_bits(g, sm, x, y, 3, 3, kHpRimBits, hp_mats().white_ceramic_tile);
            put_bits(g, sm, x, y, 3, 1, kHpCoreBits, hp_mats().soil);
            put_bits(g, sm, x, y, 3, 2, kHpCoreBits, hp_mats().soil);
            put_bits(g, sm, x, y, 3, 3, kHpCoreBits, hp_mats().soil);

            for (int z = 4; z <= 8; ++z) {
                hp_clear_cell(g, sm, x, y, z);
                if (z == 6) {
                    put_bits(g, sm, x, y, z, 0, kHpAllBits, hp_mats().tin);
                    put_bits(g, sm, x, y, z, 0, kHpFixture4x4,
                             hp_mats().neon_tube);
                    put_bits(g, sm, x, y, z, 1, kHpRimBits,
                             hp_mats().ceramic_tile);
                    put_bits(g, sm, x, y, z, 2, kHpRimBits,
                             hp_mats().ceramic_tile);
                    put_bits(g, sm, x, y, z, 1, kHpCoreBits, hp_mats().soil);
                    put_bits(g, sm, x, y, z, 2, kHpCoreBits, hp_mats().soil);
                }
                const bool sideGlass =
                    (edgeU && (dv == 1 || dv == d - 2)) ||
                    (edgeV && (du == 1 || du == w - 2));
                if (sideGlass) {
                    hp_stamp_thin_wall(g, sm, x, y, z, edgeU ? 0 : 1,
                                       hp_mats().glass);
                }
            }

            hp_clear_cell(g, sm, x, y, 9);
            const bool isCenter = !edgeU && !edgeV;
            put_bits(g, sm, x, y, 9, 0, kHpAllBits,
                     isCenter ? hp_mats().neon_tube : hp_mats().glass);
            if (!isCenter) {
                put_bits(g, sm, x, y, 9, 0, kHpFixture4x4,
                         hp_mats().neon_tube);
            }
            put_bits(g, sm, x, y, 9, 1, kHpAllBits, hp_mats().tin);
        }
    }
}

void hp_stamp_phytotron_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                            int oy) {
    for (int v = 5; v <= 27; ++v) {
        for (int u = 5; u <= 27; ++u) {
            const bool onCross = (u >= 14 && u <= 18) || (v >= 14 && v <= 18);
            const bool isCanal =
                (u == 16) && (v >= 7 && v <= 25) && !(v >= 15 && v <= 17);
            const bool isCurb =
                (u == 15 || u == 17) && (v >= 6 && v <= 26) &&
                !(v >= 15 && v <= 17);
            if (isCanal) {
                const bool bridge = (v == 11 || v == 21);
                hp_stamp_trough_cell(g, sm, ox + u, oy + v, bridge);
            } else if (isCurb) {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kHpAllBits,
                         hp_mats().ceramic_tile);
            } else if (onCross) {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kHpAllBits,
                         hp_mats().terrazzo);
            } else {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kHpAllBits,
                         hp_mats().white_ceramic_tile);
            }
        }
    }

    hp_stamp_phyto_box(g, sm, ox, oy, 8, 8, 5, 5);
    hp_stamp_phyto_box(g, sm, ox, oy, 19, 8, 5, 5);
    hp_stamp_phyto_box(g, sm, ox, oy, 8, 19, 5, 5);
    hp_stamp_phyto_box(g, sm, ox, oy, 19, 19, 5, 5);

    const int wz = kHpTierWalkZ[1];
    for (int v = 14; v <= 18; ++v) {
        for (int u = 14; u <= 18; ++u) {
            hp_stamp_mezzanine_deck(g, sm, ox + u, oy + v, wz, true);
        }
    }
    for (int u = 2; u <= 13; ++u) {
        hp_stamp_mezzanine_deck(g, sm, ox + u, oy + 15, wz, u >= 11);
        hp_stamp_mezzanine_deck(g, sm, ox + u, oy + 16, wz, u >= 11);
        hp_stamp_glass_rail(g, sm, ox + u, oy + 15, wz, kHpEdgeY0, kHpPostsY0);
        hp_stamp_glass_rail(g, sm, ox + u, oy + 16, wz, kHpEdgeY7, kHpPostsY7);
    }
    for (int u = 19; u <= 31; ++u) {
        hp_stamp_mezzanine_deck(g, sm, ox + u, oy + 15, wz, u <= 21);
        hp_stamp_mezzanine_deck(g, sm, ox + u, oy + 16, wz, u <= 21);
        hp_stamp_glass_rail(g, sm, ox + u, oy + 15, wz, kHpEdgeY0, kHpPostsY0);
        hp_stamp_glass_rail(g, sm, ox + u, oy + 16, wz, kHpEdgeY7, kHpPostsY7);
    }
    for (int v = 2; v <= 13; ++v) {
        hp_stamp_mezzanine_deck(g, sm, ox + 15, oy + v, wz, v >= 11);
        hp_stamp_mezzanine_deck(g, sm, ox + 16, oy + v, wz, v >= 11);
        hp_stamp_glass_rail(g, sm, ox + 15, oy + v, wz, kHpEdgeX0, kHpPostsX0);
        hp_stamp_glass_rail(g, sm, ox + 16, oy + v, wz, kHpEdgeX7, kHpPostsX7);
    }
    for (int v = 19; v <= 31; ++v) {
        hp_stamp_mezzanine_deck(g, sm, ox + 15, oy + v, wz, v <= 21);
        hp_stamp_mezzanine_deck(g, sm, ox + 16, oy + v, wz, v <= 21);
        hp_stamp_glass_rail(g, sm, ox + 15, oy + v, wz, kHpEdgeX0, kHpPostsX0);
        hp_stamp_glass_rail(g, sm, ox + 16, oy + v, wz, kHpEdgeX7, kHpPostsX7);
    }

    for (int p : {10, 22}) {
        hp_stamp_pendant_boom(g, sm, ox + p, oy + 15, 7, 10);
        hp_stamp_pendant_boom(g, sm, ox + 15, oy + p, 7, 10);
        hp_stamp_pendant_boom(g, sm, ox + p, oy + 16, 16, 20);
        hp_stamp_pendant_boom(g, sm, ox + 16, oy + p, 16, 21);
    }
}

void hp_stamp_nursery_stair_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                                int oy) {
    for (int v = 5; v <= 27; ++v) {
        for (int u = 5; u <= 27; ++u) {
            const bool isBasin =
                (u >= 16 && u <= 19) && (v >= 7 && v <= 10);
            const bool isCurb =
                (u == 15 || u == 20) && (v >= 6 && v <= 11);
            if (isBasin) {
                hp_stamp_trough_cell(g, sm, ox + u, oy + v, false);
            } else if (isCurb) {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kHpAllBits,
                         hp_mats().ceramic_tile);
            } else if ((u >= 20 && v >= 18) || (v == 15 || v == 16)) {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kHpAllBits,
                         hp_mats().terrazzo);
            } else {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kHpAllBits,
                         hp_mats().white_ceramic_tile);
            }
        }
    }

    for (int u : {15, 20}) {
        for (int v : {6, 11}) {
            for (int z = 2; z <= 14; ++z)
                hp_fill_cell(g, sm, ox + u, oy + v, z,
                             (z & 3) == 0 ? hp_mats().ceramic_tile
                                          : hp_mats().painted_concrete);
        }
    }

    for (int v = 6; v <= 11; ++v) {
        for (int u = 15; u <= 20; ++u) {
            const bool edge = (u == 15 || u == 20 || v == 6 || v == 11);
            const bool corner = (u == 15 || u == 20) && (v == 6 || v == 11);
            if (edge) {
                hp_fill_cell(g, sm, ox + u, oy + v, 10,
                             hp_mats().painted_concrete);
                hp_fill_cell(g, sm, ox + u, oy + v, 14, hp_mats().tin);
            } else {
                hp_clear_cell(g, sm, ox + u, oy + v, 10);
                put_bits(g, sm, ox + u, oy + v, 10, 6, kHpAllBits,
                         hp_mats().glass);
                put_bits(g, sm, ox + u, oy + v, 10, 7, kHpAllBits,
                         hp_mats().glass);
                hp_clear_cell(g, sm, ox + u, oy + v, 14);
                put_bits(g, sm, ox + u, oy + v, 14, 0, kHpAllBits,
                         hp_mats().glass);
            }
            for (int z = 11; z <= 13; ++z) {
                if (corner) {
                    hp_fill_cell(g, sm, ox + u, oy + v, z,
                                 hp_mats().pipe_metal);
                } else if (u == 15 || u == 20) {
                    hp_clear_cell(g, sm, ox + u, oy + v, z);
                    hp_stamp_thin_wall(g, sm, ox + u, oy + v, z, 0,
                                       hp_mats().glass);
                } else if (v == 6 || v == 11) {
                    hp_clear_cell(g, sm, ox + u, oy + v, z);
                    hp_stamp_thin_wall(g, sm, ox + u, oy + v, z, 1,
                                       hp_mats().glass);
                } else {
                    hp_clear_cell(g, sm, ox + u, oy + v, z);
                }
            }
        }
    }

    for (int v = 20; v <= 24; ++v) {
        for (int u = 14; u <= 18; ++u) {
            const int x = ox + u;
            const int y = oy + v;
            hp_clear_cell(g, sm, x, y, 3);
            put_bits(g, sm, x, y, 3, 0, kHpAllBits, hp_mats().ceramic_tile);
            put_bits(g, sm, x, y, 3, 1, kHpRimBits, hp_mats().ceramic_tile);
            put_bits(g, sm, x, y, 3, 2, kHpRimBits, hp_mats().white_ceramic_tile);
            put_bits(g, sm, x, y, 3, 1, kHpCoreBits, hp_mats().soil);
            put_bits(g, sm, x, y, 3, 2, kHpCoreBits, hp_mats().soil);
        }
    }

    const int x0 = ox + 6;
    const int y0 = oy + 14;
    for (int f = 0; f < 4; ++f) {
        const int wz = kHpTierWalkZ[0] + 2 * f;
        const bool goPosX = (f & 1) == 0;
        const int landX = goPosX ? x0 : (x0 + 6);

        for (int dy = 0; dy < 4; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6, kHpAllBits,
                         hp_mats().concrete);
                put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7, kHpAllBits,
                         hp_mats().terrazzo);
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

            for (int row = 0; row < 2; ++row) {
                for (int th = topH - 1; th <= topH; ++th) {
                    const CellType mat = th == topH ? hp_mats().terrazzo
                                                    : hp_mats().painted_concrete;
                    put_bits(g, sm, fx, laneY + row, wrap_macro(th >> 3),
                             th & 7, colMask, mat);
                }
            }
        }
    }

    const int topZ = kHpTierWalkZ[1];
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 6, kHpAllBits,
                     hp_mats().concrete);
            put_bits(g, sm, x0 + dx, y0 + dy, topZ - 1, 7, kHpAllBits,
                     hp_mats().terrazzo);
        }
    }

    for (int v = 2; v <= 13; ++v) {
        hp_stamp_mezzanine_deck(g, sm, ox + 6, oy + v, topZ, v == 6 || v == 11);
        hp_stamp_mezzanine_deck(g, sm, ox + 7, oy + v, topZ, v == 6 || v == 11);
        hp_stamp_glass_rail(g, sm, ox + 6, oy + v, topZ, kHpEdgeX0, kHpPostsX0);
        hp_stamp_glass_rail(g, sm, ox + 7, oy + v, topZ, kHpEdgeX7, kHpPostsX7);
    }
    for (int v = 18; v <= 31; ++v) {
        hp_stamp_mezzanine_deck(g, sm, ox + 6, oy + v, topZ,
                                v == 19 || v == 20);
        hp_stamp_mezzanine_deck(g, sm, ox + 7, oy + v, topZ,
                                v == 19 || v == 20);
        if (v != 19 && v != 20) {
            hp_stamp_glass_rail(g, sm, ox + 6, oy + v, topZ, kHpEdgeX0,
                                kHpPostsX0);
            hp_stamp_glass_rail(g, sm, ox + 7, oy + v, topZ, kHpEdgeX7,
                                kHpPostsX7);
        }
    }
    for (int u = 2; u <= 5; ++u) {
        hp_stamp_mezzanine_deck(g, sm, ox + u, oy + 15, topZ, u == 5);
        hp_stamp_mezzanine_deck(g, sm, ox + u, oy + 16, topZ, u == 5);
        hp_stamp_glass_rail(g, sm, ox + u, oy + 15, topZ, kHpEdgeY0,
                            kHpPostsY0);
        hp_stamp_glass_rail(g, sm, ox + u, oy + 16, topZ, kHpEdgeY7,
                            kHpPostsY7);
    }
    for (int u = 8; u <= 31; ++u) {
        hp_stamp_mezzanine_deck(g, sm, ox + u, oy + 19, topZ, u >= 21);
        hp_stamp_mezzanine_deck(g, sm, ox + u, oy + 20, topZ, u >= 21);
        if (u < 21 || u > 25) {
            hp_stamp_glass_rail(g, sm, ox + u, oy + 19, topZ, kHpEdgeY0,
                                kHpPostsY0);
            hp_stamp_glass_rail(g, sm, ox + u, oy + 20, topZ, kHpEdgeY7,
                                kHpPostsY7);
        }
    }

    hp_stamp_pendant_boom(g, sm, ox + 17, oy + 15, 7, 10);
    hp_stamp_pendant_boom(g, sm, ox + 17, oy + 19, 16, 21);
    hp_stamp_pendant_boom(g, sm, ox + 10, oy + 22, 16, 20);
}

void hp_pour_irrigation(World& world, const HpPlan& plan) {
    const CellType cWater = hp_mats().water;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const HpBayPlan& bp = plan.bays[by][bx];
            if (bp.isPhytotron) {
                for (int v = 7; v <= 25; ++v) {
                    if ((v >= 15 && v <= 17) || v == 11 || v == 21) continue;
                    hp_fill_liquid_layers(world, ox + 16, oy + v, 2, 5, 6,
                                          cWater);
                }
            } else {
                for (int v = 7; v <= 10; ++v) {
                    for (int u = 16; u <= 19; ++u) {
                        hp_fill_liquid_layers(world, ox + u, oy + v, 2, 5, 6,
                                              cWater);
                    }
                }
                for (int z = 11; z <= 12; ++z) {
                    for (int v = 7; v <= 10; ++v) {
                        for (int u = 16; u <= 19; ++u) {
                            hp_fill_liquid_cell(world, ox + u, oy + v, z,
                                                cWater);
                        }
                    }
                }
            }
        }
    }
}

void hp_fill_declared(std::uint8_t role, std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0u; i < kVerbCount; ++i) decl[i] = 0;
    switch (role) {
        case kHpRoleBioAirlock:
            decl[kVerbShelter] = 18;
            decl[kVerbStore] = 12;
            break;
        case kHpRolePhytoLab:
            decl[kVerbStore] = 18;
            decl[kVerbSocial] = 10;
            break;
        case kHpRolePumpStation:
            decl[kVerbStore] = 16;
            decl[kVerbDrink] = 10;
            break;
        case kHpRoleSanitaryBlock:
            decl[kVerbDrink] = 18;
            decl[kVerbToilet] = 20;
            break;
        case kHpRoleAgroDispatch:
            decl[kVerbShelter] = 16;
            decl[kVerbSocial] = 14;
            decl[kVerbStore] = 12;
            break;
        case kHpRoleBioCanteen:
            decl[kVerbEat] = 18;
            decl[kVerbDrink] = 16;
            decl[kVerbSocial] = 12;
            break;
        case kHpRoleAgronomistBunk:
            decl[kVerbSleep] = 22;
            decl[kVerbSocial] = 10;
            break;
        default:
            decl[kVerbStore] = 10;
            break;
    }
}

bool hp_role_hermetic(std::uint8_t role) {
    return role == kHpRoleBioAirlock || role == kHpRoleAgroDispatch;
}

}

void hydroponics_declare_rules(World& world, int, const FloorSpec&,
                               std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kHydroponicsGravity;
}

void hydroponics_apply_rules(World& world, int number, const FloorSpec&,
                             std::uint32_t seed) {
    HpPlan plan;
    hp_build_plan(plan, seed, number);
    hp_pour_irrigation(world, plan);
}

void generate_hydroponics_floor(World& world, int number, const FloorSpec&,
                                std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();

    HpPlan plan;
    hp_build_plan(plan, seed, number);

    sm.reserve_pages(240000);
    hp_stamp_base_strata(g, sm);
    hp_stamp_conservatory_vault(g, sm);

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            hp_stamp_tower(g, sm, cx, cy, kHpTowerHalf,
                           hp_is_lift_tower(nx, ny), true, true, true, true,
                           plan.towerRole[ny][nx]);
        }
    }

    hp_stamp_sanitary_arteries(g, sm);

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const HpBayPlan& bp = plan.bays[by][bx];
            if (bp.isPhytotron) {
                hp_stamp_phytotron_bay(g, sm, ox, oy);
            } else {
                hp_stamp_nursery_stair_bay(g, sm, ox, oy);
                hp_stamp_tower(g, sm, ox + 23, oy + 24, 3, false, false, false,
                               false, true, bp.annexRole);
            }
        }
    }
}

std::uint32_t hydroponics_doorways(int number, std::uint32_t seed,
                                   std::vector<Doorway>& out) {
    HpPlan plan;
    hp_build_plan(plan, seed, number);

    const SubMask leafX = hp_wall_section(0);
    const SubMask leafY = hp_wall_section(1);
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            for (int t = 0; t < kHpTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kHpTierWalkZ[t]);
                out.push_back(Doorway{hp_w8(cx + kHpTowerHalf), hp_w8(cy), cz,
                                      2u, 0u, leafX});
                out.push_back(Doorway{hp_w8(cx - kHpTowerHalf), hp_w8(cy), cz,
                                      2u, 0u, leafX});
                out.push_back(Doorway{hp_w8(cx), hp_w8(cy + kHpTowerHalf), cz,
                                      2u, 1u, leafY});
                out.push_back(Doorway{hp_w8(cx), hp_w8(cy - kHpTowerHalf), cz,
                                      2u, 1u, leafY});
                n += 4u;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (plan.bays[by][bx].isPhytotron) continue;
            for (int t = 0; t < kHpTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kHpTierWalkZ[t]);
                out.push_back(Doorway{hp_w8(ox + 23), hp_w8(oy + 21), cz, 2u,
                                      1u, leafY});
                ++n;
            }
        }
    }
    return n;
}

std::uint32_t hydroponics_rooms(int number, std::uint32_t seed, FloorRooms& out,
                                const FloorSpec* spec) {
    HpPlan plan;
    hp_build_plan(plan, seed, number);

    std::int16_t decl[kVerbCount] = {};
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            const bool lift = hp_is_lift_tower(nx, ny);
            for (int t = 0; t < kHpTierCount; ++t) {
                const std::uint8_t role = plan.towerRole[ny][nx][t];
                hp_fill_declared(role, decl);
                const std::uint16_t tag =
                    hp_role_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kHpTierWalkZ[t]);
                if (lift) {
                    const RoomBox ring[4] = {
                        RoomBox{hp_w8(cx - 3), hp_w8(cy - 3), z0, 7u, 2u,
                                kHpRoomH},
                        RoomBox{hp_w8(cx - 3), hp_w8(cy + 2), z0, 7u, 2u,
                                kHpRoomH},
                        RoomBox{hp_w8(cx - 3), hp_w8(cy - 1), z0, 2u, 3u,
                                kHpRoomH},
                        RoomBox{hp_w8(cx + 2), hp_w8(cy - 1), z0, 2u, 3u,
                                kHpRoomH},
                    };
                    if (room_declare(out, ring, 4, tag, owner, decl) != kNoRoom)
                        ++n;
                } else {
                    const RoomBox box{hp_w8(cx - kHpTowerIn),
                                      hp_w8(cy - kHpTowerIn), z0, 7u, 7u,
                                      kHpRoomH};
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
            const HpBayPlan& bp = plan.bays[by][bx];
            if (bp.isPhytotron) continue;
            for (int t = 0; t < kHpTierCount; ++t) {
                const std::uint8_t role = bp.annexRole[t];
                hp_fill_declared(role, decl);
                const std::uint16_t tag =
                    hp_role_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner =
                    floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kHpTierWalkZ[t]);
                const RoomBox box{hp_w8(ox + 21), hp_w8(oy + 22), z0, 5u, 5u,
                                  kHpRoomH};
                if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom)
                    ++n;
            }
        }
    }
    return n;
}

}
