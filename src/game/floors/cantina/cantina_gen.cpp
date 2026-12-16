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

#include <cstddef>
#include <cstdint>
#include <vector>

namespace giga::game {

namespace {

struct CantinaMats {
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
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
    CellType white_ceramic_tile;
};

const CantinaMats& mats() {
    static const CantinaMats m{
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
inline constexpr std::uint64_t kGrateBars = 0x5555555555555555ull;
inline constexpr std::uint64_t kWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kVatRing = 0xFF818181818181FFull;

inline constexpr int kWingHeap[4][2] = {{48, 16}, {16, 48}, {48, 80}, {80, 48}};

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

void ca_stamp_hall_walls(MacroGrid& g, SubField<CellType>& sm) {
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
            put_cell(g, sm, x, y0, z, mats().brick);
            put_cell(g, sm, x, y1, z, mats().brick);
        }
    }
    for (int y = y0; y <= y1; ++y) {
        for (int z = 3; z <= 12; ++z) {
            if (y == kMainHallY && z <= 4) continue;
            put_cell(g, sm, x0, y, z, mats().brick);
            put_cell(g, sm, x1, y, z, mats().brick);
        }
    }
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) put_cell(g, sm, x, y, 13, mats().concrete);
}

void ca_stamp_kitchen_block(MacroGrid& g, SubField<CellType>& sm) {
    const int x0 = kKitchenX - kKitchenHalf;
    const int x1 = kKitchenX + kKitchenHalf;
    const int y0 = kKitchenY - kKitchenHalf;
    const int y1 = kKitchenY + kKitchenHalf;
    for (int x = x0; x <= x1; ++x) {
        for (int z = 3; z <= 7; ++z) {
            put_cell(g, sm, x, y0, z, mats().white_ceramic_tile);
            const bool northDoor =
                (x >= kKitchenX - 2 && x <= kKitchenX + 2 && z <= 5);
            if (!northDoor) put_cell(g, sm, x, y1, z, mats().white_ceramic_tile);
        }
    }
    for (int y = y0; y <= y1; ++y) {
        for (int z = 3; z <= 7; ++z) {
            put_cell(g, sm, x1, y, z, mats().white_ceramic_tile);
            const bool westDoor =
                (y >= kKitchenY - 2 && y <= kKitchenY + 2 && z <= 5);
            const bool passOpen = (y >= 34 && y <= 42 && z <= 4);
            const bool passGlass = (y >= 34 && y <= 42 && z == 5);
            if (westDoor || passOpen) continue;
            if (passGlass) {
                stamp_thin_wall(g, sm, x0, y, 5, 0, mats().glass);
                continue;
            }
            put_cell(g, sm, x0, y, z, mats().white_ceramic_tile);
        }
    }
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) put_cell(g, sm, x, y, 8, mats().concrete);
}

void ca_stamp_cold_store(MacroGrid& g, SubField<CellType>& sm, int x0, int y0,
                         int half) {
    const int x1 = x0 + 2 * half;
    const int y1 = y0 + 2 * half;
    for (int x = x0; x <= x1; ++x) {
        for (int z = 3; z <= 6; ++z) {
            put_cell(g, sm, x, y0, z, mats().white_ceramic_tile);
            put_cell(g, sm, x, y1, z, mats().white_ceramic_tile);
        }
    }
    for (int y = y0; y <= y1; ++y) {
        for (int z = 3; z <= 6; ++z) {
            if (!(y == y0 + half && z <= 5))
                put_cell(g, sm, x0, y, z, mats().white_ceramic_tile);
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
    static constexpr int kS1Cand[3][2] = {{64, 4}, {4, 100}, {108, 108}};
    const int s1x0 = kS1Cand[lay.s1Idx][0];
    const int s1y0 = kS1Cand[lay.s1Idx][1];
    for (int y = s1y0; y <= s1y0 + 6; ++y) {
        for (int x = s1x0; x <= s1x0 + 6; ++x) {
            const bool outer =
                (x == s1x0 || x == s1x0 + 6 || y == s1y0 || y == s1y0 + 6);
            put_cell(g, sm, x, y, 6, mats().dirty_concrete);
            if (!outer) {
                put_bits(g, sm, x, y, 2, 7, kAllBits, mats().lino);
                continue;
            }
            const bool front = (y == s1y0 && x > s1x0 && x < s1x0 + 6);
            for (int z = 3; z <= 5; ++z) {
                if (front) {
                    stamp_thin_wall(g, sm, x, y, z, 1, mats().plaster);
                } else {
                    put_cell(g, sm, x, y, z,
                             z == 3 ? mats().brick : mats().painted_concrete);
                }
            }
        }
    }

    static constexpr int kS2Cand[3][2] = {{34, 82}, {44, 94}, {30, 96}};
    const int s2x = kS2Cand[lay.s2Idx][0];
    const int s2y = kS2Cand[lay.s2Idx][1];
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            for (int wz = 0; wz <= 2; ++wz)
                put_bits(g, sm, s2x + dx, s2y + dy, 1, wz, kAllBits, mats().rust);
        }
    }
    put_bits(g, sm, s2x, s2y, 1, 3, kGrateBars, mats().rust);

    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int h = (dx == 0 && dy == 0) ? 3 : 1;
            for (int wz = 0; wz < h; ++wz)
                put_bits(g, sm, s2x + dx + 4, s2y + dy, 1, wz, kGrateBars,
                         mats().rubble);
        }
    }
}

}

void cantina_declare_rules(World& world, int, const FloorSpec&, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kCantinaGravity;
}

void cantina_apply_rules(World& world, int, const FloorSpec&, std::uint32_t) {
    const MacroGrid& g = world.grid();
    const CellType waterMat = mats().water;
    const CellType fuelMat = mats().fuel;

    for (int y = kKitchenY - 10; y <= kKitchenY + 8; y += 18) {
        for (int x = kKitchenX - 12; x <= kKitchenX + 12; x += 6) {
            const CellType liquid = ((x + y) & 7) != 0 ? waterMat : fuelMat;
            for (int sz = 2; sz <= 4; ++sz)
                for (int sy = 1; sy <= 6; ++sy)
                    for (int sx = 1; sx <= 6; ++sx)
                        put_atom(world, x, y, 3, sx, sy, sz, liquid);
        }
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

void generate_cantina_floor(World& world, int number, const FloorSpec&,
                            std::uint32_t seed) {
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
            for (int x = 0; x < kDim; ++x) g.clear_cell(x, y, z);
    ca_stamp_base_and_cellar(g, sm);
    ca_stamp_hall_walls(g, sm);
    ca_stamp_kitchen_block(g, sm);
    ca_stamp_cold_store(g, sm, kColdX - 6, kColdY - 6, 6);
    ca_stamp_cold_store(g, sm, 94, 6, 5);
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
    return static_cast<std::uint32_t>(out.size());
}

std::uint32_t cantina_rooms(int number, std::uint32_t seed, FloorRooms& out,
                            const FloorSpec* spec) {
    std::uint32_t n = 0u;
    std::uint32_t idx = 0u;
    auto decl = [&](int x, int y, int z, int sx, int sy, int sz,
                    std::uint16_t tags, const std::int16_t* v) {
        const RoomBox box{w8(x), w8(y), static_cast<std::uint8_t>(z),
                          static_cast<std::uint8_t>(sx),
                          static_cast<std::uint8_t>(sy),
                          static_cast<std::uint8_t>(sz)};
        const std::uint16_t owner =
            floor_room_owner(spec, seed, number, idx++, tags);
        if (room_declare(out, &box, 1, tags, owner, v) != kNoRoom) ++n;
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
    vPantry[kVerbStore] = 20;
    decl(kColdX - 6, 60, 3, 11, 11, 3, 0u, vPantry);

    std::int16_t vOffice[kVerbCount] = {};
    vOffice[kVerbStore] = 12;
    vOffice[kVerbSocial] = 8;
    decl(64, 100, 3, 11, 11, 3, 0u, vOffice);

    std::int16_t vSan[kVerbCount] = {};
    vSan[kVerbToilet] = 18;
    vSan[kVerbDrink] = 8;
    decl(0, 56, 3, 9, 9, 3, 0u, vSan);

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

    return n;
}

}
