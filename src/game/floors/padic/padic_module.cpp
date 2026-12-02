#include "game/floors/padic/padic.h"
#include "game/floor_window.h"
#include "ecs/components.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/lattice.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

#include <cstddef>
#include <cstdio>

namespace giga::game {

namespace {

struct FurniturePair {
    PropId prop;
    InteractId interact;
};
constexpr FurniturePair kPadicFurniture[] = {
    {PropId::BedCot, InteractId::BedCot},
    {PropId::ToiletPan, InteractId::ToiletPan},
    {PropId::KitchenStove, InteractId::KitchenStove},
    {PropId::Sink, InteractId::Sink},
    {PropId::KitchenTable, InteractId::KitchenTable},
};
static_assert(std::size(kPadicFurniture) <= kMaxStandSpots,
              "строк мебели больше, чем мест отдаёт room_stand_spots за один "
              "обход комнаты: либо режь список, либо поднимай kMaxStandSpots");

} // namespace

std::uint32_t padic_place(const FloorPlaceCtx& ctx) {
    std::uint32_t count = 0;
    Registry& reg = ctx.reg;
    const World& world = ctx.world;
    const LayerId layer = ctx.layer;

    const MacroGrid& grid = world.grid();

    constexpr int kStorey = 3;
    constexpr int kLastBase = 123;

    const std::uint8_t downFace = anchor_face_pack(2, -1); // нижняя грань опоры
    auto try_spawn_bulb = [&](int cx, int cy, int airZ) -> bool {
        const int ceilZ = airZ + 1;
        const int supZ =
            surface_face_at(grid, cx, cy, ceilZ, downFace).columns > 0 ? ceilZ
                                                                      : airZ;
        const Entity b = place_prop_hanging(reg, world, layer, cx, cy, supZ,
                                            downFace, PropId::PadicStairBulb,
                                            /*dropM=*/0.45f);
        if (b == entt::null) return false;
        attach_prop_light(reg, b, LightId::PadicStairBulb);
        return true;
    };

    for (int b = 0; b <= kLastBase; b += kStorey) {
        for (int bj = 0; bj < kLatticeDim; ++bj) {
            for (int bi = 0; bi < kLatticeDim; ++bi) {
                if (((bi + bj) & 1) != 0) continue;
                const int bx = kLatticeHalf + bi * kLatticeSpacing + 2;
                const int by = kLatticeHalf + bj * kLatticeSpacing + 2;
                const int sx = bx + 13;
                const int sy = by + 1; // PlanStair.y — flight A row

                const int airZ = b + 1;
                if (try_spawn_bulb(sx, by, airZ)) ++count;       // corridor mouth
                if (try_spawn_bulb(sx, sy, airZ)) ++count;       // flight A
                if (try_spawn_bulb(sx, sy + 1, airZ)) ++count;   // flight B
            }
        }
    }

    const std::uint32_t salt = ctx.seed ^ 0x70616469u; // 'padi'
    StandSpot spots[kMaxStandSpots];
    std::uint32_t furnished = 0;
    std::uint32_t noSpot = 0, wanted = 0;
    for (std::size_t i = 0; i < ctx.rooms.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i + 1); // RoomId = индекс + 1
        const auto declared = ctx.rooms.room_declared(id);
        int want = 0;
        for (const FurniturePair& f : kPadicFurniture)
            if (interact_fits_room(f.interact, declared)) ++want;
        if (want == 0) continue;
        wanted += static_cast<std::uint32_t>(want);
        const int n = room_stand_spots(world, ctx.rooms, id, salt, spots, want);
        if (n == 0) ++noSpot;
        int si = 0;
        for (const FurniturePair& f : kPadicFurniture) {
            if (si >= n) break; // мест меньше, чем вещей — честно, не падение
            if (!interact_fits_room(f.interact, declared)) continue;
            const StandSpot& s = spots[si];
            if (const Entity ef = place_prop_standing(
                    reg, world, layer, s.cx, s.cy, s.cz, s.floorFace,
                    s.backFace, f.prop);
                ef != entt::null) {
                attach_prop_interact(reg, ef, f.interact);
                ++count;
                ++furnished;
            }
            ++si;
        }
    }
    std::printf("[padic] мебель: %u вещей из %u заказанных, зон %zu, из них "
                "без места %u\n",
                furnished, wanted, ctx.rooms.size(), noSpot);
    return count;
}

} // namespace giga::game
