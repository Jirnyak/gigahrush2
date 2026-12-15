#include "game/floors/collector/collector.h"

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

struct CollectorMats {
    CellType acid;
    CellType asbestos_slate;
    CellType asphalt;
    CellType brick;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType factory_wall;
    CellType fuel;
    CellType glass;
    CellType neon_tube;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType plastic;
    CellType rubber;
    CellType rubber_floor;
    CellType rust;
    CellType slab_tan;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
    CellType white_ceramic_tile;
    CellType wood;
};

const CollectorMats& mats() {
    static const CollectorMats m{
        material_row("acid"),
        material_row("asbestos_slate"),
        material_row("asphalt"),
        material_row("brick"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("factory_wall"),
        material_row("fuel"),
        material_row("glass"),
        material_row("neon_tube"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("plastic"),
        material_row("rubber"),
        material_row("rubber_floor"),
        material_row("rust"),
        material_row("slab_tan"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water"),
        material_row("white_ceramic_tile"),
        material_row("wood")};
    return m;
}

inline constexpr int kDim = kMacroDim;
inline constexpr int kTierCount = 2;
inline constexpr int kTierWalkZ[kTierCount] = {3, 13};
inline constexpr int kRoomH = 3;
inline constexpr int kVaultCeilZ = 26;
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
    kRoleLiftCaisson = 0,
    kRoleHermeticAirlock = 1,
    kRoleSluiceDispatch = 2,
    kRolePumpSanitary = 3,
    kRolePlumberWorkshop = 4,
    kRoleFilterStation = 5,
    kRoleCrewBunk = 6,
};

struct CollectorBayPlan {
    bool isHydroSilo = false;
    std::uint8_t tankFluid = 0;
    std::uint8_t canalFluid = 0;
    std::uint8_t gateStyle = 0;
    std::uint8_t annexRole[kTierCount] = {};
};

struct CollectorPlan {
    std::uint32_t salt = 0;
    std::uint8_t towerRole[kLatticeDim][kLatticeDim][kTierCount] = {};
    CollectorBayPlan bays[kLatticeDim][kLatticeDim];
};

void build_collector_plan(CollectorPlan& p, std::uint32_t seed, int number) {
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0xC011EC7u);
    if (p.salt == 0u) p.salt = 0xC011EC7u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const bool lift = is_lift_tower(nx, ny);
            for (int t = 0; t < kTierCount; ++t) {
                if (lift) {
                    p.towerRole[ny][nx][t] = kRoleLiftCaisson;
                    continue;
                }
                const std::uint32_t h = hash_u32(
                    p.salt ^
                    static_cast<std::uint32_t>((ny * 19 + nx * 7 + t * 29) *
                                               2654435761u));
                const int slot = (nx + ny + static_cast<int>(h & 3u)) % 3;
                if (t == 0) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kRoleHermeticAirlock
                        : (slot == 1 ? kRolePumpSanitary : kRolePlumberWorkshop);
                } else {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kRoleSluiceDispatch
                        : (slot == 1 ? kRoleFilterStation : kRoleCrewBunk);
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            CollectorBayPlan& bp = p.bays[by][bx];
            const std::uint32_t h = hash_u32(
                p.salt ^ 0xD4A14E7u ^
                static_cast<std::uint32_t>((by * 17 + bx * 11) * 0x85EBCA6Bu));
            bp.isHydroSilo = ((bx + by) & 1) == 0;
            bp.tankFluid = static_cast<std::uint8_t>((bx + by * 2 + static_cast<int>(h & 3u)) % 3);
            bp.canalFluid = static_cast<std::uint8_t>((h >> 2) % 3u);
            bp.gateStyle = static_cast<std::uint8_t>((h >> 4) & 1u);
            for (int t = 0; t < kTierCount; ++t) {
                const std::uint32_t rh =
                    hash_u32(h ^ (static_cast<std::uint32_t>(t) * 0x27220A95u));
                if (t == 0) {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kRolePlumberWorkshop
                                                      : kRolePumpSanitary;
                } else {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kRoleSluiceDispatch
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

void stamp_collector_portal_wall(MacroGrid& g, SubField<CellType>& sm, int x,
                                 int y, int z, int axis, int wz0, int d,
                                 int inW) {
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    const int ad = d < 0 ? -d : d;
    if (z == wz0) {
        const int curbTop = ad == inW ? 2 : 1;
        for (int wz = 0; wz < curbTop; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().ceramic_tile);
        put_bits(g, sm, x, y, z, curbTop, pat, mats().tread);
        for (int wz = curbTop + 1; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
    } else if (z == wz0 + 1) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
    } else if (d == 0) {
        for (int wz = 0; wz <= 4; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
        put_bits(g, sm, x, y, z, 5, pat, mats().pipe_metal);
        for (int wz = 6; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().painted_concrete);
    } else {
        const int glassTop = ad == 1 ? 4 : (ad == 2 ? 3 : 1);
        for (int wz = 0; wz <= glassTop; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
        put_bits(g, sm, x, y, z, glassTop + 1, pat, mats().pipe_metal);
        for (int wz = glassTop + 2; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().painted_concrete);
    }
}

void stamp_collector_open_colonnade(MacroGrid& g, SubField<CellType>& sm,
                                    int x, int y, int z, int axis, int wz0,
                                    int d, int inW, bool hasDoor) {
    const int ad = d < 0 ? -d : d;
    if (ad == inW) {
        stamp_collector_portal_wall(g, sm, x, y, z, axis, wz0, d, inW);
        return;
    }
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    if (d == 0 && hasDoor) {
        if (z == wz0 + 2) {
            put_bits(g, sm, x, y, z, 5, pat, mats().pipe_metal);
            for (int wz = 6; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, pat, mats().painted_concrete);
        }
        return;
    }
    if (z == wz0) {
        put_bits(g, sm, x, y, z, 0, pat, mats().ceramic_tile);
        put_bits(g, sm, x, y, z, 1, pat, mats().tread);
    } else if (z == wz0 + 2) {
        const int beamBot = ad <= 1 ? 5 : 4;
        put_bits(g, sm, x, y, z, beamBot, pat, mats().pipe_metal);
        for (int wz = beamBot + 1; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().painted_concrete);
    }
}

void stamp_catwalk_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                        int walkZ, bool solidDeck) {
    const int fz = walkZ - 1;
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

void stamp_pendant_boom(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                        int lampBaseZ, int topAnchorZ) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampBaseZ, wz, kFixture4x4, mats().tin);
    for (int z = lampBaseZ + 1; z < topAnchorZ; ++z) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kConduit2x2, mats().pipe_metal);
    }
}

void stamp_base_strata(MacroGrid& g, SubField<CellType>& sm) {
    const CellType baseMat = mats().dirty_concrete;
    const CellType rockMat = mats().concrete;
    for (int z = 0; z < kDim; ++z) {
        if (z <= 2) {
            for (int y = 0; y < kDim; ++y)
                for (int x = 0; x < kDim; ++x) g.fill_cell(x, y, z, baseMat);
        } else if (z >= kVaultCeilZ) {
            for (int y = 0; y < kDim; ++y)
                for (int x = 0; x < kDim; ++x) g.fill_cell(x, y, z, rockMat);
        } else {
            for (int y = 0; y < kDim; ++y)
                for (int x = 0; x < kDim; ++x) g.clear_cell(x, y, z);
        }
    }
    for (int y = 0; y < kDim; ++y) {
        for (int x = 0; x < kDim; ++x) {
            const bool rib = ((x & 7) == 0) || ((y & 7) == 0);
            put_bits(g, sm, x, y, 2, 7, kAllBits,
                     rib ? mats().slab_tan : mats().dirty_concrete);
        }
    }
}

void stamp_vault_and_gantries(MacroGrid& g, SubField<CellType>& sm) {
    const CellType ribMat = mats().concrete;
    const CellType beamMat = mats().painted_concrete;
    const CellType brickMat = mats().brick;
    const CellType pipeMat = mats().pipe_metal;
    const CellType neonMat = mats().neon_tube;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);

            for (int v = 5; v <= 27; ++v) {
                const int dv = v - 16;
                const int adv = dv < 0 ? -dv : dv;
                const bool ribV = (v == 6 || v == 12 || v == 20 || v == 26);
                for (int u = 5; u <= 27; ++u) {
                    const int du = u - 16;
                    const int adu = du < 0 ? -du : du;
                    const bool ribU = (u == 6 || u == 12 || u == 20 || u == 26);
                    const int vaultBot = (adu >= 10 || adv >= 10)
                        ? 22
                        : ((adu >= 7 && adv >= 7) ? 23 : 24);
                    const bool isRib = ribU || ribV;
                    const int lowZ =
                        (isRib && vaultBot > 22) ? (vaultBot - 1) : vaultBot;
                    for (int z = lowZ; z < kVaultCeilZ; ++z) {
                        const CellType mat = z == lowZ
                            ? (isRib ? brickMat : beamMat)
                            : ribMat;
                        fill_cell_clean(g, sm, ox + u, oy + v, z, mat);
                    }
                    const bool lightPocket = !isRib &&
                        ((u == 10 || u == 22) && (v >= 9 && v <= 23) &&
                         ((v & 1) == 0)) ||
                        (!isRib && (v == 10 || v == 22) &&
                         (u >= 9 && u <= 23) && ((u & 1) == 0));
                    if (lightPocket) {
                        put_bits(g, sm, ox + u, oy + v, lowZ, 0, kFixture4x4,
                                 neonMat);
                    } else if ((u == 12 || u == 20) && !ribV) {
                        put_bits(g, sm, ox + u, oy + v, lowZ, 0, kWallX34,
                                 pipeMat);
                    } else if ((v == 12 || v == 20) && !ribU) {
                        put_bits(g, sm, ox + u, oy + v, lowZ, 0, kWallY34,
                                 pipeMat);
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
                    const int botZ = ady == 2 ? 22 : (ady == 1 ? 23 : 24);
                    const int lowZ =
                        (isRib && botZ > 22) ? (botZ - 1) : botZ;
                    for (int z = lowZ; z < kVaultCeilZ; ++z) {
                        fill_cell_clean(g, sm, cx + u, cy + dy, z,
                                        z == lowZ ? (isRib ? brickMat : beamMat)
                                                  : ribMat);
                    }
                    if (!isRib && ady == 0) {
                        put_bits(g, sm, cx + u, cy + dy, lowZ, 0, kFixture4x4,
                                 neonMat);
                    }
                }
            }

            for (int v = 5; v <= 27; ++v) {
                const bool isRib =
                    (v == 8 || v == 12 || v == 16 || v == 20 || v == 24);
                for (int dx = -2; dx <= 2; ++dx) {
                    const int adx = dx < 0 ? -dx : dx;
                    const int botZ = adx == 2 ? 22 : (adx == 1 ? 23 : 24);
                    const int lowZ =
                        (isRib && botZ > 22) ? (botZ - 1) : botZ;
                    for (int z = lowZ; z < kVaultCeilZ; ++z) {
                        fill_cell_clean(g, sm, cx + dx, cy + v, z,
                                        z == lowZ ? (isRib ? brickMat : beamMat)
                                                  : ribMat);
                    }
                    if (!isRib && adx == 0) {
                        put_bits(g, sm, cx + dx, cy + v, lowZ, 0, kFixture4x4,
                                 neonMat);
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
    const CellType wallMat = mats().concrete;
    const CellType darkMat = mats().dirty_concrete;
    const CellType pipeMat = mats().pipe_metal;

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
                                        isSubFloor ? darkMat : wallMat);
                        continue;
                    }
                    if (isSubFloor) {
                        fill_cell_clean(g, sm, cx + dx, cy + dy, z, darkMat);
                    } else if (isTierCeil) {
                        const int adx = dx < 0 ? -dx : dx;
                        const int ady = dy < 0 ? -dy : dy;
                        const bool beam = (dx == 0 || dy == 0 || adx == inW ||
                                           ady == inW);
                        fill_cell_clean(g, sm, cx + dx, cy + dy, z,
                                        beam ? mats().painted_concrete
                                             : mats().glass);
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
                        fill_cell_clean(g, sm, cx + dx, cy + dy, z, wallMat);
                    } else {
                        clear_cell_and_page(g, sm, cx + dx, cy + dy, z);
                    }
                }
            }
            if (z == wz0) {
                CellType flMat = mats().rubber_floor;
                if (role == kRoleSluiceDispatch || role == kRoleLiftCaisson)
                    flMat = mats().terrazzo;
                else if (role == kRolePumpSanitary || role == kRoleFilterStation)
                    flMat = mats().ceramic_tile;
                else if (role == kRolePlumberWorkshop)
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
                fill_cell_clean(g, sm, cx + sx, cy + sy, z, darkMat);
            }
        }

        const bool inDoorZ = activeTier >= 0 &&
                             (z == kTierWalkZ[activeTier] ||
                              z == kTierWalkZ[activeTier] + 1);
        const bool isHermRole = activeTier >= 0 &&
                                (roles[activeTier] == kRoleLiftCaisson ||
                                 roles[activeTier] == kRoleHermeticAirlock ||
                                 roles[activeTier] == kRoleSluiceDispatch);
        (void)glassWin;

        const bool isFloorSlabZ = (z == 2 || z == 12);
        if (isFloorSlabZ) {
            for (int d = -inW; d <= inW; ++d) {
                fill_cell_clean(g, sm, cx + halfW, cy + d, z, darkMat);
                fill_cell_clean(g, sm, cx - halfW, cy + d, z, darkMat);
                fill_cell_clean(g, sm, cx + d, cy + halfW, z, darkMat);
                fill_cell_clean(g, sm, cx + d, cy - halfW, z, darkMat);
            }
        } else if (activeTier < 0) {
            const bool isBandZ = (z == 6 || z == 11 || z == 16 || z == 25);
            for (int d = -inW; d <= inW; ++d) {
                clear_cell_and_page(g, sm, cx + halfW, cy + d, z);
                clear_cell_and_page(g, sm, cx - halfW, cy + d, z);
                clear_cell_and_page(g, sm, cx + d, cy + halfW, z);
                clear_cell_and_page(g, sm, cx + d, cy - halfW, z);
                if (isBandZ) {
                    const CellType bandMat =
                        (z & 3) == 0 ? pipeMat : mats().painted_concrete;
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
                        stamp_collector_portal_wall(g, sm, wx, wy, z, axis, wz0,
                                                    d, inW);
                    } else {
                        stamp_collector_open_colonnade(g, sm, wx, wy, z, axis,
                                                       wz0, d, inW, hasDoor);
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
                put_bits(g, sm, cx + halfW, cy, z, 6, kAllBits, darkMat);
                put_bits(g, sm, cx + halfW, cy, z, 7, kAllBits, mats().tread);
            }
            if (westDoor) {
                put_bits(g, sm, cx - halfW, cy, z, 6, kAllBits, darkMat);
                put_bits(g, sm, cx - halfW, cy, z, 7, kAllBits, mats().tread);
            }
            if (northDoor) {
                put_bits(g, sm, cx, cy + halfW, z, 6, kAllBits, darkMat);
                put_bits(g, sm, cx, cy + halfW, z, 7, kAllBits, mats().tread);
            }
            if (southDoor) {
                put_bits(g, sm, cx, cy - halfW, z, 6, kAllBits, darkMat);
                put_bits(g, sm, cx, cy - halfW, z, 7, kAllBits, mats().tread);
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
                put_bits(g, sm, x, cy, 2, 7, kAllBits, mats().rubber_floor);
                put_bits(g, sm, x, cy + 1, 2, 7, kGrateBars, mats().tread);

                const bool branchOpen =
                    (u == 12 || u == 13 || u == 15 || u == 16);
                const bool beamSlot = (u == 10 || u == 16 || u == 22);
                const int wz = kTierWalkZ[1];
                const bool endCap = (u == 5 || u == 27 || beamSlot);
                stamp_catwalk_cell(g, sm, x, cy, wz, endCap);
                stamp_catwalk_cell(g, sm, x, cy + 1, wz, endCap);
                if (!branchOpen) {
                    stamp_rail_bits(g, sm, x, cy, wz, kEdgeY0);
                    stamp_rail_bits(g, sm, x, cy + 1, wz, kEdgeY7);
                }
                if (beamSlot) {
                    stamp_pendant_boom(g, sm, x, cy, 7, 12);
                    stamp_pendant_boom(g, sm, x, cy + 1, 18, kVaultCeilZ);
                }
            }

            for (int v = 5; v <= 27; ++v) {
                const int y = cy + v;
                put_bits(g, sm, cx, y, 2, 7, kAllBits, mats().rubber_floor);
                put_bits(g, sm, cx + 1, y, 2, 7, kGrateBars, mats().tread);

                const bool sideOpen =
                    (v == 15 || v == 16 || v == 19 || v == 20);
                const bool beamSlot = (v == 10 || v == 16 || v == 22);
                const int wz = kTierWalkZ[1];
                const bool endCap = (v == 5 || v == 27 || beamSlot);
                stamp_catwalk_cell(g, sm, cx, y, wz, endCap);
                stamp_catwalk_cell(g, sm, cx + 1, y, wz, endCap);
                if (!sideOpen) {
                    stamp_rail_bits(g, sm, cx, y, wz, kEdgeX0);
                    stamp_rail_bits(g, sm, cx + 1, y, wz, kEdgeX7);
                }
                if (beamSlot) {
                    stamp_pendant_boom(g, sm, cx, y, 7, 12);
                    stamp_pendant_boom(g, sm, cx + 1, y, 18, kVaultCeilZ);
                }
            }
        }
    }
}

void stamp_canal_step_ramp(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int stepDirX, int stepDirY) {
    clear_cell_and_page(g, sm, x, y, 2);
    for (int sz = 0; sz < 4; ++sz) {
        std::uint64_t mask = 0ull;
        for (int sy = 0; sy < kSubDim; ++sy) {
            for (int sx = 0; sx < kSubDim; ++sx) {
                const bool half = stepDirX != 0
                    ? (stepDirX > 0 ? sx >= 4 : sx < 4)
                    : (stepDirY > 0 ? sy >= 4 : sy < 4);
                if (half || sz < 2)
                    mask |= std::uint64_t{1} << (sy * kSubDim + sx);
            }
        }
        put_bits(g, sm, x, y, 2, sz, mask, mats().dirty_concrete);
    }
    for (int sz = 4; sz < 7; ++sz) {
        std::uint64_t mask = 0ull;
        for (int sy = 0; sy < kSubDim; ++sy) {
            for (int sx = 0; sx < kSubDim; ++sx) {
                const bool half = stepDirX != 0
                    ? (stepDirX > 0 ? sx >= 5 : sx < 3)
                    : (stepDirY > 0 ? sy >= 5 : sy < 3);
                if (half) mask |= std::uint64_t{1} << (sy * kSubDim + sx);
            }
        }
        put_bits(g, sm, x, y, 2, sz, mask,
                 sz == 6 ? mats().tread : mats().dirty_concrete);
    }
}

void stamp_hydro_silo_bay(MacroGrid& g, SubField<CellType>& sm, int ox, int oy,
                          const CollectorBayPlan& bp) {
    for (int v = 5; v <= 27; ++v) {
        for (int u = 5; u <= 27; ++u) {
            const bool inPromenade = (u >= 9 && u <= 23 && v >= 9 && v <= 23);
            const bool onCauseway =
                (u == 15 || u == 16 || v == 15 || v == 16);
            if (!inPromenade && !onCauseway) {
                clear_cell_and_page(g, sm, ox + u, oy + v, 2);
                put_bits(g, sm, ox + u, oy + v, 1, 7, kAllBits,
                         mats().dirty_concrete);
            } else if (onCauseway) {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits, mats().slab_tan);
            } else {
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits,
                         mats().ceramic_tile);
            }
        }
    }

    stamp_canal_step_ramp(g, sm, ox + 8, oy + 14, 0, 1);
    stamp_canal_step_ramp(g, sm, ox + 24, oy + 17, 0, -1);
    stamp_canal_step_ramp(g, sm, ox + 9, oy + 7, -1, 0);
    stamp_canal_step_ramp(g, sm, ox + 23, oy + 25, 1, 0);

    const int cSubX = 16 * kSubDim + 4;
    const int cSubY = 16 * kSubDim + 4;
    constexpr int rOut = 44;
    constexpr int rIn = 28;
    constexpr int rOut2 = rOut * rOut;
    constexpr int rIn2 = rIn * rIn;

    for (int z = 2; z < kVaultCeilZ; ++z) {
        const bool portalZ = (z >= 3 && z <= 5) || (z >= 13 && z <= 15);
        CellType mat = mats().concrete;
        if (z == 2) mat = bp.canalFluid == 1 ? mats().asphalt : mats().dirty_concrete;
        else if ((z & 3) == 0) mat = mats().pipe_metal;
        else if (z < 12) mat = mats().brick;
        else if (z >= 20) mat = mats().rust;

        for (int dv = -6; dv <= 6; ++dv) {
            const int v = 16 + dv;
            for (int du = -6; du <= 6; ++du) {
                const int u = 16 + du;
                const bool inPortal =
                    portalZ && (u == 15 || u == 16 || v == 15 || v == 16);
                const int minDx = u * kSubDim - cSubX;
                const int maxDx = minDx + 7;
                const int minDy = v * kSubDim - cSubY;
                const int maxDy = minDy + 7;
                const int farX = (minDx * minDx > maxDx * maxDx) ? minDx : maxDx;
                const int farY = (minDy * minDy > maxDy * maxDy) ? minDy : maxDy;
                const int nearX = (minDx <= 0 && maxDx >= 0)
                    ? 0
                    : (minDx > 0 ? minDx : maxDx);
                const int nearY = (minDy <= 0 && maxDy >= 0)
                    ? 0
                    : (minDy > 0 ? minDy : maxDy);
                const int farD2 = farX * farX + farY * farY;
                const int nearD2 = nearX * nearX + nearY * nearY;

                if (farD2 < rIn2) {
                    if (z == 2) {
                        clear_cell_and_page(g, sm, ox + u, oy + v, 2);
                        put_bits(g, sm, ox + u, oy + v, 1, 7, kAllBits,
                                 bp.canalFluid == 1 ? mats().rubber
                                                    : mats().ceramic_tile);
                    }
                    continue;
                }
                if (nearD2 > rOut2) continue;
                if (inPortal) {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                    continue;
                }
                if (nearD2 >= rIn2 && farD2 <= rOut2) {
                    fill_cell_clean(g, sm, ox + u, oy + v, z, mat);
                    continue;
                }

                std::uint64_t slice = 0ull;
                for (int sy = 0; sy < kSubDim; ++sy) {
                    const int dsy = v * kSubDim + sy - cSubY;
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        const int dsx = u * kSubDim + sx - cSubX;
                        const int d2 = dsx * dsx + dsy * dsy;
                        if (d2 >= rIn2 && d2 <= rOut2)
                            slice |= std::uint64_t{1} << (sy * kSubDim + sx);
                    }
                }
                if (slice != 0ull) {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, ox + u, oy + v, z, wz, slice, mat);
                } else if (z == 2) {
                    clear_cell_and_page(g, sm, ox + u, oy + v, 2);
                }
            }
        }
    }

    for (int v = 14; v <= 18; ++v) {
        for (int u = 14; u <= 18; ++u) {
            const bool edge = (u == 14 || u == 18 || v == 14 || v == 18);
            const bool corner = (u == 14 || u == 18) && (v == 14 || v == 18);
            if (edge) {
                fill_cell_clean(g, sm, ox + u, oy + v, 12, mats().asphalt);
                fill_cell_clean(g, sm, ox + u, oy + v, 16, mats().asphalt);
            } else {
                clear_cell_and_page(g, sm, ox + u, oy + v, 12);
                put_bits(g, sm, ox + u, oy + v, 12, 6, kAllBits, mats().glass);
                put_bits(g, sm, ox + u, oy + v, 12, 7, kAllBits, mats().glass);
                clear_cell_and_page(g, sm, ox + u, oy + v, 16);
                put_bits(g, sm, ox + u, oy + v, 16, 0, kAllBits, mats().rubber);
            }
            for (int z = 13; z <= 15; ++z) {
                if (corner) {
                    fill_cell_clean(g, sm, ox + u, oy + v, z,
                                    bp.tankFluid == 1
                                        ? mats().asphalt
                                        : mats().painted_concrete);
                } else if (u == 14 || u == 18) {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                    const CellType gMat = (bp.gateStyle != 0 && z == 13)
                        ? mats().plastic
                        : mats().glass;
                    stamp_thin_wall_cell(g, sm, ox + u, oy + v, z, 0, gMat);
                } else if (v == 14 || v == 18) {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                    const CellType gMat = (bp.gateStyle != 0 && z == 13)
                        ? mats().plastic
                        : mats().glass;
                    stamp_thin_wall_cell(g, sm, ox + u, oy + v, z, 1, gMat);
                } else {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                }
            }
        }
    }

    for (int s : {-1, 1}) {
        fill_cell_clean(g, sm, ox + 16 + s * 3, oy + 14, 12, mats().pipe_metal);
        fill_cell_clean(g, sm, ox + 16 + s * 3, oy + 18, 12, mats().pipe_metal);
        fill_cell_clean(g, sm, ox + 14, oy + 16 + s * 3, 12, mats().pipe_metal);
        fill_cell_clean(g, sm, ox + 18, oy + 16 + s * 3, 12, mats().pipe_metal);
    }

    const int wz = kTierWalkZ[1];
    for (int u = 8; u <= 24; ++u) {
        for (int v : {8, 9, 23, 24}) {
            stamp_catwalk_cell(g, sm, ox + u, oy + v, wz, true);
        }
    }
    for (int v = 10; v <= 22; ++v) {
        for (int u : {8, 9, 23, 24}) {
            stamp_catwalk_cell(g, sm, ox + u, oy + v, wz, true);
        }
    }
    for (int u = 2; u <= 12; ++u) {
        stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz, u >= 10);
        stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz, u >= 10);
    }
    for (int u = 20; u <= 31; ++u) {
        stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz, u <= 22);
        stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz, u <= 22);
    }
    for (int v = 2; v <= 12; ++v) {
        stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz, v >= 10);
        stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz, v >= 10);
    }
    for (int v = 20; v <= 31; ++v) {
        stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz, v <= 22);
        stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz, v <= 22);
    }

    stamp_rail_bits(g, sm, ox + 12, oy + 15, wz, kEdgeX7);
    stamp_rail_bits(g, sm, ox + 12, oy + 16, wz, kEdgeX7);
    stamp_rail_bits(g, sm, ox + 20, oy + 15, wz, kEdgeX0);
    stamp_rail_bits(g, sm, ox + 20, oy + 16, wz, kEdgeX0);
    stamp_rail_bits(g, sm, ox + 15, oy + 12, wz, kEdgeY7);
    stamp_rail_bits(g, sm, ox + 16, oy + 12, wz, kEdgeY7);
    stamp_rail_bits(g, sm, ox + 15, oy + 20, wz, kEdgeY0);
    stamp_rail_bits(g, sm, ox + 16, oy + 20, wz, kEdgeY0);

    for (int p : {9, 23}) {
        stamp_pendant_boom(g, sm, ox + p, oy + 15, 7, 12);
        stamp_pendant_boom(g, sm, ox + 15, oy + p, 7, 12);
        stamp_pendant_boom(g, sm, ox + p, oy + 16, 18, kVaultCeilZ);
        stamp_pendant_boom(g, sm, ox + 16, oy + p, 18, kVaultCeilZ);
    }
}

void stamp_canal_and_sluice_bay(MacroGrid& g, SubField<CellType>& sm, int ox,
                                int oy, const CollectorBayPlan& bp) {
    for (int v = 4; v <= 28; ++v) {
        const bool isBridge = (v == 15 || v == 16 || v == 23 || v == 24);
        for (int u = 15; u <= 19; ++u) {
            if (isBridge) {
                fill_cell_clean(g, sm, ox + u, oy + v, 2, mats().concrete);
                put_bits(g, sm, ox + u, oy + v, 2, 7, kAllBits, mats().tread);
            } else {
                clear_cell_and_page(g, sm, ox + u, oy + v, 2);
                put_bits(g, sm, ox + u, oy + v, 1, 7, kAllBits,
                         mats().dirty_concrete);
            }
        }
    }

    stamp_canal_step_ramp(g, sm, ox + 15, oy + 14, 0, 1);
    stamp_canal_step_ramp(g, sm, ox + 19, oy + 17, 0, -1);

    for (int u : {15, 19}) {
        for (int v : {6, 11}) {
            for (int z = 2; z < kVaultCeilZ; ++z) {
                const CellType pMat = (z >= 17 && (z & 3) == 0)
                    ? mats().pipe_metal
                    : mats().concrete;
                fill_cell_clean(g, sm, ox + u, oy + v, z, pMat);
            }
        }
    }

    for (int v = 6; v <= 11; ++v) {
        for (int u = 14; u <= 20; ++u) {
            const bool rim = (u == 14 || u == 20 || v == 6 || v == 11);
            const int botZ = rim ? 21 : 22;
            for (int z = botZ; z < kVaultCeilZ; ++z) {
                const CellType bMat = (z == botZ)
                    ? (rim ? mats().pipe_metal : mats().brick)
                    : mats().concrete;
                fill_cell_clean(g, sm, ox + u, oy + v, z, bMat);
            }
            if (!rim && (u == 16 || u == 18) && (v == 8 || v == 9)) {
                put_bits(g, sm, ox + u, oy + v, botZ, 0, kFixture4x4,
                         mats().neon_tube);
            }
        }
    }
    for (int v : {7, 10}) {
        for (int z = 17; z < 22; ++z) {
            for (int wz = 0; wz < kSubDim; ++wz)
                put_bits(g, sm, ox + 17, oy + v, z, wz, kFixture4x4,
                         mats().pipe_metal);
        }
    }

    for (int v = 6; v <= 11; ++v) {
        for (int u = 15; u <= 19; ++u) {
            const bool edge = (u == 15 || u == 19 || v == 6 || v == 11);
            const bool corner = (u == 15 || u == 19) && (v == 6 || v == 11);
            if (edge) {
                fill_cell_clean(g, sm, ox + u, oy + v, 12, mats().asphalt);
                fill_cell_clean(g, sm, ox + u, oy + v, 16, mats().asphalt);
                if (!corner && v == 11) {
                    put_bits(g, sm, ox + u, oy + v, 16, 4, kEdgeY7,
                             mats().neon_tube);
                } else if (!corner && u == 15) {
                    put_bits(g, sm, ox + u, oy + v, 16, 4, kEdgeX0,
                             mats().neon_tube);
                }
            } else {
                clear_cell_and_page(g, sm, ox + u, oy + v, 12);
                put_bits(g, sm, ox + u, oy + v, 12, 6, kAllBits, mats().glass);
                put_bits(g, sm, ox + u, oy + v, 12, 7, kAllBits, mats().glass);
                clear_cell_and_page(g, sm, ox + u, oy + v, 16);
                put_bits(g, sm, ox + u, oy + v, 16, 0, kAllBits, mats().rubber);
            }
            for (int z = 13; z <= 15; ++z) {
                if (corner) {
                    fill_cell_clean(g, sm, ox + u, oy + v, z,
                                    bp.tankFluid == 1
                                        ? mats().asphalt
                                        : mats().painted_concrete);
                } else if (u == 15) {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                    stamp_thin_wall_cell(g, sm, ox + u, oy + v, z, 0,
                                         mats().glass);
                } else if (u == 19) {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                    stamp_thin_wall_cell(g, sm, ox + u, oy + v, z, 0,
                                         z == 15 ? mats().asphalt : mats().glass);
                } else if (v == 6 || v == 11) {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                    const CellType gMat = (bp.gateStyle != 0 && z == 13)
                        ? mats().plastic
                        : mats().glass;
                    stamp_thin_wall_cell(g, sm, ox + u, oy + v, z, 1, gMat);
                } else {
                    clear_cell_and_page(g, sm, ox + u, oy + v, z);
                }
            }
        }
    }

    for (int su : {5, 11, 14}) {
        for (int sv : {13, 18}) {
            for (int z = 2; z < kVaultCeilZ; ++z) {
                fill_cell_clean(g, sm, ox + su, oy + sv, z,
                                (z & 3) == 0 ? mats().brick : mats().concrete);
            }
        }
    }
    for (int bz : {6, 8, 10, 12}) {
        for (int bu = 6; bu <= 13; ++bu) {
            if (bu == 11) continue;
            for (int sv : {13, 18}) {
                for (int sz = 5; sz < kSubDim; ++sz) {
                    put_bits(g, sm, ox + bu, oy + sv, bz, sz, kAllBits,
                             sz == 7 ? mats().painted_concrete
                                     : mats().concrete);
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
                for (int sz = 4; sz <= 6; ++sz) {
                    put_bits(g, sm, landX + dx, y0 + dy, wz - 1, sz, kAllBits,
                             sz == 4 ? mats().concrete : mats().dirty_concrete);
                }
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
                for (int th = topH - 3; th <= topH; ++th) {
                    if (th < 2 * kSubDim) continue;
                    const CellType mat = th == topH
                        ? mats().tread
                        : (th == topH - 3 ? mats().concrete
                                          : mats().dirty_concrete);
                    put_bits(g, sm, fx, laneY + row, wrap_macro(th >> 3),
                             th & 7, colMask, mat);
                }
            }
        }
    }

    const int topZ = kTierWalkZ[1];
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 2; ++dx) {
            for (int sz = 4; sz <= 6; ++sz) {
                put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, sz, kAllBits,
                         sz == 4 ? mats().concrete : mats().dirty_concrete);
            }
            put_bits(g, sm, x0 + 6 + dx, y0 + dy, topZ - 1, 7, kAllBits,
                     mats().tread);
        }
    }

    for (int v = 2; v <= 13; ++v) {
        stamp_catwalk_cell(g, sm, ox + 12, oy + v, topZ, v == 6 || v == 11);
        stamp_catwalk_cell(g, sm, ox + 13, oy + v, topZ, v == 6 || v == 11);
    }
    for (int v = 18; v <= 31; ++v) {
        stamp_catwalk_cell(g, sm, ox + 12, oy + v, topZ, v == 19 || v == 20);
        stamp_catwalk_cell(g, sm, ox + 13, oy + v, topZ, v == 19 || v == 20);
    }
    for (int u = 14; u <= 31; ++u) {
        stamp_catwalk_cell(g, sm, ox + u, oy + 15, topZ, u == 17 || u == 24);
        stamp_catwalk_cell(g, sm, ox + u, oy + 16, topZ, u == 17 || u == 24);
    }
    for (int u = 2; u <= 11; ++u) {
        stamp_catwalk_cell(g, sm, ox + u, oy + 19, topZ, u == 6);
        stamp_catwalk_cell(g, sm, ox + u, oy + 20, topZ, u == 6);
    }
    for (int u = 14; u <= 26; ++u) {
        stamp_catwalk_cell(g, sm, ox + u, oy + 19, topZ, u >= 21);
        stamp_catwalk_cell(g, sm, ox + u, oy + 20, topZ, u >= 21);
    }

    for (int v : {10, 22}) {
        stamp_pendant_boom(g, sm, ox + 12, oy + v, 18, kVaultCeilZ);
    }
    stamp_pendant_boom(g, sm, ox + 17, oy + 15, 7, 12);
    stamp_pendant_boom(g, sm, ox + 17, oy + 20, 7, 12);
    stamp_pendant_boom(g, sm, ox + 17, oy + 16, 18, kVaultCeilZ);
}

void pour_collector_liquids(World& world, const CollectorPlan& plan) {

    const CellType cWater = mats().water;
    const CellType cAcid = mats().acid;
    const CellType cFuel = mats().fuel;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const CollectorBayPlan& bp = plan.bays[by][bx];
            const CellType tankMat = bp.tankFluid == 0
                ? cWater
                : (bp.tankFluid == 1 ? cAcid : cFuel);

            if (bp.isHydroSilo) {
                for (int v = 5; v <= 27; ++v) {
                    for (int u = 5; u <= 27; ++u) {
                        const bool inProm =
                            (u >= 9 && u <= 23 && v >= 9 && v <= 23);
                        const bool onBridge =
                            (u == 15 || u == 16 || v == 15 || v == 16);
                        if (!inProm && !onBridge) {
                            fill_liquid_layers(world, ox + u, oy + v, 2, 0, 6,
                                               cWater);
                        }
                    }
                }
                for (int v = 13; v <= 19; ++v) {
                    for (int u = 13; u <= 19; ++u) {
                        if (bp.canalFluid == 1) {
                            fill_liquid_layers(world, ox + u, oy + v, 2, 0, 5,
                                               cAcid);
                        } else if (bp.canalFluid == 2) {
                            fill_liquid_layers(world, ox + u, oy + v, 2, 0, 3,
                                               cWater);
                            fill_liquid_layers(world, ox + u, oy + v, 2, 4, 5,
                                               cFuel);
                        } else {
                            fill_liquid_layers(world, ox + u, oy + v, 2, 0, 5,
                                               cWater);
                        }
                    }
                }
                for (int z = 13; z <= 14; ++z) {
                    for (int v = 15; v <= 17; ++v) {
                        for (int u = 15; u <= 17; ++u) {
                            fill_liquid_cell(world, ox + u, oy + v, z, tankMat);
                        }
                    }
                }
            } else {
                for (int v = 4; v <= 28; ++v) {
                    const bool isBridge =
                        (v == 15 || v == 16 || v == 23 || v == 24);
                    if (isBridge) continue;
                    for (int u = 15; u <= 19; ++u) {
                        if (bp.canalFluid == 2) {
                            fill_liquid_layers(world, ox + u, oy + v, 2, 0, 3,
                                               cWater);
                            fill_liquid_layers(world, ox + u, oy + v, 2, 4, 5,
                                               cFuel);
                        } else {
                            fill_liquid_layers(world, ox + u, oy + v, 2, 0, 5,
                                               cWater);
                        }
                    }
                }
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
        case kRoleLiftCaisson:
            decl[kVerbShelter] = 16;
            decl[kVerbStore] = 10;
            break;
        case kRoleHermeticAirlock:
            decl[kVerbShelter] = 14;
            decl[kVerbSleep] = 16;
            break;
        case kRoleSluiceDispatch:
            decl[kVerbShelter] = 12;
            decl[kVerbSocial] = 12;
            decl[kVerbStore] = 12;
            break;
        case kRolePumpSanitary:
            decl[kVerbDrink] = 16;
            decl[kVerbToilet] = 20;
            break;
        case kRolePlumberWorkshop:
            decl[kVerbStore] = 20;
            break;
        case kRoleFilterStation:
            decl[kVerbDrink] = 18;
            decl[kVerbEat] = 12;
            decl[kVerbSocial] = 10;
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
    return role == kRoleLiftCaisson || role == kRoleHermeticAirlock ||
           role == kRoleSluiceDispatch;
}

}

void collector_declare_rules(World& world, int, const FloorSpec&,
                             std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kCollectorGravity;
}

void collector_apply_rules(World& world, int number, const FloorSpec&,
                           std::uint32_t seed) {
    CollectorPlan plan;
    build_collector_plan(plan, seed, number);
    pour_collector_liquids(world, plan);
}

void generate_collector_floor(World& world, int number, const FloorSpec&,
                              std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();

    CollectorPlan plan;
    build_collector_plan(plan, seed, number);

    sm.reserve_pages(220000);
    stamp_base_strata(g, sm);
    stamp_vault_and_gantries(g, sm);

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
            const CollectorBayPlan& bp = plan.bays[by][bx];
            if (bp.isHydroSilo) {
                stamp_hydro_silo_bay(g, sm, ox, oy, bp);
            } else {
                stamp_canal_and_sluice_bay(g, sm, ox, oy, bp);
                stamp_room_shell_tower(g, sm, ox + 23, oy + 24, 3, false,
                                       false, false, false, true, true,
                                       bp.annexRole);
            }
        }
    }
}

std::uint32_t collector_doorways(int number, std::uint32_t seed,
                                 std::vector<Doorway>& out) {
    CollectorPlan plan;
    build_collector_plan(plan, seed, number);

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
            if (plan.bays[by][bx].isHydroSilo) continue;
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

std::uint32_t collector_rooms(int number, std::uint32_t seed, FloorRooms& out,
                              const FloorSpec* spec) {
    CollectorPlan plan;
    build_collector_plan(plan, seed, number);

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
            const CollectorBayPlan& bp = plan.bays[by][bx];
            if (bp.isHydroSilo) continue;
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
