#include "world/anchor.h"
#include "world/mask.h"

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
}

static void test_carve_sphere() {
    CarveScratch scratch;

    auto build = [](World& w) {
        for (int y = 0; y <= 25; ++y)
            for (int z = 0; z <= 25; ++z)
                put_cell(w.grid(), w.get_or_create_sub_material(), 9, y, z, material_row("concrete"));
        put_cell(w.grid(), w.get_or_create_sub_material(), 10, 10, 10, material_row("concrete")); // anchor
        put_cell(w.grid(), w.get_or_create_sub_material(), 11, 10, 10, material_row("concrete"));
        w.grid().set_cell(12, 10, 10, material_row("concrete"));  // arm cell, 8 voxels
        for (int sx = 0; sx < kSubDim; ++sx)
            w.grid().mask(12, 10, 10).set(sub_bit(sx, 4, 4));
        put_cell(w.grid(), w.get_or_create_sub_material(), 13, 10, 10, material_row("concrete")); // blob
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
            put_cell(s.grid(), s.get_or_create_sub_material(), 125, y, z, material_row("concrete"));
    for (int x : {126, 127, 0, 1}) put_cell(s.grid(), s.get_or_create_sub_material(), x, 5, 5, material_row("concrete"));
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
            put_cell(w.grid(), w.get_or_create_sub_material(), 9, y, z, material_row("concrete"));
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
                    put_cell(w.grid(), w.get_or_create_sub_material(), c[0], c[1], c[2], material_row("concrete"));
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

static void test_support_law() {
    // Плита-«дом» (676 полных клеток > бюджет 512 узлов) — честная опора
    // на торе; над ней клетка с мостом-крошкой и висюком.
    static World w;
    for (int x = 20; x <= 45; ++x)
        for (int y = 20; y <= 45; ++y)
            put_cell(w.grid(), w.get_or_create_sub_material(), x, y, 39, material_row("concrete"));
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
        CellType* pg = matter_page(w.grid(), w.get_or_create_sub_material(), ci);
        pg[bB] = material_row("concrete");
        pg[bA] = material_row("parquet");
        w.grid().mask(cx, cy, cz).set(bB);
        w.grid().mask(cx, cy, cz).set(bA);
        CHECK(detach_judge_cells(w, &cell32, 1, scratch, res) == 0);
        CHECK(sub_material_at(w, cx, cy, cz, 4, 4, 1) == material_row("parquet"));
    }

    {
        CellType* pg = matter_page(w.grid(), w.get_or_create_sub_material(), ci);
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
        CellType* pg = matter_page(w.grid(), w.get_or_create_sub_material(), ci);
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
        CellType* pg = matter_page(wa.grid(), wa.get_or_create_sub_material(), aci);
        const int bit = sub_bit(3, 3, 0);
        pg[bit] = material_row("rubble");
        wa.grid().mask(ax, ay, az).set(bit);
        wa.grid().set_cell(ax, ay, az, material_row("concrete")); // тип-кэш непуст
        CHECK(!anchor_alive(wa, ax, ay, az, face));       // закон: мёртв
        pg[bit] = material_row("concrete");
        CHECK(anchor_alive(wa, ax, ay, az, face));
        // Бесстраничная клетка целиком из рыхлого: тип решает за всех.
        static World wb;
        put_cell(wb.grid(), wb.get_or_create_sub_material(), ax, ay, az, material_detach_product(material_row("concrete")));
        CHECK(!anchor_alive(wb, ax, ay, az, face));
    }
}

static void test_carve_shield_honesty() {
    static World w;
    put_cell(w.grid(), w.get_or_create_sub_material(), 70, 70, 70, material_row("concrete"));
    const std::size_t ci = macro_index(70, 70, 70);
    MaskGroup g;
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

static void test_judge_shield_is_ground() {
    static World w;
    // Отдельно стоящий столбик: 2 полные клетки = 2 узла < бюджета — без
    // щита судья честно объявляет его рыхлым.
    put_cell(w.grid(), w.get_or_create_sub_material(), 80, 80, 80, material_row("concrete"));
    put_cell(w.grid(), w.get_or_create_sub_material(), 80, 80, 81, material_row("concrete"));
    CarveScratch scratch;
    CarveResult res;
    const std::uint32_t cell32 =
        static_cast<std::uint32_t>(macro_index(80, 80, 80));
    MaskGroup g;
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

static void test_destruct_all() {
    test_carve_roll();
    test_carve_sphere();
    test_carve_endurance_at_atom();
    test_detach_face_alignment();
    test_support_law();
    test_carve_shield_honesty();
    test_judge_shield_is_ground();
}
