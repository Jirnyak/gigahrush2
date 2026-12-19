#include "core/rng.h"
#include "game/floor_gen.h"

#include "core/table_guard.h"

#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "game/floor_modules.h"
#include "game/door.h"
#include "game/fast_travel.h"
#include "game/room.h"
#include "world/destruct.h"
#include "world/macro_grid.h"
#include "world/surface.h"
#include "world/world.h"

namespace giga::game {



static int floor_ground_z() { return kFloorArrivalCoord; }

static_assert(kFloorArrivalCoord == 3,
              "keep save.h kArrivalCoord in step with the lift contract");
constexpr bool lift_axis_ok(GravityRegime r) {
    return r == GravityRegime::NegZ || r == GravityRegime::PosZ ||
           r == GravityRegime::Zero;
}
constexpr bool all_grounds_at_arrival() {
    for (const FloorModuleRow& r : kFloorModules)
        if (r.groundCoord != kFloorArrivalCoord) return false;
    return true;
}
static_assert(all_grounds_at_arrival(),
              "земля модуля разъехалась с координатой прибытия лифта — верни геометрию "
              "или подними контракт и save.h");

constexpr bool all_frames_lift_compatible() {
    for (const FloorModuleRow& r : kFloorModules)
        if (!lift_axis_ok(r.gravity)) return false;
    return true;
}
static_assert(all_frames_lift_compatible(),
              "модуль объявил не-Z гравитационный фрейм; X/Y-этаж сегодня "
              "ломает kFloorArrivalCoord/fast_hub_* по Z, AABB тел по Z, "
              "покраску стен, туман pos.xy и yaw антуража в main.cpp. "
              "Закрой весь перечень до смены фрейма.");

static_assert(
    [] {
        for (const FloorModuleRow& r : kFloorModules)
            if (r.genVersion < 1u) return false;
        return true;
    }(),
    "every floor module declares genVersion >= 1: 0 is the pre-version save key");

static std::size_t kind_row(FloorKind kind) {
    const std::size_t k = static_cast<std::size_t>(kind);
    return k >= static_cast<std::size_t>(FloorKind::Count) ? 0 : k;
}

static std::size_t kind_row(const FloorSpec& spec) { return kind_row(spec.kind); }

const FloorSpec& floor_spec(FloorKind kind) { return kFloorModules[kind_row(kind)].rules; }

void floor_declare_rules(World& world, int number, const FloorSpec& spec,
                         unsigned seed) {
    kFloorModules[kind_row(spec)].declareRules(world, number, seed);
}

static LiftEntrances floor_lift_entrances(FloorKind kind, int number, unsigned seed) {
    LiftEntrances out{};
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub)
        out[static_cast<std::size_t>(hub)] = lift_entrance(kind, number, hub, seed);
    return out;
}

static std::uint32_t floor_doorways(int number, const FloorSpec& spec, unsigned seed,
                                    std::vector<Doorway>& out);

void floor_declare_doors(Doors& doors, int number, const FloorSpec& spec,
                         unsigned seed) {
    std::vector<Doorway> ways;
    floor_doorways(number, spec, seed, ways);
    door_declare(doors, ways, floor_lift_entrances(spec.kind, number, seed),
                 kFloorModules[kind_row(spec)].doorMaterial);
}

void floor_dress_lift_portals(Registry& reg, World& w, const Doors& doors,
                              int number, const FloorSpec& spec, unsigned seed,
                              LayerId layer, std::vector<std::uint32_t>& dirty) {
    dress_lift_portals(reg, w, doors, floor_lift_entrances(spec.kind, number, seed),
                       layer, dirty);
}

static std::uint32_t floor_doorways(int number, const FloorSpec& spec, unsigned seed,
                             std::vector<Doorway>& out) {
    return kFloorModules[kind_row(spec)].doorways(number, seed, out);
}

std::uint32_t module_gen_version(FloorKind kind) {
    return kFloorModules[kind_row(kind)].genVersion;
}

static void stamp_lift_pillars(World& world, int number, const FloorSpec& spec,
                               unsigned seed);

void generate_floor(World& world, int number, const FloorSpec& spec,
                    unsigned seed) {
    kFloorModules[kind_row(spec)].generate(world, number, seed);
    // Лифтовые столбы — поверх любого модуля (вывод у stamp_lift_pillars).
    stamp_lift_pillars(world, number, spec, seed);
}


void rooms_build(FloorRooms& rooms, int number, const FloorSpec& spec,
                 unsigned seed) {
    rooms_reset(rooms);
    (void)kFloorModules[kind_row(spec)].rooms(number, seed, rooms);
}

void rooms_declare(FloorRooms& rooms, int number, const FloorSpec& spec,
                   unsigned seed) {
    rooms_reset(rooms);
    const std::uint32_t n =
        kFloorModules[kind_row(spec)].rooms(number, seed, rooms);
    std::size_t cells = 0;
    for (const RoomFeature& f : rooms.features) cells += f.cells;
    std::printf("[rooms] %s floor %d: %u rooms, %zu cells\n", spec.name, number,
                n, cells);
    if (rooms.overlapCells != 0 || rooms.refused != 0)
        std::printf("[rooms] WARN floor %d: overlap=%u cells, refused=%u "
                    "declarations — модуль объявил пересекающиеся или пустые "
                    "зоны\n",
                    number, rooms.overlapCells, rooms.refused);
}

LiftEntrance lift_entrance(FloorKind kind, int number, int node, unsigned seed) {
    (void)kind;
    LiftEntrance e;
    e.h = floor_ground_z();
    // Сторона проёма — чистый хеш идентичности столба: свой на каждом этаже,
    // одинаковый в каждом прогоне (чистый хеш идентичности).
    e.side = static_cast<int>(
        hash_u32(static_cast<std::uint32_t>(seed) * 0x9E3779B9u ^
                 static_cast<std::uint32_t>(number) * 0x85EBCA6Bu ^
                 static_cast<std::uint32_t>(node) * 0x27220A95u) &
        3u);
    return e;
}

static constexpr int kLiftSideStep[4][2] = {
    {1, 0}, {-1, 0}, {0, 1}, {0, -1}};

inline void frame_cell(const GravityFrame& f, int a, int b, int h, int out[3]) {
    out[f.tanA] = wrap_macro(a);
    out[f.tanB] = wrap_macro(b);
    out[f.axis] = wrap_macro(h);
}

namespace {

void shield_lift_shafts(World& world) {
    const GravityFrame frame = steer_frame_of(&world.gravity());
    FloorMasks& fm = world.masks();
    fm.groups.reserve(fm.groups.size() + static_cast<std::size_t>(kFastHubsPerFloor));
    SubMask full;
    full.set_all();
    for (int node = 0; node < kFastHubsPerFloor; ++node) {
        std::uint8_t ca8 = 0, cb8 = 0;
        fast_hub_cell(node, ca8, cb8);
        MaskGroup g;
        g.cells.reserve(static_cast<std::size_t>(kMacroDim) * 9u);
        float ctr[3]{0.0f, 0.0f, 0.0f};
        ctr[frame.tanA] = (static_cast<float>(ca8) + 0.5f) * kCellSize;
        ctr[frame.tanB] = (static_cast<float>(cb8) + 0.5f) * kCellSize;
        ctr[frame.axis] = 0.5f * kWorldExtent;
        g.centre = vec3{ctr[0], ctr[1], ctr[2]};
        int wa[3], wb[3];
        for (int d = -1; d <= 1; ++d) {
            wa[d + 1] = wrap_macro(static_cast<int>(ca8) + d);
            wb[d + 1] = wrap_macro(static_cast<int>(cb8) + d);
        }
        for (int h = 0; h < kMacroDim; ++h)
            for (int ib = 0; ib < 3; ++ib)
                for (int ia = 0; ia < 3; ++ia) {
                    int c[3];
                    c[frame.tanA] = wa[ia];
                    c[frame.tanB] = wb[ib];
                    c[frame.axis] = h;
                    g.cells.push_back(MaskCell{
                        static_cast<std::uint32_t>(
                            macro_index(c[0], c[1], c[2])),
                        full});
                }
        fm.groups.push_back(std::move(g));
    }
}

void shield_hermetic_zones(World& world, const FloorRooms& rooms,
                           const std::vector<Doorway>& ways) {
    bool anyHermetic = false;
    for (const RoomFeature& feat : rooms.features) {
        if ((feat.tags & kRoomTagHermetic) != 0) {
            anyHermetic = true;
            break;
        }
    }
    if (!anyHermetic) return;

    FloorMasks& fm = world.masks();
    const SubMask* gridMasks = world.grid().masks().data();
    const bool useRoomAt =
        !rooms.roomAt.empty() && rooms.overlapCells == 0u;
    for (std::size_t ri = 0; ri < rooms.features.size(); ++ri) {
        if ((rooms.features[ri].tags & kRoomTagHermetic) == 0) continue;
        const RoomId rid = static_cast<RoomId>(ri + 1);
        const auto rboxes = rooms.room_boxes(rid);
        if (rboxes.empty()) continue;

        auto in_room = [&](int wx, int wy, int wz) {
            for (const RoomBox& ob : rboxes) {
                if (wrap_macro(wx - static_cast<int>(ob.x)) <
                        static_cast<int>(ob.sx) &&
                    wrap_macro(wy - static_cast<int>(ob.y)) <
                        static_cast<int>(ob.sy) &&
                    wrap_macro(wz - static_cast<int>(ob.z)) <
                        static_cast<int>(ob.sz))
                    return true;
            }
            return false;
        };

        MaskGroup g;
        const RoomBox& b0 = rboxes[0];
        float sumX = 0.0f, sumY = 0.0f, sumZ = 0.0f, vol = 0.0f;
        std::size_t shellEst = 0u;
        for (const RoomBox& b : rboxes) {
            const float w = static_cast<float>(b.sx) * b.sy * b.sz;
            sumX += (static_cast<float>(b0.x) +
                     static_cast<float>(wrap_delta(b0.x, b.x, kMacroDim)) +
                     0.5f * static_cast<float>(b.sx)) *
                    w;
            sumY += (static_cast<float>(b0.y) +
                     static_cast<float>(wrap_delta(b0.y, b.y, kMacroDim)) +
                     0.5f * static_cast<float>(b.sy)) *
                    w;
            sumZ += (static_cast<float>(b0.z) +
                     static_cast<float>(wrap_delta(b0.z, b.z, kMacroDim)) +
                     0.5f * static_cast<float>(b.sz)) *
                    w;
            vol += w;
            const std::size_t sx = b.sx, sy = b.sy, sz = b.sz;
            shellEst += 2u * ((sx + 2u) * (sy + 2u) +
                              (sx + 2u) * sz + sy * sz);
        }
        if (vol > 0.0f) {
            g.centre = wrap_pos(vec3{(sumX / vol) * kCellSize,
                                     (sumY / vol) * kCellSize,
                                     (sumZ / vol) * kCellSize},
                                kWorldExtent);
        }
        g.cells.reserve(shellEst);

        const bool multiBox = rboxes.size() > 1u;
        for (const RoomBox& b : rboxes) {
            const int sx = static_cast<int>(b.sx);
            const int sy = static_cast<int>(b.sy);
            const int sz = static_cast<int>(b.sz);
            for (int dz = -1; dz <= sz; ++dz) {
                const int wz = wrap_macro(static_cast<int>(b.z) + dz);
                const bool inZ = dz >= 0 && dz < sz;
                for (int dy = -1; dy <= sy; ++dy) {
                    const int wy = wrap_macro(static_cast<int>(b.y) + dy);
                    const int stepX = (inZ && dy >= 0 && dy < sy) ? (sx + 1) : 1;
                    for (int dx = -1; dx <= sx; dx += stepX) {
                        const int wx = wrap_macro(static_cast<int>(b.x) + dx);
                        const std::size_t ci = macro_index(wx, wy, wz);
                        if (multiBox &&
                            (useRoomAt ? (rooms.roomAt[ci] == rid)
                                       : in_room(wx, wy, wz)))
                            continue;
                        const SubMask& m = gridMasks[ci];
                        if (m.empty()) continue;
                        g.cells.push_back(
                            MaskCell{static_cast<std::uint32_t>(ci), m});
                    }
                }
            }
        }
        if (!g.cells.empty()) fm.groups.push_back(std::move(g));
    }

    const GravityFrame frame = steer_frame_of(&world.gravity());
    auto hermetic_side = [&](int cx, int cy, int cz) {
        const RoomId rid = room_at(rooms, cx, cy, cz);
        return (rooms.room_tags(rid) & kRoomTagHermetic) != 0;
    };
    for (const Doorway& w : ways) {
        if (w.leaf.empty() || w.h == 0) continue;
        const int wallAxis = w.axis == 0 ? frame.tanA : frame.tanB;
        int sideA[3] = {w.cx, w.cy, w.cz};
        int sideB[3] = {w.cx, w.cy, w.cz};
        sideA[wallAxis] -= 1;
        sideB[wallAxis] += 1;
        const bool herm = hermetic_side(sideA[0], sideA[1], sideA[2]) ||
                          hermetic_side(sideB[0], sideB[1], sideB[2]);
        if (!herm) continue;
        MaskGroup g;
        g.cells.reserve(static_cast<std::size_t>(w.h));
        const int rawBase[3] = {w.cx, w.cy, w.cz};
        const int base[3] = {wrap_macro(w.cx), wrap_macro(w.cy), wrap_macro(w.cz)};
        float ctr[3] = {(static_cast<float>(w.cx) + 0.5f) * kCellSize,
                        (static_cast<float>(w.cy) + 0.5f) * kCellSize,
                        (static_cast<float>(w.cz) + 0.5f) * kCellSize};
        ctr[frame.axis] =
            (static_cast<float>(rawBase[frame.axis]) + 0.5f +
             0.5f * static_cast<float>(static_cast<int>(w.h) - 1) *
                 static_cast<float>(frame.upSign)) *
            kCellSize;
        g.centre = wrap_pos(vec3{ctr[0], ctr[1], ctr[2]}, kWorldExtent);
        for (int dh = 0; dh < static_cast<int>(w.h); ++dh) {
            int c[3] = {base[0], base[1], base[2]};
            c[frame.axis] = wrap_macro(base[frame.axis] + dh * frame.upSign);
            const std::uint32_t ci = static_cast<std::uint32_t>(
                macro_index(c[0], c[1], c[2]));
            g.cells.push_back(MaskCell{ci, w.leaf});
        }
        fm.groups.push_back(std::move(g));
    }
}

} // namespace

static void stamp_protection(World& world, const FloorRooms& rooms,
                      const std::vector<Doorway>& ways) {
    world.masks().clear_all();
    shield_lift_shafts(world);
    const std::size_t shafts = world.masks().groups.size();
    shield_hermetic_zones(world, rooms, ways);
    world.masks().rebuild_shield_cache();
    std::size_t cells = 0;
    for (const MaskGroup& g : world.masks().groups) cells += g.cells.size();
    std::fprintf(stderr, "[щит] гермозон %zu (шахт %zu), клеток %zu\n",
                 world.masks().groups.size(), shafts, cells);
}

void stamp_protection(World& world, const FloorRooms& rooms, int number,
                      const FloorSpec& spec, unsigned seed) {
    std::vector<Doorway> ways;
    floor_doorways(number, spec, seed, ways);
    stamp_protection(world, rooms, ways);
}

static void stamp_lift_pillars(World& world, int number, const FloorSpec& spec,
                        unsigned seed) {
    const GravityFrame frame = steer_frame_of(&world.gravity());
    MacroGrid& g = world.grid();
    const CellType shaft = kFloorModules[kind_row(spec)].shaftMaterial;
    SubField<CellType>* sm =
        world.subfields().find<CellType>(kSubMaterialName);
    const bool hasPages = sm != nullptr && sm->pages_in_use() > 0u;
    const bool hasRemote = hasPages && !sm->remote_bits().empty();
    // страница суб-материалов под столбом умирает вместе с узором: иначе тип «бетон», а светит гипсом
    auto restamp_page = [&](int x, int y, int z, CellType t) {
        if (!hasPages) return;
        const std::size_t ci = macro_index(x, y, z);
        if (!sm->paged(ci)) return;
        if (!hasRemote || !sm->remote(ci)) {
            sm->drop_page(ci);
        } else if (CellType* pg = sm->page(ci)) {
            for (int b = 0; b < kSubVoxels; ++b) pg[b] = t;
        }
    };
    for (int node = 0; node < kFastHubsPerFloor; ++node) {
        std::uint8_t ca8 = 0, cb8 = 0;
        fast_hub_cell(node, ca8, cb8);
        const int ca = ca8, cb = cb8;
        int wa[3], wb[3];
        for (int d = -1; d <= 1; ++d) {
            wa[d + 1] = wrap_macro(ca + d);
            wb[d + 1] = wrap_macro(cb + d);
        }
        for (int h = 0; h < kMacroDim; ++h)
            for (int ib = 0; ib < 3; ++ib)
                for (int ia = 0; ia < 3; ++ia) {
                    int c[3];
                    c[frame.tanA] = wa[ia];
                    c[frame.tanB] = wb[ib];
                    c[frame.axis] = h;
                    if (ia == 1 && ib == 1) {
                        g.clear_cell(c[0], c[1], c[2]);
                        restamp_page(c[0], c[1], c[2], kCellAir);
                    } else {
                        g.fill_cell(c[0], c[1], c[2], shaft);
                        restamp_page(c[0], c[1], c[2], shaft);
                    }
                }
        const LiftEntrance e = lift_entrance(spec.kind, number, node, seed);
        int ent[3];
        frame_cell(frame, ca + kLiftSideStep[e.side][0],
                   cb + kLiftSideStep[e.side][1], e.h, ent);
        g.clear_cell(ent[0], ent[1], ent[2]);
        restamp_page(ent[0], ent[1], ent[2], kCellAir);

        const CabinCell cab = lift_cabin_cell(frame, node, e.h);
        for (const int side : {-frame.upSign, frame.upSign}) {
            int c[3] = {cab.cx, cab.cy, cab.cz};
            c[frame.axis] = wrap_macro(c[frame.axis] + side);
            g.fill_cell(c[0], c[1], c[2], shaft);
            restamp_page(c[0], c[1], c[2], shaft);
        }
    }
}

void floor_apply_rules(World& world, int number, const FloorSpec& spec,
                       unsigned seed) {
    kFloorModules[kind_row(spec)].applyRules(world, number, seed);
}

std::uint32_t floor_place_content(const FloorPlaceCtx& ctx) {
    const auto t0 = std::chrono::steady_clock::now();
    const std::uint32_t n = kFloorModules[kind_row(ctx.kind)].place(ctx);
    const float ms = std::chrono::duration<float, std::milli>(
                         std::chrono::steady_clock::now() - t0)
                         .count();
    std::printf("[content] %s floor %d: %u вещей поставил модуль, %.0f ms\n",
                floor_spec(ctx.kind).name, ctx.number, n, ms);
    return n;
}

void floor_antourage_extra(const World& world, int number,
                           const FloorSpec& spec, unsigned seed,
                           AntourageBake& out) {
    if (AntourageExtraFunc fn = kFloorModules[kind_row(spec)].antourage)
        fn(world, number, seed, out);
}

} // namespace giga::game
