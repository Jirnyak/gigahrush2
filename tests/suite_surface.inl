#include "world/surface.h"

static void test_surface_full_wall_face() {
    World w;
    MacroGrid& g = w.grid();
    g.fill_cell(10, 10, 10, 3); // сплошная опора, сосед (11,10,10) — воздух

    // Восточная грань (нормаль +X): все 64 колонки экспонированы, поверхность
    // заподлицо (слой 7 при dir > 0), представитель — у центра грани.
    const SurfaceFace f = surface_face_at(g, 10, 10, 10, anchor_face_pack(0, 1));
    CHECK(f.columns == 64);
    CHECK(f.layer == 7);
    CHECK(f.su >= 3 && f.su <= 4);
    CHECK(f.sv >= 3 && f.sv <= 4);
    // Согласованность с пробой якоря: представительная колонка обязана жить.
    CHECK(anchor_alive(g, f.cx, f.cy, f.cz, f.face, f.su, f.sv));

    // Западная грань (нормаль -X): та же площадь, слой 0.
    const SurfaceFace fw = surface_face_at(g, 10, 10, 10, anchor_face_pack(0, -1));
    CHECK(fw.columns == 64);
    CHECK(fw.layer == 0);
}

static void test_surface_recessed_and_sealed() {
    World w;
    MacroGrid& g = w.grid();
    g.fill_cell(20, 10, 10, 3);

    // Утопить восточную поверхность на 2 субвокселя: снять слои x=7 и x=6.
    for (int sy = 0; sy < kSubDim; ++sy)
        for (int sz = 0; sz < kSubDim; ++sz) {
            g.mask(20, 10, 10).clear(sub_bit(7, sy, sz));
            g.mask(20, 10, 10).clear(sub_bit(6, sy, sz));
        }
    const SurfaceFace f = surface_face_at(g, 20, 10, 10, anchor_face_pack(0, 1));
    CHECK(f.columns == 64);
    CHECK(f.layer == 5); // реальная поверхность, не граница клетки

    // Запечатать грань второй твёрдой клеткой — грань стала внутренней.
    g.fill_cell(21, 10, 10, 3);
    const SurfaceFace fs = surface_face_at(g, 20, 10, 10, anchor_face_pack(0, 1));
    CHECK(fs.columns == 64);
    g.fill_cell(30, 10, 10, 3);
    g.fill_cell(31, 10, 10, 3);
    const SurfaceFace fi = surface_face_at(g, 30, 10, 10, anchor_face_pack(0, 1));
    CHECK(fi.columns == 0); // заподлицо и запечатано — поверхности нет

    // Пустая клетка — поверхности нет.
    const SurfaceFace fe = surface_face_at(g, 40, 10, 10, anchor_face_pack(0, 1));
    CHECK(fe.columns == 0);
}

static void test_surface_off_centre_representative_and_z() {
    World w;
    MacroGrid& g = w.grid();
    // Материя только в углу клетки: колонки (0..1, 0..1) по Z-нижней грани.
    for (int sx = 0; sx < 2; ++sx)
        for (int sy = 0; sy < 2; ++sy)
            for (int sz = 0; sz < kSubDim; ++sz)
                g.mask(50, 10, 10).set(sub_bit(sx, sy, sz));
    g.set_cell(50, 10, 10, 3);

    // Нижняя грань (нормаль -Z, потолок над воздухом): 4 экспонированные
    // колонки, представитель — ближайшая к центру из них, (1,1).
    const SurfaceFace f = surface_face_at(g, 50, 10, 10, anchor_face_pack(2, -1));
    CHECK(f.columns == 4);
    CHECK(f.su == 1 && f.sv == 1);
    CHECK(f.layer == 0);
    CHECK(anchor_alive(g, f.cx, f.cy, f.cz, f.face, f.su, f.sv));

    // Обход по всему тору находит ровно эту грань (ось Z, знак -1).
    int found = 0;
    for_each_surface(g, 2, -1, [&](const SurfaceFace& sf) {
        if (sf.cx == 50 && sf.cy == 10 && sf.cz == 10) ++found;
    });
    CHECK(found == 1);
}

static void test_surface_world_and_floor() {
    World w;
    MacroGrid& g = w.grid();

    CHECK(!cell_has_solid(w, 10, 10, 10));
    CHECK(!cell_full_solid(w, 10, 10, 10));

    g.fill_cell(11, 10, 10, material_row("water"));
    g.fill_cell(12, 10, 10, material_row("toxic_gas"));
    CHECK(!cell_has_solid(w, 11, 10, 10));
    CHECK(!cell_full_solid(w, 11, 10, 10));
    CHECK(!cell_has_solid(w, 12, 10, 10));
    CHECK(!cell_full_solid(w, 12, 10, 10));

    g.mask(13, 10, 10).set(sub_bit(0, 0, 0));
    g.set_cell(13, 10, 10, material_row("concrete"));
    CHECK(cell_has_solid(w, 13, 10, 10));
    CHECK(!cell_full_solid(w, 13, 10, 10));

    g.fill_cell(kMacroDim - 1, 10, 10, material_row("concrete"));
    CHECK(cell_has_solid(w, -1, 10, 10));
    CHECK(cell_full_solid(w, -1, 10, 10));

    g.fill_cell(14, 10, 10, material_row("water"));
    set_sub_material(w, 14, 10, 10, 0, 0, 0, material_row("concrete"));
    CHECK(cell_has_solid(w, 14, 10, 10));
    CHECK(!cell_full_solid(w, 14, 10, 10));

    g.fill_cell(15, 10, 10, material_row("concrete"));
    CHECK(cell_full_solid(w, 15, 10, 10));
    set_sub_material(w, 15, 10, 10, 0, 0, 0, material_row("water"));
    CHECK(cell_has_solid(w, 15, 10, 10));
    CHECK(!cell_full_solid(w, 15, 10, 10));

    g.fill_cell(20, 20, 20, material_row("concrete"));
    g.fill_cell(20, 20, 21, material_row("water"));
    const std::uint8_t upFace = anchor_face_pack(2, 1);
    CHECK(surface_face_at(g, 20, 20, 20, upFace).columns == 0);
    const SurfaceFace fw = surface_face_at(w, 20, 20, 20, upFace);
    CHECK(fw.columns == 64);
    CHECK(fw.layer == 7);
    CHECK(surface_face_at(w, 20, 20, 21, upFace).columns == 0);
    g.fill_cell(20, 20, 23, material_row("toxic_gas"));
    CHECK(surface_face_at(w, 20, 20, 23, upFace).columns == 0);

    g.fill_cell(21, 20, 20, material_row("concrete"));
    set_sub_material(w, 21, 20, 20, 3, 3, 7, material_row("water"));
    const SurfaceFace fm = surface_face_at(w, 21, 20, 20, upFace);
    CHECK(fm.columns == 64);
    CHECK(fm.su == 3 && fm.sv == 3);
    CHECK(fm.layer == 6);
    g.fill_cell(21, 20, 21, material_row("concrete"));
    const SurfaceFace fms = surface_face_at(w, 21, 20, 20, upFace);
    CHECK(fms.columns == 1);
    CHECK(fms.su == 3 && fms.sv == 3);
    CHECK(fms.layer == 6);

    CHECK(!floor_standable(w, 30, 30, 31));
    g.fill_cell(31, 30, 30, material_row("water"));
    CHECK(!floor_standable(w, 31, 30, 31));
    g.fill_cell(32, 30, 30, material_row("toxic_gas"));
    CHECK(!floor_standable(w, 32, 30, 31));

    g.fill_cell(33, 30, 30, material_row("concrete"));
    g.fill_cell(33, 30, 31, material_row("water"));
    CHECK(floor_standable(w, 33, 30, 31));

    g.fill_cell(34, 30, 30, material_row("concrete"));
    g.fill_cell(34, 30, 31, material_row("concrete"));
    CHECK(!floor_standable(w, 34, 30, 31));

    for (int sx = 0; sx < 5; ++sx)
        for (int sy = 0; sy < 3; ++sy)
            g.mask(35, 30, 30).set(sub_bit(sx, sy, 7));
    g.set_cell(35, 30, 30, material_row("concrete"));
    CHECK(!floor_standable(w, 35, 30, 31));
    g.mask(35, 30, 30).set(sub_bit(0, 3, 7));
    CHECK(floor_standable(w, 35, 30, 31));

    g.mask(35, 30, 31).set(sub_bit(0, 0, 0));
    g.set_cell(35, 30, 31, material_row("concrete"));
    CHECK(!floor_standable(w, 35, 30, 31));
    set_sub_material(w, 35, 30, 31, 0, 0, 0, material_row("water"));
    CHECK(floor_standable(w, 35, 30, 31));

    for (int sx = 0; sx < kSubDim; ++sx)
        for (int sy = 0; sy < kSubDim; ++sy)
            g.mask(36, 30, 30).set(sub_bit(sx, sy, 6));
    g.set_cell(36, 30, 30, material_row("concrete"));
    CHECK(!floor_standable(w, 36, 30, 31));

    w.gravity().regime = GravityRegime::Zero;
    CHECK(floor_standable(w, 40, 40, 40));
    CHECK(floor_standable(w, 31, 30, 30));
    CHECK(floor_standable(w, 32, 30, 30));
    CHECK(!floor_standable(w, 35, 30, 30));
    CHECK(!floor_standable(w, 34, 30, 30));
}

static void test_surface_all() {
    test_surface_full_wall_face();
    test_surface_recessed_and_sealed();
    test_surface_off_centre_representative_and_z();
    test_surface_world_and_floor();
}
