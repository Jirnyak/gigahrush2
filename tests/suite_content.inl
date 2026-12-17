#include "game/floors/khrushi/khrushi.h"

namespace content_suite {

using namespace giga;
using namespace giga::game;

// Воздушная клетка (cx,cy,cz) с полной твердью под ней и полной твердью со
// стороны +Y — ровно то, что просит `place_prop_standing` (пол + стена).
static void box_with_floor_and_wall(World& w, int cx, int cy, int cz) {
    w.grid().fill_cell(cx, cy, cz - 1, material_row("concrete")); // пол
    w.grid().fill_cell(cx, cy + 1, cz, material_row("concrete")); // стена за спиной
}

static int layer_props(const Registry& reg, LayerId layer) {
    int n = 0;
    for (auto e : reg.view<const Transform, const PropOf>())
        if (reg.get<const Transform>(e).layer == layer) ++n;
    return n;
}

static void test_content_refuses_without_support() {
    Registry reg;
    World world;
    const LayerId layer = 3;
    const std::uint8_t up = anchor_face_pack(2, +1);   // грань пола «вверх»
    const std::uint8_t back = anchor_face_pack(1, -1); // грань стены +Y на вещь

    // ПОЛЯРНОСТЬ А: пустой мир — ни пола, ни стены, сущностей ноль.
    CHECK(place_prop_standing(reg, world, layer, 10, 10, 9, up, back,
                              PropId::BedCot) == entt::null);
    CHECK(layer_props(reg, layer) == 0);

    // ПОЛЯРНОСТЬ А': пол есть, стены нет — всё равно отказ. Стена за спиной
    // обязательна по контракту, и это названное решение, не упущение.
    world.grid().fill_cell(10, 10, 9, material_row("concrete"));
    CHECK(place_prop_standing(reg, world, layer, 10, 10, 9, up, back,
                              PropId::BedCot) == entt::null);
    CHECK(layer_props(reg, layer) == 0);

    // ПОЛЯРНОСТЬ А'' — ЗЕРКАЛЬНАЯ, и без неё гейт ПОЛА не покрыт ничем: в
    // пустом мире его отказ неотличим от отказа стены. Стена есть, опоры нет.
    {
        World noFloor;
        noFloor.grid().fill_cell(10, 11, 10, material_row("concrete")); // только стена
        CHECK(place_prop_standing(reg, noFloor, layer, 10, 10, 9, up, back,
                                  PropId::BedCot) == entt::null);
        CHECK(layer_props(reg, layer) == 0);
    }

    {
        World sealed;
        sealed.grid().fill_cell(10, 10, 9, material_row("concrete"));  // опора
        sealed.grid().fill_cell(10, 10, 10, material_row("concrete")); // и клетка вещи
        SubMask& w2 = sealed.grid().mask(10, 11, 10);
        for (int sz = 0; sz < kSubDim; ++sz)
            for (int sy = kSubDim / 2; sy < kSubDim; ++sy)
                for (int sx = 0; sx < kSubDim; ++sx) w2.set(sub_bit(sx, sy, sz));
        sealed.grid().set_cell(10, 11, 10, material_row("concrete"));
        CHECK(place_prop_standing(reg, sealed, layer, 10, 10, 9, up, back,
                                  PropId::BedCot) == entt::null);
        CHECK(layer_props(reg, layer) == 0);
    }

    // ПОЛЯРНОСТЬ Б: появилась стена — вещь родилась.
    world.grid().fill_cell(10, 11, 10, material_row("concrete"));
    const Entity bed = place_prop_standing(reg, world, layer, 10, 10, 9, up,
                                           back, PropId::BedCot);
    CHECK(bed != entt::null);
    CHECK(layer_props(reg, layer) == 1);

    // ЯКОРЬ — В ПОЛ, НЕ В СТЕНУ: клетка якоря обязана быть клеткой опоры,
    // которую назвал вызывающий, иначе карв пола койку не уронит.
    const SubVoxelAnchor& a = reg.get<const SubVoxelAnchor>(bed);
    CHECK(a.cx == 10 && a.cy == 10 && a.cz == 9);
    CHECK(world.grid().solid(a.cx, a.cy, a.cz, a.subX, a.subY, a.subZ));
    const PropDef& bd = prop_def(PropId::BedCot);
    const float halfH = 0.5f * static_cast<float>(bd.sizeZMm) * 0.001f;
    const vec3& p = reg.get<const Transform>(bed).pos;
    CHECK(std::fabs(p.z - (static_cast<float>(10) * kCellSize + halfH + 0.01f))
          < 1e-4f);
    const float halfD = 0.5f * static_cast<float>(bd.sizeYMm) * 0.001f;
    CHECK(std::fabs(p.y - (static_cast<float>(11) * kCellSize - halfD - 0.02f))
          < 1e-4f);
}

static void test_content_wall_and_hang_anchor_their_support() {
    Registry reg;
    World world;
    const LayerId layer = 5;

    // Стена в (20,21,22) — ТРИ РАЗНЫЕ координаты намеренно: на (20,20,20)
    // перестановка осей в `anchor_from_surface` неотличима от тождества.
    world.grid().fill_cell(20, 21, 22, material_row("concrete"));
    const std::uint8_t wallFace = anchor_face_pack(1, -1); // нормаль на вещь
    const Entity panel = place_prop_on_wall(reg, world, layer, 20, 21, 22,
                                            wallFace, PropId::Terminal);
    CHECK(panel != entt::null);
    const SubVoxelAnchor& pa = reg.get<const SubVoxelAnchor>(panel);
    CHECK(pa.cx == 20 && pa.cy == 21 && pa.cz == 22); // В СТЕНУ
    const float halfT = 0.5f * static_cast<float>(
                                   prop_def(PropId::Terminal).sizeYMm) * 0.001f;
    const vec3& pp = reg.get<const Transform>(panel).pos;
    CHECK(std::fabs(pp.y - (static_cast<float>(21) * kCellSize - halfT - 0.02f))
          < 1e-4f);
    // По касательным — центр клетки вещи (20,20,22): клетка вещи = клетка
    // стены + нормаль грани.
    CHECK(std::fabs(pp.x - (static_cast<float>(20) + 0.5f) * kCellSize) < 1e-4f);
    CHECK(std::fabs(pp.z - (static_cast<float>(22) + 0.5f) * kCellSize) < 1e-4f);
    CHECK(!reg.all_of<Interactable>(panel));
    CHECK(attach_prop_interact(reg, panel, interact_row("terminal")) == panel);
    CHECK(reg.all_of<Interactable>(panel) &&
          reg.get<Interactable>(panel).kind == InteractKind::Terminal &&
          reg.get<Interactable>(panel).row == interact_row("terminal"));

    // ПОЛЯРНОСТЬ ОТКАЗА У ПАНЕЛИ — её не было вовсе, хотя шапка сьюта
    // объявляет отказ обязательным для всех трёх глаголов.
    CHECK(place_prop_on_wall(reg, world, layer, 50, 50, 50, wallFace,
                             PropId::Terminal) == entt::null);
    CHECK(layer_props(reg, layer) == 1); // панель одна, воздух не родил вторую

    // Потолок в (30,31,32) — снова три разные координаты.
    world.grid().fill_cell(30, 31, 32, material_row("concrete"));
    const std::uint8_t hang = anchor_face_pack(2, -1);
    const Entity bulb = place_prop_hanging(reg, world, layer, 30, 31, 32, hang,
                                           PropId::BareBulb, /*dropM=*/0.45f);
    CHECK(bulb != entt::null);
    const SubVoxelAnchor& ba = reg.get<const SubVoxelAnchor>(bulb);
    CHECK(ba.cx == 30 && ba.cy == 31 && ba.cz == 32); // В ПОТОЛОК
    const vec3& bp = reg.get<const Transform>(bulb).pos;
    CHECK(std::fabs(bp.z - (static_cast<float>(32) * kCellSize - 0.45f)) <
          1e-4f);
    CHECK(std::fabs(bp.x - (static_cast<float>(30) + 0.5f) * kCellSize) <
          1e-4f);
    CHECK(std::fabs(bp.y - (static_cast<float>(31) + 0.5f) * kCellSize) <
          1e-4f);

    // Пустая клетка опоры — отказ, а не парящая лампа.
    CHECK(place_prop_hanging(reg, world, layer, 40, 40, 40, hang,
                             PropId::BareBulb, 0.45f) == entt::null);
    world.grid().fill_cell(35, 35, 35, material_row("concrete"));
    world.grid().fill_cell(35, 35, 34, material_row("concrete")); // шов, а не грань
    CHECK(place_prop_hanging(reg, world, layer, 35, 35, 35, hang,
                             PropId::BareBulb, 0.45f) == entt::null);
    CHECK(layer_props(reg, layer) == 2); // панель и лампа, третьей нет
}

static void test_prop_fits_room_threshold_both_ways() {
    // Числа берутся из ЖИВОЙ таблицы интеракторов, не выписаны тестом: порог
    // ВЫВЕДЕН — комната годится, когда объявила глагол не слабее навеса.
    const std::int16_t bedSleep =
        kInteractVerbs[static_cast<std::size_t>(interact_row("bed_cot"))][kVerbSleep];
    CHECK(bedSleep > 1);

    Room lives{}; // спальня: ЖИВЁТ «спать»
    lives.declared[kVerbSleep] = static_cast<std::int16_t>(bedSleep + 1);
    Room allows{}; // зал: допускает, но не живёт
    allows.declared[kVerbSleep] = static_cast<std::int16_t>(bedSleep - 1);
    Room exact{}; // ровно по порогу — годится
    exact.declared[kVerbSleep] = bedSleep;
    Room mute{}; // не объявила ничего

    CHECK(interact_fits_room(interact_row("bed_cot"), lives));
    CHECK(interact_fits_room(interact_row("bed_cot"), exact));
    CHECK(!interact_fits_room(interact_row("bed_cot"), allows)); // ВТОРАЯ ПОЛЯРНОСТЬ
    CHECK(!interact_fits_room(interact_row("bed_cot"), mute));

    const std::array<std::int16_t, kVerbCount>& tableV =
        kInteractVerbs[static_cast<std::size_t>(interact_row("kitchen_table"))];
    CHECK(tableV[kVerbEat] > 0 && tableV[kVerbSocial] > 0); // посылка стенда
    Room hall{};
    hall.declared[kVerbSocial] = tableV[kVerbSocial];
    CHECK(interact_fits_room(interact_row("kitchen_table"), hall));
    CHECK(!interact_fits_room(interact_row("toilet_pan"), hall));
    Room kitchen{};
    kitchen.declared[kVerbEat] = tableV[kVerbEat];
    CHECK(interact_fits_room(interact_row("kitchen_table"), kitchen));
}

static void test_room_stand_spots_respect_ownership() {
    Registry reg;
    World world;
    FloorRooms fr;
    rooms_reset(fr);

    // Две комнаты на ОДИН бокс: первая забирает клетки (room.h — первый
    // объявивший владеет), вторая остаётся без своих.
    const RoomBox box{40, 40, 20, 3, 1, 1};
    std::int16_t declared[kVerbCount] = {};
    declared[kVerbSleep] = 30;
    const RoomId first = room_declare(fr, &box, 1, 0, 0, declared);
    const RoomId second = room_declare(fr, &box, 1, 0, 0, declared);
    CHECK(first != kNoRoom);

    for (int dx = 0; dx < 3; ++dx)
        box_with_floor_and_wall(world, 40 + dx, 40, 20);

    StandSpot spots[kMaxStandSpots];
    const int nFirst =
        room_stand_spots(world, fr, first, 0xABCDu, spots, kMaxStandSpots);
    CHECK(nFirst == 3); // три годных клетки, все принадлежат первой комнате

    StandSpot again[kMaxStandSpots];
    CHECK(room_stand_spots(world, fr, first, 0xABCDu, again, kMaxStandSpots) ==
          nFirst);
    for (int i = 0; i < nFirst; ++i) {
        CHECK(again[i].cx == spots[i].cx);
        CHECK(again[i].cy == spots[i].cy);
        CHECK(again[i].cz == spots[i].cz);
        CHECK(again[i].floorFace == spots[i].floorFace);
        CHECK(again[i].backFace == spots[i].backFace);
    }

    for (int i = 0; i < nFirst; ++i) {
        // Запись называет клетку ОПОРЫ — на шаг против «вверх» от клетки вещи.
        CHECK(spots[i].cz == 19);
        CHECK(room_at(fr, spots[i].cx, spots[i].cy, spots[i].cz + 1) == first);
        CHECK(spots[i].floorFace == anchor_face_pack(2, +1));
        CHECK(spots[i].backFace == anchor_face_pack(1, -1));
    }
    CHECK(second != kNoRoom);
    CHECK(room_stand_spots(world, fr, second, 0xABCDu, spots,
                           kMaxStandSpots) == 0);

    // Несуществующая комната — ноль, а не чтение за границей списка.
    CHECK(room_stand_spots(world, fr, 60000u, 1u, spots, kMaxStandSpots) == 0);
    // Нулевой запрос и нулевой буфер — ноль.
    CHECK(room_stand_spots(world, fr, first, 1u, spots, 0) == 0);
    CHECK(room_stand_spots(world, fr, first, 1u, nullptr, 4) == 0);

    const int n0 = room_stand_spots(world, fr, first, 1u, spots, 1);
    CHECK(n0 == 1);
    const std::int16_t cx0 = spots[0].cx;
    bool reordered = false;
    for (std::uint32_t s = 2; s < 40 && !reordered; ++s)
        if (room_stand_spots(world, fr, first, s, spots, 1) == 1 &&
            spots[0].cx != cx0)
            reordered = true;
    CHECK(reordered);
}

static void test_spot_asks_atoms_not_cell_type() {
    Registry reg;
    World world;
    FloorRooms fr;
    rooms_reset(fr);

    std::int16_t declared[kVerbCount] = {};
    declared[kVerbSleep] = 30;
    const RoomBox box{90, 90, 30, 1, 1, 1};
    const RoomId id = room_declare(fr, &box, 1, 0, 0, declared);
    CHECK(id != kNoRoom);

    // Пол и стена — полными клетками (они не предмет этой проверки).
    box_with_floor_and_wall(world, 90, 90, 30);
    SubMask& m = world.grid().mask(90, 90, 30);
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy) m.set(sub_bit(0, sy, sz));
    world.grid().set_cell(90, 90, 30, material_row("plaster"));
    CHECK(world.grid().cell(90, 90, 30) != kCellAir); // по типу — «не воздух»
    CHECK(!world.grid().mask(90, 90, 30).full());     // по атомам — есть место

    StandSpot spots[kMaxStandSpots];
    CHECK(room_stand_spots(world, fr, id, 7u, spots, kMaxStandSpots) == 1);

    // ВТОРАЯ ПОЛЯРНОСТЬ: клетка, забитая ЦЕЛИКОМ, местом не считается —
    // «не воздух» и «встать нельзя» наконец разные вопросы с разными ответами.
    world.grid().mask(90, 90, 30).set_all();
    CHECK(world.grid().mask(90, 90, 30).full());
    CHECK(room_stand_spots(world, fr, id, 7u, spots, kMaxStandSpots) == 0);

    FloorRooms sculpt;
    rooms_reset(sculpt);
    World rock;
    const RoomBox sbox{100, 100, 40, 1, 1, 1};
    const RoomId sid = room_declare(sculpt, &sbox, 1, 0, 0, declared);
    CHECK(sid != kNoRoom);
    // Опора под комнатой: материя в нижней половине клетки, воздух сверху —
    // верхняя грань опоры ЭКСПОНИРОВАНА внутри самой опоры.
    SubMask& floorM = rock.grid().mask(100, 100, 39);
    for (int sz = 0; sz < kSubDim / 2; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy)
            for (int sx = 0; sx < kSubDim; ++sx) floorM.set(sub_bit(sx, sy, sz));
    rock.grid().set_cell(100, 100, 39, material_row("concrete"));
    // Стена +Y: материя в ДАЛЬНЕЙ от комнаты половине, воздух в ближней —
    // ближняя грань тоже экспонирована внутри своей клетки.
    SubMask& wallM = rock.grid().mask(100, 101, 40);
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = kSubDim / 2; sy < kSubDim; ++sy)
            for (int sx = 0; sx < kSubDim; ++sx) wallM.set(sub_bit(sx, sy, sz));
    rock.grid().set_cell(100, 101, 40, material_row("concrete"));
    // Сама клетка комнаты — КАМЕНЬ ЦЕЛИКОМ.
    rock.grid().mask(100, 100, 40).set_all();
    rock.grid().set_cell(100, 100, 40, material_row("concrete"));
    CHECK(room_stand_spots(rock, sculpt, sid, 7u, spots, kMaxStandSpots) == 0);
}

static void test_module_furnishes_by_declared_verb() {
    Registry reg;
    World world;
    FloorRooms fr;
    rooms_reset(fr);

    const std::int16_t bedS =
        kInteractVerbs[static_cast<std::size_t>(interact_row("bed_cot"))][kVerbSleep];
    const std::int16_t panT =
        kInteractVerbs[static_cast<std::size_t>(interact_row("toilet_pan"))]
                      [kVerbToilet];
    CHECK(bedS > 1 && panT > 0); // посылки стенда, не гейты
    struct Zone { std::uint8_t x; std::size_t verb; std::int16_t value; };
    const Zone zones[] = {
        {50, kVerbSleep, static_cast<std::int16_t>(bedS + 1)},  // спальня
        {60, kVerbToilet, panT},                                // санузел
        {70, kVerbSleep, static_cast<std::int16_t>(bedS - 1)},  // чулан: слабо
    };
    RoomId ids[3] = {};
    for (int zi = 0; zi < 3; ++zi) {
        const Zone& z = zones[zi];
        std::int16_t declared[kVerbCount] = {};
        declared[z.verb] = z.value;
        const RoomBox b{z.x, 50, 20, 2, 1, 1};
        ids[zi] = room_declare(fr, &b, 1, 0, 0, declared);
        CHECK(ids[zi] != kNoRoom);
        for (int dx = 0; dx < 2; ++dx)
            box_with_floor_and_wall(world, z.x + dx, 50, 20);
    }

    const FloorSpec& spec = floor_spec(FloorKind::Khrushi);
    const std::uint32_t n = khrushi_place(FloorPlaceCtx{
        reg, world, fr, spec.kind, /*layer=*/7, /*number=*/6, /*seed=*/0x5EEDu,
        /*tick=*/0});
    CHECK(n > 0u);

    auto props_in_room = [&](RoomId id) {
        std::vector<PropId> out;
        for (auto e : reg.view<const Transform, const PropOf>()) {
            const Transform& t = reg.get<const Transform>(e);
            if (t.layer != 7) continue;
            const int cx = static_cast<int>(std::floor(t.pos.x / kCellSize));
            const int cy = static_cast<int>(std::floor(t.pos.y / kCellSize));
            const int cz = static_cast<int>(std::floor(t.pos.z / kCellSize));
            if (room_at(fr, cx, cy, cz) == id)
                out.push_back(reg.get<const PropOf>(e).id);
        }
        return out;
    };
    const std::vector<PropId> bedroom = props_in_room(ids[0]);
    const std::vector<PropId> bath = props_in_room(ids[1]);
    const std::vector<PropId> closet = props_in_room(ids[2]);

    auto has = [](const std::vector<PropId>& v, PropId id) {
        for (PropId p : v) if (p == id) return true;
        return false;
    };
    CHECK(has(bedroom, PropId::BedCot));
    CHECK(has(bath, PropId::ToiletPan));
    CHECK(!has(bath, PropId::BedCot)); // санузел «спать» не объявлял вовсе
    CHECK(!has(closet, PropId::BedCot));
    CHECK(has(closet, PropId::Sofa));
    CHECK(kInteractVerbs[static_cast<std::size_t>(interact_row("sofa"))][kVerbSleep] <
          kInteractVerbs[static_cast<std::size_t>(interact_row("bed_cot"))]
                        [kVerbSleep]);
}

static void test_dispatch_is_a_row() {
    Registry reg;
    World world;
    FloorRooms fr;
    rooms_reset(fr);
    // Одна и та же годная зона: хрущи её обставят, блейм — нет, и разница
    // приходит СТРОКОЙ `kContentPlacers`, а не веткой по виду этажа.
    std::int16_t declared[kVerbCount] = {};
    declared[kVerbSleep] = 30;
    const RoomBox b{80, 80, 20, 1, 1, 1};
    CHECK(room_declare(fr, &b, 1, 0, 0, declared) != kNoRoom);
    box_with_floor_and_wall(world, 80, 80, 20);

    int badKind = 0;
    for (std::size_t k = 0; k < static_cast<std::size_t>(FloorKind::Count);
         ++k) {
        const FloorSpec& sp = floor_spec(static_cast<FloorKind>(k));
        CHECK_LOOP(badKind, sp.kind == static_cast<FloorKind>(k)); // строка каталога своя
        const LayerId lay = static_cast<LayerId>(20 + k);
        const std::uint32_t n = floor_place_content(
            FloorPlaceCtx{reg, world, fr, sp.kind, lay, 6, 7u, 0});
        CHECK_LOOP(badKind, n == static_cast<std::uint32_t>(layer_props(reg, lay)) +
                                count_layer_mobs(reg, lay));
    }
    CHECK(badKind == 0);

    // И РАЗНИЦА МЕЖДУ МОДУЛЯМИ НА ОДНОЙ И ТОЙ ЖЕ ЗОНЕ: мегаструктура
    // отвечает нулём ИЗ СВОЕГО ФАЙЛА, хрущи обставляют.
    const FloorSpec& blameSpec = floor_spec(FloorKind::Blame);
    CHECK(floor_place_content(
              FloorPlaceCtx{reg, world, fr, blameSpec.kind, 8, -26, 7u, 0}) == 0u);
    CHECK(layer_props(reg, 8) == 0);

    const FloorSpec& khSpec = floor_spec(FloorKind::Khrushi);
    CHECK(floor_place_content(
              FloorPlaceCtx{reg, world, fr, khSpec.kind, 9, 6, 7u, 0}) > 0u);
    CHECK(layer_props(reg, 9) > 0);
}

static void test_module_places_mobs_with_live_tick() {
    Registry reg;
    World world;
    FloorRooms fr;
    rooms_reset(fr);
    const FloorSpec& spec = floor_spec(FloorKind::Khrushi);
    const unsigned seed = 0x4242u;
    const int number = kStartFloorNumber;
    generate_khrushi_floor(world, number, seed);
    khrushi_rooms(number, seed, fr);

    std::vector<KhrushiRoof> roofs;
    const std::uint32_t nRoofs = khrushi_roofs(seed, number, roofs);
    CHECK(nRoofs > 0u);                              // план знает свои крыши
    CHECK(roofs.size() == static_cast<std::size_t>(nRoofs)); // контракт append

    const LayerId layer = 11;
    const std::uint64_t tick = 777u;
    khrushi_place(FloorPlaceCtx{reg, world, fr, spec.kind, layer, number, seed,
                                tick});

    // По мобу на крышу — ровно столько, сколько крыш у плана.
    CHECK(count_layer_mobs(reg, layer) == nRoofs);

    // ...и КАЖДЫЙ несёт окно, открытое ЭТИМ тиком.
    int withWindow = 0, badWindow = 0;
    for (auto e : reg.view<const MobRef, const Transform, const Acting>()) {
        if (reg.get<const Transform>(e).layer != layer) continue;
        const ActWindow& w = act_slot(reg.get<const Acting>(e), ActSlot::Body);
        CHECK_LOOP(badWindow, w.startTick == tick);
        ++withWindow;
    }
    CHECK(badWindow == 0);
    CHECK(withWindow == static_cast<int>(nRoofs));

    // ...И КАЖДЫЙ СТОИТ НА СВОЕЙ КРЫШЕ, а не «где-то на этаже»: клетка z
    // обязана совпасть с ходовой клеткой над плитой, которую назвал план.
    int onRoofZ = 0;
    for (auto e : reg.view<const MobRef, const Transform>()) {
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        const int cz = static_cast<int>(std::floor(t.pos.z / kCellSize));
        for (const KhrushiRoof& rf : roofs)
            if (cz == rf.z) { ++onRoofZ; break; }
    }
    CHECK(onRoofZ == static_cast<int>(nRoofs));
}

} // namespace content_suite

namespace content_suite {

static void test_place_at_universal_verb() {
    Registry reg;
    World world;
    const LayerId layer = 3;
    const std::uint8_t up = anchor_face_pack(2, +1);
    // Пол-плита клеток x,y 10..20 на z = 9 и стена x = 21 на z = 10.
    for (int y = 10; y <= 20; ++y) {
        for (int x = 10; x <= 20; ++x) world.grid().fill_cell(x, y, 9, material_row("concrete"));
        world.grid().fill_cell(21, y, 10, material_row("concrete"));
    }
    const float floorTop = 10.0f * kCellSize;
    const PropDef& td = prop_def(PropId::KitchenTable);
    const float tHalfH = 0.5f * static_cast<float>(td.sizeZMm) * 0.001f;

    // ПОСРЕДИ ЗАЛА — стены рядом нет, вещь стоит.
    PropPlace at;
    at.cx = 15; at.cy = 15; at.cz = 9; at.face = up; at.su = 3; at.sv = 3;
    const Entity t0 = place_prop_at(reg, world, layer, at, PropId::KitchenTable);
    CHECK(t0 != entt::null);
    if (t0 != entt::null) {
        const vec3& p = reg.get<const Transform>(t0).pos;
        CHECK(std::fabs(p.z - (floorTop + tHalfH + 0.01f)) < 1e-4f);
        CHECK(std::fabs(p.x - (15.0f * kCellSize + 3.5f * kVoxelSize)) < 1e-4f);
        CHECK(std::fabs(p.y - (15.0f * kCellSize + 3.5f * kVoxelSize)) < 1e-4f);
        const SubVoxelAnchor& a = reg.get<const SubVoxelAnchor>(t0);
        CHECK(a.cx == 15 && a.cy == 15 && a.cz == 9);       // якорь — в опору
        CHECK(a.subX == 3 && a.subY == 3 && a.subZ == kSubDim - 1);
        CHECK(world.grid().solid(a.cx, a.cy, a.cz, a.subX, a.subY, a.subZ));
    }
    // ИНДЕКС АТОМА двигает точку опоры ровно на атомы.
    at.cx = 13; at.su = 0;
    const Entity tA = place_prop_at(reg, world, layer, at, PropId::KitchenTable);
    at.su = 7;
    const Entity tB = place_prop_at(reg, world, layer, at, PropId::KitchenTable);
    CHECK(tA != entt::null && tB != entt::null);
    if (tA != entt::null && tB != entt::null)
        CHECK(std::fabs(reg.get<const Transform>(tB).pos.x -
                        reg.get<const Transform>(tA).pos.x - 7.0f * kVoxelSize) < 1e-4f);
    // ПОВОРОТ вокруг нормали пола.
    at.cx = 17; at.su = 3; at.q = prop_orient_on_face(up, 1.5707963f);
    const Entity tS = place_prop_at(reg, world, layer, at, PropId::KitchenTable);
    CHECK(tS != entt::null);
    if (tS != entt::null) {
        const quat q = reg.get<const Transform>(tS).q;   // на полу — рысканье
        CHECK(std::fabs(q.z - std::sin(0.785398f)) < 1e-5f && std::fabs(q.w - std::cos(0.785398f)) < 1e-5f);
    }

    // НЕТ ОПОРЫ — отказ: клетка над полом — воздух, её «верха» нет.
    PropPlace air = at; air.cz = 10; air.q = quat{};
    const int before = layer_props(reg, layer);
    CHECK(place_prop_at(reg, world, layer, air, PropId::KitchenTable) == entt::null);
    CHECK(layer_props(reg, layer) == before);

    PropPlace bed; bed.cx = 20; bed.cy = 15; bed.cz = 9; bed.face = up;
    bed.su = 5; bed.sv = 3;
    CHECK(place_prop_at(reg, world, layer, bed, PropId::BedCot) == entt::null);
    bed.q = prop_orient_on_face(up, 1.5707963f);
    CHECK(place_prop_at(reg, world, layer, bed, PropId::BedCot) != entt::null);
    PropPlace wide; wide.cx = 11; wide.cy = 19; wide.cz = 9; wide.face = up;
    wide.su = 7; wide.sv = 3;
    const Entity wb = place_prop_at(reg, world, layer, wide, PropId::BedCot);
    CHECK(wb != entt::null);
    if (wb != entt::null) {
        const PropDef& bd = prop_def(PropId::BedCot);
        const float edge = reg.get<const Transform>(wb).pos.x +
                           0.5f * static_cast<float>(bd.sizeXMm) * 0.001f;
        CHECK(edge > 12.0f * kCellSize);   // и правда в двух клетках
    }

    PropPlace w; w.cx = 21; w.cy = 12; w.cz = 10; w.face = anchor_face_pack(0, -1);
    w.su = 3; w.sv = 3;
    const float wallPlane = 21.0f * kCellSize;
    const float hx0 = 0.5f * static_cast<float>(td.sizeXMm) * 0.001f;
    const Entity upright = place_prop_at(reg, world, layer, w, PropId::KitchenTable);
    CHECK(upright != entt::null);
    if (upright != entt::null)
        CHECK(std::fabs(reg.get<const Transform>(upright).pos.x - (wallPlane - hx0 - 0.01f)) < 1e-4f);
    w.cy = 14; w.q = prop_orient_on_face(w.face, 0.0f);
    const Entity grows = place_prop_at(reg, world, layer, w, PropId::KitchenTable);
    CHECK(grows != entt::null);
    if (grows != entt::null) {
        CHECK(std::fabs(reg.get<const Transform>(grows).pos.x - (wallPlane - tHalfH - 0.01f)) < 1e-4f);
        // «Верх» модели смотрит по нормали стены (−X).
        const vec3 upv = quat_rotate(reg.get<const Transform>(grows).q, vec3{0.0f, 0.0f, 1.0f});
        CHECK(upv.x < -0.999f);
    }

    // СЕТКА — вызов глагола в цикле: ряды столов 3 × 3.
    int grid = 0;
    for (int gy = 0; gy < 3; ++gy)
        for (int gx = 0; gx < 3; ++gx) {
            PropPlace g; g.cx = 14 + gx; g.cy = 11 + gy; g.cz = 9; g.face = up;
            if (place_prop_at(reg, world, layer, g, PropId::KitchenTable) != entt::null)
                ++grid;
        }
    CHECK(grid == 9);
    std::printf("[content] универсальный глагол: посреди зала, по индексу атома, "
                "поворот, габарит (койка у стены — отказ, повёрнутая — стоит), "
                "сетка %d из 9\n", grid);
}

} // namespace content_suite

static void test_content_all() {
    content_suite::test_content_refuses_without_support();
    content_suite::test_content_wall_and_hang_anchor_their_support();
    content_suite::test_prop_fits_room_threshold_both_ways();
    content_suite::test_room_stand_spots_respect_ownership();
    content_suite::test_spot_asks_atoms_not_cell_type();
    content_suite::test_module_furnishes_by_declared_verb();
    content_suite::test_dispatch_is_a_row();
    content_suite::test_module_places_mobs_with_live_tick();
    content_suite::test_place_at_universal_verb();
}
