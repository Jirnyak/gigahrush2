#include "game/floors/slaughterhouse/slaughterhouse.h"

#include "core/rng.h"
#include "core/wrap.h"
#include "world/destruct.h"
#include "world/lattice.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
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

struct SlaMats {
    CellType acid;
    CellType asbestos_slate;
    CellType asphalt;
    CellType blood;
    CellType concrete;
    CellType dirty_concrete;
    CellType door_hermetic;
    CellType flesh;
    CellType glass;
    CellType painted_concrete;
    CellType pipe_metal;
    CellType plaster;
    CellType plastic;
    CellType rubber_floor;
    CellType rust;
    CellType terrazzo;
    CellType tin;
    CellType ceramic;
    CellType ceramic_tile;
    CellType white_ceramic_tile;
    CellType rubble_wood;
    CellType slab_tan;
    CellType tread;
    CellType wood;
};

const SlaMats& sla_mats() {
    static const SlaMats m{
        material_row("acid"),
        material_row("asbestos_slate"),
        material_row("asphalt"),
        material_row("blood"),
        material_row("concrete"),
        material_row("dirty_concrete"),
        material_row("door_hermetic"),
        material_row("flesh"),
        material_row("glass"),
        material_row("painted_concrete"),
        material_row("pipe_metal"),
        material_row("plaster"),
        material_row("plastic"),
        material_row("rubber_floor"),
        material_row("rust"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("ceramic"),
        material_row("ceramic_tile"),
        material_row("white_ceramic_tile"),
        material_row("rubble_wood"),
        material_row("slab_tan"),
        material_row("tread"),
        material_row("wood")};
    return m;
}

inline constexpr int kSlaDim = kMacroDim;
inline constexpr int kSlaTierCount = 2;
inline constexpr int kSlaTierWalkZ[kSlaTierCount] = {3, 12};
inline constexpr int kSlaHighWalkZ = 18;
inline constexpr int kSlaRoomH = 3;
inline constexpr int kSlaVaultTopZ = 26;
inline constexpr int kSlaLiftHalf = 5;

inline constexpr int kSlaSpineX[2] = {16, 80};
inline constexpr int kSlaLiftY[2] = {16, 80};
inline constexpr int kSlaNaveCenterX[2] = {48, 112};
inline constexpr int kSlaNaveHalfW = 26;
inline constexpr int kSlaTroughX[4] = {36, 60, 100, 124};
inline constexpr int kSlaVatY[4] = {16, 48, 80, 112};
inline constexpr int kSlaMonorailX[6] = {30, 48, 66, 94, 112, 2};
inline constexpr int kSlaChutePos[4][2] = {
    {48,  32},
    {48,  96},
    {112, 32},
    {112, 96},
};

inline constexpr std::uint64_t kSlaAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kSlaGrateBars = 0xFF81A58181A581FFull;
inline constexpr std::uint64_t kSlaWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kSlaWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kSlaEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kSlaEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kSlaEdgeX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kSlaEdgeX7 = 0x8080808080808080ull;
inline constexpr std::uint64_t kSlaPostsY0 = 0x0000000000000099ull;
inline constexpr std::uint64_t kSlaPostsY7 = 0x9900000000000000ull;
inline constexpr std::uint64_t kSlaPostsX0 = 0x0100000101000001ull;
inline constexpr std::uint64_t kSlaPostsX7 = 0x8000008080000080ull;
inline constexpr std::uint64_t kSlaFixture4x4 = 0x00003C3C3C3C0000ull;
inline constexpr std::uint64_t kSlaRailY = 0x1818181818181818ull;
inline constexpr std::uint64_t kSlaHook2x2 = 0x0000001818000000ull;
inline constexpr std::uint64_t kSlaThinHook = 0x0000001800000000ull;
inline constexpr std::uint64_t kSlaCarcass = 0x003C7E7E7E7E3C00ull;
inline constexpr std::uint64_t kSlaDiagMain = 0xC0E070381C0E0703ull;

inline constexpr int kSlaStepH[32] = {
    0, 0, 1, 1, 2, 2, 3, 3,
    4, 4, 5, 5, 6, 6, 7, 8,
    9, 9, 10, 10, 11, 11, 12, 12,
    13, 13, 14, 14, 15, 16, 17, 17,
};

inline std::uint8_t sla_w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask sla_wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kSlaWallX34 : kSlaWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

enum : std::uint8_t {
    kSlaRoleVetAirlock = 0,
    kSlaRoleColdVault = 1,
    kSlaRoleVetLab = 2,
    kSlaRoleButcherDock = 3,
    kSlaRoleGuardPost = 4,
};

struct SlaSideChamber {
    int cx;
    int cy;
    int doorDirX;
    std::uint8_t roleLow;
    std::uint8_t roleHigh;
};

inline constexpr SlaSideChamber kSlaChambers[8] = {
    {16,  38, +1, kSlaRoleColdVault,   kSlaRoleVetLab},
    {16,  56, -1, kSlaRoleButcherDock, kSlaRoleGuardPost},
    {16, 102, +1, kSlaRoleColdVault,   kSlaRoleVetLab},
    {16, 120, -1, kSlaRoleButcherDock, kSlaRoleGuardPost},
    {80,  38, +1, kSlaRoleButcherDock, kSlaRoleGuardPost},
    {80,  56, -1, kSlaRoleColdVault,   kSlaRoleVetLab},
    {80, 102, +1, kSlaRoleButcherDock, kSlaRoleGuardPost},
    {80, 120, -1, kSlaRoleColdVault,   kSlaRoleVetLab},
};

struct SlaSecretChamber {
    int cx;
    int cy;
    int openDirX;
};

inline constexpr SlaSecretChamber kSlaS1Candidates[4] = {
    {16,  47, +1},
    {80, 111, +1},
    {16, 111, -1},
    {80,  47, -1},
};

struct SlaPlan {
    std::uint32_t salt = 0;
    std::uint32_t deckSalt = 0;
    int qTheme[4] = {0, 1, 2, 3};
    int s1Pick[2] = {0, 1};
    int s2Pick = 2;
    int crackedVatIdx = 0;
    int chuteSlideDir[4] = {1, -1, -1, 1};
    int sluiceSection[4] = {3, 3, 3, 3};
};

SlaPlan sla_build_plan(std::uint32_t seed, int number) {
    SlaPlan p{};
    p.salt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                      0x51A06130u);
    if (p.salt == 0u) p.salt = 0x51A06130u;
    for (int i = 3; i > 0; --i) {
        const int j = static_cast<int>(
            hash_u32(p.salt ^ static_cast<std::uint32_t>(i * 97)) %
            static_cast<std::uint32_t>(i + 1));
        std::swap(p.qTheme[i], p.qTheme[j]);
    }
    p.s1Pick[0] = static_cast<int>(p.salt & 3u);
    p.s1Pick[1] = (p.s1Pick[0] + 1 + static_cast<int>((p.salt >> 2) % 3u)) & 3;
    int rem[2] = {0, 0};
    int remN = 0;
    for (int k = 0; k < 4; ++k) {
        if (k != p.s1Pick[0] && k != p.s1Pick[1]) rem[remN++] = k;
    }
    p.s2Pick = rem[((p.salt >> 4) & 1u) != 0u ? 1 : 0];
    p.crackedVatIdx = static_cast<int>((p.salt >> 5) & 15u);
    for (int i = 0; i < 4; ++i) {
        p.chuteSlideDir[i] = (((p.salt >> (10 + i)) & 1u) != 0u) ? 1 : -1;
    }
    p.deckSalt = hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                          0x51A0DE70u);
    if (p.deckSalt == 0u) p.deckSalt = 0x51A0DE70u;
    for (int i = 0; i < 4; ++i) {
        p.sluiceSection[i] =
            static_cast<int>((p.deckSalt >> (14 + 3 * i)) & 7u);
    }
    return p;
}

int sla_min_dist(int c, const int (&axes)[2], int& outSigned) {
    const int d0 = wrap_delta(axes[0], c, kSlaDim);
    const int d1 = wrap_delta(axes[1], c, kSlaDim);
    const int a0 = std::abs(d0);
    const int a1 = std::abs(d1);
    if (a0 <= a1) {
        outSigned = d0;
        return a0;
    }
    outSigned = d1;
    return a1;
}

bool sla_is_trough(int x, int y) {
    const int wx = wrap_macro(x);
    for (int tx : kSlaTroughX) {
        if (wx == wrap_macro(tx)) {
            const int ym = wrap_macro(y) & 15;
            return ym != 0;
        }
    }
    return false;
}

bool sla_is_trough_grate(int x, int y) {
    const int wx = wrap_macro(x);
    for (int tx : kSlaTroughX) {
        if (wx == wrap_macro(tx)) {
            return (wrap_macro(y) & 15) == 0;
        }
    }
    return false;
}

inline constexpr int kSlaSluiceSections = 8;

bool sla_sluis_open_at(const SlaPlan& plan, int x, int y) {
    const int wx = wrap_macro(x);
    for (int ti = 0; ti < 4; ++ti) {
        if (wx != wrap_macro(kSlaTroughX[ti])) continue;
        return static_cast<int>((wrap_macro(y) / 16) % kSlaSluiceSections) ==
               plan.sluiceSection[ti];
    }
    return false;
}

bool sla_deck_broken(const SlaPlan& plan, int kind, int i) {
    return (hash_u32(plan.deckSalt ^
                     (static_cast<std::uint32_t>(kind * 29 + i + 1) *
                      0x9E3779B9u)) &
            3u) == 0u;
}

int sla_nave_ceil_z(int x) {
    int sx = 0;
    const int dx = sla_min_dist(x, kSlaNaveCenterX, sx);
    if (dx > kSlaNaveHalfW) return 0;
    const int drop = (dx * dx * 8) / (kSlaNaveHalfW * kSlaNaveHalfW);
    return 24 - drop;
}

bool sla_in_lift_hub(int x, int y, int z) {
    if (z < 3 || z > 21) return false;
    int sx = 0, sy = 0;
    const int dx = sla_min_dist(x, kSlaSpineX, sx);
    const int dy = sla_min_dist(y, kSlaLiftY, sy);
    return dx <= kSlaLiftHalf && dy <= kSlaLiftHalf;
}

bool sla_in_spine_void(const SlaPlan& plan, int x, int y, int z) {
    if (z < 3 || z > 21) return false;
    int sx = 0;
    const int dx = sla_min_dist(x, kSlaSpineX, sx);
    if (dx > 5) return false;
    int sy = 0;
    const int dy = sla_min_dist(y, kSlaLiftY, sy);
    if (dy <= 14 && dx <= 4 && z <= 21) return true;
    for (const SlaSideChamber& sc : kSlaChambers) {
        if (std::abs(wrap_delta(sc.cx, x, kSlaDim)) <= 5 &&
            std::abs(wrap_delta(sc.cy, y, kSlaDim)) <= 4 && z <= 16)
            return true;
    }
    for (int si = 0; si < 3; ++si) {
        const int pick = si < 2 ? plan.s1Pick[si] : plan.s2Pick;
        const SlaSecretChamber& ss = kSlaS1Candidates[pick];
        const int dxS = wrap_delta(ss.cx, x, kSlaDim);
        const bool inDepth = ss.openDirX > 0 ? (dxS >= -1 && dxS <= 5)
                                             : (dxS >= -5 && dxS <= 1);
        if (inDepth && std::abs(wrap_delta(ss.cy, y, kSlaDim)) <= 1 &&
            z >= 3 && z <= 5)
            return true;
    }
    return false;
}

bool sla_in_void(const SlaPlan& plan, int x, int y, int z) {
    if (z <= 0 || z >= kSlaVaultTopZ - 1) return false;
    if (sla_in_lift_hub(x, y, z)) return true;
    if (sla_in_spine_void(plan, x, y, z)) return true;

    const int ceilZ = sla_nave_ceil_z(x);
    if (ceilZ > 0 && z < ceilZ) {
        if (z <= 2) return false;
        return true;
    }
    return false;
}

void sla_stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kSlaWallX34 : kSlaWallY34;
    for (int wz = 0; wz < kSubDim; ++wz) put_bits(g, sm, x, y, z, wz, pat, mat);
}

void sla_stamp_catwalk(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                       int walkZ, bool solidDeck) {
    const int fz = walkZ - 1;
    const std::uint64_t topBits = solidDeck ? kSlaAllBits : kSlaGrateBars;
    put_bits(g, sm, x, y, fz, 6,
             solidDeck ? kSlaAllBits : (kSlaGrateBars & (kSlaEdgeY0 | kSlaEdgeY7)),
             sla_mats().rust);
    put_bits(g, sm, x, y, fz, 7, topBits, sla_mats().tread);
}

void sla_stamp_fragile_wood_deck(MacroGrid& g, SubField<CellType>& sm, int x,
                                 int y, int walkZ) {
    put_bits(g, sm, x, y, walkZ - 1, 7, kSlaAllBits, sla_mats().wood);
}

void sla_stamp_broken_wood_deck(MacroGrid& g, SubField<CellType>& sm, int x,
                                int y, int walkZ) {
    put_bits(g, sm, x, y, walkZ - 1, 6, kSlaEdgeY0 | kSlaEdgeY7,
             sla_mats().rubble_wood);
    put_bits(g, sm, x, y, walkZ - 1, 7,
             kSlaGrateBars & (kSlaEdgeY0 | kSlaEdgeY7),
             sla_mats().rubble_wood);
}

void sla_stamp_rail(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                    int walkZ, std::uint64_t edgeBits,
                    std::uint64_t postBits) {
    put_bits(g, sm, x, y, walkZ, 0, edgeBits, sla_mats().rust);
    put_bits(g, sm, x, y, walkZ, 1, postBits, sla_mats().pipe_metal);
    put_bits(g, sm, x, y, walkZ, 2, postBits, sla_mats().pipe_metal);
    put_bits(g, sm, x, y, walkZ, 3, edgeBits, sla_mats().tin);
}

void sla_stamp_pendant(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                       int lampZ, int topZ) {
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, lampZ, wz, kSlaFixture4x4, sla_mats().tin);
    for (int z = lampZ + 1; z < topZ; ++z)
        for (int wz = 0; wz < kSubDim; ++wz)
            put_bits(g, sm, x, y, z, wz, kSlaHook2x2, sla_mats().pipe_metal);
}

void sla_stamp_solid_shell(MacroGrid& g, SubField<CellType>& sm,
                           const SlaPlan& plan) {
    for (int z = 0; z < kSlaVaultTopZ; ++z) {
        for (int y = 0; y < kSlaDim; ++y) {
            for (int x = 0; x < kSlaDim; ++x) {
                if (sla_in_void(plan, x, y, z)) continue;
                if (z == 2 && sla_in_void(plan, x, y, 3)) {
                    if (sla_is_trough(x, y)) {
                        for (int wz = 0; wz <= 3; ++wz)
                            put_bits(g, sm, x, y, 2, wz, kSlaAllBits,
                                     sla_mats().concrete);
                        put_bits(g, sm, x, y, 2, 4, kSlaAllBits,
                                 sla_mats().asphalt);
                        put_bits(g, sm, x, y, 2, 5, kSlaAllBits,
                                 sla_mats().asphalt);
                        continue;
                    }
                    if (sla_is_trough_grate(x, y)) {
                        for (int wz = 0; wz <= 3; ++wz)
                            put_bits(g, sm, x, y, 2, wz, kSlaAllBits,
                                     sla_mats().concrete);
                        put_bits(g, sm, x, y, 2, 4, kSlaAllBits,
                                 sla_mats().asphalt);
                        put_bits(g, sm, x, y, 2, 5, kSlaAllBits,
                                 sla_mats().asphalt);
                        if (sla_sluis_open_at(plan, x, y))
                            put_bits(g, sm, x, y, 2, 6,
                                     kSlaGrateBars &
                                         (kSlaEdgeY0 | kSlaEdgeY7),
                                     sla_mats().rubble_wood);
                        else
                            put_bits(g, sm, x, y, 2, 7, kSlaGrateBars,
                                     sla_mats().tread);
                        continue;
                    }
                    put_cell(g, sm, x, y, 2, sla_mats().concrete);
                    const int crackTx = kSlaTroughX[plan.crackedVatIdx / 4];
                    const int crackVy = kSlaVatY[plan.crackedVatIdx % 4];
                    const bool nearCrack =
                        std::abs(wrap_delta(crackTx, x, kSlaDim)) <= 3 &&
                        std::abs(wrap_delta(crackVy, y, kSlaDim)) <= 3;
                    const SlaSecretChamber& s2 = kSlaS1Candidates[plan.s2Pick];
                    const int dxS2 = wrap_delta(s2.cx, x, kSlaDim);
                    const bool nearS2Acid =
                        (s2.openDirX > 0 ? (dxS2 >= -1 && dxS2 <= 7)
                                         : (dxS2 >= -7 && dxS2 <= 1)) &&
                        std::abs(wrap_delta(s2.cy, y, kSlaDim)) <= 2;
                    if (nearCrack || nearS2Acid) {
                        for (int wz = 0; wz < kSubDim; ++wz)
                            put_bits(g, sm, x, y, 2, wz, kSlaAllBits,
                                     sla_mats().asphalt);
                        continue;
                    }
                    int sx = 0;
                    const int dxSpine = sla_min_dist(x, kSlaSpineX, sx);
                    const bool stealthFlank = (dxSpine >= 6 && dxSpine <= 8);
                    const bool seam = ((x & 3) == 0) || ((y & 3) == 0);
                    const CellType topMat = stealthFlank
                        ? sla_mats().rubber_floor
                        : (seam ? sla_mats().dirty_concrete : sla_mats().concrete);
                    put_bits(g, sm, x, y, 2, 7, kSlaAllBits, topMat);
                    continue;
                }
                CellType mat = sla_mats().concrete;
                const int qid = ((x >= 64) ? 1 : 0) + ((y >= 64) ? 2 : 0);
                const int theme = plan.qTheme[qid];
                if (z >= 17) {
                    const bool truss = ((y & 3) == 0);
                    mat = truss ? sla_mats().rust : sla_mats().asbestos_slate;
                } else if (z >= 3) {
                    const bool course = ((z & 3) == 0);
                    if (theme == 0)
                        mat = course ? sla_mats().rust : sla_mats().dirty_concrete;
                    else if (theme == 1)
                        mat = course ? sla_mats().asphalt : sla_mats().dirty_concrete;
                    else if (theme == 2)
                        mat = course ? sla_mats().tin : sla_mats().asbestos_slate;
                    else
                        mat = course ? sla_mats().rust : sla_mats().painted_concrete;
                }
                put_cell(g, sm, x, y, z, mat);
            }
        }
    }
    for (int nx : kSlaNaveCenterX) {
        for (int y = 4; y < kSlaDim; y += 16) {
            for (int wz = 0; wz < 4; ++wz) {
                put_bits(g, sm, nx - 5, y, 3, wz, kSlaEdgeX7,
                         sla_mats().dirty_concrete);
                put_bits(g, sm, nx + 5, y, 3, wz, kSlaEdgeX0,
                         sla_mats().dirty_concrete);
            }
        }
    }
    for (int sx : kSlaSpineX) {
        for (int y = 0; y < kSlaDim; ++y) {
            put_bits(g, sm, sx + 6, y, 3, 0, kSlaEdgeX0, sla_mats().dirty_concrete);
            put_bits(g, sm, sx - 6, y, 3, 0, kSlaEdgeX7, sla_mats().dirty_concrete);
            if ((y & 3) == 0) {
                put_bits(g, sm, sx + 6, y, 5, 6, kSlaEdgeX0, sla_mats().pipe_metal);
                put_bits(g, sm, sx - 6, y, 5, 6, kSlaEdgeX7, sla_mats().pipe_metal);
            }
        }
    }
}

void sla_stamp_lift_airlocks(MacroGrid& g, SubField<CellType>& sm) {
    const int hw = kSlaLiftHalf;
    const int inW = hw - 1;
    for (int ay : kSlaLiftY) {
        for (int ax : kSlaSpineX) {
            for (int t = 0; t < kSlaTierCount; ++t) {
                const int wz0 = kSlaTierWalkZ[t];
                const int fz = wz0 - 1;
                const int ceilZ = wz0 + kSlaRoomH;
                for (int dy = -inW; dy <= inW; ++dy) {
                    for (int dx = -inW; dx <= inW; ++dx) {
                        if (dx >= -kFastShaftR && dx <= kFastShaftR &&
                            dy >= -kFastShaftR && dy <= kFastShaftR)
                            continue;
                        if (t == 1)
                            put_cell(g, sm, ax + dx, ay + dy, fz,
                                     sla_mats().concrete);
                        const bool drain = (dx == 0 || dy == 0);
                        put_bits(g, sm, ax + dx, ay + dy, fz, 7, kSlaAllBits,
                                 drain ? sla_mats().tread : sla_mats().terrazzo);
                        put_cell(g, sm, ax + dx, ay + dy, ceilZ,
                                 sla_mats().concrete);
                    }
                }
                for (int sy : {-hw, hw}) {
                    for (int sx : {-hw, hw}) {
                        for (int z = fz; z <= ceilZ; ++z)
                            put_cell(g, sm, ax + sx, ay + sy, z,
                                     (z & 3) == 0 ? sla_mats().rust
                                                  : sla_mats().concrete);
                    }
                }
                for (int d = -inW; d <= inW; ++d) {
                    put_cell(g, sm, ax + hw, ay + d, fz, sla_mats().concrete);
                    put_cell(g, sm, ax - hw, ay + d, fz, sla_mats().concrete);
                    put_cell(g, sm, ax + d, ay + hw, fz, sla_mats().concrete);
                    put_cell(g, sm, ax + d, ay - hw, fz, sla_mats().concrete);
                    for (int z = wz0; z <= ceilZ; ++z) {
                        const bool isDoor = (d == 0) && (z == wz0 || z == wz0 + 1);
                        const bool isLintel = (d == 0) && (z == wz0 + 2);
                        const bool isWin =
                            (z == wz0 + 1) && (d == -3 || d == -2 || d == 2 || d == 3);
                        const CellType wMat = z == ceilZ
                            ? sla_mats().concrete
                            : (isLintel ? sla_mats().door_hermetic
                                        : (isWin ? sla_mats().glass
                                                 : sla_mats().dirty_concrete));
                        if (!isDoor) {
                            sla_stamp_thin_wall(g, sm, ax + hw, ay + d, z, 0, wMat);
                            sla_stamp_thin_wall(g, sm, ax - hw, ay + d, z, 0, wMat);
                            sla_stamp_thin_wall(g, sm, ax + d, ay + hw, z, 1, wMat);
                            sla_stamp_thin_wall(g, sm, ax + d, ay - hw, z, 1, wMat);
                        }
                    }
                }
            }
        }
    }
}

void sla_stamp_side_chambers(MacroGrid& g, SubField<CellType>& sm) {
    for (const SlaSideChamber& sc : kSlaChambers) {
        for (int t = 0; t < kSlaTierCount; ++t) {
            const int wz0 = kSlaTierWalkZ[t];
            const int fz = wz0 - 1;
            const int ceilZ = wz0 + kSlaRoomH;
            const std::uint8_t role = t == 0 ? sc.roleLow : sc.roleHigh;
            const bool herm = (role == kSlaRoleColdVault || role == kSlaRoleVetLab ||
                               role == kSlaRoleGuardPost);
            for (int dy = -4; dy <= 4; ++dy) {
                for (int dx = -4; dx <= 4; ++dx) {
                    const bool rim = (std::abs(dx) == 4 || std::abs(dy) == 4);
                    if (t == 1 || rim)
                        put_cell(g, sm, sc.cx + dx, sc.cy + dy, fz,
                                 sla_mats().concrete);
                    if (!rim) {
                        const bool coldFloorSafe =
                            (t == 0 && role == kSlaRoleColdVault);
                        if (coldFloorSafe) {
                            for (int wz = 0; wz < 7; ++wz)
                                put_bits(g, sm, sc.cx + dx, sc.cy + dy, fz, wz,
                                         kSlaAllBits, sla_mats().asphalt);
                        }
                        const CellType topMat = role == kSlaRoleColdVault
                            ? (coldFloorSafe ? sla_mats().rubber_floor
                                             : sla_mats().tread)
                            : (role == kSlaRoleGuardPost
                                   ? sla_mats().rubber_floor
                                   : sla_mats().terrazzo);
                        put_bits(g, sm, sc.cx + dx, sc.cy + dy, fz, 7, kSlaAllBits,
                                 topMat);
                    }
                    put_cell(g, sm, sc.cx + dx, sc.cy + dy, ceilZ,
                             sla_mats().concrete);
                }
            }
            for (int sy : {-4, 4}) {
                for (int sx : {-4, 4}) {
                    for (int z = wz0; z < ceilZ; ++z)
                        put_cell(g, sm, sc.cx + sx, sc.cy + sy, z,
                                 (z & 3) == 0 ? sla_mats().rust
                                              : sla_mats().concrete);
                }
            }
            for (int z = wz0; z < ceilZ; ++z) {
                for (int d = -3; d <= 3; ++d) {
                    auto side = [&](int wx, int wy, int axis, bool doorSide,
                                    bool flankExitSide) {
                        if (doorSide && d == 0 && (z == wz0 || z == wz0 + 1))
                            return;
                        const bool flankGlass =
                            flankExitSide && d == 0 &&
                            (z == wz0 || z == wz0 + 1);
                        const CellType mat =
                            (doorSide && d == 0 && z == wz0 + 2 && herm
                                 ? sla_mats().door_hermetic
                                 : ((flankGlass ||
                                     (z == wz0 + 1 && (d == -2 || d == 2)))
                                        ? sla_mats().glass
                                        : (role == kSlaRoleColdVault
                                               ? sla_mats().white_ceramic_tile
                                               : sla_mats().dirty_concrete)));
                        sla_stamp_thin_wall(g, sm, wx, wy, z, axis, mat);
                    };
                    side(sc.cx + 4, sc.cy + d, 0, sc.doorDirX > 0,
                         sc.doorDirX < 0);
                    side(sc.cx - 4, sc.cy + d, 0, sc.doorDirX < 0,
                         sc.doorDirX > 0);
                    side(sc.cx + d, sc.cy + 4, 1, false, false);
                    side(sc.cx + d, sc.cy - 4, 1, false, false);
                }
            }
            if (t == 0 &&
                (role == kSlaRoleColdVault || role == kSlaRoleButcherDock)) {
                for (int ox : {-1, 1}) {
                    for (int wz = 0; wz <= 2; ++wz)
                        put_bits(g, sm, sc.cx + ox, sc.cy - 2, wz0, wz,
                                 kSlaFixture4x4, sla_mats().white_ceramic_tile);
                    put_bits(g, sm, sc.cx + ox, sc.cy - 2, wz0, 3,
                             kSlaFixture4x4, sla_mats().tin);
                }
            }
        }
    }
}

void sla_stamp_suspended_acid_vats(MacroGrid& g, SubField<CellType>& sm,
                                   const SlaPlan& plan) {
    int vi = 0;
    for (int tx : kSlaTroughX) {
        for (int vy : kSlaVatY) {
            const bool cracked = (vi == plan.crackedVatIdx);
            for (int dv = -2; dv <= 2; ++dv) {
                for (int du = -2; du <= 2; ++du) {
                    const int x = tx + du;
                    const int y = vy + dv;
                    const bool edge = (du == -2 || du == 2 || dv == -2 || dv == 2);
                    const bool corner = (du == -2 || du == 2) && (dv == -2 || dv == 2);
                    if (edge) {
                        put_cell(g, sm, x, y, 9, sla_mats().asphalt);
                    } else {
                        if (du == 0 && dv == 0) {
                            if (!cracked)
                                put_bits(g, sm, x, y, 9, 6, kSlaAllBits,
                                         sla_mats().glass);
                        } else {
                            put_bits(g, sm, x, y, 9, 6, kSlaAllBits,
                                     sla_mats().glass);
                            put_bits(g, sm, x, y, 9, 7, kSlaAllBits,
                                     sla_mats().plastic);
                        }
                    }
                    for (int z = 10; z <= 12; ++z) {
                        if (corner) {
                            put_cell(g, sm, x, y, z, sla_mats().asphalt);
                        } else if (du == -2 || du == 2) {
                            sla_stamp_thin_wall(g, sm, x, y, z, 0,
                                                z == 10 ? sla_mats().glass
                                                        : sla_mats().plastic);
                        } else if (dv == -2 || dv == 2) {
                            sla_stamp_thin_wall(g, sm, x, y, z, 1,
                                                z == 10 ? sla_mats().glass
                                                        : sla_mats().plastic);
                        }
                    }
                }
            }
            for (int s : {-2, 2}) {
                for (int z = 13; z <= 21; ++z) {
                    for (int wz = 0; wz < kSubDim; ++wz) {
                        put_bits(g, sm, tx + s, vy + s, z, wz, kSlaHook2x2,
                                 sla_mats().pipe_metal);
                        put_bits(g, sm, tx + s, vy - s, z, wz, kSlaHook2x2,
                                 sla_mats().pipe_metal);
                    }
                }
            }
            sla_stamp_pendant(g, sm, tx, vy, 16, 20);
            ++vi;
        }
    }
}

void sla_stamp_hooks_catwalks_and_chutes(MacroGrid& g, SubField<CellType>& sm,
                                         const SlaPlan& plan) {
    const int wz1 = kSlaTierWalkZ[1];

    for (int mx : kSlaMonorailX) {
        for (int y = 0; y < kSlaDim; ++y) {
            put_bits(g, sm, mx, y, 7, 6, kSlaRailY, sla_mats().pipe_metal);
            put_bits(g, sm, mx, y, 7, 7, kSlaRailY, sla_mats().rust);
            put_bits(g, sm, mx, y, 17, 6, kSlaRailY, sla_mats().pipe_metal);
            put_bits(g, sm, mx, y, 17, 7, kSlaRailY, sla_mats().rust);
            if ((y & 7) == 4) {
                for (int wz = 0; wz < 6; ++wz)
                    put_bits(g, sm, mx, y, 7, wz, kSlaThinHook, sla_mats().rust);
                for (int wz = 2; wz < kSubDim; ++wz)
                    put_bits(g, sm, mx, y, 6, wz, kSlaCarcass, sla_mats().flesh);
                for (int wz = 4; wz < kSubDim; ++wz)
                    put_bits(g, sm, mx, y, 5, wz, kSlaCarcass, sla_mats().flesh);
                if ((y & 15) == 12 && (mx == 30 || mx == 66 || mx == 94 || mx == 2)) {
                    for (int wz = 0; wz < 4; ++wz)
                        put_bits(g, sm, mx, y, 5, wz, kSlaCarcass,
                                 sla_mats().flesh);
                    for (int wz = 1; wz < kSubDim; ++wz)
                        put_bits(g, sm, mx, y, 4, wz, kSlaCarcass,
                                 sla_mats().flesh);
                    put_bits(g, sm, mx, y, 3, 7, kSlaHook2x2, sla_mats().flesh);
                }

                if ((y & 15) == 4) {
                    for (int wz = 0; wz < 6; ++wz)
                        put_bits(g, sm, mx, y, 17, wz, kSlaThinHook,
                                 sla_mats().rust);
                    for (int wz = 2; wz < kSubDim; ++wz)
                        put_bits(g, sm, mx, y, 16, wz, kSlaCarcass,
                                 sla_mats().flesh);
                }
            }
        }
    }

    for (int nx : kSlaNaveCenterX) {
        for (int y = 0; y < kSlaDim; ++y) {
            sla_stamp_catwalk(g, sm, nx - 1, y, wz1, (y & 3) == 0);
            sla_stamp_catwalk(g, sm, nx, y, wz1, true);
            sla_stamp_catwalk(g, sm, nx + 1, y, wz1, (y & 3) == 0);
            if ((y & 7) != 0) {
                sla_stamp_rail(g, sm, nx - 1, y, wz1, kSlaEdgeX0, kSlaPostsX0);
                sla_stamp_rail(g, sm, nx + 1, y, wz1, kSlaEdgeX7, kSlaPostsX7);
            }
            if ((y & 15) == 8) {
                sla_stamp_pendant(g, sm, nx, y, 8, 11);
                sla_stamp_pendant(g, sm, nx, y, 19, 23);
            }
            const bool fragileHigh = ((y & 7) == 3 || (y & 7) == 4);
            if (fragileHigh) {
                if (sla_deck_broken(plan, 0, wrap_macro(y) >> 3))
                    sla_stamp_broken_wood_deck(g, sm, nx, y, kSlaHighWalkZ);
                else
                    sla_stamp_fragile_wood_deck(g, sm, nx, y, kSlaHighWalkZ);
            } else {
                sla_stamp_catwalk(g, sm, nx, y, kSlaHighWalkZ, (y & 3) == 0);
            }
            sla_stamp_rail(g, sm, nx, y, kSlaHighWalkZ,
                           kSlaEdgeX0 | kSlaEdgeX7,
                           kSlaPostsX0 | kSlaPostsX7);
        }
    }

    for (int ay : kSlaLiftY) {
        for (int x = 0; x < kSlaDim; ++x) {
            int sx = 0;
            if (sla_min_dist(x, kSlaSpineX, sx) <= kSlaLiftHalf) continue;
            const bool overTrough =
                (std::abs(wrap_delta(36, x, kSlaDim)) <= 2 ||
                 std::abs(wrap_delta(60, x, kSlaDim)) <= 2 ||
                 std::abs(wrap_delta(100, x, kSlaDim)) <= 2 ||
                 std::abs(wrap_delta(124, x, kSlaDim)) <= 2);
            if (overTrough) {
                const int di = (wrap_macro(x) >> 2) & 31;
                if (sla_deck_broken(plan, 1, di))
                    sla_stamp_broken_wood_deck(g, sm, x, ay - 3, wz1);
                else
                    sla_stamp_fragile_wood_deck(g, sm, x, ay - 3, wz1);
                if (sla_deck_broken(plan, 2, di))
                    sla_stamp_broken_wood_deck(g, sm, x, ay + 3, wz1);
                else
                    sla_stamp_fragile_wood_deck(g, sm, x, ay + 3, wz1);
            } else {
                sla_stamp_catwalk(g, sm, x, ay, wz1, true);
                sla_stamp_catwalk(g, sm, x, ay + 1, wz1, (x & 3) == 0);
                sla_stamp_rail(g, sm, x, ay, wz1, kSlaEdgeY0, kSlaPostsY0);
                sla_stamp_rail(g, sm, x, ay + 1, wz1, kSlaEdgeY7, kSlaPostsY7);
            }
            const int hiY = wrap_macro(ay - 6);
            sla_stamp_catwalk(g, sm, x, hiY, kSlaHighWalkZ, (x & 3) == 0);
            sla_stamp_rail(g, sm, x, hiY, kSlaHighWalkZ,
                           kSlaEdgeY0 | kSlaEdgeY7,
                           kSlaPostsY0 | kSlaPostsY7);
        }
        for (int tx : kSlaTroughX) {
            for (int side : {-3, 3}) {
                const int cx = wrap_macro(tx + side);
                for (int dy = -3; dy <= 3; ++dy) {
                    sla_stamp_catwalk(g, sm, cx, wrap_macro(ay + dy), wz1, true);
                }
            }
        }
    }

    for (int y = 0; y < kSlaDim; y += 16) {
        if (y == 16 || y == 80) continue;
        for (int nx : kSlaNaveCenterX) {
            for (int dx = -16; dx <= 16; ++dx) {
                if (std::abs(dx) <= 1) continue;
                if (sla_deck_broken(plan, 3, (y >> 4) * 33 + dx + 16))
                    sla_stamp_broken_wood_deck(g, sm, nx + dx, y, wz1);
                else
                    sla_stamp_fragile_wood_deck(g, sm, nx + dx, y, wz1);
            }
        }
    }

    for (int ci = 0; ci < 4; ++ci) {
        const int cx = kSlaChutePos[ci][0];
        const int cy = kSlaChutePos[ci][1];
        const int dir = plan.chuteSlideDir[ci];
        for (int sy : {-2, 2}) {
            for (int sx : {-2, 2}) {
                for (int z = 3; z <= 19; ++z) {
                    put_cell(g, sm, cx + sx, cy + sy, z,
                             (z & 3) == 0 ? sla_mats().rust
                                          : sla_mats().pipe_metal);
                }
            }
        }
        for (int d = -1; d <= 1; ++d) {
            sla_stamp_catwalk(g, sm, cx + d, cy - 2, wz1, true);
            sla_stamp_catwalk(g, sm, cx + d, cy + 2, wz1, true);
            sla_stamp_catwalk(g, sm, cx + d, cy - 2, kSlaHighWalkZ, true);
            sla_stamp_catwalk(g, sm, cx + d, cy + 2, kSlaHighWalkZ, true);
        }
        for (int k = 0; k < 6; ++k) {
            const int rx = cx + (3 + k) * dir;
            const int ry = cy + k * dir;
            const int rz = 11 - k;
            put_bits(g, sm, rx, ry, rz, 6, kSlaDiagMain, sla_mats().rust);
            put_bits(g, sm, rx, ry, rz, 7, kSlaDiagMain, sla_mats().tin);
            for (int wz = 0; wz < kSubDim; ++wz) {
                const int s = (k * kSubDim + wz) & 7;
                const std::uint64_t brace =
                    std::uint64_t{3} << (s * kSubDim + (s < 7 ? s : 6));
                put_bits(g, sm, cx + (3 + k) * dir, cy - 2, 15 + k, wz, brace,
                         sla_mats().pipe_metal);
            }
        }
    }
}

void sla_stamp_stairs(MacroGrid& g, SubField<CellType>& sm) {
    for (int ay : kSlaLiftY) {
        for (int ax : kSlaSpineX) {
            const int x0 = ax - 2;
            const int y0 = ay + 6;
            for (int f = 0; f < 4; ++f) {
                const int baseSub = kSlaTierWalkZ[0] * kSubDim + 18 * f;
                const bool goPosY = (f & 1) == 0;
                const int landY = goPosY ? y0 : (y0 + 6);
                if (f > 0) {
                    const int platTop = baseSub - 1;
                    for (int dx = 0; dx < 4; ++dx) {
                        for (int dy = 0; dy < 2; ++dy) {
                            for (int th = platTop - 1; th <= platTop; ++th) {
                                put_bits(g, sm, x0 + dx, landY + dy,
                                         wrap_macro(th >> 3), th & 7,
                                         kSlaAllBits,
                                         th == platTop ? sla_mats().tread
                                                       : sla_mats().dirty_concrete);
                            }
                        }
                    }
                }
                const int laneX = goPosY ? x0 : (x0 + 2);
                for (int t = 0; t < 32; ++t) {
                    const int topH = baseSub + kSlaStepH[t];
                    const int cs = t >> 3;
                    const int inC = t & 7;
                    const int fy = goPosY ? (y0 + 2 + cs) : (y0 + 5 - cs);
                    const int sy = goPosY ? inC : (7 - inC);
                    std::uint64_t rowMask = std::uint64_t{0xFF} << (sy * kSubDim);
                    for (int col = 0; col < 2; ++col) {
                        for (int th = topH - 1; th <= topH; ++th) {
                            put_bits(g, sm, laneX + col, fy, wrap_macro(th >> 3),
                                     th & 7, rowMask,
                                     th == topH ? sla_mats().tread
                                                : sla_mats().rust);
                        }
                    }
                }
            }
            for (int dx = 0; dx < 4; ++dx) {
                for (int dy = 0; dy < 2; ++dy) {
                    put_bits(g, sm, x0 + dx, y0 + dy, kSlaTierWalkZ[1] - 1, 6,
                             kSlaAllBits, sla_mats().rust);
                    put_bits(g, sm, x0 + dx, y0 + dy, kSlaTierWalkZ[1] - 1, 7,
                             kSlaAllBits, sla_mats().tread);
                }
            }

            const int ux0 = ax - 2;
            const int uy0 = ay - 13;
            for (int f = 0; f < 3; ++f) {
                const int baseSub = kSlaTierWalkZ[1] * kSubDim + 16 * f;
                const bool goPosY = (f & 1) == 0;
                const int landY = goPosY ? uy0 : (uy0 + 6);
                if (f > 0) {
                    const int platTop = baseSub - 1;
                    for (int dx = 0; dx < 4; ++dx) {
                        for (int dy = 0; dy < 2; ++dy) {
                            for (int th = platTop - 1; th <= platTop; ++th) {
                                put_bits(g, sm, ux0 + dx, landY + dy,
                                         wrap_macro(th >> 3), th & 7,
                                         kSlaAllBits,
                                         th == platTop ? sla_mats().tread
                                                       : sla_mats().rust);
                            }
                        }
                    }
                }
                const int laneX = goPosY ? ux0 : (ux0 + 2);
                for (int t = 0; t < 32; ++t) {
                    const int topH = baseSub + (kSlaStepH[t] * 16) / 18;
                    if (topH >= kSlaHighWalkZ * kSubDim) continue;
                    const int cs = t >> 3;
                    const int inC = t & 7;
                    const int fy = goPosY ? (uy0 + 2 + cs) : (uy0 + 5 - cs);
                    const int sy = goPosY ? inC : (7 - inC);
                    std::uint64_t rowMask = std::uint64_t{0xFF} << (sy * kSubDim);
                    for (int col = 0; col < 2; ++col) {
                        for (int th = topH - 1; th <= topH; ++th) {
                            put_bits(g, sm, laneX + col, fy, wrap_macro(th >> 3),
                                     th & 7, rowMask,
                                     th == topH ? sla_mats().tread
                                                : sla_mats().rust);
                        }
                    }
                }
            }
            for (int dx = 0; dx < 4; ++dx) {
                for (int dy = 0; dy < 2; ++dy) {
                    put_bits(g, sm, ux0 + dx, uy0 + 6 + dy, kSlaHighWalkZ - 1, 6,
                             kSlaAllBits, sla_mats().rust);
                    put_bits(g, sm, ux0 + dx, uy0 + 6 + dy, kSlaHighWalkZ - 1, 7,
                             kSlaAllBits, sla_mats().tread);
                }
            }
        }
    }
}

void sla_stamp_s1_secrets(MacroGrid& g, SubField<CellType>& sm,
                          const SlaPlan& plan) {
    for (int si = 0; si < 2; ++si) {
        const SlaSecretChamber& ss = kSlaS1Candidates[plan.s1Pick[si]];
        const int frontX = ss.cx + ss.openDirX * 5;
        const std::uint64_t faceBits = ss.openDirX > 0 ? kSlaEdgeX7 : kSlaEdgeX0;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int z = 3; z <= 5; ++z) {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    const CellType mat = (z == 5 && dy == 0 && wz >= 5)
                        ? sla_mats().glass
                        : (z == 3 ? sla_mats().ceramic_tile
                                  : sla_mats().plaster);
                    put_bits(g, sm, frontX, ss.cy + dy, z, wz, faceBits, mat);
                }
            }
        }
    }
    const SlaSecretChamber& s2 = kSlaS1Candidates[plan.s2Pick];
    const int s2FrontX = s2.cx + s2.openDirX * 5;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int z = 3; z <= 5; ++z) {
            for (int wz = 0; wz < kSubDim; ++wz) {
                const CellType mat =
                    (z == 5)
                        ? ((dy == 0 && wz >= 3 && wz <= 5) ? sla_mats().glass
                                                           : sla_mats().asphalt)
                        : sla_mats().rust;
                put_bits(g, sm, s2FrontX, s2.cy + dy, z, wz, kSlaWallX34, mat);
            }
        }
    }
}

void sla_stamp_trough_exits(MacroGrid& g, SubField<CellType>& sm) {
    for (int tx : kSlaTroughX) {
        for (int y = 0; y < kSlaDim; ++y) {
            const int my = wrap_macro(y) & 15;
            if (my != 8 && my != 9) continue;
            put_bits(g, sm, tx, y, 2, 5, kSlaAllBits, sla_mats().tread);
            put_bits(g, sm, tx, y, 2, 6, kSlaAllBits, sla_mats().tread);
            if (my == 9)
                put_bits(g, sm, tx, y, 2, 7, kSlaAllBits, sla_mats().tread);
        }
    }
}

void sla_stamp_vat_exits(MacroGrid& g, SubField<CellType>& sm) {
    for (int tx : kSlaTroughX) {
        for (int vy : kSlaVatY) {
            for (int s = 0; s < 2; ++s) {
                const int sx = s == 0 ? 1 : -1;
                const int sy = s == 0 ? 1 : -1;
                for (int wz = 0; wz <= 1; ++wz)
                    put_bits(g, sm, tx + sx, vy + sy, 10, wz, kSlaAllBits,
                             sla_mats().asphalt);
                for (int wz = 5; wz <= 6; ++wz)
                    put_bits(g, sm, tx + sx, vy + sy, 10, wz, kSlaAllBits,
                             sla_mats().asphalt);
                for (int wz = 2; wz <= 3; ++wz)
                    put_bits(g, sm, tx + sx, vy + sy, 11, wz, kSlaAllBits,
                             sla_mats().asphalt);
                put_bits(g, sm, tx + sx, vy + sy, 11, 4, kSlaAllBits,
                         sla_mats().plastic);
            }
        }
    }
}

void sla_stamp_high_crossings(MacroGrid& g, SubField<CellType>& sm) {
    for (int nx : kSlaNaveCenterX) {
        for (int y = 8; y < kSlaDim; y += 16) {
            for (int dx = 2; dx <= 7; ++dx) {
                sla_stamp_catwalk(g, sm, nx + dx, y, kSlaHighWalkZ, dx == 7);
                sla_stamp_catwalk(g, sm, nx - dx, y, kSlaHighWalkZ, dx == 7);
            }
            sla_stamp_rail(g, sm, nx + 7, y, kSlaHighWalkZ, kSlaEdgeY7,
                           kSlaPostsY7);
            sla_stamp_rail(g, sm, nx - 7, y, kSlaHighWalkZ, kSlaEdgeY0,
                           kSlaPostsY0);
        }
    }
}

void sla_stamp_nave_detail(MacroGrid& g, SubField<CellType>& sm) {
    for (int nx : kSlaNaveCenterX) {
        for (int y = 0; y < kSlaDim; ++y) {
            int sy = 0;
            if (sla_min_dist(y, kSlaLiftY, sy) <= kSlaLiftHalf) continue;
            const std::uint64_t streak = kSlaThinHook >> ((y & 7) * 8);
            if (streak == 0ull) continue;
            for (int z = 3; z <= 6; ++z) {
                put_bits(g, sm, nx + kSlaNaveHalfW + 1, y, z, 7, streak,
                         sla_mats().rust);
                put_bits(g, sm, nx - kSlaNaveHalfW - 1, y, z, 7, streak,
                         sla_mats().rust);
            }
        }
    }
    for (int tx : kSlaTroughX) {
        for (int y = 0; y < kSlaDim; ++y) {
            if (sla_is_trough(tx + 1, y) || sla_is_trough(tx - 1, y)) continue;
            put_bits(g, sm, tx + 1, y, 2, 7, kSlaEdgeY0 | kSlaEdgeY7,
                     sla_mats().ceramic_tile);
            put_bits(g, sm, tx - 1, y, 2, 7, kSlaEdgeY0 | kSlaEdgeY7,
                     sla_mats().ceramic_tile);
            if ((y & 7) == 0) {
                put_bits(g, sm, tx + 1, y, 2, 6, kSlaEdgeY0 | kSlaEdgeY7,
                         sla_mats().slab_tan);
                put_bits(g, sm, tx - 1, y, 2, 6, kSlaEdgeY0 | kSlaEdgeY7,
                         sla_mats().slab_tan);
            }
            if ((y & 31) == 4) {
                sla_stamp_pendant(g, sm, tx, y, 8, 12);
            }
        }
    }
    for (int nx : kSlaNaveCenterX) {
        for (int y = 4; y < kSlaDim; y += 16) {
            for (int ox : {-6, 6}) {
                for (int wz = 0; wz <= 2; ++wz)
                    put_bits(g, sm, nx + ox, y, 3, wz, kSlaFixture4x4,
                             sla_mats().white_ceramic_tile);
                put_bits(g, sm, nx + ox, y, 3, 3, kSlaFixture4x4,
                         sla_mats().tin);
            }
            for (int mx : {-18, 18}) {
                put_bits(g, sm, wrap_macro(nx + mx), wrap_macro(y + 8), 3, 0,
                         kSlaEdgeX0 | kSlaEdgeX7 | kSlaEdgeY0 | kSlaEdgeY7,
                         sla_mats().rubber_floor);
            }
        }
    }
}

void sla_fill_liquid_layers(World& world, int x, int y, int z, int szLo,
                            int szHi, CellType mat) {
    const SubMask& m =
        world.grid().mask(wrap_macro(x), wrap_macro(y), wrap_macro(z));
    for (int sz = szLo; sz <= szHi; ++sz)
        for (int i = 0; i < 64; ++i)
            if (((m.words[sz] >> i) & 1ull) == 0ull)
                put_atom(world, x, y, z, i & 7, i >> 3, sz, mat);
}

void sla_fill_declared(std::uint8_t role, std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
    switch (role) {
        case kSlaRoleVetAirlock:
            decl[kVerbShelter] = 18;
            decl[kVerbStore] = 16;
            decl[kVerbDrink] = 12;
            break;
        case kSlaRoleColdVault:
            decl[kVerbShelter] = 20;
            decl[kVerbStore] = 22;
            break;
        case kSlaRoleVetLab:
            decl[kVerbShelter] = 18;
            decl[kVerbStore] = 18;
            decl[kVerbSocial] = 10;
            break;
        case kSlaRoleGuardPost:
            decl[kVerbShelter] = 20;
            decl[kVerbStore] = 16;
            break;
        default:
            decl[kVerbStore] = 18;
            decl[kVerbDrink] = 12;
            break;
    }
}

bool sla_role_hermetic(std::uint8_t role) {
    return role == kSlaRoleVetAirlock || role == kSlaRoleColdVault ||
           role == kSlaRoleVetLab || role == kSlaRoleGuardPost;
}

inline constexpr int kSlaAtoms = kSlaDim * kSubDim;
inline constexpr int kSlaHomeBlock = 4;
inline constexpr int kSlaMobSector = 16;
inline constexpr int kSlaMobTries = 24;
inline constexpr int kSlaLiftClear = 8;
inline constexpr int kSlaMobLevelCount = 3;
inline constexpr int kSlaMobLevels[kSlaMobLevelCount] = {
    kSlaTierWalkZ[0], kSlaTierWalkZ[1], kSlaHighWalkZ,
};
inline constexpr int kSlaAtomTries = 9;
inline constexpr int kSlaAtomTry[kSlaAtomTries][2] = {
    {4, 4}, {2, 2}, {6, 6}, {2, 6}, {6, 2}, {4, 2}, {4, 6}, {2, 4}, {6, 4},
};

template <typename F>
void sla_room_plan(int number, std::uint32_t seed, F&& decl) {
    const SlaPlan plan = sla_build_plan(seed, number);
    std::int16_t verbs[kVerbCount] = {};

    for (int ay : kSlaLiftY) {
        for (int ax : kSlaSpineX) {
            for (int t = 0; t < kSlaTierCount; ++t) {
                sla_fill_declared(kSlaRoleVetAirlock, verbs);
                const std::uint8_t z0 =
                    static_cast<std::uint8_t>(kSlaTierWalkZ[t]);
                const RoomBox ring[4] = {
                    RoomBox{sla_w8(ax - 4), sla_w8(ay - 4), z0, 9u, 3u, kSlaRoomH},
                    RoomBox{sla_w8(ax - 4), sla_w8(ay + 2), z0, 9u, 3u, kSlaRoomH},
                    RoomBox{sla_w8(ax - 4), sla_w8(ay - 1), z0, 3u, 3u, kSlaRoomH},
                    RoomBox{sla_w8(ax + 2), sla_w8(ay - 1), z0, 3u, 3u, kSlaRoomH},
                };
                decl(ring, 4, kRoomTagHermetic, verbs);
            }
        }
    }

    for (const SlaSideChamber& sc : kSlaChambers) {
        for (int t = 0; t < kSlaTierCount; ++t) {
            const std::uint8_t role = t == 0 ? sc.roleLow : sc.roleHigh;
            sla_fill_declared(role, verbs);
            const std::uint16_t tag =
                sla_role_hermetic(role) ? kRoomTagHermetic : 0u;
            const std::uint8_t z0 = static_cast<std::uint8_t>(kSlaTierWalkZ[t]);
            const RoomBox box{sla_w8(sc.cx - 3), sla_w8(sc.cy - 3), z0, 7u, 7u,
                              kSlaRoomH};
            decl(&box, 1, tag, verbs);
        }
    }

    for (int nx : kSlaNaveCenterX) {
        for (int half = 0; half < 2; ++half) {
            const int y0 = half == 0 ? 8 : 72;
            sla_fill_declared(kSlaRoleButcherDock, verbs);
            const RoomBox box{sla_w8(nx - 6), sla_w8(y0), 3u, 13u, 56u,
                              kSlaRoomH};
            decl(&box, 1, 0u, verbs);
        }
        sla_fill_declared(kSlaRoleGuardPost, verbs);
        const RoomBox gal{sla_w8(nx - 1), sla_w8(8), kSlaHighWalkZ, 3u, 112u,
                          kSlaRoomH};
        decl(&gal, 1, 0u, verbs);
    }

    for (int si = 0; si < 3; ++si) {
        const int pick = si < 2 ? plan.s1Pick[si] : plan.s2Pick;
        const SlaSecretChamber& ss = kSlaS1Candidates[pick];
        sla_fill_declared(kSlaRoleVetLab, verbs);
        const int x0 = ss.openDirX > 0 ? ss.cx - 1 : ss.cx - 4;
        const RoomBox box{sla_w8(x0), sla_w8(ss.cy - 1), 3u, 6u, 3u, kSlaRoomH};
        decl(&box, 1, 0u, verbs);
    }
}

bool sla_atom_solid(const MacroGrid& g, const GravityFrame& f, const int (&p)[3],
                    int da, int db, int up) {
    int q[3] = {p[0], p[1], p[2]};
    q[f.tanA] += da;
    q[f.tanB] += db;
    q[f.axis] += up * f.upSign;
    const int x = wrapi(q[0], kSlaAtoms);
    const int y = wrapi(q[1], kSlaAtoms);
    const int z = wrapi(q[2], kSlaAtoms);
    const SubMask& m = g.mask(x / kSubDim, y / kSubDim, z / kSubDim);
    const int bit = sub_bit(x % kSubDim, y % kSubDim, z % kSubDim);
    return ((m.words[bit / 64] >> (bit % 64)) & 1u) != 0u;
}

bool sla_slab_free(const MacroGrid& g, const GravityFrame& f, const int (&p)[3],
                   int up, int w) {
    for (int db = -w / 2; db <= w / 2; ++db)
        for (int da = -w / 2; da <= w / 2; ++da)
            if (sla_atom_solid(g, f, p, da, db, up)) return false;
    return true;
}

bool sla_supported(const MacroGrid& g, const GravityFrame& f, const int (&p)[3]) {
    for (int sb = -2; sb <= -1; ++sb)
        for (int sa = -2; sa <= -1; ++sa) {
            int solid = 0;
            for (int db = sb; db < sb + 4; ++db)
                for (int da = sa; da < sa + 4; ++da)
                    if (sla_atom_solid(g, f, p, da, db, -1)) ++solid;
            if (solid < 12) return false;
        }
    return true;
}

bool sla_atom_wet(const World& w, const int (&p)[3]) {
    const int x = wrapi(p[0], kSlaAtoms);
    const int y = wrapi(p[1], kSlaAtoms);
    const int z = wrapi(p[2], kSlaAtoms);
    const std::size_t ci = macro_index(x / kSubDim, y / kSubDim, z / kSubDim);
    const SubField<CellType>* sm = w.cached_sub_material();
    CellType mat = kCellAir;
    if (sm != nullptr && sm->paged(ci))
        mat = sm->page(ci)[sub_bit(x % kSubDim, y % kSubDim, z % kSubDim)];
    else if (w.grid().masks()[ci].empty())
        mat = w.grid().types()[ci];
    return mat != kCellAir && material_phase(mat) == MatPhase::Liquid;
}

bool sla_find_foot(const World& w, const GravityFrame& f, int (&p)[3]) {
    for (int k = 0; k < kSubDim; ++k, p[f.axis] += f.upSign)
        if (!sla_atom_solid(w.grid(), f, p, 0, 0, 0) && sla_supported(w.grid(), f, p))
            return !sla_atom_wet(w, p);
    return false;
}

bool sla_home_fits(const MacroGrid& g, const GravityFrame& f, const int (&p)[3]) {
    for (int k = 0; k < kSubDim; ++k)
        if (!sla_slab_free(g, f, p, k, 4)) return false;
    return true;
}

std::uint16_t sla_mob_fit(const MacroGrid& g, const GravityFrame& f, const int (&p)[3]) {
    int bestW = 0;
    int bestH = 0;
    for (int w = 8; w >= 4; --w) {
        int h = 0;
        while (h < 16 && sla_slab_free(g, f, p, h, w)) ++h;
        if (h > bestH) {
            bestH = h;
            bestW = w;
        }
    }
    return bestH >= 4 ? spawn_fit(bestW, bestH) : 0u;
}

void sla_atom_cell(const int (&p)[3], int (&c)[3]) {
    for (int i = 0; i < 3; ++i) c[i] = wrapi(p[i], kSlaAtoms) / kSubDim;
}

Place sla_place_at(const int (&p)[3]) {
    return place_of_atoms(wrapi(p[0], kSlaAtoms), wrapi(p[1], kSlaAtoms),
                          wrapi(p[2], kSlaAtoms));
}

bool sla_box_holds(const RoomBox& b, const int (&c)[3]) {
    const int o[3] = {b.x, b.y, b.z};
    const int s[3] = {b.sx, b.sy, b.sz};
    for (int i = 0; i < 3; ++i)
        if (wrapi(c[i] - o[i], kSlaDim) >= s[i]) return false;
    return true;
}

int sla_level_atom(const GravityFrame& f, int cell) {
    return f.upSign > 0 ? cell * kSubDim : cell * kSubDim + kSubDim - 1;
}

void sla_box_atom(const GravityFrame& f, const RoomBox& b, int ia, int ib, int k,
                  int (&p)[3]) {
    const int o[3] = {b.x, b.y, b.z};
    const int s[3] = {b.sx, b.sy, b.sz};
    p[f.tanA] = (o[f.tanA] + ia) * kSubDim + kSlaAtomTry[k][0];
    p[f.tanB] = (o[f.tanB] + ib) * kSubDim + kSlaAtomTry[k][1];
    p[f.axis] = sla_level_atom(f, f.upSign > 0 ? o[f.axis] : o[f.axis] + s[f.axis] - 1);
}

bool sla_far_from_lifts(const GravityFrame& f, const int (&c)[3]) {
    for (int node = 0; node < kFastHubsPerFloor; ++node) {
        std::uint8_t ca = 0;
        std::uint8_t cb = 0;
        fast_hub_cell(node, ca, cb);
        if (std::abs(wrap_delta(ca, c[f.tanA], kSlaDim)) < kSlaLiftClear &&
            std::abs(wrap_delta(cb, c[f.tanB], kSlaDim)) < kSlaLiftClear)
            return false;
    }
    return true;
}

bool sla_mob_point(const World& w, const GravityFrame& f,
                   const std::vector<RoomBox>& plan, int (&p)[3], SpawnPoints& out) {
    if (!sla_find_foot(w, f, p)) return false;
    int c[3];
    sla_atom_cell(p, c);
    if (!sla_far_from_lifts(f, c)) return false;
    for (const RoomBox& r : plan)
        if (sla_box_holds(r, c)) return false;
    const std::uint16_t fit = sla_mob_fit(w.grid(), f, p);
    return fit != 0u && spawn_point(out, sla_place_at(p), SpawnWho::Mob, fit);
}

std::uint32_t sla_home_points(const World& w, const GravityFrame& f, const RoomBox& b,
                              std::uint32_t salt, SpawnPoints& out) {
    const int s[3] = {b.sx, b.sy, b.sz};
    const int na = s[f.tanA];
    const int nb = s[f.tanB];
    std::uint32_t placed = 0u;
    for (int ba = 0; ba < na; ba += kSlaHomeBlock) {
        for (int bb = 0; bb < nb; bb += kSlaHomeBlock) {
            const int wa = na - ba < kSlaHomeBlock ? na - ba : kSlaHomeBlock;
            const int wb = nb - bb < kSlaHomeBlock ? nb - bb : kSlaHomeBlock;
            const int cells = wa * wb;
            const int start = static_cast<int>(
                hash3(salt, static_cast<std::uint32_t>(ba),
                      static_cast<std::uint32_t>(bb)) %
                static_cast<std::uint32_t>(cells));
            bool done = false;
            for (int n = 0; n < cells && !done; ++n) {
                const int c = (start + n) % cells;
                for (int k = 0; k < kSlaAtomTries && !done; ++k) {
                    int p[3];
                    sla_box_atom(f, b, ba + c % wa, bb + c / wa, k, p);
                    if (!sla_find_foot(w, f, p) || !sla_home_fits(w.grid(), f, p)) continue;
                    int cell[3];
                    sla_atom_cell(p, cell);
                    if (!sla_box_holds(b, cell)) continue;
                    done = true;
                    if (spawn_point(out, sla_place_at(p), SpawnWho::Resident)) ++placed;
                }
            }
        }
    }
    return placed;
}

std::uint32_t sla_sector_points(const World& w, const GravityFrame& f,
                                const std::vector<RoomBox>& plan, std::uint32_t salt,
                                SpawnPoints& out) {
    std::uint32_t placed = 0u;
    for (int sb = 0; sb < kSlaDim; sb += kSlaMobSector) {
        for (int sa = 0; sa < kSlaDim; sa += kSlaMobSector) {
            for (int t = 0; t < kSlaMobTries; ++t) {
                const std::uint32_t h =
                    hash3(salt, static_cast<std::uint32_t>(sb * kSlaDim + sa),
                          static_cast<std::uint32_t>(t));
                const int k = static_cast<int>((h >> 16) % kSlaAtomTries);
                int p[3];
                p[f.tanA] = (sa + static_cast<int>(h % kSlaMobSector)) * kSubDim +
                            kSlaAtomTry[k][0];
                p[f.tanB] = (sb + static_cast<int>((h >> 8) % kSlaMobSector)) * kSubDim +
                            kSlaAtomTry[k][1];
                p[f.axis] = sla_level_atom(f, kSlaMobLevels[(h >> 24) % kSlaMobLevelCount]);
                if (sla_mob_point(w, f, plan, p, out)) {
                    ++placed;
                    break;
                }
            }
        }
    }
    return placed;
}

}

void slaughterhouse_declare_rules(World& world, int, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kSlaughterhouseGravity;
}

void slaughterhouse_apply_rules(World& world, int number, std::uint32_t seed) {
    const SlaPlan plan = sla_build_plan(seed, number);
    const CellType cBlood = sla_mats().blood;
    const CellType cAcid = sla_mats().acid;

    for (int tx : kSlaTroughX) {
        for (int y = 0; y < kSlaDim; ++y) {
            const int hi = (sla_is_trough_grate(tx, y) &&
                            !sla_sluis_open_at(plan, tx, y))
                               ? 6
                               : 7;
            sla_fill_liquid_layers(world, tx, y, 2, 6, hi, cBlood);
        }
    }

    for (int nx : kSlaNaveCenterX) {
        for (int y = 12; y < kSlaDim; y += 16) {
            for (int mx : {-18, 18}) {
                const int px = wrap_macro(nx + mx);
                for (int sy = 1; sy < 7; ++sy)
                    for (int sx = 1; sx < 7; ++sx)
                        put_atom(world, px, y, 3, sx, sy, 0, cBlood);
            }
        }
    }

    for (const SlaSideChamber& sc : kSlaChambers) {
        if (sc.roleLow != kSlaRoleColdVault) continue;
        const int slickX = sc.cx + sc.doorDirX * 2;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int sy = 1; sy < 7; sy += 2)
                for (int sx = 1; sx < 7; sx += 2)
                    put_atom(world, slickX, sc.cy + dy, 3, sx, sy, 0, cBlood);
        }
    }

    int vi = 0;
    for (int tx : kSlaTroughX) {
        for (int vy : kSlaVatY) {
            for (int dv = -1; dv <= 1; ++dv) {
                for (int du = -1; du <= 1; ++du) {
                    sla_fill_liquid_layers(world, tx + du, vy + dv, 10, 0, 5,
                                           cAcid);
                }
            }
            if (vi == plan.crackedVatIdx) {
                sla_fill_liquid_layers(world, tx + 2, vy, 3, 0, 1, cAcid);
            }
            ++vi;
        }
    }

}

void generate_slaughterhouse_floor(World& world, int number, std::uint32_t seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    for (int z = 0; z < kSlaDim; ++z)
        for (int y = 0; y < kSlaDim; ++y)
            for (int x = 0; x < kSlaDim; ++x) put_cell(g, sm, x, y, z, kCellAir);

    const SlaPlan plan = sla_build_plan(seed, number);
    sm.reserve_pages(240000);
    sla_stamp_solid_shell(g, sm, plan);
    sla_stamp_lift_airlocks(g, sm);
    sla_stamp_side_chambers(g, sm);
    sla_stamp_suspended_acid_vats(g, sm, plan);
    sla_stamp_hooks_catwalks_and_chutes(g, sm, plan);
    sla_stamp_high_crossings(g, sm);
    sla_stamp_trough_exits(g, sm);
    sla_stamp_vat_exits(g, sm);
    sla_stamp_nave_detail(g, sm);
    sla_stamp_stairs(g, sm);
    sla_stamp_s1_secrets(g, sm, plan);
}

std::uint32_t slaughterhouse_doorways(int, std::uint32_t,
                                      std::vector<Doorway>& out) {
    const SubMask leafX = sla_wall_section(0);
    const SubMask leafY = sla_wall_section(1);
    std::uint32_t n = 0u;

    for (int ay : kSlaLiftY) {
        for (int ax : kSlaSpineX) {
            for (int t = 0; t < kSlaTierCount; ++t) {
                const std::uint8_t cz =
                    static_cast<std::uint8_t>(kSlaTierWalkZ[t]);
                out.push_back(Doorway{sla_w8(ax + kSlaLiftHalf), sla_w8(ay), cz,
                                      2u, 0u, leafX});
                out.push_back(Doorway{sla_w8(ax - kSlaLiftHalf), sla_w8(ay), cz,
                                      2u, 0u, leafX});
                out.push_back(Doorway{sla_w8(ax), sla_w8(ay + kSlaLiftHalf), cz,
                                      2u, 1u, leafY});
                out.push_back(Doorway{sla_w8(ax), sla_w8(ay - kSlaLiftHalf), cz,
                                      2u, 1u, leafY});
                n += 4u;
            }
        }
    }

    for (const SlaSideChamber& sc : kSlaChambers) {
        for (int t = 0; t < kSlaTierCount; ++t) {
            const std::uint8_t cz = static_cast<std::uint8_t>(kSlaTierWalkZ[t]);
            out.push_back(Doorway{sla_w8(sc.cx + sc.doorDirX * 4),
                                  sla_w8(sc.cy), cz, 2u, 0u, leafX});
            ++n;
        }
    }
    return n;
}

std::uint32_t slaughterhouse_rooms(int number, std::uint32_t seed,
                                   FloorRooms& out) {
    std::uint32_t n = 0u;
    sla_room_plan(number, seed,
                  [&](const RoomBox* boxes, int count, std::uint16_t tag,
                      const std::int16_t* verbs) {
                      const std::uint16_t owner =
                          floor_room_owner(seed, number, n, tag);
                      if (room_declare(out, boxes, count, tag, owner, verbs) !=
                          kNoRoom)
                          ++n;
                  });
    return n;
}

std::uint32_t slaughterhouse_points(const World& world, int number, std::uint32_t seed,
                                    SpawnPoints& out) {
    const GravityFrame f = regime_frame(kSlaughterhouseGravity);
    std::vector<RoomBox> plan;
    sla_room_plan(number, seed,
                  [&](const RoomBox* boxes, int count, std::uint16_t,
                      const std::int16_t*) {
                      for (int i = 0; i < count; ++i) plan.push_back(boxes[i]);
                  });
    const std::uint32_t salt = hash2(seed, static_cast<std::uint32_t>(number));
    std::uint32_t placed = 0u;
    for (std::size_t i = 0; i < plan.size(); ++i)
        placed += sla_home_points(world, f, plan[i],
                                  hash2(salt, static_cast<std::uint32_t>(i)), out);
    return placed + sla_sector_points(world, f, plan, salt, out);
}

}
