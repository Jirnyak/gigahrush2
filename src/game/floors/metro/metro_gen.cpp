#include "game/floors/metro/metro.h"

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

struct MetMats {
    CellType asphalt;
    CellType brick;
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
    CellType rubber;
    CellType rubber_floor;
    CellType rust;
    CellType terrazzo;
    CellType tin;
    CellType tread;
    CellType water;
    CellType white_ceramic_tile;
    CellType wood;
};

const MetMats& met_mats() {
    static const MetMats m{
        material_row("asphalt"),
        material_row("brick"),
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
        material_row("rubber"),
        material_row("rubber_floor"),
        material_row("rust"),
        material_row("terrazzo"),
        material_row("tin"),
        material_row("tread"),
        material_row("water"),
        material_row("white_ceramic_tile"),
        material_row("wood")};
    return m;
}

inline constexpr int kMetDimG = kMacroDim;
inline constexpr int kMetCeilCapLo = 20;
inline constexpr int kMetCeilCapHi = 23;
inline constexpr int kMetDeckWalkZ = 9;

inline constexpr std::uint64_t kMetAllBits = ~std::uint64_t{0};
inline constexpr std::uint64_t kMetWallY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kMetWallX34 = 0x1818181818181818ull;
inline constexpr std::uint64_t kMetEdgeY0 = 0x00000000000000FFull;
inline constexpr std::uint64_t kMetEdgeY7 = 0xFF00000000000000ull;
inline constexpr std::uint64_t kMetThinY34 = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kMetThinY01 = 0x000000000000FFFFull;
inline constexpr std::uint64_t kMetVentBars = 0x000000AA55000000ull;
inline constexpr std::uint64_t kMetTrackRailsY = 0x00FF00000000FF00ull;
inline constexpr std::uint64_t kMetContactRailS = 0x000000000000FF00ull;
inline constexpr std::uint64_t kMetContactRailN = 0x00FF000000000000ull;
inline constexpr std::uint64_t kMetSleepersX = 0x6666666666666666ull;
inline constexpr std::uint64_t kMetChandelierX = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kMetConduit2x2 = 0x0000001818000000ull;
inline constexpr std::uint64_t kMetTubingRibY = 0x000000FFFF000000ull;
inline constexpr std::uint64_t kMetSkirtX0 = 0x0101010101010101ull;
inline constexpr std::uint64_t kMetSkirtX7 = 0x8080808080808080ull;

struct MetCarSpec {
    int x0;
    int yWallS;
    int yWallN;
};

inline constexpr MetCarSpec kMetCars[6] = {
    {10, 25, 28},
    {20, 25, 28},
    {30, 25, 28},
    {74, 89, 92},
    {84, 89, 92},
    {94, 89, 92},
};

struct MetStationSpec {
    int x0;
    int x1;
    int yTrackS;
    int yTrackN;
    int yPlatS0;
    int yPlatS1;
    int yPlatN0;
    int yPlatN1;
};

inline constexpr MetStationSpec kMetStations[2] = {
    { 6,  49, 25, 34, 19, 24, 35, 40},
    {70, 113, 89, 98, 83, 88, 99, 104},
};

inline std::uint32_t met_seed_salt(std::uint32_t seed, int number) {
    const std::uint32_t s =
        hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                 0x4E7A05Eu);
    return s == 0u ? 0x4E7A05Eu : s;
}

struct MetSeedLayout {
    int s1aX0;
    int s1bX0;
    int s2North;
    int floodShift;
    int quadRot;
    int rubbleX;
    int carSeal;
};

inline MetSeedLayout met_layout_of(std::uint32_t seed, int number) {
    const std::uint32_t s = met_seed_salt(seed, number);
    return MetSeedLayout{
        (s & 1u) == 0u ? 28 : 38,
        ((s >> 1) & 1u) == 0u ? 76 : 96,
        static_cast<int>((s >> 2) & 1u),
        static_cast<int>((s >> 3) & 3u),
        static_cast<int>((s >> 5) & 3u),
        ((s >> 7) & 1u) == 0u ? 16 : 80,
        static_cast<int>((s >> 9) & 0x3Fu),
    };
}

inline std::uint8_t met_w8(int c) {
    return static_cast<std::uint8_t>(wrap_macro(c));
}

inline SubMask met_wall_section(int axis) {
    SubMask m;
    const std::uint64_t pat = axis == 0 ? kMetWallX34 : kMetWallY34;
    for (std::size_t wz = 0; wz < kSubMaskWords; ++wz) m.words[wz] = pat;
    return m;
}

inline bool met_in_station_x(int stIdx, int x) {
    return x >= kMetStations[stIdx].x0 && x <= kMetStations[stIdx].x1;
}

inline bool met_in_track_corridor(int y) {
    return (y >= 25 && y <= 34) || (y >= 89 && y <= 98);
}

inline bool met_in_safety_niche(int x, int y) {
    const int mod16 = x & 15;
    const bool nicheX = (mod16 == 4 || mod16 == 5);
    if (!nicheX) return false;
    const bool southLine = !met_in_station_x(0, x) && (y == 24 || y == 35);
    const bool northLine = !met_in_station_x(1, x) && (y == 88 || y == 99);
    return southLine || northLine;
}

inline bool met_in_vestibule(int x, int y) {
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int dx = wrap_delta(static_cast<int>(hx), x, kMetDimG);
        const int dy = wrap_delta(static_cast<int>(hy), y, kMetDimG);
        if (dx >= -5 && dx <= 5 && dy >= -5 && dy <= 8) return true;
    }
    return false;
}

inline bool met_in_cross_passage(int x, int y) {
    if (x >= 13 && x <= 19 && y >= 36 && y <= 84) return true;
    if (x >= 77 && x <= 83 && y >= 18 && y <= 84) return true;
    if (x >= 51 && x <= 55 && y >= 35 && y <= 89) return true;
    return false;
}

inline bool met_in_workshop_complex(int x, int y) {
    return (x >= 43 && x <= 63 && y >= 50 && y <= 69);
}

inline bool met_in_kiosk(int x, int y) {
    if (y >= 18 && y <= 24 && ((x >= 0 && x <= 6) || (x >= 49 && x <= 55)))
        return true;
    if (y >= 82 && y <= 88 && ((x >= 64 && x <= 70) || (x >= 113 && x <= 119)))
        return true;
    return false;
}

inline bool met_in_secret_s1a(int x, int y, const MetSeedLayout& lay) {
    if (x < lay.s1aX0 || x > lay.s1aX0 + 4) return false;
    return (y >= 13 && y <= 16) || y == 18;
}

inline bool met_in_secret_s1b(int x, int y, const MetSeedLayout& lay) {
    return x >= lay.s1bX0 && x <= lay.s1bX0 + 4 && y >= 106 && y <= 109;
}

inline bool met_in_secret_s2(int x, int y, const MetSeedLayout& lay) {
    if (lay.s2North != 0)
        return x >= 58 && x <= 61 && y >= 69 && y <= 88;
    return x >= 45 && x <= 48 && y >= 40 && y <= 50;
}

inline bool met_in_any_car_floor(int x, int y) {
    for (const MetCarSpec& c : kMetCars) {
        if (x >= c.x0 && x <= c.x0 + 8 && y >= c.yWallS && y <= c.yWallN)
            return true;
    }
    return false;
}

inline bool met_is_excavated(int x, int y, int z, const MetSeedLayout& lay) {
    if (z <= 2 || z >= kMetCeilCapLo) return false;

    for (int line = 0; line < 2; ++line) {
        const int yS = line == 0 ? 25 : 89;
        const int yN = line == 0 ? 34 : 98;
        const int yMid2 = yS + yN;
        const bool inSt = met_in_station_x(line, x);
        if (inSt) {
            const MetStationSpec& st = kMetStations[line];
            if (y >= st.yPlatS0 && y <= st.yPlatN1) {
                const int d2 = 2 * y - yMid2;
                const int ad = d2 < 0 ? -d2 : d2;
                int ceilZ = 18;
                if (ad >= 21) ceilZ = 11;
                else if (ad >= 19) ceilZ = 13;
                else if (ad >= 16) ceilZ = 15;
                else if (ad >= 12) ceilZ = 16;
                else if (ad >= 7) ceilZ = 17;
                return z < ceilZ;
            }
        }
        if (y >= yS && y <= yN) {
            const int d2 = 2 * y - yMid2;
            const int ad = d2 < 0 ? -d2 : d2;
            int ceilZ = 13;
            if (ad >= 9) ceilZ = 8;
            else if (ad >= 7) ceilZ = 10;
            else if (ad >= 5) ceilZ = 12;
            return z < ceilZ;
        }
        if (met_in_safety_niche(x, y) && z >= 3 && z <= 5) return true;
    }

    for (int line = 0; line < 2; ++line) {
        const int bx = kMetStations[line].x0 + 36;
        const bool inDeckX = x >= bx - 1 && x <= bx + 1;
        const bool inDeckY = y >= kMetStations[line].yPlatS0 + 2 &&
                             y <= kMetStations[line].yPlatN1 - 2;
        if (inDeckX && inDeckY && z >= kMetDeckWalkZ && z <= kMetDeckWalkZ + 1)
            return true;
    }

    if (met_in_vestibule(x, y) && z >= 3 && z <= 8) return true;
    if (met_in_kiosk(x, y) && z >= 3 && z <= 6) return true;
    if (met_in_cross_passage(x, y) && z >= 3 && z <= 7) return true;
    if (met_in_workshop_complex(x, y) && z >= 3 && z <= 8) return true;
    if (met_in_secret_s1a(x, y, lay) && z >= 3 && z <= 5) return true;
    if (met_in_secret_s1b(x, y, lay) && z >= 3 && z <= 5) return true;
    if (met_in_secret_s2(x, y, lay) && z >= 3 && z <= 5) return true;
    return false;
}

void met_stamp_thin_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                         int z, int axis, CellType mat) {
    const std::uint64_t pat = axis == 0 ? kMetWallX34 : kMetWallY34;
    for (int wz = 0; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, mat);
}

void met_stamp_window_wall(MacroGrid& g, SubField<CellType>& sm, int x, int y,
                           int z, int axis, CellType frameMat) {
    const std::uint64_t pat = axis == 0 ? kMetWallX34 : kMetWallY34;
    for (int wz = 0; wz < 6; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, met_mats().glass);
    for (int wz = 6; wz < kSubDim; ++wz)
        put_bits(g, sm, x, y, z, wz, pat, frameMat);
}

void met_stamp_rock_and_vault(MacroGrid& g, SubField<CellType>& sm,
                              const MetSeedLayout& lay) {
    const CellType conc = met_mats().concrete;
    const CellType dconc = met_mats().dirty_concrete;
    const CellType rust = met_mats().rust;
    const CellType terr = met_mats().terrazzo;
    const CellType wtile = met_mats().white_ceramic_tile;
    const CellType ctile = met_mats().ceramic_tile;
    const CellType asphalt = met_mats().asphalt;
    const CellType rub = met_mats().rubber_floor;

    for (int z = 0; z <= 1; ++z) {
        for (int y = 0; y < kMetDimG; ++y)
            for (int x = 0; x < kMetDimG; ++x) put_cell(g, sm, x, y, z, conc);
    }

    for (int y = 0; y < kMetDimG; ++y) {
        for (int x = 0; x < kMetDimG; ++x) {
            const bool inTrack = met_in_track_corridor(y);
            if (inTrack && !met_in_any_car_floor(x, y)) {
                for (int wz = 0; wz <= 2; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kMetAllBits, conc);
                put_bits(g, sm, x, y, 2, 3, kMetAllBits, asphalt);
                continue;
            }
            if (met_in_any_car_floor(x, y)) {
                for (int wz = 0; wz < 6; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kMetAllBits, conc);
                put_bits(g, sm, x, y, 2, 6, kMetAllBits, rust);
                put_bits(g, sm, x, y, 2, 7, kMetAllBits, rub);
                continue;
            }
            if (met_in_secret_s2(x, y, lay)) {
                for (int wz = 0; wz < 7; ++wz)
                    put_bits(g, sm, x, y, 2, wz, kMetAllBits, asphalt);
                put_bits(g, sm, x, y, 2, 7, kMetAllBits, met_mats().rubber);
                continue;
            }
            for (int wz = 0; wz < 7; ++wz)
                put_bits(g, sm, x, y, 2, wz, kMetAllBits, conc);
            const bool platEdge =
                (y == 24 || y == 35 || y == 88 || y == 99);
            const bool inSt0 = met_in_station_x(0, x) && y >= 19 && y <= 40;
            const bool inSt1 = met_in_station_x(1, x) && y >= 83 && y <= 104;
            CellType topMat = dconc;
            if (platEdge) topMat = ctile;
            else if (inSt0 || inSt1) {
                const bool quietLane = (y == 19 || y == 40 || y == 83 || y == 104);
                topMat = quietLane ? rub : (((x & 3) == 0) ? wtile : terr);
            }
            else if (met_in_vestibule(x, y)) topMat = ((x + y) & 1) == 0 ? terr : wtile;
            else if (met_in_workshop_complex(x, y)) topMat = rub;
            else if (met_in_cross_passage(x, y))
                topMat = (x == 14 || x == 18 || x == 78 || x == 82) ? rub
                         : (((y & 3) == 0) ? met_mats().tread : dconc);
            put_bits(g, sm, x, y, 2, 7, kMetAllBits, topMat);
        }
    }

    for (int z = 3; z < kMetCeilCapLo; ++z) {
        for (int y = 0; y < kMetDimG; ++y) {
            for (int x = 0; x < kMetDimG; ++x) {
                if (met_is_excavated(x, y, z, lay)) continue;
                bool touchesOpen = false;
                if (z > 3 && met_is_excavated(x, y, z - 1, lay)) touchesOpen = true;
                else if (met_is_excavated(wrap_macro(x + 1), y, z, lay) ||
                         met_is_excavated(wrap_macro(x - 1), y, z, lay) ||
                         met_is_excavated(x, wrap_macro(y + 1), z, lay) ||
                         met_is_excavated(x, wrap_macro(y - 1), z, lay))
                    touchesOpen = true;
                if (!touchesOpen && z > 10) {
                    if (z < 18) continue;
                }
                const bool tubingRing = ((x & 3) == 0);
                const bool stationSkin =
                    (met_in_station_x(0, x) && y >= 17 && y <= 42) ||
                    (met_in_station_x(1, x) && y >= 81 && y <= 106);
                CellType mat = conc;
                if (touchesOpen) {
                    if (stationSkin) {
                        mat = z == 3 ? ctile : (tubingRing ? wtile : terr);
                    } else if (met_in_track_corridor(y) || y == 24 || y == 35 ||
                               y == 88 || y == 99) {
                        mat = tubingRing ? rust : dconc;
                    } else {
                        mat = (z & 3) == 0 ? dconc : conc;
                    }
                }
                put_cell(g, sm, x, y, z, mat);
            }
        }
    }

    for (int z = kMetCeilCapLo; z <= kMetCeilCapHi; ++z) {
        for (int y = 0; y < kMetDimG; ++y)
            for (int x = 0; x < kMetDimG; ++x) put_cell(g, sm, x, y, z, conc);
    }
}

void met_stamp_tubing_and_tracks(MacroGrid& g, SubField<CellType>& sm) {
    const CellType wood = met_mats().wood;
    const CellType pipe = met_mats().pipe_metal;
    const CellType rust = met_mats().rust;
    const CellType rubber = met_mats().rubber;
    const CellType dconc = met_mats().dirty_concrete;
    const CellType tin = met_mats().tin;
    const CellType herm = met_mats().door_hermetic;
    const CellType conc = met_mats().concrete;

    for (int line = 0; line < 2; ++line) {
        const int yBase = line == 0 ? 25 : 89;
        for (int x = 0; x < kMetDimG; ++x) {
            const bool inCar = met_in_any_car_floor(x, yBase + 1);
            if (!inCar) {
                for (int dy : {1, 2}) {
                    put_bits(g, sm, x, yBase + dy, 2, 4, kMetSleepersX, wood);
                    put_bits(g, sm, x, yBase + dy, 2, 5, kMetTrackRailsY,
                             (x & 1) == 0 ? pipe : rust);
                }
            }
            for (int dy : {6, 7}) {
                put_bits(g, sm, x, yBase + dy, 2, 4, kMetSleepersX, wood);
                put_bits(g, sm, x, yBase + dy, 2, 5, kMetTrackRailsY,
                         (x & 1) == 0 ? pipe : rust);
            }
            if (!inCar) {
                put_bits(g, sm, x, yBase, 2, 4, kMetContactRailN, rubber);
                put_bits(g, sm, x, yBase, 2, 5, kMetContactRailN, rust);
            }
            put_bits(g, sm, x, yBase + 9, 2, 4, kMetContactRailS, rubber);
            put_bits(g, sm, x, yBase + 9, 2, 5, kMetContactRailS, rust);

            if (!met_in_station_x(line, x)) {
                const bool ribX = (x & 3) == 0;
                const CellType ribMat = ribX ? rust : dconc;
                put_bits(g, sm, x, yBase, 7, 5, kMetEdgeY0, ribMat);
                put_bits(g, sm, x, yBase, 7, 6, kMetEdgeY0, ribMat);
                put_bits(g, sm, x, yBase, 7, 7, kMetEdgeY0, ribMat);
                put_bits(g, sm, x, yBase + 9, 7, 5, kMetEdgeY7, ribMat);
                put_bits(g, sm, x, yBase + 9, 7, 6, kMetEdgeY7, ribMat);
                put_bits(g, sm, x, yBase + 9, 7, 7, kMetEdgeY7, ribMat);
                if (ribX) {
                    put_bits(g, sm, x, yBase + 1, 9, 6, kMetTubingRibY, rust);
                    put_bits(g, sm, x, yBase + 1, 9, 7, kMetTubingRibY, dconc);
                    put_bits(g, sm, x, yBase + 8, 9, 6, kMetTubingRibY, rust);
                    put_bits(g, sm, x, yBase + 8, 9, 7, kMetTubingRibY, dconc);
                    for (int dy = 3; dy <= 6; ++dy) {
                        put_bits(g, sm, x, yBase + dy, 12, 7, kMetAllBits,
                                 dconc);
                    }
                }
                if ((x & 15) == 0) {
                    for (int z = 3; z <= 9; ++z) {
                        put_cell(g, sm, x, yBase + 4, z,
                                 (z == 3 || z == 9) ? conc : dconc);
                    }
                }
            } else {
                const MetStationSpec& st = kMetStations[line];
                if ((x == st.x0 || x == st.x1) && x != 0) {
                    for (int dy = 0; dy <= 9; ++dy) {
                        for (int z = 8; z <= 12; ++z) {
                            const CellType gm = z == 8 ? herm : conc;
                            met_stamp_thin_wall(g, sm, x, yBase + dy, z, 0, gm);
                        }
                    }
                }
                if ((x & 7) == 0) {
                    for (int z = 3; z <= 14; ++z) {
                        const CellType pm =
                            z == 3 ? met_mats().ceramic_tile
                                   : ((z & 3) == 0 ? met_mats().terrazzo
                                                   : met_mats().white_ceramic_tile);
                        put_cell(g, sm, x, st.yPlatS0 + 1, z, pm);
                        put_cell(g, sm, x, st.yPlatN1 - 1, z, pm);
                    }
                    const CellType skirt = met_mats().terrazzo;
                    const int pyS = st.yPlatS0 + 1;
                    const int pyN = st.yPlatN1 - 1;
                    for (int wz = 6; wz <= 7; ++wz) {
                        put_bits(g, sm, x - 1, pyS, 3, wz, kMetSkirtX7, skirt);
                        put_bits(g, sm, x + 1, pyS, 3, wz, kMetSkirtX0, skirt);
                        put_bits(g, sm, x, pyS - 1, 3, wz, kMetEdgeY0, skirt);
                        put_bits(g, sm, x, pyS + 1, 3, wz, kMetEdgeY7, skirt);
                        put_bits(g, sm, x - 1, pyN, 3, wz, kMetSkirtX7, skirt);
                        put_bits(g, sm, x + 1, pyN, 3, wz, kMetSkirtX0, skirt);
                        put_bits(g, sm, x, pyN - 1, 3, wz, kMetEdgeY0, skirt);
                        put_bits(g, sm, x, pyN + 1, 3, wz, kMetEdgeY7, skirt);
                    }
                    put_bits(g, sm, x, st.yPlatS0 + 2, 6, 6, kMetEdgeY0, tin);
                    put_bits(g, sm, x, st.yPlatS0 + 2, 6, 7, kMetEdgeY0, pipe);
                    put_bits(g, sm, x, st.yPlatN1 - 2, 6, 6, kMetEdgeY7, tin);
                    put_bits(g, sm, x, st.yPlatN1 - 2, 6, 7, kMetEdgeY7, pipe);
                }
                if ((x & 7) == 4) {
                    put_bits(g, sm, x, yBase + 4, 14, 2, kMetChandelierX,
                             met_mats().glass);
                    put_bits(g, sm, x, yBase + 4, 14, 3, kMetChandelierX, tin);
                    for (int wz = 4; wz < kSubDim; ++wz)
                        put_bits(g, sm, x, yBase + 4, 14, wz, kMetConduit2x2,
                                 pipe);
                }
            }
        }
    }
}

void met_stamp_track_stairs(MacroGrid& g, SubField<CellType>& sm) {
    const CellType tread = met_mats().tread;
    for (int line = 0; line < 2; ++line) {
        const int yStep = line == 0 ? 25 : 89;
        for (int xs : {8, 40, 53, 72, 80, 104}) {
            put_bits(g, sm, xs, yStep, 2, 4, kMetAllBits, tread);
            put_bits(g, sm, xs, yStep, 2, 5, kMetAllBits, tread);
        }
        for (int xs : {53, 80}) {
            put_bits(g, sm, xs, yStep + 9, 2, 4, kMetAllBits, tread);
            put_bits(g, sm, xs, yStep + 9, 2, 5, kMetAllBits, tread);
        }
    }
}

void met_stamp_platform_gallery(MacroGrid& g, SubField<CellType>& sm) {
    const CellType tread = met_mats().tread;
    const CellType pipe = met_mats().pipe_metal;
    const CellType rust = met_mats().rust;
    for (int line = 0; line < 2; ++line) {
        const MetStationSpec& st = kMetStations[line];
        const int yS = st.yPlatS0;
        const int yN = st.yPlatN1;
        const int bx = st.x0 + 36;
        for (int side = 0; side < 2; ++side) {
            const int yRow = side == 0 ? yS : yN;
            constexpr int kRampCells = 12;
            constexpr int kTotalSteps = kRampCells * kSubDim;
            constexpr int kRiseSub = 6 * kSubDim;
            for (int s = 0; s < kTotalSteps; ++s) {
                const int h = (s * kRiseSub) / kTotalSteps;
                const int cx = bx - 1 - kRampCells + (s >> 3);
                const int sx = s & 7;
                std::uint64_t colMask = 0ull;
                for (int sy = 0; sy < kSubDim; ++sy)
                    colMask |= std::uint64_t{1} << (sy * kSubDim + sx);
                const int topH = 3 * kSubDim + h;
                for (int d = 0; d < 2; ++d) {
                    const int hz = topH - d;
                    if (hz < 0) continue;
                    put_bits(g, sm, cx, yRow, hz >> 3, hz & 7, colMask,
                             d == 0 ? tread : rust);
                }
            }
        }
        for (int y = yS; y <= yN; ++y) {
            for (int dx = -1; dx <= 1; ++dx) {
                put_bits(g, sm, bx + dx, y, kMetDeckWalkZ - 1, 6, kMetAllBits, rust);
                put_bits(g, sm, bx + dx, y, kMetDeckWalkZ - 1, 7, kMetAllBits, tread);
            }
            if (y > yS && y < yN) {
                for (int wz = 0; wz < 4; ++wz) {
                    put_bits(g, sm, bx - 1, y, kMetDeckWalkZ, wz, kMetSkirtX0,
                             wz == 3 ? pipe : rust);
                    put_bits(g, sm, bx + 1, y, kMetDeckWalkZ, wz, kMetSkirtX7,
                             wz == 3 ? pipe : rust);
                }
            }
        }
    }
}

void met_stamp_subway_cars(MacroGrid& g, SubField<CellType>& sm,
                           const MetSeedLayout& lay) {
    const CellType steel = met_mats().door_steel;
    const CellType herm = met_mats().door_hermetic;
    const CellType glass = met_mats().glass;
    const CellType tin = met_mats().tin;
    const CellType rust = met_mats().rust;

    for (std::size_t ci = 0u; ci < 6u; ++ci) {
        const MetCarSpec& c = kMetCars[ci];
        const bool isMidCar = (ci % 3u) == 1u;
        const CellType bodyMat = isMidCar ? herm : steel;
        for (int dx = 0; dx <= 8; ++dx) {
            const int x = c.x0 + dx;
            const bool endX = (dx == 0 || dx == 8);
            const bool doorSlot = (dx == 2 || dx == 6);
            for (int y = c.yWallS; y <= c.yWallN; ++y) {
                const bool sideS = (y == c.yWallS);
                const bool sideN = (y == c.yWallN);
                const bool midY = !sideS && !sideN;

                if (endX && midY) {
                    if (y == c.yWallS + 1) {
                        met_stamp_thin_wall(g, sm, x, y, 5, 0, bodyMat);
                    } else {
                        met_stamp_thin_wall(g, sm, x, y, 3, 0, bodyMat);
                        met_stamp_window_wall(g, sm, x, y, 4, 0, tin);
                    }
                } else if (endX) {
                    met_stamp_thin_wall(g, sm, x, y, 3, 0, bodyMat);
                    met_stamp_thin_wall(g, sm, x, y, 4, 0, bodyMat);
                } else if (sideS) {
                    const bool sealFar =
                        (dx == 6) && ((lay.carSeal >> ci) & 1u) != 0u;
                    if (!doorSlot) {
                        met_stamp_thin_wall(g, sm, x, y, 3, 1, bodyMat);
                        met_stamp_window_wall(g, sm, x, y, 4, 1, tin);
                    } else if (sealFar) {
                        met_stamp_thin_wall(g, sm, x, y, 3, 1, bodyMat);
                        met_stamp_thin_wall(g, sm, x, y, 4, 1, bodyMat);
                        met_stamp_thin_wall(g, sm, x, y, 5, 1, bodyMat);
                    } else {
                        met_stamp_thin_wall(g, sm, x, y, 5, 1, bodyMat);
                    }
                } else if (sideN) {
                    met_stamp_thin_wall(g, sm, x, y, 3, 1, bodyMat);
                    met_stamp_window_wall(g, sm, x, y, 4, 1, tin);
                }

                if (sideS || sideN) {
                    put_bits(g, sm, x, y, 5, 0, kMetAllBits, tin);
                    put_bits(g, sm, x, y, 5, 1, kMetAllBits, tin);
                } else {
                    put_bits(g, sm, x, y, 5, 2, kMetAllBits, tin);
                    put_bits(g, sm, x, y, 5, 3, kMetAllBits, tin);
                    if (dx == 4) {
                        put_bits(g, sm, x, y, 5, 1, kMetChandelierX, glass);
                    }
                }
            }
        }
        if ((ci % 3u) != 2u) {
            const int gx = c.x0 + 9;
            for (int y = c.yWallS + 1; y <= c.yWallN - 1; ++y) {
                put_bits(g, sm, gx, y, 2, 6, kMetAllBits, rust);
                put_bits(g, sm, gx, y, 2, 7, kMetAllBits, met_mats().tread);
                put_bits(g, sm, gx, y, 5, 1, kMetAllBits, tin);
            }
            met_stamp_thin_wall(g, sm, gx, c.yWallS, 3, 1, met_mats().rubber);
            met_stamp_thin_wall(g, sm, gx, c.yWallS, 4, 1, met_mats().rubber);
            met_stamp_thin_wall(g, sm, gx, c.yWallN, 3, 1, met_mats().rubber);
            met_stamp_thin_wall(g, sm, gx, c.yWallN, 4, 1, met_mats().rubber);
        }
    }
    (void)glass;
}

void met_stamp_kiosks_and_workshop(MacroGrid& g, SubField<CellType>& sm) {
    const CellType pconc = met_mats().painted_concrete;
    const CellType tin = met_mats().tin;
    const CellType conc = met_mats().concrete;
    const CellType herm = met_mats().door_hermetic;

    struct Kiosk {
        int x0;
        int y0;
        int doorX;
    };
    const Kiosk kiosks[4] = {
        {  0, 18,   6},
        { 49, 18,  49},
        { 64, 82,  70},
        {113, 82, 113},
    };
    for (const Kiosk& k : kiosks) {
        for (int dy = 0; dy <= 6; ++dy) {
            for (int dx = 0; dx <= 6; ++dx) {
                const int x = k.x0 + dx;
                const int y = k.y0 + dy;
                const bool edgeX = (dx == 0 || dx == 6);
                const bool edgeY = (dy == 0 || dy == 6);
                put_cell(g, sm, x, y, 6, conc);
                if (!edgeX && !edgeY) continue;
                const int axis = edgeX ? 0 : 1;
                const bool isDoor = (x == k.doorX && dy == 3);
                if (isDoor) {
                    met_stamp_thin_wall(g, sm, x, y, 5, axis, herm);
                } else {
                    met_stamp_thin_wall(g, sm, x, y, 3, axis, pconc);
                    met_stamp_window_wall(g, sm, x, y, 4, axis, tin);
                    met_stamp_thin_wall(g, sm, x, y, 5, axis, pconc);
                }
            }
        }
    }

    for (int x = 43; x <= 63; ++x) {
        const bool doorN = (x == 53);
        for (int z = 3; z <= 6; ++z) {
            if (doorN && (z == 3 || z == 4)) continue;
            met_stamp_thin_wall(g, sm, x, 62, z, 1,
                                (doorN && z == 5) ? herm : pconc);
            if (x == 55 && z <= 6) {
                const bool doorMid = (z == 3 || z == 4);
                for (int y = 51; y <= 61; ++y) {
                    if (y == 55 && doorMid) continue;
                    if (y == 59 && (z == 3 || z == 4)) {
                        for (int wz = 0; wz < kSubDim; ++wz) {
                            const bool slit = (z == 4 && (wz == 2 || wz == 3));
                            put_bits(g, sm, 55, y, z, wz, kMetWallX34,
                                     slit ? met_mats().glass : met_mats().plaster);
                        }
                        continue;
                    }
                    met_stamp_thin_wall(g, sm, 55, y, z, 0,
                                        (y == 55 && z == 5) ? herm : tin);
                }
            }
        }
    }
}

void met_stamp_secrets(MacroGrid& g, SubField<CellType>& sm,
                       const MetSeedLayout& lay) {
    const CellType brick = met_mats().brick;
    const CellType plaster = met_mats().plaster;
    const CellType tread = met_mats().tread;
    const CellType rust = met_mats().rust;
    const CellType tin = met_mats().tin;
    const CellType pipe = met_mats().pipe_metal;
    const CellType rubble = met_mats().rubble;
    const CellType glass = met_mats().glass;

    for (int x = lay.s1aX0; x <= lay.s1aX0 + 4; ++x) {
        const bool breakPanel = (x >= lay.s1aX0 + 1 && x <= lay.s1aX0 + 3);
        for (int z = 3; z <= 5; ++z) {
            if (z == 5 && x == lay.s1aX0 + 2) {
                for (int wz = 0; wz < 4; ++wz)
                    put_bits(g, sm, x, 17, z, wz, kMetThinY34, plaster);
                for (int wz = 4; wz <= 6; ++wz)
                    put_bits(g, sm, x, 17, z, wz, kMetVentBars, tread);
                put_bits(g, sm, x, 17, z, 7, kMetThinY34, brick);
            } else {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    const bool eyeSlit =
                        (z == 4 && x == lay.s1aX0 + 2 && (wz == 2 || wz == 3));
                    put_bits(g, sm, x, 17, z, wz, kMetThinY34,
                             eyeSlit ? glass : (breakPanel ? plaster : brick));
                }
            }
        }
    }
    put_bits(g, sm, lay.s1aX0 + 2, 18, 3, 0, 0x0000001818000000ull, rubble);
    for (int wz = 0; wz < 4; ++wz)
        put_bits(g, sm, lay.s1aX0 + 2, 18, 3, wz, 0x0000000000000303ull, pipe);

    for (int x = lay.s1bX0; x <= lay.s1bX0 + 4; ++x) {
        const bool breakPanel = (x >= lay.s1bX0 + 1 && x <= lay.s1bX0 + 3);
        for (int z = 3; z <= 5; ++z) {
            if (z == 5 && x == lay.s1bX0 + 2) {
                for (int wz = 0; wz < 4; ++wz)
                    put_bits(g, sm, x, 105, z, wz, kMetThinY34, plaster);
                for (int wz = 4; wz <= 6; ++wz)
                    put_bits(g, sm, x, 105, z, wz, kMetVentBars, tread);
                put_bits(g, sm, x, 105, z, 7, kMetThinY34, brick);
            } else {
                for (int wz = 0; wz < kSubDim; ++wz) {
                    const bool eyeSlit =
                        (z == 4 && x == lay.s1bX0 + 2 && (wz == 2 || wz == 3));
                    put_bits(g, sm, x, 105, z, wz, kMetThinY34,
                             eyeSlit ? glass : (breakPanel ? plaster : brick));
                }
            }
        }
    }
    put_bits(g, sm, lay.s1bX0 + 2, 104, 3, 0, 0x0000001818000000ull, rubble);
    for (int wz = 0; wz < 4; ++wz)
        put_bits(g, sm, lay.s1bX0 + 2, 104, 3, wz, 0x0303000000000000ull, pipe);

    const int s2x0 = lay.s2North != 0 ? 58 : 45;
    const int s2yBar = lay.s2North != 0 ? 78 : 43;
    for (int x = s2x0; x <= s2x0 + 3; ++x) {
        const bool jamb = (x == s2x0 || x == s2x0 + 3);
        for (int z = 3; z <= 5; ++z) {
            const CellType m = jamb ? pipe : (((x + z) & 1) == 0 ? rust : tin);
            for (int wz = 0; wz < kSubDim; ++wz) {
                const bool eyeSlit =
                    (z == 4 && x == s2x0 + 1 && (wz == 2 || wz == 3));
                put_bits(g, sm, x, s2yBar, z, wz, kMetThinY01,
                         eyeSlit ? glass : m);
            }
        }
    }

    const CellType hubMats[4] = {
        met_mats().ceramic_tile,
        met_mats().lino,
        met_mats().door_steel,
        met_mats().brick,
    };
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t hx = 0u, hy = 0u;
        fast_hub_cell(hub, hx, hy);
        const int cx = static_cast<int>(hx);
        const int cy = static_cast<int>(hy);
        const CellType accent = hubMats[hub & 3];
        for (int d = 2; d <= 8; ++d) {
            put_bits(g, sm, cx, cy + d, 2, 7, kMetWallX34, accent);
            if (d <= 5) {
                put_bits(g, sm, cx + d, cy, 2, 7, kMetWallY34, accent);
                put_bits(g, sm, cx - d, cy, 2, 7, kMetWallY34, accent);
            }
        }
        for (int sx : {-5, 5}) {
            for (int sy : {-5, 5}) {
                for (int wz = 3; wz <= 6; ++wz)
                    put_bits(g, sm, cx + sx, cy + sy, 4, wz, kMetAllBits, accent);
            }
        }
    }

    const int blockX = lay.rubbleX == 16 ? 122 : 58;
    for (int dy = 0; dy <= 1; ++dy) {
        for (int wz = 0; wz < 5; ++wz)
            put_bits(g, sm, blockX, 26 + dy, 3, wz,
                     wz < 3 ? kMetAllBits : 0x003C7E7E3C000000ull,
                     (wz & 1) == 0 ? rubble : rust);
    }
    for (int z = 3; z <= 4; ++z) {
        met_stamp_thin_wall(g, sm, blockX, 28, z, 0, plaster);
    }

    for (int line = 0; line < 2; ++line) {
        const MetStationSpec& st = kMetStations[line];
        for (int bx : {st.x0 + 8, st.x0 + 24, st.x1 - 8}) {
            for (int s = 0; s < 32; ++s) {
                put_sub(g, sm, bx, st.yPlatS0 + 1, 10, 4, s, s, pipe);
                put_sub(g, sm, bx, st.yPlatN1 - 1, 10, 4, -s, s, pipe);
                if ((s & 3) == 0 && s > 0) {
                    put_sub(g, sm, bx, st.yPlatS0 + 1, 10, 3, s, s - 1, rust);
                    put_sub(g, sm, bx, st.yPlatN1 - 1, 10, 3, -s, s - 1, rust);
                }
            }
        }
        for (int x = st.x0 + 6; x <= st.x1 - 6; x += 14) {
            for (int wz = 0; wz < 4; ++wz) {
                put_bits(g, sm, x, st.yPlatS0 + 3, 3, wz, kMetWallX34,
                         wz == 3 ? tread : brick);
                put_bits(g, sm, x + 4, st.yPlatN1 - 3, 3, wz, kMetWallX34,
                         wz == 3 ? tread : brick);
            }
            for (int wz = 0; wz < 3; ++wz) {
                put_bits(g, sm, x + 1, st.yPlatS0 + 3, 3, wz, kMetEdgeY0, rust);
                put_bits(g, sm, x + 3, st.yPlatN1 - 3, 3, wz, kMetEdgeY7, rust);
            }
            put_bits(g, sm, x + 2, st.yPlatS0 + 2, 3, 0, 0x0024420000244200ull,
                     glass);
        }
    }

    for (int y = 56; y <= 58; ++y) {
        for (int wz = 0; wz < 4; ++wz)
            put_bits(g, sm, lay.rubbleX, y, 3, wz, kMetWallY34,
                     wz == 3 ? rust : rubble);
        put_bits(g, sm, lay.rubbleX + 1, y, 3, 0, 0x0042240000422400ull, glass);
    }
    for (int z = 3; z <= 4; ++z) {
        met_stamp_thin_wall(g, sm, lay.rubbleX, 59, z, 1, plaster);
    }
    for (int dx = -3; dx <= 0; ++dx) {
        for (int wz = 0; wz < 6; ++wz)
            put_bits(g, sm, lay.rubbleX + dx, 56, 3, wz, kMetWallY34,
                     wz >= 4 ? rust : rubble);
    }
    for (int dx = 1; dx <= 2; ++dx) {
        for (int z = 3; z <= 4; ++z)
            met_stamp_thin_wall(g, sm, lay.rubbleX + dx, 56, z, 1, plaster);
    }
    for (int wz = 0; wz < 4; ++wz)
        put_bits(g, sm, lay.rubbleX + 3, 56, 5, wz, kMetWallY34, pipe);
    put_bits(g, sm, lay.rubbleX + 3, 56, 2, 7, kMetAllBits,
             met_mats().rubber_floor);
    for (int y = 40; y <= 80; y += 6) {
        put_bits(g, sm, 16, y, 7, 7, kMetWallY34, pipe);
        put_bits(g, sm, 80, y, 7, 7, kMetWallY34, pipe);
    }
}

void met_pour_trough_water(World& world, int x, int y, int z, int szMin,
                           int szMax, CellType waterMat) {
    const int wx = wrap_macro(x);
    const int wy = wrap_macro(y);
    const int wz = wrap_macro(z);
    for (int sz = szMin; sz <= szMax; ++sz) {
        for (int sy = 0; sy < kSubDim; ++sy) {
            for (int sx = 0; sx < kSubDim; ++sx) {
                const int b = (sz << 6) | (sy << 3) | sx;
                if (world.grid().mask(wx, wy, wz).test(b)) continue;
                put_atom(world, wx, wy, wz, sx, sy, sz, waterMat);
            }
        }
    }
}

void met_pour_track_flooding(World& world, int floodShift) {
    const CellType cWater = met_mats().water;
    for (int line = 0; line < 2; ++line) {
        const int yBase = line == 0 ? 25 : 89;
        for (int x = 0; x < kMetDimG; x += 2) {
            const int xs = (x + floodShift * 17) & 127;
            if ((xs & 7) == 0) continue;
            if (!met_in_any_car_floor(x, yBase + 1)) {
                met_pour_trough_water(world, x, yBase + 1, 2, 4, 5, cWater);
                met_pour_trough_water(world, x, yBase + 2, 2, 4, 4, cWater);
            }
            if ((xs & 3) == 2) {
                met_pour_trough_water(world, x, yBase + 7, 2, 4, 4, cWater);
            }
        }
    }
}

void met_paint_stains(World& world, std::uint32_t salt) {
    const StainRGB rustStain = stain_of(met_mats().rust, 70);
    std::vector<std::uint32_t> dirty;
    dirty.reserve(32);
    for (int line = 0; line < 2; ++line) {
        const MetStationSpec& st = kMetStations[line];
        for (int gx : {st.x0, st.x1}) {
            const vec3 origin{
                (static_cast<float>(gx) + 0.5f) * kCellSize,
                (static_cast<float>(st.yTrackS + 5) + 0.5f) * kCellSize,
                4.0f * kCellSize};
            (void)stain_splat(world, origin, vec3{0.0f, 0.0f, -0.6f}, 3.6f, 10,
                              rustStain,
                              hash_u32(salt ^ static_cast<std::uint32_t>(gx * 37)),
                              dirty);
        }
    }
}

void met_clear_decl(std::int16_t (&decl)[kVerbCount]) {
    for (std::size_t i = 0; i < kVerbCount; ++i) decl[i] = 0;
}

}

void metro_declare_rules(World& world, int, std::uint32_t) {
    world.subfields().get_or_create<CellType>(kSubMaterialName);
    world.gravity().global = vec3{0.0f, 0.0f, -9.81f};
    world.gravity().regime = kMetroGravity;
}

void metro_apply_rules(World& world, int number, std::uint32_t seed) {
    const MetSeedLayout lay = met_layout_of(seed, number);
    const std::uint32_t salt =
        hash_u32(seed ^ (static_cast<std::uint32_t>(number) * 0x9E3779B9u) ^
                 0x4E7A014Eu);
    met_pour_track_flooding(world, lay.floodShift);
    met_paint_stains(world, salt);
}

void generate_metro_floor(World& world, int number, std::uint32_t seed) {
    const MetSeedLayout lay = met_layout_of(seed, number);
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    sm.clear();
    if (SubField<StainRGB>* st =
            world.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    for (int z = 0; z < kMetDimG; ++z)
        for (int y = 0; y < kMetDimG; ++y)
            for (int x = 0; x < kMetDimG; ++x) put_cell(g, sm, x, y, z, kCellAir);

    sm.reserve_pages(240000);
    met_stamp_rock_and_vault(g, sm, lay);
    met_stamp_tubing_and_tracks(g, sm);
    met_stamp_subway_cars(g, sm, lay);
    met_stamp_kiosks_and_workshop(g, sm);
    met_stamp_secrets(g, sm, lay);
    met_stamp_track_stairs(g, sm);
    met_stamp_platform_gallery(g, sm);
}

std::uint32_t metro_doorways(int number, std::uint32_t seed,
                             std::vector<Doorway>& out) {
    const SubMask leafX = met_wall_section(0);
    const SubMask leafY = met_wall_section(1);
    const MetSeedLayout lay = met_layout_of(seed, number);
    std::uint32_t n = 0u;

    for (std::size_t ci = 0u; ci < 6u; ++ci) {
        const MetCarSpec& c = kMetCars[ci];
        const bool sealFar = ((lay.carSeal >> ci) & 1u) != 0u;
        out.push_back(Doorway{met_w8(c.x0 + 2), met_w8(c.yWallS), 3u, 2u, 1u, leafY});
        if (!sealFar)
            out.push_back(Doorway{met_w8(c.x0 + 6), met_w8(c.yWallS), 3u, 2u, 1u, leafY});
        out.push_back(Doorway{met_w8(c.x0), met_w8(c.yWallS + 1), 3u, 2u, 0u, leafX});
        out.push_back(Doorway{met_w8(c.x0 + 8), met_w8(c.yWallS + 1), 3u, 2u, 0u, leafX});
        n += sealFar ? 3u : 4u;
    }

    out.push_back(Doorway{met_w8(6), met_w8(21), 3u, 2u, 0u, leafX});
    out.push_back(Doorway{met_w8(49), met_w8(21), 3u, 2u, 0u, leafX});
    out.push_back(Doorway{met_w8(70), met_w8(85), 3u, 2u, 0u, leafX});
    out.push_back(Doorway{met_w8(113), met_w8(85), 3u, 2u, 0u, leafX});
    out.push_back(Doorway{met_w8(53), met_w8(62), 3u, 2u, 1u, leafY});
    out.push_back(Doorway{met_w8(55), met_w8(55), 3u, 2u, 0u, leafX});
    n += 6u;
    return n;
}

namespace {

template <class Visit>
void met_room_plan(Visit&& visit) {
    std::int16_t decl[kVerbCount] = {};

    for (std::size_t ci = 0u; ci < 6u; ++ci) {
        if (ci != 2 && ci != 5) continue;
        const MetCarSpec& c = kMetCars[ci];
        met_clear_decl(decl);
        decl[kVerbShelter] = 24;
        decl[kVerbStore] = 16;
        decl[kVerbSocial] = 12;
        const RoomBox box{met_w8(c.x0 + 1), met_w8(c.yWallS + 1), 3u, 7u, 2u,
                          2u};
        visit(box, kRoomTagHermetic, decl);
    }

    const RoomBox plats[4] = {
        RoomBox{8u, 19u, 3u, 40u, 5u, 4u},
        RoomBox{8u, 36u, 3u, 40u, 4u, 4u},
        RoomBox{72u, 83u, 3u, 40u, 5u, 4u},
        RoomBox{72u, 100u, 3u, 40u, 4u, 4u},
    };
    for (int pi = 0; pi < 4; ++pi) {
        if (pi == 0 || pi == 2) continue;
        met_clear_decl(decl);
        decl[kVerbSocial] = 18;
        decl[kVerbDrink] = 14;
        decl[kVerbStore] = 14;
        visit(plats[pi], 0u, decl);
    }

    const RoomBox kiosks[4] = {
        RoomBox{1u, 19u, 3u, 5u, 5u, 3u},
        RoomBox{50u, 19u, 3u, 5u, 5u, 3u},
        RoomBox{65u, 83u, 3u, 5u, 5u, 3u},
        RoomBox{114u, 83u, 3u, 5u, 5u, 3u},
    };
    for (int ki = 0; ki < 4; ++ki) {
        met_clear_decl(decl);
        decl[kVerbShelter] = 22;
        decl[kVerbStore] = 18;
        visit(kiosks[ki], kRoomTagHermetic, decl);
    }

    {
        met_clear_decl(decl);
        decl[kVerbStore] = 22;
        decl[kVerbDrink] = 12;
        visit(RoomBox{44u, 51u, 3u, 10u, 10u, 4u}, 0u, decl);
    }
    {
        met_clear_decl(decl);
        decl[kVerbDrink] = 18;
        decl[kVerbToilet] = 20;
        visit(RoomBox{56u, 51u, 3u, 7u, 10u, 3u}, 0u, decl);
    }
    {
        met_clear_decl(decl);
        decl[kVerbShelter] = 24;
        decl[kVerbStore] = 16;
        decl[kVerbSocial] = 12;
        visit(RoomBox{44u, 63u, 3u, 18u, 6u, 3u}, kRoomTagHermetic, decl);
    }

    const RoomBox tunnels[3] = {
        RoomBox{48u, 27u, 3u, 12u, 6u, 3u},
        RoomBox{112u, 27u, 3u, 7u, 6u, 3u},
        RoomBox{8u, 91u, 3u, 20u, 6u, 3u},
    };
    for (int ti = 0; ti < 3; ++ti) {
        met_clear_decl(decl);
        decl[kVerbSocial] = 10;
        decl[kVerbStore] = 10;
        visit(tunnels[ti], 0u, decl);
    }
}

struct MetRect {
    int x0, y0, x1, y1;
};

inline constexpr int kMetFootSub = 4;
inline constexpr int kMetBodyR = 2;
inline constexpr int kMetBodyH = 8;
inline constexpr int kMetSupportMin = 12;
inline constexpr int kMetMobMinH = 4;
inline constexpr int kMetMobMaxH = 16;
inline constexpr int kMetMobLiftClear = 8;
inline constexpr std::uint32_t kMetResidentPoints = 2u * 82u;
inline constexpr std::uint32_t kMetMobPoints = 32u;

struct MetMobZone {
    MetRect r;
    int z;
};

void met_atom_xyz(const GravityFrame& f, int a, int b, int u, int w[3]) {
    constexpr int n = kMacroDim * kSubDim;
    w[f.tanA] = wrapi(a, n);
    w[f.tanB] = wrapi(b, n);
    w[f.axis] = wrapi(f.upSign * u, n);
}

bool met_solid(const World& world, const GravityFrame& f, int a, int b, int u) {
    int w[3];
    met_atom_xyz(f, a, b, u, w);
    const SubMask& m =
        world.grid().mask(w[0] / kSubDim, w[1] / kSubDim, w[2] / kSubDim);
    const int bit = sub_bit(w[0] % kSubDim, w[1] % kSubDim, w[2] % kSubDim);
    return (m.words[bit / 64] >> (bit % 64)) & 1u;
}

bool met_clear(const World& world, const GravityFrame& f, int a, int b, int u) {
    if (met_solid(world, f, a, b, u)) return false;
    int w[3];
    met_atom_xyz(f, a, b, u, w);
    return sub_material_at(world, w[0] / kSubDim, w[1] / kSubDim, w[2] / kSubDim,
                           w[0] % kSubDim, w[1] % kSubDim,
                           w[2] % kSubDim) == kCellAir;
}

bool met_supported(const World& world, const GravityFrame& f, int a, int b, int u) {
    int solid = 0;
    for (int db = -2; db < 2; ++db)
        for (int da = -2; da < 2; ++da)
            if (met_solid(world, f, a + da, b + db, u - 1)) ++solid;
    return solid >= kMetSupportMin;
}

int met_free_height(const World& world, const GravityFrame& f, int a, int b, int u,
                    int r, int maxH) {
    for (int h = 0; h < maxH; ++h)
        for (int db = -r; db <= r; ++db)
            for (int da = -r; da <= r; ++da)
                if (met_solid(world, f, a + da, b + db, u + h)) return h;
    return maxH;
}

std::uint16_t met_mob_fit(const World& world, const GravityFrame& f, int a, int b,
                          int u) {
    std::uint16_t best = 0;
    int bestVolume = 0;
    for (int w = 8; w >= 4; w -= 2) {
        const int h = met_free_height(world, f, a, b, u, w / 2, kMetMobMaxH);
        if (h >= kMetMobMinH && w * w * h > bestVolume) {
            bestVolume = w * w * h;
            best = spawn_fit(w, h);
        }
    }
    return best;
}

bool met_foot_in_cell(const World& world, const GravityFrame& f, const int cell[3],
                      int bodyR, int bodyH, int foot[3]) {
    const int a = cell[f.tanA] * kSubDim + kMetFootSub;
    const int b = cell[f.tanB] * kSubDim + kMetFootSub;
    const int u0 = f.upSign > 0 ? cell[f.axis] * kSubDim
                                : -(cell[f.axis] * kSubDim + kSubDim - 1);
    for (int u = u0; u < u0 + kSubDim; ++u) {
        if (!met_clear(world, f, a, b, u)) continue;
        if (!met_solid(world, f, a, b, u - 1)) continue;
        if (!met_supported(world, f, a, b, u)) continue;
        if (met_free_height(world, f, a, b, u, bodyR, bodyH) < bodyH) continue;
        foot[0] = a;
        foot[1] = b;
        foot[2] = u;
        return true;
    }
    return false;
}

Place met_foot_place(const GravityFrame& f, const int foot[3]) {
    int w[3];
    met_atom_xyz(f, foot[0], foot[1], foot[2], w);
    return place_of_atoms(w[0], w[1], w[2]);
}

int met_lift_distance(const GravityFrame& f, const int cell[3]) {
    int best = kMacroDim;
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0u, hb = 0u;
        fast_hub_cell(hub, ha, hb);
        const int da = std::abs(wrap_delta(ha, cell[f.tanA], kMacroDim));
        const int db = std::abs(wrap_delta(hb, cell[f.tanB], kMacroDim));
        best = std::min(best, std::max(da, db));
    }
    return best;
}

bool met_in_doorway(const std::vector<Doorway>& doors, const int cell[3]) {
    for (const Doorway& d : doors)
        if (d.cx == cell[0] && d.cy == cell[1] && cell[2] >= d.cz &&
            cell[2] < d.cz + d.h)
            return true;
    return false;
}

bool met_in_box(const RoomBox& b, const int cell[3]) {
    return wrap_macro(cell[0] - b.x) < b.sx && wrap_macro(cell[1] - b.y) < b.sy &&
           wrap_macro(cell[2] - b.z) < b.sz;
}

std::uint32_t met_resident_points(const World& world, const GravityFrame& f,
                                  const std::vector<RoomBox>& boxes,
                                  const std::vector<Doorway>& doors, int number,
                                  std::uint32_t seed, SpawnPoints& out) {
    std::vector<Place> cands;
    std::vector<std::uint32_t> first(boxes.size() + 1, 0u);
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        first[i] = static_cast<std::uint32_t>(cands.size());
        const RoomBox& b = boxes[i];
        for (int dz = 0; dz < b.sz; ++dz)
            for (int dy = 0; dy < b.sy; ++dy)
                for (int dx = 0; dx < b.sx; ++dx) {
                    const int cell[3] = {wrap_macro(b.x + dx), wrap_macro(b.y + dy),
                                         wrap_macro(b.z + dz)};
                    bool claimed = false;
                    for (std::size_t j = 0; j < i && !claimed; ++j)
                        claimed = met_in_box(boxes[j], cell);
                    if (claimed || met_in_doorway(doors, cell) ||
                        met_lift_distance(f, cell) <= kFastShaftR) continue;
                    int foot[3];
                    if (met_foot_in_cell(world, f, cell, kMetBodyR, kMetBodyH, foot))
                        cands.push_back(met_foot_place(f, foot));
                }
    }
    first[boxes.size()] = static_cast<std::uint32_t>(cands.size());
    if (cands.empty()) return 0u;

    const std::uint64_t area = cands.size();
    std::vector<std::uint32_t> quota(boxes.size(), 0u);
    std::vector<std::uint64_t> rest(boxes.size(), 0u);
    std::uint32_t sum = 0u;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const std::uint32_t n = first[i + 1] - first[i];
        if (n == 0u) continue;
        const std::uint64_t share = std::uint64_t{kMetResidentPoints} * n;
        quota[i] = std::min<std::uint32_t>(
            n, std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(share / area)));
        rest[i] = share % area;
        sum += quota[i];
    }
    while (sum < kMetResidentPoints) {
        std::size_t best = boxes.size();
        for (std::size_t i = 0; i < boxes.size(); ++i)
            if (quota[i] < first[i + 1] - first[i] &&
                (best == boxes.size() || rest[i] > rest[best]))
                best = i;
        if (best == boxes.size()) break;
        ++quota[best];
        rest[best] = 0u;
        ++sum;
    }

    std::uint32_t placed = 0u;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const std::uint32_t n = first[i + 1] - first[i];
        if (quota[i] == 0u) continue;
        const std::uint32_t off =
            hash3(static_cast<std::uint32_t>(number), seed,
                  static_cast<std::uint32_t>(i)) % n;
        for (std::uint32_t k = 0; k < quota[i]; ++k) {
            const std::uint32_t j = static_cast<std::uint32_t>(
                (off + std::uint64_t{k} * n / quota[i]) % n);
            if (spawn_point(out, cands[first[i] + j], SpawnWho::Resident)) ++placed;
        }
    }
    return placed;
}

std::uint32_t met_mob_points(const World& world, const GravityFrame& f,
                             const std::vector<RoomBox>& boxes,
                             const std::vector<Doorway>& doors,
                             const MetSeedLayout& lay, SpawnPoints& out) {
    std::vector<MetMobZone> zones;
    zones.push_back({{0, 0, kMetDimG - 1, kMetDimG - 1}, kMetroGroundCoord - 1});
    zones.push_back({{0, 0, kMetDimG - 1, kMetDimG - 1}, kMetroGroundCoord});
    zones.push_back({{0, 0, kMetDimG - 1, kMetDimG - 1}, kMetDeckWalkZ});

    std::vector<std::uint64_t> seen(kMacroCells / 64, 0u);
    std::vector<std::array<int, 3>> cells;
    std::vector<Place> cands;
    for (const MetMobZone& zn : zones)
        for (int y = zn.r.y0; y <= zn.r.y1; ++y)
            for (int x = zn.r.x0; x <= zn.r.x1; ++x) {
                const int cell[3] = {wrap_macro(x), wrap_macro(y), wrap_macro(zn.z)};
                const std::size_t ci = macro_index(cell[0], cell[1], cell[2]);
                if ((seen[ci / 64] >> (ci % 64)) & 1u) continue;
                seen[ci / 64] |= std::uint64_t{1} << (ci % 64);
                if (met_in_doorway(doors, cell) || met_in_secret_s1a(x, y, lay) ||
                    met_in_secret_s1b(x, y, lay))
                    continue;
                if (met_lift_distance(f, cell) < kMetMobLiftClear) continue;
                bool inRoom = false;
                for (const RoomBox& b : boxes) inRoom = inRoom || met_in_box(b, cell);
                if (inRoom) continue;
                int foot[3];
                if (!met_foot_in_cell(world, f, cell, kMetBodyR, kMetMobMinH, foot))
                    continue;
                cells.push_back({cell[0], cell[1], cell[2]});
                cands.push_back(met_foot_place(f, foot));
            }

    std::vector<std::uint32_t> far(cands.size());
    for (std::size_t i = 0; i < cands.size(); ++i) {
        const int d = met_lift_distance(f, cells[i].data());
        far[i] = static_cast<std::uint32_t>(d * d);
    }
    std::uint32_t placed = 0u;
    for (std::uint32_t k = 0; k < kMetMobPoints; ++k) {
        std::size_t pick = cands.size();
        for (std::size_t i = 0; i < cands.size(); ++i)
            if (far[i] > 0u && (pick == cands.size() || far[i] > far[pick])) pick = i;
        if (pick == cands.size()) break;
        int foot[3];
        met_foot_in_cell(world, f, cells[pick].data(), kMetBodyR, kMetMobMinH, foot);
        if (spawn_point(out, cands[pick], SpawnWho::Mob,
                        met_mob_fit(world, f, foot[0], foot[1], foot[2])))
            ++placed;
        for (std::size_t i = 0; i < cands.size(); ++i) {
            int d2 = 0;
            for (int ax = 0; ax < 3; ++ax) {
                const int d = wrap_delta(cells[pick][ax], cells[i][ax], kMacroDim);
                d2 += d * d;
            }
            far[i] = std::min(far[i], static_cast<std::uint32_t>(d2));
        }
    }
    return placed;
}

}

std::uint32_t metro_rooms(int number, std::uint32_t seed, FloorRooms& out) {
    std::uint32_t n = 0u;
    met_room_plan([&](const RoomBox& b, std::uint16_t tags, const std::int16_t* decl) {
        const std::uint16_t owner = floor_room_owner(seed, number, n, tags);
        if (room_declare(out, &b, 1, tags, owner, decl) != kNoRoom) ++n;
    });
    return n;
}

std::uint32_t metro_points(const World& world, int number, std::uint32_t seed,
                           SpawnPoints& out) {
    std::vector<RoomBox> boxes;
    met_room_plan([&](const RoomBox& b, std::uint16_t, const std::int16_t*) {
        boxes.push_back(b);
    });
    const GravityFrame f = regime_frame(kMetroGravity);
    std::vector<Doorway> doors;
    metro_doorways(number, seed, doors);
    const std::uint32_t residents =
        met_resident_points(world, f, boxes, doors, number, seed, out);
    const std::uint32_t mobs =
        met_mob_points(world, f, boxes, doors, met_layout_of(seed, number), out);
    std::printf("[metro] точки: жителей %u, мобов %u\n", residents, mobs);
    return residents + mobs;
}

}
