#include "game/floor_gen.h"
#include "game/floor_spec.h"
#include "game/floors/khrushi/khrushi.h"
#include "game/room.h"
#include "game/room_supply.h"

// Повернуть клетку перестановкой осей perm: outAxis <- inAxis perm[outAxis].
static void rooms_permute_cell(const int perm[3], int in[3], int out[3]) {
    for (int a = 0; a < 3; ++a) out[a] = in[perm[a]];
}

static void test_rooms_isotropy() {
    using namespace giga::game;
    // Асимметричная зона + композиция, чтобы перестановка осей была видима.
    const RoomBox base[2] = {{10, 20, 30, 5, 3, 7}, {15, 20, 30, 2, 3, 2}};
    // Все 6 перестановок осей; тождественная — контроль самой проверки.
    const int perms[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2},
                             {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    FloorRooms ref;
    rooms_reset(ref);
    CHECK(room_declare(ref, base, 2, 0, 0) != kNoRoom);
    for (const auto& perm : perms) {
        FloorRooms turned;
        rooms_reset(turned);
        RoomBox tb[2];
        for (int b = 0; b < 2; ++b) {
            int o[3] = {base[b].x, base[b].y, base[b].z};
            int s[3] = {base[b].sx, base[b].sy, base[b].sz};
            int oo[3], ss[3];
            rooms_permute_cell(perm, o, oo);
            rooms_permute_cell(perm, s, ss);
            tb[b] = {static_cast<std::uint8_t>(oo[0]),
                     static_cast<std::uint8_t>(oo[1]),
                     static_cast<std::uint8_t>(oo[2]),
                     static_cast<std::uint8_t>(ss[0]),
                     static_cast<std::uint8_t>(ss[1]),
                     static_cast<std::uint8_t>(ss[2])};
        }
        CHECK(room_declare(turned, tb, 2, 0, 0) != kNoRoom);
        // Каждая клетка исходника обязана найтись повёрнутой — и наоборот
        // (счёт клеток равен, значит две инъекции = биекция).
        CHECK(turned.features[0].cells == ref.features[0].cells);
        bool same = true;
        for (int z = 25; z < 45 && same; ++z)
            for (int y = 15; y < 30 && same; ++y)
                for (int x = 5; x < 25 && same; ++x) {
                    int in[3] = {x, y, z}, out[3];
                    rooms_permute_cell(perm, in, out);
                    same = room_at(ref, in[0], in[1], in[2]) ==
                           room_at(turned, out[0], out[1], out[2]);
                }
        CHECK(same);
    }
}

static void test_rooms_no_overlap_no_empty() {
    using namespace giga::game;
    FloorRooms fr;
    rooms_reset(fr);
    const RoomBox a{40, 40, 40, 4, 4, 2};
    CHECK(room_declare(fr, &a, 1, 0, 0) == 1);
    CHECK(fr.overlapCells == 0);
    CHECK(fr.features[0].cells == 4 * 4 * 2);
    // Пересечение: клетка остаётся за ПЕРВЫМ объявившим (детерминизм), а
    // спор считается вслух, не молчит.
    const RoomBox b{42, 42, 40, 4, 4, 2};
    const RoomId second = room_declare(fr, &b, 1, 0, 0);
    CHECK(second == 2);
    CHECK(fr.overlapCells == 2 * 2 * 2);
    CHECK(room_at(fr, 42, 42, 40) == 1);
    CHECK(room_at(fr, 45, 45, 41) == 2);
    // Комната без клеток запрещена: пустая композиция и нулевая ось — отказ.
    CHECK(room_declare(fr, nullptr, 0, 0, 0) == kNoRoom);
    const RoomBox zero{0, 0, 0, 3, 0, 3};
    CHECK(room_declare(fr, &zero, 1, 0, 0) == kNoRoom);
    CHECK(fr.refused == 2);
    // Сумма клеток по комнатам == непустым клеткам roomAt (гейт A плана).
    std::size_t nonEmpty = 0;
    for (const RoomId id : fr.roomAt) nonEmpty += id != kNoRoom;
    std::size_t declaredCells = 0;
    for (const auto& f : fr.features) declaredCells += f.cells;
    CHECK(nonEmpty == declaredCells);
}

static void test_rooms_wrap_all_axes() {
    using namespace giga::game;
    for (int axis = 0; axis < 3; ++axis) {
        FloorRooms seam, mid;
        rooms_reset(seam);
        rooms_reset(mid);
        std::uint8_t o[3] = {30, 31, 32};
        RoomBox m{o[0], o[1], o[2], 6, 3, 4};
        CHECK(room_declare(mid, &m, 1, 0, 0) != kNoRoom);
        o[axis] = 126; // край: зона перехлёстывает 127 -> 0
        RoomBox s{o[0], o[1], o[2], 6, 3, 4};
        CHECK(room_declare(seam, &s, 1, 0, 0) != kNoRoom);
        CHECK(seam.features[0].cells == mid.features[0].cells);
        CHECK(seam.overlapCells == 0);
        // Обе стороны шва отвечают одной комнатой.
        int probeLo[3] = {static_cast<int>(o[0]), static_cast<int>(o[1]),
                          static_cast<int>(o[2])};
        int probeHi[3] = {probeLo[0], probeLo[1], probeLo[2]};
        probeHi[axis] = 0; // заворот
        CHECK(room_at(seam, probeLo[0], probeLo[1], probeLo[2]) == 1);
        CHECK(room_at(seam, probeHi[0], probeHi[1], probeHi[2]) == 1);
    }
}

static void test_rooms_deterministic_ids_and_alias() {
    using namespace giga::game;
    FloorRooms a, b;
    for (FloorRooms* fr : {&a, &b}) {
        rooms_reset(*fr);
        const RoomBox r1{5, 5, 5, 8, 6, 2};
        const RoomBox r2[2] = {{60, 60, 60, 4, 4, 4}, {64, 60, 60, 2, 4, 2}};
        std::int16_t declared[kVerbCount] = {};
        declared[kVerbSleep] = 30;
        (void)room_declare(*fr, &r1, 1, kRoomTagHermetic, 7, declared);
        (void)room_declare(*fr, r2, 2, 0, 0);
    }
    CHECK(a.size() == b.size());
    CHECK(a.roomAt == b.roomAt);
    // Объявленное предложение неразрушимо и читается через акцессоры и фасад Room.
    const Room r = a.room(1);
    CHECK(r.declared[kVerbSleep] == 30);
    CHECK(r.tags == kRoomTagHermetic);
    CHECK(r.owner == 7);
    CHECK(a.room_declared(1)[kVerbSleep] == 30);
    CHECK(a.room_tags(1) == kRoomTagHermetic);
    CHECK(a.room_owner(1) == 7);
    CHECK(a.room(kNoRoom).cells == 0);
    CHECK(a.room(999).cells == 0);
}

static void test_rooms_modules_declare() {
    using namespace giga::game;
    FloorRooms a, b;
    const FloorSpec& padicSpec = floor_spec(FloorKind::Padic);
    rooms_declare(a, /*number=*/4, padicSpec, /*seed=*/1337u);
    rooms_declare(b, /*number=*/4, padicSpec, /*seed=*/1337u);
    // Падик: тысячи комнат (сотни листьев на план x 42 яруса), ни одного
    // пересечения, ни одного отказа — BSP-листья дизъюнктны по построению.
    CHECK(a.size() > 1000);
    CHECK(a.overlapCells == 0);
    CHECK(a.refused == 0);
    CHECK(a.roomAt == b.roomAt);
    CHECK(a.size() == b.size());
    // Объявленное предложение живо: хоть у одной комнаты спать 30 (жилая) и
    // хоть у одной сортир 20 (санузел) — роли листьев доехали до объявления.
    bool sawDwelling = false, sawToilet = false;
    for (std::size_t i = 1; i <= a.size(); ++i) {
        const auto d = a.room_declared(static_cast<RoomId>(i));
        sawDwelling = sawDwelling || d[kVerbSleep] == 30;
        sawToilet = sawToilet || d[kVerbToilet] == 20;
    }
    CHECK(sawDwelling);
    CHECK(sawToilet);
    // Другой seed — другая планировка (план живёт от seed, не от копипасты).
    FloorRooms c;
    rooms_declare(c, /*number=*/4, padicSpec, /*seed=*/7331u);
    CHECK(c.roomAt != a.roomAt);

    // Blame: 16 узлов x 16 бэндов гермолобби, все с тегом и укрытием.
    FloorRooms bl;
    rooms_declare(bl, /*number=*/-26, floor_spec(FloorKind::Blame), 42u);
    CHECK(bl.size() == 256);
    CHECK(bl.overlapCells == 0);
    for (std::size_t i = 1; i <= bl.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i);
        CHECK(bl.room_tags(id) == kRoomTagHermetic);
        CHECK(bl.room_declared(id)[kVerbShelter] == 10);
    }

    // Хрущи: 5 комнат на квартиру (прихожая/коридор — проход), 2 квартиры на
    // секцию-ярус, 10 ярусов; ни пересечений, ни отказов; детерминизм тот же.
    FloorRooms kh, kh2;
    rooms_declare(kh, /*number=*/1, floor_spec(FloorKind::Khrushi), 42u);
    rooms_declare(kh2, /*number=*/1, floor_spec(FloorKind::Khrushi), 42u);
    CHECK(kh.size() > 500);
    CHECK(kh.overlapCells == 0);
    CHECK(kh.refused == 0);
    CHECK(kh.roomAt == kh2.roomAt);
    // Ярусы чередуются 1 и 2 клетки (правило центра, kStoreyRise 12): у
    // спальни 1x3 в плане клеток либо 3, либо 6.
    bool saw3 = false, saw6 = false;
    for (std::size_t i = 1; i <= kh.size(); ++i) {
        const RoomId id = static_cast<RoomId>(i);
        if (kh.room_declared(id)[kVerbSleep] == 30) {
            const auto cells = kh.room_cells(id);
            saw3 = saw3 || cells == 3;
            saw6 = saw6 || cells == 6;
        }
    }
    CHECK(saw3);
    CHECK(saw6);
}

static void test_rooms_supply_oracle() {
    using namespace giga::game;
    // Таблицы: у койки спать 17 (props.csv verbs), у хлеба есть и нажива
    // ВЫВЕДЕНЫ из use_a и value_rub — не нули и согласованы с items.csv.
    const ItemId bread = item_by_string("bread");
    CHECK(bread != kInvalidItem);
    CHECK(item_verbs(bread)[kVerbEat] > 0);
    CHECK(item_verbs(bread)[kVerbProfit] ==
          static_cast<std::int16_t>(item_def(bread).value));
    bool interactProvides = false;
    for (std::size_t i = 0; i < kInteractCount; ++i)
        interactProvides = interactProvides || kInteractVerbs[i][kVerbSleep] > 0;
    CHECK(interactProvides);

    // Оракул: комната + контейнер с хлебом + проп-койка + пикап; rebuild
    // против ручной суммы инкрементальным путём.
    FloorRooms fr;
    rooms_reset(fr);
    const RoomBox box{10, 10, 10, 6, 6, 3};
    const RoomId room = room_declare(fr, &box, 1, 0, 0);
    CHECK(room != kNoRoom);

    Registry reg;
    const LayerId layer = 3;
    const vec3 inRoom{25.0f, 25.0f, 21.0f}; // клетка (12,12,10) — внутри зоны
    CHECK(room_at_pos(fr, inRoom) == room);
    // Контейнер с 2 хлебами.
    {
        Entity e = reg.create();
        reg.emplace<Transform>(e, inRoom, layer);
        Container c;
        c.inv.slots[0] = ItemSlot{bread, 2};
        reg.emplace<Container>(e, c);
    }
    // Навес-койка (bed_cot — строка interactables.csv со спать 17).
    InteractId bed = interact_row("bed_cot");
    for (std::size_t i = 0; i < kInteractCount; ++i)
        if (kInteractVerbs[i][kVerbSleep] > 0) bed = static_cast<InteractId>(i);
    {
        Entity e = reg.create();
        reg.emplace<Transform>(e, inRoom, layer);
        reg.emplace<Interactable>(
            e, Interactable{interact_def(bed).kind, true, bed});
    }
    // Пикап хлеба на полу + контейнер НА ДРУГОМ СЛОЕ (не должен считаться).
    {
        Entity e = reg.create();
        reg.emplace<Transform>(e, inRoom, layer);
        reg.emplace<Pickup>(e, Pickup{bread, 3, 255});
        Entity other = reg.create();
        reg.emplace<Transform>(other, inRoom, static_cast<LayerId>(layer + 1));
        Container c;
        c.inv.slots[0] = ItemSlot{bread, 99};
        reg.emplace<Container>(other, c);
    }

    rooms_supply_rebuild(fr, reg, layer);
    std::int32_t rebuilt[kVerbCount];
    for (std::size_t v = 0; v < kVerbCount; ++v)
        rebuilt[v] = fr.room_supply(room)[v];

    // Инкрементальный путь с нуля: те же события руками.
    fr.supplies.assign(1, {});
    if (room != kNoRoom && room <= fr.records.size())
        fr.records[room - 1].supplyIdx = 0;
    supply_add_item(fr, room, bread, 2);   // контейнер
    supply_add_interact(fr, room, bed, +1); // койка
    supply_add_item(fr, room, bread, 3);   // пикап
    for (std::size_t v = 0; v < kVerbCount; ++v)
        CHECK(fr.room_supply(room)[v] == rebuilt[v]);
    // И симметрия: убрать всё — ноль (взятое возвращает предложение).
    supply_add_item(fr, room, bread, -5);
    supply_add_interact(fr, room, bed, -1);
    for (std::size_t v = 0; v < kVerbCount; ++v)
        CHECK(fr.room_supply(room)[v] == 0);
    // Событие в коридоре (kNoRoom) — законный no-op, не падение.
    supply_add_item(fr, kNoRoom, bread, 5);
}

static void test_rooms_seam_metres_to_cell() {
    using namespace giga::game;
    // Клетка 127 — последняя по каждой оси; объявляем её целиком.
    FloorRooms fr;
    rooms_reset(fr);
    const RoomBox last{127, 127, 127, 1, 1, 1};
    const RoomId edge = room_declare(fr, &last, 1, 0, 0);
    CHECK(edge != kNoRoom);
    // −0.1 м лежит В клетке 127 по закону тора (мир не имеет края).
    const float neg = -0.1f;
    CHECK(giga::cell_of_metres(neg) == 127);
    CHECK(room_at_pos(fr, vec3{neg, neg, neg}) == edge);
    // ...а усечение к нулю дало бы клетку 0 — то есть НЕ эту комнату. Вторая
    // полярность: клетка 0 действительно другая комната, а не та же.
    const RoomBox first{0, 0, 0, 1, 1, 1};
    const RoomId home = room_declare(fr, &first, 1, 0, 0);
    CHECK(home != kNoRoom && home != edge);
    CHECK(room_at_pos(fr, vec3{0.1f, 0.1f, 0.1f}) == home);
    CHECK(static_cast<int>(neg * 0.5f) == 0); // то самое неправильное написание
    // Ровно на границе клетки: 254.0 м = клетка 127 начинается, 256.0 м = 0
    // (полный оборот тора), и обе точки обязаны лечь в СВОИ комнаты.
    CHECK(giga::cell_of_metres(254.0f) == 127);
    CHECK(giga::cell_of_metres(256.0f) == 0);
    CHECK(room_at_pos(fr, vec3{254.5f, 254.5f, 254.5f}) == edge);
    CHECK(room_at_pos(fr, vec3{256.5f, 256.5f, 256.5f}) == home);
}

static void test_rooms_supply_follows_every_transfer() {
    LevelStack deathStack;
    deathStack.push_layer();
    using namespace giga::game;
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus& bus = reg.ctx().emplace<EventBus>();
    bus.init();
    FloorRooms& fr = reg.ctx().emplace<FloorRooms>();
    rooms_reset(fr);
    const RoomBox box{10, 10, 10, 6, 6, 3};
    const RoomId room = room_declare(fr, &box, 1, 0, 0);
    const LayerId layer = 0;
    const vec3 inRoom{25.0f, 25.0f, 21.0f};
    CHECK(room_at_pos(fr, inRoom) == room);
    const ItemId bread = item_by_string("bread");

    // Совпадает ли живой запас с полным пересчётом — по всем глаголам.
    const auto in_step = [&]() {
        rooms_supply_step(fr, bus);
        bus.clear();
        std::int32_t live[kVerbCount];
        for (std::size_t v = 0; v < kVerbCount; ++v)
            live[v] = fr.room_supply(room)[v];
        rooms_supply_rebuild(fr, reg, layer);
        bool same = true;
        for (std::size_t v = 0; v < kVerbCount; ++v)
            same = same && live[v] == fr.room_supply(room)[v];
        return same;
    };

    const Entity crate = reg.create();
    reg.emplace<Transform>(crate, inRoom, layer);
    {
        Container c;
        c.inv.slots[0] = ItemSlot{bread, 3};
        reg.emplace<Container>(crate, c);
    }
    rooms_supply_rebuild(fr, reg, layer);
    CHECK(fr.room_supply(room)[kVerbEat] > 0); // посылка

    Inventory bag;
    CHECK(container_take_slot(reg, crate, bag, 0, 3, &bus) == 3);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(in_step());                                   // (1) взять слот
    int slot = -1;
    for (int i = 0; i < kInvSlots; ++i)
        if (bag.slots[i].item == bread) slot = i;
    CHECK(slot >= 0);
    CHECK(container_put(reg, crate, bag.slots[slot], 1, &bus) == 1);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(in_step());                                   // (2) положить один
    CHECK(spawn_pickup(reg, layer, inRoom, bread, 1, 255) != entt::null);
    CHECK(in_step());                                   // (3) бросить на пол

    // (4) СПИЛЛ СУМКИ УМЕРШЕГО В ТРУП.
    const NpcId dead = pool.spawn();
    pool.hp(dead) = 0;
    pool.rpg(dead) = neutral_rpg();
    pool.inventory(dead).slots[0] = ItemSlot{bread, 2};
    const Entity body = reg.create();
    reg.emplace<Transform>(body, Transform{inRoom, layer});
    reg.emplace<NpcRef>(body, NpcRef{dead});
    reg.emplace<Dead>(body, Dead{entt::null, static_cast<std::uint8_t>(
                                                  kAttritionChannel)});
    CHECK(finalize_deaths(reg, deathStack, pool, bus, 5u) == 1u);
    CHECK(reg.all_of<Container>(body));
    CHECK(in_step());

    // (5) МОБЬЯ ДОБЫЧА В ТРУПЕ.
    const Entity zomb = reg.create();
    reg.emplace<Transform>(zomb, Transform{inRoom, layer});
    const std::int16_t zhp =
        static_cast<std::int16_t>(mob_def(MobKind::Zombie).hp);
    reg.emplace<MobRef>(
        zomb, MobRef{static_cast<std::uint8_t>(MobKind::Zombie), 1, zhp, zhp});
    reg.emplace<Dead>(zomb, Dead{entt::null, static_cast<std::uint8_t>(
                                                  kAttritionChannel)});
    loot_dead_mobs(reg, layer, /*floorNumber=*/1, 77u);
    CHECK(in_step());
}

static void test_room_owners_from_spec() {
    using namespace giga::game;

    const FloorSpec& resSpec = floor_spec(FloorKind::Padic);
    FloorRooms res;
    rooms_build(res, /*number=*/4, resSpec, /*seed=*/1337u);
    bool resValidRange = true;
    bool resOnlyMix = true;
    std::uint32_t resOwnedCount = 0;
    unsigned resMask = 0;
    for (const auto& rec : res.records) {
        if (rec.owner > kFactionCount) {
            resValidRange = false;
        } else if (rec.owner != 0) {
            ++resOwnedCount;
            const std::size_t fi = static_cast<std::size_t>(rec.owner - 1u);
            if (resSpec.factionMix[fi] == 0) resOnlyMix = false;
            resMask |= 1u << static_cast<unsigned>(fi);
        }
    }
    CHECK(!res.empty());
    CHECK(resValidRange);
    CHECK(resOnlyMix);
    CHECK(resOwnedCount > 0u);
    CHECK(resMask != 0u &&
          (resMask & (1u << static_cast<unsigned>(Faction::Scientists))) == 0u);

    FloorRooms resAgain;
    rooms_build(resAgain, /*number=*/4, resSpec, /*seed=*/1337u);
    bool resSameOwners = res.size() == resAgain.size();
    for (std::size_t i = 0; i < res.size() && resSameOwners; ++i)
        resSameOwners = res.records[i].owner == resAgain.records[i].owner;
    CHECK(resSameOwners);

    const auto claimed = [](int n) {
        for (const FloorClaimRow& c : kFloorClaims)
            if (c.number == n) return true;
        return false;
    };
    int unclaimedNumber = kMinFloor;
    while (claimed(unclaimedNumber)) ++unclaimedNumber;
    FloorRooms zeroRooms;
    rooms_build(zeroRooms, unclaimedNumber, resSpec, /*seed=*/1337u);
    bool allZeroOwner = true;
    for (const auto& rec : zeroRooms.records)
        if (rec.owner != 0) allZeroOwner = false;
    CHECK(!zeroRooms.empty() && allZeroOwner);

    const FloorSpec& khSpec = floor_spec(FloorKind::Khrushi);
    FloorRooms kh;
    rooms_build(kh, /*number=*/6, khSpec, /*seed=*/42u);
    bool khValidRange = true;
    bool khOnlyMix = true;
    std::uint32_t khOwnedCount = 0;
    unsigned khMask = 0;
    for (const auto& rec : kh.records) {
        if (rec.owner > kFactionCount) {
            khValidRange = false;
        } else if (rec.owner != 0) {
            ++khOwnedCount;
            const std::size_t fi = static_cast<std::size_t>(rec.owner - 1u);
            if (khSpec.factionMix[fi] == 0) khOnlyMix = false;
            khMask |= 1u << static_cast<unsigned>(fi);
        }
    }
    CHECK(!kh.empty());
    CHECK(khValidRange);
    CHECK(khOnlyMix);
    CHECK(khOwnedCount > 0u);
    CHECK((khMask & (1u << static_cast<unsigned>(Faction::Citizens))) != 0u &&
          (khMask & (1u << static_cast<unsigned>(Faction::Scientists))) == 0u);

    FloorRooms khCompat;
    rooms_reset(khCompat);
    khrushi_rooms(/*number=*/6, /*seed=*/42u, khCompat);
    bool khCompatSame = khCompat.size() == kh.size();
    for (std::size_t i = 0; i < kh.size() && khCompatSame; ++i)
        khCompatSame = khCompat.records[i].owner == kh.records[i].owner;
    CHECK(khCompatSame);

    FloorRooms bl;
    rooms_build(bl, /*number=*/-26, floor_spec(FloorKind::Blame), /*seed=*/42u);
    bool blAllHermeticZeroOwner = true;
    for (std::size_t i = 0; i < bl.size(); ++i)
        if (bl.features[i].tags != kRoomTagHermetic ||
            bl.records[i].owner != 0)
            blAllHermeticZeroOwner = false;
    CHECK(bl.size() == 256u);
    CHECK(blAllHermeticZeroOwner);

    const FloorSpec& pdSpec = floor_spec(FloorKind::Padic);
    FloorRooms pd;
    rooms_build(pd, /*number=*/4, pdSpec, /*seed=*/99u);
    std::uint32_t pdOwnedCount = 0;
    bool pdOnlyMix = true;
    for (const auto& rec : pd.records) {
        if (rec.owner != 0) {
            ++pdOwnedCount;
            if (rec.owner > kFactionCount ||
                pdSpec.factionMix[rec.owner - 1u] == 0)
                pdOnlyMix = false;
        }
    }
    CHECK(!pd.empty() && pdOwnedCount > 0u && pdOnlyMix);
    CHECK(floor_room_owner(99u, 4, 0u, kRoomTagHermetic) == 0u);
}

static void test_rooms_supply_event_bus() {
    using namespace giga::game;
    World w;
    Registry reg;
    EventBus bus;
    bus.init();
    FloorRooms fr;
    rooms_reset(fr);

    const RoomBox box{10, 10, 10, 6, 6, 3};
    const RoomId room = room_declare(fr, &box, 1, 0, 0);
    CHECK(room != kNoRoom);
    const vec3 inRoom{25.0f, 25.0f, 21.0f};
    CHECK(room_at_pos(fr, inRoom) == room);
    CHECK(room_at(fr, 50, 50, 10) == kNoRoom);

    const ItemId bread = item_by_string("bread");
    CHECK(bread != kInvalidItem);
    const std::int32_t breadEat = item_verbs(bread)[kVerbEat];
    CHECK(breadEat > 0);

    CHECK(bus.publish(EventType::ContainerSupply,
                      pack_event_cell(12, 12, 10), item_bits(bread), 2u));
    CHECK(bus.publish(EventType::ContainerSupply,
                      pack_event_cell(50, 50, 10), item_bits(bread), 4u));
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(room)[kVerbEat] == breadEat * 2);
    CHECK(fr.maxOffer[kVerbEat] >= breadEat * 2);

    CHECK(bus.publish(EventType::ContainerSupply,
                      pack_event_cell(12, 12, 10), item_bits(bread),
                      static_cast<std::uint32_t>(std::int32_t{-1})));
    CHECK(bus.publish(EventType::ContainerSupply,
                      pack_event_cell(12, 12, 10), item_bits(bread),
                      static_cast<std::uint32_t>(std::int32_t{-1})));
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(room)[kVerbEat] == 0);

    const InteractId bed = interact_row("bed_cot");
    const std::int32_t bedSleep =
        kInteractVerbs[static_cast<std::size_t>(bed)][kVerbSleep];
    CHECK(bedSleep > 0);
    {
        Event ev{};
        ev.type = EventType::InteractSupply;
        ev.a = pack_event_cell(12, 12, 10);
        ev.b = 1u;
        ev.d = static_cast<std::uint16_t>(bed);
        CHECK(bus.publish(ev));
        ev.a = pack_event_cell(50, 50, 10);
        CHECK(bus.publish(ev));
    }
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(room)[kVerbSleep] == bedSleep);
    CHECK(fr.maxOffer[kVerbSleep] >= bedSleep);

    {
        Event ev{};
        ev.type = EventType::InteractSupply;
        ev.a = pack_event_cell(12, 12, 10);
        ev.b = static_cast<std::uint32_t>(std::int32_t{-1});
        ev.d = static_cast<std::uint16_t>(bed);
        CHECK(bus.publish(ev));
    }
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(room)[kVerbSleep] == 0);

    w.grid().fill_cell(12, 12, 9, material_row("concrete"));
    SubVoxelAnchor anc{};
    anc.cx = 12;
    anc.cy = 12;
    anc.cz = 9;
    anc.face = 1;
    const Entity bedEnt = spawn_prop_from_id(reg, w, inRoom, anc, PropId::BedCot,
                                             0, 0.0f, 0, false);
    CHECK(bedEnt != entt::null);
    CHECK(attach_prop_interact(reg, bedEnt, bed) == bedEnt);
    rooms_supply_rebuild(fr, reg, 0);
    CHECK(fr.room_supply(room)[kVerbSleep] == bedSleep);

    prop_detach(reg, bedEnt, bus, nullptr, 0u);
    CHECK(bus.cycle_count(EventType::PropDetached) == 1u);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(room)[kVerbSleep] == 0);

    std::int32_t live[kVerbCount];
    for (std::size_t v = 0; v < kVerbCount; ++v)
        live[v] = fr.room_supply(room)[v];
    rooms_supply_rebuild(fr, reg, 0);
    for (std::size_t v = 0; v < kVerbCount; ++v)
        CHECK(live[v] == fr.room_supply(room)[v]);
}

static void test_rooms_supply_movable_holders() {
    using namespace giga::game;
    LevelStack stack;
    stack.push_layer();
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus& bus = reg.ctx().emplace<EventBus>();
    bus.init();
    FloorRooms& fr = reg.ctx().emplace<FloorRooms>();
    rooms_reset(fr);

    const RoomBox boxA{10, 10, 10, 4, 4, 2};
    const RoomBox boxB{20, 10, 10, 4, 4, 2};
    const RoomId roomA = room_declare(fr, &boxA, 1, 0, 0);
    const RoomId roomB = room_declare(fr, &boxB, 1, 0, 0);
    CHECK(roomA != kNoRoom && roomB != kNoRoom && roomA != roomB);

    const LayerId layer = 0;
    const vec3 posA1{21.0f, 21.0f, 21.0f};
    const vec3 posA2{25.0f, 25.0f, 21.0f};
    const vec3 posB{41.0f, 21.0f, 21.0f};
    const vec3 posOut{81.0f, 81.0f, 21.0f};
    CHECK(room_at_pos(fr, posA1) == roomA);
    CHECK(room_at_pos(fr, posA2) == roomA);
    CHECK(room_at_pos(fr, posB) == roomB);
    CHECK(room_at_pos(fr, posOut) == kNoRoom);

    const ItemId bread = item_by_string("bread");
    CHECK(bread != kInvalidItem);
    const std::int32_t breadEat = item_verbs(bread)[kVerbEat];
    CHECK(breadEat > 0);

    const Entity crate = reg.create();
    reg.emplace<Transform>(crate, posA1, layer);
    {
        Container c{};
        c.inv.slots[0] = ItemSlot{bread, 2};
        reg.emplace<Container>(crate, c);
    }
    rooms_supply_rebuild(fr, reg, layer);
    CHECK(fr.room_supply(roomA)[kVerbEat] == breadEat * 2);
    CHECK(fr.room_supply(roomB)[kVerbEat] == 0);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    reg.get<Transform>(crate).pos = posA2;
    CHECK(supply_cells_follow(reg, layer, bus) == 0u);
    rooms_supply_step(fr, bus);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    reg.get<Transform>(crate).pos = posB;
    CHECK(supply_cells_follow(reg, layer, bus) == 1u);
    rooms_supply_step(fr, bus);
    CHECK(fr.room_supply(roomA)[kVerbEat] == 0);
    CHECK(fr.room_supply(roomB)[kVerbEat] == breadEat * 2);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    CHECK(supply_cells_follow(reg, layer, bus) == 0u);
    rooms_supply_step(fr, bus);
    CHECK(fr.room_supply(roomA)[kVerbEat] == 0);
    CHECK(fr.room_supply(roomB)[kVerbEat] == breadEat * 2);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    reg.get<Transform>(crate).pos = posOut;
    CHECK(supply_cells_follow(reg, layer, bus) == 1u);
    rooms_supply_step(fr, bus);
    CHECK(fr.room_supply(roomA)[kVerbEat] == 0);
    CHECK(fr.room_supply(roomB)[kVerbEat] == 0);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);
    bus.clear();

    reg.get<Transform>(crate).pos = posA1;
    CHECK(supply_cells_follow(reg, layer, bus) == 1u);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(roomA)[kVerbEat] == breadEat * 2);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    const NpcId npc = pool.spawn();
    pool.hp(npc) = 0;
    pool.rpg(npc) = neutral_rpg();
    pool.inventory(npc).slots[0] = ItemSlot{bread, 3};
    const Entity corpse = reg.create();
    reg.emplace<Transform>(corpse, posA1, layer);
    reg.emplace<NpcRef>(corpse, NpcRef{npc});
    reg.emplace<Dead>(corpse, Dead{entt::null, static_cast<std::uint8_t>(
                                                   kAttritionChannel)});
    CHECK(finalize_deaths(reg, stack, pool, bus, 10u) == 1u);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(roomA)[kVerbEat] == breadEat * 5);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    reg.get<Transform>(corpse).pos = posB;
    CHECK(supply_cells_follow(reg, layer, bus) == 1u);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(roomA)[kVerbEat] == breadEat * 2);
    CHECK(fr.room_supply(roomB)[kVerbEat] == breadEat * 3);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    Inventory bag;
    CHECK(container_take_slot(reg, corpse, bag, 0, 3, &bus) == 3u);
    reg.destroy(corpse);
    CHECK(supply_cells_follow(reg, layer, bus) == 0u);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(roomB)[kVerbEat] == 0);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    const NpcId taker = pool.spawn();
    pool.hp(taker) = 100;
    pool.rpg(taker) = neutral_rpg();
    const Entity drop1 = spawn_pickup(reg, layer, posA1, bread, 2, 255);
    CHECK(drop1 != entt::null);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(roomA)[kVerbEat] == breadEat * 4);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    reg.get<Transform>(drop1).pos = posB;
    CHECK(supply_cells_follow(reg, layer, bus) == 1u);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(roomB)[kVerbEat] == breadEat * 2);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    const PickupTakeResult take1 = pickup_take(reg, pool, bus, drop1, taker, 20u);
    CHECK(take1.placed == 2u && take1.destroyed);
    CHECK(supply_cells_follow(reg, layer, bus) == 0u);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(roomB)[kVerbEat] == 0);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    const Entity drop2 = spawn_pickup(reg, layer, posA1, bread, 1, 255);
    CHECK(drop2 != entt::null);
    rooms_supply_step(fr, bus);
    bus.clear();
    reg.get<Transform>(drop2).pos = posB;
    const PickupTakeResult take2 = pickup_take(reg, pool, bus, drop2, taker, 21u);
    CHECK(take2.placed == 1u && take2.destroyed);
    CHECK(supply_cells_follow(reg, layer, bus) == 0u);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(roomA)[kVerbEat] == breadEat * 2);
    CHECK(fr.room_supply(roomB)[kVerbEat] == 0);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    const Entity safe = reg.create();
    reg.emplace<Transform>(safe, posA1, layer);
    reg.emplace<Interactable>(
        safe, Interactable{interact_def(interact_row("safe")).kind, true,
                           interact_row("safe")});
    {
        Container locked{};
        locked.inv.slots[0] = ItemSlot{bread, 4};
        reg.emplace<Container>(safe, locked);
    }
    rooms_supply_rebuild(fr, reg, layer);
    CHECK(fr.room_supply(roomA)[kVerbEat] == breadEat * 2);
    reg.get<Transform>(safe).pos = posB;
    (void)supply_cells_follow(reg, layer, bus);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(fr.room_supply(roomA)[kVerbEat] == breadEat * 2);
    CHECK(fr.room_supply(roomB)[kVerbEat] == 0);
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);

    (void)attach_crate(reg, crate, ContainerKind::PublicBox, 4, 77u);
    rooms_supply_step(fr, bus);
    bus.clear();
    CHECK(rooms_supply_drift(fr, reg, layer) == 0u);
}

static void test_rooms_object_all() {
    test_rooms_supply_follows_every_transfer();
    test_rooms_supply_movable_holders();
    test_rooms_supply_event_bus();
    test_rooms_isotropy();
    test_rooms_no_overlap_no_empty();
    test_rooms_wrap_all_axes();
    test_rooms_deterministic_ids_and_alias();
    test_rooms_modules_declare();
    test_rooms_supply_oracle();
    test_rooms_seam_metres_to_cell();
    test_room_owners_from_spec();
}
