#include "core/rng.h"
#include "game/floor_gen.h"

#include "core/table_guard.h"

#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "game/floors/blame/blame.h"
#include "game/floors/khrushi/khrushi.h"
#include "game/floors/padic/padic.h"
#include "game/door.h"
#include "game/fast_travel.h"
#include "game/room.h"
#include "world/destruct.h"
#include "world/macro_grid.h"
#include "world/surface.h"
#include "world/world.h"

namespace giga::game {



int floor_ground_z() { return kFloorArrivalCoord; }

static_assert(kFloorArrivalCoord == 3,
              "keep save.h kArrivalCoord in step with the lift contract");
static_assert(kPadicGroundCoord == kFloorArrivalCoord,
              "padic: ходовой ground модуля разъехался с координатой прибытия "
              "лифта — либо верни геометрию, либо подними контракт и save.h");
static_assert(kBlameGroundCoord == kFloorArrivalCoord,
              "blame: ходовой ground модуля разъехался с координатой прибытия "
              "лифта — либо верни геометрию, либо подними контракт и save.h");
static_assert(kKhrushiGroundCoord == kFloorArrivalCoord,
              "khrushi: ходовой ground модуля разъехался с координатой "
              "прибытия лифта — либо верни геометрию, либо подними контракт "
              "и save.h");

using FloorGeneratorFunc = void (*)(World&, int, const FloorSpec&, unsigned);
using FloorRoomsFunc = std::uint32_t (*)(int, unsigned, FloorRooms&,
                                         const FloorSpec*);
using FloorDoorwaysFunc = std::uint32_t (*)(int, unsigned, std::vector<Doorway>&);
using AntourageExtraFunc = void (*)(const World&, int, unsigned, AntourageBake&);
using FloorPlaceFunc = std::uint32_t (*)(const FloorPlaceCtx&);

struct FloorGenRow { FloorKind kind; FloorGeneratorFunc fn; };
struct FloorRoomsRow { FloorKind kind; FloorRoomsFunc fn; };
struct FloorDoorwaysRow { FloorKind kind; FloorDoorwaysFunc fn; };
struct GravityFrameRow { FloorKind kind; GravityRegime regime; };
struct ModuleVersionRow { FloorKind kind; std::uint32_t version; };
struct AntourageExtraRow { FloorKind kind; AntourageExtraFunc fn; };
struct FloorPlaceRow { FloorKind kind; FloorPlaceFunc fn; };

constexpr FloorGenRow kGenerators[] = {
    {FloorKind::Padic,       generate_padic_floor},
    {FloorKind::Blame,       generate_blame_floor},   // the megastructure module's own geometry
    {FloorKind::Khrushi,     generate_khrushi_floor}, // the open microdistrict's own geometry
};
GIGA_TABLE_BY_ENUM(kGenerators, &FloorGenRow::kind, FloorKind::Count);

constexpr FloorGenRow kRuleDeclarers[] = {
    {FloorKind::Padic,       padic_declare_rules},
    {FloorKind::Blame,       blame_declare_rules},
    {FloorKind::Khrushi,     khrushi_declare_rules},
};
GIGA_TABLE_BY_ENUM(kRuleDeclarers, &FloorGenRow::kind, FloorKind::Count);

constexpr GravityFrameRow kGravityFrames[] = {
    {FloorKind::Padic,       kPadicGravity},
    {FloorKind::Blame,       kBlameGravity},
    {FloorKind::Khrushi,     kKhrushiGravity},
};
GIGA_TABLE_BY_ENUM(kGravityFrames, &GravityFrameRow::kind, FloorKind::Count);

constexpr bool lift_axis_ok(GravityRegime r) {
    return r == GravityRegime::NegZ || r == GravityRegime::PosZ ||
           r == GravityRegime::Zero;
}
constexpr bool all_frames_lift_compatible() {
    for (const GravityFrameRow& r : kGravityFrames)
        if (!lift_axis_ok(r.regime)) return false;
    return true;
}
static_assert(all_frames_lift_compatible(),
              "модуль объявил не-Z гравитационный фрейм; X/Y-этаж сегодня "
              "ломает не только лифтовый столб (stamp_lift_pillars, "
              "stamp_lift_protection, kFloorArrivalCoord по Z), но и AABB тел "
              "по Z, покраску стен, туман pos.xy, yaw антуража и глаз камеры "
              "(CameraTag::eyeOffset). Закрой весь перечень до смены фрейма.");

constexpr FloorGenRow kRuleAppliers[] = {
    {FloorKind::Padic,       padic_apply_rules},
    {FloorKind::Blame,       blame_apply_rules},
    {FloorKind::Khrushi,     khrushi_apply_rules},
};
GIGA_TABLE_BY_ENUM(kRuleAppliers, &FloorGenRow::kind, FloorKind::Count);

constexpr FloorRoomsRow kRoomDeclarers[] = {
    {FloorKind::Padic,       padic_rooms},
    {FloorKind::Blame,       blame_rooms},
    {FloorKind::Khrushi,     khrushi_rooms},
};
GIGA_TABLE_BY_ENUM(kRoomDeclarers, &FloorRoomsRow::kind, FloorKind::Count);

constexpr FloorDoorwaysRow kDoorwayEnumerators[] = {
    {FloorKind::Padic,       padic_doorways},
    {FloorKind::Blame,       blame_doorways},
    {FloorKind::Khrushi,     khrushi_doorways},
};
GIGA_TABLE_BY_ENUM(kDoorwayEnumerators, &FloorDoorwaysRow::kind,
                   FloorKind::Count);

constexpr FloorPlaceRow kContentPlacers[] = {
    {FloorKind::Padic,       padic_place},
    {FloorKind::Blame,       blame_place},
    {FloorKind::Khrushi,     khrushi_place},
};
GIGA_TABLE_BY_ENUM(kContentPlacers, &FloorPlaceRow::kind, FloorKind::Count);

// Module antourage rows: null = the kind adds nothing over the generic bake.
constexpr AntourageExtraRow kAntourageExtras[] = {
    {FloorKind::Padic,       nullptr},
    {FloorKind::Blame,       nullptr},
    {FloorKind::Khrushi,     khrushi_bake_antourage}, // wires between the street poles
};
GIGA_TABLE_BY_ENUM(kAntourageExtras, &AntourageExtraRow::kind, FloorKind::Count);

std::size_t kind_row(FloorKind kind) {
    const std::size_t k = static_cast<std::size_t>(kind);
    return k >= static_cast<std::size_t>(FloorKind::Count) ? 0 : k;
}

std::size_t kind_row(const FloorSpec& spec) { return kind_row(spec.kind); }

constexpr ModuleVersionRow kModuleGenVersions[] = {
    {FloorKind::Padic,       kPadicGenVersion},
    {FloorKind::Blame,       kBlameGenVersion},
    {FloorKind::Khrushi,     kKhrushiGenVersion},
};
GIGA_TABLE_BY_ENUM(kModuleGenVersions, &ModuleVersionRow::kind, FloorKind::Count);

constexpr FloorSpec kFloorRules[] = {kPadicRules, kBlameRules, kKhrushiRules};
GIGA_TABLE_BY_ENUM(kFloorRules, &FloorSpec::kind, FloorKind::Count);

const FloorSpec& floor_spec(FloorKind kind) { return kFloorRules[kind_row(kind)]; }

void floor_declare_rules(World& world, int number, const FloorSpec& spec,
                         unsigned seed) {
    kRuleDeclarers[kind_row(spec)].fn(world, number, spec, seed);
}

GravityRegime floor_gravity_regime(FloorKind kind) {
    return kGravityFrames[kind_row(kind)].regime;
}

LiftEntrances floor_lift_entrances(FloorKind kind, int number, unsigned seed) {
    LiftEntrances out{};
    for (int hub = 0; hub < kFastHubsPerFloor; ++hub)
        out[static_cast<std::size_t>(hub)] = lift_entrance(kind, number, hub, seed);
    return out;
}

void floor_declare_doors(Doors& doors, const FloorRooms& rooms, int number,
                         const FloorSpec& spec, unsigned seed) {
    std::vector<Doorway> ways;
    floor_doorways(number, spec, seed, ways);
    door_declare(doors, rooms, ways, floor_lift_entrances(spec.kind, number, seed));
}

void floor_dress_lift_portals(Registry& reg, World& w, const Doors& doors,
                              int number, const FloorSpec& spec, unsigned seed,
                              LayerId layer, std::vector<std::uint32_t>& dirty) {
    dress_lift_portals(reg, w, doors, floor_lift_entrances(spec.kind, number, seed),
                       layer, dirty);
}

std::uint32_t floor_doorways(int number, const FloorSpec& spec, unsigned seed,
                             std::vector<Doorway>& out) {
    return kDoorwayEnumerators[kind_row(spec)].fn(number, seed, out);
}

std::uint32_t module_gen_version(FloorKind kind) {
    return kModuleGenVersions[kind_row(kind)].version;
}

void generate_floor(World& world, int number, const FloorSpec& spec,
                    unsigned seed) {
    kGenerators[kind_row(spec)].fn(world, number, spec, seed);
    // Лифтовые столбы — поверх любого модуля (вывод у stamp_lift_pillars).
    stamp_lift_pillars(world, number, spec, seed);
}


void rooms_build(FloorRooms& rooms, int number, const FloorSpec& spec,
                 unsigned seed) {
    rooms_reset(rooms);
    (void)kRoomDeclarers[kind_row(spec)].fn(number, seed, rooms, &spec);
}

void rooms_declare(FloorRooms& rooms, int number, const FloorSpec& spec,
                   unsigned seed) {
    rooms_reset(rooms);
    const std::uint32_t n =
        kRoomDeclarers[kind_row(spec)].fn(number, seed, rooms, &spec);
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

// side 0..3 -> направление проёма из центра столба.
static constexpr int kLiftSideStep[4][2] = {
    {1, 0}, {-1, 0}, {0, 1}, {0, -1}};

void stamp_lift_protection(World& world) {
    FloorMasks& fm = world.masks();
    fm.clear_all();
    // Полноклеточная форма: у столба защищён весь объём. Частичные формы
    // (гермостенка тоньше клетки) — то же поле allow с другими битами.
    SubMask full;
    for (std::size_t wd = 0; wd < kSubMaskWords; ++wd)
        full.words[wd] = ~0ull;
    for (int node = 0; node < kFastHubsPerFloor; ++node) {
        std::uint8_t cx8 = 0, cy8 = 0;
        fast_hub_cell(node, cx8, cy8);
        MaskGroup g;
        g.props = kMaskShield;
        g.centre = vec3{(static_cast<float>(cx8) + 0.5f) * kCellSize,
                        (static_cast<float>(cy8) + 0.5f) * kCellSize,
                        0.5f * kWorldExtent}; // столб сквозь весь тор
        for (int z = 0; z < kMacroDim; ++z)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    g.cells.push_back(MaskCell{
                        static_cast<std::uint32_t>(macro_index(
                            wrap_macro(cx8 + dx), wrap_macro(cy8 + dy), z)),
                        full});
        fm.groups.push_back(std::move(g));
    }
    fm.rebuild_shield_cache();
}

void stamp_hermetic_protection(World& world, const FloorRooms& rooms,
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
    const std::size_t before = fm.groups.size();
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
        g.props = kMaskShield;
        const RoomBox& b0 = rboxes[0];
        float sumX = 0.0f, sumY = 0.0f, sumZ = 0.0f, vol = 0.0f;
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
        }
        if (vol > 0.0f) {
            g.centre = wrap_pos(vec3{(sumX / vol) * kCellSize,
                                     (sumY / vol) * kCellSize,
                                     (sumZ / vol) * kCellSize},
                                kWorldExtent);
        }

        for (const RoomBox& b : rboxes) {
            const int sx = static_cast<int>(b.sx);
            const int sy = static_cast<int>(b.sy);
            const int sz = static_cast<int>(b.sz);
            for (int dz = -1; dz <= sz; ++dz) {
                const int wz = wrap_macro(static_cast<int>(b.z) + dz);
                for (int dy = -1; dy <= sy; ++dy) {
                    const int wy = wrap_macro(static_cast<int>(b.y) + dy);
                    for (int dx = -1; dx <= sx; ++dx) {
                        if (dx >= 0 && dx < sx && dy >= 0 && dy < sy &&
                            dz >= 0 && dz < sz)
                            continue;
                        const int wx = wrap_macro(static_cast<int>(b.x) + dx);
                        if (rboxes.size() > 1 && in_room(wx, wy, wz)) continue;
                        const std::size_t ci = macro_index(wx, wy, wz);
                        const SubMask& m = world.grid().masks()[ci];
                        if (m.empty()) continue;
                        g.cells.push_back(
                            MaskCell{static_cast<std::uint32_t>(ci), m});
                    }
                }
            }
        }
        if (!g.cells.empty()) fm.groups.push_back(std::move(g));
    }

    auto hermetic_side = [&](int cx, int cy, int cz) {
        const RoomId rid = room_at(rooms, cx, cy, cz);
        return (rooms.room_tags(rid) & kRoomTagHermetic) != 0;
    };
    for (const Doorway& w : ways) {
        if (w.leaf.empty() || w.h == 0) continue;
        const bool herm =
            w.axis == 0 ? (hermetic_side(w.cx - 1, w.cy, w.cz) ||
                           hermetic_side(w.cx + 1, w.cy, w.cz))
                        : (hermetic_side(w.cx, w.cy - 1, w.cz) ||
                           hermetic_side(w.cx, w.cy + 1, w.cz));
        if (!herm) continue;
        MaskGroup g;
        g.props = kMaskShield;
        g.centre = wrap_pos(
            vec3{(static_cast<float>(w.cx) + 0.5f) * kCellSize,
                 (static_cast<float>(w.cy) + 0.5f) * kCellSize,
                 (static_cast<float>(w.cz) + static_cast<float>(w.h) * 0.5f) *
                     kCellSize},
            kWorldExtent);
        for (int dz = 0; dz < static_cast<int>(w.h); ++dz) {
            const std::uint32_t ci = static_cast<std::uint32_t>(macro_index(
                wrap_macro(w.cx), wrap_macro(w.cy), wrap_macro(w.cz + dz)));
            g.cells.push_back(MaskCell{ci, w.leaf});
        }
        fm.groups.push_back(std::move(g));
    }

    if (fm.groups.size() > before) fm.rebuild_shield_cache();
}

void stamp_hermetic_protection(World& world, const FloorRooms& rooms,
                               int number, const FloorSpec& spec,
                               unsigned seed) {
    std::vector<Doorway> ways;
    floor_doorways(number, spec, seed, ways);
    stamp_hermetic_protection(world, rooms, ways);
}

void stamp_lift_pillars(World& world, int number, const FloorSpec& spec,
                        unsigned seed) {
    MacroGrid& g = world.grid();
    SubField<CellType>& sm =
        world.subfields().get_or_create<CellType>(kSubMaterialName);
    // страница суб-материалов под столбом умирает вместе с узором: иначе тип «бетон», а светит гипсом
    auto restamp_page = [&](int x, int y, int z, CellType t) {
        const std::size_t ci =
            macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z));
        if (CellType* pg = sm.page(ci))
            for (int b = 0; b < kSubVoxels; ++b) pg[b] = t;
    };
    for (int node = 0; node < kFastHubsPerFloor; ++node) {
        std::uint8_t cx8 = 0, cy8 = 0;
        fast_hub_cell(node, cx8, cy8);
        const int cx = cx8, cy = cy8;
        // Кольцо стен + шахта — через ВСЕ z: столб замкнут на торе.
        for (int z = 0; z < kMacroDim; ++z)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int x = wrap_macro(cx + dx);
                    const int y = wrap_macro(cy + dy);
                    if (dx == 0 && dy == 0) {
                        g.clear_cell(x, y, z);
                        restamp_page(x, y, z, kCellAir);
                    } else {
                        g.fill_cell(x, y, z, kMatConcrete);
                        restamp_page(x, y, z, kMatConcrete);
                    }
                }
        const LiftEntrance e = lift_entrance(spec.kind, number, node, seed);
        // Проём — walkable клетка кольца на storey входа; пол кабины — под
        // центром шахты, чтобы вошедший стоял, а не падал в колодец.
        const int ex = wrap_macro(cx + kLiftSideStep[e.side][0]);
        const int ey = wrap_macro(cy + kLiftSideStep[e.side][1]);
        g.clear_cell(ex, ey, e.h);
        restamp_page(ex, ey, e.h, kCellAir);
        g.fill_cell(cx, cy, wrap_macro(e.h - 1), kMatConcrete);
        restamp_page(cx, cy, e.h - 1, kMatConcrete);
        g.fill_cell(cx, cy, wrap_macro(e.h + 1), kMatConcrete);
        restamp_page(cx, cy, e.h + 1, kMatConcrete);
    }
}

void floor_apply_rules(World& world, int number, const FloorSpec& spec,
                       unsigned seed) {
    kRuleAppliers[kind_row(spec)].fn(world, number, spec, seed);
}

std::uint32_t floor_place_content(const FloorPlaceCtx& ctx) {
    const auto t0 = std::chrono::steady_clock::now();
    const std::uint32_t n = kContentPlacers[kind_row(ctx.spec)].fn(ctx);
    const float ms = std::chrono::duration<float, std::milli>(
                         std::chrono::steady_clock::now() - t0)
                         .count();
    std::printf("[content] %s floor %d: %u вещей поставил модуль, %.0f ms\n",
                ctx.spec.name, ctx.number, n, ms);
    return n;
}

void floor_antourage_extra(const World& world, int number,
                           const FloorSpec& spec, unsigned seed,
                           AntourageBake& out) {
    if (AntourageExtraFunc fn = kAntourageExtras[kind_row(spec)].fn)
        fn(world, number, seed, out);
}

} // namespace giga::game
