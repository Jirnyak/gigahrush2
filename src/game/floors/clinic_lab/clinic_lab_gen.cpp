#include "game/floors/clinic_lab/clinic_lab.h"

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
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

inline constexpr int kSubDimG = kMacroDim;

inline constexpr std::uint64_t kLabAllBits = ~std::uint64_t{0};

inline constexpr std::uint64_t lab_rect_mask(int x0, int x1, int y0, int y1) {
    std::uint64_t m = 0ull;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            m |= std::uint64_t{1} << (y * kSubDim + x);
    return m;
}

inline constexpr std::uint64_t kLabLeafX = lab_rect_mask(0, 0, 0, 7);
inline constexpr std::uint64_t kLabLeafY = lab_rect_mask(0, 7, 0, 0);
inline constexpr std::uint64_t kLabThinX = lab_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kLabThinY = lab_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kLabBandW = lab_rect_mask(6, 7, 0, 7);
inline constexpr std::uint64_t kLabBandE = lab_rect_mask(0, 1, 0, 7);
inline constexpr std::uint64_t kLabBandS = lab_rect_mask(0, 7, 6, 7);
inline constexpr std::uint64_t kLabBandN = lab_rect_mask(0, 7, 0, 1);
inline constexpr std::uint64_t kLabRailW = lab_rect_mask(0, 0, 0, 7);
inline constexpr std::uint64_t kLabRailE = lab_rect_mask(7, 7, 0, 7);
inline constexpr std::uint64_t kLabRailS = lab_rect_mask(0, 7, 0, 0);
inline constexpr std::uint64_t kLabRailN = lab_rect_mask(0, 7, 7, 7);

struct LabMats {
    CellType concrete;
    CellType dirty_concrete;
    CellType painted_concrete;
    CellType plaster;
    CellType glass;
    CellType rust;
    CellType tin;
    CellType blood;
    CellType acid;
    CellType alcohol;
    CellType tread;
    CellType pipe_metal;
    CellType rubber_floor;
    CellType terrazzo;
    CellType rubble;
    CellType white_tile;
    CellType asphalt;
    CellType rubber;
    CellType rubble_glass;
};

const LabMats& lab_mats() {
    static const LabMats m{
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("painted_concrete"),
        material_row("plaster"),
        material_row("glass"),
        material_row("rust"),
        material_row("tin"),
        material_row("blood"),
        material_row("acid"),
        material_row("alcohol"),
        material_row("tread"),
        material_row("pipe_metal"),
        material_row("rubber_floor"),
        material_row("terrazzo"),
        material_row("rubble"),
        material_row("white_ceramic_tile"),
        material_row("asphalt"),
        material_row("rubber"),
        material_row("rubble_glass"),
    };
    return m;
}

inline bool lab_in_rect(int x, int y, const ClinicRect& r) {
    return (x >= r.x0) && (x <= r.x1) && (y >= r.y0) && (y <= r.y1);
}

inline bool lab_in_hall(int x, int y) {
    return (x >= kClinicHallX0) && (x <= kClinicHallX1) &&
           (y >= kClinicHallY0) && (y <= kClinicHallY1);
}

inline bool lab_in_ring(int x, int y) {
    const bool westEast = ((x >= 24) && (x <= 27)) || ((x >= 100) && (x <= 103));
    const bool northSouth =
        ((y >= 24) && (y <= 27)) || ((y >= 100) && (y <= 103));
    return ((westEast && (y >= 24) && (y <= 103))) ||
           ((northSouth && (x >= 24) && (x <= 103)));
}

inline bool lab_in_collector_zone(int x, int y) {
    return (x >= 24) && (x <= 103) && (y >= 24) && (y <= 103);
}

inline bool lab_is_hatch(int x, int y) {
    return ((x >= 34) && (x <= 35) && (y >= 34) && (y <= 35)) ||
           ((x >= 81) && (x <= 82) && (y >= 92) && (y <= 93));
}

inline bool lab_in_gallery_ramp_well(int x, int y) {
    return lab_in_rect(x, y, {16, 54, 23, 55}) ||
           lab_in_rect(x, y, {104, 44, 111, 45}) ||
           lab_in_rect(x, y, {44, 16, 45, 23}) ||
           lab_in_rect(x, y, {44, 104, 45, 111});
}

inline bool lab_in_s1_interior(int x, int y) {
    return lab_in_rect(x, y, kClinicS1Safe);
}

inline bool lab_in_s1_alcove(int x, int y) {
    return (x == kClinicS1Safe.x0 - 2) &&
           (y >= kClinicS1Safe.y0) && (y <= kClinicS1Safe.y1);
}

inline bool lab_in_s1_front(int x, int y) {
    return (x == kClinicS1Safe.x0 - 1) &&
           (y >= kClinicS1Safe.y0) && (y <= kClinicS1Safe.y1);
}

inline bool lab_in_lift_shaft(int x, int y) {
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

inline bool lab_camera_door_gap(int cam, int x, int y) {
    const ClinicCamera& c = kClinicCameras[cam];
    const int dx = wrap_delta(c.cx, x, kMacroDim);
    const int dy = wrap_delta(c.cy, y, kMacroDim);
    return (dy == kClinicCameraHalf) && (dx == 0);
}

inline bool lab_camera_flank_gap(int cam, int x, int y) {
    const ClinicCamera& c = kClinicCameras[cam];
    const int dx = wrap_delta(c.cx, x, kMacroDim);
    const int dy = wrap_delta(c.cy, y, kMacroDim);
    return (dx == kClinicCameraHalf) && (dy >= -1) && (dy <= 0);
}

inline bool lab_tray_door_gap(const ClinicCamera& c, int x, int y) {
    return (y == c.cy + kClinicCameraHalf) && (x >= c.cx + 4) &&
           (x <= c.cx + 5);
}

inline constexpr ClinicRect kLabS2Cands[3] = {
    {8, 92, 20, 104},
    {108, 8, 120, 20},
    {110, 110, 122, 122},
};

inline constexpr ClinicRect kLabAcidVats[4] = {
    {61, 80, 64, 83},
    {61, 43, 64, 46},
    {43, 61, 46, 64},
    {80, 61, 83, 64},
};

inline bool lab_in_acid_vat_pad(int x, int y) {
    for (const ClinicRect& v : kLabAcidVats) {
        if (x >= v.x0 - 1 && x <= v.x1 + 1 && y >= v.y0 - 1 && y <= v.y1 + 1)
            return true;
    }
    return false;
}

}

ClinicRect clinic_lab_s2(int number, std::uint32_t seed) {
    const std::uint32_t ix =
        hash3(static_cast<std::uint32_t>(number), seed, 0x5B52u) % 3u;
    return kLabS2Cands[ix];
}

int clinic_lab_breach_camera(int number, std::uint32_t seed) {
    return static_cast<int>(
        hash3(static_cast<std::uint32_t>(number), seed, 0xC10Bu) & 3u);
}

namespace {

struct LabWingRoom {
    ClinicRect inner;
    int doorX;
    int doorY;
};

inline constexpr LabWingRoom kLabWingRooms[5] = {
    {{6, 36, 20, 48}, 21, 42},
    {{107, 75, 121, 87}, 106, 81},
    {{55, 8, 72, 20}, 63, 21},
    {{4, 4, 10, 10}, 11, 7},
    {{8, 110, 20, 120}, 14, 109},
};

void lab_stamp_wing_room_shell(MacroGrid& g, SubField<CellType>& sm,
                               const LabMats& m, const LabWingRoom& w) {
    const ClinicRect shell{w.inner.x0 - 1, w.inner.y0 - 1, w.inner.x1 + 1,
                           w.inner.y1 + 1};
    for (int y = shell.y0; y <= shell.y1; ++y) {
        for (int x = shell.x0; x <= shell.x1; ++x) {
            if (lab_in_rect(x, y, w.inner)) continue;
            const bool door = (x == w.doorX) && (y == w.doorY);
            for (int z = 3; z <= 8; ++z) {
                if (door && (z == 3 || z == 4)) continue;
                put_cell(g, sm, x, y, z, m.concrete);
            }
        }
    }
}

void lab_stamp_base(MacroGrid& g, SubField<CellType>& sm, int number,
                    std::uint32_t seed) {
    const LabMats& m = lab_mats();
    const int breach = clinic_lab_breach_camera(number, seed);
    const ClinicRect s2 = clinic_lab_s2(number, seed);
    const int s2MidY = (s2.y0 + s2.y1) / 2;

    for (int y = 0; y < kSubDimG; ++y) {
        for (int x = 0; x < kSubDimG; ++x) {
            const bool acidBasin = (x >= 36 && x <= 42 && y >= 36 && y <= 42);
            const bool acidBasinWall =
                acidBasin && (x == 36 || x == 42 || y == 36 || y == 42);
            const bool bloodBasin = (x >= 84 && x <= 90 && y >= 84 && y <= 90);
            const bool bloodBasinWall =
                bloodBasin && (x == 84 || x == 90 || y == 84 || y == 90);
            const bool acidVatPad = lab_in_acid_vat_pad(x, y);
            put_cell(g, sm, x, y, 0,
                     (acidBasin || acidVatPad) ? m.asphalt : m.concrete);

            const bool collector = lab_in_collector_zone(x, y) &&
                                   !((x % 8) == 0 && (y % 8) == 0);
            const bool hatch = lab_is_hatch(x, y);
            if (acidBasinWall) {
                put_cell(g, sm, x, y, 1, m.asphalt);
            } else if (bloodBasinWall) {
                put_cell(g, sm, x, y, 1, m.dirty_concrete);
            } else if (!(collector && !hatch)) {
                put_cell(g, sm, x, y, 1, m.dirty_concrete);
            }

            if (hatch && lab_in_collector_zone(x, y)) continue;

            const bool s2AcidPad = (x >= s2.x0 - 5 && x <= s2.x0 - 2 &&
                                    y >= s2MidY - 1 && y <= s2MidY + 2);
            const bool wingAcidPad =
                (x >= 6 && x <= 20 && y >= 36 && y <= 38) ||
                (x >= 107 && x <= 121 && y >= 75 && y <= 77);
            bool inFoyer = false;
            bool foyerAxis = false;
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t hx8 = 0u, hy8 = 0u;
                fast_hub_cell(hub, hx8, hy8);
                const int dx = wrap_delta(static_cast<int>(hx8), x, kMacroDim);
                const int dy = wrap_delta(static_cast<int>(hy8), y, kMacroDim);
                if (dx >= -5 && dx <= 5 && dy >= -5 && dy <= 5) {
                    inFoyer = true;
                    foyerAxis = (dx == 0 || dy == 0);
                    break;
                }
            }
            const bool acidFloor = s2AcidPad || wingAcidPad || acidVatPad;
            CellType floor0 =
                lab_in_hall(x, y) ? m.terrazzo : m.dirty_concrete;
            if (acidFloor) floor0 = m.rubber;
            else if (inFoyer) floor0 = foyerAxis ? m.terrazzo : m.white_tile;

            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kLabAllBits,
                         acidFloor ? m.asphalt : m.concrete);
            put_bits(g, sm, x, y, 2, 7, kLabAllBits, floor0);
        }
    }

    for (int cam = 0; cam < 4; ++cam) {
        const ClinicCamera& c = kClinicCameras[cam];
        for (int dy = -kClinicCameraHalf; dy <= kClinicCameraHalf; ++dy) {
            for (int dx = -kClinicCameraHalf; dx <= kClinicCameraHalf; ++dx) {
                const int x = c.cx + dx;
                const int y = c.cy + dy;
                const bool border =
                    (dx == -kClinicCameraHalf || dx == kClinicCameraHalf ||
                     dy == -kClinicCameraHalf || dy == kClinicCameraHalf);
                if (!border) continue;
                const bool gap = lab_camera_door_gap(cam, x, y);
                const bool flankGap = lab_camera_flank_gap(cam, x, y);
                const bool breachWall =
                    (cam == breach) && (dy == -kClinicCameraHalf) &&
                    (dx >= -3) && (dx <= -1);
                const bool isCorner =
                    (dx == -kClinicCameraHalf || dx == kClinicCameraHalf) &&
                    (dy == -kClinicCameraHalf || dy == kClinicCameraHalf);
                const bool onXWall =
                    (dx == -kClinicCameraHalf || dx == kClinicCameraHalf);
                for (int z = 3; z <= 8; ++z) {
                    if (gap && (z == 3 || z == 4)) continue;
                    if (flankGap && (z == 3 || z == 4)) {
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, x, y, z, wz, kLabThinX, m.glass);
                        continue;
                    }
                    if ((cam == 1 || cam == 3) && cam != breach &&
                        dy == -kClinicCameraHalf && dx >= 1 && dx <= 2 &&
                        (z == 3 || z == 4 || z == 5)) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool trans = (z == 5 && (wz == 2 || wz == 3));
                            put_bits(g, sm, x, y, z, wz, kLabThinY,
                                     trans ? m.glass : m.plaster);
                        }
                        continue;
                    }
                    if (breachWall && (z <= 5)) {
                        const std::uint64_t shard =
                            (z <= 4) ? lab_rect_mask(0, 7, 0, 7)
                                     : lab_rect_mask(1, 6, 1, 6);
                        put_bits(g, sm, x, y, z, 0, shard, m.rubble);
                        continue;
                    }
                    if (isCorner) {
                        put_cell(g, sm, x, y, z, m.tin);
                        continue;
                    }
                    const std::uint64_t pane = onXWall ? kLabThinX : kLabThinY;
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, pane,
                                 (z == 3 && wz < 2) ? m.white_tile
                                                    : ((z == 8 && wz == 6)
                                                           ? m.tin
                                                           : m.glass));
                }
            }
        }
        for (int dy = -kClinicCameraHalf + 1; dy < kClinicCameraHalf; ++dy)
            for (int dx = -kClinicCameraHalf + 1; dx < kClinicCameraHalf; ++dx)
                put_cell(g, sm, c.cx + dx, c.cy + dy, 9, m.glass);
        if (cam == breach) {
            for (int d = -1; d <= 1; ++d) {
                put_bits(g, sm, c.cx + d, c.cy - 2, 3, 0,
                         lab_rect_mask(0, 7, 7, 7), m.rubber);
                put_bits(g, sm, c.cx + d, c.cy + 2, 3, 0,
                         lab_rect_mask(0, 7, 0, 0), m.rubber);
                put_bits(g, sm, c.cx - 2, c.cy + d, 3, 0,
                         lab_rect_mask(7, 7, 0, 7), m.rubber);
                put_bits(g, sm, c.cx + 2, c.cy + d, 3, 0,
                         lab_rect_mask(0, 0, 0, 7), m.rubber);
            }
            for (int dx = -4; dx <= 0; ++dx)
                put_bits(g, sm, c.cx + dx, c.cy - kClinicCameraHalf - 1, 2, 7,
                         kLabAllBits, m.rubble_glass);
        }
        for (int dx = -2; dx <= 1; ++dx) {
            put_bits(g, sm, c.cx + dx, c.cy + kClinicCameraHalf + 1, 2, 7,
                     kLabAllBits, m.rubble_glass);
            if ((dx & 1) == 0)
                put_bits(g, sm, c.cx + dx, c.cy + kClinicCameraHalf + 2, 2, 7,
                         lab_rect_mask(1, 6, 1, 6), m.rubble_glass);
        }
        for (int dy = -2; dy <= 1; ++dy)
            put_bits(g, sm, c.cx + kClinicCameraHalf + 1, c.cy + dy, 2, 7,
                     lab_rect_mask(1, 6, 1, 6), m.rubble_glass);
    }

    const int rackOrigins[2][2] = {{8, 36}, {109, 75}};
    const std::uint64_t rackPost =
        lab_rect_mask(0, 0, 0, 0) | lab_rect_mask(7, 7, 0, 0) |
        lab_rect_mask(0, 0, 3, 3) | lab_rect_mask(7, 7, 3, 3);
    const std::uint64_t rackShelf = lab_rect_mask(0, 7, 0, 3);
    for (int ri = 0; ri < 2; ++ri) {
        const int rx0 = rackOrigins[ri][0];
        const int ry = rackOrigins[ri][1];
        for (int step = 0; step < 3; ++step) {
            const int rx = rx0 + step * 4;
            for (int x = rx; x <= rx + 1; ++x) {
                for (int z = 3; z <= 4; ++z) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        const bool shelf =
                            (z == 3 && (wz == 2 || wz == 6)) ||
                            (z == 4 && wz == 2);
                        put_bits(g, sm, x, ry, z, wz,
                                 shelf ? rackShelf : rackPost,
                                 shelf ? m.glass : m.tin);
                    }
                }
            }
        }
    }

    for (int d = -4; d <= 4; ++d) {
        if (d >= -1 && d <= 1) continue;
        for (int wz = 0; wz < 4; ++wz) {
            put_bits(g, sm, 63 + d, 56, 3, wz, kLabAllBits,
                     wz == 3 ? m.tin : m.white_tile);
            put_bits(g, sm, 63 + d, 70, 3, wz, kLabAllBits,
                     wz == 3 ? m.tin : m.white_tile);
            put_bits(g, sm, 56, 63 + d, 3, wz, kLabAllBits,
                     wz == 3 ? m.tin : m.white_tile);
            put_bits(g, sm, 70, 63 + d, 3, wz, kLabAllBits,
                     wz == 3 ? m.tin : m.white_tile);
        }
    }

    for (const ClinicRect& v : kLabAcidVats) {
        for (int x = v.x0 - 1; x <= v.x1 + 1; ++x) {
            for (int wz = 0; wz <= 1; ++wz) {
                put_bits(g, sm, x, v.y0 - 1, 3, wz, kLabRailS, m.rubber);
                put_bits(g, sm, x, v.y1 + 1, 3, wz, kLabRailN, m.rubber);
            }
        }
        for (int y = v.y0 - 1; y <= v.y1 + 1; ++y) {
            for (int wz = 0; wz <= 1; ++wz) {
                put_bits(g, sm, v.x0 - 1, y, 3, wz, kLabRailW, m.rubber);
                put_bits(g, sm, v.x1 + 1, y, 3, wz, kLabRailE, m.rubber);
            }
        }
        for (int y = v.y0; y <= v.y1; ++y) {
            for (int x = v.x0; x <= v.x1; ++x) {
                const bool corner =
                    ((x == v.x0 || x == v.x1) && (y == v.y0 || y == v.y1));
                const bool border =
                    (x == v.x0 || x == v.x1 || y == v.y0 || y == v.y1);
                if (corner) {
                    for (int z = 3; z <= 6; ++z) {
                        put_cell(g, sm, x, y, z, m.asphalt);
                        if (z == 3) {
                            put_bits(g, sm, x, y, z, 0, kLabAllBits, m.rubber);
                            put_bits(g, sm, x, y, z, 1, kLabAllBits, m.rubber);
                        }
                    }
                } else if (border) {
                    const std::uint64_t pane =
                        (x == v.x0) ? kLabBandW
                                    : ((x == v.x1)
                                           ? kLabBandE
                                           : ((y == v.y0) ? kLabBandS
                                                          : kLabBandN));
                    for (int z = 3; z <= 5; ++z) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool hoop = (z == 3 && wz <= 1) ||
                                              (z == 5 && wz == 7);
                            put_bits(g, sm, x, y, z, wz, pane,
                                     hoop ? m.rubber : m.glass);
                        }
                    }
                    put_cell(g, sm, x, y, 6, m.asphalt);
                } else {
                    put_bits(g, sm, x, y, 6, 0, kLabAllBits, m.glass);
                    put_bits(g, sm, x, y, 6, 1, kLabAllBits, m.glass);
                }
            }
        }
    }
}

void lab_stamp_structure(MacroGrid& g, SubField<CellType>& sm) {
    const LabMats& m = lab_mats();

    for (int y = 0; y < kSubDimG; ++y) {
        for (int x = 0; x < kSubDimG; ++x) {
            if (lab_in_lift_shaft(x, y)) continue;

            if (lab_in_hall(x, y)) {
                put_cell(g, sm, x, y, 16, m.concrete);
                for (int z = 17; z <= kClinicLabCapZ; ++z)
                    put_cell(g, sm, x, y, z, m.concrete);
                continue;
            }

            if (lab_in_gallery_ramp_well(x, y)) {
                for (int z = 11; z <= kClinicLabCapZ; ++z)
                    put_cell(g, sm, x, y, z, m.concrete);
                continue;
            }

            put_cell(g, sm, x, y, 8, m.painted_concrete);

            if (lab_in_s1_interior(x, y) || lab_in_s1_front(x, y)) {
                for (int z = 14; z <= kClinicLabCapZ; ++z)
                    put_cell(g, sm, x, y, z, m.concrete);
                continue;
            }

            if (lab_in_ring(x, y) || lab_in_s1_alcove(x, y)) {
                put_cell(g, sm, x, y, 12, m.concrete);
                for (int z = 13; z <= kClinicLabCapZ; ++z)
                    put_cell(g, sm, x, y, z, m.concrete);
            } else {
                for (int z = 9; z <= kClinicLabCapZ; ++z)
                    put_cell(g, sm, x, y, z, m.concrete);
            }
        }
    }

    for (int i = 0; i < 4; ++i) {
        const ClinicCamera& c = kClinicCameras[i];
        const ClinicRect tray{c.cx - kClinicCameraHalf, c.cy - kClinicCameraHalf,
                              c.cx + kClinicCameraHalf,
                              c.cy + kClinicCameraHalf};
        for (int y = tray.y0; y <= tray.y1; ++y) {
            for (int x = tray.x0; x <= tray.x1; ++x) {
                put_cell(g, sm, x, y, 10, m.concrete);
                put_cell(g, sm, x, y, 11, m.concrete);
                put_cell(g, sm, x, y, 12, m.white_tile);
                const bool edge =
                    (x == tray.x0 || x == tray.x1 || y == tray.y0 || y == tray.y1);
                if (!edge) continue;
                const bool gap = lab_tray_door_gap(c, x, y);
                for (int z = 13; z <= 15; ++z) {
                    if (gap && (z == 13 || z == 14)) continue;
                    put_cell(g, sm, x, y, z, m.glass);
                }
            }
        }
        const int py = c.cy + kClinicCameraHalf - 2;
        for (int dx = -2; dx <= 2; ++dx) {
            put_bits(g, sm, c.cx + dx, py - 1, 13, 0, lab_rect_mask(0, 7, 7, 7),
                     m.rubber);
            put_bits(g, sm, c.cx + dx, py + 1, 13, 0, lab_rect_mask(0, 7, 0, 0),
                     m.rubber);
        }
        put_bits(g, sm, c.cx - 3, py, 13, 0, lab_rect_mask(7, 7, 0, 7),
                 m.rubber);
        put_bits(g, sm, c.cx + 3, py, 13, 0, lab_rect_mask(0, 0, 0, 7),
                 m.rubber);
    }

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);
        for (int dy = -5; dy <= 5; ++dy) {
            for (int dx = -5; dx <= 5; ++dx) {
                const int px = wrap_macro(hx + dx);
                const int py = wrap_macro(hy + dy);
                if (lab_in_lift_shaft(px, py)) continue;
                put_cell(g, sm, px, py, 6, m.painted_concrete);
                put_bits(g, sm, px, py, 6, 0, kLabAllBits,
                         (dx == 0 || dy == 0) && ((dx + dy) & 1) == 0
                             ? m.tin
                             : m.white_tile);
                put_cell(g, sm, px, py, 7, m.concrete);
            }
        }
        for (int sdy : {-5, 5}) {
            for (int sdx : {-5, 5}) {
                const int px = wrap_macro(hx + sdx);
                const int py = wrap_macro(hy + sdy);
                for (int z = 3; z <= 5; ++z)
                    put_cell(g, sm, px, py, z,
                             z == 4 ? m.white_tile : m.painted_concrete);
            }
        }
    }
}

void lab_stamp_ramp(MacroGrid& g, SubField<CellType>& sm, const LabMats& m,
                    int x0, int y0, int dx, int dy, int len, int baseTop,
                    int rise) {
    const int total = len * kSubDim;
    for (int i = 0; i < len; ++i) {
        for (int lane = 0; lane < 2; ++lane) {
            const int x = x0 + dx * i + ((dy != 0) ? lane : 0);
            const int y = y0 + dy * i + ((dx != 0) ? lane : 0);
            for (int step = 0; step < kSubDim; ++step) {
                const int s = i * kSubDim + step;
                const int h = baseTop + ((s + 1) * rise) / total;
                const int z = h >> 3;
                const int wz = h & 7;
                std::uint64_t slice = 0ull;
                if (dx != 0) {
                    const int pos = dx > 0 ? step : (kSubDim - 1 - step);
                    slice = lab_rect_mask(pos, pos, 0, kSubDim - 1);
                } else {
                    const int pos = dy > 0 ? step : (kSubDim - 1 - step);
                    slice = lab_rect_mask(0, kSubDim - 1, pos, pos);
                }
                for (int zz = (baseTop >> 3) + 1; zz < z; ++zz)
                    for (int w = 0; w < kSubDim; ++w)
                        put_bits(g, sm, x, y, zz, w, slice, m.concrete);
                for (int w2 = 0; w2 < wz; ++w2)
                    put_bits(g, sm, x, y, z, w2, slice, m.concrete);
                put_bits(g, sm, x, y, z, wz, slice, m.tread);
            }
        }
    }
}

void lab_stamp_ramps(MacroGrid& g, SubField<CellType>& sm) {
    const LabMats& m = lab_mats();
    const int groundTop = kClinic_labGroundCoord * kSubDim - 1;
    const int galleryTop = (kClinicLabGalleryZ - 1) * kSubDim + 7;
    const int trayTop = (kClinicLabSluiceZ - 1) * kSubDim + 7;

    lab_stamp_ramp(g, sm, m, 16, 54, 1, 0, 8, groundTop,
                   galleryTop - groundTop);
    lab_stamp_ramp(g, sm, m, 111, 44, -1, 0, 8, groundTop,
                   galleryTop - groundTop);
    lab_stamp_ramp(g, sm, m, 44, 16, 0, 1, 8, groundTop,
                   galleryTop - groundTop);
    lab_stamp_ramp(g, sm, m, 44, 111, 0, -1, 8, groundTop,
                   galleryTop - groundTop);

    for (int i = 0; i < 4; ++i) {
        const ClinicCamera& c = kClinicCameras[i];
        const int rx = c.cx - 2;
        lab_stamp_ramp(g, sm, m, rx, c.cy + kClinicCameraHalf + 2, 1, 0, 8,
                       groundTop, trayTop - groundTop);
        for (int dx = 4; dx <= 5; ++dx) {
            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, c.cx + dx, c.cy + kClinicCameraHalf + 1, 12, wz,
                         kLabAllBits, m.concrete);
            put_bits(g, sm, c.cx + dx, c.cy + kClinicCameraHalf + 1, 12, 7,
                     kLabAllBits, m.tread);
        }
    }
}

void lab_stamp_s1_and_s2(MacroGrid& g, SubField<CellType>& sm, int number,
                         std::uint32_t seed) {
    const LabMats& m = lab_mats();

    const ClinicRect shell{kClinicS1Safe.x0 - 1, kClinicS1Safe.y0 - 1,
                           kClinicS1Safe.x1 + 1, kClinicS1Safe.y1 + 1};
    for (int y = shell.y0; y <= shell.y1; ++y) {
        for (int x = shell.x0; x <= shell.x1; ++x) {
            if (lab_in_s1_interior(x, y)) continue;
            const bool frontWest = (x == shell.x0 && y >= kClinicS1Safe.y0 + 1 &&
                                    y <= kClinicS1Safe.y1 - 1);
            for (int z = 9; z <= 12; ++z) {
                if (frontWest && z <= 10) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kLabThinX, m.plaster);
                    continue;
                }
                if (frontWest && z == 11) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kLabThinX, m.glass);
                    continue;
                }
                put_cell(g, sm, x, y, z, m.plaster);
            }
        }
    }
    for (int y = shell.y0; y <= shell.y1; ++y)
        for (int x = shell.x0; x <= shell.x1; ++x)
            put_cell(g, sm, x, y, 13, m.plaster);

    const ClinicRect s2 = clinic_lab_s2(number, seed);
    const ClinicRect shell2{s2.x0 - 1, s2.y0 - 1, s2.x1 + 1, s2.y1 + 1};
    const int midY = (s2.y0 + s2.y1) / 2;
    for (int y = shell2.y0; y <= shell2.y1; ++y) {
        for (int x = shell2.x0; x <= shell2.x1; ++x) {
            if (lab_in_rect(x, y, s2)) continue;
            const bool rustFace =
                (x == s2.x0 - 1) && (y >= midY - 1) && (y <= midY + 1);
            for (int z = 3; z <= 7; ++z) {
                if (rustFace && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kLabThinX, m.rust);
                    continue;
                }
                if (rustFace && z == 5) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kLabThinX, m.glass);
                    continue;
                }
                put_cell(g, sm, x, y, z, (z == 7) ? m.tin : m.rust);
            }
        }
    }
    for (int y = shell2.y0; y <= shell2.y1; ++y)
        for (int x = shell2.x0; x <= shell2.x1; ++x)
            put_cell(g, sm, x, y, 8, m.rust);

    for (int x = s2.x0 - 5; x <= s2.x0 - 2; ++x) {
        put_bits(g, sm, x, midY - 1, 3, 0, lab_rect_mask(0, 7, 7, 7), m.rubber);
        put_bits(g, sm, x, midY - 1, 3, 1, lab_rect_mask(0, 7, 7, 7), m.rubber);
        put_bits(g, sm, x, midY + 2, 3, 0, lab_rect_mask(0, 7, 0, 0), m.rubber);
        put_bits(g, sm, x, midY + 2, 3, 1, lab_rect_mask(0, 7, 0, 0), m.rubber);
    }
    for (int y = midY; y <= midY + 1; ++y) {
        put_bits(g, sm, s2.x0 - 5, y, 3, 0, lab_rect_mask(7, 7, 0, 7), m.rubber);
        put_bits(g, sm, s2.x0 - 5, y, 3, 1, lab_rect_mask(7, 7, 0, 7), m.rubber);
        put_bits(g, sm, s2.x0 - 2, y, 3, 0, lab_rect_mask(0, 0, 0, 7), m.rubber);
        put_bits(g, sm, s2.x0 - 2, y, 3, 1, lab_rect_mask(0, 0, 0, 7), m.rubber);
    }
}

void lab_stamp_collector_hatches(MacroGrid& g, SubField<CellType>& sm) {
    const LabMats& m = lab_mats();
    const int hatches[2][2] = {{34, 34}, {81, 92}};
    for (const auto& h : hatches) {
        for (int s = 0; s < 8; ++s) {
            const int x = h[0] + 2 + (s >> 2);
            const int y = h[1] + (s & 3);
            put_bits(g, sm, x, y, 1, s >> 1, kLabAllBits, m.tread);
        }
    }
}

void lab_stamp_gallery_rails(MacroGrid& g, SubField<CellType>& sm) {
    const LabMats& m = lab_mats();
    const std::uint64_t postX0 = lab_rect_mask(0, 0, 0, 0) | lab_rect_mask(0, 0, 7, 7);
    const std::uint64_t postY0 = lab_rect_mask(0, 0, 0, 0) | lab_rect_mask(7, 7, 0, 0);
    for (int y = 28; y <= 99; ++y) {
        if (y < 40 || y > 47) {
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, 27, y, kClinicLabGalleryZ, wz, postX0, m.rust);
            put_bits(g, sm, 27, y, kClinicLabGalleryZ, 4, kLabLeafX, m.tin);
        }
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, 100, y, kClinicLabGalleryZ, wz, postX0, m.rust);
        put_bits(g, sm, 100, y, kClinicLabGalleryZ, 4, kLabLeafX, m.tin);
    }
    for (int x = 28; x <= 99; ++x) {
        for (int wz = 0; wz < 4; ++wz) {
            put_bits(g, sm, x, 27, kClinicLabGalleryZ, wz, postY0, m.rust);
            put_bits(g, sm, x, 100, kClinicLabGalleryZ, wz, postY0, m.rust);
        }
        put_bits(g, sm, x, 27, kClinicLabGalleryZ, 4, kLabLeafY, m.tin);
        put_bits(g, sm, x, 100, kClinicLabGalleryZ, 4, kLabLeafY, m.tin);
    }

    for (int x = 46; x <= 68; ++x) {
        for (int y = 100; y <= 103; ++y) {
            const CellType fm = (y == 102) ? m.terrazzo : m.white_tile;
            put_bits(g, sm, x, y, 8, 7, kLabAllBits, fm);
        }
        const bool rib = ((x - 46) & 3) == 0;
        for (int z = 9; z <= 11; ++z) {
            put_cell(g, sm, x, 104, z,
                     rib ? m.painted_concrete
                         : (z == 9 ? m.white_tile : m.plaster));
        }
        if (rib) {
            for (int y = 100; y <= 103; ++y) {
                put_bits(g, sm, x, y, 11, 6, kLabAllBits, m.tin);
                put_bits(g, sm, x, y, 11, 7, kLabAllBits, m.painted_concrete);
            }
        } else {
            put_bits(g, sm, x, 100, 11, 6, lab_rect_mask(0, 7, 0, 2), m.tin);
            put_bits(g, sm, x, 100, 11, 7, lab_rect_mask(0, 7, 0, 2), m.tin);
            put_bits(g, sm, x, 103, 11, 6, lab_rect_mask(0, 7, 5, 7), m.tin);
            put_bits(g, sm, x, 103, 11, 7, lab_rect_mask(0, 7, 5, 7), m.tin);
        }
    }

    for (int x = 49; x <= 68; ++x) {
        const bool mullion = ((x - 49) % 3) == 0;
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, x, 99, 9, wz, lab_rect_mask(0, 7, 6, 7),
                     wz == 3 ? m.tin : m.white_tile);
        for (int wz = 4; wz < kSubDim; ++wz)
            put_bits(g, sm, x, 99, 9, wz, lab_rect_mask(0, 7, 6, 7),
                     mullion ? m.tin : m.glass);
        for (int z = 10; z <= 11; ++z) {
            for (int wz = 0; wz < kSubDim; ++wz)
                put_bits(g, sm, x, 99, z, wz, lab_rect_mask(0, 7, 6, 7),
                         mullion ? m.tin
                                 : ((z == 11 && wz == 7) ? m.tin
                                                         : m.glass));
        }
        for (int y = 94; y <= 98; ++y) {
            put_bits(g, sm, x, y, 8, 6, kLabAllBits, m.concrete);
            put_bits(g, sm, x, y, 8, 7, kLabAllBits, m.white_tile);
            put_cell(g, sm, x, y, 12, m.concrete);
        }
        for (int z = 9; z <= 11; ++z) {
            put_cell(g, sm, x, 93, z,
                     mullion ? m.painted_concrete : m.white_tile);
        }
    }
    for (int z = 9; z <= 11; ++z) {
        for (int y = 94; y <= 99; ++y) {
            put_cell(g, sm, 68, y, z, m.white_tile);
        }
    }

    const std::uint64_t postY7 =
        lab_rect_mask(0, 0, 7, 7) | lab_rect_mask(7, 7, 7, 7);
    for (int y = 40; y <= 47; ++y) {
        for (int x = 28; x <= 37; ++x) {
            put_bits(g, sm, x, y, 8, 6, kLabAllBits, m.concrete);
            const bool edge = (y == 40 || y == 47 || x == 37);
            put_bits(g, sm, x, y, 8, 7, kLabAllBits,
                     edge ? m.white_tile : m.terrazzo);
        }
    }
    for (int x = 28; x <= 37; ++x) {
        for (int wz = 0; wz < 4; ++wz) {
            put_bits(g, sm, x, 40, kClinicLabGalleryZ, wz, postY0, m.rust);
            put_bits(g, sm, x, 47, kClinicLabGalleryZ, wz, postY7, m.rust);
        }
        put_bits(g, sm, x, 40, kClinicLabGalleryZ, 4, kLabRailS, m.tin);
        put_bits(g, sm, x, 47, kClinicLabGalleryZ, 4, kLabRailN, m.tin);
    }
}

}

void clinic_lab_declare_rules(World& world, int, std::uint32_t) {
    world.gravity().regime = kClinic_labGravity;
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
}

void clinic_lab_apply_rules(World& world, int number, std::uint32_t seed) {
    const LabMats& m = lab_mats();
    const int breach = clinic_lab_breach_camera(number, seed);
    const ClinicCamera& bc = kClinicCameras[breach];

    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            for (int sy = 0; sy < kSubDim; ++sy)
                for (int sx = 0; sx < kSubDim; ++sx)
                    put_atom(world, bc.cx + dx, bc.cy + dy, 3, sx, sy, 0,
                             m.blood);
        }
    }

    const ClinicRect s2 = clinic_lab_s2(number, seed);
    const int midY = (s2.y0 + s2.y1) / 2;
    for (int x = s2.x0 - 4; x <= s2.x0 - 3; ++x) {
        for (int y = midY; y <= midY + 1; ++y) {
            for (int sy = 0; sy < kSubDim; ++sy)
                for (int sx = 0; sx < kSubDim; ++sx)
                    put_atom(world, x, y, 3, sx, sy, 0, m.acid);
        }
    }

    for (int i = 0; i < 4; ++i) {
        const ClinicCamera& c = kClinicCameras[i];
        const int py = c.cy + kClinicCameraHalf - 2;
        for (int dx = -2; dx <= 2; ++dx) {
            for (int sy = 0; sy < kSubDim; ++sy)
                for (int sx = 0; sx < kSubDim; ++sx)
                    put_atom(world, c.cx + dx, py, 13, sx, sy, 0, m.alcohol);
        }
    }

    const MacroGrid& g = world.grid();
    for (int y = 37; y <= 41; ++y) {
        for (int x = 37; x <= 41; ++x) {
            if (!g.mask(x, y, 1).empty()) continue;
            for (int sz = 0; sz <= 1; ++sz)
                for (int sy = 0; sy < kSubDim; ++sy)
                    for (int sx = 0; sx < kSubDim; ++sx)
                        put_atom(world, x, y, 1, sx, sy, sz, m.acid);
        }
    }
    for (int y = 85; y <= 89; ++y) {
        for (int x = 85; x <= 89; ++x) {
            if (!g.mask(x, y, 1).empty()) continue;
            for (int sz = 0; sz <= 1; ++sz)
                for (int sy = 0; sy < kSubDim; ++sy)
                    for (int sx = 0; sx < kSubDim; ++sx)
                        put_atom(world, x, y, 1, sx, sy, sz, m.blood);
        }
    }

    for (const ClinicRect& v : kLabAcidVats) {
        for (int y = v.y0 + 1; y <= v.y1 - 1; ++y) {
            for (int x = v.x0 + 1; x <= v.x1 - 1; ++x) {
                for (int z = 3; z <= 4; ++z) {
                    const int szHi = (z == 3) ? kSubDim : 6;
                    for (int sz = 0; sz < szHi; ++sz)
                        for (int sy = 0; sy < kSubDim; ++sy)
                            for (int sx = 0; sx < kSubDim; ++sx)
                                put_atom(world, x, y, z, sx, sy, sz, m.acid);
                }
            }
        }
    }
}

void generate_clinic_lab_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    for (int z = 0; z < kSubDimG; ++z)
        for (int y = 0; y < kSubDimG; ++y)
            for (int x = 0; x < kSubDimG; ++x) put_cell(g, sm, x, y, z, kCellAir);

    sm.reserve_pages(220000);
    lab_stamp_base(g, sm, number, seed);
    lab_stamp_structure(g, sm);
    lab_stamp_ramps(g, sm);
    lab_stamp_s1_and_s2(g, sm, number, seed);
    lab_stamp_collector_hatches(g, sm);
    lab_stamp_gallery_rails(g, sm);

    for (const LabWingRoom& w : kLabWingRooms)
        lab_stamp_wing_room_shell(g, sm, lab_mats(), w);
}

std::uint32_t clinic_lab_doorways(int number, std::uint32_t seed,
                                  std::vector<Doorway>& out) {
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
            leaf.words[wz] = (axis == 0u) ? kLabLeafX : kLabLeafY;
        d.leaf = leaf;
        out.push_back(d);
    };

    for (int cam = 0; cam < 4; ++cam) {
        const ClinicCamera& c = kClinicCameras[cam];
        add(c.cx, c.cy + kClinicCameraHalf, 1u);
    }
    for (const LabWingRoom& w : kLabWingRooms)
        add(w.doorX, w.doorY, (w.doorX == w.inner.x0 - 1 ||
                               w.doorX == w.inner.x1 + 1)
                                  ? 0u
                                  : 1u);
    (void)number;
    (void)seed;
    return static_cast<std::uint32_t>(out.size());
}

namespace {

struct LabRoomPlan {
    RoomBox box;
    std::uint16_t tags;
    std::array<std::int16_t, kVerbCount> verbs;
    std::uint16_t condRow = 0u;
    bool hasCond = false;
};

void lab_room_plan(int number, std::uint32_t seed, std::vector<LabRoomPlan>& out) {
    out.clear();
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
        out.push_back(LabRoomPlan{b, tags, v});
    };

    std::array<std::int16_t, kVerbCount> vVivarium{};
    vVivarium[kVerbSocial] = 12;
    vVivarium[kVerbDrink] = 8;

    std::array<std::int16_t, kVerbCount> vCamera{};
    vCamera[kVerbSleep] = 6;
    vCamera[kVerbToilet] = 8;

    std::array<std::int16_t, kVerbCount> vGallery{};
    vGallery[kVerbSocial] = 10;
    vGallery[kVerbDrink] = 10;

    std::array<std::int16_t, kVerbCount> vLab{};
    vLab[kVerbStore] = 24;
    vLab[kVerbEat] = 8;
    vLab[kVerbDrink] = 12;

    std::array<std::int16_t, kVerbCount> vOper{};
    vOper[kVerbStore] = 16;
    vOper[kVerbShelter] = 20;

    std::array<std::int16_t, kVerbCount> vSanlock{};
    vSanlock[kVerbShelter] = 44;
    vSanlock[kVerbStore] = 20;
    vSanlock[kVerbDrink] = 10;

    std::array<std::int16_t, kVerbCount> vPost{};
    vPost[kVerbStore] = 20;
    vPost[kVerbSocial] = 8;
    vPost[kVerbEat] = 8;
    vPost[kVerbToilet] = 12;

    std::array<std::int16_t, kVerbCount> vArchive{};
    vArchive[kVerbStore] = 28;
    vArchive[kVerbEat] = 8;

    std::array<std::int16_t, kVerbCount> vStoreroom{};
    vStoreroom[kVerbStore] = 32;

    decl(30, 30, 3, 38, 8, 6, 0u, vVivarium);
    decl(30, 92, 3, 38, 6, 6, 0u, vVivarium);
    decl(30, 38, 3, 8, 52, 6, 0u, vVivarium);
    decl(92, 38, 3, 6, 30, 6, 0u, vVivarium);
    decl(51, 51, 3, 26, 26, 6, 0u, vVivarium);

    const int breach = clinic_lab_breach_camera(number, seed);
    for (int cam = 0; cam < 4; ++cam) {
        const ClinicCamera& c = kClinicCameras[cam];
        const std::uint16_t camTags =
            (cam == breach) ? std::uint16_t{0u} : kRoomTagHermetic;
        decl(c.cx - kClinicCameraHalf + 1, c.cy - kClinicCameraHalf + 1, 3,
             kClinicCameraHalf * 2 - 1, kClinicCameraHalf * 2 - 1, 6, camTags,
             vCamera);
    }

    decl(24, 30, kClinicLabGalleryZ, 4, 38, 2, 0u, vGallery);
    decl(100, 30, kClinicLabGalleryZ, 4, 38, 2, 0u, vGallery);
    decl(30, 24, kClinicLabGalleryZ, 38, 4, 2, 0u, vGallery);
    decl(30, 100, kClinicLabGalleryZ, 38, 4, 2, 0u, vGallery);

    decl(6, 36, 3, 15, 13, 5, 0u, vLab);
    out.back().condRow = spawn_cond("is_supervisor_nii");
    out.back().hasCond = true;
    decl(107, 75, 3, 15, 13, 5, 0u, vLab);
    decl(55, 8, 3, 13, 12, 5, 0u, vOper);
    decl(4, 4, 3, 6, 6, 4, kRoomTagHermetic, vSanlock);
    decl(8, 110, 3, 12, 10, 5, 0u, vPost);

    decl(28, 40, kClinicLabGalleryZ, 10, 8, 3, 0u, vArchive);

    const ClinicRect s2 = clinic_lab_s2(number, seed);
    decl(s2.x0, s2.y0, 3, s2.x1 - s2.x0 + 1, s2.y1 - s2.y0 + 1, 5, 0u,
         vStoreroom);

    decl(kClinicS1Safe.x0, kClinicS1Safe.y0, kClinicLabGalleryZ,
         kClinicS1Safe.x1 - kClinicS1Safe.x0 + 1,
         kClinicS1Safe.y1 - kClinicS1Safe.y0 + 1, 4, kRoomTagHermetic,
         vStoreroom);
}

}

std::uint32_t clinic_lab_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::vector<LabRoomPlan> plan;
    lab_room_plan(number, seed, plan);
    std::uint32_t count = 0u;
    std::uint32_t idx = 0u;
    for (const LabRoomPlan& r : plan) {
        const std::uint16_t owner = floor_room_owner(seed, number, idx++, r.tags);
        if (room_declare(out, &r.box, 1, r.tags, owner, r.verbs.data()) != kNoRoom)
            ++count;
    }
    return count;
}

namespace {

inline constexpr int kLabCellsPerDweller = 24;
inline constexpr int kLabMobBlock = 16;
inline constexpr int kLabMobTries = 8;
inline constexpr int kLabMobsPerBlock = 2;
inline constexpr int kLabMobLiftClear = 8 + kFastShaftR;
inline constexpr int kLabCollectorZ = 1;
inline constexpr int kLabMobLevels[] = {kLabCollectorZ, kClinic_labGroundCoord,
                                        kClinicLabGalleryZ, kClinicLabSluiceZ};
inline constexpr int kLabDwellerHalf = 2;
inline constexpr int kLabDwellerHeight = 8;
inline constexpr int kLabMobHeightCap = 16;
inline constexpr int kLabMobMinSide = 4;
inline constexpr int kLabMobMinHeight = 4;
inline constexpr int kLabSupportMin = 12;

struct LabFrame {
    int up[3];
    int ta[3];
    int tb[3];
    int axis;
    int tanA;
    int tanB;
};

LabFrame lab_frame() {
    const GravityFrame g = regime_frame(kClinic_labGravity);
    LabFrame f{};
    f.up[g.axis] = g.upSign;
    f.ta[g.tanA] = 1;
    f.tb[g.tanB] = 1;
    f.axis = g.axis;
    f.tanA = g.tanA;
    f.tanB = g.tanB;
    return f;
}

struct LabAtom {
    int v[3];
};

LabAtom lab_step(const LabAtom& a, const LabFrame& f, int i, int j, int k) {
    LabAtom r{};
    for (int d = 0; d < 3; ++d)
        r.v[d] = a.v[d] + i * f.ta[d] + j * f.tb[d] + k * f.up[d];
    return r;
}

bool lab_atom_solid(const MacroGrid& g, const LabAtom& a) {
    const int n = kMacroDim * kSubDim;
    const int ax = wrapi(a.v[0], n);
    const int ay = wrapi(a.v[1], n);
    const int az = wrapi(a.v[2], n);
    const SubMask& m = g.mask(ax / kSubDim, ay / kSubDim, az / kSubDim);
    const int bit = sub_bit(ax % kSubDim, ay % kSubDim, az % kSubDim);
    return (m.words[bit / 64] >> (bit % 64)) & 1u;
}

bool lab_foot_air(const World& world, const LabAtom& a) {
    const int n = kMacroDim * kSubDim;
    const int ax = wrapi(a.v[0], n);
    const int ay = wrapi(a.v[1], n);
    const int az = wrapi(a.v[2], n);
    return !lab_atom_solid(world.grid(), a) &&
           sub_material_at(world, ax / kSubDim, ay / kSubDim, az / kSubDim,
                           ax % kSubDim, ay % kSubDim, az % kSubDim) == kCellAir;
}

bool lab_supported(const MacroGrid& g, const LabFrame& f, const LabAtom& foot) {
    int solid = 0;
    for (int j = -2; j < 2; ++j)
        for (int i = -2; i < 2; ++i)
            if (lab_atom_solid(g, lab_step(foot, f, i, j, -1))) ++solid;
    return solid >= kLabSupportMin;
}

bool lab_slab_clear(const MacroGrid& g, const LabFrame& f, const LabAtom& foot,
                    int k, int half) {
    for (int j = -half; j <= half; ++j)
        for (int i = -half; i <= half; ++i)
            if (lab_atom_solid(g, lab_step(foot, f, i, j, k))) return false;
    return true;
}

int lab_clear_height(const MacroGrid& g, const LabFrame& f, const LabAtom& foot,
                     int half, int cap) {
    int h = 0;
    while (h < cap && lab_slab_clear(g, f, foot, h, half)) ++h;
    return h;
}

bool lab_dweller_fits(const World& world, const LabFrame& f, const LabAtom& foot) {
    const MacroGrid& g = world.grid();
    return lab_foot_air(world, foot) && lab_supported(g, f, foot) &&
           lab_clear_height(g, f, foot, kLabDwellerHalf, kLabDwellerHeight) >=
               kLabDwellerHeight;
}

std::uint16_t lab_mob_fit(const World& world, const LabFrame& f, const LabAtom& foot) {
    const MacroGrid& g = world.grid();
    if (!lab_foot_air(world, foot) || !lab_supported(g, f, foot)) return 0;
    int bestW = 0;
    int bestH = 0;
    for (int w = 8; w >= kLabMobMinSide; w -= 2) {
        const int h = lab_clear_height(g, f, foot, w / 2, kLabMobHeightCap);
        if (h >= kLabMobMinHeight && w * w * h > bestW * bestW * bestH) {
            bestW = w;
            bestH = h;
        }
    }
    return bestW == 0 ? std::uint16_t{0} : spawn_fit(bestW, bestH);
}

bool lab_cell_foot(const MacroGrid& g, const LabFrame& f, const int c[3], int cells,
                   LabAtom& out) {
    LabAtom a{};
    for (int d = 0; d < 3; ++d)
        a.v[d] = c[d] * kSubDim + (f.up[d] > 0 ? 0 : (f.up[d] < 0 ? kSubDim - 1 : 4));
    for (int k = 0; k < cells * kSubDim; ++k) {
        const LabAtom at = lab_step(a, f, 0, 0, k);
        if (!lab_atom_solid(g, at) && lab_atom_solid(g, lab_step(at, f, 0, 0, -1))) {
            out = at;
            return true;
        }
    }
    return false;
}

Place lab_place(const LabAtom& a) {
    return place_of_atoms(a.v[0], a.v[1], a.v[2]);
}

bool lab_in_box(const RoomBox& b, const int c[3]) {
    const int o[3] = {b.x, b.y, b.z};
    const int s[3] = {b.sx, b.sy, b.sz};
    for (int d = 0; d < 3; ++d)
        if (wrapi(c[d] - o[d], kMacroDim) >= s[d]) return false;
    return true;
}

bool lab_near_lift(int u, int v, int reach) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int du = wrap_delta(static_cast<int>(hx8), u, kMacroDim);
        const int dv = wrap_delta(static_cast<int>(hy8), v, kMacroDim);
        if (du >= -reach && du <= reach && dv >= -reach && dv <= reach) return true;
    }
    return false;
}

std::uint32_t lab_dweller_points(const World& world, const LabFrame& f,
                                 const std::vector<LabRoomPlan>& plan,
                                 std::uint32_t seed, SpawnPoints& out) {
    std::uint32_t placed = 0;
    std::vector<std::array<int, 3>> floorCells;
    for (std::size_t r = 0; r < plan.size(); ++r) {
        const RoomBox& b = plan[r].box;
        const int o[3] = {b.x, b.y, b.z};
        const int s[3] = {b.sx, b.sy, b.sz};
        const int base = f.up[f.axis] > 0 ? o[f.axis] : o[f.axis] + s[f.axis] - 1;
        const int span = s[f.axis] < 2 ? s[f.axis] : 2;
        auto owned = [&](const int c[3]) {
            if (!lab_in_box(b, c)) return false;
            if (lab_near_lift(c[f.tanA], c[f.tanB], kFastShaftR)) return false;
            for (std::size_t q = 0; q < r; ++q)
                if (lab_in_box(plan[q].box, c)) return false;
            return true;
        };
        floorCells.clear();
        for (int j = 0; j < s[f.tanB]; ++j) {
            for (int i = 0; i < s[f.tanA]; ++i) {
                int c[3];
                c[f.axis] = base;
                c[f.tanA] = wrap_macro(o[f.tanA] + i);
                c[f.tanB] = wrap_macro(o[f.tanB] + j);
                if (owned(c)) floorCells.push_back({c[0], c[1], c[2]});
            }
        }
        const int n = static_cast<int>(floorCells.size());
        if (n == 0) continue;
        const int quota = (n + kLabCellsPerDweller - 1) / kLabCellsPerDweller;
        const int off = static_cast<int>(
            hash_u32(seed ^ (static_cast<std::uint32_t>(r) * 0x9E3779B9u)) %
            static_cast<std::uint32_t>(n));
        bool needCond = plan[r].hasCond;
        const std::uint16_t condRow = plan[r].condRow;
        for (int k = 0; k < quota; ++k) {
            const int lo = k * n / quota;
            const int hi = (k + 1) * n / quota;
            for (int t = lo; t < hi; ++t) {
                const std::array<int, 3>& cc = floorCells[static_cast<std::size_t>((off + t) % n)];
                const int c[3] = {cc[0], cc[1], cc[2]};
                LabAtom foot{};
                if (!lab_cell_foot(world.grid(), f, c, span, foot)) continue;
                int fc[3];
                for (int d = 0; d < 3; ++d)
                    fc[d] = wrapi(foot.v[d], kMacroDim * kSubDim) / kSubDim;
                if (!owned(fc)) continue;
                if (!lab_dweller_fits(world, f, foot)) continue;
                const SpawnWho who =
                    needCond ? SpawnWho::ResidentCond : SpawnWho::Resident;
                const std::uint16_t row = needCond ? condRow : std::uint16_t{0};
                if (spawn_point(out, lab_place(foot), who, row)) {
                    ++placed;
                    needCond = false;
                }
                break;
            }
        }
    }
    return placed;
}

std::uint32_t lab_mob_points(const World& world, const LabFrame& f,
                             const std::vector<LabRoomPlan>& plan,
                             std::uint32_t seed, SpawnPoints& out) {
    std::uint32_t placed = 0;
    const int blocks = kMacroDim / kLabMobBlock;
    for (int bv = 0; bv < blocks; ++bv) {
        for (int bu = 0; bu < blocks; ++bu) {
            int levels[kLabMobsPerBlock] = {};
            int got = 0;
            const std::uint32_t bh = hash_u32(
                seed ^ static_cast<std::uint32_t>(bv * blocks + bu) * 0x85EBCA6Bu);
            for (int t = 0; t < kLabMobTries && got < kLabMobsPerBlock; ++t) {
                const std::uint32_t h = hash_u32(bh ^ static_cast<std::uint32_t>(t) * 0x9E3779B9u);
                const int u = bu * kLabMobBlock + static_cast<int>(h % kLabMobBlock);
                const int v = bv * kLabMobBlock + static_cast<int>((h >> 8) % kLabMobBlock);
                if (lab_near_lift(u, v, kLabMobLiftClear)) continue;
                for (const int z : kLabMobLevels) {
                    if (got >= kLabMobsPerBlock) break;
                    bool used = false;
                    for (int l = 0; l < got; ++l)
                        if (levels[l] == z) used = true;
                    if (used) continue;
                    int c[3];
                    c[f.axis] = z;
                    c[f.tanA] = u;
                    c[f.tanB] = v;
                    bool inRoom = false;
                    for (const LabRoomPlan& r : plan)
                        if (lab_in_box(r.box, c)) inRoom = true;
                    if (inRoom) continue;
                    LabAtom foot{};
                    if (!lab_cell_foot(world.grid(), f, c, 1, foot)) continue;
                    const std::uint16_t fit = lab_mob_fit(world, f, foot);
                    if (fit == 0) continue;
                    if (!spawn_point(out, lab_place(foot), SpawnWho::Mob, fit)) continue;
                    ++placed;
                    levels[got++] = z;
                }
            }
        }
    }
    return placed;
}

}

std::uint32_t clinic_lab_points(const World& world, int number, std::uint32_t seed,
                                SpawnPoints& out) {
    std::vector<LabRoomPlan> plan;
    lab_room_plan(number, seed, plan);
    const LabFrame f = lab_frame();
    return lab_dweller_points(world, f, plan, seed, out) +
           lab_mob_points(world, f, plan, seed, out);
}

}
