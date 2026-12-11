#include <chrono>
#include <thread>
#include "world/anchor.h"
#include "world/lattice.h"
#include "world/mask.h"
#include "world/nav.h"
#include "world/stain.h"

static void test_subfield() {
    SubFieldRegistry reg;
    CHECK(!reg.exists("sub_material"));
    auto& f = reg.get_or_create<CellType>("sub_material");
    CHECK(reg.exists("sub_material"));
    CHECK(reg.find<CellType>("sub_material") == &f);
    CHECK(reg.find<float>("sub_material") == nullptr); // wrong T is safe
    CHECK(reg.count() == 1);

    const std::size_t ci = macro_index(3, 4, 5);
    // Unpaged: every read is the caller's base, nothing allocated.
    CHECK(f.at(ci, 0, CellType{7}) == 7);
    CHECK(!f.paged(ci));
    CHECK(f.pages_in_use() == 0);

    // Page on first divergence: base everywhere, the write where written.
    CellType* pg = f.ensure_page(ci, CellType{7});
    CHECK(pg != nullptr && f.paged(ci) && f.pages_in_use() == 1);
    pg[sub_bit(1, 2, 3)] = 9;
    CHECK(f.at(ci, sub_bit(1, 2, 3), CellType{7}) == 9);
    CHECK(f.at(ci, sub_bit(0, 0, 0), CellType{7}) == 7);
    CHECK(f.at(3, 4 + kMacroDim, 5, 1, 2, 3, CellType{7}) == 9); // toroidal

    // Mixed cells refuse to collapse; uniform ones fold back and recycle.
    CellType uni = 0;
    CHECK(!f.collapse_if_uniform(ci, &uni));
    pg[sub_bit(1, 2, 3)] = 7;
    CHECK(f.collapse_if_uniform(ci, &uni));
    CHECK(uni == 7 && !f.paged(ci));
    const std::size_t slotsBefore = f.bytes();
    f.ensure_page(macro_index(9, 9, 9), CellType{1}); // reuses the freed slot
    CHECK(f.pages_in_use() == 1);
    CHECK(f.bytes() == slotsBefore); // no growth: the free list served it

    // The budget pin: worst case (every cell paged) is page bytes + table.
    // 2^21 cells x 512 sub-voxels x 2 bytes = exactly 2 GiB of pages.
    constexpr std::uint64_t worstPages =
        std::uint64_t{kMacroCells} * kSubVoxels * sizeof(CellType);
    CHECK(worstPages == (std::uint64_t{1} << 31));
}

// The stateless roll: pure integer probability power/hardness, deterministic
// by hash, with both sentinels honoured.
static void test_carve_roll() {
    // Determinism of the hash itself.
    CHECK(carve_hash(1, 2, 3) == carve_hash(1, 2, 3));
    CHECK(carve_hash(1, 2, 3) != carve_hash(2, 2, 3)); // seed matters

    for (std::uint32_t h : {0u, 0xFFFFu, 0xDEADBEEFu, 0x12345678u}) {
        CHECK(carve_roll(h, 256, 256));   // power == hardness: certain
        CHECK(carve_roll(h, 300, 256));   // power > hardness: certain
        CHECK(!carve_roll(h, 0, 256));    // no power: never
        CHECK(carve_roll(h, 1, 0));       // hardness 0: any touch
    }

    // Statistics: at power = hardness/2 the removal rate over many distinct
    // sub-voxels must sit near 1/2 (the hash is the only randomness).
    int removed = 0;
    const int n = 4096;
    for (int i = 0; i < n; ++i)
        if (carve_roll(carve_hash(42, static_cast<std::uint32_t>(i), 7u), 128,
                       256))
            ++removed;
    CHECK(removed > n * 2 / 5 && removed < n * 3 / 5);

    int atQuarter = 0, belowQuarter = 0, softBelow = 0;
    for (int i = 0; i < n; ++i) {
        const std::uint32_t h =
            carve_hash(43, static_cast<std::uint32_t>(i), 9u);
        if (carve_roll(h, 64, 256)) ++atQuarter;
        if (carve_roll(h, 63, 256)) ++belowQuarter;
        if (carve_roll(h, 63, 32)) ++softBelow; // 63 ≥ 32: наверняка
    }
    CHECK(atQuarter > n / 5 && atQuarter < n * 3 / 10);
    CHECK(belowQuarter == 0);
    CHECK(softBelow == n);

    CHECK(kMatHardness[kCellAir] == 0);
    CHECK(material_hardness(material_row("concrete")) == 256);
}

static void test_carve_at() {
    CarveScratch scratch;
    CarveResult res;

    {
        World w;
        w.grid().set_cell(10, 10, 10, material_row("concrete"));
        w.grid().mask(10, 10, 10).set(sub_bit(4, 4, 4));
        w.grid().mask(10, 10, 10).set(sub_bit(5, 4, 4));
        CHECK(carve_at(w, 10, 10, 10, 4, 4, 4, /*power=*/256, /*seed=*/1,
                       scratch, res));
        CHECK(res.destroyed.size() == 1);
        CHECK(res.destroyed[0].mat == material_row("concrete"));
        CHECK(res.detached.size() == 1); // the orphan — теперь материя автомата
        CHECK(res.detached[0].bit == sub_bit(5, 4, 4));
        CHECK(res.detached[0].mat == material_row("concrete"));
        CHECK(!w.grid().mask(10, 10, 10).empty());
        CHECK(w.grid().mask(10, 10, 10).test(sub_bit(5, 4, 4)));
        CHECK(sub_material_at(w, 10, 10, 10, 5, 4, 4) == material_detach_product(material_row("concrete")));
        CHECK(res.dirtyCells.size() == 1);
        CHECK(res.dirtyCells[0] == macro_index(10, 10, 10));
        // Second swing at the same spot: nothing there any more.
        CHECK(!carve_at(w, 10, 10, 10, 4, 4, 4, 256, 2, scratch, res));
    }

    {
        World w;
        w.grid().fill_cell(20, 20, 20, material_row("concrete"));
        CHECK(carve_at(w, 20, 20, 20, 0, 0, 0, 256, 5, scratch, res));
        CHECK(res.destroyed.size() == 1);
        CHECK(res.detached.size() == 511);
        CHECK(!w.grid().mask(20, 20, 20).test(sub_bit(0, 0, 0)));
        CHECK(w.grid().mask(20, 20, 20).test(sub_bit(1, 0, 0)));
        CHECK(sub_material_at(w, 20, 20, 20, 1, 0, 0) == material_detach_product(material_row("concrete")));
    }

    for (int axis = 0; axis < 3; ++axis) {
        World w;
        const int nx = 30 + (axis == 0), ny = 30 + (axis == 1),
                  nz = 30 + (axis == 2);
        w.grid().fill_cell(30, 30, 30, material_row("concrete"));
        w.grid().fill_cell(nx, ny, nz, material_row("concrete"));
        CHECK(carve_at(w, 30, 30, 30, 0, 0, 0, 256, 5, scratch, res));
        CHECK(res.destroyed.size() == 1);
        CHECK(res.detached.size() == 1023); // ОБЕ клетки, шов не спасает
        CHECK(w.grid().mask(nx, ny, nz).full()); // маска стоит — атомы на месте
        CHECK(!w.grid().mask(30, 30, 30).full());
        CHECK(sub_material_at(w, nx, ny, nz, 4, 4, 4) == material_detach_product(material_row("concrete")));
        CHECK(sub_material_at(w, 30, 30, 30, 4, 4, 4) == material_detach_product(material_row("concrete")));
    }

    {
        World w;
        for (int y = 20; y <= 45; ++y)                // опорная плита x=40
            for (int z = 20; z <= 45; ++z)
                w.grid().fill_cell(40, y, z, material_row("concrete"));
        for (int ax = 41 * 8; ax < 46 * 8; ++ax)      // балка по x через швы
            for (int sy = 2; sy <= 5; ++sy)
                for (int sz = 2; sz <= 5; ++sz) {
                    const int cx = ax / 8;
                    w.grid().set_cell(cx, 40, 40, material_row("concrete"));
                    w.grid().mask(cx, 40, 40).set(sub_bit(ax % 8, sy, sz));
                }
        // Срубить первый слой балки (ax=328, все 16 атомов сечения). Пока
        // сечение цело хоть одним атомом — хвост держится плитой и стоит.
        CarveResult bres;
        for (int sy = 2; sy <= 5; ++sy)
            for (int sz = 2; sz <= 5; ++sz) {
                CHECK(carve_at(w, 41, 40, 40, 0, sy, sz, 256, 7, scratch,
                               bres));
            }
        // Последний удар оставил висеть 39 слоёв × 16 = 624 атома через
        // четыре шва — все конвертированы (маски стоят, материал рыхлый).
        CHECK(sub_material_at(w, 41, 40, 40, 1, 4, 4) == material_detach_product(material_row("concrete")));
        CHECK(sub_material_at(w, 43, 40, 40, 4, 4, 4) == material_detach_product(material_row("concrete")));
        CHECK(sub_material_at(w, 45, 40, 40, 7, 5, 5) == material_detach_product(material_row("concrete")));
        CHECK(w.grid().mask(40, 40, 40).full()); // опора цела и бетонна
        CHECK(sub_material_at(w, 40, 40, 40, 4, 4, 4) == material_row("concrete"));
        CHECK(sub_material_at(w, 40, 21, 21, 4, 4, 4) == material_row("concrete"));
    }
}

static void test_carve_layers() {
    World w;
    for (int y = 37; y <= 62; ++y)
        for (int z = 37; z <= 62; ++z)
            w.grid().fill_cell(53, y, z, material_row("concrete"));
    w.grid().fill_cell(50, 50, 50, material_row("concrete"));
    w.grid().fill_cell(51, 50, 50, material_row("concrete"));
    w.grid().fill_cell(52, 50, 50, material_row("concrete"));
    // Paint the -x face shell (8x8 sub-voxels) plaster.
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy)
            set_sub_material(w, 50, 50, 50, 0, sy, sz, material_row("plaster"));

    CHECK(sub_material_at(w, 50, 50, 50, 0, 3, 3) == material_row("plaster"));
    CHECK(sub_material_at(w, 50, 50, 50, 1, 3, 3) == material_row("concrete"));
    auto* mats = w.subfields().find<CellType>(kSubMaterialName);
    CHECK(mats != nullptr && mats->pages_in_use() == 1);

    // A tap at plaster hardness (32) is a certain removal on the coat...
    CarveScratch scratch;
    CarveResult res;
    CHECK(carve_at(w, 50, 50, 50, 0, 3, 3, /*power=*/32, /*seed=*/7, scratch,
                   res));
    CHECK(res.destroyed.size() == 1 && res.destroyed[0].mat == material_row("plaster"));
    // ...the coat voxel is gone, and what now faces the hole one step deeper
    // is the concrete beneath: the coat stripped, the core revealed.
    CHECK(!w.grid().mask(50, 50, 50).test(sub_bit(0, 3, 3)));
    CHECK(sub_material_at(w, 50, 50, 50, 1, 3, 3) == material_row("concrete"));
    // The cell stays mixed (paged) while any plaster remains on the face.
    CHECK(mats->pages_in_use() == 1);

    // Painting a cell uniformly folds back into the plain cell type: the page
    // is shed and the uniform layer carries the material.
    World v;
    v.grid().fill_cell(60, 60, 60, material_row("concrete"));
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 0; sy < kSubDim; ++sy)
            for (int sx = 0; sx < kSubDim; ++sx)
                set_sub_material(v, 60, 60, 60, sx, sy, sz, material_row("plaster"));
    CHECK(v.grid().cell(60, 60, 60) == material_row("plaster"));
    auto* vm = v.subfields().find<CellType>(kSubMaterialName);
    CHECK(vm != nullptr && vm->pages_in_use() == 0);
    // And painting the base value onto a uniform cell never pages at all.
    set_sub_material(v, 61, 60, 60, 1, 1, 1, kCellAir);
    CHECK(vm->pages_in_use() == 0);
}

static void test_carve_sphere() {
    CarveScratch scratch;

    auto build = [](World& w) {
        for (int y = 0; y <= 25; ++y)
            for (int z = 0; z <= 25; ++z)
                w.grid().fill_cell(9, y, z, material_row("concrete"));
        w.grid().fill_cell(10, 10, 10, material_row("concrete")); // anchor
        w.grid().fill_cell(11, 10, 10, material_row("concrete"));
        w.grid().set_cell(12, 10, 10, material_row("concrete"));  // arm cell, 8 voxels
        for (int sx = 0; sx < kSubDim; ++sx)
            w.grid().mask(12, 10, 10).set(sub_bit(sx, 4, 4));
        w.grid().fill_cell(13, 10, 10, material_row("concrete")); // blob
    };
    CarveOp op;
    // Arm sub-voxel ax=100 (cell 12, sx=4), centre of that voxel in metres.
    op.x = (100.0f + 0.5f) * kVoxelSize;
    op.y = (84.0f + 0.5f) * kVoxelSize;
    op.z = (84.0f + 0.5f) * kVoxelSize;
    op.radius = 2.0f * kVoxelSize; // reaches ax 99..101 with certain power
    op.power = 0xFFFF;
    op.seed = 1234;
    op.detachLimit = 1024;

    World w;
    build(w);
    CarveResult res;
    const std::int32_t removed = carve_sphere(w, op, scratch, res);
    CHECK(res.destroyed.size() == 3); // arm voxels ax 99,100,101
    CHECK(res.detached.size() == 514); // blob cell + arm stub ax 102,103
    CHECK(removed == 3 + 514);
    CHECK(w.grid().mask(10, 10, 10).full()); // anchor stands...
    CHECK(w.grid().mask(11, 10, 10).full());
    CHECK(w.grid().mask(12, 10, 10).test(sub_bit(0, 4, 4))); // ...stub too
    CHECK(w.grid().mask(12, 10, 10).test(sub_bit(2, 4, 4)));
    CHECK(w.grid().mask(13, 10, 10).full());
    CHECK(sub_material_at(w, 13, 10, 10, 0, 0, 0) == material_detach_product(material_row("concrete")));
    for (const auto& d : res.detached) CHECK(d.mat == material_row("concrete"));
    // Dirty list is deduped, sorted, and covers exactly the touched cells.
    CHECK(res.dirtyCells.size() == 2);
    CHECK(res.dirtyCells[0] == macro_index(12, 10, 10));
    CHECK(res.dirtyCells[1] == macro_index(13, 10, 10));

    // Same seed, same world -> bit-identical outcome (the server's replay
    // guarantee); a different seed is a different roll stream.
    World w2;
    build(w2);
    CarveResult res2;
    carve_sphere(w2, op, scratch, res2);
    CHECK(res2.destroyed.size() == res.destroyed.size());
    CHECK(res2.detached.size() == res.detached.size());
    bool same = true;
    for (std::size_t i = 0; i < res.destroyed.size(); ++i)
        same = same && res.destroyed[i].cell == res2.destroyed[i].cell &&
               res.destroyed[i].bit == res2.destroyed[i].bit;
    for (std::size_t i = 0; i < res.detached.size(); ++i)
        same = same && res.detached[i].cell == res2.detached[i].cell &&
               res.detached[i].bit == res2.detached[i].bit;
    CHECK(same);

    for (const auto& d : res.destroyed) {
        const int bit = d.bit;
        const int ax = static_cast<int>(d.cell & 127u) * kSubDim + (bit & 7);
        CHECK(ax >= 99 && ax <= 101);
    }

    World s;
    for (int y = 0; y <= 25; ++y)
        for (int z = 0; z <= 25; ++z)
            s.grid().fill_cell(125, y, z, material_row("concrete"));
    for (int x : {126, 127, 0, 1}) s.grid().fill_cell(x, 5, 5, material_row("concrete"));
    CarveOp seam;
    seam.x = 0.0f;
    seam.y = (44.0f + 0.5f) * kVoxelSize;
    seam.z = (44.0f + 0.5f) * kVoxelSize;
    seam.radius = 2.0f * kVoxelSize;
    seam.power = 0xFFFF;
    seam.seed = 77;
    CarveResult sres;
    carve_sphere(s, seam, scratch, sres);
    CHECK(sres.destroyed.size() >= 4);
    bool sawLeft = false, sawRight = false;
    for (const auto& d : sres.destroyed) {
        if ((d.cell & 127u) == 127u) sawLeft = true;
        if ((d.cell & 127u) == 0u) sawRight = true;
    }
    CHECK(sawLeft && sawRight);
    CHECK(sres.detached.empty());

    // No-ops stay no-ops: zero power or zero radius touches nothing.
    CarveOp dead = op;
    dead.power = 0;
    CHECK(carve_sphere(w2, dead, scratch, res2) == 0);
    dead = op;
    dead.radius = 0.0f;
    CHECK(carve_sphere(w2, dead, scratch, res2) == 0);
}

static void test_carve_endurance_at_atom() {
    CarveScratch scratch;
    World w;
    // Плита 26×26 клеток толщиной в клетку — «дом» (больше узлового бюджета
    // судьи), кратер внутри неё не отвязывает ничего.
    for (int y = 0; y <= 25; ++y)
        for (int z = 0; z <= 25; ++z)
            w.grid().fill_cell(9, y, z, material_row("concrete"));
    CarveOp op;
    op.x = (76.0f + 0.5f) * kVoxelSize; // ax 76 — середина клетки 9
    op.y = (84.0f + 0.5f) * kVoxelSize;
    op.z = (84.0f + 0.5f) * kVoxelSize;
    op.radius = 0.55f; // kMeleeCarveRadius: 2.2 атома
    op.power = 128;
    int inner = 0, rim = 0;
    std::size_t detached = 0;
    CarveResult res;
    for (std::uint32_t s = 1; s <= 256; ++s) {
        op.seed = s;
        carve_sphere(w, op, scratch, res);
        for (const auto& d : res.destroyed) {
            const int ax = static_cast<int>(d.cell & 127u) * kSubDim + (d.bit & 7);
            const int ay = static_cast<int>((d.cell >> 7) & 127u) * kSubDim +
                           ((d.bit >> 3) & 7);
            const int az = static_cast<int>(d.cell >> 14) * kSubDim + (d.bit >> 6);
            const int d2 = (ax - 76) * (ax - 76) + (ay - 84) * (ay - 84) +
                           (az - 84) * (az - 84);
            if (d2 <= 2) ++inner;
            else ++rim;
        }
        detached += res.detached.size();
    }
    CHECK(detached == 0);
    CHECK(inner == 19); // все 19 атомов d²≤2 сняты за 256 ударов
    CHECK(rim == 0);
}


static void test_detach_face_alignment() {
    CarveScratch scratch;
    CarveResult res;
    for (int axis = 0; axis < 3; ++axis)
        for (int side = 0; side < 2; ++side) { // обе грани оси: 6 переносов
            World w;
            const int dir = side == 0 ? 1 : -1;
            const int tan = (axis + 1) % 3;
            const int oth = 3 - axis - tan;
            const int aFace = side == 0 ? 7 : 0;    // граневой слой стаба
            const int aTouch = side == 0 ? 0 : 7;   // ответный слой моста
            auto put = [&](MacroGrid& g, int cxx, int cyy, int czz, int a,
                           int t, int o) {
                int sv[3];
                sv[axis] = a;
                sv[tan] = t;
                sv[oth] = o;
                g.set_cell(cxx, cyy, czz, material_row("concrete"));
                g.mask(cxx, cyy, czz).set(sub_bit(sv[0], sv[1], sv[2]));
            };
            // Плита-«дом» (676 полных клеток) за клеткой-мостом.
            for (int u = 20; u <= 45; ++u)
                for (int v = 20; v <= 45; ++v) {
                    int c[3];
                    c[axis] = 30 + 2 * dir;
                    c[tan] = u;
                    c[oth] = v;
                    w.grid().fill_cell(c[0], c[1], c[2], material_row("concrete"));
                }
            for (int t = 0; t < 4; ++t)
                put(w.grid(), 30, 30, 30, side == 0 ? 4 + t : 3 - t, 4, 4);
            put(w.grid(), 30, 30, 30, aFace, 5, 4);
            int b[3] = {30, 30, 30};
            b[axis] = 30 + dir;
            put(w.grid(), b[0], b[1], b[2], aTouch, 5, 4); // контакт
            for (int t = 0; t < 8; ++t)                    // колено+стержень
                put(w.grid(), b[0], b[1], b[2], t, 6, 4);
            put(w.grid(), b[0], b[1], b[2], aTouch, 6, 4); // смычка колена
            // Судим клетку стаба: опёртый через точный контакт — не рыхлый.
            const std::uint32_t ci =
                static_cast<std::uint32_t>(macro_index(30, 30, 30));
            CHECK(detach_judge_cells(w, &ci, 1, scratch, res) == 0);
            int sv[3];
            sv[axis] = side == 0 ? 4 : 3; // дальний от грани атом стержня
            sv[tan] = 4;
            sv[oth] = 4;
            CHECK(sub_material_at(w, 30, 30, 30, sv[0], sv[1], sv[2]) ==
                  material_row("concrete"));
        }
}

static void test_detach_judge() {
    static World w;
    // Опора: полная клетка. Мостик B и висюк A — атомы в соседней клетке:
    // A связан с миром ТОЛЬКО через B.
    w.grid().fill_cell(20, 20, 20, material_row("concrete"));
    const int cx = 21, cy = 20, cz = 20;
    const std::size_t ci = macro_index(cx, cy, cz);
    CellType* pg = materialize_sub_page(w, ci);
    // B у грани опоры (sx=0), A следом (sx=1).
    const int bB = sub_bit(0, 4, 4);
    const int bA = sub_bit(1, 4, 4);
    pg[bB] = material_row("rubble");   // мостик — крошка (подвижная, уедет автоматом)
    pg[bA] = material_row("parquet");  // висюк — твёрдый исходник
    w.grid().mask(cx, cy, cz).set(bB);
    w.grid().mask(cx, cy, cz).set(bA);

    // ХОД АВТОМАТА: мостик исчез (истаял/уехал) — БЕЗ карва и развёртки.
    pg[bB] = kCellAir;
    w.grid().mask(cx, cy, cz).clear(bB);

    // Судья на шве по клетке изменённой маски.
    CarveScratch scratch;
    CarveResult res;
    const std::uint32_t cell32 = static_cast<std::uint32_t>(ci);
    const std::int32_t judged =
        detach_judge_cells(w, &cell32, 1, scratch, res);
    CHECK(judged == 1); // ровно висюк A
    CHECK(sub_material_at(w, cx, cy, cz, 1, 4, 4) ==
          material_detach_product(material_row("parquet")));
    // Опора цела: полная клетка не тронута (большой компонент = опёрт).
    CHECK(w.grid().mask(20, 20, 20).full());
    CHECK(sub_material_at(w, 20, 20, 20, 4, 4, 4) == material_row("concrete"));
}

static void test_support_law() {
    CHECK(material_bears_load(material_row("concrete")));
    CHECK(!material_bears_load(material_row("rubble")));
    CHECK(!material_bears_load(material_detach_product(material_row("concrete"))));
    CHECK(!material_bears_load(material_row("water")));
    CHECK(!material_bears_load(kCellAir));

    // Плита-«дом» (676 полных клеток > бюджет 512 узлов) — честная опора
    // на торе; над ней клетка с мостом-крошкой и висюком.
    static World w;
    for (int x = 20; x <= 45; ++x)
        for (int y = 20; y <= 45; ++y)
            w.grid().fill_cell(x, y, 39, material_row("concrete"));
    const int cx = 30, cy = 30, cz = 40;
    const std::size_t ci = macro_index(cx, cy, cz);
    const int bB = sub_bit(4, 4, 0); // мост у грани плиты
    const int bA = sub_bit(4, 4, 1); // висюк на мосту
    CarveScratch scratch;
    CarveResult res;
    const std::uint32_t cell32 = static_cast<std::uint32_t>(ci);

    // ПОЛЯРНОСТЬ «опёрт»: мост из БЕТОНА — компонент дотекает до плиты,
    // бюджет зовёт его домом, суд молчит.
    {
        CellType* pg = materialize_sub_page(w, ci);
        pg[bB] = material_row("concrete");
        pg[bA] = material_row("parquet");
        w.grid().mask(cx, cy, cz).set(bB);
        w.grid().mask(cx, cy, cz).set(bA);
        CHECK(detach_judge_cells(w, &cell32, 1, scratch, res) == 0);
        CHECK(sub_material_at(w, cx, cy, cz, 4, 4, 1) == material_row("parquet"));
    }

    {
        CellType* pg = materialize_sub_page(w, ci);
        pg[bB] = material_row("rubble");
        CHECK(detach_judge_cells(w, &cell32, 1, scratch, res) == 1);
        CHECK(sub_material_at(w, cx, cy, cz, 4, 4, 1) ==
              material_detach_product(material_row("parquet")));
        CHECK(sub_material_at(w, cx, cy, cz, 4, 4, 0) == material_row("rubble"));
        CHECK(w.grid().mask(cx, cy, cz).test(bB));
        CHECK(w.grid().mask(30, 30, 39).full());
        // Повторный суд той же клетки — НОЛЬ: всё оставшееся подвижно,
        // компонентов нет. «Куча уехала — пересуда нет».
        CHECK(detach_judge_cells(w, &cell32, 1, scratch, res) == 0);
        // ...и «отъезд» крошки (ход автомата) тоже ничего не рождает.
        pg[bB] = kCellAir;
        w.grid().mask(cx, cy, cz).clear(bB);
        CHECK(detach_judge_cells(w, &cell32, 1, scratch, res) == 0);
    }

    {
        const int bD = sub_bit(6, 6, 0); // крошка
        const int bC = sub_bit(6, 6, 1); // висюк
        CellType* pg = materialize_sub_page(w, ci);
        pg[bD] = material_row("rubble");
        pg[bC] = material_row("parquet");
        w.grid().mask(cx, cy, cz).set(bD);
        w.grid().mask(cx, cy, cz).set(bC);
        std::vector<std::uint32_t> domain;
        collect_mobile_support_cells(w, domain);
        // Клетка крошки и все 6 её соседей в домене.
        auto in_domain = [&](std::uint32_t c) {
            return std::find(domain.begin(), domain.end(), c) != domain.end();
        };
        CHECK(in_domain(cell32));
        CHECK(in_domain(static_cast<std::uint32_t>(
            macro_index(cx - 1, cy, cz))));
        CHECK(in_domain(static_cast<std::uint32_t>(
            macro_index(cx, cy, cz + 1))));
        CHECK(detach_judge_cells(w, domain.data(), domain.size(), scratch,
                                 res) == 1);
        CHECK(sub_material_at(w, cx, cy, cz, 6, 6, 1) ==
              material_detach_product(material_row("parquet")));
        // Идемпотентность входа: повторная развёртка — ноль конверсий.
        collect_mobile_support_cells(w, domain);
        CHECK(detach_judge_cells(w, domain.data(), domain.size(), scratch,
                                 res) == 0);
    }

    {
        static World wa;
        const int ax = 60, ay = 60, az = 60;
        const std::uint8_t face = anchor_face_pack(2, -1);
        const std::size_t aci = macro_index(ax, ay, az);
        // Страничная клетка: единственный атом окна — рыхлый → мёртв...
        CellType* pg = materialize_sub_page(wa, aci);
        const int bit = sub_bit(3, 3, 0);
        pg[bit] = material_row("rubble");
        wa.grid().mask(ax, ay, az).set(bit);
        wa.grid().set_cell(ax, ay, az, material_row("concrete")); // тип-кэш непуст
        CHECK(anchor_alive(wa.grid(), ax, ay, az, face)); // маска: жив
        CHECK(!anchor_alive(wa, ax, ay, az, face));       // закон: мёртв
        // ...бетонный — жив обеими пробами.
        pg[bit] = material_row("concrete");
        CHECK(anchor_alive(wa, ax, ay, az, face));
        // Бесстраничная клетка целиком из рыхлого: тип решает за всех.
        static World wb;
        wb.grid().fill_cell(ax, ay, az, material_detach_product(material_row("concrete")));
        CHECK(anchor_alive(wb.grid(), ax, ay, az, face));
        CHECK(!anchor_alive(wb, ax, ay, az, face));
    }
}

static void test_carve_shield_honesty() {
    static World w;
    w.grid().fill_cell(70, 70, 70, material_row("concrete"));
    const std::size_t ci = macro_index(70, 70, 70);
    MaskGroup g;
    g.props = kMaskShield;
    MaskCell mc;
    mc.ci = static_cast<std::uint32_t>(ci);
    for (std::size_t i = 0; i < kSubMaskWords; ++i)
        mc.allow.words[i] = ~std::uint64_t{0};
    g.cells.push_back(mc);
    w.masks().groups.push_back(g);
    w.masks().rebuild_shield_cache();

    CarveScratch scratch;
    CarveResult res;
    CarveOp op;
    op.x = 70.5f * kCellSize;
    op.y = 70.5f * kCellSize;
    op.z = 70.5f * kCellSize;
    op.radius = 1.0f;
    op.power = 60000;
    op.seed = 7u;
    CHECK(carve_sphere(w, op, scratch, res) == 0);
    CHECK(res.destroyed.empty());
    CHECK(res.detached.empty());
    CHECK(w.grid().mask(70, 70, 70).full());
    // Обратная полярность: щит снят — та же операция рубит и честно числит.
    w.masks().clear_all();
    CHECK(carve_sphere(w, op, scratch, res) > 0);
    CHECK(!res.destroyed.empty());
}

static void test_carve_clears_stain() {
    static World w;
    w.grid().fill_cell(75, 75, 75, material_row("concrete"));
    const int gx = 75 * kSubDim + 4, gy = 75 * kSubDim + 4,
              gz = 75 * kSubDim + 7;
    CHECK(stain_paint(w, gx, gy, gz, kStainBlood) != UINT32_MAX);
    auto* sf = w.subfields().find<StainRGB>(kStainFieldName);
    CHECK(sf != nullptr);
    const std::size_t ci = macro_index(75, 75, 75);
    const int bit = sub_bit(4, 4, 7);
    CHECK(sf->page(ci) != nullptr);
    CHECK(!(sf->page(ci)[bit] == StainRGB{}));
    CarveScratch scratch;
    CarveResult res;
    CHECK(carve_at(w, 75, 75, 75, 4, 4, 7, /*power*/60000, /*seed*/3,
                   scratch, res));
    // Последнее пятно клетки вырезано -> нулевая страница сразу сдана обратно в пул.
    CHECK(!sf->paged(ci));
    CHECK(sf->at(ci, bit, StainRGB{}) == StainRGB{});
}

static_assert(nav::nav_dir_to_anchor_face(0) == anchor_face_pack(0, -1));
static_assert(nav::nav_dir_to_anchor_face(1) == anchor_face_pack(0, +1));
static_assert(nav::nav_dir_to_anchor_face(2) == anchor_face_pack(1, -1));
static_assert(nav::nav_dir_to_anchor_face(5) == anchor_face_pack(2, +1));

static void test_judge_shield_is_ground() {
    static World w;
    // Отдельно стоящий столбик: 2 полные клетки = 2 узла < бюджета — без
    // щита судья честно объявляет его рыхлым.
    w.grid().fill_cell(80, 80, 80, material_row("concrete"));
    w.grid().fill_cell(80, 80, 81, material_row("concrete"));
    CarveScratch scratch;
    CarveResult res;
    const std::uint32_t cell32 =
        static_cast<std::uint32_t>(macro_index(80, 80, 80));
    MaskGroup g;
    g.props = kMaskShield;
    MaskCell mc;
    mc.ci = cell32;
    for (std::size_t i = 0; i < kSubMaskWords; ++i)
        mc.allow.words[i] = ~std::uint64_t{0};
    g.cells.push_back(mc);
    w.masks().groups.push_back(g);
    w.masks().rebuild_shield_cache();
    CHECK(detach_judge_cells(w, &cell32, 1, scratch, res) == 0);
    CHECK(sub_material_at(w, 80, 80, 81, 4, 4, 4) == material_row("concrete"));
    // Обратная полярность: щит снят — столбик рыхлеет целиком (1024 атома).
    w.masks().clear_all();
    CHECK(detach_judge_cells(w, &cell32, 1, scratch, res) == 1024);
    CHECK(sub_material_at(w, 80, 80, 81, 4, 4, 4) ==
          material_detach_product(material_row("concrete")));
}

static void test_judge_escalation_is_asked_once() {
    static World w;
    big_judge_reset();
    // 16x16x8 = 2048 полных клеток = 2048 узлов против бюджета 512.
    for (int z = 0; z < 8; ++z)
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
                w.grid().fill_cell(40 + x, 40 + y, 40 + z, material_row("concrete"));
    CHECK(kDetachNodeBudget < 2048); // сцена обязана быть больше бюджета

    std::vector<std::uint32_t> seeds;
    seeds.push_back(static_cast<std::uint32_t>(macro_index(48, 48, 44)));
    for (int dz = 0; dz < 2; ++dz)
        for (int dy = 0; dy < 4; ++dy)
            for (int dx = 0; dx < 4; ++dx)
                seeds.push_back(static_cast<std::uint32_t>(
                    macro_index(46 + dx, 46 + dy, 43 + dz)));
    CHECK(seeds.size() == 33);

    CarveScratch scratch;
    CarveResult res;
    const std::uint32_t before = detach_cap_events();
    CHECK(detach_judge_cells(w, seeds.data(), seeds.size(), scratch, res) == 0);
    const std::uint32_t caps = detach_cap_events() - before;

    CHECK(caps >= 1);              // дело обязано быть заведено
    CHECK(caps < seeds.size());    // но не каждым сидом заново
    CHECK(caps <= 2);              // на одном компоненте — один вопрос

    // Мир не тронут: суд ничего не доказал про опору и ничего не конвертировал.
    CHECK(sub_material_at(w, 48, 48, 44, 4, 4, 4) == material_row("concrete"));
    CHECK(sub_material_at(w, 46, 46, 43, 0, 0, 0) == material_row("concrete"));
    big_judge_reset();
}

static void big_judge_run_to_idle(World& w) {
    std::vector<std::uint32_t> dirty;
    for (int i = 0; i < 200000; ++i) {
        big_judge_step(w, dirty);
        const BigCourtStatus st = big_judge_status();
        if (st.phase == 0 && st.pending == 0) return;
    }
    CHECK(false); // суд не сошёлся за 200k шагов — дефект
}

static void test_big_judge() {
    big_judge_budgets(64, 64); // тесные бюджеты: резюмируемость под тестом

    { // (1) кольцо через тор: 128 полных клеток вдоль x, ни к чему не
      // крепится — оправдано перколяцией, материал не тронут.
        World w;
        big_judge_reset();
        for (int x = 0; x < kMacroDim; ++x)
            w.grid().fill_cell(x, 60, 60, material_row("concrete"));
        big_judge_enqueue(
            static_cast<std::uint32_t>(macro_index(5, 60, 60)));
        big_judge_run_to_idle(w);
        const BigCourtStatus st = big_judge_status();
        CHECK(st.verdictsSupported == 1);
        CHECK(st.verdictsLoose == 0);
        CHECK(sub_material_at(w, 5, 60, 60, 0, 0, 0) == material_row("concrete"));
    }

    { // (2) висячий ящик 9x9x9 = 729 клеток > 512 узлов малого бюджета:
      // без опоры, конвертирован целиком, маски стоят.
        World w;
        big_judge_reset();
        for (int x = 40; x < 49; ++x)
            for (int y = 40; y < 49; ++y)
                for (int z = 40; z < 49; ++z)
                    w.grid().fill_cell(x, y, z, material_row("concrete"));
        big_judge_enqueue(
            static_cast<std::uint32_t>(macro_index(44, 44, 44)));
        big_judge_run_to_idle(w);
        const BigCourtStatus st = big_judge_status();
        CHECK(st.verdictsLoose == 1);
        CHECK(st.verdictsSupported == 0);
        // Угол и центр — рыхлый двойник; маска полна (масса на месте).
        CHECK(sub_material_at(w, 40, 40, 40, 0, 0, 0) == material_detach_product(material_row("concrete")));
        CHECK(sub_material_at(w, 44, 44, 44, 4, 4, 4) == material_detach_product(material_row("concrete")));
        CHECK(sub_material_at(w, 48, 48, 48, 7, 7, 7) == material_detach_product(material_row("concrete")));
        CHECK(w.grid().mask(44, 44, 44).full());
        CHECK(w.grid().mask(40, 40, 40).full());
    }

    { // (3) башня на перколирующей плите: плита z=4 на весь тор (земля
      // этажа), башня 3x3 к ней приросла — оправдана перколяцией плиты.
        World w;
        big_judge_reset();
        for (int x = 0; x < kMacroDim; ++x)
            for (int y = 0; y < kMacroDim; ++y)
                w.grid().fill_cell(x, y, 4, material_row("concrete"));
        for (int x = 60; x < 63; ++x)
            for (int y = 60; y < 63; ++y)
                for (int z = 5; z < 30; ++z)
                    w.grid().fill_cell(x, y, z, material_row("concrete"));
        big_judge_enqueue(
            static_cast<std::uint32_t>(macro_index(61, 61, 25)));
        big_judge_run_to_idle(w);
        const BigCourtStatus st = big_judge_status();
        CHECK(st.verdictsSupported == 1);
        CHECK(st.verdictsLoose == 0);
        CHECK(sub_material_at(w, 61, 61, 25, 0, 0, 0) == material_row("concrete"));
    }

    { // (4) грязь: запись статики ПОСЛЕ первой порции флуда — пересуд
        World w;
        big_judge_reset();
        for (int x = 40; x < 49; ++x)
            for (int y = 40; y < 49; ++y)
                for (int z = 40; z < 49; ++z)
                    w.grid().fill_cell(x, y, z, material_row("concrete"));
        big_judge_enqueue(
            static_cast<std::uint32_t>(macro_index(44, 44, 44)));
        std::vector<std::uint32_t> dirty;
        big_judge_step(w, dirty); // первая порция (64 узла из 729)
        CHECK(big_judge_status().phase == 1);
        // Писатель статики вдалеке — ген уехал, дело обязано пересудиться.
        set_sub_material(w, 100, 100, 100, 0, 0, 0, material_row("concrete"));
        big_judge_run_to_idle(w);
        const BigCourtStatus st = big_judge_status();
        CHECK(st.retries >= 1);
        CHECK(st.verdictsLoose == 1);
        CHECK(sub_material_at(w, 44, 44, 44, 4, 4, 4) == material_detach_product(material_row("concrete")));
    }

    big_judge_reset();
}

static void test_breach_vs_unbreakable() {
    CarveScratch scratch;
    CarveResult res;

    {
        World w;
        for (int y = 18; y <= 22; ++y)
            for (int z = 18; z <= 22; ++z)
                w.grid().fill_cell(20, y, z, material_row("concrete"));
        CarveOp op;
        op.x = 20.5f * kCellSize;
        op.y = 20.5f * kCellSize;
        op.z = 20.5f * kCellSize;
        op.radius = 2.107f;
        op.power = 512;
        op.seed = 4501u;
        carve_sphere(w, op, scratch, res);
        CHECK(res.destroyed.size() > 0u);
        CHECK(!w.grid().mask(20, 20, 20).test(sub_bit(4, 4, 4)));
    }

    {
        CHECK(material_hardness(material_row("door_steel")) == 384);
        World ws;
        ws.grid().fill_cell(20, 20, 20, material_row("door_steel"));
        CarveOp breachOp;
        breachOp.x = 20.5f * kCellSize;
        breachOp.y = 20.5f * kCellSize;
        breachOp.z = 20.5f * kCellSize;
        breachOp.radius = 2.107f;
        breachOp.power = 512;
        breachOp.seed = 4502u;
        carve_sphere(ws, breachOp, scratch, res);
        CHECK(res.destroyed.size() > 0u);
        CHECK(!ws.grid().mask(20, 20, 20).test(sub_bit(4, 4, 4)));

        World wg;
        wg.grid().fill_cell(20, 20, 20, material_row("door_steel"));
        CarveOp breakerOp = breachOp;
        breakerOp.radius = 1.89f;
        breakerOp.power = 452;
        breakerOp.seed = 4503u;
        carve_sphere(wg, breakerOp, scratch, res);
        CHECK(res.destroyed.size() > 0u);
        CHECK(!wg.grid().mask(20, 20, 20).test(sub_bit(4, 4, 4)));
    }


    {
        World wm;
        wm.grid().set_cell(20, 20, 20, material_row("toxic_gas"));
        CHECK(!carve_roll(0u, 0, 0));
        CHECK(!carve_at(wm, 20, 20, 20, 3, 3, 3, 0, 1u, scratch, res));
        CHECK(sub_material_at(wm, 20, 20, 20, 3, 3, 3) == material_row("toxic_gas"));
    }
}

static void test_blast_isotropy_6axes() {
    CarveScratch scratch;
    CarveResult res;
    const GravityRegime regimes[6] = {
        GravityRegime::NegX, GravityRegime::PosX, GravityRegime::NegY,
        GravityRegime::PosY, GravityRegime::NegZ, GravityRegime::PosZ};
    std::size_t refDestroyed = 0u;
    int axisFail = 0;
    int pourFail = 0;
    for (int ri = 0; ri < 6; ++ri) {
        World w;
        w.gravity().regime = regimes[ri];
        const GravityFrame gf = regime_frame(regimes[ri]);
        for (int a = -1; a <= 1; ++a)
            for (int b = -1; b <= 1; ++b) {
                int c[3] = {30, 30, 30};
                c[gf.tanA] += a;
                c[gf.tanB] += b;
                w.grid().fill_cell(c[0], c[1], c[2], material_row("concrete"));
            }
        float p[3] = {30.5f * kCellSize, 30.5f * kCellSize, 30.5f * kCellSize};
        p[gf.axis] += static_cast<float>(gf.upSign) * (0.5f * kCellSize + 0.25f);
        CarveOp op;
        op.x = p[0];
        op.y = p[1];
        op.z = p[2];
        op.radius = 3.0f * kVoxelSize;
        op.power = 0xFFFF;
        op.seed = 9001u;
        op.detachLimit = 0;
        carve_sphere(w, op, scratch, res);
        if (ri == 0)
            refDestroyed = res.destroyed.size();
        else if (res.destroyed.size() != refDestroyed)
            ++axisFail;

        World wp;
        wp.gravity().regime = regimes[ri];
        for (int a = -1; a <= 1; ++a)
            for (int b = -1; b <= 1; ++b) {
                int c[3] = {30, 30, 30};
                c[gf.tanA] += a;
                c[gf.tanB] += b;
                wp.grid().fill_cell(c[0], c[1], c[2], material_row("concrete"));
            }
        float sp[3] = {30.5f * kCellSize, 30.5f * kCellSize, 30.5f * kCellSize};
        sp[gf.axis] += static_cast<float>(gf.upSign) * (0.5f * kCellSize + 0.5f);
        std::vector<std::uint32_t> pDirty;
        if (pour_matter(wp, vec3{sp[0], sp[1], sp[2]}, material_row("acid"), 13, pDirty) != 13 ||
            audit_mask_law(wp).ghost_bits != 0u)
            ++pourFail;
    }
    CHECK(refDestroyed > 0u);
    CHECK(axisFail == 0);
    CHECK(pourFail == 0);

    World wd;
    wd.grid().fill_cell(30, 30, 30, material_row("concrete"));
    wd.grid().fill_cell(31, 30, 30, material_row("concrete"));
    (void)floor_awaken(wd);
    const std::size_t ciDet = macro_index(31, 30, 30);
    CHECK(medium_mobile_data(wd) != nullptr);
    CHECK(medium_mobile_data(wd)[ciDet] == 0u);
    CarveResult dRes;
    CarveOp dop;
    dop.x = 30.5f * kCellSize;
    dop.y = 30.5f * kCellSize;
    dop.z = 30.5f * kCellSize;
    dop.radius = 0.5f;
    dop.power = 512;
    dop.seed = 4510u;
    carve_sphere(wd, dop, scratch, dRes);
    CHECK(dRes.detached.size() > 0u);
    CHECK(sub_material_at(wd, 31, 30, 30, 4, 4, 4) == material_detach_product(material_row("concrete")));
    CHECK(medium_mobile_data(wd)[ciDet] == 1u);

    World wb;
    big_judge_reset();
    big_judge_budgets(64, 64);
    for (int x = 40; x < 49; ++x)
        for (int y = 40; y < 49; ++y)
            for (int z = 40; z < 49; ++z)
                wb.grid().fill_cell(x, y, z, material_row("concrete"));
    (void)floor_awaken(wb);
    const std::size_t ciBig = macro_index(44, 44, 44);
    CHECK(medium_mobile_data(wb) != nullptr);
    CHECK(medium_mobile_data(wb)[ciBig] == 0u);
    big_judge_enqueue(static_cast<std::uint32_t>(ciBig));
    big_judge_run_to_idle(wb);
    CHECK(big_judge_status().verdictsLoose == 1u);
    CHECK(sub_material_at(wb, 44, 44, 44, 4, 4, 4) == material_detach_product(material_row("concrete")));
    CHECK(medium_mobile_data(wb)[ciBig] == 1u);
    big_judge_reset();

    CHECK(audit_mask_law(wd).ghost_bits == 0u);
    CHECK(audit_mask_law(wb).ghost_bits == 0u);
}

static void test_canister_spills_and_medium_door() {
    World w;
    (void)floor_awaken(w);
    std::vector<std::uint32_t> dirty;

    const vec3 posAcid{10.5f * kCellSize, 10.5f * kCellSize, 10.5f * kCellSize};
    const std::size_t ciAcid = macro_index(10, 10, 10);
    CHECK(pour_matter(w, posAcid, material_row("acid"), 13, dirty) == 13);
    CHECK((medium_level_at(w, ciAcid) & 0xFFFFu) == 13u);
    CHECK(medium_mobile_data(w)[ciAcid] == 1u &&
          medium_harm_data(w)[ciAcid] != 0u);

    const vec3 posFuel{14.5f * kCellSize, 10.5f * kCellSize, 10.5f * kCellSize};
    const std::size_t ciFuel = macro_index(14, 10, 10);
    CHECK(pour_matter(w, posFuel, material_row("fuel"), 13, dirty) == 13);
    CHECK((medium_level_at(w, ciFuel) & 0xFFFFu) == 13u &&
          medium_mobile_data(w)[ciFuel] == 1u);

    const vec3 posNapalm{18.5f * kCellSize, 10.5f * kCellSize, 10.5f * kCellSize};
    const std::size_t ciNapalm = macro_index(18, 10, 10);
    CHECK(pour_matter(w, posNapalm, material_row("napalm"), 2, dirty) == 2);
    CHECK((medium_level_at(w, ciNapalm) & 0xFFFFu) == 2u &&
          medium_mobile_data(w)[ciNapalm] == 1u);

    const vec3 posToxic{22.5f * kCellSize, 10.5f * kCellSize, 10.5f * kCellSize};
    const std::size_t ciToxic = macro_index(22, 10, 10);
    CHECK(pour_matter(w, posToxic, material_row("toxic_gas"), 32, dirty) == 32);
    CHECK((medium_level_at(w, ciToxic) >> 16) == 32u &&
          medium_harm_data(w)[ciToxic] != 0u);

    const vec3 posWater{26.5f * kCellSize, 10.5f * kCellSize, 10.5f * kCellSize};
    const std::size_t ciWater = macro_index(26, 10, 10);
    CHECK(pour_matter(w, posWater, material_row("water"), 13, dirty) == 13);
    CHECK((medium_level_at(w, ciWater) & 0xFFFFu) == 13u &&
          medium_harm_data(w)[ciWater] == 0u);

    const vec3 posMeth{30.5f * kCellSize, 10.5f * kCellSize, 10.5f * kCellSize};
    const std::size_t ciMeth = macro_index(30, 10, 10);
    CHECK(pour_matter(w, posMeth, material_row("methane"), 32, dirty) == 32);
    CHECK((medium_level_at(w, ciMeth) >> 16) == 32u &&
          medium_mobile_data(w)[ciMeth] == 1u);

    for (int z = 49; z <= 51; ++z)
        for (int y = 49; y <= 51; ++y)
            for (int x = 49; x <= 51; ++x)
                if (x == 49 || y == 49 || z == 49)
                    w.grid().fill_cell(x, y, z, material_row("concrete"));
    const vec3 cornerPos{50.0f * kCellSize + 0.125f, 50.0f * kCellSize + 0.125f,
                         50.0f * kCellSize + 0.125f};
    std::vector<std::uint32_t> cornerDirty;
    CHECK(pour_matter(w, cornerPos, material_row("acid"), 13, cornerDirty) == 13);

    w.grid().fill_cell(55, 55, 55, material_row("concrete"));
    const vec3 buriedPos{55.5f * kCellSize, 55.5f * kCellSize, 55.5f * kCellSize};
    std::vector<std::uint32_t> buriedDirty;
    CHECK(pour_matter(w, buriedPos, material_row("acid"), 30, buriedDirty) == 0 &&
          buriedDirty.empty());

    World wu;
    wu.grid().set_cell(10, 10, 10, material_row("acid"));
    CarveScratch scratch;
    CarveResult uRes;
    CHECK(carve_at(wu, 10, 10, 10, 0, 0, 0, 256, 7u, scratch, uRes));
    CHECK(sub_material_at(wu, 10, 10, 10, 0, 0, 0) == kCellAir);
    CHECK(sub_material_at(wu, 10, 10, 10, 7, 7, 7) == material_row("acid"));

    CHECK(write_matter_bits(w, 60, 60, 60, 0, 0xFFull, material_row("acid"), &dirty) == 0u);
    CHECK(write_matter_bits(w, 60, 60, 60, 0, 0xFFull, material_row("toxic_gas"), &dirty) == 0u);
    CHECK(write_matter_bits(w, 60, 60, 60, 0, 0xFFull, material_row("concrete"), &dirty) == 8u);

    World ws;
    ws.grid().fill_cell(12, 12, 12, material_row("concrete"));
    (void)stain_paint(ws, 12 * kSubDim + 2, 12 * kSubDim + 2, 12 * kSubDim + 2,
                      kStainBlood);
    std::vector<std::uint32_t> sDirty;
    CHECK(write_matter_atom(ws, 12, 12, 12, 2, 2, 2, material_row("acid"),
                            MatterWriteMode::Replace, &sDirty) ==
          MatterAtomStatus::Written);
    auto* stSf = ws.subfields().find<StainRGB>(kStainFieldName);
    CHECK(stSf != nullptr &&
          stSf->at(macro_index(12, 12, 12), sub_bit(2, 2, 2), StainRGB{}) ==
              StainRGB{});

    CHECK(sub_material_at(w, 60, 60, 60, -1, 0, 0) == kCellAir &&
          audit_mask_law(w).ghost_bits == 0u);
}

static void test_torus_seam_and_edge_guards() {
    CarveScratch scratch;
    auto build_seam_corner = [](World& w) {
        const int cs[2] = {127, 0};
        for (int zi = 0; zi < 2; ++zi)
            for (int yi = 0; yi < 2; ++yi)
                for (int xi = 0; xi < 2; ++xi)
                    w.grid().fill_cell(cs[xi], cs[yi], cs[zi], material_row("concrete"));
    };

    World w0;
    build_seam_corner(w0);
    CarveOp seamOp;
    seamOp.x = 0.0f;
    seamOp.y = 0.0f;
    seamOp.z = 0.0f;
    seamOp.radius = 2.0f * kVoxelSize;
    seamOp.power = 0xFFFF;
    seamOp.seed = 4520u;
    seamOp.detachLimit = 0;
    CarveResult seamRes;
    carve_sphere(w0, seamOp, scratch, seamRes);
    CHECK(seamRes.destroyed.size() >= 8u);
    bool hit127X = false, hit0X = false, hit127Y = false, hit0Y = false,
         hit127Z = false, hit0Z = false;
    for (const auto& d : seamRes.destroyed) {
        const std::uint32_t cx = d.cell & 127u;
        const std::uint32_t cy = (d.cell >> 7) & 127u;
        const std::uint32_t cz = d.cell >> 14;
        if (cx == 127u) hit127X = true;
        if (cx == 0u) hit0X = true;
        if (cy == 127u) hit127Y = true;
        if (cy == 0u) hit0Y = true;
        if (cz == 127u) hit127Z = true;
        if (cz == 0u) hit0Z = true;
    }
    CHECK(hit127X && hit0X && hit127Y && hit0Y && hit127Z && hit0Z);

    World wWrap;
    build_seam_corner(wWrap);
    CarveOp wrapOp = seamOp;
    wrapOp.x = kWorldExtent * 100.0f;
    wrapOp.y = kWorldExtent * -50.0f;
    wrapOp.z = kWorldExtent;
    CarveResult wrapRes;
    carve_sphere(wWrap, wrapOp, scratch, wrapRes);
    CHECK(wrapRes.destroyed.size() == seamRes.destroyed.size());

    World wp;
    std::vector<std::uint32_t> pDirty;
    CHECK(pour_matter(wp, vec3{0.0f, 0.0f, 0.0f}, material_row("acid"), 16, pDirty) == 16);
    bool pSaw127 = false, pSaw0 = false;
    for (const std::uint32_t ci : pDirty) {
        if ((ci & 127u) == 127u) pSaw127 = true;
        if ((ci & 127u) == 0u) pSaw0 = true;
    }
    CHECK(pSaw127 && pSaw0);
    CHECK(audit_mask_law(wp).ghost_bits == 0u);

    World we;
    we.grid().fill_cell(4, 4, 4, material_row("concrete"));
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float pinf = std::numeric_limits<float>::infinity();
    const std::uint64_t invBefore = carve_diag_counters().invalidCalls;
    CarveResult eRes;
    CarveOp baseOp;
    baseOp.x = 4.5f * kCellSize;
    baseOp.y = 4.5f * kCellSize;
    baseOp.z = 4.5f * kCellSize;
    baseOp.radius = 1.0f;
    baseOp.power = 512;
    baseOp.seed = 4521u;

    CarveOp nanPosOp = baseOp;
    nanPosOp.x = qnan;
    CHECK(carve_sphere(we, nanPosOp, scratch, eRes) == 0);
    CarveOp nanRadOp = baseOp;
    nanRadOp.radius = qnan;
    CHECK(carve_sphere(we, nanRadOp, scratch, eRes) == 0);
    CarveOp infRadOp = baseOp;
    infRadOp.radius = pinf;
    CHECK(carve_sphere(we, infRadOp, scratch, eRes) == 0);
    CarveOp negRadOp = baseOp;
    negRadOp.radius = -1.0f;
    CHECK(carve_sphere(we, negRadOp, scratch, eRes) == 0);
    CarveOp zeroPowOp = baseOp;
    zeroPowOp.power = 0;
    CHECK(carve_sphere(we, zeroPowOp, scratch, eRes) == 0);
    CHECK(carve_diag_counters().invalidCalls >= invBefore + 5u);

    std::vector<std::uint32_t> eDirty;
    CHECK(pour_matter(we, vec3{qnan, 0.0f, 0.0f}, material_row("acid"), 8, eDirty) == 0);
    CHECK(write_matter_sphere(we, vec3{4.0f, 4.0f, 4.0f}, qnan, material_row("acid"), 8u,
                              MatterWriteMode::AirOnly, eDirty)
              .written == 0u);
    CHECK(detach_judge_cells(we, nullptr, 1, scratch, eRes) == 0);
}

static void test_blast_chain_material_props() {
    CHECK(material_blast_g_per_kg(material_row("tnt")) > 0.0f &&
          material_blast_product(material_row("tnt")) == material_row("smoke"));
    CHECK(material_blast_g_per_kg(material_row("fuel")) > 0.0f &&
          material_blast_product(material_row("fuel")) == material_row("fire"));
    CHECK(material_blast_g_per_kg(material_row("methane")) > 0.0f &&
          material_blast_product(material_row("methane")) == material_row("fire"));
    CHECK(material_blast_g_per_kg(material_row("acid")) == 0.0f &&
          material_blast_g_per_kg(material_row("napalm")) == 0.0f);
    CHECK(material_blast_g_per_kg(material_row("toxic_gas")) == 0.0f &&
          material_blast_g_per_kg(material_row("water")) == 0.0f);

    World w;
    w.grid().fill_cell(127, 10, 10, material_row("concrete"));
    w.grid().fill_cell(0, 10, 10, material_row("door_steel"));
    w.grid().fill_cell(1, 10, 10, material_row("concrete"));
    (void)floor_awaken(w);

    CarveScratch scratch;
    CarveResult res;
    std::vector<std::uint32_t> dirty;

    CarveOp op0;
    op0.x = 127.5f * kCellSize;
    op0.y = 10.5f * kCellSize;
    op0.z = 10.5f * kCellSize;
    op0.radius = 1.5f;
    op0.power = 512;
    op0.seed = 4530u;
    op0.detachLimit = 0;
    const std::int32_t stage0Removed = carve_sphere(w, op0, scratch, res);
    const int stage0Poured =
        pour_matter(w, vec3{op0.x, op0.y, op0.z},
                    material_blast_product(material_row("tnt")), 1, dirty);
    CHECK(stage0Removed > 0 && stage0Poured == 1);

    CarveOp op1 = op0;
    op1.x = 0.5f * kCellSize;
    op1.seed = 4531u;
    const std::int32_t stage1Removed = carve_sphere(w, op1, scratch, res);
    const int stage1Poured =
        pour_matter(w, vec3{op1.x, op1.y, op1.z},
                    material_blast_product(material_row("fuel")), 13, dirty);
    CHECK(stage1Removed > 0 && stage1Poured == 13);

    CarveOp op2 = op0;
    op2.x = 1.5f * kCellSize;
    op2.seed = 4532u;
    const std::int32_t stage2Removed = carve_sphere(w, op2, scratch, res);
    const int stage2Poured =
        pour_matter(w, vec3{op2.x, op2.y, op2.z},
                    material_blast_product(material_row("methane")), 64, dirty);
    CHECK(stage2Removed > 0 && stage2Poured == 64);

    CHECK((medium_level_at(w, macro_index(0, 10, 10)) >> 16) > 0u);
    CHECK(medium_harm_data(w)[macro_index(0, 10, 10)] != 0u);
    CHECK(audit_mask_law(w).ghost_bits == 0u);
}

static void test_floor_open_frontier_axes_and_bulk_parity() {
    constexpr int R = kFrontierRadius;
    World wSmall;
    wSmall.grid().set_cell(0, 0, 0, material_row("water"));
    wSmall.grid().fill_cell(64, 64, 64, material_row("rubble"));
    wSmall.grid().fill_cell(2, 0, 0, material_row("concrete"));
    (void)floor_awaken(wSmall);
    const FloorFrontierStats stSmall = floor_open_frontier(wSmall);

    World wBulk;
    wBulk.grid().set_cell(0, 0, 0, material_row("water"));
    wBulk.grid().fill_cell(64, 64, 64, material_row("rubble"));
    wBulk.grid().fill_cell(2, 0, 0, material_row("concrete"));
    for (int z = 30; z < 62; ++z)
        wBulk.grid().set_cell(30, 30, z, material_row("water"));
    (void)floor_awaken(wBulk);
    const FloorFrontierStats stBulk = floor_open_frontier(wBulk);

    CHECK(stSmall.sources == 2u && stBulk.sources == 34u);
    CHECK(stSmall.pages > 0u && stBulk.pages > stSmall.pages);

    const auto* fSmall = wSmall.subfields().find<CellType>(kSubMaterialName);
    const auto* fBulk = wBulk.subfields().find<CellType>(kSubMaterialName);
    int seamMismatch = 0;
    for (int dz = -R - 1; dz <= R + 1; ++dz)
        for (int dy = -R - 1; dy <= R + 1; ++dy)
            for (int dx = -R - 1; dx <= R + 1; ++dx) {
                const auto ci = static_cast<std::uint32_t>(macro_index(
                    wrap_macro(dx), wrap_macro(dy), wrap_macro(dz)));
                const bool inCube =
                    dx >= -R && dx <= R && dy >= -R && dy <= R &&
                    dz >= -R && dz <= R;
                const bool expect = inCube && !cell_full_static(wSmall, ci);
                if (!fSmall || !fBulk || fSmall->paged(ci) != expect ||
                    fBulk->paged(ci) != expect)
                    ++seamMismatch;
            }
    CHECK(seamMismatch == 0);

    int midMismatch = 0;
    for (int dz = -R - 1; dz <= R + 1; ++dz)
        for (int dy = -R - 1; dy <= R + 1; ++dy)
            for (int dx = -R - 1; dx <= R + 1; ++dx) {
                const auto ci = static_cast<std::uint32_t>(
                    macro_index(64 + dx, 64 + dy, 64 + dz));
                const bool inCube =
                    dx >= -R && dx <= R && dy >= -R && dy <= R &&
                    dz >= -R && dz <= R;
                if (!fSmall || !fBulk || fSmall->paged(ci) != inCube ||
                    fBulk->paged(ci) != inCube)
                    ++midMismatch;
            }
    CHECK(midMismatch == 0);

    const std::size_t staticCi = macro_index(2, 0, 0);
    CHECK(fSmall && fBulk && !fSmall->paged(staticCi) &&
          !fBulk->paged(staticCi));
    CHECK(floor_open_frontier(wBulk).pages == 0u);
}

static void test_collapse_uniform_cursor_hardening() {
    {
        World w;
        SubField<CellType>& mats =
            w.subfields().get_or_create<CellType>(kSubMaterialName);
        SubField<StainRGB>& stains =
            w.subfields().get_or_create<StainRGB>(kStainFieldName);

        w.grid().fill_cell(5, 0, 0, material_row("concrete"));
        mats.ensure_page(5u, material_row("plaster"));

        w.grid().set_cell(6, 0, 0, material_row("concrete"));
        mats.ensure_page(6u, kCellAir);

        w.grid().fill_cell(7, 0, 0, material_row("concrete"));
        mats.ensure_page(7u, material_row("plaster"));
        mats.set_remote(7u, true);

        w.grid().fill_cell(8, 0, 0, material_row("concrete"));
        mats.ensure_page(8u, material_row("plaster"));

        stains.ensure_page(9u, StainRGB{});

        w.grid().set_cell(16, 0, 0, material_row("concrete"));
        w.grid().mask(16, 0, 0).set(sub_bit(0, 0, 0));
        mats.ensure_page(16u, material_row("concrete"));

        w.grid().fill_cell(17, 0, 0, material_row("concrete"));
        CellType* mixPg = mats.ensure_page(17u, material_row("concrete"));
        mixPg[0] = material_row("plaster");

        StainRGB* bloodPg = stains.ensure_page(18u, StainRGB{});
        bloodPg[0] = kStainBlood;

        std::vector<std::uint8_t> holdGrid(kHoldGridCells, 0u);
        holdGrid[hold_block_of_cell(8u)] = 1u;
        std::vector<std::uint64_t> fdBits(kMacroCells / 64u, 0ull);
        fdBits[0] = (1ull << 5u) | (1ull << 8u) | (1ull << 16u);
        std::vector<std::uint32_t> collapsed;
        std::size_t cursor = 5u;

        const PageCollapseStats st = collapse_uniform_cursor_step(
            w, cursor, 19u, holdGrid.data(), &fdBits, collapsed);

        CHECK(st.scanned == 19u);
        CHECK(st.heldSkipped == 8u);
        CHECK(st.matCollapsed == 2u);
        CHECK(st.stainCollapsed == 1u);
        CHECK(cursor == 24u);
        CHECK(collapsed.size() == 3u && collapsed[0] == 5u &&
              collapsed[1] == 6u && collapsed[2] == 9u);
        CHECK(!mats.paged(5u) && w.grid().cell(5, 0, 0) == material_row("plaster") &&
              sub_material_at(w, 5, 0, 0, 4, 4, 4) == material_row("plaster"));
        CHECK(!mats.paged(6u) && w.grid().cell(6, 0, 0) == kCellAir &&
              sub_material_at(w, 6, 0, 0, 4, 4, 4) == kCellAir);
        CHECK(mats.paged(7u) && mats.paged(8u) && mats.paged(16u) &&
              mats.paged(17u));
        CHECK(!stains.paged(9u) && stains.paged(18u));
        CHECK(((fdBits[0] >> 5u) & 1ull) == 0ull &&
              ((fdBits[0] >> 8u) & 1ull) == 1ull &&
              ((fdBits[0] >> 16u) & 1ull) == 0ull);
    }

    {
        World wA;
        SubField<CellType>& matsA =
            wA.subfields().get_or_create<CellType>(kSubMaterialName);
        wA.grid().fill_cell(127, 127, 127, material_row("concrete"));
        matsA.ensure_page(kMacroCells - 1u, material_row("plaster"));
        wA.grid().fill_cell(0, 0, 0, material_row("concrete"));
        matsA.ensure_page(0u, material_row("plaster"));
        wA.grid().fill_cell(8, 0, 0, material_row("concrete"));
        matsA.ensure_page(8u, material_row("plaster"));

        std::vector<std::uint8_t> holdA(kHoldGridCells, 0u);
        holdA[hold_block_of_cell(kMacroCells - 1u)] = 1u;
        holdA[hold_block_of_cell(8u)] = 1u;
        std::vector<std::uint32_t> outA;
        std::size_t cursorA = kMacroCells - 5u;
        const PageCollapseStats stA = collapse_uniform_cursor_step(
            wA, cursorA, 16u, holdA.data(), nullptr, outA);
        CHECK(stA.scanned == 16u && stA.heldSkipped == 8u &&
              stA.matCollapsed == 1u && cursorA == 11u);
        CHECK(matsA.paged(kMacroCells - 1u) && !matsA.paged(0u) &&
              matsA.paged(8u) && wA.grid().cell(0, 0, 0) == material_row("plaster"));
    }

    {
        World wB;
        SubField<CellType>& matsB =
            wB.subfields().get_or_create<CellType>(kSubMaterialName);
        wB.grid().fill_cell(127, 127, 127, material_row("concrete"));
        matsB.ensure_page(kMacroCells - 1u, material_row("plaster"));
        wB.grid().fill_cell(0, 0, 0, material_row("concrete"));
        matsB.ensure_page(0u, material_row("plaster"));

        std::vector<std::uint8_t> holdB(kHoldGridCells, 0u);
        holdB[hold_block_of_cell(0u)] = 1u;
        std::vector<std::uint32_t> outB;
        std::size_t cursorB = kMacroCells - 3u;
        const PageCollapseStats stB = collapse_uniform_cursor_step(
            wB, cursorB, 6u, holdB.data(), nullptr, outB);
        CHECK(stB.scanned == 6u && stB.heldSkipped == 3u &&
              stB.matCollapsed == 1u && cursorB == 3u);
        CHECK(!matsB.paged(kMacroCells - 1u) && matsB.paged(0u) &&
              wB.grid().cell(127, 127, 127) == material_row("plaster"));

        std::vector<std::uint8_t> holdStamp(kHoldGridCells, 0u);
        std::vector<std::uint64_t> stampedBits(kHoldGridCells / 64u, 0ull);
        stamp_hold_block_27(holdStamp.data(), stampedBits.data(), 0u, 5u);
        CHECK(holdStamp[hold_block_of_cell(kMacroCells - 1u)] == 5u &&
              holdStamp[hold_block_of_cell(0u)] == 5u &&
              holdStamp[hold_block_of_cell(16u)] == 0u);
    }

    {
        World wE;
        std::vector<std::uint8_t> holdE(kHoldGridCells, 0u);
        holdE[hold_block_of_cell(0u)] = 1u;
        std::vector<std::uint64_t> fdE(kMacroCells / 64u, 0ull);
        fdE[0] = (1ull << 0u) | (1ull << 8u);
        std::vector<std::uint32_t> outE;
        std::size_t cursorE = 0u;
        const PageCollapseStats stE = collapse_uniform_cursor_step(
            wE, cursorE, 16u, holdE.data(), &fdE, outE);
        CHECK(stE.scanned == 16u && stE.heldSkipped == 8u &&
              stE.matCollapsed == 0u && cursorE == 16u);
        CHECK(((fdE[0] >> 0u) & 1ull) == 1ull &&
              ((fdE[0] >> 8u) & 1ull) == 0ull);
    }

    {
        World wS;
        SubField<CellType>& matsS =
            wS.subfields().get_or_create<CellType>(kSubMaterialName);
        const std::size_t ci0 = macro_index(10, 10, 10);
        const std::size_t ci1 = macro_index(11, 10, 10);
        wS.grid().fill_cell(10, 10, 10, material_row("concrete"));
        matsS.ensure_page(ci0, material_row("plaster"));
        wS.grid().fill_cell(11, 10, 10, material_row("concrete"));
        matsS.ensure_page(ci1, material_row("plaster"));
        matsS.set_remote(ci1, true);
        const std::size_t settled = settle_uniform_pages(wS);
        CHECK(settled == 1u && !matsS.paged(ci0) &&
              wS.grid().cell(10, 10, 10) == material_row("plaster") &&
              sub_material_at(wS, 10, 10, 10, 2, 2, 2) == material_row("plaster") &&
              matsS.paged(ci1));
    }
}

static void test_destruct_all() {
    test_subfield();
    test_carve_roll();
    test_carve_at();
    test_carve_layers();
    test_carve_sphere();
    test_carve_endurance_at_atom();
    test_detach_face_alignment();
    test_detach_judge();
    test_support_law();
    test_carve_shield_honesty();
    test_carve_clears_stain();
    test_judge_shield_is_ground();
    test_judge_escalation_is_asked_once();
    test_big_judge();
    test_breach_vs_unbreakable();
    test_blast_isotropy_6axes();
    test_canister_spills_and_medium_door();
    test_torus_seam_and_edge_guards();
    test_blast_chain_material_props();
    test_floor_open_frontier_axes_and_bulk_parity();
    test_collapse_uniform_cursor_hardening();
}
