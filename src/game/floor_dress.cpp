#include "game/floor_dress.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <utility>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "game/fast_travel.h"
#include "game/light_table.h"
#include "game/network.h"
#include "game/prop_light.h"
#include "game/prop_system.h"
#include "game/prop_table.h"
#include "game/room.h"
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/lattice.h"
#include "world/macro_grid.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

constexpr std::uint32_t kSaltWall = 0x33333333u;
constexpr std::uint32_t kSaltLight = 0x44444444u;
// свой поток бросков: станок не коррелирует с панелью той же клетки
constexpr std::uint32_t kSaltFloorDevice = 0x55555555u;

int lamp_light_radius_cells() {
    const int r = static_cast<int>(light_def(light_row("bare_bulb")).radiusMm /
                                   1000u / static_cast<std::uint32_t>(kCellSize));
    return r > 0 ? r : 1;
}

// шаг — степень двойки, делящая 128: иначе короткий последний блок сгустит лампы на шве тора
int lamp_pitch_cells() {
    const int span = 2 * lamp_light_radius_cells();
    int pitch = 1;
    while (pitch * 2 <= span && (kMacroDim % (pitch * 2)) == 0) pitch *= 2;
    return pitch;
}

constexpr float kHalfPi = 1.5707963267948966f;

} // namespace

std::uint32_t seed_wall_interactables(Registry& reg, const World& world,
                                      LayerId layer, std::uint32_t seed,
                                      const DeviceBand* bands,
                                      std::size_t bandCount)
{
    if (bands == nullptr) bandCount = 0;
    std::uint32_t count = 0;

    const SeedFaces faces = seed_faces(world.gravity());
    SeedFace walls[2 * 3];
    int nWalls = 0;
    for (int a = 0; a < 3; ++a) {
        if (!faces.tangent[a]) continue;
        walls[nWalls++] = SeedFace{a, -1};
        walls[nWalls++] = SeedFace{a, +1};
    }
    if (nWalls == 0) return 0; // недостижимо: любой фрейм объявляет две оси

    for (int z = 0; z < kMacroDim; ++z) {
        for (int y = 0; y < kMacroDim; ++y) {
            for (int x = 0; x < kMacroDim; ++x) {
                if (cell_full_solid(world, x, y, z)) continue;

                int wi = -1;
                for (int i = 0; i < nWalls && wi < 0; ++i) {
                    const SeedCell nb =
                        seed_step(x, y, z, walls[i].axis, walls[i].sign);
                    const std::uint8_t wf =
                        anchor_face_pack(walls[i].axis, -walls[i].sign);
                    if (surface_face_at(world, nb.x, nb.y, nb.z, wf).columns > 0)
                        wi = i;
                }
                if (wi < 0) continue;
                const SeedFace wall = walls[wi];

                const std::uint32_t rngWall = giga::spatial_hash(x, y, z, seed ^ kSaltWall);
                const std::uint32_t wsel = rngWall % 2000;

                PropId pid{};
                LightId lid = kNoLight;
                InteractId iid = kNoInteract;
                bool picked = false;
                std::uint32_t acc = 0;
                for (std::size_t b = 0; b < bandCount && !picked; ++b) {
                    if (bands[b].per2000 == 0) continue; // пустой слот
                    acc += bands[b].per2000;
                    if (wsel < acc) {
                        pid = bands[b].prop;
                        lid = bands[b].light;
                        iid = bands[b].interact;
                        picked = true;
                    }
                }
                if (!picked) continue;

                // Грань СТЕНЫ: её нормаль смотрит от стены к воздуху, т.е.
                // шаг, обратный шагу от клетки к стене.
                const std::uint8_t wallFace =
                    anchor_face_pack(wall.axis, -wall.sign);

                const SeedCell wc = seed_step(x, y, z, wall.axis, wall.sign);
                Entity e = place_prop_on_wall(reg, world, layer, wc.x, wc.y,
                                              wc.z, wallFace, pid);
                if (e != entt::null) {
                    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
                    if (lid != kNoLight) attach_prop_light(reg, e, lid);
                    ++count;
                }
            }
        }
    }
    return count;
}


std::uint32_t seed_floor_standing_devices(Registry& reg, const World& world,
                                          LayerId layer, std::uint32_t seed,
                                          const DeviceBand* bands,
                                          std::size_t bandCount)
{
    if (bands == nullptr) bandCount = 0;
    std::uint32_t count = 0;

    const SeedFaces faces = seed_faces(world.gravity());

    for (int z = 0; z < kMacroDim; ++z) {
        for (int y = 0; y < kMacroDim; ++y) {
            for (int x = 0; x < kMacroDim; ++x) {
                if (cell_full_solid(world, x, y, z)) continue;

                int upAxis = 0;
                int upSign = 0;
                SeedFace wall{};
                bool foundSupport = false;
                for (int i = 0; i < faces.nDown && !foundSupport; ++i) {
                    const SeedCell s =
                        seed_step(x, y, z, faces.down[i].axis, faces.down[i].sign);
                    const std::uint8_t ff =
                        anchor_face_pack(faces.down[i].axis, -faces.down[i].sign);
                    if (surface_face_at(world, s.x, s.y, s.z, ff).columns == 0)
                        continue;

                    const int ax = faces.down[i].axis;
                    for (int a = 0; a < 3 && !foundSupport; ++a) {
                        if (a == ax || !faces.tangent[a]) continue;
                        for (int sg = -1; sg <= 1 && !foundSupport; sg += 2) {
                            const SeedCell nb = seed_step(x, y, z, a, sg);
                            const std::uint8_t wf = anchor_face_pack(a, -sg);
                            if (surface_face_at(world, nb.x, nb.y, nb.z, wf).columns > 0) {
                                upAxis = ax;
                                upSign = -faces.down[i].sign;
                                wall = SeedFace{a, sg};
                                foundSupport = true;
                            }
                        }
                    }
                }
                if (!foundSupport) continue;

                const std::uint32_t rngF =
                    giga::spatial_hash(x, y, z, seed ^ kSaltFloorDevice);
                const std::uint32_t wsel = rngF % 2000;

                // Полосы — из строки этажа (FloorSpec::floorDevices), та же
                // арифметика накопления, что у стен.
                PropId pid{};
                LightId lid = kNoLight;
                InteractId iid = kNoInteract;
                bool picked = false;
                std::uint32_t acc = 0;
                for (std::size_t b = 0; b < bandCount && !picked; ++b) {
                    if (bands[b].per2000 == 0) continue;
                    acc += bands[b].per2000;
                    if (wsel < acc) {
                        pid = bands[b].prop;
                        lid = bands[b].light;
                        iid = bands[b].interact;
                        picked = true;
                    }
                }
                if (!picked) continue;

                const std::uint8_t floorFace = anchor_face_pack(upAxis, upSign);
                const SeedCell fc = seed_step(x, y, z, upAxis, -upSign);
                Entity e = place_prop_standing(
                    reg, world, layer, fc.x, fc.y, fc.z, floorFace,
                    anchor_face_pack(wall.axis, -wall.sign), pid);
                if (e != entt::null) {
                    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
                    if (lid != kNoLight) attach_prop_light(reg, e, lid);
                    ++count;
                }
            }
        }
    }
    return count;
}

std::uint32_t seed_ceiling_lights(Registry& reg, const World& world,
                                  LayerId layer, std::uint32_t seed,
                                  const DeviceBand* mix, std::size_t mixCount)
{
    if (mix == nullptr) mixCount = 0;
    // знаменатель — Σ весов, а не 2000: плотность ламп задаёт решётка блоков, веса — лишь смесь
    std::uint32_t mixTotal = 0;
    for (std::size_t b = 0; b < mixCount; ++b) mixTotal += mix[b].per2000;
    if (mixTotal == 0) return 0;

    std::uint32_t count = 0;

    const int pitch = lamp_pitch_cells();               // 8 cells = 16 m
    const int headroom = lamp_light_radius_cells();     // 6 cells = the bulb's own reach

    const SeedFaces faces = seed_faces(world.gravity());

    int div[3], dim[3];
    for (int a = 0; a < 3; ++a) {
        div[a] = faces.tangent[a] ? pitch : 1; // pitch делит kMacroDim по построению
        dim[a] = kMacroDim / div[a];
    }
    const auto block_index = [&](int x, int y, int z) {
        return (static_cast<std::size_t>(z / div[2]) * dim[1] + y / div[1]) *
                   dim[0] +
               x / div[0];
    };

    struct Slot {
        std::uint32_t score;
        std::int16_t x, y, z; // клетка-кандидат (воздух под потолком)
        std::uint8_t face;    // ЗАНЯТАЯ грань опоры (anchor_face_pack)
        bool used;            // слот занят победителем блока
    };
    std::vector<Slot> best(
        static_cast<std::size_t>(dim[0]) * dim[1] * dim[2],
        Slot{0xFFFFFFFFu, 0, 0, 0, 0, false});

    for (int z = 0; z < kMacroDim; ++z) {
        for (int y = 0; y < kMacroDim; ++y) {
            for (int x = 0; x < kMacroDim; ++x) {
                if (cell_full_solid(world, x, y, z)) continue;

                // Первая экспонированная грань «вверх» = потолок и локальный фрейм лампы.
                int ui = -1;
                std::uint8_t hangFace = 0;
                for (int i = 0; i < faces.nUp && ui < 0; ++i) {
                    const SeedCell c =
                        seed_step(x, y, z, faces.up[i].axis, faces.up[i].sign);
                    const std::uint8_t hf =
                        anchor_face_pack(faces.up[i].axis, -faces.up[i].sign);
                    if (surface_face_at(world, c.x, c.y, c.z, hf).columns > 0) {
                        ui = i;
                        hangFace = hf;
                    }
                }
                if (ui < 0) continue;
                const int upAxis = faces.up[ui].axis;
                const int upSign = faces.up[ui].sign;

                // стены по обе стороны касательной оси — перемычка проёма: лампа там висела бы в воздухе
                bool niche = false;
                for (int a = 0; a < 3 && !niche; ++a) {
                    if (a == upAxis) continue;
                    const SeedCell lo = seed_step(x, y, z, a, -1);
                    const SeedCell hi = seed_step(x, y, z, a, +1);
                    niche = surface_face_at(world, lo.x, lo.y, lo.z,
                                            anchor_face_pack(a, +1)).columns > 0 &&
                            surface_face_at(world, hi.x, hi.y, hi.z,
                                            anchor_face_pack(a, -1)).columns > 0;
                }
                if (niche) continue;

                bool standable = false;
                for (int dd = 1; dd <= headroom && !standable; ++dd) {
                    const SeedCell s = seed_step(x, y, z, upAxis, -upSign * dd);
                    standable = cell_has_solid(world, s.x, s.y, s.z);
                }
                if (!standable) continue;

                const std::uint32_t score =
                    giga::spatial_hash(x, y, z, seed ^ kSaltLight);
                Slot& slot = best[block_index(x, y, z)];
                if (score >= slot.score) continue;
                slot = Slot{score, static_cast<std::int16_t>(x),
                            static_cast<std::int16_t>(y),
                            static_cast<std::int16_t>(z), hangFace, true};
            }
        }
    }

    for (std::size_t bi = 0; bi < best.size(); ++bi) {
        const Slot& slot = best[bi];
        if (!slot.used) continue;
        // Локальный фрейм плафона — из ЗАНЯТОЙ грани: её нормаль смотрит от
        // потолка к лампе, т.е. «вниз», значит «вверх» — обратный знак.
        const int upAxis = anchor_face_axis(slot.face);
        const int upSign = -anchor_face_dir(slot.face);
        // Клетка потолка. НЕврапнутая — она едет в МЕТРЫ (врап здесь дал бы
        // призрак через шов на четверть мира); байты якоря врапает примитив.
        const SeedCell cc = seed_step(slot.x, slot.y, slot.z, upAxis, upSign);

        const std::uint32_t sel = slot.score % mixTotal;
        PropId pid{};
        LightId lid = kNoLight;
        bool picked = false;
        std::uint32_t acc = 0;
        for (std::size_t b = 0; b < mixCount && !picked; ++b) {
            if (mix[b].per2000 == 0) continue;
            acc += mix[b].per2000;
            if (sel < acc) {
                pid = mix[b].prop;
                lid = mix[b].light;
                picked = true;
            }
        }
        if (!picked) continue; // недостижимо: sel < mixTotal == acc
        const float yaw = static_cast<float>(slot.score % 4u) * kHalfPi;

        Entity e = place_prop_hanging(reg, world, layer, cc.x, cc.y, cc.z,
                                      slot.face, pid, /*dropM=*/0.14f, yaw);
        if (e != entt::null) {
            if (lid != kNoLight) attach_prop_light(reg, e, lid);
            ++count;
        }
    }
    return count;
}

namespace {

inline constexpr int kDressDir[6][3] = {
    { 1,  0,  0}, {-1,  0,  0},
    { 0,  1,  0}, { 0, -1,  0},
    { 0,  0,  1}, { 0,  0, -1},
};

struct DressCell {
    int x = 0;
    int y = 0;
    int z = 0;
};

inline DressCell dress_frame_pt(const GravityFrame& gf, int a, int b, int h) {
    int c[3] = {0, 0, 0};
    c[gf.tanA] = wrap_macro(a);
    c[gf.tanB] = wrap_macro(b);
    c[gf.axis] = wrap_macro(h);
    return DressCell{c[0], c[1], c[2]};
}

inline std::uint32_t dress_ci(int x, int y, int z) {
    return static_cast<std::uint32_t>(
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z)));
}

inline DressCell dress_coords(std::uint32_t ci) {
    return DressCell{
        static_cast<int>(ci % kMacroDim),
        static_cast<int>((ci / kMacroDim) % kMacroDim),
        static_cast<int>(ci / (kMacroDim * kMacroDim)),
    };
}

inline bool dress_bit_get(const std::vector<std::uint64_t>& bits,
                          std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    return w < bits.size() && ((bits[w] >> (ci & 63u)) & 1ull) != 0ull;
}

inline void dress_bit_set(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] |= 1ull << (ci & 63u);
}

inline void dress_bit_clear(std::vector<std::uint64_t>& bits, std::uint32_t ci) {
    const std::size_t w = static_cast<std::size_t>(ci) >> 6;
    if (w < bits.size()) bits[w] &= ~(1ull << (ci & 63u));
}

struct DressNetState {
    std::vector<std::uint64_t> routed;
    std::vector<std::uint64_t> forbidden;
    std::vector<std::uint64_t> consumed;
    std::vector<std::uint64_t> nodeUsed;
    std::vector<std::uint64_t> visited;
    std::vector<std::uint32_t> touched;
    std::vector<std::uint32_t> qCell;
    std::vector<std::int32_t> qParent;

    DressNetState()
        : routed(kMacroCells / 64u, 0ull),
          forbidden(kMacroCells / 64u, 0ull),
          consumed(kMacroCells / 64u, 0ull),
          nodeUsed(kMacroCells / 64u, 0ull),
          visited(kMacroCells / 64u, 0ull) {
        touched.reserve(512u);
        qCell.reserve(512u);
        qParent.reserve(512u);
    }

    void reset_domain() {
        std::fill(routed.begin(), routed.end(), 0ull);
        std::fill(forbidden.begin(), forbidden.end(), 0ull);
        std::fill(consumed.begin(), consumed.end(), 0ull);
        std::fill(nodeUsed.begin(), nodeUsed.end(), 0ull);
    }

    void clear_visited() {
        for (std::uint32_t ci : touched) dress_bit_clear(visited, ci);
        touched.clear();
    }

    bool add_route(NetworkTopology& topo, NetworkDomain dom,
                   const MacroGrid& grid, int x, int y, int z) {
        const int wx = wrap_macro(x);
        const int wy = wrap_macro(y);
        const int wz = wrap_macro(z);
        const std::uint32_t ci = dress_ci(wx, wy, wz);
        if (grid.masks()[ci].empty() || dress_bit_get(forbidden, ci))
            return false;
        if (!dress_bit_get(routed, ci)) {
            dress_bit_set(routed, ci);
            network_add_route_cell(topo, dom, wx, wy, wz);
        }
        return true;
    }

    bool add_consumer_once(NetworkTopology& topo, NetworkDomain dom,
                           int x, int y, int z, std::uint32_t tag) {
        const std::uint32_t ci = dress_ci(x, y, z);
        if (dress_bit_get(consumed, ci)) return false;
        dress_bit_set(consumed, ci);
        return network_add_consumer(topo, dom, x, y, z, tag) != kNoNetworkNode;
    }

    bool find_source_switch_pair(const MacroGrid& grid, const GravityFrame& gf,
                                 int a0, int b0, int h0,
                                 DressCell& outSrc, DressCell& outSw) const {
        for (int r = 0; r <= 4; ++r) {
            for (int dh = -r; dh <= r; ++dh) {
                for (int db = -r; db <= r; ++db) {
                    for (int da = -r; da <= r; ++da) {
                        if (r > 0 && std::abs(da) != r && std::abs(db) != r &&
                            std::abs(dh) != r)
                            continue;
                        const DressCell sc = dress_frame_pt(gf, a0 + da, b0 + db, h0 + dh);
                        const std::uint32_t sci = dress_ci(sc.x, sc.y, sc.z);
                        if (grid.masks()[sci].empty() || dress_bit_get(forbidden, sci) ||
                            dress_bit_get(routed, sci) || dress_bit_get(nodeUsed, sci))
                            continue;
                        for (int d = 0; d < 6; ++d) {
                            const int sx = wrap_macro(sc.x + kDressDir[d][0]);
                            const int sy = wrap_macro(sc.y + kDressDir[d][1]);
                            const int sz = wrap_macro(sc.z + kDressDir[d][2]);
                            const std::uint32_t swci = dress_ci(sx, sy, sz);
                            if (grid.masks()[swci].empty() || dress_bit_get(forbidden, swci) ||
                                dress_bit_get(routed, swci) || dress_bit_get(nodeUsed, swci))
                                continue;
                            bool hasExit = false;
                            for (int d2 = 0; d2 < 6; ++d2) {
                                const int ex = wrap_macro(sx + kDressDir[d2][0]);
                                const int ey = wrap_macro(sy + kDressDir[d2][1]);
                                const int ez = wrap_macro(sz + kDressDir[d2][2]);
                                const std::uint32_t eci = dress_ci(ex, ey, ez);
                                if (eci == sci) continue;
                                if (!grid.masks()[eci].empty() && !dress_bit_get(forbidden, eci)) {
                                    hasExit = true;
                                    break;
                                }
                            }
                            if (hasExit) {
                                outSrc = sc;
                                outSw = DressCell{sx, sy, sz};
                                return true;
                            }
                        }
                    }
                }
            }
        }
        return false;
    }

    std::uint16_t place_source_switch(NetworkTopology& topo, NetworkDomain dom,
                                      const MacroGrid& grid,
                                      const DressCell& src, const DressCell& sw,
                                      std::uint8_t supplyLevel,
                                      std::uint32_t tag) {
        const std::uint32_t sci = dress_ci(src.x, src.y, src.z);
        const std::uint32_t swci = dress_ci(sw.x, sw.y, sw.z);
        if (grid.masks()[sci].empty() || grid.masks()[swci].empty())
            return kNoNetworkNode;
        const std::uint16_t srcId = network_add_source(
            topo, dom, src.x, src.y, src.z, supplyLevel, true, tag);
        if (srcId == kNoNetworkNode) return kNoNetworkNode;
        network_add_route_cell(topo, dom, src.x, src.y, src.z);
        dress_bit_set(nodeUsed, sci);
        dress_bit_set(forbidden, sci);
        for (int d = 0; d < 6; ++d) {
            const std::uint32_t nci = dress_ci(src.x + kDressDir[d][0],
                                               src.y + kDressDir[d][1],
                                               src.z + kDressDir[d][2]);
            if (nci != swci) dress_bit_set(forbidden, nci);
        }
        (void)network_add_switch(topo, dom, sw.x, sw.y, sw.z, true, tag);
        dress_bit_set(nodeUsed, swci);
        if (!dress_bit_get(routed, swci)) {
            dress_bit_set(routed, swci);
            network_add_route_cell(topo, dom, sw.x, sw.y, sw.z);
        }
        return srcId;
    }

    void flood_solid_backbone(NetworkTopology& topo, NetworkDomain dom,
                              const MacroGrid& grid, const DressCell& seedCell,
                              std::size_t budget) {
        clear_visited();
        qCell.clear();
        const std::uint32_t startCi = dress_ci(seedCell.x, seedCell.y, seedCell.z);
        dress_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        for (std::size_t head = 0u; head < qCell.size() && head < budget; ++head) {
            const DressCell cur = dress_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                if (qCell.size() >= budget) break;
                const int nx = wrap_macro(cur.x + kDressDir[d][0]);
                const int ny = wrap_macro(cur.y + kDressDir[d][1]);
                const int nz = wrap_macro(cur.z + kDressDir[d][2]);
                const std::uint32_t nci = dress_ci(nx, ny, nz);
                if (dress_bit_get(visited, nci) || dress_bit_get(forbidden, nci))
                    continue;
                if (grid.masks()[nci].empty()) continue;
                dress_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                if (!dress_bit_get(routed, nci)) {
                    dress_bit_set(routed, nci);
                    network_add_route_cell(topo, dom, nx, ny, nz);
                }
            }
        }
        clear_visited();
    }

    bool connect_spur_to_routed(NetworkTopology& topo, NetworkDomain dom,
                                const MacroGrid& grid, const DressCell& start,
                                const DressCell& hint, std::size_t maxBfs) {
        const std::uint32_t startCi = dress_ci(start.x, start.y, start.z);
        if (grid.masks()[startCi].empty() || dress_bit_get(forbidden, startCi))
            return false;
        if (dress_bit_get(routed, startCi)) return true;

        std::array<std::uint32_t, 72> greedyPath{};
        std::size_t gLen = 0u;
        DressCell cur = start;
        greedyPath[gLen++] = startCi;
        for (int step = 0; step < 64 && gLen < greedyPath.size(); ++step) {
            const int d0[3] = {
                wrap_delta(cur.x, hint.x, kMacroDim),
                wrap_delta(cur.y, hint.y, kMacroDim),
                wrap_delta(cur.z, hint.z, kMacroDim),
            };
            int order[3] = {0, 1, 2};
            if (std::abs(d0[order[1]]) > std::abs(d0[order[0]]))
                std::swap(order[0], order[1]);
            if (std::abs(d0[order[2]]) > std::abs(d0[order[1]]))
                std::swap(order[1], order[2]);
            if (std::abs(d0[order[1]]) > std::abs(d0[order[0]]))
                std::swap(order[0], order[1]);

            bool stepped = false;
            for (int k = 0; k < 3; ++k) {
                const int ax = order[k];
                if (d0[ax] == 0) continue;
                int nc[3] = {cur.x, cur.y, cur.z};
                nc[ax] = wrap_macro(nc[ax] + (d0[ax] > 0 ? 1 : -1));
                const std::uint32_t nci = dress_ci(nc[0], nc[1], nc[2]);
                if (grid.masks()[nci].empty() || dress_bit_get(forbidden, nci))
                    continue;
                if (dress_bit_get(routed, nci)) {
                    for (std::size_t i = 0u; i < gLen; ++i) {
                        const DressCell p = dress_coords(greedyPath[i]);
                        add_route(topo, dom, grid, p.x, p.y, p.z);
                    }
                    return true;
                }
                cur = DressCell{nc[0], nc[1], nc[2]};
                greedyPath[gLen++] = nci;
                stepped = true;
                break;
            }
            if (!stepped) break;
        }

        clear_visited();
        qCell.clear();
        qParent.clear();
        dress_bit_set(visited, startCi);
        touched.push_back(startCi);
        qCell.push_back(startCi);
        qParent.push_back(-1);

        std::int32_t hitIdx = -1;
        for (std::size_t head = 0u; head < qCell.size() && head < maxBfs; ++head) {
            const DressCell p = dress_coords(qCell[head]);
            for (int d = 0; d < 6; ++d) {
                const int nx = wrap_macro(p.x + kDressDir[d][0]);
                const int ny = wrap_macro(p.y + kDressDir[d][1]);
                const int nz = wrap_macro(p.z + kDressDir[d][2]);
                const std::uint32_t nci = dress_ci(nx, ny, nz);
                if (!dress_bit_get(forbidden, nci) && dress_bit_get(routed, nci)) {
                    hitIdx = static_cast<std::int32_t>(head);
                    break;
                }
                if (qCell.size() >= maxBfs) continue;
                if (dress_bit_get(visited, nci) || dress_bit_get(forbidden, nci))
                    continue;
                if (grid.masks()[nci].empty()) continue;
                dress_bit_set(visited, nci);
                touched.push_back(nci);
                qCell.push_back(nci);
                qParent.push_back(static_cast<std::int32_t>(head));
            }
            if (hitIdx >= 0) break;
        }

        if (hitIdx >= 0) {
            for (std::int32_t idx = hitIdx; idx >= 0; idx = qParent[static_cast<std::size_t>(idx)]) {
                const DressCell p = dress_coords(qCell[static_cast<std::size_t>(idx)]);
                add_route(topo, dom, grid, p.x, p.y, p.z);
            }
            clear_visited();
            return true;
        }
        clear_visited();
        return false;
    }

    bool find_solid_anchor_for_cell(const MacroGrid& grid, const DressCell& pos,
                                    const SubVoxelAnchor* anc,
                                    DressCell& outAnchor) const {
        const std::uint32_t pci = dress_ci(pos.x, pos.y, pos.z);
        if (!grid.masks()[pci].empty() && !dress_bit_get(forbidden, pci)) {
            outAnchor = pos;
            return true;
        }
        if (anc != nullptr) {
            const int ax = wrap_macro(anc->cx);
            const int ay = wrap_macro(anc->cy);
            const int az = wrap_macro(anc->cz);
            const int md = std::abs(wrap_delta(pos.x, ax, kMacroDim)) +
                           std::abs(wrap_delta(pos.y, ay, kMacroDim)) +
                           std::abs(wrap_delta(pos.z, az, kMacroDim));
            const std::uint32_t aci = dress_ci(ax, ay, az);
            if (md <= 1 && !grid.masks()[aci].empty() &&
                !dress_bit_get(forbidden, aci)) {
                outAnchor = DressCell{ax, ay, az};
                return true;
            }
        }
        for (int d = 0; d < 6; ++d) {
            const int nx = wrap_macro(pos.x + kDressDir[d][0]);
            const int ny = wrap_macro(pos.y + kDressDir[d][1]);
            const int nz = wrap_macro(pos.z + kDressDir[d][2]);
            const std::uint32_t nci = dress_ci(nx, ny, nz);
            if (!grid.masks()[nci].empty() && !dress_bit_get(forbidden, nci)) {
                outAnchor = DressCell{nx, ny, nz};
                return true;
            }
        }
        return false;
    }
};

inline DressCell nearest_hub_hint(const GravityFrame& gf, const DressCell& c) {
    int bestHub = 0;
    int bestD = 0x7FFFFFFF;
    const int cv[3] = {c.x, c.y, c.z};
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
        std::uint8_t ha = 0u, hb = 0u;
        fast_hub_cell(hub, ha, hb);
        const int d = std::abs(wrap_delta(cv[gf.tanA], static_cast<int>(ha), kMacroDim)) +
                      std::abs(wrap_delta(cv[gf.tanB], static_cast<int>(hb), kMacroDim));
        if (d < bestD) {
            bestD = d;
            bestHub = hub;
        }
    }
    std::uint8_t ha = 0u, hb = 0u;
    fast_hub_cell(bestHub, ha, hb);
    return dress_frame_pt(gf, ha, hb, cv[gf.axis]);
}

}

std::uint32_t floor_dress_network(const Registry& reg, const World& world,
                                  const FloorRooms& rooms, LayerId layer,
                                  int number, std::uint32_t seed,
                                  NetworkTopology& topo) {
    (void)number;
    (void)seed;
    const MacroGrid& grid = world.grid();
    const GravityFrame gf = steer_frame_of(&world.gravity());
    DressNetState st;
    std::uint32_t wired = 0u;

    if (topo.empty()) {
        static constexpr std::uint8_t kPhaseTable[4][4] = {
            {100u, 100u, 75u, 40u},
            {100u,  95u, 65u, 35u},
            {100u,  90u, 70u, 30u},
            {100u, 100u, 60u, 25u},
        };
        const int tierH[2] = {2, wrap_macro(2 + kMacroDim / 2)};
        for (int tier = 0; tier < 2; ++tier) {
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t ha = 0u, hb = 0u;
                fast_hub_cell(hub, ha, hb);
                DressCell src{}, sw{};
                if (!st.find_source_switch_pair(grid, gf, ha + 2, hb + 2, tierH[tier], src, sw))
                    continue;
                const std::uint32_t tag =
                    0x50575200u | static_cast<std::uint32_t>((tier << 4) | hub);
                const std::uint16_t srcId = st.place_source_switch(
                    topo, NetworkDomain::Power, grid, src, sw, 0u, tag);
                if (srcId != kNoNetworkNode) {
                    const auto& ph = kPhaseTable[hub & 3];
                    network_set_source_phases(topo, srcId, ph[0], ph[1], ph[2], ph[3],
                                              static_cast<std::uint8_t>((hub + tier) & 3));
                    st.flood_solid_backbone(topo, NetworkDomain::Power, grid, sw, 256u);
                    ++wired;
                }
                if (tier == 0) {
                    const DressCell cab = dress_frame_pt(gf, ha, hb, 3);
                    DressCell cabAnc{};
                    if (st.find_solid_anchor_for_cell(grid, cab, nullptr, cabAnc) &&
                        st.connect_spur_to_routed(topo, NetworkDomain::Power, grid, cabAnc, sw, 128u)) {
                        if (st.add_consumer_once(topo, NetworkDomain::Power, cab.x, cab.y, cab.z, tag))
                            ++wired;
                    }
                }
            }
        }
    } else {
        for (const NetworkRouteCell& rc : topo.routes) {
            if (rc.domain != static_cast<std::uint8_t>(NetworkDomain::Power))
                continue;
            if (rc.ci < kMacroCells) dress_bit_set(st.routed, rc.ci);
        }
        for (const NetworkNode& nd : topo.nodes) {
            if (nd.domain != static_cast<std::uint8_t>(NetworkDomain::Power))
                continue;
            if (nd.ci >= kMacroCells) continue;
            dress_bit_set(st.nodeUsed, nd.ci);
            if (nd.kind == static_cast<std::uint8_t>(NetworkNodeKind::Source)) {
                dress_bit_clear(st.routed, nd.ci);
                dress_bit_set(st.forbidden, nd.ci);
                const DressCell sc = dress_coords(nd.ci);
                for (int d = 0; d < 6; ++d) {
                    dress_bit_set(st.forbidden,
                                  dress_ci(sc.x + kDressDir[d][0],
                                           sc.y + kDressDir[d][1],
                                           sc.z + kDressDir[d][2]));
                }
            } else if (nd.kind == static_cast<std::uint8_t>(NetworkNodeKind::Consumer)) {
                dress_bit_set(st.consumed, nd.ci);
            }
        }
    }

    std::uint32_t shieldsAdded = 0u;
    auto shieldView = reg.view<const Transform, const PropOf, const StaticPropTag>();
    for (auto e : shieldView) {
        if (shieldsAdded >= 24u) break;
        const Transform& tr = shieldView.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (shieldView.get<const PropOf>(e).id != PropId::ElectricalShield)
            continue;
        const DressCell pos{cell_of_metres(tr.pos.x), cell_of_metres(tr.pos.y),
                            cell_of_metres(tr.pos.z)};
        const SubVoxelAnchor* anc = reg.try_get<const SubVoxelAnchor>(e);
        DressCell wall{};
        if (!st.find_solid_anchor_for_cell(grid, pos, anc, wall)) continue;
        const std::uint32_t wci = dress_ci(wall.x, wall.y, wall.z);
        if (dress_bit_get(st.nodeUsed, wci) || dress_bit_get(st.forbidden, wci))
            continue;
        if (!st.connect_spur_to_routed(topo, NetworkDomain::Power, grid, wall,
                                       nearest_hub_hint(gf, wall), 96u))
            continue;
        if (network_add_switch(topo, NetworkDomain::Power, wall.x, wall.y, wall.z,
                               true, static_cast<std::uint32_t>(entt::to_integral(e))) !=
            kNoNetworkNode) {
            dress_bit_set(st.nodeUsed, wci);
            ++shieldsAdded;
            ++wired;
        }
    }

    std::uint32_t auxSources = 0u;
    auto lightView = reg.view<const Transform, const PropLight, const StaticPropTag>();
    for (auto e : lightView) {
        const Transform& tr = lightView.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const DressCell pos{cell_of_metres(tr.pos.x), cell_of_metres(tr.pos.y),
                            cell_of_metres(tr.pos.z)};
        if (dress_bit_get(st.consumed, dress_ci(pos.x, pos.y, pos.z))) continue;
        const SubVoxelAnchor* anc = reg.try_get<const SubVoxelAnchor>(e);
        DressCell wall{};
        if (!st.find_solid_anchor_for_cell(grid, pos, anc, wall)) continue;
        bool ok = st.connect_spur_to_routed(topo, NetworkDomain::Power, grid,
                                            wall, nearest_hub_hint(gf, wall), 256u);
        if (!ok && auxSources < 16u) {
            const int wv[3] = {wall.x, wall.y, wall.z};
            DressCell src{}, sw{};
            if (st.find_source_switch_pair(grid, gf, wv[gf.tanA], wv[gf.tanB], wv[gf.axis], src, sw)) {
                const std::uint16_t sid = st.place_source_switch(
                    topo, NetworkDomain::Power, grid, src, sw, 0u,
                    0x41555800u | auxSources);
                if (sid != kNoNetworkNode) {
                    network_set_source_phases(topo, sid, 100u, 90u, 65u, 30u,
                                              static_cast<std::uint8_t>(auxSources & 3u));
                    st.flood_solid_backbone(topo, NetworkDomain::Power, grid, sw, 96u);
                    ++auxSources;
                    ok = st.connect_spur_to_routed(topo, NetworkDomain::Power, grid, wall, sw, 128u);
                }
            }
        }
        if (ok && st.add_consumer_once(topo, NetworkDomain::Power, pos.x, pos.y, pos.z,
                                       static_cast<std::uint32_t>(entt::to_integral(e)))) {
            ++wired;
        }
    }

    bool hasWater = false;
    bool hasGas = false;
    for (const NetworkNode& nd : topo.nodes) {
        if (nd.domain == static_cast<std::uint8_t>(NetworkDomain::Water)) hasWater = true;
        if (nd.domain == static_cast<std::uint8_t>(NetworkDomain::Gas)) hasGas = true;
    }

    if (!hasWater || !hasGas) {
        const NetworkDomain doms[2] = {NetworkDomain::Water, NetworkDomain::Gas};
        const bool need[2] = {!hasWater, !hasGas};
        const int offA[2] = {-2, 2};
        const int offB[2] = {2, -2};
        for (int di = 0; di < 2; ++di) {
            if (!need[di]) continue;
            st.reset_domain();
            for (int hub = 0; hub < kFastHubsPerFloor; ++hub) {
                std::uint8_t ha = 0u, hb = 0u;
                fast_hub_cell(hub, ha, hb);
                DressCell src{}, sw{};
                if (!st.find_source_switch_pair(grid, gf, ha + offA[di], hb + offB[di], 2, src, sw))
                    continue;
                const std::uint32_t tag =
                    (di == 0 ? 0x57415400u : 0x47415300u) | static_cast<std::uint32_t>(hub);
                if (st.place_source_switch(topo, doms[di], grid, src, sw, 0u, tag) != kNoNetworkNode) {
                    st.flood_solid_backbone(topo, doms[di], grid, sw, 192u);
                    ++wired;
                }
            }
            std::uint32_t roomCons = 0u;
            for (std::size_t ri = 0u; ri < rooms.size() && roomCons < 96u; ++ri) {
                const RoomId rid = static_cast<RoomId>(ri + 1u);
                const auto decl = rooms.room_declared(rid);
                const bool match = di == 0
                    ? (decl[kVerbDrink] > 0 || decl[kVerbToilet] > 0 ||
                       (rooms.room_tags(rid) & kRoomTagHermetic) != 0u)
                    : (decl[kVerbEat] > 0 ||
                       (rooms.room_tags(rid) & kRoomTagHermetic) != 0u);
                if (!match) continue;
                const auto rboxes = rooms.room_boxes(rid);
                if (rboxes.empty()) continue;
                const RoomBox& bx = rboxes[0];
                const DressCell rp{bx.x, bx.y, bx.z};
                DressCell anc{};
                if (!st.find_solid_anchor_for_cell(grid, rp, nullptr, anc)) continue;
                if (st.connect_spur_to_routed(topo, doms[di], grid, anc,
                                              nearest_hub_hint(gf, anc), 128u)) {
                    if (st.add_consumer_once(topo, doms[di], rp.x, rp.y, rp.z, rid)) {
                        ++roomCons;
                        ++wired;
                    }
                }
            }
        }
    }

    return wired;
}

} // namespace giga::game
