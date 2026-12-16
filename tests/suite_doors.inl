#include <limits>

#include "game/door.h"
#include "game/door_crowd.h"
#include "game/focus.h"
#include "game/prop_system.h"
#include "game/floor_gen.h"
#include "game/floor_spec.h"
#include "game/save.h"
#include "sim/physics.h"
#include "world/medium.h"
#include "world/stain.h"
#include "world/world.h"

namespace doors_test {

void declaration_and_toggle() {
    World w;
    generate_floor(w, 0, floor_spec(FloorKind::Padic), 1337u);
    Doors d;
    FloorRooms fr;
    rooms_declare(fr, 0, floor_spec(FloorKind::Padic), 1337u);
    floor_declare_doors(d, 0, floor_spec(FloorKind::Padic), 1337u);
    CHECK(!d.list.empty());
    // Лифтовые створки: 4 механизм-портала, акторному промпту невидимы.
    for (int hub = 0; hub < 4; ++hub) {
        CHECK(d.lift[hub] != kNoPortal);
        CHECK(d.list[d.lift[hub]].mechanism == 1);
    }
    bool sawSteel = false, sawHermetic = false;
    for (const MaskGroup& p : d.list) {
        if (p.mat == material_row("door_steel")) sawSteel = true;
        if (p.mat == material_row("door_hermetic")) sawHermetic = true;
    }
    CHECK(sawSteel);
    CHECK(!sawHermetic);

    // Первый акторный портал с чистым проёмом.
    Registry reg;
    std::vector<std::uint32_t> dirty;
    std::uint32_t id = kNoPortal;
    for (std::uint32_t i = 0; i < d.list.size(); ++i) {
        if (d.list[i].mechanism) continue;
        if (!door_closed(w, d.list[i])) { id = i; break; }
    }
    CHECK(id != kNoPortal);
    const MaskGroup& p = d.list[id];
    const vec3 at = p.centre;

    // Тоггл закрывает: настоящая материя в маске+странице, состояние —
    // производная от мира.
    CHECK(door_toggle_near(w, d, reg, 0, at, dirty) == id);
    CHECK(door_closed(w, p));
    CHECK(!dirty.empty());
    CHECK(!w.grid().masks()[p.cells.front().ci].empty());

    // Тоггл открывает: свои биты сняты, проём снова воздух.
    dirty.clear();
    CHECK(door_toggle_near(w, d, reg, 0, at, dirty) == id);
    CHECK(!door_closed(w, p));
    CHECK(!dirty.empty());

    {
        int leafAtoms = 0;
        for (int b = 0; b < kSubVoxels; ++b)
            if (p.cells.front().allow.test(b)) ++leafAtoms;
        CHECK(leafAtoms == 2 * kSubDim * kSubDim);   // 2 атома × грань 8×8
        CHECK(!p.cells.front().allow.full());
    }
    // Ось прохода — поперёк полосы: полоса `sx ∈ {3,4}` значит идём вдоль x.
    const bool alongX = p.cells.front().allow.test(sub_bit(3, 0, 0));
    const auto beside = [&](float off) {
        return alongX ? vec3{at.x + off, at.y, at.z}
                      : vec3{at.x, at.y + off, at.z};
    };

    // Тело в проёме — отказ закрытия (не замуровываем). Тело — то, у чего есть
    // коробка: вопрос задаётся АТОМАМ полотна, а не клетке центра.
    Entity body = reg.create();
    reg.emplace<Transform>(body, Transform{at, 0});
    reg.emplace<AABB>(body, AABB{});
    dirty.clear();
    CHECK(door_toggle_near(w, d, reg, 0, at, dirty) == kNoPortal);
    CHECK(!door_closed(w, p));

    const vec3 half = reg.get<const AABB>(body).half;
    reg.get<Transform>(body).pos = beside(0.25f + half.x - 0.05f);
    dirty.clear();
    CHECK(door_toggle_near(w, d, reg, 0, at, dirty) == kNoPortal);
    CHECK(!door_closed(w, p));
    reg.get<Transform>(body).pos = beside(0.25f + half.x + 0.05f);
    dirty.clear();
    CHECK(door_toggle_near(w, d, reg, 0, at, dirty) == id);
    CHECK(door_closed(w, p));
    CHECK(!aabb_overlaps_solid(w, reg.get<const Transform>(body).pos, half));
    // Вернуть сцену: открыть и убрать тело от проёма.
    dirty.clear();
    CHECK(door_toggle_near(w, d, reg, 0, at, dirty) == id);
    CHECK(!door_closed(w, p));
    reg.destroy(body);

    // Механизм-API: лифтовая створка закрывается/открывается машиной,
    // акторный запрос её не видит.
    const MaskGroup& lp = d.list[d.lift[0]];
    const vec3 lat = lp.centre;
    CHECK(door_query_near(d, lat) == kNoPortal || 
          !d.list[door_query_near(d, lat)].mechanism);
    dirty.clear();
    CHECK(door_close(w, lp, reg, 0, dirty));
    CHECK(door_closed(w, lp));
    door_open(w, lp, dirty);
    CHECK(!door_closed(w, lp));
}

void snapshot_carries_closed_door() {
    World w;
    generate_floor(w, 3, floor_spec(FloorKind::Padic), 777u);
    Doors d;
    FloorRooms fr;
    rooms_declare(fr, 3, floor_spec(FloorKind::Padic), 777u);
    floor_declare_doors(d, 3, floor_spec(FloorKind::Padic), 777u);
    Registry reg;
    std::vector<std::uint32_t> dirty;
    std::uint32_t id = kNoPortal;
    for (std::uint32_t i = 0; i < d.list.size(); ++i)
        if (!d.list[i].mechanism && !door_closed(w, d.list[i])) { id = i; break; }
    CHECK(id != kNoPortal);
    const MaskGroup& p = d.list[id];
    const vec3 at = p.centre;
    CHECK(door_toggle_near(w, d, reg, 0, at, dirty) == id);
    CHECK(door_closed(w, p));

    // Снимок -> свежий мир: закрытая при уходе дверь закрыта при возврате
    // БЕЗ какого-либо дверного состояния — полотно едет материей мира.
    std::vector<std::uint8_t> blob;
    snapshot_floor(w, 3, blob);
    World w2;
    generate_floor(w2, 3, floor_spec(FloorKind::Padic), 777u);
    CHECK(!door_closed(w2, p)); // свежая генерация — проём открыт
    CHECK(apply_floor_snapshot(w2, blob.data(), blob.size()));
    CHECK(door_closed(w2, p)); // материя вернулась — дверь закрыта
}

void focus_aims_at_a_real_door() {
    World w;
    generate_floor(w, 0, floor_spec(FloorKind::Padic), 1337u);
    Doors d;
    FloorRooms fr;
    rooms_declare(fr, 0, floor_spec(FloorKind::Padic), 1337u);
    floor_declare_doors(d, 0, floor_spec(FloorKind::Padic), 1337u);
    Registry reg;
    const Entity self = reg.create();
    reg.emplace<Transform>(self, Transform{{0, 0, 0}, 0});
    reg.emplace<Interactable>(
        self, Interactable{InteractKind::Npc, true});

    int seen = 0, promptOk = 0;
    for (std::uint32_t i = 0; i < d.list.size() && seen < 8; ++i) {
        const MaskGroup& p = d.list[i];
        if (p.mechanism) continue;
        const vec3 centre = p.centre;
        ++seen;
        const int off[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
        bool aimed = false;
        for (int k = 0; k < 4 && !aimed; ++k) {
            const vec3 eye{centre.x - off[k][0] * 1.5f,
                           centre.y - off[k][1] * 1.5f, centre.z};
            const vec3 dir{0.877f * off[k][0], 0.877f * off[k][1], -0.48f};
            // Тело смотрящего стоит под глазом, как в игре (глаз выше
            // центра тела): без пропуска self оно ближайшая цель всегда.
            reg.get<Transform>(self).pos = {eye.x, eye.y, eye.z - 0.7f};
            const Focus f = focus_pick(reg, w, /*layer=*/0, eye, dir,
                                       body_reach(0), d, self);
            CHECK(!(f.what == Focus::What::Entity && f.entity == self));
            if (f.what == Focus::What::Portal && f.portal == i) {
                aimed = true;
                // Табличка приходит ИЗ СИСТЕМЫ, не из литерала у действия.
                CHECK(focus_prompt(f, w, d) != nullptr);
            }
        }
        if (aimed) ++promptOk;
    }
    std::printf("[focus] doors probed %d, aimed %d\n", seen, promptOk);
    CHECK(seen > 0);
    CHECK(promptOk == seen);
}

void arbitrary_shape_door() {
    World w;
    Doors d;
    MaskGroup g;
    g.props = kMaskDoor;
    g.mat = material_row("door_steel");
    SubMask plate; // стенка sx==0: 8×8 = 64 атома, толщина 0.25 м
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy)
            plate.set(sub_bit(0, sy, sz));
    const std::uint32_t ci =
        static_cast<std::uint32_t>(macro_index(10, 10, 10));
    g.cells.push_back(MaskCell{ci, plate});
    g.centre = vec3{10.5f * kCellSize, 10.5f * kCellSize, 10.5f * kCellSize};
    d.list.push_back(g);

    Registry reg;
    std::vector<std::uint32_t> dirty;
    CHECK(!door_closed(w, d.list[0]));
    CHECK(door_toggle_near(w, d, reg, 0, g.centre, dirty) == 0);
    CHECK(door_closed(w, d.list[0]));
    const SubMask& m = w.grid().masks()[ci];
    int stamped = 0;
    for (int b = 0; b < kSubVoxels; ++b) {
        if (!m.test(b)) continue;
        CHECK(plate.test(b)); // ни атома вне формы
        ++stamped;
    }
    CHECK(stamped == kSubDim * kSubDim);
    dirty.clear();
    CHECK(door_toggle_near(w, d, reg, 0, g.centre, dirty) == 0);
    CHECK(!door_closed(w, d.list[0]));
    CHECK(w.grid().masks()[ci].empty()); // сняла ровно свои — клетка чиста
}

void lift_dressing_and_reference() {
    World w;
    generate_floor(w, 2, floor_spec(FloorKind::Padic), 1337u);
    Doors d;
    FloorRooms fr;
    rooms_declare(fr, 2, floor_spec(FloorKind::Padic), 1337u);
    floor_declare_doors(d, 2, floor_spec(FloorKind::Padic), 1337u);
    Registry reg;
    std::vector<std::uint32_t> dirty;
    floor_dress_lift_portals(reg, w, d, 2, floor_spec(FloorKind::Padic),
                       1337u, 0, dirty);
    // Дефолт: все 4 створки закрыты («где дверь» больше не вопрос).
    for (int hub = 0; hub < 4; ++hub)
        CHECK(door_closed(w, d.list[d.lift[hub]]));
    // Кнопки: 4 интерактора с DoorRef, каждый ссылается на створку лифта,
    // и активация ссылкой открывает её.
    int found = 0;
    auto view = reg.view<const DoorRef>();
    for (auto e : view) {
        const std::uint32_t g = view.get<const DoorRef>(e).group;
        CHECK(g < d.list.size());
        bool isLift = false;
        for (int hub = 0; hub < 4; ++hub)
            if (d.lift[hub] == g) isLift = true;
        CHECK(isLift);
        dirty.clear();
        door_open(w, d.list[g], dirty);
        CHECK(!door_closed(w, d.list[g]));
        ++found;
    }
    CHECK(found == 4);
    bool axisX = false, axisY = false;
    auto dressed =
        reg.view<const PropOf, const PropMesh, const SubVoxelAnchor>();
    for (auto e : dressed) {
        const PropId pid = dressed.get<const PropOf>(e).id;
        if (pid != PropId::LiftButton && pid != PropId::LiftPanel) continue;
        const std::uint8_t face = dressed.get<const SubVoxelAnchor>(e).face;
        const quat want = quat_about_z(prop_wall_yaw(face));
        const quat got = reg.get<const Transform>(e).q;
        CHECK(got.x == want.x && got.y == want.y && got.z == want.z && got.w == want.w);
        (anchor_face_axis(face) == 0 ? axisX : axisY) = true;
    }
    CHECK(axisX && axisY);
}

void door_open_rips_anchored_prop() {
    World w;
    generate_floor(w, 0, floor_spec(FloorKind::Padic), 1337u);
    Doors d;
    FloorRooms fr;
    rooms_declare(fr, 0, floor_spec(FloorKind::Padic), 1337u);
    floor_declare_doors(d, 0, floor_spec(FloorKind::Padic), 1337u);
    Registry reg;
    EventBus bus;
    bus.init();
    std::vector<std::uint32_t> dirty;
    std::uint32_t id = kNoPortal;
    for (std::uint32_t i = 0; i < d.list.size(); ++i)
        if (!d.list[i].mechanism && !door_closed(w, d.list[i])) {
            id = i;
            break;
        }
    CHECK(id != kNoPortal);
    const MaskGroup& p = d.list[id];
    std::uint32_t ci = 0xFFFFFFFFu;
    for (const MaskCell& mc : p.cells)
        if (w.grid().masks()[mc.ci].empty()) {
            ci = mc.ci;
            break;
        }
    CHECK(ci != 0xFFFFFFFFu);
    CHECK(door_toggle_near(w, d, reg, 0, p.centre, dirty) == id);
    CHECK(door_closed(w, p));
    game::SubVoxelAnchor a{};
    a.cx = static_cast<int>(ci & 127u);
    a.cy = static_cast<int>((ci >> 7) & 127u);
    a.cz = static_cast<int>(ci >> 14);
    a.subX = 4; a.subY = 4; a.subZ = 4;
    bool anchored = false;
    for (std::uint8_t f = 0; f < 6 && !anchored; ++f) {
        const AnchorUV uv = anchor_face_uv(f, a.subX, a.subY, a.subZ);
        if (anchor_alive(w, a.cx, a.cy, a.cz, f, uv.u, uv.v)) {
            a.face = f;
            anchored = true;
        }
    }
    CHECK(anchored);
    const vec3 pos{(static_cast<float>(a.cx) + 0.5f) * kCellSize,
                   (static_cast<float>(a.cy) + 0.5f) * kCellSize,
                   (static_cast<float>(a.cz) + 0.5f) * kCellSize};
    const auto prop = game::spawn_prop(reg, w, pos, a,
                                       game::Interactable::Kind::Terminal,
                                       game::PropFallMode::SimpleFall,
                                       /*meshKind*/0, /*layer*/0);
    CHECK(reg.valid(prop));
    CHECK(reg.all_of<game::StaticPropTag>(prop));

    // Полярность «закрыто»: дренаж закрытия проп не трогает.
    game::anchor_validate_step(reg, w, /*layer*/0, bus, dirty);
    CHECK(reg.all_of<game::StaticPropTag>(prop));

    // Открытие: свои биты сняты — проп на полотне отваливается тем же
    // валидатором, что у карва.
    dirty.clear();
    CHECK(door_toggle_near(w, d, reg, 0, p.centre, dirty) == id);
    CHECK(!door_closed(w, p));
    game::anchor_validate_step(reg, w, /*layer*/0, bus, dirty);
    CHECK(!reg.all_of<game::StaticPropTag>(prop));
}

void crowd_opens_doors() {
    World w;
    generate_floor(w, 0, floor_spec(FloorKind::Padic), 1337u);
    Doors d;
    FloorRooms fr;
    rooms_declare(fr, 0, floor_spec(FloorKind::Padic), 1337u);
    floor_declare_doors(d, 0, floor_spec(FloorKind::Padic), 1337u);

    Registry reg;
    std::vector<std::uint32_t> dirty;
    std::uint32_t id = kNoPortal;
    for (std::uint32_t i = 0; i < d.list.size(); ++i) {
        if (d.list[i].mechanism) continue;
        if (!door_closed(w, d.list[i])) { id = i; break; }
    }
    CHECK(id != kNoPortal);
    const MaskGroup& p = d.list[id];
    const vec3 stand = vec3{p.centre.x + 2.0f, p.centre.y, p.centre.z};

    // Закрываем её механизм-API (не тогглом: тоггл — предмет проверки выше).
    CHECK(door_close(w, p, reg, 0, dirty));
    CHECK(door_closed(w, p));

    Entity human = reg.create();
    reg.emplace<Transform>(human, Transform{stand, 0});
    reg.emplace<NpcRef>(human, NpcRef{1u});
    reg.emplace<Controller>(human, Controller{});
    std::uint32_t openedByHuman = 0;
    for (std::uint64_t t = 0; t < 64; ++t)
        openedByHuman += door_crowd_step(w, d, reg, 0, t, dirty);
    CHECK(openedByHuman == 0);
    CHECK(door_closed(w, p));
    reg.destroy(human);

    // ЖИТЕЛЬ: та же позиция, тот же период — открывает.
    Entity npc = reg.create();
    reg.emplace<Transform>(npc, Transform{stand, 0});
    reg.emplace<NpcRef>(npc, NpcRef{2u});
    dirty.clear();
    std::uint32_t opened = 0;
    for (std::uint64_t t = 0; t < 64 && door_closed(w, p); ++t)
        opened += door_crowd_step(w, d, reg, 0, t, dirty);
    CHECK(opened == 1);
    CHECK(!door_closed(w, p));
    CHECK(!dirty.empty());

    // И НЕ ЗАКРЫВАЕТ обратно: ещё два периода у открытой двери — ноль работы.
    std::uint32_t again = 0;
    for (std::uint64_t t = 0; t < 64; ++t)
        again += door_crowd_step(w, d, reg, 0, t, dirty);
    CHECK(again == 0);
    CHECK(!door_closed(w, p));

    // Житель на ДРУГОМ слое не дотягивается: слой — часть вопроса.
    CHECK(door_close(w, p, reg, 0, dirty));
    CHECK(door_closed(w, p));
    reg.get<Transform>(npc).layer = 7;
    std::uint32_t other = 0;
    for (std::uint64_t t = 0; t < 64; ++t)
        other += door_crowd_step(w, d, reg, 0, t, dirty);
    CHECK(other == 0);
    CHECK(door_closed(w, p));
}

void invalid_ids_nonfinite_and_torus_query() {
    World w;
    FloorRooms fr;
    rooms_reset(fr);
    const RoomBox hbox{20, 20, 10, 2, 2, 2};
    (void)room_declare(fr, &hbox, 1, kRoomTagHermetic, 0);

    SubMask leaf;
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy) {
            leaf.set(sub_bit(3, sy, sz));
            leaf.set(sub_bit(4, sy, sz));
        }

    std::vector<Doorway> ways;
    ways.push_back(Doorway{0, 10, 10, 1, 0, leaf});
    ways.push_back(Doorway{5, 10, 10, 1, 0, SubMask{}});
    ways.push_back(Doorway{6, 10, 10, 0, 0, leaf});
    ways.push_back(Doorway{22, 20, 10, 1, 0, leaf});
    ways.push_back(Doorway{20, 22, 10, 1, 1, leaf});
    ways.push_back(Doorway{20, 20, 12, 1, 2, leaf});
    LiftEntrances noLifts;
    for (auto& le : noLifts) le = LiftEntrance{0, -1};

    Doors d;
    door_declare(d, ways, noLifts, material_row("door_steel"));
    CHECK(d.list.size() == 4u);
    CHECK(d.list[0].mat == material_row("door_steel"));
    CHECK(d.list[1].mat == material_row("door_steel") &&
          d.list[2].mat == material_row("door_steel") &&
          d.list[3].mat == material_row("door_steel"));
    CHECK(d.lift[0] == kNoPortal && d.lift[3] == kNoPortal);

    Registry reg;
    std::vector<std::uint32_t> dirty;
    CHECK(!door_toggle_at(w, d, kNoPortal, reg, 0, dirty));
    CHECK(!door_toggle_at(w, d, static_cast<std::uint32_t>(d.list.size()),
                          reg, 0, dirty));
    d.list[0].mechanism = 1;
    CHECK(!door_toggle_at(w, d, 0u, reg, 0, dirty));
    d.list[0].mechanism = 0;

    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    CHECK(door_query_near(d, vec3{qnan, 0.0f, 0.0f}) == kNoPortal);
    CHECK(door_query_near_closed(w, d, vec3{inf, 0.0f, 0.0f}) == kNoPortal);

    const vec3 seamPos{kWorldExtent - 0.5f, 10.5f * kCellSize,
                       10.5f * kCellSize};
    CHECK(door_query_near(d, seamPos) == 0u);
    CHECK(door_query_near_closed(w, d, seamPos) == kNoPortal);
    CHECK(door_toggle_near(w, d, reg, 0, seamPos, dirty) == 0u);
    CHECK(door_query_near_closed(w, d, seamPos) == 0u);

    d.indexedCount = 0;
    CHECK(door_query_near(d, seamPos) == 0u);
}

void stamp_preserves_foreign_matter_and_clears_stains() {
    World w;
    MaskGroup g;
    g.props = kMaskDoor;
    g.mat = material_row("door_steel");
    SubMask plate;
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy)
            plate.set(sub_bit(3, sy, sz));
    const std::uint32_t ci =
        static_cast<std::uint32_t>(macro_index(15, 15, 15));
    g.cells.push_back(MaskCell{ci, plate});
    g.centre = vec3{15.5f * kCellSize, 15.5f * kCellSize, 15.5f * kCellSize};

    CellType* pg = materialize_sub_page(w, ci);
    pg[sub_bit(3, 0, 0)] = material_row("concrete");
    w.grid().mask(15, 15, 15).set(sub_bit(3, 0, 0));
    pg[sub_bit(3, 1, 0)] = material_row("water");

    Registry reg;
    std::vector<std::uint32_t> dirty;
    const vec3 probe{15.0f * kCellSize + 3.5f * kVoxelSize,
                     15.5f * kCellSize, 15.5f * kCellSize};
    const vec3 probeHalf{0.1f, 0.1f, 0.1f};

    CHECK(door_close(w, g, reg, 0, dirty));
    CHECK(door_closed(w, g));
    CHECK(sub_material_at(w, 15, 15, 15, 3, 0, 0) == material_row("concrete"));
    CHECK(w.grid().mask(15, 15, 15).test(sub_bit(3, 0, 0)));
    CHECK(sub_material_at(w, 15, 15, 15, 3, 1, 0) == material_row("water"));
    CHECK(!w.grid().mask(15, 15, 15).test(sub_bit(3, 1, 0)));
    CHECK(sub_material_at(w, 15, 15, 15, 3, 4, 4) == material_row("door_steel"));
    CHECK(aabb_overlaps_solid(w, probe, probeHalf));

    CHECK(stain_paint(w, 15 * 8 + 3, 15 * 8 + 4, 15 * 8 + 4, kStainBlood) > 0u);
    const SubField<StainRGB>* stains = w.subfields().find<StainRGB>(kStainFieldName);
    CHECK(stains && stains->pages_in_use() == 1u);

    dirty.clear();
    door_open(w, g, dirty);
    CHECK(!door_closed(w, g));
    CHECK(stains->pages_in_use() == 0u);
    CHECK(sub_material_at(w, 15, 15, 15, 3, 0, 0) == material_row("concrete") &&
          sub_material_at(w, 15, 15, 15, 3, 1, 0) == material_row("water"));
    CHECK(!aabb_overlaps_solid(w, probe, probeHalf));
}

void door_close_respects_layers_and_nonfinite_bodies() {
    World w;
    MaskGroup g;
    g.props = kMaskDoor;
    g.mat = material_row("door_steel");
    SubMask plate;
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy)
            plate.set(sub_bit(3, sy, sz));
    const std::uint32_t ci =
        static_cast<std::uint32_t>(macro_index(25, 25, 25));
    g.cells.push_back(MaskCell{ci, plate});
    g.centre = vec3{25.5f * kCellSize, 25.5f * kCellSize, 25.5f * kCellSize};

    Registry reg;
    std::vector<std::uint32_t> dirty;
    const Entity blocker = reg.create();
    reg.emplace<Transform>(blocker, Transform{g.centre, 2});
    reg.emplace<AABB>(blocker, AABB{vec3{0.4f, 0.4f, 0.9f}});

    CHECK(door_close(w, g, reg, 0, dirty));
    CHECK(door_closed(w, g));

    door_open(w, g, dirty);
    reg.get<Transform>(blocker).layer = 0;
    CHECK(!door_close(w, g, reg, 0, dirty));
    CHECK(!door_closed(w, g));
    reg.destroy(blocker);

    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const Entity badPos = reg.create();
    reg.emplace<Transform>(badPos, Transform{vec3{qnan, g.centre.y, g.centre.z}, 0});
    reg.emplace<AABB>(badPos, AABB{vec3{0.4f, 0.4f, 0.9f}});
    const Entity badHalf = reg.create();
    reg.emplace<Transform>(badHalf, Transform{g.centre, 0});
    reg.emplace<AABB>(badHalf, AABB{vec3{qnan, 0.4f, 0.9f}});
    CHECK(door_close(w, g, reg, 0, dirty));
}

void hermetic_orthogonal_to_shield_and_medium() {
    World w;
    SubMask plate;
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy)
            plate.set(sub_bit(3, sy, sz));
    const std::uint32_t ci =
        static_cast<std::uint32_t>(macro_index(18, 18, 10));

    MaskGroup shieldOnly;
    shieldOnly.props = kMaskShield;
    shieldOnly.cells = {MaskCell{ci, plate}};
    w.masks().groups = {shieldOnly};
    w.masks().rebuild_shield_cache();

    MaskGroup steelInShield;
    steelInShield.props = kMaskDoor;
    steelInShield.mat = material_row("door_steel");
    steelInShield.cells = {MaskCell{ci, plate}};
    steelInShield.centre = vec3{18.5f * kCellSize, 18.5f * kCellSize, 10.5f * kCellSize};

    MaskGroup hermNoShield;
    hermNoShield.props = kMaskDoor | kMaskHermetic;
    hermNoShield.mat = material_row("door_hermetic");
    hermNoShield.cells = {MaskCell{ci, plate}};
    hermNoShield.centre = steelInShield.centre;

    MaskGroup matHerm;
    matHerm.props = kMaskDoor;
    matHerm.mat = material_row("door_hermetic");
    matHerm.cells = {MaskCell{ci, plate}};

    CHECK(!door_in_hermetic_zone(w, steelInShield));
    CHECK(door_in_hermetic_zone(w, hermNoShield));
    CHECK(door_in_hermetic_zone(w, matHerm));

    FloorRooms fr;
    rooms_reset(fr);
    const RoomBox hbox{30, 30, 10, 2, 2, 2};
    (void)room_declare(fr, &hbox, 1, kRoomTagHermetic, 0u);
    std::vector<Doorway> ways;
    ways.push_back(Doorway{5, 10, 10, 1, 0, plate});
    ways.push_back(Doorway{32, 30, 10, 1, 0, plate});
    LiftEntrances noLifts;
    for (auto& le : noLifts) le = LiftEntrance{0, -1};
    Doors d;
    door_declare(d, ways, noLifts, material_row("door_steel"), &fr);
    CHECK(!door_in_hermetic_zone(w, d.list[0]));
    CHECK(door_in_hermetic_zone(w, d.list[1]));

    CellType* pg = materialize_sub_page(w, ci);
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy)
            pg[sub_bit(3, sy, sz)] = material_row("toxic_gas");
    medium_recount(w, ci, pg);

    Registry reg;
    std::vector<std::uint32_t> dirty;
    CHECK(door_close(w, hermNoShield, reg, 0, dirty));
    CHECK(door_closed(w, hermNoShield));
    CHECK(gas_frac_at(w, ci) == 0.0f);
    CHECK(sub_material_at(w, 18, 18, 10, 3, 2, 2) == material_row("door_hermetic"));

    w.grid().mask(18, 18, 10).clear(sub_bit(3, 2, 2));
    pg[sub_bit(3, 2, 2)] = kCellAir;
    CHECK(!door_closed(w, hermNoShield));

    door_open(w, hermNoShield, dirty);
    CHECK(!door_closed(w, hermNoShield));
    CHECK(w.grid().masks()[ci].empty());

    NetworkField unbuiltNet;
    CHECK(door_powered(w, nullptr, hermNoShield, 0u));
    CHECK(door_powered(w, &unbuiltNet, hermNoShield, 0u));

    w.grid().fill_cell(17, 18, 10, material_row("concrete"));
    NetworkTopology topo;
    network_add_route_cell(topo, NetworkDomain::Power, 17, 18, 10);
    const std::uint16_t srcId =
        network_add_source(topo, NetworkDomain::Power, 17, 18, 10);
    NetworkField net;
    bake_network_field(topo, w.grid(), net);
    (void)network_set_node_enabled(net, srcId, false, 0u);
    CHECK(!door_powered(w, &net, hermNoShield, 0u));
    CHECK(door_powered(w, &net, steelInShield, 0u));
    (void)network_set_node_enabled(net, srcId, true, 0u);
    CHECK(door_powered(w, &net, hermNoShield, 0u));
}

} // namespace doors_test

static void test_doors_all() {
    doors_test::declaration_and_toggle();
    doors_test::door_open_rips_anchored_prop();
    doors_test::snapshot_carries_closed_door();
    doors_test::focus_aims_at_a_real_door();
    doors_test::arbitrary_shape_door();
    doors_test::lift_dressing_and_reference();
    doors_test::crowd_opens_doors();
    doors_test::invalid_ids_nonfinite_and_torus_query();
    doors_test::stamp_preserves_foreign_matter_and_clears_stains();
    doors_test::door_close_respects_layers_and_nonfinite_bodies();
    doors_test::hermetic_orthogonal_to_shield_and_medium();
    std::printf("doors suite done (материя, не состояние)\n");
}
