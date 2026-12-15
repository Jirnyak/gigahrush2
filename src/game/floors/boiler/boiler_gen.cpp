#include "game/floors/boiler/boiler.h"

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

struct BoilerMats {
    CellType asbestos_slate;
    CellType brick;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType factory_wall;
    CellType glass;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType rubber_floor;
    CellType rust;
    CellType slab_tan;
    CellType terrazzo;
    CellType tin;
    CellType tread;
};

const BoilerMats& mats() {
    static const BoilerMats m{
        material_row("asbestos_slate"),
        material_row("brick"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("factory_wall"),
        material_row("glass"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("rubber_floor"),
        material_row("rust"),
        material_row("slab_tan"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread")};
    return m;
}

inline constexpr int kDim = kMacroDim;
inline constexpr int kTierCount = 3;
inline constexpr int kTierWalkZ[kTierCount] = {3, 15, 27};
inline constexpr int kRoomH = 3;
inline constexpr int kVaultCeilZ = 38;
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
    kRoleLiftHermetic = 0,
    kRoleShelterHermetic = 1,
    kRoleDispatchHermetic = 2,
    kRolePumpSanitary = 3,
    kRoleWorkshop = 4,
    kRoleCanteen = 5,
    kRoleQuarters = 6,
};

struct BayPlan {
    bool isBoilerHall = false;
    std::uint8_t drumRadiusSub = 40;
    std::uint8_t fireboxAlongY = 0;
    std::uint8_t jacketStyle = 0;
    std::uint8_t annexRole[kTierCount] = {};
};

struct BoilerPlan {
    std::uint32_t salt = 0;
    std::uint8_t towerRole[kLatticeDim][kLatticeDim][kTierCount] = {};
    BayPlan bays[kLatticeDim][kLatticeDim];
};

void build_boiler_plan(BoilerPlan& p, std::uint32_t seed, int number) {
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0xB017E4u);
    if (p.salt == 0u) p.salt = 0xB017E4u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const bool lift = is_lift_tower(nx, ny);
            for (int t = 0; t < kTierCount; ++t) {
                if (lift) {
                    p.towerRole[ny][nx][t] = kRoleLiftHermetic;
                    continue;
                }
                const std::uint32_t h = hash_u32(
                    p.salt ^ static_cast<std::uint32_t>((ny * 17 + nx * 5 + t * 31) * 2654435761u));
                const int slot = (nx + ny + static_cast<int>(h & 3u)) % 3;
                if (t == 0) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kRoleShelterHermetic
                        : (slot == 1 ? kRolePumpSanitary : kRoleWorkshop);
                } else if (t == 1) {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kRoleDispatchHermetic
                        : (slot == 1 ? kRoleCanteen : kRoleWorkshop);
                } else {
                    p.towerRole[ny][nx][t] = slot == 0
                        ? kRoleDispatchHermetic
                        : (slot == 1 ? kRoleQuarters : kRoleWorkshop);
                }
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            BayPlan& bp = p.bays[by][bx];
            const std::uint32_t h = hash_u32(
                p.salt ^ 0x51A7B01u ^
                static_cast<std::uint32_t>((by * 13 + bx * 7) * 0x85EBCA6Bu));
            bp.isBoilerHall = ((bx + by) & 1) == 0;
            bp.drumRadiusSub = (h & 1u) != 0u ? 41u : 38u;
            bp.fireboxAlongY = static_cast<std::uint8_t>((h >> 1) & 1u);
            bp.jacketStyle = static_cast<std::uint8_t>((h >> 2) % 3u);
            for (int t = 0; t < kTierCount; ++t) {
                const std::uint32_t rh = hash_u32(h ^ (static_cast<std::uint32_t>(t) * 0x27220A95u));
                if (t == 0) {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kRoleWorkshop : kRolePumpSanitary;
                } else if (t == 1) {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kRoleDispatchHermetic : kRoleCanteen;
                } else {
                    bp.annexRole[t] = (rh & 1u) == 0u ? kRoleQuarters : kRoleWorkshop;
                }
            }
        }
    }
}

void clear_cell_and_page(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int wz = wrap_macro(z);
    g.clear_cell(wx, wy, wz);
    sm.drop_page(macro_index(wx, wy, wz));
}

void fill_cell_clean(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                     CellType mat) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int wz = wrap_macro(z);
    sm.drop_page(macro_index(wx, wy, wz));
    put_cell(g, sm, wx, wy, wz, mat);
}

void stamp_thin_wall_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                          int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    for (int wz = 0; wz < kSubDim; ++wz) put_bits(g, sm, x, y, z, wz, pat, mat);
}

void stamp_boiler_window_wall(MacroGrid& g, SubField<CellType>& sm, int x,
                              int y, int z, int axis, int wz0, int d, int inW) {
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    if (d == -inW || d == inW) {
        if (z == wz0 + 1) {
            for (int wz = 0; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, pat,
                         (wz == 0 || wz == 7) ? mats().rust
                                              : mats().pipe_metal);
        } else {
            for (int wz = 0; wz < kSubDim; ++wz)
                put_bits(g, sm, x, y, z, wz, pat,
                         (wz == 0 || wz == 7) ? mats().rust : mats().brick);
        }
        return;
    }
    if (d == 0) {
        for (int wz = 0; wz <= 4; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
        put_bits(g, sm, x, y, z, 5, pat, mats().pipe_metal);
        for (int wz = 6; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().brick);
        return;
    }
    if (z == wz0) {
        for (int wz = 0; wz <= 1; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().brick);
        put_bits(g, sm, x, y, z, 2, pat, mats().rust);
        for (int wz = 3; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
    } else if (z == wz0 + 1) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
    } else {
        for (int wz = 0; wz <= 4; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().glass);
        put_bits(g, sm, x, y, z, 5, pat, mats().pipe_metal);
        for (int wz = 6; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().brick);
    }
}

void stamp_boiler_open_portal(MacroGrid& g, SubField<CellType>& sm, int x,
                              int y, int z, int axis, int wz0, int d, int inW,
                              CellType pierMat) {
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    if (d == -inW || d == inW) {
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat,
                     (z == wz0 + 1 && wz >= 2 && wz <= 5) ? mats().pipe_metal
                                                          : pierMat);
        return;
    }
    if (z == wz0 && d != 0) {
        for (int wz = 0; wz <= 1; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, mats().brick);
        put_bits(g, sm, x, y, z, 2, pat, mats().rust);
        return;
    }
    if (z == wz0 + 2) {
        put_bits(g, sm, x, y, z, 5, pat, mats().pipe_metal);
        for (int wz = 6; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, pat, pierMat);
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

void stamp_vault_and_headers(MacroGrid& g, SubField<CellType>& sm) {
    const CellType ribMat = mats().concrete;
    const CellType brickMat = mats().brick;
    const CellType pipeMat = mats().pipe_metal;
    const CellType slateMat = mats().asbestos_slate;

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);

            for (int u = 5; u <= 27; ++u) {
                const int du = u - 16;
                const int adu = du < 0 ? -du : du;
                const int ribBot = adu >= 9 ? 34 : (adu >= 5 ? 35 : 36);
                for (int rv : {8, 16, 24}) {
                    for (int z = ribBot; z < kVaultCeilZ; ++z)
                        fill_cell_clean(g, sm, ox + u, oy + rv, z,
                                        z == ribBot ? brickMat : ribMat);
                }
                for (int pv : {12, 20}) {
                    fill_cell_clean(g, sm, ox + u, oy + pv, kVaultCeilZ - 1, pipeMat);
                }
            }

            for (int v = 5; v <= 27; ++v) {
                const int dv = v - 16;
                const int adv = dv < 0 ? -dv : dv;
                const int ribBot = adv >= 9 ? 34 : (adv >= 5 ? 35 : 36);
                for (int ru : {8, 16, 24}) {
                    for (int z = ribBot; z < kVaultCeilZ; ++z)
                        fill_cell_clean(g, sm, ox + ru, oy + v, z,
                                        z == ribBot ? brickMat : ribMat);
                }
                for (int pu : {12, 20}) {
                    fill_cell_clean(g, sm, ox + pu, oy + v, kVaultCeilZ - 1, pipeMat);
                }
            }

            for (int v = 5; v <= 27; ++v) {
                for (int u = 5; u <= 27; ++u) {
                    if (u == 5 || u == 27 || v == 5 || v == 27)
                        fill_cell_clean(g, sm, ox + u, oy + v, kVaultCeilZ - 1, slateMat);
                }
            }
        }
    }
}

void stamp_room_shell_tower(MacroGrid& g, SubField<CellType>& sm, int cx, int cy,
                            int halfW, bool hasLiftCenter, bool eastDoor,
                            bool westDoor, bool northDoor, bool southDoor,
                            bool glassWin, const std::uint8_t (&roles)[kTierCount]) {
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
            const bool slabZ = (z == 2 || z == 14 || z == 26);
            const bool ceilZ = (z == 6 || z == 18 || z == 30);
            for (int dy = -inW; dy <= inW; ++dy) {
                for (int dx = -inW; dx <= inW; ++dx) {
                    const bool inLift =
                        hasLiftCenter && dx >= -kFastShaftR &&
                        dx <= kFastShaftR && dy >= -kFastShaftR &&
                        dy <= kFastShaftR;
                    if (slabZ) {
                        fill_cell_clean(g, sm, cx + dx, cy + dy, z, darkMat);
                    } else if (inLift) {
                        const bool outerShaft =
                            dx == -kFastShaftR || dx == kFastShaftR ||
                            dy == -kFastShaftR || dy == kFastShaftR;
                        fill_cell_clean(g, sm, cx + dx, cy + dy, z,
                                        outerShaft ? mats().brick : wallMat);
                    } else if (ceilZ) {
                        clear_cell_and_page(g, sm, cx + dx, cy + dy, z);
                        if (dx == 0 || dy == 0) {
                            for (int wz = 0; wz <= 1; ++wz)
                                put_bits(g, sm, cx + dx, cy + dy, z, wz,
                                         kAllBits, pipeMat);
                            for (int wz = 2; wz < kSubDim; ++wz)
                                put_bits(g, sm, cx + dx, cy + dy, z, wz,
                                         kAllBits, mats().glass);
                        } else {
                            put_cell(g, sm, cx + dx, cy + dy, z, mats().glass);
                        }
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
                                        outerShaft ? mats().brick : wallMat);
                        if (outerShaft && z == wz0) {
                            for (int wz = 0; wz <= 1; ++wz)
                                put_bits(g, sm, cx + dx, cy + dy, z, wz,
                                         kAllBits, mats().rust);
                        } else if (outerShaft && z == wz0 + 2) {
                            for (int wz = 5; wz < kSubDim; ++wz)
                                put_bits(g, sm, cx + dx, cy + dy, z, wz,
                                         kAllBits, pipeMat);
                        }
                    } else {
                        clear_cell_and_page(g, sm, cx + dx, cy + dy, z);
                    }
                }
            }
            if (hasLiftCenter) {
                for (int sy : {-inW, inW}) {
                    for (int sx : {-inW, inW}) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool collar =
                                (z == wz0 && (wz == 0 || wz == 4)) ||
                                (z == wz0 + 1 && (wz == 2 || wz == 6)) ||
                                (z == wz0 + 2 && (wz == 0 || wz == 5));
                            put_bits(g, sm, cx + sx, cy + sy, z, wz,
                                     kFixture4x4,
                                     collar ? mats().rust : pipeMat);
                        }
                    }
                }
                if (z == wz0 + 2) {
                    for (int d = -(inW - 1); d <= (inW - 1); ++d) {
                        put_bits(g, sm, cx + inW, cy + d, z, 7, kWallX34,
                                 pipeMat);
                        put_bits(g, sm, cx - inW, cy + d, z, 7, kWallX34,
                                 pipeMat);
                        put_bits(g, sm, cx + d, cy + inW, z, 7, kWallY34,
                                 pipeMat);
                        put_bits(g, sm, cx + d, cy - inW, z, 7, kWallY34,
                                 pipeMat);
                    }
                }
            }
            if (z == wz0) {
                CellType flMat = mats().rubber_floor;
                if (role == kRoleDispatchHermetic || role == kRoleCanteen)
                    flMat = mats().terrazzo;
                else if (role == kRolePumpSanitary)
                    flMat = mats().ceramic_tile;
                else if (role == kRoleWorkshop)
                    flMat = mats().slab_tan;
                for (int dy = -inW; dy <= inW; ++dy) {
                    for (int dx = -inW; dx <= inW; ++dx) {
                        if (hasLiftCenter && dx >= -kFastShaftR && dx <= kFastShaftR &&
                            dy >= -kFastShaftR && dy <= kFastShaftR)
                            continue;
                        CellType cellFl = flMat;
                        if (hasLiftCenter) {
                            if (dx == 0 || dy == 0)
                                cellFl = mats().tread;
                            else if ((dx == -2 || dx == 2) &&
                                     (dy == -2 || dy == 2))
                                cellFl = mats().slab_tan;
                        }
                        put_bits(g, sm, cx + dx, cy + dy, wz0 - 1, 7, kAllBits,
                                 cellFl);
                    }
                }
            }
        }

        for (int sy : {-halfW, halfW}) {
            for (int sx : {-halfW, halfW}) {
                fill_cell_clean(g, sm, cx + sx, cy + sy, z,
                                (hasLiftCenter && activeTier >= 0 &&
                                 (z & 1) == 0)
                                    ? mats().brick
                                    : darkMat);
            }
        }

        const bool isFloorSlabZ = (z == 2 || z == 14 || z == 26);
        if (isFloorSlabZ) {
            for (int d = -inW; d <= inW; ++d) {
                fill_cell_clean(g, sm, cx + halfW, cy + d, z, darkMat);
                put_bits(g, sm, cx + halfW, cy + d, z, 7, kAllBits,
                         mats().tread);
                fill_cell_clean(g, sm, cx - halfW, cy + d, z, darkMat);
                put_bits(g, sm, cx - halfW, cy + d, z, 7, kAllBits,
                         mats().tread);
                fill_cell_clean(g, sm, cx + d, cy + halfW, z, darkMat);
                put_bits(g, sm, cx + d, cy + halfW, z, 7, kAllBits,
                         mats().tread);
                fill_cell_clean(g, sm, cx + d, cy - halfW, z, darkMat);
                put_bits(g, sm, cx + d, cy - halfW, z, 7, kAllBits,
                         mats().tread);
            }
            continue;
        }

        const bool inDoorZ = activeTier >= 0 &&
                             (z == kTierWalkZ[activeTier] || z == kTierWalkZ[activeTier] + 1);
        const bool ceilBandZ = (z == 6 || z == 18 || z == 30);
        const CellType skinMat = activeTier >= 0
            ? (roles[activeTier] == kRolePumpSanitary ? mats().ceramic_tile
               : (roles[activeTier] == kRoleDispatchHermetic ? mats().painted_concrete
                                                             : mats().dirty_concrete))
            : ((z & 3) == 0 ? mats().brick : wallMat);
        const bool glazedPortal = activeTier >= 0;

        for (int d = -inW; d <= inW; ++d) {
            const bool isEdgeRiser = (d == -inW || d == inW) && activeTier < 0 &&
                                     (z != 2 && z != 14 && z != 26);
            const CellType wMat = isEdgeRiser ? pipeMat : skinMat;
            const bool clearInterTier = activeTier < 0 && !ceilBandZ &&
                                        d != -inW && d != inW;

            if (eastDoor && d == 0 && inDoorZ) {
                clear_cell_and_page(g, sm, cx + halfW, cy + d, z);
            } else if (activeTier >= 0 && glazedPortal) {
                clear_cell_and_page(g, sm, cx + halfW, cy + d, z);
                stamp_boiler_window_wall(g, sm, cx + halfW, cy + d, z, 0,
                                         kTierWalkZ[activeTier], d, inW);
            } else if (activeTier >= 0) {
                clear_cell_and_page(g, sm, cx + halfW, cy + d, z);
                stamp_boiler_open_portal(g, sm, cx + halfW, cy + d, z, 0,
                                         kTierWalkZ[activeTier], d, inW,
                                         mats().brick);
            } else if (clearInterTier) {
                clear_cell_and_page(g, sm, cx + halfW, cy + d, z);
            } else {
                clear_cell_and_page(g, sm, cx + halfW, cy + d, z);
                stamp_thin_wall_cell(g, sm, cx + halfW, cy + d, z, 0, wMat);
            }

            if (westDoor && d == 0 && inDoorZ) {
                clear_cell_and_page(g, sm, cx - halfW, cy + d, z);
            } else if (activeTier >= 0 && glazedPortal) {
                clear_cell_and_page(g, sm, cx - halfW, cy + d, z);
                stamp_boiler_window_wall(g, sm, cx - halfW, cy + d, z, 0,
                                         kTierWalkZ[activeTier], d, inW);
            } else if (activeTier >= 0) {
                clear_cell_and_page(g, sm, cx - halfW, cy + d, z);
                stamp_boiler_open_portal(g, sm, cx - halfW, cy + d, z, 0,
                                         kTierWalkZ[activeTier], d, inW,
                                         mats().brick);
            } else if (clearInterTier) {
                clear_cell_and_page(g, sm, cx - halfW, cy + d, z);
            } else {
                clear_cell_and_page(g, sm, cx - halfW, cy + d, z);
                stamp_thin_wall_cell(g, sm, cx - halfW, cy + d, z, 0, wMat);
            }

            if (northDoor && d == 0 && inDoorZ) {
                clear_cell_and_page(g, sm, cx + d, cy + halfW, z);
            } else if (activeTier >= 0 && glazedPortal) {
                clear_cell_and_page(g, sm, cx + d, cy + halfW, z);
                stamp_boiler_window_wall(g, sm, cx + d, cy + halfW, z, 1,
                                         kTierWalkZ[activeTier], d, inW);
            } else if (activeTier >= 0) {
                clear_cell_and_page(g, sm, cx + d, cy + halfW, z);
                stamp_boiler_open_portal(g, sm, cx + d, cy + halfW, z, 1,
                                         kTierWalkZ[activeTier], d, inW,
                                         mats().brick);
            } else if (clearInterTier) {
                clear_cell_and_page(g, sm, cx + d, cy + halfW, z);
            } else {
                clear_cell_and_page(g, sm, cx + d, cy + halfW, z);
                stamp_thin_wall_cell(g, sm, cx + d, cy + halfW, z, 1, wMat);
            }

            if (southDoor && d == 0 && inDoorZ) {
                clear_cell_and_page(g, sm, cx + d, cy - halfW, z);
            } else if (activeTier >= 0 && glazedPortal) {
                clear_cell_and_page(g, sm, cx + d, cy - halfW, z);
                stamp_boiler_window_wall(g, sm, cx + d, cy - halfW, z, 1,
                                         kTierWalkZ[activeTier], d, inW);
            } else if (activeTier >= 0) {
                clear_cell_and_page(g, sm, cx + d, cy - halfW, z);
                stamp_boiler_open_portal(g, sm, cx + d, cy - halfW, z, 1,
                                         kTierWalkZ[activeTier], d, inW,
                                         mats().brick);
            } else if (clearInterTier) {
                clear_cell_and_page(g, sm, cx + d, cy - halfW, z);
            } else {
                clear_cell_and_page(g, sm, cx + d, cy - halfW, z);
                stamp_thin_wall_cell(g, sm, cx + d, cy - halfW, z, 1, wMat);
            }
        }
    }
}

void stamp_catwalk_cell(MacroGrid& g, SubField<CellType>& sm, int x, int y, int walkZ,
                        bool solidDeck) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidDeck ? kAllBits : kGrateBars;
    const std::uint64_t subBits = solidDeck ? kAllBits
                                            : (kGrateBars & (kEdgeY0 | kEdgeY7 | kMidY34));
    put_bits(g, sm, x, y, fz, 6, subBits, mats().dirty_concrete);
    put_bits(g, sm, x, y, fz, 7, topBits, mats().tread);
}

void stamp_rail_bits(MacroGrid& g, SubField<CellType>& sm, int x, int y, int walkZ,
                     std::uint64_t edgeBits) {
    for (int sz = 0; sz < 4; ++sz)
        put_bits(g, sm, x, y, walkZ, sz, edgeBits, mats().pipe_metal);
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

                const bool southOpen = (u == 6 || u == 7 || u == 15 || u == 16);
                for (int t = 1; t < kTierCount; ++t) {
                    const int wz = kTierWalkZ[t];
                    const bool endCap = (u == 5 || u == 27);
                    stamp_catwalk_cell(g, sm, x, cy, wz, endCap);
                    stamp_catwalk_cell(g, sm, x, cy + 1, wz, endCap);
                    if (!southOpen) {
                        stamp_rail_bits(g, sm, x, cy, wz, kEdgeY0);
                        stamp_rail_bits(g, sm, x, cy + 1, wz, kEdgeY7);
                    }
                }
            }

            for (int v = 5; v <= 27; ++v) {
                const int y = cy + v;
                put_bits(g, sm, cx, y, 2, 7, kAllBits, mats().rubber_floor);
                put_bits(g, sm, cx + 1, y, 2, 7, kGrateBars, mats().tread);

                const bool sideOpen = (v >= 14 && v <= 17) || (v == 20 || v == 21);
                for (int t = 1; t < kTierCount; ++t) {
                    const int wz = kTierWalkZ[t];
                    const bool endCap = (v == 5 || v == 27);
                    stamp_catwalk_cell(g, sm, cx, y, wz, endCap);
                    stamp_catwalk_cell(g, sm, cx + 1, y, wz, endCap);
                    if (!sideOpen) {
                        stamp_rail_bits(g, sm, cx, y, wz, kEdgeX0);
                        stamp_rail_bits(g, sm, cx + 1, y, wz, kEdgeX7);
                    }
                }
            }
        }
    }
}

void stamp_boiler_cylinder(MacroGrid& g, SubField<CellType>& sm, int ox, int oy,
                           const BayPlan& bp) {
    const int cSubX = 16 * kSubDim + 4;
    const int cSubY = 16 * kSubDim + 4;
    const int rBot = static_cast<int>(bp.drumRadiusSub);
    const int rBot2 = rBot * rBot;
    const int rTop = rBot - 11;
    const int rTop2 = rTop * rTop;

    const CellType jacketMat = bp.jacketStyle == 0
        ? mats().dirty_concrete
        : (bp.jacketStyle == 1 ? mats().tin : mats().rust);

    for (int z = 2; z < kVaultCeilZ; ++z) {
        const bool upperStack = z >= kTierWalkZ[2];
        const int r2 = upperStack ? rTop2 : rBot2;
        const int rCells = upperStack ? 4 : 6;
        CellType mat = mats().brick;
        if (z < 14) {
            mat = (z == 2 || z == 6 || z == 10 || z == 13) ? mats().dirty_concrete
                                                           : mats().brick;
        } else if (z < kTierWalkZ[2]) {
            mat = (z == 15 || z == 19 || z == 23) ? mats().pipe_metal
                                                  : ((z & 3) == 1 ? mats().rust : jacketMat);
        } else {
            mat = (z & 3) == 0 ? mats().pipe_metal : mats().rust;
        }

        for (int dv = -rCells; dv <= rCells; ++dv) {
            const int v = 16 + dv;
            for (int du = -rCells; du <= rCells; ++du) {
                const int u = 16 + du;
                const int minDx = (u * kSubDim - cSubX);
                const int maxDx = minDx + 7;
                const int minDy = (v * kSubDim - cSubY);
                const int maxDy = minDy + 7;
                const int farX = (minDx * minDx > maxDx * maxDx) ? minDx : maxDx;
                const int farY = (minDy * minDy > maxDy * maxDy) ? minDy : maxDy;
                if (farX * farX + farY * farY <= r2) {
                    fill_cell_clean(g, sm, ox + u, oy + v, z, mat);
                    continue;
                }
                const int nearX = (minDx <= 0 && maxDx >= 0) ? 0
                    : (minDx > 0 ? minDx : maxDx);
                const int nearY = (minDy <= 0 && maxDy >= 0) ? 0
                    : (minDy > 0 ? minDy : maxDy);
                if (nearX * nearX + nearY * nearY > r2) continue;

                std::uint64_t slice = 0ull;
                for (int sy = 0; sy < kSubDim; ++sy) {
                    const int dsy = v * kSubDim + sy - cSubY;
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        const int dsx = u * kSubDim + sx - cSubX;
                        if (dsx * dsx + dsy * dsy <= r2)
                            slice |= std::uint64_t{1} << (sy * kSubDim + sx);
                    }
                }
                if (slice != 0ull) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, ox + u, oy + v, z, wz, slice, mat);
                }
            }
        }
    }

    for (int side : {-1, 1}) {
        const int fx = bp.fireboxAlongY != 0 ? 16 : (16 + side * 5);
        const int fy = bp.fireboxAlongY != 0 ? (16 + side * 5) : 16;
        const int gx = bp.fireboxAlongY != 0 ? 16 : (16 + side * 4);
        const int gy = bp.fireboxAlongY != 0 ? (16 + side * 4) : 16;
        for (int z = 3; z <= 4; ++z) {
            clear_cell_and_page(g, sm, ox + fx, oy + fy, z);
            if (bp.fireboxAlongY != 0) {
                clear_cell_and_page(g, sm, ox + fx - 1, oy + fy, z);
                clear_cell_and_page(g, sm, ox + fx + 1, oy + fy, z);
            } else {
                clear_cell_and_page(g, sm, ox + fx, oy + fy - 1, z);
                clear_cell_and_page(g, sm, ox + fx, oy + fy + 1, z);
            }
            const std::uint64_t faceBits = bp.fireboxAlongY != 0
                ? (side > 0 ? kEdgeY7 : kEdgeY0)
                : (side > 0 ? kEdgeX7 : kEdgeX0);
            const std::uint64_t gpat = bp.fireboxAlongY != 0
                ? (faceBits & kGrateBars)
                : (faceBits & 0x00FF00FF00FF00FFull);
            clear_cell_and_page(g, sm, ox + gx, oy + gy, z);
            for (int wz = 0; wz < kSubDim; ++wz) {
                put_bits(g, sm, ox + gx, oy + gy, z, wz, kAllBits & ~faceBits,
                         mats().brick);
                put_bits(g, sm, ox + gx, oy + gy, z, wz, gpat, mats().tread);
            }
        }
    }

    for (int u : {10, 22}) {
        for (int v : {10, 22}) {
            for (int z = 3; z <= 25; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, ox + u, oy + v, z, wz, kFixture4x4,
                             mats().pipe_metal);
            }
        }
    }
    for (int zPipe : {7, 19}) {
        for (int u = 10; u <= 22; ++u) {
            for (int v : {10, 22}) {
                for (int wz = 2; wz <= 5; ++wz)
                    put_bits(g, sm, ox + u, oy + v, zPipe, wz, kMidY34,
                             mats().pipe_metal);
            }
        }
        for (int v = 11; v <= 21; ++v) {
            for (int u : {10, 22}) {
                for (int wz = 2; wz <= 5; ++wz)
                    put_bits(g, sm, ox + u, oy + v, zPipe, wz, kWallX34,
                             mats().pipe_metal);
            }
        }
    }

    for (int t = 1; t < kTierCount; ++t) {
        const int wz = kTierWalkZ[t];
        for (int u = 8; u <= 24; ++u) {
            for (int v : {8, 9, 23, 24}) {
                stamp_catwalk_cell(g, sm, ox + u, oy + v, wz, t == 2);
            }
        }
        for (int v = 10; v <= 22; ++v) {
            for (int u : {8, 9, 23, 24}) {
                stamp_catwalk_cell(g, sm, ox + u, oy + v, wz, t == 2);
            }
        }
        if (t == 2) {
            for (int v = 10; v <= 22; ++v) {
                for (int u = 10; u <= 22; ++u) {
                    const int du = u - 16;
                    const int dv = v - 16;
                    if (du * du + dv * dv >= 10 && du * du + dv * dv <= 50)
                        stamp_catwalk_cell(g, sm, ox + u, oy + v, wz, true);
                }
            }
        }
        for (int u = 2; u <= 7; ++u) {
            stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz, false);
            stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz, false);
        }
        for (int u = 25; u <= 31; ++u) {
            stamp_catwalk_cell(g, sm, ox + u, oy + 15, wz, false);
            stamp_catwalk_cell(g, sm, ox + u, oy + 16, wz, false);
        }
        for (int v = 2; v <= 7; ++v) {
            stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz, false);
            stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz, false);
        }
        for (int v = 25; v <= 31; ++v) {
            stamp_catwalk_cell(g, sm, ox + 15, oy + v, wz, false);
            stamp_catwalk_cell(g, sm, ox + 16, oy + v, wz, false);
        }
    }
}

void stamp_switchback_stairwell(MacroGrid& g, SubField<CellType>& sm,
                                int ox, int oy) {
    const int x0 = ox + 6;
    const int y0 = oy + 14;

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

    for (int t = 1; t < kTierCount; ++t) {
        const int wz = kTierWalkZ[t];
        for (int u = 2; u <= 5; ++u) {
            for (int v = 14; v <= 17; ++v)
                stamp_catwalk_cell(g, sm, ox + u, oy + v, wz, true);
        }
        for (int v = 2; v <= 13; ++v) {
            stamp_catwalk_cell(g, sm, ox + 6, oy + v, wz, false);
            stamp_catwalk_cell(g, sm, ox + 7, oy + v, wz, false);
        }
        for (int v = 18; v <= 31; ++v) {
            stamp_catwalk_cell(g, sm, ox + 6, oy + v, wz, false);
            stamp_catwalk_cell(g, sm, ox + 7, oy + v, wz, false);
        }
        for (int u = 8; u <= 31; ++u) {
            stamp_catwalk_cell(g, sm, ox + u, oy + 20, wz, false);
            stamp_catwalk_cell(g, sm, ox + u, oy + 21, wz, false);
        }
    }
}

void stamp_heat_exchangers(MacroGrid& g, SubField<CellType>& sm, int ox, int oy) {
    struct Col { int u0, v0, w, d; };
    static constexpr Col kCols[2] = {
        {19, 7, 4, 4},
        {25, 7, 3, 3},
    };
    for (int i = 0; i < 2; ++i) {
        const Col& c = kCols[i];
        for (int z = 2; z < kVaultCeilZ; ++z) {
            const CellType mat = z < 6
                ? mats().brick
                : ((z & 3) == 0 ? mats().pipe_metal
                                : (i == 0 ? mats().tin : mats().brick));
            for (int dv = 0; dv < c.d; ++dv)
                for (int du = 0; du < c.w; ++du)
                    fill_cell_clean(g, sm, ox + c.u0 + du, oy + c.v0 + dv, z, mat);
        }
    }
}

void fill_declared_for_role(std::uint8_t role, std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
    switch (role) {
        case kRoleLiftHermetic:
            decl[kVerbShelter] = 14;
            decl[kVerbStore] = 8;
            break;
        case kRoleShelterHermetic:
            decl[kVerbShelter] = 12;
            decl[kVerbSleep] = 18;
            break;
        case kRoleDispatchHermetic:
            decl[kVerbShelter] = 12;
            decl[kVerbSocial] = 12;
            decl[kVerbStore] = 10;
            break;
        case kRolePumpSanitary:
            decl[kVerbDrink] = 14;
            decl[kVerbToilet] = 20;
            break;
        case kRoleWorkshop:
            decl[kVerbStore] = 18;
            break;
        case kRoleCanteen:
            decl[kVerbEat] = 14;
            decl[kVerbDrink] = 14;
            decl[kVerbSocial] = 10;
            break;
        case kRoleQuarters:
            decl[kVerbSleep] = 22;
            decl[kVerbSocial] = 8;
            break;
        default:
            decl[kVerbStore] = 10;
            break;
    }
}

bool role_is_hermetic(std::uint8_t role) {
    return role == kRoleLiftHermetic || role == kRoleShelterHermetic ||
           role == kRoleDispatchHermetic;
}

}

void boiler_declare_rules(World& world, int, const FloorSpec&, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kBoilerGravity;
}

void boiler_apply_rules(World&, int, const FloorSpec&, std::uint32_t) {
}

void generate_boiler_floor(World& world, int number, const FloorSpec&,
                           std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();

    BoilerPlan plan;
    build_boiler_plan(plan, seed, number);

    sm.reserve_pages(240000);
    stamp_base_strata(g, sm);
    stamp_vault_and_headers(g, sm);

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            stamp_room_shell_tower(g, sm, cx, cy, kTowerHalf,
                                   is_lift_tower(nx, ny), true, true, true, true,
                                   !is_lift_tower(nx, ny), plan.towerRole[ny][nx]);
        }
    }

    stamp_main_arteries(g, sm);

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const BayPlan& bp = plan.bays[by][bx];
            if (bp.isBoilerHall) {
                stamp_boiler_cylinder(g, sm, ox, oy, bp);
            } else {
                stamp_switchback_stairwell(g, sm, ox, oy);
                stamp_heat_exchangers(g, sm, ox, oy);
                stamp_room_shell_tower(g, sm, ox + 23, oy + 25, 3, false,
                                       false, false, false, true, true,
                                       bp.annexRole);
            }
        }
    }
}

std::uint32_t boiler_doorways(int number, std::uint32_t seed,
                              std::vector<Doorway>& out) {
    BoilerPlan plan;
    build_boiler_plan(plan, seed, number);

    const SubMask leafX = wall_section(0);
    const SubMask leafY = wall_section(1);
    std::uint32_t n = 0u;

    for (int ny = 0; ny < kLatticeDim; ++ny) {
        const int cy = lattice_coord(ny);
        for (int nx = 0; nx < kLatticeDim; ++nx) {
            const int cx = lattice_coord(nx);
            for (int t = 0; t < kTierCount; ++t) {
                const std::uint8_t cz = static_cast<std::uint8_t>(kTierWalkZ[t]);
                out.push_back(Doorway{w8(cx + kTowerHalf), w8(cy), cz, 2u, 0u, leafX});
                out.push_back(Doorway{w8(cx - kTowerHalf), w8(cy), cz, 2u, 0u, leafX});
                out.push_back(Doorway{w8(cx), w8(cy + kTowerHalf), cz, 2u, 1u, leafY});
                out.push_back(Doorway{w8(cx), w8(cy - kTowerHalf), cz, 2u, 1u, leafY});
                n += 4u;
            }
        }
    }

    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            if (plan.bays[by][bx].isBoilerHall) continue;
            for (int t = 0; t < kTierCount; ++t) {
                const std::uint8_t cz = static_cast<std::uint8_t>(kTierWalkZ[t]);
                out.push_back(Doorway{w8(ox + 23), w8(oy + 22), cz, 2u, 1u, leafY});
                ++n;
            }
        }
    }
    return n;
}

std::uint32_t boiler_rooms(int number, std::uint32_t seed, FloorRooms& out,
                           const FloorSpec* spec) {
    BoilerPlan plan;
    build_boiler_plan(plan, seed, number);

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
                const std::uint16_t tag = role_is_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner = floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 = static_cast<std::uint8_t>(kTierWalkZ[t]);
                if (lift) {
                    const RoomBox ring[4] = {
                        RoomBox{w8(cx - 3), w8(cy - 3), z0, 7u, 2u, kRoomH},
                        RoomBox{w8(cx - 3), w8(cy + 2), z0, 7u, 2u, kRoomH},
                        RoomBox{w8(cx - 3), w8(cy - 1), z0, 2u, 3u, kRoomH},
                        RoomBox{w8(cx + 2), w8(cy - 1), z0, 2u, 3u, kRoomH},
                    };
                    if (room_declare(out, ring, 4, tag, owner, decl) != kNoRoom) ++n;
                } else {
                    const RoomBox box{w8(cx - kTowerIn), w8(cy - kTowerIn), z0,
                                      7u, 7u, kRoomH};
                    if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom) ++n;
                }
            }
        }
    }

    std::int16_t declHall[kVerbCount] = {};
    declHall[kVerbStore] = 10;
    declHall[kVerbSocial] = 6;
    for (int by = 0; by < kLatticeDim; ++by) {
        const int oy = lattice_coord(by);
        for (int bx = 0; bx < kLatticeDim; ++bx) {
            const int ox = lattice_coord(bx);
            const BayPlan& bp = plan.bays[by][bx];
            if (bp.isBoilerHall) {
                const RoomBox galleries[4] = {
                    RoomBox{w8(ox + 6), w8(oy + 6), 3, 21u, 4u, kRoomH},
                    RoomBox{w8(ox + 6), w8(oy + 23), 3, 21u, 4u, kRoomH},
                    RoomBox{w8(ox + 6), w8(oy + 10), 3, 4u, 13u, kRoomH},
                    RoomBox{w8(ox + 23), w8(oy + 10), 3, 4u, 13u, kRoomH},
                };
                for (const RoomBox& gb : galleries) {
                    const std::uint16_t owner =
                        floor_room_owner(spec, seed, number, n, 0u);
                    if (room_declare(out, &gb, 1, 0u, owner, declHall) != kNoRoom)
                        ++n;
                }
                continue;
            }
            const RoomBox exchHall{w8(ox + 14), w8(oy + 12), 3, 13u, 8u, kRoomH};
            const std::uint16_t exOwner =
                floor_room_owner(spec, seed, number, n, 0u);
            if (room_declare(out, &exchHall, 1, 0u, exOwner, declHall) != kNoRoom)
                ++n;
            for (int t = 0; t < kTierCount; ++t) {
                const std::uint8_t role = bp.annexRole[t];
                fill_declared_for_role(role, decl);
                const std::uint16_t tag = role_is_hermetic(role) ? kRoomTagHermetic : 0u;
                const std::uint16_t owner = floor_room_owner(spec, seed, number, n, tag);
                const std::uint8_t z0 = static_cast<std::uint8_t>(kTierWalkZ[t]);
                const RoomBox box{w8(ox + 21), w8(oy + 23), z0, 5u, 5u, kRoomH};
                if (room_declare(out, &box, 1, tag, owner, decl) != kNoRoom) ++n;
            }
        }
    }
    return n;
}

}
