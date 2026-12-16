#include "game/floors/cryo_vault/cryo_vault.h"

#include <array>
#include <cstdint>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/stain.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr int kSubDimG = kMacroDim;

inline constexpr std::uint64_t kCryoAllBits = ~std::uint64_t{0};

inline constexpr std::uint64_t cryo_rect_mask(int x0, int x1, int y0, int y1) {
    std::uint64_t m = 0ull;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            m |= std::uint64_t{1} << (y * kSubDim + x);
    return m;
}

inline constexpr std::uint64_t kCryoLeafA = cryo_rect_mask(0, 7, 0, 0);
inline constexpr std::uint64_t kCryoLeafB = cryo_rect_mask(0, 0, 0, 7);
inline constexpr std::uint64_t kCryoRailX = cryo_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kCryoRailY = cryo_rect_mask(3, 4, 0, 7);

struct CryoMats {
    CellType concrete;
    CellType dirty_concrete;
    CellType painted_concrete;
    CellType slab_tan;
    CellType plaster;
    CellType glass;
    CellType rust;
    CellType tin;
    CellType water;
    CellType acid;
    CellType toxic_gas;
    CellType tread;
    CellType pipe_metal;
    CellType white_tile;
    CellType rubber_floor;
};

const CryoMats& cryo_mats() {
    static const CryoMats m{
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("painted_concrete"),
        material_row("slab_tan"),
        material_row("plaster"),
        material_row("glass"),
        material_row("rust"),
        material_row("tin"),
        material_row("water"),
        material_row("acid"),
        material_row("toxic_gas"),
        material_row("tread"),
        material_row("pipe_metal"),
        material_row("white_ceramic_tile"),
        material_row("rubber_floor"),
    };
    return m;
}

inline bool cryo_in_rect(int x, int y, const CryoHall& r) {
    return (x >= r.x0) && (x <= r.x1) && (y >= r.y0) && (y <= r.y1);
}

inline bool cryo_in_hall(int x, int y) {
    for (const CryoHall& h : kCryoHalls)
        if (cryo_in_rect(x, y, h)) return true;
    return false;
}

inline bool cryo_in_hall_shell(int x, int y) {
    for (const CryoHall& h : kCryoHalls)
        if (cryo_in_rect(x, y, {h.x0 - 1, h.y0 - 1, h.x1 + 1, h.y1 + 1}))
            return true;
    return false;
}

inline bool cryo_in_control(int x, int y) {
    return (x >= kCryoHallCx0) && (x <= kCryoHallCx1) &&
           (y >= kCryoHallCy0) && (y <= kCryoHallCy1);
}

inline bool cryo_in_channel(int x, int y) {
    const int dx = wrap_delta(63, x, kMacroDim);
    const int dy = wrap_delta(63, y, kMacroDim);
    return (dx == 0 || dx == 1 || dy == 0 || dy == 1);
}

inline bool cryo_in_hatch(int x, int y) {
    return ((x >= 30) && (x <= 31) && (y == 63)) ||
           ((x >= 96) && (x <= 97) && (y == 63)) ||
           ((x == 63) && (y >= 30) && (y <= 31)) ||
           ((x == 63) && (y >= 96) && (y <= 97));
}

inline bool cryo_in_well(int x, int y) {
    return cryo_in_rect(x, y, {44, 62, 51, 63}) ||
           cryo_in_rect(x, y, {76, 62, 83, 63}) ||
           cryo_in_rect(x, y, {62, 44, 63, 51}) ||
           cryo_in_rect(x, y, {62, 76, 63, 83});
}

inline bool cryo_in_lift_shaft(int x, int y) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int dx = wrap_delta(static_cast<int>(hx8), x, kMacroDim);
        const int dy = wrap_delta(static_cast<int>(hy8), y, kMacroDim);
        if ((dx >= -kFastShaftR) && (dx <= kFastShaftR) && (dy >= -kFastShaftR) &&
            (dy <= kFastShaftR))
            return true;
    }
    return false;
}

inline bool cryo_in_s1(int x, int y) {
    return cryo_in_rect(x, y, kCryoS1Stash);
}

inline bool cryo_in_s2(int x, int y) {
    return cryo_in_rect(x, y, kCryoS2Cell);
}

inline bool cryo_in_wing_room(int x, int y) {
    return cryo_in_rect(x, y, {82, 58, 92, 68}) ||
           cryo_in_rect(x, y, {82, 78, 94, 88}) ||
           cryo_in_rect(x, y, {56, 82, 66, 92}) ||
           cryo_in_rect(x, y, {56, 34, 64, 42});
}

inline bool cryo_in_wing_shell(int x, int y) {
    return cryo_in_rect(x, y, {81, 57, 93, 69}) ||
           cryo_in_rect(x, y, {81, 77, 95, 89}) ||
           cryo_in_rect(x, y, {55, 81, 67, 93}) ||
           cryo_in_rect(x, y, {55, 33, 65, 43});
}

inline bool cryo_wing_door(int x, int y) {
    return ((x == 81) && (y == 63)) || ((x == 81) && (y == 83)) ||
           ((x == 61) && (y == 81)) || ((x == 60) && (y == 43));
}

inline bool cryo_control_door(int x, int y) {
    const int mx0 = 63, mx1 = 64;
    return ((y == kCryoHallCy0 - 1) && (x >= mx0) && (x <= mx1)) ||
           ((y == kCryoHallCy1 + 1) && (x >= mx0) && (x <= mx1)) ||
           ((x == kCryoHallCx0 - 1) && (y >= mx0 - 1) && (y <= mx1 - 1)) ||
           ((x == kCryoHallCx1 + 1) && (y >= mx0 - 1) && (y <= mx1 - 1));
}

inline bool cryo_hall_door(int hall, int x, int y) {
    const CryoHall& h = kCryoHalls[hall];
    const int mid = (h.x0 + h.x1) / 2;
    return (y == h.y1 + 1) && (x >= mid) && (x <= mid + 1);
}

inline constexpr CryoHall kCryoS3Boxes[3] = {
    {30, 20, 33, 23},
    {117, 20, 120, 23},
    {30, 117, 33, 120},
};

inline constexpr int kCryoS2DoorY0 = 112;
inline constexpr int kCryoS2DoorY1 = 113;

}  // namespace

int cryo_vault_blocked_hall(int number, std::uint32_t seed) {
    return static_cast<int>(
        hash3(static_cast<std::uint32_t>(number), seed, 0xC9u) % 3u);
}

CryoHall cryo_vault_s3_box(int number, std::uint32_t seed, int index) {
    (void)number;
    (void)seed;
    return kCryoS3Boxes[index];
}

namespace {

void cryo_stamp_hall_shell(MacroGrid& g, SubField<CellType>& sm,
                           const CryoMats& m, int hall, int blocked) {
    const CryoHall& h = kCryoHalls[hall];
    const CryoHall shell{h.x0 - 1, h.y0 - 1, h.x1 + 1, h.y1 + 1};
    for (int y = shell.y0; y <= shell.y1; ++y) {
        for (int x = shell.x0; x <= shell.x1; ++x) {
            if (cryo_in_rect(x, y, h)) continue;
            if (cryo_in_lift_shaft(x, y)) continue;
            const bool door = cryo_hall_door(hall, x, y);
            const bool plug = (hall == blocked) && door;
            for (int z = 3; z <= 7; ++z) {
                if (door && (z == 3 || z == 4)) continue;
                put_cell(g, sm, x, y, z, m.slab_tan);
            }
            if (plug) {
                for (int z = 3; z <= 4; ++z) put_cell(g, sm, x, y, z, m.plaster);
            }
        }
    }
}

void cryo_stamp_base(MacroGrid& g, SubField<CellType>& sm, int number,
                     std::uint32_t seed) {
    const CryoMats& m = cryo_mats();
    const int blocked = cryo_vault_blocked_hall(number, seed);

    for (const CryoHall& h : kCryoHalls) {
        const CryoHall shell{h.x0 - 1, h.y0 - 1, h.x1 + 1, h.y1 + 1};
        for (int y = shell.y0; y <= shell.y1; ++y)
            for (int x = shell.x0; x <= shell.x1; ++x)
                put_cell(g, sm, x, y, 8, m.slab_tan);
    }

    for (int y = 0; y < kSubDimG; ++y) {
        for (int x = 0; x < kSubDimG; ++x) {
            put_cell(g, sm, x, y, 0, m.concrete);

            if (cryo_in_channel(x, y) && !cryo_in_hatch(x, y)) continue;
            put_cell(g, sm, x, y, 1, m.dirty_concrete);

            if (cryo_in_hatch(x, y)) continue;

            CellType floor0 = m.dirty_concrete;
            if (cryo_in_control(x, y)) floor0 = m.rubber_floor;
            if (cryo_in_hall(x, y)) floor0 = m.white_tile;
            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kCryoAllBits, m.concrete);
            put_bits(g, sm, x, y, 2, 7, kCryoAllBits, floor0);
        }
    }

    for (int hall = 0; hall < 3; ++hall)
        cryo_stamp_hall_shell(g, sm, m, hall, blocked);

    for (int y = kCryoHallCy0 - 1; y <= kCryoHallCy1 + 1; ++y) {
        for (int x = kCryoHallCx0 - 1; x <= kCryoHallCx1 + 1; ++x) {
            const bool border = (x == kCryoHallCx0 - 1) ||
                                (x == kCryoHallCx1 + 1) ||
                                (y == kCryoHallCy0 - 1) ||
                                (y == kCryoHallCy1 + 1);
            if (!border || cryo_in_lift_shaft(x, y)) continue;
            const bool door = cryo_control_door(x, y);
            for (int z = 3; z <= 7; ++z) {
                if (door && (z == 3 || z == 4)) continue;
                put_cell(g, sm, x, y, z, m.painted_concrete);
            }
        }
    }

    for (int y = 0; y < kSubDimG; ++y) {
        for (int x = 0; x < kSubDimG; ++x) {
            if (cryo_in_lift_shaft(x, y)) continue;
            if (cryo_in_well(x, y)) continue;
            if (cryo_in_wing_shell(x, y) && !cryo_in_wing_room(x, y) &&
                !cryo_wing_door(x, y)) {
                for (int z = 3; z <= 7; ++z)
                    put_cell(g, sm, x, y, z, m.painted_concrete);
                put_cell(g, sm, x, y, 8, m.painted_concrete);
                put_bits(g, sm, x, y, 8, 7, kCryoAllBits, m.tread);
                continue;
            }
            if (cryo_in_hall_shell(x, y) || cryo_in_s2(x, y)) continue;
            put_cell(g, sm, x, y, 8, m.painted_concrete);
            put_bits(g, sm, x, y, 8, 7, kCryoAllBits, m.tread);
        }
    }

    for (const CryoHall& w : kCryoS3Boxes) {
        for (int y = w.y0; y <= w.y1; ++y) {
            for (int x = w.x0; x <= w.x1; ++x) {
                const bool border = (x == w.x0) || (x == w.x1) ||
                                    (y == w.y0) || (y == w.y1);
                if (!border) continue;
                for (int z = 3; z <= 5; ++z)
                    put_cell(g, sm, x, y, z, m.tin);
            }
        }
    }
}

void cryo_stamp_structure(MacroGrid& g, SubField<CellType>& sm) {
    const CryoMats& m = cryo_mats();

    for (int y = 0; y < kSubDimG; ++y) {
        for (int x = 0; x < kSubDimG; ++x) {
            if (cryo_in_lift_shaft(x, y) || cryo_in_well(x, y)) continue;

            if (!cryo_in_s1(x, y) &&
                (cryo_in_s1(x, y - 1) || cryo_in_s1(x, y + 1) ||
                 cryo_in_s1(x - 1, y) || cryo_in_s1(x + 1, y))) {
                const bool door = (x >= 63) && (x <= 64) &&
                                  (y == kCryoS1Stash.y1 + 1);
                for (int z = kCryoVaultWalkZ; z <= kCryoVaultWalkTopZ; ++z) {
                    if (door) continue;
                    put_cell(g, sm, x, y, z, m.plaster);
                }
            }

            for (int z = kCryoVaultWalkTopZ + 1; z <= kCryoVaultCapZ; ++z)
                put_cell(g, sm, x, y, z, m.concrete);
        }
    }

    for (int i = 0; i < 4; ++i) {
        const int tx = (i & 1) ? 71 : 53;
        const int ty = (i < 2) ? 53 : 71;
        for (int y = ty; y <= ty + 3; ++y) {
            for (int x = tx; x <= tx + 3; ++x) {
                const bool border = (x == tx) || (x == tx + 3) ||
                                    (y == ty) || (y == ty + 3);
                if (!border) continue;
                for (int z = 3; z <= 6; ++z) put_cell(g, sm, x, y, z, m.glass);
            }
        }
    }
}

void cryo_stamp_s2(MacroGrid& g, SubField<CellType>& sm) {
    const CryoMats& m = cryo_mats();
    const CryoHall& s2 = kCryoS2Cell;
    const CryoHall shell{s2.x0 - 1, s2.y0 - 1, s2.x1 + 1, s2.y1 + 1};
    for (int y = shell.y0; y <= shell.y1; ++y) {
        for (int x = shell.x0; x <= shell.x1; ++x) {
            if (cryo_in_s2(x, y)) continue;
            const bool acidDoor =
                (x == s2.x0 - 1) && (y >= kCryoS2DoorY0) && (y <= kCryoS2DoorY1);
            for (int z = 3; z <= 7; ++z) {
                if (acidDoor && (z == 3 || z == 4)) continue;
                put_cell(g, sm, x, y, z, (z == 7) ? m.tin : m.rust);
            }
        }
    }
    for (int y = shell.y0; y <= shell.y1; ++y)
        for (int x = shell.x0; x <= shell.x1; ++x)
            put_cell(g, sm, x, y, 8, m.rust);
}

void cryo_stamp_rails(MacroGrid& g, SubField<CellType>& sm) {
    const CryoMats& m = cryo_mats();
    for (int y = 0; y < kSubDimG; ++y) {
        for (int x = 0; x < kSubDimG; ++x) {
            if (cryo_in_lift_shaft(x, y) || cryo_in_well(x, y)) continue;
            if (cryo_in_s1(x, y)) continue;
            if (cryo_in_well(x, y - 1))
                put_bits(g, sm, x, y, kCryoVaultWalkZ, 4, kCryoRailX,
                         m.pipe_metal);
            if (cryo_in_well(x, y + 1))
                put_bits(g, sm, x, y, kCryoVaultWalkZ, 4, kCryoRailX,
                         m.pipe_metal);
            if (cryo_in_well(x - 1, y))
                put_bits(g, sm, x, y, kCryoVaultWalkZ, 4, kCryoRailY,
                         m.pipe_metal);
            if (cryo_in_well(x + 1, y))
                put_bits(g, sm, x, y, kCryoVaultWalkZ, 4, kCryoRailY,
                         m.pipe_metal);
        }
    }
}

void cryo_stamp_ramp(MacroGrid& g, SubField<CellType>& sm, const CryoMats& m,
                     int x0, int y0, int dx, int dy, int len) {
    const int groundTop = kCryo_vaultGroundCoord * kSubDim - 1;
    const int walkTop = (kCryoVaultWalkZ - 1) * kSubDim + 7;
    const int total = len * kSubDim;
    for (int i = 0; i < len; ++i) {
        for (int lane = 0; lane < 2; ++lane) {
            const int x = x0 + dx * i + ((dy != 0) ? lane : 0);
            const int y = y0 + dy * i + ((dx != 0) ? lane : 0);
            if (cryo_in_lift_shaft(x, y)) continue;
            for (int sx = 0; sx < kSubDim; ++sx) {
                const int s = i * kSubDim + sx;
                const int h =
                    groundTop + ((s + 1) * (walkTop - groundTop)) / total;
                const int z = h >> 3;
                const int wz = h & 7;
                for (int zz = (groundTop >> 3) + 1; zz < z; ++zz)
                    put_cell(g, sm, x, y, zz, m.concrete);
                for (int w2 = 0; w2 < wz; ++w2)
                    put_bits(g, sm, x, y, z, w2, kCryoAllBits, m.concrete);
                put_bits(g, sm, x, y, z, wz, cryo_rect_mask(sx, sx, 0, 7),
                         m.tread);
            }
        }
    }
}

void cryo_stamp_ramps(MacroGrid& g, SubField<CellType>& sm) {
    const CryoMats& m = cryo_mats();
    cryo_stamp_ramp(g, sm, m, 44, 62, 1, 0, 8);
    cryo_stamp_ramp(g, sm, m, 83, 62, -1, 0, 8);
    cryo_stamp_ramp(g, sm, m, 62, 44, 0, 1, 8);
    cryo_stamp_ramp(g, sm, m, 62, 83, 0, -1, 8);
}

void cryo_stamp_hatch_steps(MacroGrid& g, SubField<CellType>& sm) {
    const CryoMats& m = cryo_mats();
    for (int y = 0; y < kSubDimG; ++y) {
        for (int x = 0; x < kSubDimG; ++x) {
            if (!cryo_in_hatch(x, y)) continue;
            for (int wz = 0; wz <= 3; ++wz)
                put_bits(g, sm, x, y, 1, wz, kCryoAllBits, m.tread);
        }
    }
}

}  // namespace

void cryo_vault_declare_rules(World& world, int, const FloorSpec&,
                              std::uint32_t) {
    world.gravity().regime = kCryo_vaultGravity;
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
}

void cryo_vault_apply_rules(World& world, int number, const FloorSpec&,
                            std::uint32_t seed) {
    const CryoMats& m = cryo_mats();
    (void)number;
    (void)seed;

    for (int y = 0; y < kSubDimG; ++y) {
        for (int x = 0; x < kSubDimG; ++x) {
            if (!cryo_in_channel(x, y) || cryo_in_hatch(x, y)) continue;
            const CellType fill =
                (((x * 7 + y * 13) % 11) == 0) ? m.acid : m.water;
            for (int sx = 0; sx < kSubDim; ++sx)
                for (int sy = 0; sy < kSubDim; ++sy)
                    for (int sz = 0; sz < 4; ++sz)
                        put_atom(world, x, y, 1, sx, sy, sz, fill);
        }
    }

    for (int i = 0; i < 4; ++i) {
        const int tx = (i & 1) ? 71 : 53;
        const int ty = (i < 2) ? 53 : 71;
        const CellType fill = (i < 2) ? m.toxic_gas : m.acid;
        for (int y = ty + 1; y <= ty + 2; ++y)
            for (int x = tx + 1; x <= tx + 2; ++x)
                for (int z = 4; z <= 6; ++z)
                    for (int sx = 0; sx < kSubDim; ++sx)
                        for (int sy = 0; sy < kSubDim; ++sy)
                            for (int sz = 0; sz < kSubDim; ++sz)
                                put_atom(world, x, y, z, sx, sy, sz, fill);
    }

    for (const CryoHall& w : kCryoS3Boxes) {
        for (int y = w.y0 + 1; y <= w.y1 - 1; ++y)
            for (int x = w.x0 + 1; x <= w.x1 - 1; ++x)
                for (int z = 4; z <= 5; ++z)
                    for (int sx = 2; sx < 6; ++sx)
                        for (int sy = 2; sy < 6; ++sy)
                            for (int sz = 0; sz < kSubDim; ++sz)
                                put_atom(world, x, y, z, sx, sy, sz,
                                         m.toxic_gas);
    }

    for (int x = kCryoS2Cell.x0 - 7; x < kCryoS2Cell.x0 - 1; ++x) {
        for (int y = kCryoS2DoorY0; y <= kCryoS2DoorY1; ++y) {
            for (int sy = 2; sy < 6; ++sy)
                put_atom(world, x, y, 3, 3, sy, 0, m.acid);
        }
    }
}

void generate_cryo_vault_floor(World& world, int number, const FloorSpec&,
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

    sm.reserve_pages(180000);
    cryo_stamp_base(g, sm, number, seed);
    cryo_stamp_structure(g, sm);
    cryo_stamp_s2(g, sm);
    cryo_stamp_ramps(g, sm);
    cryo_stamp_hatch_steps(g, sm);
    cryo_stamp_rails(g, sm);
}

std::uint32_t cryo_vault_doorways(int number, std::uint32_t seed,
                                  std::vector<Doorway>& out) {
    (void)number;
    (void)seed;
    out.clear();
    auto add = [&](int cx, int cy, std::uint8_t axis) {
        Doorway d;
        d.cx = static_cast<std::uint8_t>(wrap_macro(cx));
        d.cy = static_cast<std::uint8_t>(wrap_macro(cy));
        d.cz = 3u;
        d.h = 2u;
        d.axis = axis;
        SubMask leaf;
        for (int wz = 0; wz < kSubDim; ++wz)
            leaf.words[wz] = (axis == 0u) ? kCryoLeafA : kCryoLeafB;
        d.leaf = leaf;
        out.push_back(d);
    };

    for (int hall = 0; hall < 3; ++hall) {
        const CryoHall& h = kCryoHalls[hall];
        const int mid = (h.x0 + h.x1) / 2;
        add(mid, h.y1 + 1, 1u);
    }
    add(63, kCryoHallCy0 - 1, 1u);
    add(63, kCryoHallCy1 + 1, 1u);
    add(kCryoHallCx0 - 1, 62, 0u);
    add(kCryoHallCx1 + 1, 62, 0u);
    add(81, 63, 0u);
    add(81, 83, 0u);
    add(61, 81, 1u);
    add(60, 43, 1u);
    add(kCryoS2Cell.x0 - 1, 112, 0u);

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        add(static_cast<int>(hx8) - kFastShaftR - 1, static_cast<int>(hy8), 0u);
    }
    return static_cast<std::uint32_t>(out.size());
}

std::uint32_t cryo_vault_rooms(int number, std::uint32_t seed, FloorRooms& out,
                               const FloorSpec* spec) {
    std::uint32_t count = 0u;
    std::uint32_t idx = 0u;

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
        const std::uint16_t owner =
            floor_room_owner(spec, seed, number, idx++, tags);
        if (room_declare(out, &b, 1, tags, owner, v.data()) != kNoRoom) ++count;
    };

    std::array<std::int16_t, kVerbCount> vHall{};
    vHall[kVerbSleep] = 10;
    vHall[kVerbStore] = 12;
    vHall[kVerbShelter] = 8;

    std::array<std::int16_t, kVerbCount> vControl{};
    vControl[kVerbWork] = 30;
    vControl[kVerbStore] = 16;
    vControl[kVerbSocial] = 8;

    std::array<std::int16_t, kVerbCount> vArmory{};
    vArmory[kVerbStore] = 24;
    vArmory[kVerbShelter] = 20;

    std::array<std::int16_t, kVerbCount> vLab{};
    vLab[kVerbStore] = 20;
    vLab[kVerbEat] = 8;
    vLab[kVerbDrink] = 8;

    std::array<std::int16_t, kVerbCount> vSan{};
    vSan[kVerbShelter] = 40;
    vSan[kVerbToilet] = 12;
    vSan[kVerbStore] = 10;

    std::array<std::int16_t, kVerbCount> vLoop{};
    vLoop[kVerbStore] = 20;

    std::array<std::int16_t, kVerbCount> vFoyer{};
    vFoyer[kVerbSocial] = 8;
    vFoyer[kVerbDrink] = 6;
    vFoyer[kVerbStore] = 8;

    std::array<std::int16_t, kVerbCount> vStash{};
    vStash[kVerbStore] = 32;

    std::array<std::int16_t, kVerbCount> vDeck{};
    vDeck[kVerbPatrol] = 10;
    vDeck[kVerbWander] = 8;

    for (const CryoHall& h : kCryoHalls)
        decl(h.x0, h.y0, 3, h.x1 - h.x0 + 1, h.y1 - h.y0 + 1, 5,
             kRoomTagHermetic, vHall);

    decl(kCryoHallCx0, kCryoHallCy0, 3, kCryoHallCx1 - kCryoHallCx0 + 1,
         kCryoHallCy1 - kCryoHallCy0 + 1, 5, 0u, vControl);

    decl(82, 58, 3, 11, 11, 5, 0u, vArmory);
    decl(82, 78, 3, 13, 11, 5, 0u, vLab);
    decl(56, 82, 3, 11, 11, 5, 0u, vLab);
    decl(56, 34, 3, 9, 9, 5, kRoomTagHermetic, vSan);

    decl(40, 63, 1, 48, 2, 1, 0u, vLoop);
    decl(63, 40, 1, 2, 48, 1, 0u, vLoop);

    decl(kCryoS1Stash.x0, kCryoS1Stash.y0, kCryoVaultWalkZ,
         kCryoS1Stash.x1 - kCryoS1Stash.x0 + 1,
         kCryoS1Stash.y1 - kCryoS1Stash.y0 + 1, 2, kRoomTagHermetic, vStash);

    decl(kCryoS2Cell.x0, kCryoS2Cell.y0, 3, kCryoS2Cell.x1 - kCryoS2Cell.x0 + 1,
         kCryoS2Cell.y1 - kCryoS2Cell.y0 + 1, 5, 0u, vStash);

    decl(24, 28, kCryoVaultWalkZ, 6, 72, 2, 0u, vDeck);
    decl(98, 28, kCryoVaultWalkZ, 6, 72, 2, 0u, vDeck);

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        decl(static_cast<int>(hx8) - 3, static_cast<int>(hy8) - 3, 3, 7, 7, 4,
             0u, vFoyer);
    }

    return count;
}

}
