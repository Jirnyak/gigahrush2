#include "game/floors/khrushi/khrushi.h"

#include "core/rng.h"
#include "world/anchor.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

#include <cstddef>

namespace giga::game {

namespace {

// Storey rise in sub-voxels — re-derived, not copied: 2.5 m ceiling + 0.5 m
// slab at 0.25 m sub-voxels (same derivation as khrushi_gen.cpp kStoreyRise).
constexpr int kRise = 12;
constexpr int kFlats = 10;

struct FurniturePair {
    PropId prop;
    InteractId interact;
};
constexpr FurniturePair kKhrushiFurniture[] = {
    {PropId::BedCot, InteractId::BedCot},         // койка — спальня
    {PropId::ToiletPan, InteractId::ToiletPan},   // унитаз — санузел
    {PropId::KitchenStove, InteractId::KitchenStove}, // плита — кухня
    {PropId::Sink, InteractId::Sink},
    {PropId::Sofa, InteractId::Sofa},             // диван — зал (sleep 10 ровно по объявлению зала)
    {PropId::KitchenTable, InteractId::KitchenTable}, // стол — кухня и зал
};
static_assert(std::size(kKhrushiFurniture) <= kMaxStandSpots,
              "строк мебели больше, чем мест отдаёт room_stand_spots за один "
              "обход комнаты: либо режь список, либо поднимай kMaxStandSpots");

constexpr MobKind kKhrushiRoofMobs[] = {
    MobKind::Krysnozhka, // крысоножка — чердачная
    MobKind::PomoynyRoy, // помойный рой
    MobKind::TonkayaTen, // тонкая тень
    MobKind::Rzhavnik,   // ржавник — по жести кровли
};

} // namespace

std::uint32_t khrushi_place(const FloorPlaceCtx& ctx) {
    std::uint32_t count = 0;
    const World& world = ctx.world;
    const MacroGrid& grid = world.grid();
    const LayerId layer = ctx.layer;
    Registry& reg = ctx.reg;

    const std::uint8_t downFace = anchor_face_pack(2, -1); // нижняя грань опоры
    std::vector<KhrushiPole> poles;
    khrushi_poles(ctx.seed, ctx.number, poles);
    const int hookZ = kKhrushiGroundCoord + ((kKhrushiPoleTopH - 1) >> 3);
    for (const KhrushiPole& p : poles)
        if (const Entity sl = place_prop_hanging(
                reg, world, layer, p.x + p.dx, p.y + p.dy, hookZ, downFace,
                PropId::StreetLamp, /*dropM=*/0.2f);
            sl != entt::null) {
            attach_prop_light(reg, sl, LightId::StreetLamp);
            ++count;
        }

    std::vector<KhrushiEntrance> doors;
    khrushi_entrances(ctx.seed, ctx.number, doors);
    for (const KhrushiEntrance& e : doors) {
        for (int s = 0; s < kFlats; ++s) {
            const int ceilH = s * kRise + kRise - 2; // this storey's slab
            const int cz = kKhrushiGroundCoord + (ceilH >> 3);
            if (const Entity sb = place_prop_hanging(
                    reg, world, layer, e.x, e.y, cz, downFace, PropId::BareBulb,
                    /*dropM=*/0.45f);
                sb != entt::null) {
                attach_prop_light(reg, sb, LightId::BareBulb);
                ++count;
            }
        }
        const int axis = e.dx != 0 ? 0 : 1;
        const int dir = e.dx + e.dy;
        const int wallZ = kKhrushiGroundCoord + 1;
        const std::uint8_t face = anchor_face_pack(axis, dir);
        const int wx = wrap_macro(e.x), wy = wrap_macro(e.y);
        const SurfaceFace sf = surface_face_at(grid, wx, wy, wallZ, face);
        if (sf.columns == 0) continue;
        const vec3 pos{
            (static_cast<float>(e.x) + 0.5f) * kCellSize +
                static_cast<float>(e.dx) * (kCellSize * 0.5f + 0.3f),
            (static_cast<float>(e.y) + 0.5f) * kCellSize +
                static_cast<float>(e.dy) * (kCellSize * 0.5f + 0.3f),
            static_cast<float>(kKhrushiGroundCoord) * kCellSize + 2.4f};
        if (const Entity eb = spawn_prop_from_id(
                reg, world, pos, anchor_from_surface(sf), PropId::BareBulb,
                layer, 0.0f);
            eb != entt::null) {
            attach_prop_light(reg, eb, LightId::BareBulb);
            ++count;
        }
    }

    // своя соль: иначе мебель коррелировала бы с плафонами и панелями той же клетки
    const std::uint32_t salt = ctx.seed ^ 0x6B687275u; // 'khru'
    StandSpot spots[kMaxStandSpots];
    std::uint32_t furnished = 0;
    std::uint32_t noSpot = 0, wanted = 0;
    for (std::size_t i = 0; i < ctx.rooms.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1); // RoomId = индекс + 1
        const auto declared = ctx.rooms.room_declared(id);
        int want = 0;
        for (const FurniturePair& f : kKhrushiFurniture)
            if (interact_fits_room(f.interact, declared)) ++want;
        if (want == 0) continue;
        wanted += static_cast<std::uint32_t>(want);
        const int n = room_stand_spots(world, ctx.rooms, id, salt, spots, want);
        if (n == 0) ++noSpot;
        int si = 0;
        for (const FurniturePair& f : kKhrushiFurniture) {
            if (si >= 2 * n) break; // вторая вещь места — к соседней стене, углом: напротив проход 2 м − две глубины уже тела
            if (!interact_fits_room(f.interact, declared)) continue;
            const StandSpot& s = spots[si % n];
            const int wa = anchor_face_axis(s.backFace);
            const int side = 3 - wa - anchor_face_axis(s.floorFace);
            const std::uint8_t backs[3] = {
                anchor_face_pack(side, 1), anchor_face_pack(side, -1),
                anchor_face_pack(wa, -anchor_face_dir(s.backFace))};
            Entity ef = entt::null;
            for (int b = 0; b < (si < n ? 1 : 3) && ef == entt::null; ++b)
                ef = place_prop_standing(reg, world, layer, s.cx, s.cy, s.cz,
                                         s.floorFace,
                                         si < n ? s.backFace : backs[b], f.prop);
            if (ef != entt::null) {
                attach_prop_interact(reg, ef, f.interact);
                ++count;
                ++furnished;
            }
            ++si;
        }
    }
    std::vector<KhrushiRoof> roofs;
    khrushi_roofs(ctx.seed, ctx.number, roofs);
    const std::uint8_t lvl =
        static_cast<std::uint8_t>(floor_mob_tier(ctx.number));
    std::uint32_t onRoof = 0;
    for (std::size_t i = 0; i < roofs.size(); ++i) {
        const KhrushiRoof& rf = roofs[i];
        const std::uint32_t h = hash_u32(
            ctx.seed ^ (static_cast<std::uint32_t>(i) * 0x9E3779B9u));
        const MobKind kind =
            kKhrushiRoofMobs[h % std::size(kKhrushiRoofMobs)];
        int cx = wrap_macro(rf.x0 + static_cast<int>((h >> 8) % rf.lenX));
        int cy = wrap_macro(rf.y0 + static_cast<int>((h >> 16) % rf.lenY));
        bool okSpot = floor_standable(world, cx, cy, rf.z);
        for (std::uint32_t p = 1; !okSpot && p < 16u; ++p) {
            const std::uint32_t ph = hash_u32(h ^ (p * 0x85EBCA6Bu));
            cx = wrap_macro(rf.x0 + static_cast<int>((ph >> 8) % rf.lenX));
            cy = wrap_macro(rf.y0 + static_cast<int>((ph >> 16) % rf.lenY));
            okSpot = floor_standable(world, cx, cy, rf.z);
        }
        if (okSpot &&
            spawn_mob_at(ctx.reg, ctx.layer, kind, lvl, cx, cy, rf.z,
                         /*salt=*/h, ctx.tick) != entt::null)
            ++onRoof;
    }
    std::printf("[khrushi] крыши: %u мобов на %zu крышах, уровень %u\n", onRoof,
                roofs.size(), lvl);

    std::printf("[khrushi] мебель: %u вещей из %u заказанных, зон %zu, из них без места %u\n",
                furnished, wanted, ctx.rooms.size(), noSpot);
    return count + onRoof;
}

} // namespace giga::game
