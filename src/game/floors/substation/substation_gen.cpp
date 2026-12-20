#include "game/floors/substation/substation.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/stain.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr int kSubDimG = kMacroDim;
inline constexpr int kSubCatwalkZ1 = 15;
inline constexpr int kSubCatwalkZ2 = 27;
inline constexpr int kSubVaultZ = 44;
inline constexpr int kSubRoofCapZ = 48;

inline constexpr std::uint64_t kSubAllBits = ~std::uint64_t{0};

inline constexpr std::uint64_t sub_rect_mask(int x0, int x1, int y0, int y1) {
    std::uint64_t m = 0ull;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            m |= std::uint64_t{1} << (y * kSubDim + x);
    return m;
}

inline constexpr std::uint64_t kSubPost4x4 = sub_rect_mask(2, 5, 2, 5);
inline constexpr std::uint64_t kSubPost2x2 = sub_rect_mask(3, 4, 3, 4);
inline constexpr std::uint64_t kSubRailW = sub_rect_mask(0, 0, 0, 7);
inline constexpr std::uint64_t kSubRailE = sub_rect_mask(7, 7, 0, 7);
inline constexpr std::uint64_t kSubRailS = sub_rect_mask(0, 7, 0, 0);
inline constexpr std::uint64_t kSubRailN = sub_rect_mask(0, 7, 7, 7);
inline constexpr std::uint64_t kSubBusX =
    sub_rect_mask(0, 7, 1, 1) | sub_rect_mask(0, 7, 4, 4) |
    sub_rect_mask(0, 7, 6, 6);
inline constexpr std::uint64_t kSubBusY =
    sub_rect_mask(1, 1, 0, 7) | sub_rect_mask(4, 4, 0, 7) |
    sub_rect_mask(6, 6, 0, 7);
inline constexpr std::uint64_t kSubCableX =
    sub_rect_mask(0, 7, 2, 2) | sub_rect_mask(0, 7, 5, 5);
inline constexpr std::uint64_t kSubCableY =
    sub_rect_mask(2, 2, 0, 7) | sub_rect_mask(5, 5, 0, 7);
inline constexpr std::uint64_t kSubLeafX = sub_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kSubLeafY = sub_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kSubLipW = sub_rect_mask(0, 1, 0, 7);
inline constexpr std::uint64_t kSubLipE = sub_rect_mask(6, 7, 0, 7);
inline constexpr std::uint64_t kSubLipS = sub_rect_mask(0, 7, 0, 1);
inline constexpr std::uint64_t kSubLipN = sub_rect_mask(0, 7, 6, 7);
inline constexpr std::uint64_t kSubBandW = sub_rect_mask(6, 7, 0, 7);
inline constexpr std::uint64_t kSubBandE = sub_rect_mask(0, 1, 0, 7);
inline constexpr std::uint64_t kSubBandS = sub_rect_mask(0, 7, 6, 7);
inline constexpr std::uint64_t kSubBandN = sub_rect_mask(0, 7, 0, 1);

inline constexpr std::uint8_t kSubStepH[32] = {
    0,  0,  1,  1,  2,  2,  3,  3,  4,  4,  5,  5,  6,  6,  7,  7,
    8,  8,  9,  9,  10, 10, 11, 11, 12, 12, 13, 13, 14, 14, 15, 15,
};

struct SubMats {
    CellType concrete;
    CellType dirty_concrete;
    CellType painted_concrete;
    CellType rubber;
    CellType rubber_floor;
    CellType tread;
    CellType tin;
    CellType rust;
    CellType pipe_metal;
    CellType ceramic;
    CellType asbestos_slate;
    CellType glass;
    CellType asphalt;
    CellType rubble;
    CellType fuel;
    CellType water;
    CellType plaster;
    CellType acid;
};

const SubMats& sub_mats() {
    static const SubMats m{
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("painted_concrete"),
        material_row("rubber"),
        material_row("rubber_floor"),
        material_row("tread"),
        material_row("tin"),
        material_row("rust"),
        material_row("pipe_metal"),
        material_row("ceramic"),
        material_row("asbestos_slate"),
        material_row("glass"),
        material_row("asphalt"),
        material_row("rubble"),
        material_row("fuel"),
        material_row("water"),
        material_row("plaster"),
        material_row("acid"),
    };
    return m;
}

struct SubRect {
    int x0, y0, x1, y1;
};

inline bool sub_in_rect(int x, int y, const SubRect& r) {
    return x >= r.x0 && x <= r.x1 && y >= r.y0 && y <= r.y1;
}

struct SubHubInfo {
    int cx;
    int cy;
    SubRect gallery;
    SubRect shelter;
    int doorX;
    int doorY;
    std::uint8_t doorAxis;
};

inline constexpr SubHubInfo kSubHubs[4] = {
    {16, 16, {10, 10, 22, 22}, {4, 12, 9, 20}, 9, 16, 0u},
    {80, 16, {74, 10, 86, 22}, {87, 12, 92, 20}, 87, 16, 0u},
    {16, 80, {10, 74, 22, 86}, {4, 76, 9, 84}, 9, 80, 0u},
    {80, 80, {74, 74, 86, 86}, {87, 76, 92, 84}, 87, 80, 0u},
};

struct SubStairTower {
    int x0;
    int y0;
};

inline constexpr SubStairTower kSubStairs[6] = {
    {24, 30}, {72, 30}, {24, 62}, {72, 62}, {26, 46}, {68, 46},
};

inline constexpr SubRect kSubSecretS3Tray{34, 46, 57, 50};
inline constexpr SubRect kSubSecretS3Branch{54, 24, 58, 45};
inline constexpr SubRect kSubSecretS3Room{58, 44, 63, 52};
inline constexpr SubRect kSubSecretS3North{54, 8, 58, 24};
inline constexpr SubRect kSubSecretS3South{44, 51, 48, 84};
inline constexpr int kSubWingPostsDecl[4][2] = {
    {38, 14}, {56, 14}, {38, 80}, {56, 80},
};
inline constexpr SubRect kSubS1Vault{42, 26, 45, 29};
inline constexpr SubRect kSubWaterZones[4] = {
    {19, 43, 23, 45},
    {35, 51, 39, 53},
    {83, 43, 87, 45},
    {95, 51, 99, 53},
};
inline constexpr SubRect kSubAcidVats[4] = {
    {60, 36, 63, 39},
    {60, 57, 63, 60},
    {89, 36, 92, 39},
    {89, 57, 92, 60},
};
inline constexpr SubRect kSubSecretS2Cands[3] = {
    {96, 96, 106, 106},
    {96, 108, 106, 118},
    {34, 104, 44, 114},
};

inline SubRect sub_pick_s2(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0x5B52u) % 3u;
    return kSubSecretS2Cands[ix];
}

inline bool sub_in_ew_hall(int y) { return y >= 28 && y <= 68; }
inline bool sub_in_ns_hall(int x) { return x >= 28 && x <= 68; }

inline bool sub_in_any_oil_bath(int x, int y) {
    for (const SubTransformerBank& b : kSubBanks) {
        if (x >= b.cx - 4 && x <= b.cx + 4 && y >= b.cy - 3 && y <= b.cy + 3)
            return true;
    }
    return false;
}

inline bool sub_on_oil_bath_lip(int x, int y) {
    for (const SubTransformerBank& b : kSubBanks) {
        if (x >= b.cx - 4 && x <= b.cx + 4 && y >= b.cy - 3 && y <= b.cy + 3)
            return (x == b.cx - 4) || (x == b.cx + 4) ||
                   (y == b.cy - 3) || (y == b.cy + 3);
    }
    return false;
}

inline bool sub_in_any_transformer_core(int x, int y) {
    for (const SubTransformerBank& b : kSubBanks) {
        if (x >= b.cx - 2 && x <= b.cx + 2 && y >= b.cy - 1 && y <= b.cy + 1)
            return true;
    }
    return false;
}

inline bool sub_in_s3_subfloor(int x, int y) {
    return sub_in_rect(x, y, kSubSecretS3Tray) ||
           sub_in_rect(x, y, kSubSecretS3Branch) ||
           sub_in_rect(x, y, kSubSecretS3Room) ||
           sub_in_rect(x, y, kSubSecretS3North) ||
           sub_in_rect(x, y, kSubSecretS3South);
}

inline bool sub_in_s1_vault_wall(int x, int y) {
    return x == kSubS1Vault.x0 || x == kSubS1Vault.x1 ||
           y == kSubS1Vault.y0 || y == kSubS1Vault.y1;
}

inline bool sub_in_water_basin(int x, int y) {
    for (const SubRect& r : kSubWaterZones) {
        if (x >= r.x0 + 1 && x <= r.x1 - 1 && y >= r.y0 && y <= r.y1)
            return true;
    }
    return false;
}

inline bool sub_on_water_curb(int x, int y) {
    for (const SubRect& r : kSubWaterZones) {
        if (sub_in_rect(x, y, r) && (x == r.x0 || x == r.x1)) return true;
    }
    return false;
}

inline bool sub_in_acid_vat_pad(int x, int y) {
    for (const SubRect& v : kSubAcidVats) {
        if (x >= v.x0 - 1 && x <= v.x1 + 1 && y >= v.y0 - 1 && y <= v.y1 + 1)
            return true;
    }
    return false;
}

inline bool sub_is_s3_hatch(int x, int y) {
    return (x == 35 && y == 48) || (x == 62 && y == 45) ||
           (x == 56 && y == 26) || (x == 56 && y == 12) ||
           (x == 46 && y == 78);
}

inline bool sub_is_s3_hatch_open(int x, int y, int number,
                                 std::uint32_t seed) {
    if (!sub_is_s3_hatch(x, y)) return false;
    const std::uint32_t h =
        hash3(static_cast<std::uint32_t>(number), seed, 0x5C48u);
    int ix = 0;
    if (x == 62 && y == 45) ix = 1;
    else if (x == 56 && y == 26) ix = 2;
    else if (x == 56 && y == 12) ix = 3;
    else if (x == 46 && y == 78) ix = 4;
    const int first = static_cast<int>(h % 5u);
    if (ix == first) return true;
    const bool second = ((h >> 4) & 1u) != 0u;
    return second && ix == ((first + 1) % 5);
}

inline bool sub_in_any_lift_shaft(int x, int y) {
    for (const SubHubInfo& h : kSubHubs) {
        if (x >= h.cx - kFastShaftR && x <= h.cx + kFastShaftR &&
            y >= h.cy - kFastShaftR && y <= h.cy + kFastShaftR)
            return true;
    }
    return false;
}

inline bool sub_in_stair_well(int x, int y) {
    for (const SubStairTower& st : kSubStairs) {
        if (x >= st.x0 && x <= st.x0 + 7 && y >= st.y0 && y <= st.y0 + 3)
            return true;
    }
    return false;
}

inline bool sub_is_rubber_walkway(int x, int y) {
    if (x == 16 || x == 17 || x == 80 || x == 81) return true;
    if (y == 16 || y == 17 || y == 80 || y == 81) return true;
    if (y == 47 || y == 48 || y == 49) return true;
    if (x == 47 || x == 48 || x == 49) return true;
    return false;
}

void sub_stamp_base_strata(MacroGrid& g, SubField<CellType>& sm, int number,
                           std::uint32_t seed) {
    const SubMats& m = sub_mats();
    for (int y = 0; y < kSubDimG; ++y) {
        for (int x = 0; x < kSubDimG; ++x) {
            const bool acidPad = sub_in_acid_vat_pad(x, y);
            put_cell(g, sm, x, y, 0, acidPad ? m.asphalt : m.concrete);

            const bool subCavity = sub_in_s3_subfloor(x, y);
            if (!subCavity) {
                put_cell(g, sm, x, y, 1,
                         acidPad ? m.asphalt : m.dirty_concrete);
            } else {
                if ((x == 36 && y == 48) || (x == 62 && y == 46) ||
                    (x == 56 && y == 27) || (x == 56 && y == 13) ||
                    (x == 46 && y == 77)) {
                    for (int wz = 0; wz <= 3; ++wz)
                        put_bits(g, sm, x, y, 1, wz, sub_rect_mask(0, 3, 1, 6),
                                 m.tread);
                    for (int wz = 0; wz <= 7; ++wz)
                        put_bits(g, sm, x, y, 1, wz, sub_rect_mask(0, 1, 1, 6),
                                 m.tread);
                }
                if (y == 46 || y == 50) {
                    put_bits(g, sm, x, y, 1, 2, kSubCableX, m.rubber);
                    put_bits(g, sm, x, y, 1, 1, kSubBusX, m.pipe_metal);
                }
                if (x == 54 || x == 58) {
                    put_bits(g, sm, x, y, 1, 2, kSubCableY, m.rubber);
                    put_bits(g, sm, x, y, 1, 1, kSubBusY, m.pipe_metal);
                }
            }

            if (sub_is_s3_hatch(x, y)) {
                if (!sub_is_s3_hatch_open(x, y, number, seed))
                    put_bits(g, sm, x, y, 2, 7, kSubAllBits, m.rubber_floor);
                continue;
            }

            if (sub_in_any_oil_bath(x, y) && !sub_in_any_transformer_core(x, y)) {
                for (int wz = 0; wz < 4; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kSubAllBits, m.asphalt);
                if (sub_on_oil_bath_lip(x, y))
                    put_bits(g, sm, x, y, 2, 7, kSubAllBits, m.concrete);
                continue;
            }

            if (sub_in_water_basin(x, y)) {
                for (int wz = 0; wz < 6; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kSubAllBits, m.asphalt);
                continue;
            }

            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kSubAllBits,
                         acidPad ? m.asphalt : m.concrete);

            CellType surf = m.concrete;
            if (acidPad) {
                surf = m.rubber;
            } else if (sub_on_water_curb(x, y) || sub_is_rubber_walkway(x, y)) {
                surf = m.rubber_floor;
            } else if (sub_in_ew_hall(y) || sub_in_ns_hall(x)) {
                surf = ((x + y) & 3) == 0 ? m.dirty_concrete : m.concrete;
            } else {
                surf = m.dirty_concrete;
            }
            put_bits(g, sm, x, y, 2, 7, kSubAllBits, surf);

            if (sub_is_rubber_walkway(x, y)) {
                std::uint64_t curb = 0ull;
                if (sub_in_any_oil_bath(x, y - 1)) curb |= kSubLipS;
                if (sub_in_any_oil_bath(x, y + 1)) curb |= kSubLipN;
                if (sub_in_any_oil_bath(x - 1, y)) curb |= kSubLipW;
                if (sub_in_any_oil_bath(x + 1, y)) curb |= kSubLipE;
                if (curb != 0ull) put_bits(g, sm, x, y, 2, 7, curb, m.rubber);
            }
        }
    }
}

void sub_stamp_cathedral_vault(MacroGrid& g, SubField<CellType>& sm) {
    const SubMats& m = sub_mats();

    for (int y = 0; y < kSubDimG; ++y) {
        for (int x = 0; x < kSubDimG; ++x) {
            const bool inHall = sub_in_ew_hall(y) || sub_in_ns_hall(x);
            const int roofZ = inHall ? kSubVaultZ : 26;

            const bool rib = ((x % 12) == 0 || (y % 12) == 0);
            if (rib) {
                for (int z = roofZ - 2; z <= roofZ; ++z)
                    put_cell(g, sm, x, y, z, m.concrete);
            } else {
                put_bits(g, sm, x, y, roofZ, 4, kSubAllBits, m.dirty_concrete);
                put_bits(g, sm, x, y, roofZ, 5, kSubAllBits, m.concrete);
                put_bits(g, sm, x, y, roofZ, 6, kSubAllBits, m.concrete);
                put_bits(g, sm, x, y, roofZ, 7, kSubAllBits, m.concrete);
            }

            for (int z = roofZ + 1; z <= kSubRoofCapZ; ++z)
                put_cell(g, sm, x, y, z, m.concrete);
        }
    }

    for (int i = 0; i < kSubDimG; i += 16) {
        for (int z = 3; z < kSubVaultZ; ++z) {
            put_cell(g, sm, i, 28, z, m.concrete);
            put_cell(g, sm, i, 68, z, m.concrete);
            put_cell(g, sm, 28, i, z, m.concrete);
            put_cell(g, sm, 68, i, z, m.concrete);
        }
    }
}

void sub_stamp_transformer_banks_and_cables(MacroGrid& g,
                                            SubField<CellType>& sm) {
    const SubMats& m = sub_mats();

    for (const SubTransformerBank& b : kSubBanks) {
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -5; dx <= 5; ++dx) {
                const bool lip =
                    (dx == -5 || dx == 5 || dy == -4 || dy == 4);
                if (!lip) continue;
                const bool stepGap =
                    (dy == 0 && (dx == -5 || dx == 5)) ||
                    (dx == 0 && dy == (b.cy == 38 ? 4 : -4));
                if (stepGap) continue;
                for (int wz = 0; wz < 3; ++wz)
                    put_bits(g, sm, b.cx + dx, b.cy + dy, 3, wz, kSubAllBits,
                             wz == 2 ? m.asbestos_slate : m.concrete);
            }
        }

        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                const int cx = b.cx + dx;
                const int cy = b.cy + dy;
                put_cell(g, sm, cx, cy, 3, m.dirty_concrete);
                for (int z = 4; z <= 9; ++z) {
                    const bool fin = (dx == -2 || dx == 2) && ((z & 1) == 0);
                    put_cell(g, sm, cx, cy, z, fin ? m.rust : m.tin);
                }
                if ((dx == -2 || dx == 0 || dx == 2) && dy == 0) {
                    for (int z = 10; z <= 18; ++z) {
                        const CellType bmat =
                            ((z & 1) == 0) ? m.ceramic : m.pipe_metal;
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, cx, cy, z, wz, kSubPost4x4, bmat);
                    }
                }
            }
        }

        for (int z = 3; z <= 18; ++z) {
            for (int wz = 0; wz < kSubDim; ++wz) {
                put_bits(g, sm, b.cx - 4, b.cy - 3, z, wz, kSubPost2x2, m.rust);
                put_bits(g, sm, b.cx + 4, b.cy + 3, z, wz, kSubPost2x2, m.rust);
            }
        }
    }

    for (int x = 0; x < kSubDimG; ++x) {
        const int sag = ((x % 16) >= 5 && (x % 16) <= 10) ? -1 : 0;
        const int busYs[3] = {38, 48, 58};
        const CellType busMat =
            (x < 64) ? ((x % 128 < 64) ? m.pipe_metal : m.tin) : m.rust;
        for (int by : busYs) {
            put_bits(g, sm, x, by, 19, 3, kSubBusX, busMat);
            put_bits(g, sm, x, by, 19, 4, kSubBusX, busMat);
            put_bits(g, sm, x, by, 27 + sag, 4, kSubCableX, m.rubber);
            put_bits(g, sm, x, by, 27 + sag, 5, kSubCableX, busMat);
            put_bits(g, sm, x, by, 35, 3, kSubBusX, busMat);
            if ((x % 8) == 0) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    put_bits(g, sm, x, by, 20, wz, kSubPost2x2, m.ceramic);
                    put_bits(g, sm, x, by, 36, wz, kSubPost2x2, m.ceramic);
                }
                put_bits(g, sm, x, by, 19, 2, kSubPost2x2, m.ceramic);
            }
        }
    }

    for (int y = 0; y < kSubDimG; ++y) {
        const int sag = ((y % 16) >= 5 && (y % 16) <= 10) ? -1 : 0;
        const int busXs[2] = {40, 56};
        const CellType busMat = (y < 64) ? m.tin : m.rust;
        for (int bx : busXs) {
            put_bits(g, sm, bx, y, 22 + sag, 4, kSubCableY, m.rubber);
            put_bits(g, sm, bx, y, 22 + sag, 5, kSubCableY, busMat);
            put_bits(g, sm, bx, y, 31, 4, kSubBusY, busMat);
        }
    }
}

void sub_stamp_catwalks(MacroGrid& g, SubField<CellType>& sm) {
    const SubMats& m = sub_mats();
    const int walkZs[2] = {kSubCatwalkZ1, kSubCatwalkZ2};

    for (int wzLevel : walkZs) {
        const int slabZ = wzLevel - 1;
        for (int x = 0; x < kSubDimG; ++x) {
            const int ys[3] = {30, 48, 66};
            for (int baseY : ys) {
                for (int dy = -1; dy <= 1; ++dy) {
                    const int y = baseY + dy;
                    if (sub_in_any_lift_shaft(x, y) || sub_in_stair_well(x, y))
                        continue;
                    put_bits(g, sm, x, y, slabZ, 6, kSubAllBits, m.rust);
                    put_bits(g, sm, x, y, slabZ, 7, kSubAllBits, m.tread);
                    if (dy == -1 && (x % 6) != 0) {
                        for (int rz = 0; rz < 4; ++rz)
                            put_bits(g, sm, x, y, wzLevel, rz, kSubRailS,
                                     rz == 3 ? m.pipe_metal : m.rust);
                    }
                    if (dy == 1 && (x % 6) != 0) {
                        for (int rz = 0; rz < 4; ++rz)
                            put_bits(g, sm, x, y, wzLevel, rz, kSubRailN,
                                     rz == 3 ? m.pipe_metal : m.rust);
                    }
                }
            }
        }
        for (int y = 0; y < kSubDimG; ++y) {
            const int xs[2] = {32, 64};
            for (int baseX : xs) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int x = baseX + dx;
                    if (sub_in_any_lift_shaft(x, y) || sub_in_stair_well(x, y))
                        continue;
                    put_bits(g, sm, x, y, slabZ, 6, kSubAllBits, m.rust);
                    put_bits(g, sm, x, y, slabZ, 7, kSubAllBits, m.tread);
                    if (dx == -1 && (y % 6) != 0) {
                        for (int rz = 0; rz < 4; ++rz)
                            put_bits(g, sm, x, y, wzLevel, rz, kSubRailW,
                                     rz == 3 ? m.pipe_metal : m.rust);
                    }
                    if (dx == 1 && (y % 6) != 0) {
                        for (int rz = 0; rz < 4; ++rz)
                            put_bits(g, sm, x, y, wzLevel, rz, kSubRailE,
                                     rz == 3 ? m.pipe_metal : m.rust);
                    }
                }
            }
        }
        if (wzLevel == kSubCatwalkZ1) {
            const int flankXs[2] = {0, 96};
            for (int y = 28; y <= 68; ++y) {
                for (int baseX : flankXs) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int x = wrap_macro(baseX + dx);
                        if (sub_in_any_lift_shaft(x, y) ||
                            sub_in_stair_well(x, y))
                            continue;
                        put_bits(g, sm, x, y, slabZ, 6, kSubAllBits, m.rust);
                        put_bits(g, sm, x, y, slabZ, 7, kSubAllBits, m.tread);
                        if (dx == -1 && (y % 6) != 0) {
                            for (int rz = 0; rz < 4; ++rz)
                                put_bits(g, sm, x, y, wzLevel, rz, kSubRailW,
                                         rz == 3 ? m.pipe_metal : m.rust);
                        }
                        if (dx == 1 && (y % 6) != 0) {
                            for (int rz = 0; rz < 4; ++rz)
                                put_bits(g, sm, x, y, wzLevel, rz, kSubRailE,
                                         rz == 3 ? m.pipe_metal : m.rust);
                        }
                    }
                }
            }
        }
    }
}

void sub_stamp_hub_galleries_and_shelters(MacroGrid& g,
                                          SubField<CellType>& sm) {
    const SubMats& m = sub_mats();
    for (const SubHubInfo& h : kSubHubs) {
        for (int z = 3; z <= 13; ++z) {
            for (int p = 0; p < 4; ++p) {
                const int px = (p & 1) == 0 ? h.gallery.x0 : h.gallery.x1;
                const int py = (p & 2) == 0 ? h.gallery.y0 : h.gallery.y1;
                put_cell(g, sm, px, py, z, m.concrete);
                if (z == 5 || z == 6) {
                    put_bits(g, sm, px, py, z, 3, kSubPost4x4, m.tin);
                    put_bits(g, sm, px, py, z, 4, kSubPost4x4, m.tin);
                }
            }
        }
        for (int y = h.shelter.y0; y <= h.shelter.y1; ++y) {
            for (int x = h.shelter.x0; x <= h.shelter.x1; ++x) {
                const bool border = (x == h.shelter.x0 || x == h.shelter.x1 ||
                                     y == h.shelter.y0 || y == h.shelter.y1);
                if (!border) continue;
                const bool isDoor = (x == h.doorX && y == h.doorY);
                for (int z = 3; z <= 6; ++z) {
                    if (isDoor && (z == 3 || z == 4)) continue;
                    put_cell(g, sm, x, y, z, m.concrete);
                }
            }
        }
        for (int y = h.shelter.y0; y <= h.shelter.y1; ++y)
            for (int x = h.shelter.x0; x <= h.shelter.x1; ++x)
                put_cell(g, sm, x, y, 7, m.concrete);
    }
}

void sub_stamp_secret_s2_and_relay_wings(MacroGrid& g, SubField<CellType>& sm,
                                         const SubRect& s) {
    const SubMats& m = sub_mats();
    const int midY = (s.y0 + s.y1) / 2;

    for (int y = kSubS1Vault.y0; y <= kSubS1Vault.y1; ++y) {
        for (int x = kSubS1Vault.x0; x <= kSubS1Vault.x1; ++x) {
            const bool wall = sub_in_s1_vault_wall(x, y);
            const bool breach =
                (y == kSubS1Vault.y0 && (x == kSubS1Vault.x0 + 1 ||
                                         x == kSubS1Vault.x0 + 2));
            if (wall) {
                for (int z = 3; z <= 7; ++z) {
                    if (breach && (z == 3 || z == 4)) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool slit =
                                (z == 4 && (wz == 5 || wz == 6));
                            put_bits(g, sm, x, y, z, wz,
                                     sub_rect_mask(0, 7, 0, 1),
                                     slit ? m.glass : m.plaster);
                        }
                    } else {
                        put_cell(g, sm, x, y, z, m.concrete);
                    }
                }
            }
            put_cell(g, sm, x, y, 8, m.concrete);
        }
    }

    for (int y = s.y0; y <= s.y1; ++y) {
        for (int x = s.x0; x <= s.x1; ++x) {
            const bool border =
                (x == s.x0 || x == s.x1 || y == s.y0 || y == s.y1);
            if (!border) continue;
            const bool breachPanel =
                (x == s.x0 && (y == midY || y == midY + 1));
            const bool backExit =
                (x == s.x1 && (y == midY || y == midY + 1));
            for (int z = 3; z <= 7; ++z) {
                if (backExit && (z == 3 || z == 4)) continue;
                if (breachPanel && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        put_bits(g, sm, x, y, z, wz, sub_rect_mask(0, 0, 0, 7),
                                 m.rust);
                        put_bits(g, sm, x, y, z, wz, sub_rect_mask(1, 1, 0, 7),
                                 m.tin);
                    }
                } else {
                    put_cell(g, sm, x, y, z, m.concrete);
                }
            }
        }
    }
    for (int y = s.y0; y <= s.y1; ++y)
        for (int x = s.x0; x <= s.x1; ++x)
            put_cell(g, sm, x, y, 8, m.concrete);

    static constexpr SubRect kSwitchRooms[3] = {
        {96, 8, 118, 22},
        {4, 96, 22, 118},
        {74, 96, 90, 118},
    };
    for (const SubRect& sr : kSwitchRooms) {
        const int srMidX = (sr.x0 + sr.x1) / 2;
        const int srMidY = (sr.y0 + sr.y1) / 2;
        for (int y = sr.y0; y <= sr.y1; ++y) {
            for (int x = sr.x0; x <= sr.x1; ++x) {
                const bool border =
                    (x == sr.x0 || x == sr.x1 || y == sr.y0 || y == sr.y1);
                if (!border) continue;
                const bool gap =
                    ((x == sr.x0 || x == sr.x1) && y >= srMidY - 1 &&
                     y <= srMidY + 1) ||
                    ((y == sr.y0 || y == sr.y1) && x >= srMidX - 1 &&
                     x <= srMidX + 1);
                for (int z = 3; z <= 8; ++z) {
                    if (gap && (z == 3 || z == 4)) continue;
                    put_cell(g, sm, x, y, z,
                             z == 5 ? m.asbestos_slate : m.concrete);
                }
            }
        }
        for (int y = sr.y0; y <= sr.y1; ++y)
            for (int x = sr.x0; x <= sr.x1; ++x)
                put_cell(g, sm, x, y, 9, m.concrete);
    }
}

void sub_stamp_stair_towers(MacroGrid& g, SubField<CellType>& sm) {
    const SubMats& m = sub_mats();
    for (const SubStairTower& st : kSubStairs) {
        const int x0 = st.x0;
        const int y0 = st.y0;
        const bool midTower = (y0 == 46);
        const int maxZ = midTower ? 17 : 29;
        const int flights = midTower ? 6 : 12;

        for (int z = 3; z <= maxZ; ++z) {
            put_cell(g, sm, x0, y0 - 1, z, (z & 3) == 0 ? m.rust : m.concrete);
            put_cell(g, sm, x0, y0 + 4, z, (z & 3) == 0 ? m.rust : m.concrete);
            put_cell(g, sm, x0 + 7, y0 - 1, z,
                     (z & 3) == 0 ? m.rust : m.concrete);
            put_cell(g, sm, x0 + 7, y0 + 4, z,
                     (z & 3) == 0 ? m.rust : m.concrete);
        }

        for (int f = 0; f < flights; ++f) {
            const int wz = 3 + 2 * f;
            const bool goPosX = (f & 1) == 0;
            const int landX = goPosX ? x0 : (x0 + 6);

            if (f > 0) {
                for (int dy = 0; dy < 4; ++dy) {
                    for (int dx = 0; dx < 2; ++dx) {
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6,
                                 kSubAllBits, m.dirty_concrete);
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7,
                                 kSubAllBits, m.tread);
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
                for (int dy = 0; dy < 2; ++dy) {
                    for (int d = 0; d < 2; ++d) {
                        const int h = topH - d;
                        if (h < 0) continue;
                        put_bits(g, sm, fx, laneY + dy, h >> 3, h & 7, colMask,
                                 d == 0 ? m.tread : m.dirty_concrete);
                    }
                }
            }
        }
        const int topSlabZ = 3 + 2 * flights - 1;
        for (int dy = 0; dy < 4; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                put_bits(g, sm, x0 + dx, y0 + dy, topSlabZ, 6, kSubAllBits,
                         m.dirty_concrete);
                put_bits(g, sm, x0 + dx, y0 + dy, topSlabZ, 7, kSubAllBits,
                         m.tread);
            }
        }
    }
}

template <class SubRoomFn>
void sub_room_plan(int number, std::uint32_t seed, SubRoomFn&& room) {
    auto decl = [&](int x, int y, int z, int sx, int sy, int sz,
                    std::uint16_t tags,
                    const std::array<std::int16_t, kVerbCount>& v) {
        RoomBox b;
        b.x = static_cast<std::uint8_t>(wrap_macro(x));
        b.y = static_cast<std::uint8_t>(wrap_macro(y));
        b.z = static_cast<std::uint8_t>(z);
        b.sx = static_cast<std::uint8_t>(sx);
        b.sy = static_cast<std::uint8_t>(sy);
        b.sz = static_cast<std::uint8_t>(sz);
        room(b, tags, v);
    };

    std::array<std::int16_t, kVerbCount> vShelter{};
    vShelter[kVerbShelter] = 44;
    vShelter[kVerbStore] = 20;
    vShelter[kVerbDrink] = 10;

    std::array<std::int16_t, kVerbCount> vGallery{};
    vGallery[kVerbSocial] = 10;
    vGallery[kVerbDrink] = 10;

    std::array<std::int16_t, kVerbCount> vHall{};
    vHall[kVerbStore] = 24;

    std::array<std::int16_t, kVerbCount> vRelay{};
    vRelay[kVerbStore] = 28;
    vRelay[kVerbEat] = 8;
    vRelay[kVerbDrink] = 12;
    vRelay[kVerbToilet] = 14;
    vRelay[kVerbSleep] = 6;
    vRelay[kVerbPatrol] = 12;
    vRelay[kVerbSocial] = 6;

    std::array<std::int16_t, kVerbCount> vWorkshop{};
    vWorkshop[kVerbWork] = 30;
    vWorkshop[kVerbStore] = 28;
    vWorkshop[kVerbDrink] = 12;
    vWorkshop[kVerbEat] = 8;

    std::array<std::int16_t, kVerbCount> vSan{};
    vSan[kVerbToilet] = 20;
    vSan[kVerbDrink] = 14;
    vSan[kVerbSleep] = 6;
    vSan[kVerbStore] = 20;

    for (const SubHubInfo& h : kSubHubs) {
        decl(h.shelter.x0 + 1, h.shelter.y0 + 1, 3,
             h.shelter.x1 - h.shelter.x0 - 1,
             h.shelter.y1 - h.shelter.y0 - 1, 3, kRoomTagHermetic, vShelter);
    }

    for (int i = 0; i < 4; ++i) {
        const int bx = i * 32 + 4;
        decl(bx, 30, 3, 24, 14, 10, 0u, vHall);
        decl(bx, 50, 3, 24, 14, 10, 0u, vHall);
        decl(bx, 46, 15, 24, 6, 6, 0u, vHall);
        decl(bx, 46, 27, 24, 6, 6, 0u, vHall);
    }

    decl(97, 9, 3, 20, 12, 5, 0u, vWorkshop);
    decl(5, 97, 3, 16, 20, 5, 0u, vSan);
    decl(75, 97, 3, 14, 20, 5, 0u, vRelay);

    decl(41, 26, kSubCatwalkZ1, 15, 4, 4, 0u, vRelay);
    decl(35, 47, 1, 22, 3, 1, 0u, vHall);
    decl(58, 45, 1, 5, 7, 1, 0u, vHall);
    decl(32, 8, 3, 15, 13, 5, 0u, vRelay);
    decl(50, 8, 3, 15, 13, 5, 0u, vRelay);
    decl(32, 74, 3, 15, 13, 5, 0u, vRelay);
    decl(50, 74, 3, 15, 13, 5, 0u, vRelay);

    decl(kSubS1Vault.x0 + 1, kSubS1Vault.y0 + 1, 3, 2, 2, 4, 0u, vHall);

    const SubRect s2 = sub_pick_s2(number, seed);
    decl(s2.x0 + 1, s2.y0 + 1, 3, s2.x1 - s2.x0 - 1, s2.y1 - s2.y0 - 1, 4, 0u,
         vHall);

    (void)kSubWingPostsDecl;
    (void)vGallery;
}

inline constexpr GravityFrame kSubFrame = regime_frame(kSubstationGravity);
inline constexpr int kSubAtomDim = kMacroDim * kSubDim;
inline constexpr int kSubSupportPatch = 4;
inline constexpr int kSubSupportSolid = 12;
inline constexpr int kSubResidentWidth = 4;
inline constexpr int kSubResidentHeight = 8;
inline constexpr int kSubMobWidthMax = 8;
inline constexpr int kSubMobWidthMin = 4;
inline constexpr int kSubMobHeightMin = 4;
inline constexpr int kSubMobRiseCap = 16;
inline constexpr int kSubMobLiftClear = 8;
inline constexpr int kSubMobLattice = 2;
inline constexpr int kSubResidentSpacing = 5;
inline constexpr int kSubMobSpacing = 16;
inline constexpr int kSubMobLevels[3] = {kSubstationGroundCoord, kSubCatwalkZ1,
                                         kSubCatwalkZ2};
inline constexpr int kSubSpotOffsets[5][2] = {
    {4, 4}, {2, 2}, {6, 6}, {2, 6}, {6, 2},
};

struct SubCell {
    std::uint8_t x, y, z;
};

struct SubSpot {
    Place at;
    std::uint16_t fit = 0;
};

struct SubView {
    const MacroGrid& g;
    const SubField<CellType>* mat;
};

std::size_t sub_atom_index(int a, int b, int h, int& bit) {
    int p[3];
    p[kSubFrame.tanA] = wrapi(a, kSubAtomDim);
    p[kSubFrame.tanB] = wrapi(b, kSubAtomDim);
    p[kSubFrame.axis] = wrapi(h, kSubAtomDim);
    bit = sub_bit(p[0] % kSubDim, p[1] % kSubDim, p[2] % kSubDim);
    return macro_index(p[0] / kSubDim, p[1] / kSubDim, p[2] / kSubDim);
}

bool sub_atom_solid(const SubView& v, int a, int b, int h) {
    int bit = 0;
    const std::size_t ci = sub_atom_index(a, b, h, bit);
    return v.g.masks()[ci].test(bit);
}

bool sub_atom_clear(const SubView& v, int a, int b, int h) {
    int bit = 0;
    const std::size_t ci = sub_atom_index(a, b, h, bit);
    const SubMask& m = v.g.masks()[ci];
    if (m.test(bit)) return false;
    if (v.mat != nullptr)
        if (const CellType* page = v.mat->page(ci)) return page[bit] == kCellAir;
    return !m.empty() || !material_is_medium(v.g.types()[ci]);
}

Place sub_spawn_place(int a, int b, int h) {
    int bit = 0;
    const std::size_t ci = sub_atom_index(a, b, h, bit);
    return place_of_index(ci, bit);
}

bool sub_slab_free(const SubView& v, int a, int b, int h, int w) {
    for (int db = -w / 2; db <= w / 2; ++db)
        for (int da = -w / 2; da <= w / 2; ++da)
            if (!sub_atom_clear(v, a + da, b + db, h)) return false;
    return true;
}

int sub_rise(const SubView& v, int a, int b, int h, int w, int cap) {
    int k = 0;
    while (k < cap && sub_slab_free(v, a, b, h + k * kSubFrame.upSign, w)) ++k;
    return k;
}

bool sub_supported(const SubView& v, int a, int b, int h) {
    const int under = h - kSubFrame.upSign;
    for (int ob = -kSubSupportPatch / 2; ob < 0; ++ob)
        for (int oa = -kSubSupportPatch / 2; oa < 0; ++oa) {
            int solid = 0;
            for (int db = 0; db < kSubSupportPatch; ++db)
                for (int da = 0; da < kSubSupportPatch; ++da)
                    if (sub_atom_solid(v, a + oa + da, b + ob + db, under)) ++solid;
            if (solid < kSubSupportSolid) return false;
        }
    return true;
}

bool sub_foot(const SubView& v, int a, int b, int cellH, int& h) {
    const int h0 = cellH * kSubDim + (kSubFrame.upSign > 0 ? 0 : kSubDim - 1);
    for (int k = 0; k < kSubDim; ++k) {
        h = h0 + k * kSubFrame.upSign;
        if (sub_atom_clear(v, a, b, h) &&
            sub_atom_solid(v, a, b, h - kSubFrame.upSign))
            return true;
    }
    return false;
}

std::uint16_t sub_mob_fit(const SubView& v, int a, int b, int h) {
    std::uint16_t fit = 0;
    int area = 0;
    for (int w = kSubMobWidthMax; w >= kSubMobWidthMin; w -= 2) {
        const int r = sub_rise(v, a, b, h, w, kSubMobRiseCap);
        if (r >= kSubMobHeightMin && w * r > area) {
            area = w * r;
            fit = spawn_fit(w, r);
        }
        if (r == kSubMobRiseCap) break;
    }
    return fit;
}

bool sub_spot(const SubView& v, const SubCell& c, SpawnWho who, SubSpot& out) {
    for (const auto& o : kSubSpotOffsets) {
        const int a = c.x * kSubDim + o[0];
        const int b = c.y * kSubDim + o[1];
        int h = 0;
        if (!sub_foot(v, a, b, c.z, h) || !sub_supported(v, a, b, h)) continue;
        std::uint16_t fit = 0;
        if (who == SpawnWho::Mob) {
            fit = sub_mob_fit(v, a, b, h);
            if (fit == 0) continue;
        } else if (sub_rise(v, a, b, h, kSubResidentWidth, kSubResidentHeight) <
                   kSubResidentHeight) {
            continue;
        }
        out = SubSpot{sub_spawn_place(a, b, h), fit};
        return true;
    }
    return false;
}

int sub_dist2(const SubCell& p, const SubCell& q) {
    const int dx = wrap_delta(p.x, q.x, kSubDimG);
    const int dy = wrap_delta(p.y, q.y, kSubDimG);
    const int dz = wrap_delta(p.z, q.z, kSubDimG);
    return dx * dx + dy * dy + dz * dz;
}

std::uint32_t sub_spread(const SubView& v, const std::vector<SubCell>& cells,
                         int spacing, std::uint32_t start, SpawnWho who,
                         SpawnPoints& out) {
    const std::size_t n = cells.size();
    if (n == 0) return 0u;
    std::vector<int> d2(n, std::numeric_limits<int>::max());
    std::uint32_t placed = 0u;
    for (;;) {
        std::size_t best = n;
        int bestD = -1;
        for (std::size_t k = 0; k < n; ++k) {
            const std::size_t i = (start + k) % n;
            if (d2[i] > bestD) {
                bestD = d2[i];
                best = i;
            }
        }
        if (best == n || bestD < spacing * spacing) break;
        SubSpot s;
        if (!sub_spot(v, cells[best], who, s)) {
            d2[best] = -1;
            continue;
        }
        if (!spawn_point(out, s.at, who, s.fit)) break;
        ++placed;
        for (std::size_t i = 0; i < n; ++i)
            if (d2[i] > 0) d2[i] = std::min(d2[i], sub_dist2(cells[i], cells[best]));
        d2[best] = -1;
    }
    return placed;
}

std::size_t sub_room_bit(int x, int y, int z) {
    return macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z));
}

bool sub_near_lift(int x, int y) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ca = 0, cb = 0;
        fast_hub_cell(hub, ca, cb);
        if (std::abs(wrap_delta(ca, x, kSubDimG)) < kSubMobLiftClear + kFastShaftR &&
            std::abs(wrap_delta(cb, y, kSubDimG)) < kSubMobLiftClear + kFastShaftR)
            return true;
    }
    return false;
}

}

void substation_declare_rules(World& world, int, std::uint32_t) {
    world.gravity().regime = kSubstationGravity;
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
}

void substation_apply_rules(World& world, int number, std::uint32_t seed) {
    const CellType fuel = sub_mats().fuel;
    for (const SubTransformerBank& b : kSubBanks) {
        for (int dy = -3; dy <= 3; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                const int cx = b.cx + dx;
                const int cy = b.cy + dy;
                if (sub_in_any_transformer_core(cx, cy)) continue;
                for (int sz = 4; sz < 7; ++sz)
                    for (int sy = 0; sy < kSubDim; ++sy)
                        for (int sx = 0; sx < kSubDim; ++sx)
                            put_atom(world, cx, cy, 2, sx, sy, sz, fuel);
            }
        }
    }
    const std::uint32_t h =
        hash3(static_cast<std::uint32_t>(number), seed, 0x5BD1u);
    const SubTransformerBank& bb = kSubBanks[(h >> 2) & 7u];
    for (int dx = -2; dx <= 2; ++dx) {
        for (int sy = 1; sy < kSubDim - 1; sy += 2)
            for (int sx = 1; sx < kSubDim - 1; sx += 2)
                put_atom(world, bb.cx + dx, bb.cy + 4, 3, sx, sy, 0, fuel);
    }

    const CellType water = sub_mats().water;
    for (const SubRect& r : kSubWaterZones) {
        for (int y = r.y0; y <= r.y1; ++y) {
            for (int x = r.x0 + 1; x <= r.x1 - 1; ++x) {
                for (int sz = 6; sz <= 7; ++sz)
                    for (int sy = 0; sy < kSubDim; ++sy)
                        for (int sx = 0; sx < kSubDim; ++sx)
                            put_atom(world, x, y, 2, sx, sy, sz, water);
            }
        }
    }

    const CellType acid = sub_mats().acid;
    for (const SubRect& v : kSubAcidVats) {
        for (int y = v.y0 + 1; y <= v.y1 - 1; ++y) {
            for (int x = v.x0 + 1; x <= v.x1 - 1; ++x) {
                for (int z = 3; z <= 4; ++z) {
                    const int szHi = (z == 3) ? kSubDim : 6;
                    for (int sz = 0; sz < szHi; ++sz)
                        for (int sy = 0; sy < kSubDim; ++sy)
                            for (int sx = 0; sx < kSubDim; ++sx)
                                put_atom(world, x, y, z, sx, sy, sz, acid);
                }
            }
        }
    }
}

void sub_stamp_diagonals_and_detail(MacroGrid& g, SubField<CellType>& sm,
                                    int number, std::uint32_t seed) {
    const SubMats& m = sub_mats();
    const std::uint32_t h =
        hash3(static_cast<std::uint32_t>(number), seed, 0x5BD1u);
    const bool flipDiag = (h & 1u) != 0u;

    for (int step = 0; step <= 32; ++step) {
        const int cx = 32 + step;
        const int cy = flipDiag ? (64 - step) : (32 + step);
        for (int w = -1; w <= 1; ++w) {
            put_bits(g, sm, cx, cy + w, 20, 6, kSubAllBits, m.rust);
            put_bits(g, sm, cx, cy + w, 20, 7, kSubAllBits, m.tread);
            if (w == 0) {
                const int trussZ = 36 + ((step & 3) == 0 ? 1 : 0);
                put_bits(g, sm, cx, cy, trussZ, 3, kSubPost4x4, m.pipe_metal);
                put_bits(g, sm, cx, cy, trussZ + 1, 4, kSubPost4x4, m.rust);
                put_bits(g, sm, cx, cy, 38, 5, kSubCableX, m.rubber);
            }
        }
    }

    for (int x = 16; x < kSubDimG; x += 24) {
        for (int wz = 0; wz < 4; ++wz) {
            put_bits(g, sm, x, 32, 3, wz, sub_rect_mask(1, 6, 2, 5),
                     wz == 3 ? m.rubber : m.concrete);
            put_bits(g, sm, x, 64, 3, wz, sub_rect_mask(1, 6, 2, 5),
                     wz == 3 ? m.rubber : m.concrete);
        }
    }

    const int blownIdx = static_cast<int>((h >> 2) & 7u);
    const SubTransformerBank& bb = kSubBanks[blownIdx];
    for (int dx = -3; dx <= 3; ++dx) {
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, bb.cx + dx, bb.cy + 5, 3, wz,
                     sub_rect_mask(1, 6, 1, 6), wz == 3 ? m.rust : m.rubble);
        if ((dx & 1) == 0)
            put_bits(g, sm, bb.cx + dx, bb.cy + 5, 4, 0, kSubPost2x2, m.rust);
    }

    for (const SubHubInfo& hu : kSubHubs) {
        for (int dy = -5; dy <= 5; ++dy) {
            put_bits(g, sm, hu.gallery.x0, hu.cy + dy, 3, 0, kSubRailW,
                     m.rubber);
            put_bits(g, sm, hu.gallery.x0, hu.cy + dy, 6, 6, kSubRailW,
                     m.pipe_metal);
        }
    }

    for (int wi = 0; wi < 4; ++wi) {
        const SubRect& r = kSubWaterZones[wi];
        const int dryY = (r.y0 < 48) ? (r.y0 - 1) : (r.y1 + 1);
        for (int x = r.x0; x <= r.x1; ++x) {
            put_bits(g, sm, x, dryY, 3, 0, kSubAllBits, m.rubber_floor);
            put_bits(g, sm, x, dryY, 3, 1,
                     (r.y0 < 48) ? kSubRailN : kSubRailS, m.tread);
        }
        const int postX = r.x0;
        const int midY = (r.y0 + r.y1) / 2;
        for (int z = 3; z <= 6; ++z)
            for (int wz = 0; wz < kSubDim; ++wz)
                put_bits(g, sm, postX, r.y0, z, wz, kSubPost2x2, m.pipe_metal);
        for (int x = r.x0; x <= r.x0 + 2; ++x) {
            put_bits(g, sm, x, midY, 6, 6, kSubAllBits, m.rust);
            put_bits(g, sm, x, midY, 6, 7, kSubAllBits, m.tin);
        }
        put_bits(g, sm, r.x0, midY, 3, 0, kSubLipE, m.rubber);
        put_bits(g, sm, r.x1, midY, 3, 0, kSubLipW, m.rubber);
    }

    put_bits(g, sm, 44, 25, 3, 0, kSubPost4x4, m.rubble);
    put_bits(g, sm, 42, 25, 3, 0, kSubPost2x2, m.rubber);

    for (int y = 25; y <= 30; ++y) {
        for (int x = 40; x <= 56; ++x) {
            put_bits(g, sm, x, y, kSubCatwalkZ1 - 1, 6, kSubAllBits,
                     m.concrete);
            put_bits(g, sm, x, y, kSubCatwalkZ1 - 1, 7, kSubAllBits, m.tread);
            put_bits(g, sm, x, y, kSubCatwalkZ1 + 4, 0, kSubAllBits,
                     m.concrete);
            const bool border = (x == 40 || x == 56 || y == 25 || y == 30);
            if (!border) continue;
            const bool sideDoor = ((x == 40 || x == 56) && (y == 28 || y == 29));
            const bool viewGlass =
                (y == 30 || y == 25) && x >= 42 && x <= 54;
            for (int z = kSubCatwalkZ1; z <= kSubCatwalkZ1 + 3; ++z) {
                if (sideDoor && (z == kSubCatwalkZ1 || z == kSubCatwalkZ1 + 1))
                    continue;
                if (viewGlass && (z == kSubCatwalkZ1 || z == kSubCatwalkZ1 + 1)) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        const bool sill = (z == kSubCatwalkZ1 && wz < 3);
                        put_bits(g, sm, x, y, z, wz, kSubLeafY,
                                 sill ? m.painted_concrete : m.glass);
                    }
                } else {
                    put_cell(g, sm, x, y, z,
                             z == kSubCatwalkZ1 ? m.painted_concrete
                                                : m.concrete);
                }
            }
            if (y == 30 && x >= 42 && x <= 54) {
                put_bits(g, sm, x, y, kSubCatwalkZ1 + 2, 3, kSubRailN,
                         m.pipe_metal);
            }
        }
    }

    for (const SubRect& v : kSubAcidVats) {
        for (int x = v.x0 - 1; x <= v.x1 + 1; ++x) {
            for (int wz = 0; wz <= 1; ++wz) {
                put_bits(g, sm, x, v.y0 - 1, 3, wz, kSubRailS, m.rubber);
                put_bits(g, sm, x, v.y1 + 1, 3, wz, kSubRailN, m.rubber);
            }
        }
        for (int y = v.y0 - 1; y <= v.y1 + 1; ++y) {
            for (int wz = 0; wz <= 1; ++wz) {
                put_bits(g, sm, v.x0 - 1, y, 3, wz, kSubRailW, m.rubber);
                put_bits(g, sm, v.x1 + 1, y, 3, wz, kSubRailE, m.rubber);
            }
        }
        for (int y = v.y0; y <= v.y1; ++y) {
            for (int x = v.x0; x <= v.x1; ++x) {
                const bool corner =
                    ((x == v.x0 || x == v.x1) && (y == v.y0 || y == v.y1));
                const bool border =
                    (x == v.x0 || x == v.x1 || y == v.y0 || y == v.y1);
                if (corner) {
                    for (int z = 3; z <= 7; ++z) {
                        put_cell(g, sm, x, y, z, m.asphalt);
                        if (z == 3) {
                            put_bits(g, sm, x, y, z, 0, kSubAllBits, m.rubber);
                            put_bits(g, sm, x, y, z, 1, kSubAllBits, m.rubber);
                        } else if (z == 5) {
                            put_bits(g, sm, x, y, z, 0, kSubAllBits, m.rubber);
                        }
                    }
                    for (int z = 8; z <= 13; ++z)
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, x, y, z, wz, kSubPost2x2,
                                     (z & 1) == 0 ? m.pipe_metal : m.ceramic);
                } else if (border) {
                    const std::uint64_t pane =
                        (x == v.x0) ? kSubBandW
                                    : ((x == v.x1)
                                           ? kSubBandE
                                           : ((y == v.y0) ? kSubBandS
                                                          : kSubBandN));
                    for (int z = 3; z <= 6; ++z) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool hoop = (z == 3 && wz <= 1) ||
                                              (z == 5 && wz == 0) ||
                                              (z == 6 && wz == 7);
                            put_bits(g, sm, x, y, z, wz, pane,
                                     hoop ? m.rubber : m.glass);
                        }
                    }
                    put_cell(g, sm, x, y, 7, m.asphalt);
                } else {
                    put_bits(g, sm, x, y, 7, 0, kSubAllBits, m.glass);
                    put_bits(g, sm, x, y, 7, 1, kSubAllBits, m.glass);
                }
            }
        }
    }
}

void generate_substation_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kSubDimG; ++z)
        for (int y = 0; y < kSubDimG; ++y)
            for (int x = 0; x < kSubDimG; ++x) put_cell(g, sm, x, y, z, kCellAir);

    const SubRect s2 = sub_pick_s2(number, seed);
    sm.reserve_pages(240000);
    sub_stamp_base_strata(g, sm, number, seed);
    sub_stamp_cathedral_vault(g, sm);
    sub_stamp_transformer_banks_and_cables(g, sm);
    sub_stamp_catwalks(g, sm);
    sub_stamp_hub_galleries_and_shelters(g, sm);
    sub_stamp_secret_s2_and_relay_wings(g, sm, s2);
    sub_stamp_diagonals_and_detail(g, sm, number, seed);
    sub_stamp_stair_towers(g, sm);
}

std::uint32_t substation_doorways(int, std::uint32_t,
                                  std::vector<Doorway>& out) {
    out.clear();
    const auto make_leaf = [](std::uint8_t axis) {
        SubMask m;
        const std::uint64_t bits = axis == 0u ? kSubLeafX : kSubLeafY;
        for (int wz = 0; wz < kSubDim; ++wz) m.words[wz] = bits;
        return m;
    };
    for (const SubHubInfo& h : kSubHubs) {
        Doorway d;
        d.cx = static_cast<std::uint8_t>(h.doorX);
        d.cy = static_cast<std::uint8_t>(h.doorY);
        d.cz = 3u;
        d.h = 2u;
        d.axis = h.doorAxis;
        d.leaf = make_leaf(h.doorAxis);
        out.push_back(d);
    }
    return static_cast<std::uint32_t>(out.size());
}

std::uint32_t substation_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t count = 0u;
    std::uint32_t idx = 0u;
    sub_room_plan(number, seed,
                  [&](const RoomBox& b, std::uint16_t tags,
                      const std::array<std::int16_t, kVerbCount>& v) {
                      const std::uint16_t owner =
                          floor_room_owner(seed, number, idx++, tags);
                      if (room_declare(out, &b, 1, tags, owner, v.data()) !=
                          kNoRoom)
                          ++count;
                  });
    return count;
}

std::uint32_t substation_points(const World& world, int number,
                                std::uint32_t seed, SpawnPoints& out) {
    const SubView v{world.grid(),
                    world.subfields().find<CellType>(kSubMaterialName)};
    std::vector<std::uint64_t> roomCells(kMacroCells / 64u, 0u);
    std::vector<SubCell> cells;
    std::uint32_t residents = 0u;
    std::uint32_t room = 0u;
    sub_room_plan(number, seed,
                  [&](const RoomBox& b, std::uint16_t,
                      const std::array<std::int16_t, kVerbCount>&) {
                      cells.clear();
                      for (int dy = 0; dy < b.sy; ++dy)
                          for (int dx = 0; dx < b.sx; ++dx) {
                              cells.push_back(SubCell{
                                  static_cast<std::uint8_t>(wrap_macro(b.x + dx)),
                                  static_cast<std::uint8_t>(wrap_macro(b.y + dy)),
                                  b.z});
                              for (int dz = 0; dz < b.sz; ++dz) {
                                  const std::size_t bit =
                                      sub_room_bit(b.x + dx, b.y + dy, b.z + dz);
                                  roomCells[bit / 64u] |= std::uint64_t{1} << (bit % 64u);
                              }
                          }
                      residents += sub_spread(
                          v, cells, kSubResidentSpacing,
                          hash3(static_cast<std::uint32_t>(number), seed, room++),
                          SpawnWho::Resident, out);
                  });

    cells.clear();
    for (int z : kSubMobLevels)
        for (int y = 0; y < kSubDimG; y += kSubMobLattice)
            for (int x = 0; x < kSubDimG; x += kSubMobLattice) {
                const std::size_t bit = sub_room_bit(x, y, z);
                if (((roomCells[bit / 64u] >> (bit % 64u)) & 1u) != 0u) continue;
                if (sub_near_lift(x, y)) continue;
                int h = 0;
                if (!sub_foot(v, x * kSubDim + kSubDim / 2, y * kSubDim + kSubDim / 2,
                              z, h))
                    continue;
                cells.push_back(SubCell{static_cast<std::uint8_t>(x),
                                        static_cast<std::uint8_t>(y),
                                        static_cast<std::uint8_t>(z)});
            }
    const std::uint32_t mobs = sub_spread(
        v, cells, kSubMobSpacing,
        hash3(static_cast<std::uint32_t>(number), seed, 0x6D6F62u),
        SpawnWho::Mob, out);
    std::printf("[substation] точки воплощения: жителей %u, мобов %u\n",
                residents, mobs);
    return residents + mobs;
}

}
