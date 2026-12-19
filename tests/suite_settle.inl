#include <cstdint>
#include <vector>

#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/embody.h"
#include "game/floor_gen.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/floor_stream.h"
#include "game/floors/khrushi/khrushi.h"
#include "game/npc_pool.h"
#include "game/room.h"
#include "game/settle.h"
#include "sim/physics.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/world.h"

namespace settle_test {

using namespace giga;
using namespace giga::game;

const vec3 kHalf{kBodyHalfWidth, kBodyHalfWidth, body_half_height(1750)};

bool stands(const World& w, const vec3& centre, const vec3& half) {
    const StandProbe p = stand_probe(w, centre, half);
    return p.fits && p.supported && support_gap_sub(w, centre, half) == 0;
}

// Все тела слоя: стоят ли, и сколько их.
struct Census {
    std::uint32_t bodies = 0, standing = 0, inZone = 0, zones = 0;
};
Census census_of(Registry& ecs, const World& w, const FloorRooms& zones,
                 LayerId layer) {
    Census c;
    std::vector<bool> seen(zones.size() + 1, false);
    for (auto e : ecs.view<const NpcRef, const Transform, const AABB>()) {
        const Transform& tr = ecs.get<const Transform>(e);
        if (tr.layer != layer) continue;
        ++c.bodies;
        if (stands(w, tr.pos, ecs.get<const AABB>(e).half)) ++c.standing;
        const RoomId z =
            room_at(zones, cell_of_metres(tr.pos.x), cell_of_metres(tr.pos.y),
                    cell_of_metres(tr.pos.z));
        if (z == kNoRoom) continue;
        ++c.inZone;
        if (!seen[z]) {
            seen[z] = true;
            ++c.zones;
        }
    }
    return c;
}

void real_floors_embody_standing() {
    struct Row {
        int number;
        FloorKind kind;
    };
    const Row rows[] = {{0, FloorKind::Padic},
                        {kStartFloorNumber, FloorKind::Khrushi}};
    for (const Row& row : rows) {
        Registry ecs;
        NpcPool pool;
        pool.init();
        FloorRegistry reg;
        LevelStack stack;
        FloorStreamer stream;
        stream.init(stack, /*keepRadius=*/0);
        const std::uint32_t seed = 1234u;
        stream.add_module(reg, row.number, row.kind, seed);
        const std::uint32_t pop = stream.seed_all_modules(pool);
        CHECK(pop == floor_spec(row.kind).population);
        CHECK(pop > 0u);

        NpcId playerId = kInvalidNpc;
        const LoadResult r =
            stream.ensure_loaded(stack, reg, ecs, pool, row.number, playerId);
        CHECK(r.layer != kInvalidLayer);
        CHECK(r.player != entt::null);
        const World& w = stack.layer(r.layer);
        FloorRooms zones;
        rooms_build(zones, row.number, floor_spec(row.kind), seed);

        // ЗАКОН: воплощены ВСЕ, и КАЖДОЕ тело стоит — помещается, опёрто,
        // просвет под подошвой ноль. До лечения на хрущах стояли 12 из 378.
        const Census c = census_of(ecs, w, zones, r.layer);
        CHECK(c.bodies == pop);
        CHECK(c.standing == c.bodies);
        CHECK(c.inZone == c.bodies); // и каждое — в объявленной зоне модуля
        CHECK(c.zones * 2u > c.bodies);

        // «НА СВОЁМ СЛОТЕ»: выгрузили и вошли снова — те же жители на тех же
        // местах. Позиции при этом НИГДЕ не хранились.
        std::vector<vec3> first(pool.count(), vec3{-1, -1, -1});
        for (auto e : ecs.view<const NpcRef, const Transform>())
            first[ecs.get<const NpcRef>(e).id] = ecs.get<const Transform>(e).pos;
        const NpcId camera = playerId;
        stream.unload(stack, reg, ecs, pool, row.number);
        {
            const std::int16_t home = static_cast<std::int16_t>(row.number);
            const std::int16_t away = static_cast<std::int16_t>(row.number + 100);
            for (NpcId id = pool.count(); id-- > 0;)
                if (pool.alive(id) && pool.floor(id) == home)
                    pool.set_floor(id, away);
            for (NpcId id = pool.count(); id-- > 0;)
                if (pool.alive(id) && pool.floor(id) == away)
                    pool.set_floor(id, home);
            const std::vector<NpcId>& bucket = pool.floor_bucket(home);
            CHECK(bucket.size() == pop);
            CHECK(bucket.front() > bucket.back()); // порядок действительно другой
        }
        NpcId again = kInvalidNpc;
        const LoadResult r2 =
            stream.ensure_loaded(stack, reg, ecs, pool, row.number, again);
        CHECK(r2.layer != kInvalidLayer);
        std::uint32_t same = 0, seen = 0;
        for (auto e : ecs.view<const NpcRef, const Transform>()) {
            const NpcId id = ecs.get<const NpcRef>(e).id;
            const vec3& p = ecs.get<const Transform>(e).pos;
            ++seen;
            if (p.x == first[id].x && p.y == first[id].y && p.z == first[id].z)
                ++same;
        }
        CHECK(seen == pop);
        CHECK(same == seen);
        CHECK(again == camera); // и камера — у того же жителя
    }
}

void faction_owner_and_support_across_floor_kinds() {
    struct Row {
        int number;
        FloorKind kind;
        bool padicStrictFloor;
    };
    const Row rows[] = {
        {0, FloorKind::Padic, true},
        {2, FloorKind::Padic, true},
        {4, FloorKind::Padic, true},
        {6, FloorKind::Padic, true},
        {kStartFloorNumber, FloorKind::Khrushi, false},
    };
    for (const Row& row : rows) {
        Registry ecs;
        NpcPool pool;
        pool.init();
        FloorRegistry reg;
        LevelStack stack;
        FloorStreamer stream;
        stream.init(stack, /*keepRadius=*/0);
        const std::uint32_t seed = 2026u;
        stream.add_module(reg, row.number, row.kind, seed);
        const std::uint32_t pop = stream.seed_all_modules(pool);
        CHECK(pop > 0u);

        NpcId playerId = kInvalidNpc;
        const LoadResult r =
            stream.ensure_loaded(stack, reg, ecs, pool, row.number, playerId);
        CHECK(r.layer != kInvalidLayer);
        CHECK(r.player != entt::null);
        const World& w = stack.layer(r.layer);
        FloorRooms zones;
        rooms_build(zones, row.number, floor_spec(row.kind), seed);

        std::uint32_t bodies = 0, standing = 0, inZone = 0, floorStand = 0;
        std::uint32_t sameOwner = 0;
        for (auto e : ecs.view<const NpcRef, const Transform, const AABB>()) {
            const Transform& tr = ecs.get<const Transform>(e);
            if (tr.layer != r.layer) continue;
            const NpcId id = ecs.get<const NpcRef>(e).id;
            const int cx = cell_of_metres(tr.pos.x);
            const int cy = cell_of_metres(tr.pos.y);
            const int cz = cell_of_metres(tr.pos.z);
            ++bodies;
            if (stands(w, tr.pos, ecs.get<const AABB>(e).half)) ++standing;
            if (floor_standable(w, cx, cy, cz)) ++floorStand;
            const RoomId rid = room_at(zones, cx, cy, cz);
            if (rid != kNoRoom && rid <= zones.size()) {
                ++inZone;
                if (zones.room_owner(rid) ==
                    static_cast<std::uint16_t>(pool.faction(id) + 1u))
                    ++sameOwner;
            }
        }
        CHECK(bodies == pop);
        CHECK(standing == bodies);
        CHECK(inZone == bodies);
        bool ownFloor = false;
        for (const FloorClaimRow& c : kFloorClaims)
            if (c.number == row.number && c.kind == row.kind) ownFloor = true;
        if (ownFloor) CHECK(sameOwner * 100u >= bodies * 90u);
        if (row.padicStrictFloor) {
            CHECK(floorStand * 100u >= bodies * 95u);
        } else {
            CHECK(floorStand > 0u);
        }
    }
}

void dead_and_hostile_slot_regression_gate() {
    { // 1) Запертый 1x1 карман: на 4 стороны бетон -> не сажаем тело в ловушку
        World w;
        w.grid().fill_cell(30, 30, 9, material_row("concrete"));
        w.grid().fill_cell(29, 30, 10, material_row("concrete"));
        w.grid().fill_cell(31, 30, 10, material_row("concrete"));
        w.grid().fill_cell(30, 29, 10, material_row("concrete"));
        w.grid().fill_cell(30, 31, 10, material_row("concrete"));
        FloorRooms rooms;
        rooms_reset(rooms);
        const RoomBox sealed{30, 30, 10, 1, 1, 1};
        CHECK(room_declare(rooms, &sealed, 1, 0,
                           static_cast<std::uint16_t>(
                               static_cast<std::uint16_t>(Faction::Liquidators) + 1u),
                           nullptr) != kNoRoom);
        Settlement s;
        settle_begin(s, w, rooms);
        vec3 p{};
        CHECK(!settle_spot(s, 77u, kHalf,
                           static_cast<std::uint16_t>(Faction::Liquidators), p));
        CHECK(s.homeless == 1u);
    }
    { // 2) Дыра в полу + две фракции (Citizens vs Cultists): своя земля без падения
        World w;
        for (int y = 20; y < 24; ++y)
            for (int x = 20; x < 24; ++x)
                w.grid().fill_cell(x, y, 9, material_row("concrete"));
        w.grid().clear_cell(21, 21, 9);
        w.grid().clear_cell(22, 21, 9);
        for (int y = 40; y < 44; ++y)
            for (int x = 40; x < 44; ++x)
                w.grid().fill_cell(x, y, 9, material_row("concrete"));

        FloorRooms rooms;
        rooms_reset(rooms);
        const RoomBox rCit{20, 20, 10, 4, 4, 1};
        const RoomBox rCul{40, 40, 10, 4, 4, 1};
        const RoomId idCit = room_declare(
            rooms, &rCit, 1, 0,
            static_cast<std::uint16_t>(static_cast<std::uint16_t>(Faction::Citizens) + 1u),
            nullptr);
        const RoomId idCul = room_declare(
            rooms, &rCul, 1, 0,
            static_cast<std::uint16_t>(static_cast<std::uint16_t>(Faction::Cultists) + 1u),
            nullptr);
        CHECK(idCit != kNoRoom && idCul != kNoRoom);

        Settlement s;
        settle_begin(s, w, rooms);
        for (std::uint32_t i = 0; i < 4; ++i) {
            vec3 pc{};
            CHECK(settle_spot(s, 100u + i, kHalf,
                              static_cast<std::uint16_t>(Faction::Citizens), pc));
            const int cx = cell_of_metres(pc.x), cy = cell_of_metres(pc.y),
                      cz = cell_of_metres(pc.z);
            CHECK(room_at(rooms, cx, cy, cz) == idCit);
            CHECK(floor_standable(w, cx, cy, cz));
            CHECK(stands(w, pc, kHalf));

            vec3 pk{};
            CHECK(settle_spot(s, 200u + i, kHalf,
                              static_cast<std::uint16_t>(Faction::Cultists), pk));
            const int kx = cell_of_metres(pk.x), ky = cell_of_metres(pk.y),
                      kz = cell_of_metres(pk.z);
            CHECK(room_at(rooms, kx, ky, kz) == idCul);
            CHECK(floor_standable(w, kx, ky, kz));
            CHECK(stands(w, pk, kHalf));
        }
        CHECK(s.settledOwnOwner == 8u);
        CHECK(s.settledOtherOwner == 0u);
    }
}

} // namespace settle_test

static void test_settle_all() {
    settle_test::real_floors_embody_standing();
    settle_test::faction_owner_and_support_across_floor_kinds();
    settle_test::dead_and_hostile_slot_regression_gate();
}
