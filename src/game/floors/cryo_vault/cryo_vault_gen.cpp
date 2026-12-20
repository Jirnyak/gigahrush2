#include "game/floors/cryo_vault/cryo_vault.h"

#include <array>
#include <cstddef>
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

inline constexpr int kCryoDim = kMacroDim;
inline constexpr std::uint64_t kCryoAllBits = ~std::uint64_t{0};

inline constexpr std::uint64_t cryo_rect_mask(int x0, int x1, int y0, int y1) {
    std::uint64_t m = 0ull;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            m |= std::uint64_t{1} << (y * kSubDim + x);
    return m;
}

inline constexpr std::uint64_t kCryoWallX34 = cryo_rect_mask(3, 4, 0, 7);
inline constexpr std::uint64_t kCryoWallY34 = cryo_rect_mask(0, 7, 3, 4);
inline constexpr std::uint64_t kCryoEdgeY0 = cryo_rect_mask(0, 7, 0, 0);
inline constexpr std::uint64_t kCryoEdgeY7 = cryo_rect_mask(0, 7, 7, 7);
inline constexpr std::uint64_t kCryoEdgeX0 = cryo_rect_mask(0, 0, 0, 7);
inline constexpr std::uint64_t kCryoEdgeX7 = cryo_rect_mask(7, 7, 0, 7);
inline constexpr std::uint64_t kCryoBandX01 = cryo_rect_mask(0, 1, 0, 7);
inline constexpr std::uint64_t kCryoBandX67 = cryo_rect_mask(6, 7, 0, 7);
inline constexpr std::uint64_t kCryoBandY01 = cryo_rect_mask(0, 7, 0, 1);
inline constexpr std::uint64_t kCryoBandY67 = cryo_rect_mask(0, 7, 6, 7);
inline constexpr std::uint64_t kCryoPostsY0 = 0x0000000000000099ull;
inline constexpr std::uint64_t kCryoPostsY7 = 0x9900000000000000ull;
inline constexpr std::uint64_t kCryoPostsX0 = 0x0100000101000001ull;
inline constexpr std::uint64_t kCryoPostsX7 = 0x8000008080000080ull;
inline constexpr std::uint64_t kCryoConduit2x2 = cryo_rect_mask(3, 4, 3, 4);
inline constexpr std::uint64_t kCryoSlitVentY = 0x0000005555000000ull;

struct CryoMats {
    CellType concrete;
    CellType dirty_concrete;
    CellType painted_concrete;
    CellType slab_tan;
    CellType plaster;
    CellType brick;
    CellType glass;
    CellType rust;
    CellType tin;
    CellType water;
    CellType acid;
    CellType toxic_gas;
    CellType tread;
    CellType pipe_metal;
    CellType white_tile;
    CellType ceramic_tile;
    CellType rubber;
    CellType rubber_floor;
    CellType asphalt;
    CellType terrazzo;
    CellType rubble;
};

const CryoMats& cryo_mats() {
    static const CryoMats m{
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("painted_concrete"),
        material_row("slab_tan"),
        material_row("plaster"),
        material_row("brick"),
        material_row("glass"),
        material_row("rust"),
        material_row("tin"),
        material_row("water"),
        material_row("acid"),
        material_row("toxic_gas"),
        material_row("tread"),
        material_row("pipe_metal"),
        material_row("white_ceramic_tile"),
        material_row("ceramic_tile"),
        material_row("rubber"),
        material_row("rubber_floor"),
        material_row("asphalt"),
        material_row("terrazzo"),
        material_row("rubble"),
    };
    return m;
}

inline int cryo_abs(int v) { return v < 0 ? -v : v; }

inline std::uint8_t cryo_w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline bool cryo_in_rect(int x, int y, const CryoRect& r) {
    return (x >= r.x0) && (x <= r.x1) && (y >= r.y0) && (y <= r.y1);
}

inline bool cryo_in_rect_pad(int x, int y, const CryoRect& r, int pad) {
    return (x >= r.x0 - pad) && (x <= r.x1 + pad) && (y >= r.y0 - pad) &&
           (y <= r.y1 + pad);
}

inline SubMask cryo_wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = (axis == 0) ? kCryoWallX34 : kCryoWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

inline bool cryo_in_lift_vestibule(int x, int y, int z) {
    if (!((z >= 3 && z <= 7) || (z >= 9 && z <= 13))) return false;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int dx = cryo_abs(wrap_delta(static_cast<int>(hx8), x, kCryoDim));
        const int dy = cryo_abs(wrap_delta(static_cast<int>(hy8), y, kCryoDim));
        if (dx <= 6 && dy <= 6) return true;
    }
    return false;
}

inline bool cryo_in_diag_vista(int x, int y, int z) {
    if (!((z >= 3 && z <= 7) || (z >= 9 && z <= 13))) return false;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);
        const int sx = (kCryoAtriumCx > hx) ? 1 : -1;
        const int sy = (kCryoAtriumCy > hy) ? 1 : -1;
        const int ox = (x - hx) * sx;
        const int oy = (y - hy) * sy;
        if (ox >= 6 && ox <= 15 && oy >= 6 && oy <= 15 &&
            cryo_abs(ox - oy) <= 2)
            return true;
    }
    return false;
}

inline bool cryo_in_atrium_open(int x, int y, int z) {
    if (z < 3 || z >= kCryoCapLoZ) return false;
    return cryo_in_rect(x, y, kCryoAtrium);
}

inline bool cryo_in_ring_corridor(int x, int y, int z) {
    const bool t1 = (z >= 3 && z <= 7);
    const bool t2 = (z >= 9 && z <= 13);
    if (!t1 && !t2) return false;

    const int dx16 = cryo_abs(wrap_delta(16, x, kCryoDim));
    const int dx80 = cryo_abs(wrap_delta(80, x, kCryoDim));
    const int dy16 = cryo_abs(wrap_delta(16, y, kCryoDim));
    const int dy80 = cryo_abs(wrap_delta(80, y, kCryoDim));
    if (dx16 <= 2 || dx80 <= 2 || dy16 <= 2 || dy80 <= 2) return true;

    const int dx48 = cryo_abs(wrap_delta(kCryoAtriumCx, x, kCryoDim));
    const int dy48 = cryo_abs(wrap_delta(kCryoAtriumCy, y, kCryoDim));
    if (t1 && (dx48 <= 2 || dy48 <= 2)) return true;
    if (t2 && dx48 <= 2 && y >= 14 && y <= 82) return true;
    if (t2 && dy48 <= 2 && x >= 14 && x <= 82) return true;

    const int dx112 = cryo_abs(wrap_delta(kCryoPlantCx, x, kCryoDim));
    const int dy112 = cryo_abs(wrap_delta(kCryoPlantCy, y, kCryoDim));
    if (t1 && (dx112 <= 2 || dy112 <= 2)) return true;

    if (t1 && x >= 80 && x <= 99 && y >= 62 && y <= 64) return true;

    return false;
}

inline bool cryo_in_wing_interior(int x, int y, int z) {
    if (z < 3 || z > 7) return false;
    for (const CryoRect& r : kCryoWings)
        if (cryo_in_rect(x, y, r)) return true;
    return false;
}

inline bool cryo_in_deep_hall_interior(int x, int y, int z) {
    if (z < 3 || z > 7) return false;
    for (const CryoRect& r : kCryoDeepHalls)
        if (cryo_in_rect(x, y, r)) return true;
    return false;
}

inline bool cryo_in_plant_interior(int x, int y, int z) {
    if (z < 3 || z > 7) return false;
    for (const CryoRect& r : kCryoPlantRooms)
        if (cryo_in_rect(x, y, r)) return true;
    return false;
}

inline bool cryo_in_s1_interior(int x, int y, int z) {
    if (z < kCryoTier2WalkZ || z > 12) return false;
    return cryo_in_rect(x, y, kCryoS1Stash);
}

inline bool cryo_in_s1_bypass(int x, int y, int z) {
    if (z < kCryoTier2WalkZ || z > 11) return false;
    return cryo_in_rect(x, y, kCryoS1Bypass) ||
           cryo_in_rect(x, y, kCryoWestGallery) ||
           cryo_in_rect(x, y, kCryoEastGallery);
}

inline bool cryo_in_s2_interior(int x, int y, int z) {
    if (z < 3 || z > 7) return false;
    return cryo_in_rect(x, y, kCryoS2Vault);
}

inline bool cryo_in_s3_niche(int x, int y, int z) {
    if (z < 3 || z > 7) return false;
    for (const CryoRect& c : kCryoS3Cabinets)
        if (cryo_in_rect_pad(x, y, c, 2)) return true;
    return false;
}

inline bool cryo_is_open(int x, int y, int z) {
    if (z <= 2 || z >= kCryoCapLoZ) return false;
    if (cryo_in_atrium_open(x, y, z)) return true;
    if (cryo_in_lift_vestibule(x, y, z)) return true;
    if (cryo_in_diag_vista(x, y, z)) return true;
    if (cryo_in_ring_corridor(x, y, z)) return true;
    if (cryo_in_wing_interior(x, y, z)) return true;
    if (cryo_in_deep_hall_interior(x, y, z)) return true;
    if (cryo_in_plant_interior(x, y, z)) return true;
    if (cryo_in_s1_interior(x, y, z)) return true;
    if (cryo_in_s1_bypass(x, y, z)) return true;
    if (cryo_in_s2_interior(x, y, z)) return true;
    if (cryo_in_s3_niche(x, y, z)) return true;
    return false;
}

inline bool cryo_in_any_tank(int x, int y) {
    for (const CryoRect& t : kCryoTanks)
        if (cryo_in_rect(x, y, t)) return true;
    return false;
}

inline constexpr CryoRect kCryoDeepVats[2] = {
    {111, 47, 113, 49},
    {47, 111, 49, 113},
};

inline bool cryo_in_deep_vat_pad(int x, int y) {
    for (const CryoRect& v : kCryoDeepVats)
        if (cryo_in_rect_pad(x, y, v, 1)) return true;
    return false;
}

inline bool cryo_in_drain_gutter(int x, int y) {
    if (!cryo_in_rect(x, y, {35, 35, 61, 61})) return false;
    if (cryo_in_any_tank(x, y)) return false;
    const bool ns = (x == 46 || x == 50) && (y >= 36 && y <= 60);
    const bool ew = (y == 46 || y == 50) && (x >= 36 && x <= 60);
    return ns || ew;
}

inline bool cryo_in_s2_trough(int x, int y) {
    return (x >= 95 && x <= 100 && y >= 62 && y <= 64);
}

inline bool cryo_in_tier2_ring(int x, int y) {
    if (!cryo_in_rect(x, y, kCryoAtrium)) return false;
    return (x <= 33 || x >= 63 || y <= 33 || y >= 63);
}

inline bool cryo_in_tier2_diag_bridge(int x, int y) {
    const int dx = x - kCryoAtriumCx;
    const int dy = y - kCryoAtriumCy;
    const int ax = cryo_abs(dx);
    const int ay = cryo_abs(dy);
    if (ax < 3 || ax > 15 || ay < 3 || ay > 15) return false;
    return cryo_abs(ax - ay) <= 1;
}

inline bool cryo_in_tier2_landing(int x, int y) {
    if (cryo_in_rect(x, y, {44, 34, 45, 35})) return true;
    if (cryo_in_rect(x, y, {51, 61, 52, 62})) return true;
    if (cryo_in_rect(x, y, {34, 44, 35, 45})) return true;
    if (cryo_in_rect(x, y, {61, 51, 62, 52})) return true;
    if (cryo_in_rect(x, y, {49, 34, 50, 36})) return true;
    if (cryo_in_rect(x, y, {34, 49, 36, 50})) return true;
    return false;
}

inline bool cryo_in_tier2_deck(int x, int y) {
    return cryo_in_tier2_ring(x, y) || cryo_in_rect(x, y, kCryoBshuDeck) ||
           cryo_in_tier2_diag_bridge(x, y) || cryo_in_tier2_landing(x, y);
}

inline bool cryo_in_tier3_deck(int x, int y) {
    if (!cryo_in_rect(x, y, {32, 32, 64, 64})) return false;
    const bool ring = (x <= 34 || x >= 62 || y <= 34 || y >= 62);
    const bool crossNs = (x >= 47 && x <= 49);
    const bool crossEw = (y >= 47 && y <= 49);
    const bool landA = cryo_in_rect(x, y, {59, 35, 61, 36});
    const bool landB = cryo_in_rect(x, y, {35, 59, 36, 61});
    const bool balcNw = cryo_in_rect(x, y, {42, 43, 46, 46});
    const bool balcNe = cryo_in_rect(x, y, {50, 43, 54, 46});
    const bool balcSw = cryo_in_rect(x, y, {42, 50, 46, 53});
    const bool balcSe = cryo_in_rect(x, y, {50, 50, 54, 53});
    return ring || crossNs || crossEw || landA || landB || balcNw || balcNe ||
           balcSw || balcSe;
}

void cryo_stamp_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                     int walkZ, std::uint64_t edgeBits,
                     std::uint64_t postBits) {
    const CryoMats& m = cryo_mats();
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, m.rust);
    put_bits(g, sm, x, y, walkZ, 1, postBits, m.rust);
    put_bits(g, sm, x, y, walkZ, 2, postBits, m.pipe_metal);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, m.tin);
}

void cryo_stamp_shell_and_floors(MacroGrid& g, SubField<CellType>& sm) {
    const CryoMats& m = cryo_mats();

    for (int y = 0; y < kCryoDim; ++y) {
        for (int x = 0; x < kCryoDim; ++x) {
            const bool acidSafe = cryo_in_any_tank(x, y) ||
                                  cryo_in_drain_gutter(x, y) ||
                                  cryo_in_s2_trough(x, y) ||
                                  cryo_in_deep_vat_pad(x, y);
            put_cell(g, sm, x, y, 0, acidSafe ? m.asphalt : m.concrete);
            put_cell(g, sm, x, y, 1, acidSafe ? m.asphalt : m.concrete);

            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kCryoAllBits,
                         acidSafe ? m.asphalt : m.concrete);

            CellType topMat = m.dirty_concrete;
            if (acidSafe) {
                topMat = m.rubber;
            } else if (cryo_in_rect(x, y, kCryoAtrium)) {
                const bool centerPath =
                    ((x >= 47 && x <= 49) || (y >= 47 && y <= 49));
                const bool centerAxis =
                    ((x == 48 && (y <= 45 || y >= 51)) ||
                     (y == 48 && (x <= 45 || x >= 51))) &&
                    ((x + y) & 1) == 0;
                const bool grid = ((x & 7) == 0) || ((y & 7) == 0);
                topMat = centerAxis
                    ? m.terrazzo
                    : (centerPath ? m.tread
                                  : (grid ? m.slab_tan : m.rubber_floor));
            } else if (cryo_in_lift_vestibule(x, y, 3)) {
                topMat = m.terrazzo;
            } else if (cryo_in_deep_hall_interior(x, y, 3) ||
                       cryo_in_wing_interior(x, y, 3)) {
                topMat = m.white_tile;
            } else if (cryo_in_plant_interior(x, y, 3)) {
                topMat = (y >= 114 && x <= 110) ? m.ceramic_tile : m.rubber_floor;
            } else if (cryo_in_s2_interior(x, y, 3)) {
                topMat = m.slab_tan;
            }
            put_bits(g, sm, x, y, 2, 7, kCryoAllBits, topMat);
        }
    }

    for (int z = 3; z < kCryoCapLoZ; ++z) {
        for (int y = 0; y < kCryoDim; ++y) {
            for (int x = 0; x < kCryoDim; ++x) {
                if (cryo_is_open(x, y, z)) continue;
                bool touches = false;
                if (cryo_is_open(x, y, z - 1) || cryo_is_open(x, y, z + 1) ||
                    cryo_is_open(wrap_macro(x + 1), y, z) ||
                    cryo_is_open(wrap_macro(x - 1), y, z) ||
                    cryo_is_open(x, wrap_macro(y + 1), z) ||
                    cryo_is_open(x, wrap_macro(y - 1), z))
                    touches = true;
                if (!touches && z > 8 && z < kCryoCapLoZ - 1) continue;
                CellType mat = m.concrete;
                const bool ribCol = (((x - kCryoAtriumCx) & 3) == 0) &&
                                    (((y - kCryoAtriumCy) & 3) == 0);
                const bool wallStripe =
                    (((x - kCryoAtriumCx) & 3) == 0) ||
                    (((y - kCryoAtriumCy) & 3) == 0);
                if (z == 8) {
                    mat = m.painted_concrete;
                } else if (touches) {
                    if (z == 3) mat = wallStripe ? m.tin : m.dirty_concrete;
                    else if (z == 4 || z == 10) mat = m.painted_concrete;
                    else if (z == 5 || z == 11)
                        mat = wallStripe ? m.slab_tan : m.concrete;
                    else if (z == 6 || z == 12 || z == 16) mat = m.tin;
                    else if (z == 7 || z == 13 || z == 17)
                        mat = ribCol ? m.pipe_metal : m.dirty_concrete;
                    else mat = m.dirty_concrete;
                }
                put_cell(g, sm, x, y, z, mat);
                if (z == 8 && cryo_is_open(x, y, 9))
                    put_bits(g, sm, x, y, 8, 7, kCryoAllBits, m.tread);
            }
        }
    }

    for (int z = 3; z < kCryoCapLoZ; ++z) {
        for (int c = kCryoAtrium.x0 + 2; c <= kCryoAtrium.x1 - 2; c += 4) {
            if (cryo_abs(c - kCryoAtriumCx) <= 2) continue;
            const CellType ribMat =
                (z == 3 || z == 8 || z == 14) ? m.tin : m.pipe_metal;
            for (int wz = 0; wz < kSubDim; ++wz) {
                if (cryo_is_open(c, kCryoAtrium.y0, z) &&
                    !cryo_is_open(c, kCryoAtrium.y0 - 1, z))
                    put_bits(g, sm, c, kCryoAtrium.y0, z, wz, kCryoEdgeY0,
                             ribMat);
                if (cryo_is_open(c, kCryoAtrium.y1, z) &&
                    !cryo_is_open(c, kCryoAtrium.y1 + 1, z))
                    put_bits(g, sm, c, kCryoAtrium.y1, z, wz, kCryoEdgeY7,
                             ribMat);
                if (cryo_is_open(kCryoAtrium.x0, c, z) &&
                    !cryo_is_open(kCryoAtrium.x0 - 1, c, z))
                    put_bits(g, sm, kCryoAtrium.x0, c, z, wz, kCryoEdgeX0,
                             ribMat);
                if (cryo_is_open(kCryoAtrium.x1, c, z) &&
                    !cryo_is_open(kCryoAtrium.x1 + 1, c, z))
                    put_bits(g, sm, kCryoAtrium.x1, c, z, wz, kCryoEdgeX7,
                             ribMat);
            }
        }
    }

    for (int z = kCryoCapLoZ; z <= kCryoCapHiZ; ++z) {
        for (int y = 0; y < kCryoDim; ++y)
            for (int x = 0; x < kCryoDim; ++x) {
                const bool rib =
                    (z == kCryoCapLoZ) && cryo_in_rect(x, y, kCryoAtrium) &&
                    (((x - kCryoAtriumCx) & 3) == 0 ||
                     ((y - kCryoAtriumCy) & 3) == 0);
                put_cell(g, sm, x, y, z, rib ? m.tin : m.concrete);
            }
    }
    for (int y = kCryoAtrium.y0 + 1; y <= kCryoAtrium.y1 - 1; ++y) {
        for (int x = kCryoAtrium.x0 + 1; x <= kCryoAtrium.x1 - 1; ++x) {
            const bool girder =
                (((x - kCryoAtriumCx) & 7) == 0) ||
                (((y - kCryoAtriumCy) & 7) == 0);
            if (!girder) continue;
            put_bits(g, sm, x, y, kCryoCapLoZ - 1, 6, kCryoAllBits, m.rust);
            put_bits(g, sm, x, y, kCryoCapLoZ - 1, 7, kCryoAllBits, m.tin);
        }
    }
}

void cryo_stamp_vestibule_architecture(MacroGrid& g, SubField<CellType>& sm) {
    const CryoMats& m = cryo_mats();

    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int hx = static_cast<int>(hx8);
        const int hy = static_cast<int>(hy8);
        const int sx = (kCryoAtriumCx > hx) ? 1 : -1;
        const int sy = (kCryoAtriumCy > hy) ? 1 : -1;

        for (int cdy : {-5, 5}) {
            for (int cdx : {-5, 5}) {
                if ((cdx * sx > 0) && (cdy * sy > 0)) continue;
                for (int z = 3; z <= 7; ++z)
                    put_cell(g, sm, hx + cdx, hy + cdy, z,
                             (z == 3 || z == 7) ? m.tin : m.painted_concrete);
                for (int z = 9; z <= 13; ++z)
                    put_cell(g, sm, hx + cdx, hy + cdy, z,
                             (z == 9 || z == 13) ? m.tin : m.painted_concrete);
            }
        }

        for (int s = -2; s <= 2; ++s) {
            if (cryo_abs(s) <= 1) continue;
            const int vx = hx + (13 + (s > 0 ? 1 : 0)) * sx;
            const int vy = hy + (13 + (s < 0 ? 1 : 0)) * sy;
            put_cell(g, sm, vx, vy, 3, m.painted_concrete);
            put_cell(g, sm, vx, vy, 4, m.painted_concrete);
            put_cell(g, sm, vx, vy, 5, m.glass);
            put_cell(g, sm, vx, vy, 6, m.glass);
            put_cell(g, sm, vx, vy, 7, m.tin);
            put_cell(g, sm, vx, vy, 8, m.tin);
            put_cell(g, sm, vx, vy, 9, m.painted_concrete);
            put_cell(g, sm, vx, vy, 10, m.painted_concrete);
            put_cell(g, sm, vx, vy, 11, m.glass);
            put_cell(g, sm, vx, vy, 12, m.glass);
            put_cell(g, sm, vx, vy, 13, m.tin);
        }
        for (int s = -1; s <= 1; ++s) {
            const int ax = hx + (11 + (s > 0 ? 1 : 0)) * sx;
            const int ay = hy + (11 + (s < 0 ? 1 : 0)) * sy;
            for (int wz = 5; wz < kSubDim; ++wz) {
                put_bits(g, sm, ax, ay, 7, wz, kCryoAllBits, m.tin);
                put_bits(g, sm, ax, ay, 13, wz, kCryoAllBits, m.tin);
            }
            if (s == 0) {
                put_bits(g, sm, ax, ay, 7, 4, kCryoConduit2x2, m.pipe_metal);
                put_bits(g, sm, ax, ay, 13, 4, kCryoConduit2x2, m.pipe_metal);
            }
        }
        for (int p : {-3, 3}) {
            for (int z = 3; z <= 7; ++z) {
                const CellType pm =
                    (z == 3 || z == 7) ? m.tin : m.painted_concrete;
                put_bits(g, sm, hx - 6 * sx, hy + p * sy, z, 0, kCryoAllBits, pm);
                put_bits(g, sm, hx + p * sx, hy - 6 * sy, z, 0, kCryoAllBits, pm);
            }
        }
    }
}

void cryo_stamp_drain_underpass(MacroGrid& g, SubField<CellType>& sm) {
    const CryoMats& m = cryo_mats();

    auto stamp_low_bridge = [&](int x0, int y0, int x1, int y1) {
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                for (int wz = 0; wz < 6; ++wz)
                    put_bits(g, sm, x, y, 5, wz, kCryoAllBits, m.concrete);
                put_bits(g, sm, x, y, 5, 6, kCryoAllBits, m.rust);
                put_bits(g, sm, x, y, 5, 7, kCryoAllBits, m.tread);
            }
        }
    };

    stamp_low_bridge(46, 30, 50, 33);
    stamp_low_bridge(46, 63, 50, 66);
    stamp_low_bridge(30, 46, 33, 50);
    stamp_low_bridge(63, 46, 66, 50);

    for (int y = 36; y <= 60; ++y) {
        if (y >= 46 && y <= 50) continue;
        for (int x : {46, 50}) {
            std::uint64_t rim = kCryoEdgeX0 | kCryoEdgeX7;
            if (y == 36 || y == 51) rim |= kCryoEdgeY0;
            if (y == 45 || y == 60) rim |= kCryoEdgeY7;
            put_bits(g, sm, x, y, 3, 0, rim, m.rubber);
        }
    }
    for (int x = 36; x <= 60; ++x) {
        if (x >= 46 && x <= 50) continue;
        for (int y : {46, 50}) {
            std::uint64_t rim = kCryoEdgeY0 | kCryoEdgeY7;
            if (x == 36 || x == 51) rim |= kCryoEdgeX0;
            if (x == 45 || x == 60) rim |= kCryoEdgeX7;
            put_bits(g, sm, x, y, 3, 0, rim, m.rubber);
        }
    }
    for (int x = 95; x <= 99; ++x) {
        for (int wz = 0; wz <= 1; ++wz) {
            put_bits(g, sm, x, 62, 3, wz, kCryoEdgeY7, m.rubber);
            put_bits(g, sm, x, 64, 3, wz, kCryoEdgeY0, m.rubber);
        }
    }
    for (int wz = 0; wz <= 1; ++wz) {
        put_bits(g, sm, 95, 63, 3, wz, kCryoEdgeX7, m.rubber);
        put_bits(g, sm, 99, 63, 3, wz, kCryoEdgeX0, m.rubber);
    }
}

void cryo_stamp_tanks(MacroGrid& g, SubField<CellType>& sm) {
    const CryoMats& m = cryo_mats();

    for (int i = 0; i < 4; ++i) {
        const CryoRect& t = kCryoTanks[i];
        for (int y = t.y0; y <= t.y1; ++y) {
            for (int x = t.x0; x <= t.x1; ++x) {
                const bool corner =
                    ((x == t.x0 || x == t.x1) && (y == t.y0 || y == t.y1));
                const bool border =
                    (x == t.x0 || x == t.x1 || y == t.y0 || y == t.y1);

                if (corner) {
                    for (int z = 3; z <= 6; ++z) {
                        put_cell(g, sm, x, y, z, m.asphalt);
                        if (z == 3) {
                            put_bits(g, sm, x, y, z, 0, kCryoAllBits, m.rubber);
                            put_bits(g, sm, x, y, z, 1, kCryoAllBits, m.rubber);
                        } else if (z == 5) {
                            put_bits(g, sm, x, y, z, 0, kCryoAllBits, m.rubber);
                        }
                    }
                } else if (border) {
                    const std::uint64_t pane =
                        (x == t.x0) ? kCryoBandX67
                                    : ((x == t.x1)
                                           ? kCryoBandX01
                                           : ((y == t.y0) ? kCryoBandY67
                                                          : kCryoBandY01));
                    const std::uint64_t rib =
                        (x == t.x0) ? kCryoEdgeX0
                                    : ((x == t.x1)
                                           ? kCryoEdgeX7
                                           : ((y == t.y0) ? kCryoEdgeY0
                                                          : kCryoEdgeY7));
                    for (int z = 3; z <= 6; ++z) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool hoop = (z == 3 && wz <= 1) ||
                                              (z == 5 && wz == 0) ||
                                              (z == 6 && wz == 7);
                            put_bits(g, sm, x, y, z, wz, pane,
                                     hoop ? m.rubber : m.glass);
                        }
                    }
                    put_bits(g, sm, x, y, 3, 0, rib, m.rubber);
                    put_bits(g, sm, x, y, 3, 1, rib, m.asphalt);
                    put_bits(g, sm, x, y, 6, 7, rib, m.rubber);
                }

                if (border) {
                    put_cell(g, sm, x, y, 7, m.asphalt);
                } else {
                    put_bits(g, sm, x, y, 7, 0, kCryoAllBits, m.glass);
                    put_bits(g, sm, x, y, 7, 1, kCryoAllBits, m.glass);
                }

                if (corner) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, 8, wz, kCryoConduit2x2,
                                 m.pipe_metal);
                }
            }
        }
    }

    auto stamp_cover_bar = [&](int x0, int y0, int x1, int y1) {
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                for (int wz = 0; wz <= 3; ++wz)
                    put_bits(g, sm, x, y, 3, wz, kCryoAllBits,
                             wz == 3 ? m.tin : m.painted_concrete);
                put_bits(g, sm, x, y, 3, 4, kCryoConduit2x2, m.pipe_metal);
            }
        }
    };
    stamp_cover_bar(44, 41, 45, 41);
    stamp_cover_bar(51, 41, 52, 41);
    stamp_cover_bar(44, 55, 45, 55);
    stamp_cover_bar(51, 55, 52, 55);
    stamp_cover_bar(41, 44, 41, 45);
    stamp_cover_bar(41, 51, 41, 52);
    stamp_cover_bar(55, 44, 55, 45);
    stamp_cover_bar(55, 51, 55, 52);
}

void cryo_stamp_bulkheads_and_halls(MacroGrid& g, SubField<CellType>& sm) {
    const CryoMats& m = cryo_mats();

    auto stamp_box_walls = [&](const CryoRect& r, CellType wallMat, int zLo,
                               int zHi, auto isDoor) {
        for (int y = r.y0 - 1; y <= r.y1 + 1; ++y) {
            for (int x = r.x0 - 1; x <= r.x1 + 1; ++x) {
                if (cryo_in_rect(x, y, r)) continue;
                const bool door = isDoor(x, y);
                for (int z = zLo; z <= zHi; ++z) {
                    if (door && (z == zLo || z == zLo + 1)) continue;
                    put_cell(g, sm, x, y, z,
                             (z == zHi) ? m.tin : wallMat);
                }
            }
        }
    };

    stamp_box_walls(kCryoWings[0], m.painted_concrete, 3, 7, [](int x, int y) {
        return (x == 48 && (y == 23 || y == 29));
    });
    stamp_box_walls(kCryoWings[1], m.painted_concrete, 3, 7, [](int x, int y) {
        return (x == 48 && (y == 67 || y == 73));
    });
    stamp_box_walls(kCryoWings[2], m.painted_concrete, 3, 7, [](int x, int y) {
        return (y == 48 && (x == 23 || x == 29));
    });
    stamp_box_walls(kCryoWings[3], m.painted_concrete, 3, 7, [](int x, int y) {
        return (y == 48 && (x == 67 || x == 73));
    });

    stamp_box_walls(kCryoDeepHalls[0], m.slab_tan, 3, 7, [](int x, int y) {
        return (x == 103 && y == 48) || (x == 112 && y == 39);
    });
    stamp_box_walls(kCryoDeepHalls[1], m.slab_tan, 3, 7, [](int x, int y) {
        return (x == 48 && y == 103) || (x == 39 && y == 112);
    });

    for (int hi = 0; hi < 2; ++hi) {
        const CryoRect& h = kCryoDeepHalls[hi];
        const int cx = (h.x0 + h.x1) / 2;
        const int cy = (h.y0 + h.y1) / 2;
        for (int d : {-4, 4}) {
            for (int k : {-4, 4}) {
                put_cell(g, sm, cx + d, cy + k, 3, m.tin);
                for (int z = 4; z <= 5; ++z) {
                    put_cell(g, sm, cx + d, cy + k, z, m.glass);
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, cx + d, cy + k, z, wz, kCryoConduit2x2,
                                 m.pipe_metal);
                }
                put_cell(g, sm, cx + d, cy + k, 6, m.glass);
                put_cell(g, sm, cx + d, cy + k, 7, m.tin);
            }
        }
        const CryoRect& dv = kCryoDeepVats[hi];
        for (int x = dv.x0 - 1; x <= dv.x1 + 1; ++x) {
            for (int wz = 0; wz <= 1; ++wz) {
                put_bits(g, sm, x, dv.y0 - 1, 3, wz, kCryoEdgeY0, m.rubber);
                put_bits(g, sm, x, dv.y1 + 1, 3, wz, kCryoEdgeY7, m.rubber);
            }
        }
        for (int y = dv.y0 - 1; y <= dv.y1 + 1; ++y) {
            for (int wz = 0; wz <= 1; ++wz) {
                put_bits(g, sm, dv.x0 - 1, y, 3, wz, kCryoEdgeX0, m.rubber);
                put_bits(g, sm, dv.x1 + 1, y, 3, wz, kCryoEdgeX7, m.rubber);
            }
        }
        for (int y = dv.y0; y <= dv.y1; ++y) {
            for (int x = dv.x0; x <= dv.x1; ++x) {
                const bool corner =
                    ((x == dv.x0 || x == dv.x1) && (y == dv.y0 || y == dv.y1));
                const bool border =
                    (x == dv.x0 || x == dv.x1 || y == dv.y0 || y == dv.y1);
                if (corner) {
                    for (int z = 3; z <= 5; ++z) {
                        put_cell(g, sm, x, y, z, m.asphalt);
                        if (z == 3) {
                            put_bits(g, sm, x, y, z, 0, kCryoAllBits, m.rubber);
                        }
                    }
                    put_cell(g, sm, x, y, 6, m.asphalt);
                } else if (border) {
                    const std::uint64_t pane =
                        (x == dv.x0) ? kCryoBandX67
                                     : ((x == dv.x1)
                                            ? kCryoBandX01
                                            : ((y == dv.y0) ? kCryoBandY67
                                                            : kCryoBandY01));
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
                    put_bits(g, sm, x, y, 6, 0, kCryoAllBits, m.glass);
                    put_bits(g, sm, x, y, 6, 1, kCryoAllBits, m.glass);
                }
            }
        }
    }

    for (int px : {46, 51}) {
        put_cell(g, sm, px, 105, 3, m.tin);
        put_cell(g, sm, px, 105, 4, m.glass);
        put_cell(g, sm, px, 105, 5, m.glass);
        for (int wz = 0; wz < kSubDim; ++wz) {
            put_bits(g, sm, px, 105, 4, wz, kCryoConduit2x2, m.pipe_metal);
            put_bits(g, sm, px, 105, 5, wz, kCryoConduit2x2, m.pipe_metal);
        }
        put_cell(g, sm, px, 105, 6, m.tin);
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, px, 105, 7, wz, kCryoConduit2x2, m.pipe_metal);
        for (int wy = 104; wy <= 105; ++wy) {
            put_bits(g, sm, px, wy, 7, 5, kCryoWallX34, m.pipe_metal);
            put_bits(g, sm, px, wy, 7, 6, kCryoWallX34, m.pipe_metal);
        }
    }
    for (int x = 42; x <= 55; ++x) {
        put_bits(g, sm, x, 104, 6, 4, kCryoEdgeY0, m.pipe_metal);
        put_bits(g, sm, x, 104, 6, 5, kCryoEdgeY0, m.tin);
        put_bits(g, sm, x, 104, 5, 3, kCryoEdgeY0, m.rust);
    }

    stamp_box_walls(kCryoPlantRooms[0], m.painted_concrete, 3, 7,
                    [](int x, int y) { return x == 110 && y == 105; });
    stamp_box_walls(kCryoPlantRooms[1], m.painted_concrete, 3, 7,
                    [](int x, int y) { return x == 114 && y == 105; });
    stamp_box_walls(kCryoPlantRooms[2], m.painted_concrete, 3, 7,
                    [](int x, int y) { return x == 110 && y == 119; });
    stamp_box_walls(kCryoPlantRooms[3], m.slab_tan, 3, 7,
                    [](int x, int y) { return x == 114 && y == 119; });
}

void cryo_stamp_decks_and_bridges(MacroGrid& g, SubField<CellType>& sm) {
    const CryoMats& m = cryo_mats();

    for (int y = kCryoAtrium.y0; y <= kCryoAtrium.y1; ++y) {
        for (int x = kCryoAtrium.x0; x <= kCryoAtrium.x1; ++x) {
            if (cryo_in_tier2_deck(x, y)) {
                const bool diag = cryo_in_tier2_diag_bridge(x, y) &&
                                  !cryo_in_tier2_ring(x, y) &&
                                  !cryo_in_rect(x, y, kCryoBshuDeck);
                if (diag) {
                    put_bits(g, sm, x, y, 8, 6, kCryoAllBits, m.rust);
                    put_bits(g, sm, x, y, 8, 7, kCryoAllBits, m.tread);
                } else {
                    for (int wz = 0; wz < 7; ++wz)
                        put_bits(g, sm, x, y, 8, wz, kCryoAllBits,
                                 m.painted_concrete);
                    put_bits(g, sm, x, y, 8, 7, kCryoAllBits,
                             cryo_in_rect(x, y, kCryoBshuDeck) ? m.rubber_floor
                                                               : m.tread);
                    if (cryo_in_rect(x, y, kCryoBshuDeck)) {
                        const bool bshuRim =
                            (x == kCryoBshuDeck.x0 || x == kCryoBshuDeck.x1 ||
                             y == kCryoBshuDeck.y0 || y == kCryoBshuDeck.y1);
                        if (bshuRim)
                            put_bits(g, sm, x, y, 8, 5, kCryoAllBits, m.tin);
                    }
                }
            }
            if (cryo_in_tier3_deck(x, y)) {
                for (int wz = 5; wz < 7; ++wz)
                    put_bits(g, sm, x, y, 14, wz, kCryoAllBits, m.rust);
                put_bits(g, sm, x, y, 14, 7, kCryoAllBits, m.tread);
            }
        }
    }

    for (int y = kCryoAtrium.y0; y <= kCryoAtrium.y1; ++y) {
        for (int x = kCryoAtrium.x0; x <= kCryoAtrium.x1; ++x) {
            if (cryo_in_tier2_deck(x, y) && !cryo_in_tier2_landing(x, y)) {
                const bool onRampEdge =
                    (x >= 43 && x <= 45 && y == 33) ||
                    (x >= 51 && x <= 53 && y == 63) ||
                    (y >= 43 && y <= 45 && x == 33) ||
                    (y >= 51 && y <= 53 && x == 63) ||
                    (x >= 49 && x <= 50 && y == 33) ||
                    (y >= 49 && y <= 50 && x == 33);
                if (!onRampEdge) {
                    if (y > kCryoAtrium.y0 && !cryo_in_tier2_deck(x, y - 1))
                        cryo_stamp_rail(g, sm, x, y, kCryoTier2WalkZ,
                                        kCryoEdgeY0, kCryoPostsY0);
                    if (y < kCryoAtrium.y1 && !cryo_in_tier2_deck(x, y + 1))
                        cryo_stamp_rail(g, sm, x, y, kCryoTier2WalkZ,
                                        kCryoEdgeY7, kCryoPostsY7);
                    if (x > kCryoAtrium.x0 && !cryo_in_tier2_deck(x - 1, y))
                        cryo_stamp_rail(g, sm, x, y, kCryoTier2WalkZ,
                                        kCryoEdgeX0, kCryoPostsX0);
                    if (x < kCryoAtrium.x1 && !cryo_in_tier2_deck(x + 1, y))
                        cryo_stamp_rail(g, sm, x, y, kCryoTier2WalkZ,
                                        kCryoEdgeX7, kCryoPostsX7);
                }
            }
            if (cryo_in_tier3_deck(x, y)) {
                const bool t3RampEdge =
                    (x >= 58 && x <= 62 && y == 34) ||
                    (y >= 58 && y <= 62 && x == 34) ||
                    (x == 62 && y >= 35 && y <= 36) ||
                    (y == 62 && x >= 35 && x <= 36);
                if (!t3RampEdge) {
                    if (y > 32 && !cryo_in_tier3_deck(x, y - 1))
                        cryo_stamp_rail(g, sm, x, y, kCryoTier3WalkZ,
                                        kCryoEdgeY0, kCryoPostsY0);
                    if (y < 64 && !cryo_in_tier3_deck(x, y + 1))
                        cryo_stamp_rail(g, sm, x, y, kCryoTier3WalkZ,
                                        kCryoEdgeY7, kCryoPostsY7);
                    if (x > 32 && !cryo_in_tier3_deck(x - 1, y))
                        cryo_stamp_rail(g, sm, x, y, kCryoTier3WalkZ,
                                        kCryoEdgeX0, kCryoPostsX0);
                    if (x < 64 && !cryo_in_tier3_deck(x + 1, y))
                        cryo_stamp_rail(g, sm, x, y, kCryoTier3WalkZ,
                                        kCryoEdgeX7, kCryoPostsX7);
                }
            }
        }
    }

    for (int side : {33, 63}) {
        for (int z = 3; z <= 18; ++z) {
            put_cell(g, sm, side, 33, z, (z & 3) == 0 ? m.tin : m.concrete);
            put_cell(g, sm, side, 63, z, (z & 3) == 0 ? m.tin : m.concrete);
        }
    }
}

void cryo_stamp_ramp(MacroGrid& g, SubField<CellType>& sm, int x0, int y0,
                     int dx, int dy, int len, int lowFloorZ, int highFloorZ) {
    const CryoMats& m = cryo_mats();
    const int h0 = lowFloorZ * kSubDim + (kSubDim - 1);
    const int h1 = highFloorZ * kSubDim + (kSubDim - 1);
    const int total = len * kSubDim;

    for (int i = 0; i < len; ++i) {
        for (int lane = 0; lane < 2; ++lane) {
            const int cx = x0 + dx * i + ((dy != 0) ? lane : 0);
            const int cy = y0 + dy * i + ((dx != 0) ? lane : 0);
            for (int step = 0; step < kSubDim; ++step) {
                const int s = i * kSubDim + step;
                const int topH = h0 + ((s + 1) * (h1 - h0)) / total;
                std::uint64_t sliceMask = 0ull;
                if (dx != 0) {
                    const int sx = (dx > 0) ? step : (kSubDim - 1 - step);
                    sliceMask = cryo_rect_mask(sx, sx, 0, kSubDim - 1);
                } else {
                    const int sy = (dy > 0) ? step : (kSubDim - 1 - step);
                    sliceMask = cryo_rect_mask(0, kSubDim - 1, sy, sy);
                }
                for (int h = topH - 2; h <= topH; ++h) {
                    if (h < 0) continue;
                    const CellType mat =
                        (h == topH) ? m.tread
                                    : ((h == topH - 1) ? m.rust : m.concrete);
                    put_bits(g, sm, cx, cy, h >> 3, h & 7, sliceMask, mat);
                }
            }
        }
    }
}

void cryo_stamp_all_ramps(MacroGrid& g, SubField<CellType>& sm) {
    cryo_stamp_ramp(g, sm, 36, 34, 1, 0, 8, 2, 8);
    cryo_stamp_ramp(g, sm, 60, 61, -1, 0, 8, 2, 8);
    cryo_stamp_ramp(g, sm, 34, 36, 0, 1, 8, 2, 8);
    cryo_stamp_ramp(g, sm, 61, 60, 0, -1, 8, 2, 8);

    cryo_stamp_ramp(g, sm, 51, 35, 1, 0, 8, 8, 14);
    cryo_stamp_ramp(g, sm, 35, 51, 0, 1, 8, 8, 14);
}

void cryo_stamp_secrets(MacroGrid& g, SubField<CellType>& sm) {
    const CryoMats& m = cryo_mats();

    const int s1WallY = kCryoS1Stash.y1 + 1;
    for (int x = kCryoS1Stash.x0 - 1; x <= kCryoS1Stash.x1 + 1; ++x) {
        for (int z = kCryoTier2WalkZ; z <= 12; ++z) {
            const bool plug = (x >= 36 && x <= 38 && z <= 11);
            if (!plug) {
                put_cell(g, sm, x, s1WallY, z,
                         z == 12 ? m.tin : m.painted_concrete);
                continue;
            }
            for (int wz = 0; wz < kSubDim; ++wz) {
                const bool eyeSlit = (x == 37 && z == 10 && (wz == 2 || wz == 3));
                const bool topVent = (x == 37 && z == 11 && (wz >= 4 && wz <= 5));
                if (topVent) {
                    put_bits(g, sm, x, s1WallY, z, wz, kCryoSlitVentY, m.tread);
                } else {
                    put_bits(g, sm, x, s1WallY, z, wz, kCryoWallY34,
                             eyeSlit ? m.glass : m.plaster);
                }
            }
        }
    }
    put_bits(g, sm, 37, s1WallY + 1, kCryoTier2WalkZ, 0, kCryoConduit2x2,
             m.rubble);
    for (int wz = 0; wz < 4; ++wz)
        put_bits(g, sm, 36, s1WallY + 1, kCryoTier2WalkZ, wz,
                 0x0000000000000303ull, m.pipe_metal);

    for (int bx : {kCryoS1Bypass.x0, kCryoS1Bypass.x1}) {
        for (int y = kCryoS1Bypass.y0; y <= kCryoS1Bypass.y1; ++y) {
            for (int z = kCryoTier2WalkZ; z <= 11; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    const bool slit = (y == kCryoS1Bypass.y0 && z == 10 &&
                                       (wz == 2 || wz == 3));
                    const bool vent = (y == kCryoS1Bypass.y0 && z == 11 &&
                                       (wz == 4 || wz == 5));
                    put_bits(g, sm, bx, y, z, wz, kCryoWallX34,
                             vent ? m.tread : (slit ? m.glass : m.plaster));
                }
            }
        }
    }
    put_bits(g, sm, kCryoS1Bypass.x0 - 1, kCryoS1Bypass.y1, kCryoTier2WalkZ, 0,
             kCryoConduit2x2, m.rubble);
    for (int wz = 0; wz < 4; ++wz)
        put_bits(g, sm, kCryoS1Bypass.x0 - 1, kCryoS1Bypass.y0, kCryoTier2WalkZ,
                 wz, 0x0000000000000303ull, m.pipe_metal);

    for (int y = kCryoS2Vault.y0 - 1; y <= kCryoS2Vault.y1 + 1; ++y) {
        for (int x = kCryoS2Vault.x0 - 1; x <= kCryoS2Vault.x1 + 1; ++x) {
            if (cryo_in_rect(x, y, kCryoS2Vault)) continue;
            const bool acidWall =
                (x == kCryoS2Vault.x0 - 1) && (y >= 62) && (y <= 64);
            for (int z = 3; z <= 7; ++z) {
                if (acidWall && (z == 3 || z == 4)) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kCryoWallX34, m.rust);
                } else if (acidWall && z == 5 && y == 63) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kCryoWallX34,
                                 (wz >= 1 && wz <= 3) ? m.glass : m.asphalt);
                } else {
                    put_cell(g, sm, x, y, z, z == 7 ? m.tin : m.asphalt);
                }
            }
        }
    }

    for (const CryoRect& c : kCryoS3Cabinets) {
        for (int y = c.y0; y <= c.y1; ++y) {
            for (int x = c.x0; x <= c.x1; ++x) {
                const bool border =
                    (x == c.x0 || x == c.x1 || y == c.y0 || y == c.y1);
                const bool corner =
                    ((x == c.x0 || x == c.x1) && (y == c.y0 || y == c.y1));
                if (corner) {
                    for (int z = 3; z <= 5; ++z)
                        put_cell(g, sm, x, y, z, m.tin);
                } else if (border) {
                    const std::uint64_t pane =
                        (x == c.x0) ? kCryoBandX67
                                    : ((x == c.x1)
                                           ? kCryoBandX01
                                           : ((y == c.y0) ? kCryoBandY67
                                                          : kCryoBandY01));
                    for (int z = 3; z <= 5; ++z)
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, x, y, z, wz, pane, m.glass);
                }
                put_cell(g, sm, x, y, 6, m.tin);
            }
        }
    }
}

void cryo_paint_stains(World& world, std::uint32_t salt) {
    const StainRGB grime = stain_of(cryo_mats().dirty_concrete, 52);
    std::vector<std::uint32_t> dirty;
    dirty.reserve(32);
    static constexpr int kPts[4][2] = {
        {48, 38}, {48, 58}, {38, 48}, {58, 48},
    };
    for (int i = 0; i < 4; ++i) {
        const vec3 origin{
            (static_cast<float>(kPts[i][0]) + 0.5f) * kCellSize,
            (static_cast<float>(kPts[i][1]) + 0.5f) * kCellSize,
            3.2f * kCellSize,
        };
        (void)stain_splat(world, origin, vec3{0.0f, 0.0f, -0.7f}, 3.4f, 10,
                          grime,
                          hash_u32(salt ^ static_cast<std::uint32_t>(i * 37)),
                          dirty);
    }
}

void cryo_clear_decl(std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
}

}

void cryo_vault_declare_rules(World& world, int, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().regime = kCryo_vaultGravity;
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
}

void cryo_vault_apply_rules(World& world, int number, std::uint32_t seed) {
    const CryoMats& m = cryo_mats();

    for (int i = 0; i < 4; ++i) {
        const CryoRect& t = kCryoTanks[i];
        const bool isGas = (i == 0 || i == 3);
        if (isGas) {
            for (int y = t.y0 + 1; y <= t.y1 - 1; ++y) {
                for (int x = t.x0 + 1; x <= t.x1 - 1; ++x) {
                    for (int sz = 2; sz <= 7; ++sz)
                        for (int sy = 0; sy < kSubDim; ++sy)
                            for (int sx = 0; sx < kSubDim; ++sx)
                                put_atom(world, x, y, 6, sx, sy, sz,
                                         m.toxic_gas);
                }
            }
        } else {
            for (int y = t.y0 + 1; y <= t.y1 - 1; ++y) {
                for (int x = t.x0 + 1; x <= t.x1 - 1; ++x) {
                    for (int z = 3; z <= 4; ++z) {
                        const int szHi = (z == 3) ? kSubDim : 6;
                        for (int sz = 0; sz < szHi; ++sz)
                            for (int sy = 0; sy < kSubDim; ++sy)
                                for (int sx = 0; sx < kSubDim; ++sx)
                                    put_atom(world, x, y, z, sx, sy, sz,
                                             m.acid);
                    }
                }
            }
        }
    }

    for (const CryoRect& dv : kCryoDeepVats) {
        const int cx = (dv.x0 + dv.x1) / 2;
        const int cy = (dv.y0 + dv.y1) / 2;
        for (int z = 3; z <= 4; ++z) {
            const int szHi = (z == 3) ? kSubDim : 6;
            for (int sz = 0; sz < szHi; ++sz)
                for (int sy = 0; sy < kSubDim; ++sy)
                    for (int sx = 0; sx < kSubDim; ++sx)
                        put_atom(world, cx, cy, z, sx, sy, sz, m.acid);
        }
    }

    for (int y = 36; y <= 60; ++y) {
        for (int x = 36; x <= 60; ++x) {
            if (!cryo_in_drain_gutter(x, y)) continue;
            for (int sy = 1; sy < 7; ++sy)
                for (int sx = 1; sx < 7; ++sx)
                    put_atom(world, x, y, 3, sx, sy, 0, m.water);
        }
    }

    for (int x = 96; x <= 98; ++x) {
        for (int sy = 0; sy < kSubDim; ++sy)
            for (int sx = 0; sx < kSubDim; ++sx)
                put_atom(world, x, 63, 3, sx, sy, 0, m.acid);
    }

    for (const CryoRect& c : kCryoS3Cabinets) {
        const int cx = (c.x0 + c.x1) / 2;
        const int cy = (c.y0 + c.y1) / 2;
        for (int sz = 2; sz < kSubDim; ++sz)
            for (int sy = 0; sy < kSubDim; ++sy)
                for (int sx = 0; sx < kSubDim; ++sx)
                    put_atom(world, cx, cy, 5, sx, sy, sz, m.toxic_gas);
    }

    const std::uint32_t salt =
        hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                 0xC4107A15u);
    cryo_paint_stains(world, salt);
}

void generate_cryo_vault_floor(World& world, int, std::uint32_t) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kCryoDim; ++z)
        for (int y = 0; y < kCryoDim; ++y)
            for (int x = 0; x < kCryoDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    sm.reserve_pages(200000);
    cryo_stamp_shell_and_floors(g, sm);
    cryo_stamp_vestibule_architecture(g, sm);
    cryo_stamp_drain_underpass(g, sm);
    cryo_stamp_tanks(g, sm);
    cryo_stamp_bulkheads_and_halls(g, sm);
    cryo_stamp_decks_and_bridges(g, sm);
    cryo_stamp_all_ramps(g, sm);
    cryo_stamp_secrets(g, sm);
}

std::uint32_t cryo_vault_doorways(int, std::uint32_t,
                                  std::vector<Doorway>& out) {
    out.clear();
    const SubMask leafX = cryo_wall_section(0);
    const SubMask leafY = cryo_wall_section(1);
    auto add = [&](int cx, int cy, std::uint8_t axis) {
        out.push_back(Doorway{cryo_w8(cx), cryo_w8(cy), 3u, 2u, axis,
                              axis == 0u ? leafX : leafY});
    };

    add(48, 29, 1u);
    add(48, 23, 1u);
    add(48, 67, 1u);
    add(48, 73, 1u);
    add(29, 48, 0u);
    add(23, 48, 0u);
    add(67, 48, 0u);
    add(73, 48, 0u);

    add(103, 48, 0u);
    add(112, 39, 1u);
    add(48, 103, 1u);
    add(39, 112, 0u);

    add(110, 105, 0u);
    add(114, 105, 0u);
    add(110, 119, 0u);
    add(114, 119, 0u);

    return static_cast<std::uint32_t>(out.size());
}

namespace {

struct CryoRoomPlan {
    RoomBox box;
    std::uint16_t tags;
    std::array<std::int16_t, kVerbCount> verbs;
};

void cryo_room_plan(std::vector<CryoRoomPlan>& out) {
    out.clear();
    std::int16_t decl[kVerbCount] = {};

    auto push = [&](int x, int y, int z, int sx, int sy, int sz,
                    std::uint16_t tags) {
        const RoomBox b{
            cryo_w8(x),
            cryo_w8(y),
            static_cast<std::uint8_t>(z),
            static_cast<std::uint8_t>(sx),
            static_cast<std::uint8_t>(sy),
            static_cast<std::uint8_t>(sz),
        };
        CryoRoomPlan r{b, tags, {}};
        for (std::size_t i = 0; i < kVerbCount; ++i) r.verbs[i] = decl[i];
        out.push_back(r);
    };

    cryo_clear_decl(decl);
    decl[kVerbPatrol] = 16;
    decl[kVerbWork] = 14;
    decl[kVerbStore] = 10;
    push(32, 32, 3, 14, 14, 5, 0u);
    push(51, 32, 3, 14, 14, 5, 0u);
    push(32, 51, 3, 14, 14, 5, 0u);
    push(51, 51, 3, 14, 14, 5, 0u);

    cryo_clear_decl(decl);
    decl[kVerbPatrol] = 10;
    decl[kVerbStore] = 14;
    push(47, 32, 3, 3, 33, 2, 0u);
    push(32, 47, 3, 14, 3, 2, 0u);
    push(51, 47, 3, 14, 3, 2, 0u);

    cryo_clear_decl(decl);
    decl[kVerbShelter] = 36;
    decl[kVerbSocial] = 14;
    decl[kVerbDrink] = 12;
    decl[kVerbStore] = 12;
    push(42, 24, 3, 13, 5, 5, kRoomTagHermetic);

    cryo_clear_decl(decl);
    decl[kVerbShelter] = 36;
    decl[kVerbToilet] = 18;
    decl[kVerbDrink] = 14;
    decl[kVerbStore] = 14;
    push(42, 68, 3, 13, 5, 5, kRoomTagHermetic);

    cryo_clear_decl(decl);
    decl[kVerbWork] = 28;
    decl[kVerbStore] = 20;
    push(24, 42, 3, 5, 13, 5, 0u);

    cryo_clear_decl(decl);
    decl[kVerbWork] = 24;
    decl[kVerbStore] = 22;
    decl[kVerbEat] = 8;
    push(68, 42, 3, 5, 13, 5, 0u);

    cryo_clear_decl(decl);
    decl[kVerbStore] = 24;
    decl[kVerbShelter] = 22;
    decl[kVerbPatrol] = 14;
    push(104, 40, 3, 17, 17, 5, kRoomTagHermetic);
    push(40, 104, 3, 17, 17, 5, kRoomTagHermetic);

    cryo_clear_decl(decl);
    decl[kVerbWork] = 30;
    decl[kVerbStore] = 18;
    push(100, 100, 3, 10, 10, 5, 0u);

    cryo_clear_decl(decl);
    decl[kVerbWork] = 24;
    decl[kVerbStore] = 22;
    decl[kVerbDrink] = 10;
    push(115, 100, 3, 10, 10, 5, 0u);

    cryo_clear_decl(decl);
    decl[kVerbShelter] = 32;
    decl[kVerbSleep] = 18;
    decl[kVerbToilet] = 18;
    decl[kVerbDrink] = 16;
    push(100, 115, 3, 10, 10, 5, kRoomTagHermetic);

    cryo_clear_decl(decl);
    decl[kVerbShelter] = 28;
    decl[kVerbStore] = 32;
    push(115, 115, 3, 10, 10, 5, kRoomTagHermetic);

    cryo_clear_decl(decl);
    decl[kVerbStore] = 36;
    push(101, 61, 3, 7, 5, 5, 0u);

    cryo_clear_decl(decl);
    decl[kVerbWork] = 32;
    decl[kVerbSocial] = 14;
    decl[kVerbStore] = 18;
    push(45, 45, kCryoTier2WalkZ, 7, 7, 4, 0u);

    cryo_clear_decl(decl);
    decl[kVerbPatrol] = 16;
    decl[kVerbWander] = 12;
    push(32, 30, kCryoTier2WalkZ, 33, 4, 4, 0u);
    push(32, 63, kCryoTier2WalkZ, 33, 4, 4, 0u);
    push(30, 34, kCryoTier2WalkZ, 4, 29, 4, 0u);
    push(63, 34, kCryoTier2WalkZ, 4, 29, 4, 0u);

    cryo_clear_decl(decl);
    decl[kVerbStore] = 40;
    decl[kVerbShelter] = 24;
    push(34, 24, kCryoTier2WalkZ, 7, 5, 4, kRoomTagHermetic);

    cryo_clear_decl(decl);
    decl[kVerbStore] = 18;
    decl[kVerbPatrol] = 10;
    push(20, 25, kCryoTier2WalkZ, 13, 2, 3, 0u);
    push(19, 58, kCryoTier2WalkZ, 11, 2, 3, 0u);
    push(67, 58, kCryoTier2WalkZ, 11, 2, 3, 0u);

    cryo_clear_decl(decl);
    decl[kVerbPatrol] = 14;
    decl[kVerbWork] = 14;
    push(33, 32, kCryoTier3WalkZ, 31, 3, 3, 0u);
    push(33, 62, kCryoTier3WalkZ, 31, 3, 3, 0u);
}

}

std::uint32_t cryo_vault_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::vector<CryoRoomPlan> plan;
    cryo_room_plan(plan);
    std::uint32_t count = 0u;
    std::uint32_t idx = 0u;
    for (const CryoRoomPlan& r : plan) {
        const std::uint16_t owner = floor_room_owner(seed, number, idx++, r.tags);
        if (room_declare(out, &r.box, 1, r.tags, owner, r.verbs.data()) != kNoRoom)
            ++count;
    }
    return count;
}

namespace {

inline constexpr int kCryoCellsPerDweller = 24;
inline constexpr int kCryoMobBlock = 16;
inline constexpr int kCryoMobsPerBlock = 2;
inline constexpr int kCryoMobLiftClear = 8 + kFastShaftR;
inline constexpr int kCryoMobLevels[] = {kCryoTier1WalkZ, kCryoTier2WalkZ, kCryoTier3WalkZ};
inline constexpr int kCryoDwellerHalf = 2;
inline constexpr int kCryoDwellerHeight = 8;
inline constexpr int kCryoMobHeightCap = 16;
inline constexpr int kCryoMobMinSide = 4;
inline constexpr int kCryoMobMinHeight = 4;
inline constexpr int kCryoSupportMin = 12;
inline constexpr int kCryoTankLoZ = 3;
inline constexpr int kCryoTankHiZ = 7;

struct CryoFrame {
    int up[3];
    int ta[3];
    int tb[3];
    int axis;
    int tanA;
    int tanB;
};

CryoFrame cryo_frame() {
    const GravityFrame g = regime_frame(kCryo_vaultGravity);
    CryoFrame f{};
    f.up[g.axis] = g.upSign;
    f.ta[g.tanA] = 1;
    f.tb[g.tanB] = 1;
    f.axis = g.axis;
    f.tanA = g.tanA;
    f.tanB = g.tanB;
    return f;
}

struct CryoAtom {
    int v[3];
};

CryoAtom cryo_step(const CryoAtom& a, const CryoFrame& f, int i, int j, int k) {
    CryoAtom r{};
    for (int d = 0; d < 3; ++d)
        r.v[d] = a.v[d] + i * f.ta[d] + j * f.tb[d] + k * f.up[d];
    return r;
}

bool cryo_atom_solid(const MacroGrid& g, const CryoAtom& a) {
    const int n = kMacroDim * kSubDim;
    const int ax = wrapi(a.v[0], n);
    const int ay = wrapi(a.v[1], n);
    const int az = wrapi(a.v[2], n);
    const SubMask& m = g.mask(ax / kSubDim, ay / kSubDim, az / kSubDim);
    const int bit = sub_bit(ax % kSubDim, ay % kSubDim, az % kSubDim);
    return (m.words[bit / 64] >> (bit % 64)) & 1u;
}

bool cryo_foot_air(const World& world, const CryoAtom& a) {
    const int n = kMacroDim * kSubDim;
    const int ax = wrapi(a.v[0], n);
    const int ay = wrapi(a.v[1], n);
    const int az = wrapi(a.v[2], n);
    return !cryo_atom_solid(world.grid(), a) &&
           sub_material_at(world, ax / kSubDim, ay / kSubDim, az / kSubDim,
                           ax % kSubDim, ay % kSubDim, az % kSubDim) == kCellAir;
}

bool cryo_supported(const MacroGrid& g, const CryoFrame& f, const CryoAtom& foot) {
    int solid = 0;
    for (int j = -2; j < 2; ++j)
        for (int i = -2; i < 2; ++i)
            if (cryo_atom_solid(g, cryo_step(foot, f, i, j, -1))) ++solid;
    return solid >= kCryoSupportMin;
}

bool cryo_slab_clear(const MacroGrid& g, const CryoFrame& f, const CryoAtom& foot,
                     int k, int half) {
    for (int j = -half; j <= half; ++j)
        for (int i = -half; i <= half; ++i)
            if (cryo_atom_solid(g, cryo_step(foot, f, i, j, k))) return false;
    return true;
}

int cryo_clear_height(const MacroGrid& g, const CryoFrame& f, const CryoAtom& foot,
                      int half, int cap) {
    int h = 0;
    while (h < cap && cryo_slab_clear(g, f, foot, h, half)) ++h;
    return h;
}

bool cryo_dweller_fits(const World& world, const CryoFrame& f, const CryoAtom& foot) {
    const MacroGrid& g = world.grid();
    return cryo_foot_air(world, foot) && cryo_supported(g, f, foot) &&
           cryo_clear_height(g, f, foot, kCryoDwellerHalf, kCryoDwellerHeight) >=
               kCryoDwellerHeight;
}

std::uint16_t cryo_mob_fit(const World& world, const CryoFrame& f, const CryoAtom& foot) {
    const MacroGrid& g = world.grid();
    if (!cryo_foot_air(world, foot) || !cryo_supported(g, f, foot)) return 0;
    int bestW = 0;
    int bestH = 0;
    for (int w = 8; w >= kCryoMobMinSide; w -= 2) {
        const int h = cryo_clear_height(g, f, foot, w / 2, kCryoMobHeightCap);
        if (h >= kCryoMobMinHeight && w * w * h > bestW * bestW * bestH) {
            bestW = w;
            bestH = h;
        }
    }
    return bestW == 0 ? std::uint16_t{0} : spawn_fit(bestW, bestH);
}

bool cryo_cell_foot(const MacroGrid& g, const CryoFrame& f, const int c[3], int cells,
                    CryoAtom& out) {
    CryoAtom a{};
    for (int d = 0; d < 3; ++d)
        a.v[d] = c[d] * kSubDim + (f.up[d] > 0 ? 0 : (f.up[d] < 0 ? kSubDim - 1 : 4));
    for (int k = 0; k < cells * kSubDim; ++k) {
        const CryoAtom at = cryo_step(a, f, 0, 0, k);
        if (!cryo_atom_solid(g, at) && cryo_atom_solid(g, cryo_step(at, f, 0, 0, -1))) {
            out = at;
            return true;
        }
    }
    return false;
}

Place cryo_place(const CryoAtom& a) {
    return place_of_atoms(a.v[0], a.v[1], a.v[2]);
}

bool cryo_in_box(const RoomBox& b, const int c[3]) {
    const int o[3] = {b.x, b.y, b.z};
    const int s[3] = {b.sx, b.sy, b.sz};
    for (int d = 0; d < 3; ++d)
        if (wrapi(c[d] - o[d], kMacroDim) >= s[d]) return false;
    return true;
}

bool cryo_near_lift(int u, int v, int reach) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx8 = 0u, hy8 = 0u;
        fast_hub_cell(hub, hx8, hy8);
        const int du = wrap_delta(static_cast<int>(hx8), u, kMacroDim);
        const int dv = wrap_delta(static_cast<int>(hy8), v, kMacroDim);
        if (du >= -reach && du <= reach && dv >= -reach && dv <= reach) return true;
    }
    return false;
}

bool cryo_in_sealed_tank(const CryoFrame& f, const int c[3]) {
    return c[f.axis] >= kCryoTankLoZ && c[f.axis] <= kCryoTankHiZ &&
           cryo_in_any_tank(c[f.tanA], c[f.tanB]);
}

std::uint32_t cryo_dweller_points(const World& world, const CryoFrame& f,
                                  const std::vector<CryoRoomPlan>& plan,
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
            if (!cryo_in_box(b, c)) return false;
            if (cryo_near_lift(c[f.tanA], c[f.tanB], kFastShaftR)) return false;
            if (cryo_in_sealed_tank(f, c)) return false;
            for (std::size_t q = 0; q < r; ++q)
                if (cryo_in_box(plan[q].box, c)) return false;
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
        const int quota = (n + kCryoCellsPerDweller - 1) / kCryoCellsPerDweller;
        const int off = static_cast<int>(
            hash_u32(seed ^ (static_cast<std::uint32_t>(r) * 0x9E3779B9u)) %
            static_cast<std::uint32_t>(n));
        for (int k = 0; k < quota; ++k) {
            const int lo = k * n / quota;
            const int hi = (k + 1) * n / quota;
            for (int t = lo; t < hi; ++t) {
                const std::array<int, 3>& cc = floorCells[static_cast<std::size_t>((off + t) % n)];
                const int c[3] = {cc[0], cc[1], cc[2]};
                CryoAtom foot{};
                if (!cryo_cell_foot(world.grid(), f, c, span, foot)) continue;
                int fc[3];
                for (int d = 0; d < 3; ++d)
                    fc[d] = wrapi(foot.v[d], kMacroDim * kSubDim) / kSubDim;
                if (!owned(fc)) continue;
                if (!cryo_dweller_fits(world, f, foot)) continue;
                if (spawn_point(out, cryo_place(foot), SpawnWho::Resident)) ++placed;
                break;
            }
        }
    }
    return placed;
}

std::uint32_t cryo_mob_points(const World& world, const CryoFrame& f,
                              const std::vector<CryoRoomPlan>& plan,
                              std::uint32_t seed, SpawnPoints& out) {
    std::uint32_t placed = 0;
    const int blocks = kMacroDim / kCryoMobBlock;
    const int area = kCryoMobBlock * kCryoMobBlock;
    for (int bv = 0; bv < blocks; ++bv) {
        for (int bu = 0; bu < blocks; ++bu) {
            int levels[kCryoMobsPerBlock] = {};
            int got = 0;
            const std::uint32_t bh = hash_u32(
                seed ^ static_cast<std::uint32_t>(bv * blocks + bu) * 0x85EBCA6Bu);
            const int start = static_cast<int>(bh % static_cast<std::uint32_t>(area));
            const int stride = static_cast<int>((bh >> 16) % static_cast<std::uint32_t>(area)) | 1;
            for (int t = 0; t < area && got < kCryoMobsPerBlock; ++t) {
                const int cell = (start + t * stride) % area;
                const int u = bu * kCryoMobBlock + cell % kCryoMobBlock;
                const int v = bv * kCryoMobBlock + cell / kCryoMobBlock;
                if (cryo_near_lift(u, v, kCryoMobLiftClear)) continue;
                for (const int z : kCryoMobLevels) {
                    if (got >= kCryoMobsPerBlock) break;
                    bool used = false;
                    for (int l = 0; l < got; ++l)
                        if (levels[l] == z) used = true;
                    if (used) continue;
                    int c[3];
                    c[f.axis] = z;
                    c[f.tanA] = u;
                    c[f.tanB] = v;
                    if (cryo_in_sealed_tank(f, c)) continue;
                    bool inRoom = false;
                    for (const CryoRoomPlan& r : plan)
                        if (cryo_in_box(r.box, c)) inRoom = true;
                    if (inRoom) continue;
                    CryoAtom foot{};
                    if (!cryo_cell_foot(world.grid(), f, c, 1, foot)) continue;
                    const std::uint16_t fit = cryo_mob_fit(world, f, foot);
                    if (fit == 0) continue;
                    if (!spawn_point(out, cryo_place(foot), SpawnWho::Mob, fit)) continue;
                    ++placed;
                    levels[got++] = z;
                }
            }
        }
    }
    return placed;
}

}

std::uint32_t cryo_vault_points(const World& world, int number, std::uint32_t seed,
                                SpawnPoints& out) {
    (void)number;
    std::vector<CryoRoomPlan> plan;
    cryo_room_plan(plan);
    const CryoFrame f = cryo_frame();
    return cryo_dweller_points(world, f, plan, seed, out) +
           cryo_mob_points(world, f, plan, seed, out);
}
}
