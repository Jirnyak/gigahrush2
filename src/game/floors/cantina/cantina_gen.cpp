#include "game/floors/cantina/cantina.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/stain.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace giga::game {

namespace {

struct CantinaMats {
    CellType asphalt;
    CellType brick;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_steel;
    CellType fuel;
    CellType glass;
    CellType lino;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType plaster;
    CellType rubble;
    CellType rust;
    CellType slab_tan;
    CellType smoke;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
    CellType white_ceramic_tile;
};

const CantinaMats& mats() {
    static const CantinaMats m{
        material_row("asphalt"),
        material_row("brick"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_steel"),
        material_row("fuel"),
        material_row("glass"),
        material_row("lino"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("rubble"),
        material_row("rust"),
        material_row("slab_tan"),
        material_row("smoke"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water"),
        material_row("white_ceramic_tile")};
    return m;
}

inline constexpr int kDim = kMacroDim;
inline constexpr int kGalleryWalkZ = 9;
inline constexpr int kGalleryCeilZ = 14;
inline constexpr int kMainHallX = 40;
inline constexpr int kMainHallY = 40;
inline constexpr int kMainHallHalf = 22;
inline constexpr int kKitchenX = 88;
inline constexpr int kKitchenY = 40;
inline constexpr int kKitchenHalf = 16;
inline constexpr int kCellarX = 40;
inline constexpr int kCellarY = 88;
inline constexpr int kCellarHalf = 14;
inline constexpr int kColdX = 114;
inline constexpr int kColdY = 46;

inline constexpr std::uint64_t kAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kPaneX3 = 0x0808080808080808ull;
inline constexpr std::uint64_t kEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kVatRing = 0xFF818181818181FFull;

inline constexpr int kWingHeap[4][2] = {{48, 16}, {16, 48}, {48, 80}, {80, 48}};

inline constexpr CantinaRect kS1Rects[3] = {
    {33, 63, 37, 67},
    {33, 13, 37, 17},
    {13, 33, 17, 37},
};

inline constexpr CantinaRect kS2Rects[3] = {
    {121, 43, 125, 49},
    {105, 8, 109, 14},
    {120, 62, 124, 68},
};

inline std::uint8_t w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline std::uint32_t ca_seed_salt(std::uint32_t seed, int number) {
    const std::uint32_t s =
        hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                 0xCA716Au);
    return s == 0u ? 0xCA716Au : s;
}

struct CaSeedLayout {
    int wingFall;
    int s1Idx;
    int s2Idx;
    int navRot;
};

inline CaSeedLayout ca_layout_of(std::uint32_t seed, int number) {
    const std::uint32_t s = ca_seed_salt(seed, number);
    return CaSeedLayout{
        static_cast<int>(s & 3u),
        static_cast<int>((s >> 2) % 3u),
        static_cast<int>((s >> 4) % 3u),
        static_cast<int>((s >> 12) & 3u),
    };
}

inline int ca_abs(int v) { return v < 0 ? -v : v; }

inline bool ca_in_hall(int x, int y) {
    return ca_abs(x - kMainHallX) <= kMainHallHalf &&
           ca_abs(y - kMainHallY) <= kMainHallHalf;
}

inline bool ca_in_kitchen(int x, int y) {
    return ca_abs(x - kKitchenX) <= kKitchenHalf &&
           ca_abs(y - kKitchenY) <= kKitchenHalf;
}

inline bool ca_in_cellar(int x, int y) {
    return ca_abs(x - kCellarX) <= kCellarHalf &&
           ca_abs(y - kCellarY) <= kCellarHalf;
}

inline bool ca_in_cellar_stair_well(int x, int y) {
    if (y != 88 && y != 89) return false;
    return (x >= 23 && x <= 30) || (x >= 50 && x <= 57);
}

void stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                     int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kWallX34 : kWallY34;
    for (int wz = 0; wz < kSubDim; ++wz) put_bits(g, sm, x, y, z, wz, pat, mat);
}

void ca_stamp_deck(MacroGrid& g, SubField<CellType>& sm, int x, int y, int z,
                   CellType deck, CellType under) {
    put_bits(g, sm, x, y, z, 6, kAllBits, under);
    put_bits(g, sm, x, y, z, 7, kAllBits, deck);
}

void ca_stamp_base_and_cellar(MacroGrid& g, SubField<CellType>& sm) {
    for (int y = 0; y < kDim; ++y) {
        for (int x = 0; x < kDim; ++x) {
            put_cell(g, sm, x, y, 0, mats().concrete);
            if (ca_in_cellar(x, y) || ca_in_cellar_stair_well(x, y)) {
                put_bits(g, sm, x, y, 0, 7, kAllBits, mats().dirty_concrete);
                continue;
            }
            put_cell(g, sm, x, y, 1, mats().dirty_concrete);
            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kAllBits, mats().concrete);

            CellType surf = mats().terrazzo;
            if (ca_in_hall(x, y)) {
                surf = ((x + y) & 1) == 0 ? mats().terrazzo : mats().ceramic_tile;
            } else if (ca_in_kitchen(x, y)) {
                surf = mats().white_ceramic_tile;
            }
            put_bits(g, sm, x, y, 2, 7, kAllBits, surf);
        }
    }

    for (int y = 0; y < kDim; ++y) {
        for (int x = 0; x < kDim; ++x) {
            if (ca_in_cellar(x, y) || ca_in_cellar_stair_well(x, y)) continue;
            const bool rib = ((x & 7) == 0) || ((y & 7) == 0);
            if (rib) put_bits(g, sm, x, y, 2, 7, kAllBits, mats().slab_tan);
        }
    }

    for (int z = kGalleryCeilZ; z <= kGalleryCeilZ + 3; ++z) {
        for (int y = 0; y < kDim; ++y)
            for (int x = 0; x < kDim; ++x) put_cell(g, sm, x, y, z, mats().concrete);
    }
    for (int dy = -6; dy <= 6; ++dy) {
        for (int dx = -6; dx <= 6; ++dx) {
            if (ca_abs(dx) != 6 && ca_abs(dy) != 6) continue;
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, kCellarX + dx, kCellarY + dy, 1, wz, kAllBits,
                         mats().dirty_concrete);
        }
    }

    for (int x = 26; x <= 54; ++x) {
        const bool rib = ((x - 26) & 3) == 0;
        for (int y = 74; y <= 81; ++y) {
            const CellType tile =
                ((x + y) & 1) == 0 ? mats().terrazzo : mats().ceramic_tile;
            put_bits(g, sm, x, y, 0, 7, kAllBits, tile);
            put_cell(g, sm, x, y, 5, mats().concrete);
            if (rib) put_bits(g, sm, x, y, 4, 7, kAllBits, mats().painted_concrete);
        }
        for (int z = 1; z <= 4; ++z) {
            put_cell(g, sm, x, 73, z,
                     rib ? mats().brick
                         : (z <= 2 ? mats().white_ceramic_tile : mats().plaster));
        }
        if (x >= 36 && x <= 45) {
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, x, 79, 1, wz, kAllBits,
                         wz == 3 ? mats().tin : mats().white_ceramic_tile);
        }
    }
    for (int y = 74; y <= 81; ++y) {
        for (int z = 1; z <= 4; ++z) {
            if (y >= 75 && y <= 77 && z <= 2) continue;
            put_cell(g, sm, 54, y, z,
                     z <= 2 ? mats().white_ceramic_tile : mats().brick);
        }
    }
}

void ca_stamp_hall_walls(MacroGrid& g, SubField<CellType>& sm,
                         const CaSeedLayout& lay) {
    const int x0 = kMainHallX - kMainHallHalf;
    const int x1 = kMainHallX + kMainHallHalf;
    const int y0 = kMainHallY - kMainHallHalf;
    const int y1 = kMainHallY + kMainHallHalf;
    for (int x = x0; x <= x1; ++x) {
        for (int z = 3; z <= 12; ++z) {
            const bool door = (x == kMainHallX && z <= 4);
            const bool galPass =
                (x >= kMainHallX - 1 && x <= kMainHallX + 1 && z >= 8 && z <= 10);
            if (door || galPass) continue;
            const bool skipSouthS1 =
                (lay.s1Idx == 1 && x >= 34 && x <= 36 && z >= 3 && z <= 5);
            const bool skipNorthS1 =
                (lay.s1Idx == 0 && x >= 34 && x <= 36 && z >= 3 && z <= 5);
            if (!skipSouthS1)
                put_cell(g, sm, x, y0, z,
                         z == 3 ? mats().white_ceramic_tile : mats().brick);
            if (!skipNorthS1)
                put_cell(g, sm, x, y1, z,
                         z == 3 ? mats().white_ceramic_tile : mats().brick);
        }
    }
    for (int y = y0; y <= y1; ++y) {
        for (int z = 3; z <= 12; ++z) {
            const bool centerDoor = (y == kMainHallY && z <= 4);
            const bool westFlank =
                ((y >= 26 && y <= 27) || (y >= 53 && y <= 54)) && z <= 4;
            const bool eastFlank =
                ((y >= 31 && y <= 32) || (y >= 48 && y <= 49)) && z <= 4;
            const bool skipWestS1 =
                (lay.s1Idx == 2 && y >= 34 && y <= 36 && z >= 3 && z <= 5);
            if (!centerDoor && !westFlank && !skipWestS1)
                put_cell(g, sm, x0, y, z,
                         z == 3 ? mats().white_ceramic_tile : mats().brick);
            if (!centerDoor && !eastFlank)
                put_cell(g, sm, x1, y, z,
                         z == 3 ? mats().white_ceramic_tile : mats().brick);
        }
    }
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) put_cell(g, sm, x, y, 13, mats().concrete);

    static constexpr int kHallCols[4][2] = {{30, 30}, {50, 30}, {30, 50}, {50, 50}};
    for (const auto& col : kHallCols) {
        for (int z = 3; z <= 12; ++z)
            put_cell(g, sm, col[0], col[1], z,
                     z <= 4 ? mats().white_ceramic_tile : mats().brick);
    }

    for (int y = 28; y <= 35; ++y) {
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, 56, y, 3, wz, kAllBits,
                     wz == 3 ? mats().tin : mats().white_ceramic_tile);
    }
    for (int y = 45; y <= 52; ++y) {
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, 56, y, 3, wz, kAllBits,
                     wz == 3 ? mats().tin : mats().white_ceramic_tile);
    }
    for (int x = 24; x <= 28; ++x) {
        for (int wz = 0; wz < 4; ++wz) {
            put_bits(g, sm, x, 35, 3, wz, kAllBits,
                     wz == 3 ? mats().tin : mats().brick);
            put_bits(g, sm, x, 45, 3, wz, kAllBits,
                     wz == 3 ? mats().tin : mats().brick);
        }
    }
}

void ca_stamp_kitchen_block(MacroGrid& g, SubField<CellType>& sm) {
    const int x0 = kKitchenX - kKitchenHalf;
    const int x1 = kKitchenX + kKitchenHalf;
    const int y0 = kKitchenY - kKitchenHalf;
    const int y1 = kKitchenY + kKitchenHalf;
    for (int x = x0; x <= x1; ++x) {
        for (int z = 3; z <= 7; ++z) {
            const bool southPass = (x >= 98 && x <= 99 && z <= 4);
            if (!southPass)
                put_cell(g, sm, x, y0, z, mats().white_ceramic_tile);
            const bool northDoor =
                (x >= kKitchenX - 2 && x <= kKitchenX + 2 && z <= 5);
            const bool skipS1b =
                (x >= 95 && x <= 98 && z >= 3 && z <= 5);
            if (!northDoor && !skipS1b)
                put_cell(g, sm, x, y1, z, mats().white_ceramic_tile);
        }
    }
    for (int y = y0; y <= y1; ++y) {
        for (int z = 3; z <= 7; ++z) {
            const bool eastServiceDoor = (y >= 45 && y <= 46 && z <= 4);
            if (!eastServiceDoor)
                put_cell(g, sm, x1, y, z, mats().white_ceramic_tile);
            const bool westDoor =
                (y >= kKitchenY - 2 && y <= kKitchenY + 2 && z <= 5);
            const bool passOpen = (y >= 34 && y <= 42 && z <= 3);
            const bool passGlass = (y >= 34 && y <= 42 && (z == 4 || z == 5));
            if (westDoor || passOpen) continue;
            if (passGlass) {
                for (int wz = 0; wz < kSubDim; ++wz)
                    put_bits(g, sm, x0, y, z, wz, kPaneX3, mats().glass);
                continue;
            }
            put_cell(g, sm, x0, y, z, mats().white_ceramic_tile);
        }
    }
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) put_cell(g, sm, x, y, 8, mats().concrete);

    for (int x = kKitchenX - 12; x <= kKitchenX + 6; x += 6) {
        for (int wz = 0; wz < kSubDim; ++wz) {
            put_bits(g, sm, x, kKitchenY - 12, 6, wz, kVatRing, mats().tin);
            put_bits(g, sm, x, kKitchenY - 12, 7, wz, kVatRing, mats().tin);
        }
    }

    for (int x = kKitchenX - 8; x <= kKitchenX + 8; ++x) {
        if (x >= kKitchenX - 2 && x <= kKitchenX + 2) continue;
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, x, kKitchenY + 2, 3, wz, kAllBits,
                     wz == 3 ? mats().tin : mats().white_ceramic_tile);
    }
}

void ca_stamp_cold_store(MacroGrid& g, SubField<CellType>& sm, int x0, int y0,
                         int half, bool northEntry, bool eastS2Gap,
                         int s2Y0, int s2Y1) {
    const int x1 = x0 + 2 * half;
    const int y1 = y0 + 2 * half;
    for (int x = x0; x <= x1; ++x) {
        for (int z = 3; z <= 6; ++z) {
            put_cell(g, sm, x, y0, z, mats().white_ceramic_tile);
            const bool nDoor =
                northEntry && (x >= x0 + half - 1 && x <= x0 + half && z <= 4);
            if (!nDoor) put_cell(g, sm, x, y1, z, mats().white_ceramic_tile);
        }
    }
    for (int y = y0; y <= y1; ++y) {
        for (int z = 3; z <= 6; ++z) {
            if (!(y == y0 + half && z <= 5))
                put_cell(g, sm, x0, y, z, mats().white_ceramic_tile);
            const bool skipS2 =
                eastS2Gap && (y >= s2Y0 && y <= s2Y1 && z >= 3 && z <= 5);
            const bool backBypass =
                !eastS2Gap && (y >= y0 + half - 1 && y <= y0 + half && z <= 4);
            if (!skipS2 && !backBypass)
                put_cell(g, sm, x1, y, z, mats().white_ceramic_tile);
        }
    }
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) put_cell(g, sm, x, y, 7, mats().concrete);
    for (int y = y0 + 2; y <= y1 - 2; y += 3) {
        for (int x = x0 + 2; x <= x1 - 2; x += 3)
            put_bits(g, sm, x, y, 6, 0, kAllBits, mats().glass);
    }
}

void ca_stamp_aux_rooms(MacroGrid& g, SubField<CellType>& sm,
                        const CaSeedLayout& lay) {
    for (int x = 107; x <= 119; ++x) {
        for (int z = 3; z <= 6; ++z) {
            const bool northDoor = (x >= 113 && x <= 114 && z <= 4);
            if (!northDoor) put_cell(g, sm, x, 59, z, mats().brick);
            put_cell(g, sm, x, 71, z, mats().brick);
        }
    }
    for (int y = 59; y <= 71; ++y) {
        for (int z = 3; z <= 6; ++z) {
            const bool westDoor = (y >= 64 && y <= 65 && z <= 4);
            if (!westDoor) put_cell(g, sm, 107, y, z, mats().brick);
            const bool skipS2 =
                (lay.s2Idx == 2 && y >= 64 && y <= 66 && z >= 3 && z <= 5);
            if (!skipS2) put_cell(g, sm, 119, y, z, mats().brick);
        }
    }
    for (int y = 59; y <= 71; ++y)
        for (int x = 107; x <= 119; ++x)
            put_cell(g, sm, x, y, 7, mats().concrete);

    for (int x = 63; x <= 75; ++x) {
        for (int z = 3; z <= 6; ++z) {
            const bool southDoor = (x >= 68 && x <= 69 && z <= 4);
            if (!southDoor)
                put_cell(g, sm, x, 99, z,
                         z == 3 ? mats().brick : mats().painted_concrete);
            put_cell(g, sm, x, 111, z,
                     z == 3 ? mats().brick : mats().painted_concrete);
        }
    }
    for (int y = 99; y <= 111; ++y) {
        for (int z = 3; z <= 6; ++z) {
            put_cell(g, sm, 63, y, z,
                     z == 3 ? mats().brick : mats().painted_concrete);
            const bool eastDoor = (y >= 104 && y <= 105 && z <= 4);
            if (!eastDoor)
                put_cell(g, sm, 75, y, z,
                         z == 3 ? mats().brick : mats().painted_concrete);
        }
    }
    for (int y = 99; y <= 111; ++y)
        for (int x = 63; x <= 75; ++x) put_cell(g, sm, x, y, 7, mats().concrete);

    for (int x = 0; x <= 9; ++x) {
        for (int z = 3; z <= 6; ++z) {
            put_cell(g, sm, x, 55, z, mats().white_ceramic_tile);
            put_cell(g, sm, x, 65, z, mats().white_ceramic_tile);
        }
    }
    for (int y = 55; y <= 65; ++y) {
        for (int z = 3; z <= 6; ++z) {
            put_cell(g, sm, 0, y, z, mats().white_ceramic_tile);
            const bool eastDoor = (y >= 59 && y <= 60 && z <= 4);
            if (!eastDoor)
                put_cell(g, sm, 9, y, z, mats().white_ceramic_tile);
        }
    }
    for (int y = 55; y <= 65; ++y)
        for (int x = 0; x <= 9; ++x) put_cell(g, sm, x, y, 7, mats().concrete);
}

void ca_stamp_vat_row(MacroGrid& g, SubField<CellType>& sm, int y) {
    for (int x = kKitchenX - 12; x <= kKitchenX + 12; x += 6) {
        for (int wz = 0; wz < 2; ++wz)
            put_bits(g, sm, x, y, 3, wz, kAllBits, mats().tin);
        for (int wz = 2; wz < 7; ++wz)
            put_bits(g, sm, x, y, 3, wz, kVatRing, mats().tin);
    }
}

void ca_stamp_galleries(MacroGrid& g, SubField<CellType>& sm) {
    for (int a = 0; a < kDim; ++a) {
        const int nearA = a & 63;
        const bool inLift = (nearA >= 15 && nearA <= 17);
        if (inLift) continue;
        for (int line : {16, 80}) {
            ca_stamp_deck(g, sm, a, line, kGalleryWalkZ - 1, mats().tread,
                          mats().dirty_concrete);
            ca_stamp_deck(g, sm, a, line + 1, kGalleryWalkZ - 1, mats().tread,
                          mats().dirty_concrete);
            ca_stamp_deck(g, sm, line, a, kGalleryWalkZ - 1, mats().tread,
                          mats().dirty_concrete);
            ca_stamp_deck(g, sm, line + 1, a, kGalleryWalkZ - 1, mats().tread,
                          mats().dirty_concrete);
            for (int wz = 0; wz < 3; ++wz) {
                put_bits(g, sm, a, line, kGalleryWalkZ, wz, kEdgeY0,
                         mats().pipe_metal);
                put_bits(g, sm, a, line + 1, kGalleryWalkZ, wz, kEdgeY7,
                         mats().pipe_metal);
                put_bits(g, sm, line, a, kGalleryWalkZ, wz, kEdgeX0,
                         mats().pipe_metal);
                put_bits(g, sm, line + 1, a, kGalleryWalkZ, wz, kEdgeX7,
                         mats().pipe_metal);
            }
        }
    }
}

void ca_stamp_gallery_stairs(MacroGrid& g, SubField<CellType>& sm, int x0,
                             int y0, int dxStep) {
    for (int s = 0; s < 56; ++s) {
        const int topH = 23 + (s * 48) / 55;
        const int bx = x0 + dxStep * (s >> 3);
        const int sx = dxStep > 0 ? (s & 7) : (7 - (s & 7));
        std::uint64_t mask = 0ull;
        for (int sy = 0; sy < kSubDim; ++sy)
            mask |= std::uint64_t{1} << (sy * kSubDim + sx);
        for (int lane = 0; lane < 2; ++lane) {
            for (int h = topH - 1; h <= topH; ++h) {
                const CellType mat =
                    h == topH ? mats().tread : mats().dirty_concrete;
                put_bits(g, sm, bx, y0 + lane, h >> 3, h & 7, mask, mat);
            }
        }
    }
}

void ca_stamp_cellar_stairs(MacroGrid& g, SubField<CellType>& sm, int x0,
                            int y0, int dxStep) {
    for (int s = 0; s < 64; ++s) {
        const int topH = 23 - (s * 16) / 63;
        const int bx = x0 + dxStep * (s >> 3);
        const int sx = dxStep > 0 ? (s & 7) : (7 - (s & 7));
        std::uint64_t mask = 0ull;
        for (int sy = 0; sy < kSubDim; ++sy)
            mask |= std::uint64_t{1} << (sy * kSubDim + sx);
        for (int lane = 0; lane < 2; ++lane) {
            const int ly = y0 + lane;
            for (int h = topH - 1; h <= topH; ++h) {
                if (h < 0) continue;
                const CellType mat =
                    h == topH ? mats().tread : mats().dirty_concrete;
                put_bits(g, sm, bx, ly, h >> 3, h & 7, mask, mat);
            }
        }
    }
}

void ca_stamp_lift_vestibules(MacroGrid& g, SubField<CellType>& sm,
                              const CaSeedLayout& lay) {
    const CellType navAccent[4] = {
        mats().ceramic_tile,
        mats().lino,
        mats().door_steel,
        mats().slab_tan,
    };
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        const CellType accent = navAccent[(hub + lay.navRot) & 3];

        for (int z = 3; z < kGalleryCeilZ; ++z) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const bool outer = (dx == -1 || dx == 1 || dy == -1 || dy == 1);
                    put_cell(g, sm, cx + dx, cy + dy, z,
                             outer ? accent : mats().concrete);
                }
            }
        }

        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                if (ca_abs(dx) <= 1 && ca_abs(dy) <= 1) continue;
                put_cell(g, sm, cx + dx, cy + dy, 2, mats().dirty_concrete);
                const CellType top =
                    (dx == 0 || dy == 0) ? mats().tread : mats().terrazzo;
                put_bits(g, sm, cx + dx, cy + dy, 2, 7, kAllBits, top);
                if (ca_abs(dx) == 4 || ca_abs(dy) == 4)
                    put_cell(g, sm, cx + dx, cy + dy, 7,
                             (ca_abs(dx) == 4 && ca_abs(dy) == 4)
                                 ? mats().brick
                                 : mats().painted_concrete);
            }
        }

        for (int sdy : {-4, 4}) {
            for (int sdx : {-4, 4}) {
                for (int z = 3; z <= 6; ++z)
                    put_cell(g, sm, cx + sdx, cy + sdy, z,
                             z <= 4 ? mats().white_ceramic_tile : mats().brick);
            }
        }

        for (int s = 1; s <= 10; ++s) {
            const CellType stripe = (s & 1) == 0 ? accent : mats().terrazzo;
            put_bits(g, sm, cx + 4 + s, cy, 2, 7, kAllBits, stripe);
            put_bits(g, sm, cx - 4 - s, cy, 2, 7, kAllBits, stripe);
            put_bits(g, sm, cx, cy + 4 + s, 2, 7, kAllBits, stripe);
            put_bits(g, sm, cx, cy - 4 - s, 2, 7, kAllBits, stripe);
        }
    }
}

void ca_stamp_airlock(MacroGrid& g, SubField<CellType>& sm, int x0, int y0,
                      bool doorSouth) {
    const int x1 = x0 + 8;
    const int y1 = y0 + 5;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const bool border = (x == x0 || x == x1 || y == y0 || y == y1);
            if (!border) continue;
            const bool door = x == x0 + 4 && (doorSouth ? y == y0 : y == y1);
            for (int z = 3; z <= 6; ++z) {
                if (door && z <= 4) continue;
                put_cell(g, sm, x, y, z,
                         z == 3 ? mats().brick : mats().door_steel);
            }
        }
    }
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) put_cell(g, sm, x, y, 7, mats().concrete);
}

void ca_stamp_wing_fall(MacroGrid& g, SubField<CellType>& sm, int wing) {
    const int hx = kWingHeap[wing & 3][0];
    const int hy = kWingHeap[wing & 3][1];
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            const std::uint32_t h = hash3(static_cast<std::uint32_t>(hx + dx),
                                          static_cast<std::uint32_t>(hy + dy),
                                          0xCA77u);
            const int heapH = static_cast<int>((h >> 3) % 3u);
            for (int dz = 0; dz <= heapH; ++dz)
                put_bits(g, sm, hx + dx, hy + dy, kGalleryWalkZ, dz, kAllBits,
                         dz == heapH ? mats().rubble : mats().tin);
        }
    }
}

void ca_stamp_secrets(MacroGrid& g, SubField<CellType>& sm,
                      const CaSeedLayout& lay) {
    const CantinaRect s1 = kS1Rects[lay.s1Idx];
    for (int y = s1.y0 - 1; y <= s1.y1 + 1; ++y) {
        for (int x = s1.x0 - 1; x <= s1.x1 + 1; ++x) {
            const bool inside =
                (x >= s1.x0 && x <= s1.x1 && y >= s1.y0 && y <= s1.y1);
            put_cell(g, sm, x, y, 6, mats().dirty_concrete);
            if (inside) {
                put_bits(g, sm, x, y, 2, 7, kAllBits, mats().lino);
                continue;
            }
            const bool frontN =
                (lay.s1Idx == 0 && y == s1.y0 - 1 && x >= 34 && x <= 36);
            const bool frontS =
                (lay.s1Idx == 1 && y == s1.y1 + 1 && x >= 34 && x <= 36);
            const bool frontW =
                (lay.s1Idx == 2 && x == s1.x1 + 1 && y >= 34 && y <= 36);
            if (frontN || frontS) {
                stamp_thin_wall(g, sm, x, y, 3, 1, mats().plaster);
                stamp_thin_wall(g, sm, x, y, 4, 1, mats().plaster);
                stamp_thin_wall(g, sm, x, y, 5, 1, mats().glass);
                continue;
            }
            if (frontW) {
                stamp_thin_wall(g, sm, x, y, 3, 0, mats().plaster);
                stamp_thin_wall(g, sm, x, y, 4, 0, mats().plaster);
                stamp_thin_wall(g, sm, x, y, 5, 0, mats().glass);
                continue;
            }
            const bool sharedHallWall =
                (lay.s1Idx == 0 && y == s1.y0 - 1) ||
                (lay.s1Idx == 1 && y == s1.y1 + 1) ||
                (lay.s1Idx == 2 && x == s1.x1 + 1);
            if (sharedHallWall) continue;
            for (int z = 3; z <= 5; ++z)
                put_cell(g, sm, x, y, z,
                         z == 3 ? mats().brick : mats().painted_concrete);
        }
    }

    for (int y = kCantinaS1b.y0 - 1; y <= kCantinaS1b.y1 + 1; ++y) {
        for (int x = kCantinaS1b.x0 - 1; x <= kCantinaS1b.x1 + 1; ++x) {
            const bool inside =
                (x >= kCantinaS1b.x0 && x <= kCantinaS1b.x1 &&
                 y >= kCantinaS1b.y0 && y <= kCantinaS1b.y1);
            put_cell(g, sm, x, y, 6, mats().dirty_concrete);
            if (inside) {
                put_bits(g, sm, x, y, 2, 7, kAllBits, mats().lino);
                continue;
            }
            if (y == kCantinaS1b.y0 - 1) {
                if (x >= 95 && x <= 98) {
                    stamp_thin_wall(g, sm, x, y, 3, 1, mats().plaster);
                    stamp_thin_wall(g, sm, x, y, 4, 1, mats().plaster);
                    stamp_thin_wall(g, sm, x, y, 5, 1, mats().glass);
                }
                continue;
            }
            for (int z = 3; z <= 5; ++z)
                put_cell(g, sm, x, y, z,
                         z == 3 ? mats().white_ceramic_tile : mats().brick);
        }
    }

    const CantinaRect s2 = kS2Rects[lay.s2Idx];
    const int s2MidY = (s2.y0 + s2.y1) / 2;
    for (int y = s2.y0; y <= s2.y1; ++y) {
        for (int x = s2.x0 - 4; x <= s2.x1; ++x)
            put_cell(g, sm, x, y, 2, mats().asphalt);
    }
    for (int y = s2.y0 - 1; y <= s2.y1 + 1; ++y) {
        for (int x = s2.x0 - 1; x <= s2.x1 + 1; ++x) {
            const bool inside =
                (x >= s2.x0 && x <= s2.x1 && y >= s2.y0 && y <= s2.y1);
            put_cell(g, sm, x, y, 7, mats().concrete);
            if (inside) continue;
            if (x == s2.x0 - 1) {
                if (y >= s2MidY - 1 && y <= s2MidY + 1) {
                    stamp_thin_wall(g, sm, x, y, 3, 0, mats().rust);
                    stamp_thin_wall(g, sm, x, y, 4, 0, mats().rust);
                    stamp_thin_wall(g, sm, x, y, 5, 0, mats().glass);
                }
                continue;
            }
            for (int z = 3; z <= 6; ++z)
                put_cell(g, sm, x, y, z,
                         z <= 4 ? mats().white_ceramic_tile : mats().concrete);
        }
    }
}

}

int cantina_s1_index(int number, std::uint32_t seed) {
    return ca_layout_of(seed, number).s1Idx;
}

int cantina_s2_index(int number, std::uint32_t seed) {
    return ca_layout_of(seed, number).s2Idx;
}

CantinaRect cantina_s1_rect(int number, std::uint32_t seed) {
    return kS1Rects[ca_layout_of(seed, number).s1Idx];
}

CantinaRect cantina_s2_rect(int number, std::uint32_t seed) {
    return kS2Rects[ca_layout_of(seed, number).s2Idx];
}

void cantina_declare_rules(World& world, int, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kCantinaGravity;
}

void cantina_apply_rules(World& world, int, std::uint32_t) {
    const MacroGrid& g = world.grid();
    const CellType waterMat = mats().water;
    const CellType fuelMat = mats().fuel;
    const CellType smokeMat = mats().smoke;

    for (int y = kKitchenY - 10; y <= kKitchenY + 8; y += 18) {
        for (int x = kKitchenX - 12; x <= kKitchenX + 12; x += 6) {
            const CellType liquid = ((x + y) & 7) != 0 ? waterMat : fuelMat;
            for (int sz = 2; sz <= 4; ++sz)
                for (int sy = 1; sy <= 6; ++sy)
                    for (int sx = 1; sx <= 6; ++sx)
                        put_atom(world, x, y, 3, sx, sy, sz, liquid);
        }
    }

    for (int x = kKitchenX - 12; x <= kKitchenX + 6; x += 6) {
        for (int sz = 4; sz < kSubDim; ++sz)
            for (int sy = 1; sy <= 6; ++sy)
                for (int sx = 1; sx <= 6; ++sx)
                    put_atom(world, x, kKitchenY - 12, 7, sx, sy, sz, smokeMat);
    }

    for (int y = kCellarY - 5; y <= kCellarY + 5; ++y) {
        for (int x = kCellarX - 5; x <= kCellarX + 5; ++x) {
            if (!g.mask(wrap_macro(x), wrap_macro(y), 1).empty()) continue;
            for (int sz = 0; sz <= 2; ++sz)
                for (int sy = 0; sy < kSubDim; ++sy)
                    for (int sx = 0; sx < kSubDim; ++sx)
                        put_atom(world, x, y, 1, sx, sy, sz, waterMat);
        }
    }
}

void generate_cantina_floor(World& world, int number, std::uint32_t seed) {
    const CaSeedLayout lay = ca_layout_of(seed, number);
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();

    sm.reserve_pages(240000);
    for (int z = 0; z < kDim; ++z)
        for (int y = 0; y < kDim; ++y)
            for (int x = 0; x < kDim; ++x) put_cell(g, sm, x, y, z, kCellAir);
    ca_stamp_base_and_cellar(g, sm);
    ca_stamp_hall_walls(g, sm, lay);
    ca_stamp_kitchen_block(g, sm);
    ca_stamp_cold_store(g, sm, kColdX - 6, kColdY - 6, 6, false,
                        lay.s2Idx == 0, 45, 47);
    ca_stamp_cold_store(g, sm, 94, 6, 5, true, lay.s2Idx == 1, 10, 12);
    ca_stamp_aux_rooms(g, sm, lay);
    for (int y = kKitchenY - 10; y <= kKitchenY + 8; y += 18)
        ca_stamp_vat_row(g, sm, y);
    ca_stamp_galleries(g, sm);
    ca_stamp_gallery_stairs(g, sm, 41, 26, +1);
    ca_stamp_gallery_stairs(g, sm, 55, 50, -1);
    ca_stamp_cellar_stairs(g, sm, 23, 88, +1);
    ca_stamp_cellar_stairs(g, sm, 57, 88, -1);
    ca_stamp_lift_vestibules(g, sm, lay);
    ca_stamp_airlock(g, sm, 0, 0, true);
    ca_stamp_airlock(g, sm, 76, 90, false);
    ca_stamp_wing_fall(g, sm, lay.wingFall);
    ca_stamp_secrets(g, sm, lay);
}

std::uint32_t cantina_doorways(int, std::uint32_t, std::vector<Doorway>& out) {
    out.clear();
    const SubMask leafX = [] {
        SubMask m;
        for (int wz = 0; wz < kSubDim; ++wz) m.words[wz] = kWallX34;
        return m;
    }();
    const SubMask leafY = [] {
        SubMask m;
        for (int wz = 0; wz < kSubDim; ++wz) m.words[wz] = kWallY34;
        return m;
    }();
    out.push_back(Doorway{w8(kMainHallX), w8(kMainHallY - kMainHallHalf), 3u,
                          2u, 1u, leafY});
    out.push_back(Doorway{w8(kMainHallX), w8(kMainHallY + kMainHallHalf), 3u,
                          2u, 1u, leafY});
    out.push_back(Doorway{w8(kMainHallX - kMainHallHalf), w8(kMainHallY), 3u,
                          2u, 0u, leafX});
    out.push_back(Doorway{w8(kMainHallX + kMainHallHalf), w8(kMainHallY), 3u,
                          2u, 0u, leafX});
    out.push_back(Doorway{w8(kKitchenX + kKitchenHalf), w8(45), 3u, 2u, 0u,
                          leafX});
    out.push_back(Doorway{w8(107), w8(64), 3u, 2u, 0u, leafX});
    out.push_back(Doorway{w8(68), w8(99), 3u, 2u, 1u, leafY});
    out.push_back(Doorway{w8(9), w8(59), 3u, 2u, 0u, leafX});
    return static_cast<std::uint32_t>(out.size());
}

namespace {

template <class Plan>
void ca_room_plan(int number, std::uint32_t seed, Plan&& plan) {
    auto decl = [&](int x, int y, int z, int sx, int sy, int sz,
                    std::uint16_t tags, const std::int16_t* v) {
        const RoomBox box{w8(x), w8(y), static_cast<std::uint8_t>(z),
                          static_cast<std::uint8_t>(sx),
                          static_cast<std::uint8_t>(sy),
                          static_cast<std::uint8_t>(sz)};
        plan(&box, 1, tags, v);
    };

    std::int16_t vGal[kVerbCount] = {};
    vGal[kVerbStore] = 6;
    vGal[kVerbSocial] = 4;

    const int galLines[4] = {16, 80, 16, 80};
    const bool galAlongX[4] = {true, true, false, false};
    for (int line = 0; line < 4; ++line) {
        const int segStart[2] = {29, 93};
        const int segLen[2] = {38, 22};
        for (int seg = 0; seg < 2; ++seg) {
            if (galAlongX[line]) {
                decl(segStart[seg], galLines[line], kGalleryWalkZ, segLen[seg],
                     2, 3, 0u, vGal);
            } else {
                decl(galLines[line], segStart[seg], kGalleryWalkZ, 2,
                     segLen[seg], 3, 0u, vGal);
            }
        }
    }

    std::int16_t vHall[kVerbCount] = {};
    vHall[kVerbEat] = 20;
    vHall[kVerbSocial] = 16;
    vHall[kVerbDrink] = 12;
    decl(28, 28, 3, 31, 31, 3, 0u, vHall);

    std::int16_t vKitchen[kVerbCount] = {};
    vKitchen[kVerbStore] = 24;
    vKitchen[kVerbSocial] = 6;
    decl(74, 29, 3, 29, 26, 3, 0u, vKitchen);

    std::int16_t vCold[kVerbCount] = {};
    vCold[kVerbStore] = 22;
    decl(kColdX - 6, kColdY - 6, 3, 13, 13, 3, 0u, vCold);
    decl(94, 6, 3, 11, 10, 3, 0u, vCold);

    std::int16_t vServe[kVerbCount] = {};
    vServe[kVerbEat] = 14;
    vServe[kVerbStore] = 8;
    decl(64, 34, 3, 7, 9, 3, 0u, vServe);

    std::int16_t vPantry[kVerbCount] = {};
    vPantry[kVerbStore] = 24;
    decl(kColdX - 6, 60, 3, 11, 11, 3, 0u, vPantry);

    std::int16_t vOffice[kVerbCount] = {};
    vOffice[kVerbStore] = 12;
    vOffice[kVerbSocial] = 8;
    decl(64, 100, 3, 11, 11, 3, 0u, vOffice);

    std::int16_t vSan[kVerbCount] = {};
    vSan[kVerbToilet] = 18;
    vSan[kVerbDrink] = 8;
    decl(1, 56, 3, 8, 9, 3, 0u, vSan);

    std::int16_t vCellar[kVerbCount] = {};
    vCellar[kVerbStore] = 12;
    vCellar[kVerbSocial] = 4;
    decl(29, kCellarY - 14, 1, 26, 26, 2, 0u, vCellar);

    std::int16_t vHerm[kVerbCount] = {};
    vHerm[kVerbShelter] = 16;
    vHerm[kVerbStore] = 10;
    vHerm[kVerbSocial] = 6;
    decl(0, 0, 3, 8, 6, 3, kRoomTagHermetic, vHerm);
    decl(76, 90, 3, 9, 6, 3, kRoomTagHermetic, vHerm);

    std::int16_t vSecret[kVerbCount] = {};
    vSecret[kVerbStore] = 28;
    const CantinaRect s1 = cantina_s1_rect(number, seed);
    decl(s1.x0, s1.y0, 3, s1.x1 - s1.x0 + 1, s1.y1 - s1.y0 + 1, 3, 0u, vSecret);
    decl(kCantinaS1b.x0, kCantinaS1b.y0, 3,
         kCantinaS1b.x1 - kCantinaS1b.x0 + 1,
         kCantinaS1b.y1 - kCantinaS1b.y0 + 1, 3, 0u, vSecret);
    const CantinaRect s2 = cantina_s2_rect(number, seed);
    decl(s2.x0, s2.y0, 3, s2.x1 - s2.x0 + 1, s2.y1 - s2.y0 + 1, 3, 0u, vSecret);
}

inline constexpr GravityFrame kCaFrame = regime_frame(kCantinaGravity);
inline constexpr int kCaResidentStride = 4;
inline constexpr int kCaBodyW = 4;
inline constexpr int kCaBodyH = 8;
inline constexpr int kCaMobMinW = 4;
inline constexpr int kCaMobMaxW = 8;
inline constexpr int kCaMobMinH = 4;
inline constexpr int kCaMobMaxH = 16;
inline constexpr int kCaMobBin = 16;
inline constexpr int kCaLiftClear = 8;

struct CaPlanBox {
    RoomBox box;
    std::uint32_t room = 0;
};

bool ca_atom_solid(const MacroGrid& g, int u, int v, int h) {
    const int n = kMacroDim * kSubDim;
    int a[3];
    a[kCaFrame.tanA] = wrapi(u, n);
    a[kCaFrame.tanB] = wrapi(v, n);
    a[kCaFrame.axis] = wrapi(h, n);
    const SubMask& m = g.mask(a[0] / kSubDim, a[1] / kSubDim, a[2] / kSubDim);
    const int bit = sub_bit(a[0] % kSubDim, a[1] % kSubDim, a[2] % kSubDim);
    return (m.words[bit / 64] >> (bit % 64)) & 1u;
}

bool ca_foot(const World& world, int u, int v, int h) {
    const MacroGrid& g = world.grid();
    const int below = h - kCaFrame.upSign;
    if (ca_atom_solid(g, u, v, h) || !ca_atom_solid(g, u, v, below)) return false;
    const int n = kMacroDim * kSubDim;
    int a[3];
    a[kCaFrame.tanA] = wrapi(u, n);
    a[kCaFrame.tanB] = wrapi(v, n);
    a[kCaFrame.axis] = wrapi(h, n);
    if (sub_material_at(world, a[0] / kSubDim, a[1] / kSubDim, a[2] / kSubDim,
                        a[0] % kSubDim, a[1] % kSubDim, a[2] % kSubDim) != kCellAir)
        return false;
    int solid = 0;
    for (int dv = -2; dv < 2; ++dv)
        for (int du = -2; du < 2; ++du)
            if (ca_atom_solid(g, u + du, v + dv, below)) ++solid;
    return solid >= 12;
}

int ca_free_height(const MacroGrid& g, int u, int v, int h, int w, int cap) {
    const int lo = -(w / 2);
    for (int k = 0; k < cap; ++k)
        for (int dv = lo; dv < lo + w; ++dv)
            for (int du = lo; du < lo + w; ++du)
                if (ca_atom_solid(g, u + du, v + dv, h + k * kCaFrame.upSign))
                    return k;
    return cap;
}

std::uint16_t ca_mob_fit(const MacroGrid& g, int u, int v, int h) {
    int bestW = 0, bestH = 0, bestScore = 0;
    for (int w = kCaMobMaxW; w >= kCaMobMinW; --w) {
        const int hh = ca_free_height(g, u, v, h, w, kCaMobMaxH);
        const int score = std::min(2 * w, hh);
        if (hh >= kCaMobMinH && score > bestScore) {
            bestW = w;
            bestH = hh;
            bestScore = score;
        }
    }
    return bestW == 0 ? 0u : spawn_fit(bestW, bestH);
}

bool ca_in_box(const RoomBox& b, const int c[3]) {
    const int lo[3] = {b.x, b.y, b.z};
    const int sz[3] = {b.sx, b.sy, b.sz};
    for (int i = 0; i < 3; ++i)
        if (wrapi(c[i] - lo[i], kMacroDim) >= sz[i]) return false;
    return true;
}

bool ca_in_rooms(const std::vector<CaPlanBox>& plan, const int c[3],
                 std::uint32_t before) {
    for (const CaPlanBox& pb : plan)
        if (pb.room < before && ca_in_box(pb.box, c)) return true;
    return false;
}

int ca_lift_gap(int a, int b) {
    int best = kMacroDim;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0u, hb = 0u;
        fast_hub_cell(hub, ha, hb);
        const int da = std::abs(wrap_delta(static_cast<int>(ha), a, kMacroDim));
        const int db = std::abs(wrap_delta(static_cast<int>(hb), b, kMacroDim));
        best = std::min(best, std::max(da, db));
    }
    return best;
}

Place ca_place(int u, int v, int h) {
    int a[3];
    a[kCaFrame.tanA] = u;
    a[kCaFrame.tanB] = v;
    a[kCaFrame.axis] = h;
    return place_of_atoms(a[0], a[1], a[2]);
}

int ca_cell_of(int h) { return wrapi(h, kMacroDim * kSubDim) / kSubDim; }

}

std::uint32_t cantina_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t n = 0u;
    std::uint32_t idx = 0u;
    ca_room_plan(number, seed,
                 [&](const RoomBox* boxes, int count, std::uint16_t tags,
                     const std::int16_t* v) {
                     const std::uint16_t owner =
                         floor_room_owner(seed, number, idx++, tags);
                     if (room_declare(out, boxes, count, tags, owner, v) != kNoRoom)
                         ++n;
                 });
    return n;
}

std::uint32_t cantina_points(const World& world, int number, std::uint32_t seed,
                             SpawnPoints& out) {
    const MacroGrid& g = world.grid();
    std::vector<CaPlanBox> plan;
    std::uint32_t rooms = 0u;
    ca_room_plan(number, seed,
                 [&](const RoomBox* boxes, int count, std::uint16_t,
                     const std::int16_t*) {
                     for (int b = 0; b < count; ++b) plan.push_back(CaPlanBox{boxes[b], rooms});
                     ++rooms;
                 });
    const std::uint32_t salt =
        hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^ 0x50544E53u);
    const int ta = kCaFrame.tanA, tb = kCaFrame.tanB, ax = kCaFrame.axis;
    std::uint32_t placed = 0u;

    std::vector<Place> spots;
    for (std::uint32_t r = 0; r < rooms; ++r) {
        spots.clear();
        for (const CaPlanBox& pb : plan) {
            if (pb.room != r) continue;
            const int lo[3] = {pb.box.x, pb.box.y, pb.box.z};
            const int sz[3] = {pb.box.sx, pb.box.sy, pb.box.sz};
            for (int j = 0; j < sz[tb]; ++j)
                for (int i = 0; i < sz[ta]; ++i) {
                    int c[3];
                    c[ta] = wrap_macro(lo[ta] + i);
                    c[tb] = wrap_macro(lo[tb] + j);
                    if (fast_hub_near(c[ta], c[tb]) >= 0) continue;
                    const int u = c[ta] * kSubDim + kSubDim / 2;
                    const int v = c[tb] * kSubDim + kSubDim / 2;
                    const int span = sz[ax] * kSubDim;
                    const int h0 = kCaFrame.upSign > 0 ? lo[ax] * kSubDim
                                                       : (lo[ax] + sz[ax]) * kSubDim - 1;
                    for (int k = 0; k < span; ++k) {
                        const int h = h0 + k * kCaFrame.upSign;
                        if (!ca_foot(world, u, v, h)) continue;
                        if (ca_free_height(g, u, v, h, kCaBodyW, kCaBodyH) < kCaBodyH) continue;
                        c[ax] = ca_cell_of(h);
                        if (ca_in_rooms(plan, c, r)) continue;
                        spots.push_back(ca_place(u, v, h));
                        break;
                    }
                }
        }
        const std::size_t valid = spots.size();
        if (valid == 0) continue;
        const std::size_t quota = (valid + kCaResidentStride - 1) / kCaResidentStride;
        for (std::size_t q = 0; q < quota; ++q) {
            const std::size_t a = q * valid / quota;
            const std::size_t b = (q + 1) * valid / quota;
            const std::uint32_t h =
                hash_u32(salt ^ (r * 0x85EBCA6Bu) ^ (static_cast<std::uint32_t>(q) * 0x27220A95u));
            if (spawn_point(out, spots[a + h % (b - a)], SpawnWho::Resident)) ++placed;
        }
    }

    bool walk[kMacroDim] = {};
    for (const CaPlanBox& pb : plan) {
        const int lo[3] = {pb.box.x, pb.box.y, pb.box.z};
        const int sz[3] = {pb.box.sx, pb.box.sy, pb.box.sz};
        for (int k = 0; k < sz[ax]; ++k) walk[wrap_macro(lo[ax] + k)] = true;
    }
    const int bins = kMacroDim / kCaMobBin;
    const int binCells = kCaMobBin * kCaMobBin;
    for (int c0 = 0; c0 < kMacroDim; ++c0) {
        if (!walk[c0] || (c0 > 0 && walk[c0 - 1])) continue;
        int c1 = c0;
        while (c1 + 1 < kMacroDim && walk[c1 + 1]) ++c1;
        const int span = (c1 - c0 + 1) * kSubDim;
        const int h0 = kCaFrame.upSign > 0 ? c0 * kSubDim : (c1 + 1) * kSubDim - 1;
        for (int bv = 0; bv < bins; ++bv)
            for (int bu = 0; bu < bins; ++bu) {
                const std::uint32_t bh = hash_u32(
                    salt ^ (static_cast<std::uint32_t>(c0) * 0x9E3779B9u) ^
                    (static_cast<std::uint32_t>(bv * bins + bu) * 0x85EBCA6Bu));
                bool done = false;
                for (int t = 0; t < binCells && !done; ++t) {
                    const int cell = static_cast<int>((bh + static_cast<std::uint32_t>(t) * 97u) %
                                                      static_cast<std::uint32_t>(binCells));
                    int c[3];
                    c[ta] = bu * kCaMobBin + cell % kCaMobBin;
                    c[tb] = bv * kCaMobBin + cell / kCaMobBin;
                    if (ca_lift_gap(c[ta], c[tb]) < kCaLiftClear) continue;
                    const int u = c[ta] * kSubDim + kSubDim / 2;
                    const int v = c[tb] * kSubDim + kSubDim / 2;
                    for (int k = 0; k < span && !done; ++k) {
                        const int h = h0 + k * kCaFrame.upSign;
                        if (!ca_foot(world, u, v, h)) continue;
                        c[ax] = ca_cell_of(h);
                        if (ca_in_rooms(plan, c, rooms)) continue;
                        const std::uint16_t fit = ca_mob_fit(g, u, v, h);
                        if (fit == 0u) continue;
                        if (spawn_point(out, ca_place(u, v, h), SpawnWho::Mob, fit)) ++placed;
                        done = true;
                    }
                }
            }
    }
    return placed;
}

}
