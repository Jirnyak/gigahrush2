#include "game/floors/reactor/reactor.h"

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

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace giga::game {

namespace {

struct ReaMats {
    CellType acid;
    CellType asphalt;
    CellType brick;
    CellType ceramic;
    CellType ceramic_tile;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_hermetic;
    CellType door_steel;
    CellType glass;
    CellType lino;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType plaster;
    CellType rubble;
    CellType rubble_concrete;
    CellType rubber;
    CellType rubber_floor;
    CellType rust;
    CellType tin;
    CellType toxic_gas;
    CellType tread;
    CellType water;
    CellType white_ceramic_tile;
};

const ReaMats& rea_mats() {
    static const ReaMats m{
        material_row("acid"),
        material_row("asphalt"),
        material_row("brick"),
        material_row("ceramic"),
        material_row("ceramic_tile"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_hermetic"),
        material_row("door_steel"),
        material_row("glass"),
        material_row("lino"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("rubble"),
        material_row("rubble_concrete"),
        material_row("rubber"),
        material_row("rubber_floor"),
        material_row("rust"),
        material_row("tin"),
        material_row("toxic_gas"),
        material_row("tread"),
        material_row("water"),
        material_row("white_ceramic_tile")};
    return m;
}

inline constexpr int kReaDimG = kMacroDim;
inline constexpr int kReaCoreX = 48;
inline constexpr int kReaCoreY = 48;
inline constexpr int kReaAuxX = 112;
inline constexpr int kReaAuxY = 112;
inline constexpr int kReaTierWalkZ[2] = {3, 14};
inline constexpr int kReaDomeTopZ = 36;
inline constexpr int kReaCapHiZ = 39;

inline constexpr std::uint64_t kReaAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kReaWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kReaWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kReaEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kReaEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kReaEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kReaEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kReaRailPostsY0 = 0x0000000000000099ull;
inline constexpr std::uint64_t kReaRailPostsY7 = 0x9900000000000000ull;
inline constexpr std::uint64_t kReaRailPostsX0 = 0x0100000101000001ull;
inline constexpr std::uint64_t kReaRailPostsX7 = 0x8000008080000080ull;
inline constexpr std::uint64_t kReaConduit2x2 = 0x0000001818000000ull;
inline constexpr std::uint64_t kReaFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kReaVentX = 0x1800180018001800ull;
inline constexpr std::uint64_t kReaLeadX = 0x0808080808080808ull;
inline constexpr std::uint64_t kReaLeadY = 0x000000FF00000000ull;

inline constexpr int kReaStepH2[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    3, 3, 3, 3, 4, 5, 6, 7,
    8, 8, 9, 9, 10, 10, 11, 11,
    11, 11, 11, 11, 12, 13, 14, 15,
};

inline constexpr int kReaStepH3[32] = {
    0, 1, 1, 2, 3, 4, 4, 5,
    6, 7, 7, 8, 9, 10, 10, 11,
    12, 13, 13, 14, 15, 16, 16, 17,
    18, 19, 19, 20, 21, 22, 22, 23,
};

inline std::uint8_t rea_w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask rea_wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kReaWallX34 : kReaWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

inline std::uint32_t rea_seed_salt(std::uint32_t seed, int number) {
    const std::uint32_t s =
        hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                 0x5EAC705Eu);
    return s == 0u ? 0x5EAC705Eu : s;
}

struct ReaSeedLayout {
    int s1Idx;
    int quadRot;
    int crackedTrap;
    int rubbleBridge;
    int dioramaSide;
};

inline ReaSeedLayout rea_layout_of(std::uint32_t seed, int number) {
    const std::uint32_t s = rea_seed_salt(seed, number);
    return ReaSeedLayout{
        static_cast<int>(s & 3u),
        static_cast<int>((s >> 2) & 3u),
        static_cast<int>((s >> 4) & 3u),
        static_cast<int>((s >> 6) & 3u),
        static_cast<int>((s >> 8) & 3u),
    };
}

inline int rea_abs(int v) { return v < 0 ? -v : v; }

inline bool rea_in_active_core(int dx, int dy) {
    const int ax = rea_abs(dx);
    const int ay = rea_abs(dy);
    return ax <= 7 && ay <= 7 && (ax + ay) <= 10;
}

inline bool rea_in_acid_moat(int dx, int dy) {
    if (rea_in_active_core(dx, dy)) return false;
    const int r2 = dx * dx + dy * dy;
    if (r2 > 169) return false;
    if (rea_abs(dx) <= 1 || rea_abs(dy) <= 1) return false;
    return true;
}

inline bool rea_in_concentric_chamber(int x, int y, int z) {
    const int dx = wrap_delta(kReaCoreX, x, kReaDimG);
    const int dy = wrap_delta(kReaCoreY, y, kReaDimG);
    const int r2 = dx * dx + dy * dy;
    if (r2 <= 484) {
        int domeZ = kReaDomeTopZ;
        if (r2 >= 380) domeZ = 24;
        else if (r2 >= 260) domeZ = 29;
        else if (r2 >= 169) domeZ = 33;
        return z >= 3 && z < domeZ;
    }
    return false;
}

inline bool rea_in_aux_hall(int x, int y, int z) {
    const int dx = wrap_delta(kReaAuxX, x, kReaDimG);
    const int dy = wrap_delta(kReaAuxY, y, kReaDimG);
    if (rea_abs(dx) <= 15 && rea_abs(dy) <= 15) {
        const int domeZ = (rea_abs(dx) >= 13 || rea_abs(dy) >= 13) ? 18 : 22;
        return z >= 3 && z < domeZ;
    }
    return false;
}

inline bool rea_in_lift_vestibule(int x, int y, int z) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int dx = wrap_delta(static_cast<int>(hx), x, kReaDimG);
        const int dy = wrap_delta(static_cast<int>(hy), y, kReaDimG);
        if (rea_abs(dx) <= 5 && rea_abs(dy) <= 5) {
            if ((z >= 3 && z <= 8) || (z >= 14 && z <= 19)) return true;
        }
    }
    return false;
}

inline bool rea_in_radial_corridor(int x, int y, int z) {
    const bool tier0 = (z >= 3 && z <= 7);
    const bool tier1 = (z >= 14 && z <= 18);
    if (!tier0 && !tier1) return false;

    const int dx16 = rea_abs(wrap_delta(16, x, kReaDimG));
    const int dx80 = rea_abs(wrap_delta(80, x, kReaDimG));
    const int dy16 = rea_abs(wrap_delta(16, y, kReaDimG));
    const int dy80 = rea_abs(wrap_delta(80, y, kReaDimG));
    const int dx48 = rea_abs(wrap_delta(48, x, kReaDimG));
    const int dy48 = rea_abs(wrap_delta(48, y, kReaDimG));
    const int dx112 = rea_abs(wrap_delta(112, x, kReaDimG));
    const int dy112 = rea_abs(wrap_delta(112, y, kReaDimG));

    if (dx16 <= 2 || dx80 <= 2 || dy16 <= 2 || dy80 <= 2) return true;
    if (dx48 <= 2 && (y >= 14 && y <= 82)) return true;
    if (dy48 <= 2 && (x >= 14 && x <= 82)) return true;
    if (tier0 && (dx112 <= 2 || dy112 <= 2)) return true;

    if (tier1 && x >= 4 && x <= 14 && y >= 22 && y <= 34) return true;
    if (tier0 && x >= 116 && x <= 121 && y >= 81 && y <= 85) return true;
    return false;
}

inline bool rea_in_stair_well(int x, int y, int z) {
    if (z < 3 || z > 19) return false;
    static constexpr int kStairs[4][2] = {
        {48, 22}, {48, 74}, {22, 48}, {74, 48},
    };
    for (const auto& st : kStairs) {
        const int dx = wrap_delta(st[0], x, kReaDimG);
        const int dy = wrap_delta(st[1], y, kReaDimG);
        if (dx >= -3 && dx <= 4 && dy >= -2 && dy <= 2) return true;
    }
    return false;
}

inline bool rea_in_secret_s1(int x, int y, int z, int s1Idx) {
    if (z < 3 || z > 5) return false;
    switch (s1Idx) {
        case 1: return x >= 71 && x <= 75 && y >= 56 && y <= 60;
        case 2: return x >= 36 && x <= 40 && y >= 21 && y <= 25;
        case 3: return x >= 56 && x <= 60 && y >= 71 && y <= 75;
        default: return x >= 21 && x <= 25 && y >= 36 && y <= 40;
    }
}

inline bool rea_is_open(int x, int y, int z, int s1Idx) {
    if (z <= 2 || z >= kReaDomeTopZ) return false;
    if (rea_in_concentric_chamber(x, y, z)) return true;
    if (rea_in_aux_hall(x, y, z)) return true;
    if (rea_in_lift_vestibule(x, y, z)) return true;
    if (rea_in_radial_corridor(x, y, z)) return true;
    if (rea_in_stair_well(x, y, z)) return true;
    if (rea_in_secret_s1(x, y, z, s1Idx)) return true;
    return false;
}

void rea_stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kReaWallX34 : kReaWallY34;
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, mat);
}

void rea_stamp_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                    int walkZ, std::uint64_t edgeBits,
                    std::uint64_t postBits) {
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, rea_mats().rust);
    put_bits(g, sm, x, y, walkZ, 1, postBits, rea_mats().rust);
    put_bits(g, sm, x, y, walkZ, 2, postBits, rea_mats().rust);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, rea_mats().tin);
}

void rea_stamp_lead_bulkhead(MacroGrid& g, SubField<CellType>& sm, int x,
                             int y, int z, int axis) {
    const std::uint64_t pat = axis == 0 ? kReaLeadX : kReaLeadY;
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat,
                 wz < 6 ? rea_mats().dirty_concrete : rea_mats().pipe_metal);
}

void rea_stamp_shell_and_floors(MacroGrid& g, SubField<CellType>& sm,
                                int s1Idx) {
    const CellType conc = rea_mats().concrete;
    const CellType pconc = rea_mats().painted_concrete;
    const CellType dconc = rea_mats().dirty_concrete;
    const CellType rub = rea_mats().rubber_floor;
    const CellType rubber = rea_mats().rubber;
    const CellType asphalt = rea_mats().asphalt;
    const CellType wtile = rea_mats().white_ceramic_tile;
    const CellType tread = rea_mats().tread;
    const CellType tin = rea_mats().tin;

    for (int y = 0; y < kReaDimG; ++y) {
        const int dy = wrap_delta(kReaCoreY, y, kReaDimG);
        for (int x = 0; x < kReaDimG; ++x) {
            const int dx = wrap_delta(kReaCoreX, x, kReaDimG);
            const bool moat = rea_in_acid_moat(dx, dy);
            if (moat) {
                put_cell(g, sm, x, y, 0, asphalt);
                put_cell(g, sm, x, y, 1, asphalt);
                put_bits(g, sm, x, y, 1, 7, kReaAllBits, rubber);
                continue;
            }
            put_cell(g, sm, x, y, 0, conc);
            put_cell(g, sm, x, y, 1, conc);
            const bool nearMoat =
                rea_in_acid_moat(dx + 1, dy) || rea_in_acid_moat(dx - 1, dy) ||
                rea_in_acid_moat(dx, dy + 1) || rea_in_acid_moat(dx, dy - 1);
            const bool inS2Acid =
                (x >= 109 && x <= 121 && y >= 76 && y <= 90);
            const bool inTrapPad =
                (rea_abs(dx) <= 2 && rea_abs(rea_abs(dy) - 18) <= 2) ||
                (rea_abs(dy) <= 2 && rea_abs(rea_abs(dx) - 18) <= 2);
            const bool inSpillPad =
                (rea_abs(dx - 14) <= 2 && rea_abs(dy - 9) <= 2) ||
                (rea_abs(dx + 9) <= 2 && rea_abs(dy - 14) <= 2) ||
                (rea_abs(dx + 14) <= 2 && rea_abs(dy + 9) <= 2) ||
                (rea_abs(dx - 9) <= 2 && rea_abs(dy + 14) <= 2);
            const bool acidFloor =
                nearMoat || inS2Acid || inTrapPad || inSpillPad;
            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kReaAllBits,
                         acidFloor ? asphalt : conc);
            const bool bridge =
                !rea_in_active_core(dx, dy) && (dx * dx + dy * dy <= 196) &&
                (rea_abs(dx) <= 1 || rea_abs(dy) <= 1);
            const bool gridLine = ((x & 7) == 0) || ((y & 7) == 0);
            CellType topMat = rub;
            if (bridge) topMat = tread;
            else if (acidFloor) topMat = rubber;
            else if (gridLine) topMat = wtile;
            put_bits(g, sm, x, y, 2, 7, kReaAllBits, topMat);
        }
    }

    for (int z = 3; z < kReaDomeTopZ; ++z) {
        for (int y = 0; y < kReaDimG; ++y) {
            for (int x = 0; x < kReaDimG; ++x) {
                if (rea_is_open(x, y, z, s1Idx)) continue;
                bool touches = false;
                if (rea_is_open(x, y, z - 1, s1Idx) ||
                    rea_is_open(x, y, z + 1, s1Idx) ||
                    rea_is_open(wrap_macro(x + 1), y, z, s1Idx) ||
                    rea_is_open(wrap_macro(x - 1), y, z, s1Idx) ||
                    rea_is_open(x, wrap_macro(y + 1), z, s1Idx) ||
                    rea_is_open(x, wrap_macro(y - 1), z, s1Idx))
                    touches = true;
                if (!touches && z > 10 && z < kReaDomeTopZ - 2) continue;
                CellType mat = conc;
                if (touches) {
                    if (z == 13) mat = conc;
                    else if (z >= 24) mat = ((x + y) & 3) == 0 ? tin : pconc;
                    else mat = (z & 3) == 0 ? tin : (z >= 14 ? pconc : dconc);
                }
                put_cell(g, sm, x, y, z, mat);
            }
        }
    }

    for (int z = kReaDomeTopZ; z <= kReaCapHiZ; ++z) {
        for (int y = 0; y < kReaDimG; ++y)
            for (int x = 0; x < kReaDimG; ++x) put_cell(g, sm, x, y, z, conc);
    }

    auto stamp_moat_escape = [&](int x0, int y0, int dyStep) {
        for (int s = 0; s < 14; ++s) {
            const int topH = 16 + (s * 7) / 13;
            const int cellOff = s >> 3;
            const int subOff = s & 7;
            const int by = y0 + dyStep * cellOff;
            const int sy = dyStep > 0 ? subOff : (7 - subOff);
            std::uint64_t rowMask = 0ull;
            for (int sx = 0; sx < kSubDim; ++sx)
                rowMask |= std::uint64_t{1} << (sy * kSubDim + sx);
            for (int lane = 0; lane < 2; ++lane) {
                for (int h = 16; h <= topH; ++h) {
                    const CellType mat = h == topH ? rubber : asphalt;
                    put_bits(g, sm, x0 + lane, by, h >> 3, h & 7, rowMask, mat);
                }
            }
        }
    };
    stamp_moat_escape(kReaCoreX - 3, kReaCoreY - 11, -1);
    stamp_moat_escape(kReaCoreX + 2, kReaCoreY + 11, +1);
}

void rea_stamp_active_core(MacroGrid& g, SubField<CellType>& sm) {
    const CellType conc = rea_mats().concrete;
    const CellType tin = rea_mats().tin;
    const CellType cer = rea_mats().ceramic;
    const CellType pipe = rea_mats().pipe_metal;
    const CellType glass = rea_mats().glass;
    const CellType rub = rea_mats().rubber;

    for (int z = 3; z <= 33; ++z) {
        const bool ringBand = (z == 3 || z == 7 || z == 14 || z == 22 || z == 32);
        const bool viewBand = (z == 4 || z == 5 || z == 15 || z == 16 || z == 25);
        for (int dy = -7; dy <= 7; ++dy) {
            for (int dx = -7; dx <= 7; ++dx) {
                if (!rea_in_active_core(dx, dy)) continue;
                const int ax = rea_abs(dx);
                const int ay = rea_abs(dy);
                const int x = kReaCoreX + dx;
                const int y = kReaCoreY + dy;

                const bool outerShell =
                    (ax == 7 || ay == 7 || (ax + ay) == 10);
                if (outerShell) {
                    if (z <= 6 && (ax == 0 || ay == 0)) {
                        put_cell(g, sm, x, y, z, rub);
                        continue;
                    }
                    if (viewBand && (ax <= 2 || ay <= 2)) {
                        put_cell(g, sm, x, y, z, glass);
                    } else if (ringBand) {
                        put_cell(g, sm, x, y, z, tin);
                    } else {
                        put_cell(g, sm, x, y, z, (z & 1) == 0 ? conc : cer);
                    }
                    continue;
                }

                const bool coreCenter = (ax <= 2 && ay <= 2);
                if (coreCenter) {
                    if (z >= 4 && z <= 30 && ((ax + ay) & 1) == 0) {
                        put_cell(g, sm, x, y, z, glass);
                    } else {
                        put_cell(g, sm, x, y, z, (z & 1) == 0 ? cer : pipe);
                    }
                    continue;
                }

                const bool channelRod = ((ax == 4 && ay == 0) ||
                                         (ax == 0 && ay == 4) ||
                                         (ax == 3 && ay == 3));
                if (channelRod) {
                    for (int wz = 0; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, z, wz, kReaFixture4x4,
                                 (z & 2) == 0 ? pipe : cer);
                } else if (z == 3 || z == 14 || z == 32) {
                    put_cell(g, sm, x, y, z, conc);
                }
            }
        }
    }
}

void rea_stamp_bshu_ring_and_bridges(MacroGrid& g, SubField<CellType>& sm) {
    const CellType conc = rea_mats().concrete;
    const CellType pconc = rea_mats().painted_concrete;
    const CellType rub = rea_mats().rubber_floor;
    const CellType tread = rea_mats().tread;
    const CellType tin = rea_mats().tin;
    const CellType glass = rea_mats().glass;
    const CellType herm = rea_mats().door_hermetic;

    for (int dy = -22; dy <= 22; ++dy) {
        for (int dx = -22; dx <= 22; ++dx) {
            const int r2 = dx * dx + dy * dy;
            if (r2 < 170 || r2 > 484) continue;
            const int x = kReaCoreX + dx;
            const int y = kReaCoreY + dy;

            for (int wz = 0; wz < 6; ++wz)
                put_bits(g, sm, x, y, 13, wz, kReaAllBits, conc);
            put_bits(g, sm, x, y, 13, 6, kReaAllBits, tin);
            put_bits(g, sm, x, y, 13, 7, kReaAllBits,
                     r2 <= 210 ? tread : rub);

            const bool innerRim = (r2 >= 170 && r2 <= 200);
            const bool cardinalPortal = (rea_abs(dx) <= 1 || rea_abs(dy) <= 1);
            if (innerRim && !cardinalPortal) {
                for (int t = 0; t < 2; ++t) {
                    const int wz0 = kReaTierWalkZ[t];
                    const int axis = rea_abs(dx) > rea_abs(dy) ? 0 : 1;
                    const std::uint64_t pat =
                        axis == 0 ? kReaWallX34 : kReaWallY34;
                    for (int wz = 0; wz < 4; ++wz)
                        put_bits(g, sm, x, y, wz0, wz, pat, pconc);
                    put_bits(g, sm, x, y, wz0, 4, pat, tin);
                    for (int wz = 5; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, y, wz0, wz, pat, glass);
                    rea_stamp_thin_wall(g, sm, x, y, wz0 + 1, axis, glass);
                    rea_stamp_thin_wall(g, sm, x, y, wz0 + 2, axis, tin);
                    rea_stamp_lead_bulkhead(g, sm, x, y, wz0 + 3, axis);
                }
            }
            if (innerRim && cardinalPortal) {
                const int axis = rea_abs(dx) > rea_abs(dy) ? 0 : 1;
                rea_stamp_thin_wall(g, sm, x, y, 5, axis, herm);
                rea_stamp_thin_wall(g, sm, x, y, 16, axis, herm);
            }
        }
    }

    for (int d = 8; d <= 14; ++d) {
        for (int s : {-1, 1}) {
            for (int w = -1; w <= 1; ++w) {
                const int bx = kReaCoreX + s * d;
                const int by = kReaCoreY + w;
                put_bits(g, sm, bx, by, 13, 6, kReaAllBits, rea_mats().rust);
                put_bits(g, sm, bx, by, 13, 7, kReaAllBits, tread);
                if (w == -1) {
                    rea_stamp_rail(g, sm, bx, by, 3, kReaEdgeY0, kReaRailPostsY0);
                    rea_stamp_rail(g, sm, bx, by, 14, kReaEdgeY0, kReaRailPostsY0);
                } else if (w == 1) {
                    rea_stamp_rail(g, sm, bx, by, 3, kReaEdgeY7, kReaRailPostsY7);
                    rea_stamp_rail(g, sm, bx, by, 14, kReaEdgeY7, kReaRailPostsY7);
                }
            }
            for (int w = -1; w <= 1; ++w) {
                const int bx = kReaCoreX + w;
                const int by = kReaCoreY + s * d;
                put_bits(g, sm, bx, by, 13, 6, kReaAllBits, rea_mats().rust);
                put_bits(g, sm, bx, by, 13, 7, kReaAllBits, tread);
                if (w == -1) {
                    rea_stamp_rail(g, sm, bx, by, 3, kReaEdgeX0, kReaRailPostsX0);
                    rea_stamp_rail(g, sm, bx, by, 14, kReaEdgeX0, kReaRailPostsX0);
                } else if (w == 1) {
                    rea_stamp_rail(g, sm, bx, by, 3, kReaEdgeX7, kReaRailPostsX7);
                    rea_stamp_rail(g, sm, bx, by, 14, kReaEdgeX7, kReaRailPostsX7);
                }
            }
        }
    }

    const CellType hubMats[4] = {
        rea_mats().ceramic_tile,
        rea_mats().lino,
        rea_mats().door_steel,
        rea_mats().brick,
    };
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        const CellType accent = hubMats[hub & 3];
        for (int dy = -5; dy <= 5; ++dy) {
            for (int dx = -5; dx <= 5; ++dx) {
                if (rea_abs(dx) <= kFastShaftR && rea_abs(dy) <= kFastShaftR)
                    continue;
                for (int wz = 0; wz < 6; ++wz)
                    put_bits(g, sm, cx + dx, cy + dy, 13, wz, kReaAllBits, conc);
                put_bits(g, sm, cx + dx, cy + dy, 13, 6, kReaAllBits, tin);
                put_bits(g, sm, cx + dx, cy + dy, 13, 7, kReaAllBits, rub);
            }
        }
        for (int fz : {2, 13}) {
            for (int d = 4; d <= 10; ++d) {
                put_bits(g, sm, cx + d, cy, fz, 7, kReaWallY34, accent);
                put_bits(g, sm, cx - d, cy, fz, 7, kReaWallY34, accent);
                put_bits(g, sm, cx, cy + d, fz, 7, kReaWallX34, accent);
                put_bits(g, sm, cx, cy - d, fz, 7, kReaWallX34, accent);
            }
        }
        for (int sx : {-5, 5}) {
            for (int sy : {-5, 5}) {
                for (int cz : {4, 15}) {
                    for (int wz = 3; wz <= 6; ++wz)
                        put_bits(g, sm, cx + sx, cy + sy, cz, wz, kReaAllBits,
                                 accent);
                }
            }
        }
    }
}

void rea_stamp_stairs_and_traps(MacroGrid& g, SubField<CellType>& sm,
                                const ReaSeedLayout& lay) {
    const CellType dconc = rea_mats().dirty_concrete;
    const CellType tread = rea_mats().tread;
    const CellType glass = rea_mats().glass;
    const CellType rub = rea_mats().rubber;
    const CellType tin = rea_mats().tin;
    const CellType pipe = rea_mats().pipe_metal;
    const CellType brick = rea_mats().brick;
    const CellType plaster = rea_mats().plaster;
    const CellType rubble = rea_mats().rubble;
    const CellType rust = rea_mats().rust;

    static constexpr int kStairs[4][2] = {
        {48, 22}, {48, 74}, {22, 48}, {74, 48},
    };
    for (const auto& st : kStairs) {
        const int x0 = st[0] - 3;
        const int y0 = st[1] - 2;
        for (int f = 0; f < 5; ++f) {
            const int wz = kReaTierWalkZ[0] + 2 * f;
            const bool goPosX = (f & 1) == 0;
            const int landX = goPosX ? x0 : (x0 + 6);
            if (f > 0) {
                for (int dy = 0; dy < 4; ++dy) {
                    for (int dx = 0; dx < 2; ++dx) {
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 6,
                                 kReaAllBits, dconc);
                        put_bits(g, sm, landX + dx, y0 + dy, wz - 1, 7,
                                 kReaAllBits, tread);
                    }
                }
            }
            const int laneY = goPosX ? y0 : (y0 + 2);
            const int* stepH = (f == 4) ? kReaStepH3 : kReaStepH2;
            for (int t = 0; t < 32; ++t) {
                const int topH = wz * kSubDim + stepH[t];
                const int cs = t >> 3;
                const int inC = t & 7;
                const int fx = goPosX ? (x0 + 2 + cs) : (x0 + 5 - cs);
                const int sx = goPosX ? inC : (7 - inC);
                std::uint64_t colMask = 0ull;
                for (int sy = 0; sy < kSubDim; ++sy)
                    colMask |= std::uint64_t{1} << (sy * kSubDim + sx);
                for (int row = 0; row < 2; ++row) {
                    for (int th = topH - 1; th <= topH; ++th) {
                        const CellType mat = th == topH ? tread : dconc;
                        put_bits(g, sm, fx, laneY + row, wrap_macro(th >> 3),
                                 th & 7, colMask, mat);
                    }
                }
            }
        }
        for (int dy = 0; dy < 4; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                put_bits(g, sm, x0 + 6 + dx, y0 + dy, 13, 6, kReaAllBits, dconc);
                put_bits(g, sm, x0 + 6 + dx, y0 + dy, 13, 7, kReaAllBits, tread);
            }
        }
    }

    static constexpr int kTrapCenters[4][2] = {
        {48, 30}, {48, 66}, {30, 48}, {66, 48},
    };
    for (const auto& tc : kTrapCenters) {
        const int cx = tc[0];
        const int cy = tc[1];
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int x = cx + dx;
                const int y = cy + dy;
                put_bits(g, sm, x, y, 8, 0, kReaAllBits, rub);
                put_bits(g, sm, x, y, 8, 1, kReaAllBits, rub);
                const bool rim = (dx == -1 || dx == 1 || dy == -1 || dy == 1);
                if (rim) {
                    for (int z = 8; z <= 10; ++z) {
                        const CellType wm = z == 10 ? tin : glass;
                        for (int wz = (z == 8 ? 2 : 0); wz < kSubDim; ++wz)
                            put_bits(g, sm, x, y, z, wz, kReaAllBits, wm);
                    }
                }
                if (dx == -1 && dy == -1) {
                    for (int z = 11; z <= 12; ++z)
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, x, y, z, wz, kReaConduit2x2, pipe);
                }
            }
        }
    }

    static constexpr int kDiag[4][2] = {
        { 1,  1}, {-1,  1}, { 1, -1}, {-1, -1},
    };
    for (const auto& dg : kDiag) {
        for (int s = 0; s < 56; ++s) {
            const int sx = dg[0] * (7 * kSubDim + s);
            const int sy = dg[1] * (7 * kSubDim + s);
            const int sz = 14 * kSubDim + (s * 2);
            put_sub(g, sm, kReaCoreX, kReaCoreY, 2, sx, sy, sz, pipe);
            put_sub(g, sm, kReaCoreX, kReaCoreY, 2, sx + dg[0], sy, sz, tin);
            if ((s & 7) == 0)
                put_sub(g, sm, kReaCoreX, kReaCoreY, 2, sx, sy + dg[1], sz + 1,
                        tin);
        }
        for (int d = 8; d <= 12; ++d) {
            const int bx = kReaCoreX + dg[0] * d;
            const int by = kReaCoreY + dg[1] * d;
            put_bits(g, sm, bx, by, 13, 6, kReaAllBits, rust);
            put_bits(g, sm, bx, by, 13, 7, kReaAllBits, tread);
            put_bits(g, sm, bx - dg[0], by, 13, 7, kReaAllBits, tread);
        }
        for (int s = -1; s <= 1; ++s) {
            for (int wz = 0; wz < 4; ++wz) {
                put_bits(g, sm, kReaCoreX + dg[0] * 14 + s,
                         kReaCoreY + dg[1] * 12, 3, wz, kReaWallY34,
                         wz == 3 ? tin : dconc);
                put_bits(g, sm, kReaCoreX + dg[0] * 14 + s,
                         kReaCoreY + dg[1] * 13, 14, wz, kReaWallY34,
                         wz == 3 ? tin : dconc);
            }
        }
    }

    const int sx = kReaCoreX + 14;
    for (int z = 14; z <= 16; ++z) {
        for (int wz = 0; wz < kSubDim; ++wz) {
            put_bits(g, sm, sx, kReaCoreY - 12, z, wz, kReaWallX34,
                     (z == 15 && (wz == 2 || wz == 3)) ? glass : plaster);
            put_bits(g, sm, sx, kReaCoreY + 12, z, wz, kReaWallX34,
                     (z == 15 && (wz == 2 || wz == 3)) ? glass : plaster);
        }
    }
    for (int d = -12; d <= 12; ++d) {
        if (rea_abs(d) <= 1) continue;
        put_bits(g, sm, kReaAuxX + d, kReaAuxY - 11, 13, 6, kReaAllBits, rust);
        put_bits(g, sm, kReaAuxX + d, kReaAuxY - 11, 13, 7, kReaAllBits, tread);
        put_bits(g, sm, kReaAuxX + d, kReaAuxY + 11, 13, 6, kReaAllBits, rust);
        put_bits(g, sm, kReaAuxX + d, kReaAuxY + 11, 13, 7, kReaAllBits, tread);
        put_bits(g, sm, kReaAuxX - 11, kReaAuxY + d, 13, 6, kReaAllBits, rust);
        put_bits(g, sm, kReaAuxX - 11, kReaAuxY + d, 13, 7, kReaAllBits, tread);
        put_bits(g, sm, kReaAuxX + 11, kReaAuxY + d, 13, 6, kReaAllBits, rust);
        put_bits(g, sm, kReaAuxX + 11, kReaAuxY + d, 13, 7, kReaAllBits, tread);
        rea_stamp_rail(g, sm, kReaAuxX + d, kReaAuxY - 11, 14, kReaEdgeY7,
                       kReaRailPostsY7);
        rea_stamp_rail(g, sm, kReaAuxX + d, kReaAuxY + 11, 14, kReaEdgeY0,
                       kReaRailPostsY0);
        rea_stamp_rail(g, sm, kReaAuxX - 11, kReaAuxY + d, 14, kReaEdgeX7,
                       kReaRailPostsX7);
        rea_stamp_rail(g, sm, kReaAuxX + 11, kReaAuxY + d, 14, kReaEdgeX0,
                       kReaRailPostsX0);
    }
    for (int side : {-1, 1}) {
        const int sx0 = kReaAuxX + side * 6;
        for (int dy = -3; dy <= 3; ++dy) {
            for (int z = 3; z <= 5; ++z) {
                const CellType tm = z == 5 ? tin : (dy == 0 ? pipe : dconc);
                put_cell(g, sm, sx0, kReaAuxY + dy, z, tm);
            }
            put_bits(g, sm, sx0 + side, kReaAuxY + dy, 3, 7, kReaAllBits,
                     pipe);
        }
    }
    for (int step = 0; step < 88; ++step) {
        const int topH = 3 * kSubDim + step;
        const int cs = step >> 3;
        const int inC = step & 7;
        const int cx = kReaAuxX - 10 + cs;
        std::uint64_t col = 0ull;
        for (int sy = 0; sy < kSubDim; ++sy)
            col |= std::uint64_t{1} << (sy * kSubDim + inC);
        for (int th = topH - 1; th <= topH; ++th) {
            put_bits(g, sm, cx, kReaAuxY - 12, wrap_macro(th >> 3), th & 7, col,
                     th == topH ? tread : dconc);
            put_bits(g, sm, cx, kReaAuxY + 12, wrap_macro(th >> 3), th & 7, col,
                     th == topH ? tread : dconc);
        }
    }

    for (int d = -20; d <= 20; ++d) {
        for (int side : {-21, 21}) {
            if (d * d + side * side <= 484) {
                put_bits(g, sm, kReaCoreX + d, kReaCoreY + side, 5, 7,
                         kReaWallY34, pipe);
                put_bits(g, sm, kReaCoreX + side, kReaCoreY + d, 5, 7,
                         kReaWallX34, pipe);
                put_bits(g, sm, kReaCoreX + d, kReaCoreY + side, 16, 7,
                         kReaWallY34, pipe);
                put_bits(g, sm, kReaCoreX + side, kReaCoreY + d, 16, 7,
                         kReaWallX34, pipe);
            }
        }
    }

    const int rb = (lay.crackedTrap + 1 + (lay.rubbleBridge & 1)) & 3;
    const int rbx = rb == 2 ? (kReaCoreX - 11) : (rb == 3 ? (kReaCoreX + 11) : kReaCoreX);
    const int rby = rb == 0 ? (kReaCoreY - 11) : (rb == 1 ? (kReaCoreY + 11) : kReaCoreY);
    for (int wz = 0; wz < 4; ++wz) {
        put_bits(g, sm, rbx, rby, 14, wz, kReaFixture4x4,
                 wz == 3 ? rust : rubble);
    }

    if (lay.s1Idx == 0 || lay.s1Idx == 1) {
        const int wx = lay.s1Idx == 0 ? 26 : 70;
        const int y0 = lay.s1Idx == 0 ? 36 : 56;
        const int ventY = y0 + 2;
        for (int y = y0; y <= y0 + 4; ++y) {
            for (int z = 3; z <= 5; ++z) {
                if (z == 5 && y == ventY) {
                    for (int wz = 0; wz < 4; ++wz)
                        put_bits(g, sm, wx, y, z, wz, kReaWallX34, plaster);
                    for (int wz = 4; wz <= 6; ++wz)
                        put_bits(g, sm, wx, y, z, wz, kReaVentX, tread);
                    put_bits(g, sm, wx, y, z, 7, kReaWallX34, brick);
                } else {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        const bool eyeSlit =
                            (z == 4 && y == ventY && (wz == 2 || wz == 3));
                        put_bits(g, sm, wx, y, z, wz, kReaWallX34,
                                 eyeSlit ? glass
                                         : ((y >= y0 + 1 && y <= y0 + 3) ? plaster
                                                                         : brick));
                    }
                }
            }
        }
        const int outX = lay.s1Idx == 0 ? (wx + 1) : (wx - 1);
        put_bits(g, sm, outX, ventY, 3, 0, 0x0000001818000000ull, rubble);
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, outX, ventY, 3, wz, 0x0000000000000303ull, pipe);
    } else {
        const int wy = lay.s1Idx == 2 ? 26 : 70;
        const int x0 = lay.s1Idx == 2 ? 36 : 56;
        const int ventX = x0 + 2;
        for (int x = x0; x <= x0 + 4; ++x) {
            for (int z = 3; z <= 5; ++z) {
                if (z == 5 && x == ventX) {
                    for (int wz = 0; wz < 4; ++wz)
                        put_bits(g, sm, x, wy, z, wz, kReaWallY34, plaster);
                    for (int wz = 4; wz <= 6; ++wz)
                        put_bits(g, sm, x, wy, z, wz, 0x0000005555000000ull,
                                 tread);
                    put_bits(g, sm, x, wy, z, 7, kReaWallY34, brick);
                } else {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        const bool eyeSlit =
                            (z == 4 && x == ventX && (wz == 2 || wz == 3));
                        put_bits(g, sm, x, wy, z, wz, kReaWallY34,
                                 eyeSlit ? glass
                                         : ((x >= x0 + 1 && x <= x0 + 3) ? plaster
                                                                         : brick));
                    }
                }
            }
        }
        const int outY = lay.s1Idx == 2 ? (wy + 1) : (wy - 1);
        put_bits(g, sm, ventX, outY, 3, 0, 0x0000001818000000ull, rubble);
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, ventX, outY, 3, wz, 0x0000000000000303ull, pipe);
    }
}

inline int rea_sleeve_of(const ReaSeedLayout& lay) {
    return (lay.crackedTrap ^ (lay.rubbleBridge << 1)) & 3;
}

void rea_stamp_sleeve_collapse(MacroGrid& g, SubField<CellType>& sm,
                               const ReaSeedLayout& lay) {
    static constexpr int kSeg[4][4] = {
        {54, 58, 15, 17},
        {93, 97, 15, 17},
        {93, 97, 79, 81},
        {30, 34, 79, 81},
    };
    const int seg = rea_sleeve_of(lay);
    const int x0 = kSeg[seg][0];
    const int x1 = kSeg[seg][1];
    const int y0 = kSeg[seg][2];
    const int y1 = kSeg[seg][3];
    for (int z : {3, 14}) {
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    const CellType m = wz < 5 ? rea_mats().rubble_concrete
                                              : rea_mats().tin;
                    put_bits(g, sm, x, y, z, wz, kReaAllBits, m);
                }
            }
        }
    }

    for (int x = 28; x <= 45; ++x) {
        put_bits(g, sm, x, 16, 2, 7, kReaAllBits, rea_mats().tread);
        put_bits(g, sm, x, 15, 2, 7, kReaAllBits, rea_mats().white_ceramic_tile);
        put_bits(g, sm, x, 17, 2, 7, kReaAllBits, rea_mats().white_ceramic_tile);
        for (int wz = 2; wz <= 5; ++wz) {
            put_bits(g, sm, x, 14, 6, wz, kReaEdgeY0, rea_mats().pipe_metal);
            put_bits(g, sm, x, 18, 6, wz, kReaEdgeY7, rea_mats().pipe_metal);
        }
        put_bits(g, sm, x, 14, 4, 6, kReaEdgeY0, rea_mats().tin);
        put_bits(g, sm, x, 18, 4, 6, kReaEdgeY7, rea_mats().tin);
        const bool rib = (x == 31 || x == 35 || x == 39 || x == 43);
        if (rib) {
            for (int y = 14; y <= 18; ++y) {
                put_bits(g, sm, x, y, 7, 6, kReaAllBits, rea_mats().tin);
                put_bits(g, sm, x, y, 7, 7, kReaAllBits, rea_mats().painted_concrete);
            }
            for (int z = 5; z <= 6; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    put_bits(g, sm, x, 14, z, wz, kReaEdgeY0, rea_mats().tin);
                    put_bits(g, sm, x, 18, z, wz, kReaEdgeY7, rea_mats().tin);
                }
            }
        }
    }
}

void rea_stamp_s2_passage(MacroGrid& g, SubField<CellType>& sm) {
    const CellType curb = rea_mats().asphalt;
    const CellType rust = rea_mats().rust;
    const CellType tin = rea_mats().tin;
    const CellType glass = rea_mats().glass;
    const CellType pipe = rea_mats().pipe_metal;
    for (int y = 76; y <= 90; ++y) {
        for (int x : {109, 115}) {
            if (x == 115 && y >= 81 && y <= 85) continue;
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, x, y, 3, wz, kReaAllBits, curb);
        }
    }
    for (int y : {76, 90}) {
        for (int x : {110, 111, 113, 114}) {
            for (int wz = 0; wz < 4; ++wz)
                put_bits(g, sm, x, y, 3, wz, kReaAllBits, curb);
        }
    }
    for (int y = 81; y <= 85; ++y) {
        const bool jamb = (y == 81 || y == 85);
        for (int z = 3; z <= 5; ++z) {
            const CellType m = jamb ? pipe : (((y + z) & 1) == 0 ? rust : tin);
            for (int wz = 0; wz < kSubDim; ++wz) {
                const bool eyeSlit =
                    (z == 4 && y == 83 && (wz == 2 || wz == 3));
                put_bits(g, sm, 115, y, z, wz, kReaWallX34,
                         eyeSlit ? glass : m);
            }
        }
    }
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            const bool rim = (dx == -2 || dx == 2 || dy == -2 || dy == 2);
            if (!rim) continue;
            for (int wz = 0; wz < 3; ++wz)
                put_bits(g, sm, kReaAuxX + dx, kReaAuxY + dy, 3, wz,
                         kReaAllBits, wz == 2 ? tin : curb);
        }
    }
}

void rea_pour_acid_and_traps(World& world, const ReaSeedLayout& lay) {
    const CellType cAcid = rea_mats().acid;
    const CellType cWater = rea_mats().water;
    const CellType cToxic = rea_mats().toxic_gas;

    for (int dy = -13; dy <= 13; ++dy) {
        for (int dx = -13; dx <= 13; ++dx) {
            if (!rea_in_acid_moat(dx, dy)) continue;
            const int x = kReaCoreX + dx;
            const int y = kReaCoreY + dy;
            for (int sz = 0; sz <= 3; ++sz) {
                for (int sy = 0; sy < kSubDim; ++sy) {
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        const int b = (sz << 6) | (sy << 3) | sx;
                        if (world.grid().mask(x, y, 2).test(b)) continue;
                        put_atom(world, x, y, 2, sx, sy, sz, cAcid);
                    }
                }
            }
        }
    }

    static constexpr int kTrapCenters[4][2] = {
        {48, 30}, {48, 66}, {30, 48}, {66, 48},
    };
    for (int ti = 0; ti < 4; ++ti) {
        const int x = kTrapCenters[ti][0];
        const int y = kTrapCenters[ti][1];
        if (ti == lay.crackedTrap) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!world.grid().mask(x + dx, y + dy, 3).empty()) continue;
                    for (int sy = 1; sy < 7; sy += 2)
                        for (int sx = 1; sx < 7; sx += 2)
                            put_atom(world, x + dx, y + dy, 3, sx, sy, 0, cAcid);
                }
            }
            continue;
        }
        for (int z = 8; z <= 9; ++z) {
            const int szLo = z == 8 ? 2 : 0;
            for (int sz = szLo; sz < kSubDim; ++sz) {
                for (int sy = 0; sy < kSubDim; ++sy) {
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        const int b = (sz << 6) | (sy << 3) | sx;
                        if (world.grid().mask(x, y, z).test(b)) continue;
                        put_atom(world, x, y, z, sx, sy, sz, cAcid);
                    }
                }
            }
        }
    }

    for (int dx = -3; dx <= 3; dx += 2) {
        const int x = kReaAuxX + dx;
        const int y = kReaAuxY;
        if (!world.grid().mask(x, y, 3).empty()) continue;
        for (int sy = 0; sy < kSubDim; ++sy)
            for (int sx = 0; sx < kSubDim; ++sx)
                put_atom(world, x, y, 3, sx, sy, 0, cWater);
    }

    static constexpr int kSpillOff[4][2] = {
        {14, 9}, {-9, 14}, {-14, -9}, {9, -14},
    };
    const int spx = kReaCoreX + kSpillOff[lay.quadRot][0];
    const int spy = kReaCoreY + kSpillOff[lay.quadRot][1];
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            for (int sz = 0; sz < 2; ++sz) {
                if (world.grid().mask(spx + dx, spy + dy, 3).test(sz))
                    continue;
                put_atom(world, spx + dx, spy + dy, 3, 1, 1, sz, cAcid);
            }
        }
    }

    for (int y = 78; y <= 88; ++y) {
        for (int x = 111; x <= 113; ++x) {
            for (int sz = 0; sz < 2; ++sz) {
                for (int sy = 0; sy < kSubDim; ++sy) {
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        if (world.grid().mask(x, y, 3).test((sz << 6) | (sy << 3) | sx))
                            continue;
                        put_atom(world, x, y, 3, sx, sy, sz, cAcid);
                    }
                }
            }
        }
    }

    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int px = kReaAuxX + dx;
            const int py = kReaAuxY + dy;
            if (!world.grid().mask(px, py, 3).empty()) continue;
            for (int sz = 0; sz < 2; ++sz) {
                for (int sy = 0; sy < kSubDim; ++sy) {
                    for (int sx = 0; sx < kSubDim; ++sx) {
                        put_atom(world, px, py, 3, sx, sy, sz, cToxic);
                    }
                }
            }
        }
    }
}

void rea_paint_stains(World& world, std::uint32_t salt) {
    const StainRGB grimeStain = stain_of(rea_mats().dirty_concrete, 55);
    std::vector<std::uint32_t> dirty;
    dirty.reserve(32);
    static constexpr int kStainPts[4][2] = {
        {48, 34}, {48, 62}, {34, 48}, {62, 48},
    };
    for (int i = 0; i < 4; ++i) {
        const vec3 origin{
            (static_cast<float>(kStainPts[i][0]) + 0.5f) * kCellSize,
            (static_cast<float>(kStainPts[i][1]) + 0.5f) * kCellSize,
            3.2f * kCellSize};
        (void)stain_splat(world, origin, vec3{0.0f, 0.0f, -0.7f}, 3.6f, 10,
                          grimeStain,
                          hash_u32(salt ^ static_cast<std::uint32_t>(i * 41)),
                          dirty);
    }
}

void rea_clear_decl(std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
}

}

void reactor_declare_rules(World& world, int, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kReactorGravity;
}

void reactor_apply_rules(World& world, int number, std::uint32_t seed) {
    const ReaSeedLayout lay = rea_layout_of(seed, number);
    const std::uint32_t salt =
        hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                 0x5EAC7015u);
    rea_pour_acid_and_traps(world, lay);
    rea_paint_stains(world, salt);
}

void generate_reactor_floor(World& world, int number, std::uint32_t seed) {
    const ReaSeedLayout lay = rea_layout_of(seed, number);
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kReaDimG; ++z)
        for (int y = 0; y < kReaDimG; ++y)
            for (int x = 0; x < kReaDimG; ++x) put_cell(g, sm, x, y, z, kCellAir);

    sm.reserve_pages(240000);
    rea_stamp_shell_and_floors(g, sm, lay.s1Idx);
    rea_stamp_active_core(g, sm);
    rea_stamp_bshu_ring_and_bridges(g, sm);
    rea_stamp_stairs_and_traps(g, sm, lay);
    rea_stamp_sleeve_collapse(g, sm, lay);
    rea_stamp_s2_passage(g, sm);
}

std::uint32_t reactor_doorways(int, std::uint32_t, std::vector<Doorway>& out) {
    const SubMask leafX = rea_wall_section(0);
    const SubMask leafY = rea_wall_section(1);
    std::uint32_t n = 0u;

    for (int t = 0; t < 2; ++t) {
        const std::uint8_t cz = static_cast<std::uint8_t>(kReaTierWalkZ[t]);
        out.push_back(Doorway{rea_w8(kReaCoreX + 14), rea_w8(kReaCoreY), cz, 2u,
                              0u, leafX});
        out.push_back(Doorway{rea_w8(kReaCoreX - 14), rea_w8(kReaCoreY), cz, 2u,
                              0u, leafX});
        out.push_back(Doorway{rea_w8(kReaCoreX), rea_w8(kReaCoreY + 14), cz, 2u,
                              1u, leafY});
        out.push_back(Doorway{rea_w8(kReaCoreX), rea_w8(kReaCoreY - 14), cz, 2u,
                              1u, leafY});
        n += 4u;
    }
    return n;
}

namespace {

template <class Emit>
void rea_room_plan(Emit&& emit) {
    std::int16_t decl[kVerbCount] = {};

    for (int t = 0; t < 2; ++t) {
        const std::uint8_t z0 = static_cast<std::uint8_t>(kReaTierWalkZ[t]);
        const std::uint16_t tag = t == 1 ? kRoomTagHermetic : 0u;
        const RoomBox sectors[4] = {
            RoomBox{34u, 27u, z0, 29u, 7u, 3u},
            RoomBox{34u, 63u, z0, 29u, 7u, 3u},
            RoomBox{27u, 34u, z0, 7u, 29u, 3u},
            RoomBox{63u, 34u, z0, 7u, 29u, 3u},
        };
        for (int si = 0; si < 4; ++si) {
            rea_clear_decl(decl);
            if (t == 1) decl[kVerbShelter] = 20;
            decl[kVerbStore] = 18;
            decl[kVerbSocial] = 12;
            decl[kVerbDrink] = 12;
            emit(&sectors[si], 1, tag, decl, true);
        }
    }

    const RoomBox auxBoxes[4] = {
        RoomBox{100u, 100u, 3u, 11u, 11u, 4u},
        RoomBox{114u, 100u, 3u, 11u, 11u, 4u},
        RoomBox{100u, 114u, 3u, 11u, 11u, 4u},
        RoomBox{114u, 114u, 3u, 11u, 11u, 4u},
    };
    for (int ai = 0; ai < 4; ++ai) {
        rea_clear_decl(decl);
        const std::uint16_t tag = ai == 3 ? kRoomTagHermetic : 0u;
        if (ai == 2) {
            decl[kVerbDrink] = 20;
            decl[kVerbToilet] = 20;
        } else {
            if (ai == 3) decl[kVerbShelter] = 22;
            decl[kVerbStore] = 20;
            decl[kVerbSocial] = 10;
        }
        emit(&auxBoxes[ai], 1, tag, decl, true);
    }

    {
        rea_clear_decl(decl);
        decl[kVerbStore] = 16;
        decl[kVerbSocial] = 10;
        const RoomBox nwUpper{5u, 25u, 14u, 9u, 11u, 3u};
        emit(&nwUpper, 1, 0u, decl, true);
    }

    const RoomBox techCorridors[18] = {
        RoomBox{15u, 28u, 3u, 3u, 19u, 3u},
        RoomBox{15u, 48u, 3u, 3u, 21u, 3u},
        RoomBox{15u, 92u, 3u, 3u, 16u, 3u},
        RoomBox{79u, 28u, 3u, 3u, 19u, 3u},
        RoomBox{79u, 48u, 3u, 3u, 21u, 3u},
        RoomBox{79u, 92u, 3u, 3u, 16u, 3u},
        RoomBox{28u, 15u, 3u, 18u, 3u, 3u},
        RoomBox{51u, 15u, 3u, 18u, 3u, 3u},
        RoomBox{92u, 15u, 3u, 16u, 3u, 3u},
        RoomBox{28u, 79u, 3u, 18u, 3u, 3u},
        RoomBox{51u, 79u, 3u, 18u, 3u, 3u},
        RoomBox{92u, 79u, 3u, 16u, 3u, 3u},
        RoomBox{111u, 25u, 3u, 3u, 47u, 3u},
        RoomBox{25u, 111u, 3u, 47u, 3u, 3u},
        RoomBox{79u, 25u, 14u, 3u, 47u, 3u},
        RoomBox{25u, 15u, 14u, 47u, 3u, 3u},
        RoomBox{25u, 79u, 14u, 47u, 3u, 3u},
        RoomBox{15u, 48u, 14u, 3u, 24u, 3u},
    };
    rea_clear_decl(decl);
    decl[kVerbStore] = 8;
    for (int ci = 0; ci < 18; ++ci) emit(&techCorridors[ci], 1, 0u, decl, false);
}

}

std::uint32_t reactor_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t n = 0u;
    rea_room_plan([&](const RoomBox* boxes, int count, std::uint16_t tag,
                      const std::int16_t* decl, bool claimed) {
        const std::uint16_t owner =
            claimed ? floor_room_owner(seed, number, n, tag) : 0u;
        if (room_declare(out, boxes, count, tag, owner, decl) != kNoRoom) ++n;
    });
    return n;
}

namespace {

inline constexpr int kReaFootSubs[5][2] = {{4, 4}, {2, 2}, {6, 2}, {2, 6}, {6, 6}};
inline constexpr int kReaMobLoZ = 1;
inline constexpr int kReaMobBlock = 8;
inline constexpr int kReaMobTries = 16;
inline constexpr int kReaMobPerBlock = 3;
inline constexpr int kReaLiftClear = 8;

void rea_shift(const int (&a)[3], const GravityFrame& gf, int up, int ta, int tb,
               int (&out)[3]) {
    out[0] = a[0];
    out[1] = a[1];
    out[2] = a[2];
    out[gf.axis] += gf.upSign * up;
    out[gf.tanA] += ta;
    out[gf.tanB] += tb;
}

bool rea_solid(const MacroGrid& g, const int (&a)[3]) {
    const int n = kMacroDim * kSubDim;
    const int x = wrapi(a[0], n);
    const int y = wrapi(a[1], n);
    const int z = wrapi(a[2], n);
    return g.mask(x / kSubDim, y / kSubDim, z / kSubDim)
        .test(sub_bit(x % kSubDim, y % kSubDim, z % kSubDim));
}

bool rea_slab_free(const MacroGrid& g, const GravityFrame& gf,
                   const int (&foot)[3], int up, int w) {
    for (int j = -w / 2; j <= w / 2; ++j)
        for (int i = -w / 2; i <= w / 2; ++i) {
            int p[3];
            rea_shift(foot, gf, up, i, j, p);
            if (rea_solid(g, p)) return false;
        }
    return true;
}

bool rea_foot_ok(const World& world, const GravityFrame& gf,
                 const int (&foot)[3]) {
    const MacroGrid& g = world.grid();
    int p[3];
    rea_shift(foot, gf, -1, 0, 0, p);
    if (rea_solid(g, foot) || !rea_solid(g, p)) return false;
    int support = 0;
    for (int j = -2; j < 2; ++j)
        for (int i = -2; i < 2; ++i) {
            rea_shift(foot, gf, -1, i, j, p);
            if (rea_solid(g, p)) ++support;
        }
    if (support < 12) return false;
    const int n = kMacroDim * kSubDim;
    const int x = wrapi(foot[0], n);
    const int y = wrapi(foot[1], n);
    const int z = wrapi(foot[2], n);
    return sub_material_at(world, x / kSubDim, y / kSubDim, z / kSubDim,
                           x % kSubDim, y % kSubDim, z % kSubDim) == kCellAir;
}

bool rea_body_free(const MacroGrid& g, const GravityFrame& gf,
                   const int (&foot)[3]) {
    for (int k = 0; k < 8; ++k)
        if (!rea_slab_free(g, gf, foot, k, 4)) return false;
    return true;
}

std::uint16_t rea_free_box(const MacroGrid& g, const GravityFrame& gf,
                           const int (&foot)[3]) {
    std::uint16_t best = 0;
    int bestScore = 0;
    for (int w = 8; w >= 4; --w) {
        int h = 0;
        while (h < 16 && rea_slab_free(g, gf, foot, h, w)) ++h;
        if (h < 4) continue;
        const int score = std::min(2 * w, h);
        if (score > bestScore) {
            bestScore = score;
            best = spawn_fit(w, h);
        }
    }
    return best;
}

template <class Take>
void rea_column_feet(const World& world, const GravityFrame& gf, int ca, int cb,
                     int sa, int sb, int hLo, int hHi, Take&& take) {
    const MacroGrid& g = world.grid();
    for (int s = 0; s <= hHi - hLo; ++s) {
        const int h = gf.upSign > 0 ? hLo + s : hHi - s;
        int c[3];
        c[gf.tanA] = wrap_macro(ca);
        c[gf.tanB] = wrap_macro(cb);
        c[gf.axis] = wrap_macro(h);
        const SubMask& m = g.mask(c[0], c[1], c[2]);
        if (m.full()) continue;
        const int kEnd = m.empty() ? 1 : kSubDim;
        for (int k = 0; k < kEnd; ++k) {
            int foot[3];
            foot[gf.tanA] = c[gf.tanA] * kSubDim + sa;
            foot[gf.tanB] = c[gf.tanB] * kSubDim + sb;
            foot[gf.axis] =
                c[gf.axis] * kSubDim + (gf.upSign > 0 ? k : kSubDim - 1 - k);
            if (rea_foot_ok(world, gf, foot) && take(foot)) return;
        }
    }
}

bool rea_near_lift(int ca, int cb, int r) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0, hb = 0;
        fast_hub_cell(hub, ha, hb);
        const int da = wrap_delta(static_cast<int>(ha), ca, kMacroDim);
        const int db = wrap_delta(static_cast<int>(hb), cb, kMacroDim);
        if (std::abs(da) <= r && std::abs(db) <= r) return true;
    }
    return false;
}

bool rea_box_has(const RoomBox& b, const int (&c)[3]) {
    const int lo[3] = {b.x, b.y, b.z};
    const int size[3] = {b.sx, b.sy, b.sz};
    for (int i = 0; i < 3; ++i)
        if (wrapi(c[i] - lo[i], kMacroDim) >= size[i]) return false;
    return true;
}

std::uint32_t rea_box_points(const World& world, const GravityFrame& gf,
                             const RoomBox& b, std::uint32_t salt,
                             SpawnPoints& out) {
    const int lo[3] = {b.x, b.y, b.z};
    const int size[3] = {b.sx, b.sy, b.sz};
    const int na = size[gf.tanA];
    const int nb = size[gf.tanB];
    const int hLo = lo[gf.axis];
    const int hHi = lo[gf.axis] + size[gf.axis] - 1;
    std::uint32_t placed = 0;
    for (int bj = 0; bj < nb; bj += 2) {
        for (int bi = 0; bi < na; bi += 2) {
            const std::uint32_t h = hash3(salt, static_cast<std::uint32_t>(bi),
                                          static_cast<std::uint32_t>(bj));
            bool done = false;
            for (std::uint32_t t = 0; t < 4u && !done; ++t) {
                const std::uint32_t q = (h + t) & 3u;
                const int i = bi + static_cast<int>(q & 1u);
                const int j = bj + static_cast<int>(q >> 1);
                if (i >= na || j >= nb) continue;
                const int ca = lo[gf.tanA] + i;
                const int cb = lo[gf.tanB] + j;
                if (rea_near_lift(ca, cb, kFastShaftR)) continue;
                for (const auto& s : kReaFootSubs) {
                    if (done) break;
                    rea_column_feet(world, gf, ca, cb, s[0], s[1], hLo, hHi,
                                    [&](const int (&foot)[3]) {
                                        if (!rea_body_free(world.grid(), gf, foot))
                                            return false;
                                        if (spawn_point(out,
                                                        place_of_atoms(foot[0], foot[1],
                                                                       foot[2]),
                                                        SpawnWho::Resident))
                                            ++placed;
                                        done = true;
                                        return true;
                                    });
                }
            }
        }
    }
    return placed;
}

bool rea_sealed_core(int ca, int cb) {
    return rea_in_active_core(wrap_delta(kReaCoreX, ca, kReaDimG),
                              wrap_delta(kReaCoreY, cb, kReaDimG));
}

std::uint32_t rea_mob_points(const World& world, const GravityFrame& gf,
                             const std::vector<RoomBox>& living, int s1Idx,
                             std::uint32_t salt, SpawnPoints& out) {
    const int blocks = kMacroDim / kReaMobBlock;
    std::uint32_t placed = 0;
    for (int bj = 0; bj < blocks; ++bj) {
        for (int bi = 0; bi < blocks; ++bi) {
            int heights[kReaMobPerBlock] = {};
            int got = 0;
            const std::uint32_t h0 = hash3(salt, static_cast<std::uint32_t>(bi),
                                           static_cast<std::uint32_t>(bj));
            for (std::uint32_t t = 0; t < kReaMobTries && got < kReaMobPerBlock; ++t) {
                const std::uint32_t h = hash_u32(h0 + t * 0x9E3779B9u);
                const int ca = bi * kReaMobBlock + static_cast<int>(h & 7u);
                const int cb = bj * kReaMobBlock + static_cast<int>((h >> 3) & 7u);
                if (rea_near_lift(ca, cb, kReaLiftClear - 1)) continue;
                if (rea_sealed_core(ca, cb)) continue;
                rea_column_feet(
                    world, gf, ca, cb, 4, 4, kReaMobLoZ, kReaDomeTopZ,
                    [&](const int (&foot)[3]) {
                        const int fc[3] = {wrapi(foot[0] >> 3, kMacroDim),
                                           wrapi(foot[1] >> 3, kMacroDim),
                                           wrapi(foot[2] >> 3, kMacroDim)};
                        if (!rea_is_open(fc[0], fc[1], fc[2], s1Idx) ||
                            rea_in_secret_s1(fc[0], fc[1], fc[2], s1Idx))
                            return false;
                        for (const RoomBox& b : living)
                            if (rea_box_has(b, fc)) return false;
                        for (int q = 0; q < got; ++q)
                            if (std::abs(heights[q] - fc[gf.axis]) < 2) return false;
                        const std::uint16_t fit = rea_free_box(world.grid(), gf, foot);
                        if (fit == 0) return false;
                        if (spawn_point(out, place_of_atoms(foot[0], foot[1], foot[2]),
                                        SpawnWho::Mob, fit))
                            ++placed;
                        heights[got++] = fc[gf.axis];
                        return got >= kReaMobPerBlock;
                    });
            }
        }
    }
    return placed;
}

}

std::uint32_t reactor_points(const World& world, int number, std::uint32_t seed,
                             SpawnPoints& out) {
    const GravityFrame gf = regime_frame(kReactorGravity);
    const std::uint32_t salt = rea_seed_salt(seed, number) ^ 0x7015F00Du;
    std::vector<RoomBox> living;
    std::uint32_t residents = 0;
    std::uint32_t rooms = 0;
    std::uint32_t roomsWith = 0;
    rea_room_plan([&](const RoomBox* boxes, int count, std::uint16_t,
                      const std::int16_t*, bool claimed) {
        std::uint32_t n = 0;
        for (int i = 0; i < count; ++i) {
            n += rea_box_points(world, gf, boxes[i],
                                hash3(salt, rooms, static_cast<std::uint32_t>(i)), out);
            if (claimed) living.push_back(boxes[i]);
        }
        residents += n;
        ++rooms;
        if (n != 0) ++roomsWith;
    });
    const std::uint32_t mobs = rea_mob_points(
        world, gf, living, rea_layout_of(seed, number).s1Idx, salt, out);
    std::printf("[reactor] точки: жителей %u в %u комнатах из %u, мобов %u\n", residents,
                roomsWith, rooms, mobs);
    return residents + mobs;
}

}
