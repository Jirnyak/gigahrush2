#include <cstring>
#include <limits>

#include "game/equip.h"
#include "game/floor_gen.h"
#include "game/floor_spec.h"
#include "game/equip_light.h"
#include "game/light_bake.h"
#include "game/light_vis_bake.h"
#include "world/macro_grid.h"
#include "world/types.h"
#include "world/world.h"

namespace lightvis_test {

using giga::game::LightVisBake;
using giga::game::LightVisLamp;

constexpr std::uint32_t kSlots = 63; // = gpu::kGridCellSlots (лейаут клетки)

// Детерминированный LCG — тот же приём, что везде в тестах.
struct Rng {
    std::uint64_t s;
    std::uint32_t next() {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<std::uint32_t>(s >> 33);
    }
};

bool ray_clear(const World& w, vec3 from, vec3 to) {
    const MacroGrid& g = w.grid();
    // Ближайший образ цели — луч идёт кратчайшей дугой тора.
    to.x = from.x + wrap_delta_f(from.x, to.x, kWorldExtent);
    to.y = from.y + wrap_delta_f(from.y, to.y, kWorldExtent);
    to.z = from.z + wrap_delta_f(from.z, to.z, kWorldExtent);
    const vec3 rd{to.x - from.x, to.y - from.y, to.z - from.z};
    const float dist = std::sqrt(rd.x * rd.x + rd.y * rd.y + rd.z * rd.z);
    if (dist < 1e-6f) return true;
    const int lampC[3] = {
        wrap_macro(static_cast<int>(std::floor(from.x / kCellSize))),
        wrap_macro(static_cast<int>(std::floor(from.y / kCellSize))),
        wrap_macro(static_cast<int>(std::floor(from.z / kCellSize)))};
    const int steps = static_cast<int>(dist / 0.06f) + 1;
    for (int i = 1; i <= steps; ++i) {
        const float t = static_cast<float>(i) / steps;
        const float px = from.x + rd.x * t, py = from.y + rd.y * t,
                    pz = from.z + rd.z * t;
        const int cx = wrap_macro(static_cast<int>(std::floor(px / kCellSize)));
        const int cy = wrap_macro(static_cast<int>(std::floor(py / kCellSize)));
        const int cz = wrap_macro(static_cast<int>(std::floor(pz / kCellSize)));
        if (cx == lampC[0] && cy == lampC[1] && cz == lampC[2]) continue;
        const std::size_t ci = macro_index(cx, cy, cz);
        const SubMask& m = g.masks()[ci];
        if (m.empty()) continue;
        if (material_emits_light(g.types()[ci])) continue;
        if (m.full()) return false;
        auto sub = [](float v) {
            const float local =
                v - std::floor(v / kCellSize) * kCellSize;
            int s = static_cast<int>(local / 0.25f);
            return s < 0 ? 0 : (s > 7 ? 7 : s);
        };
        if (m.test(sub_bit(sub(px), sub(py), sub(pz)))) return false;
    }
    return true;
}

bool lamp_accounted(const LightVisBake& b, const LightVisLamp* lamps,
                    std::size_t cell, std::uint32_t lamp) {
    const std::uint32_t* row = b.cells.data() + cell * (1 + b.slots);
    const std::uint32_t n = row[0];
    for (std::uint32_t k = 0; k < n; ++k)
        if ((row[1 + k] & giga::game::kLampIdMask) == lamp) return true;
    if (n < b.slots) return false; // места было — потеря света, дефект
    // Список полон: вытеснение законно, только если ВСЕ хранимые вкладнее.
    const int cx = static_cast<int>(cell % giga::game::kLightVisDim);
    const int cy = static_cast<int>((cell / giga::game::kLightVisDim) %
                                    giga::game::kLightVisDim);
    const int cz = static_cast<int>(
        cell / (giga::game::kLightVisDim * giga::game::kLightVisDim));
    const float cand = giga::game::light_cell_score(
        lamps[lamp].pos, lamps[lamp].radiusM, cx, cy, cz);
    for (std::uint32_t k = 0; k < n; ++k) {
        const std::uint32_t raw = row[1 + k];
        const LightVisLamp& s = lamps[raw & giga::game::kLampIdMask];
        const float stored =
            giga::game::light_cell_score(s.pos, s.radiusM, cx, cy, cz) +
            ((raw & giga::game::kLampDilatedBit) != 0 ? 1.0f : 0.0f);
        if (stored > cand + 1.0f) return false;
    }
    return true;
}

// Оракул: число потерянных пар (лампа доходит прямым лучом, а в списке её
// нет). Возвращает счёт — прямая полярность ждёт 0, обратная — > 0.
std::uint32_t oracle_lost_pairs(const World& w, const LightVisBake& b,
                                const std::vector<LightVisLamp>& lamps,
                                std::uint32_t& outTested) {
    Rng rng{0xC0FFEEull};
    std::uint32_t lost = 0, tested = 0;
    for (std::uint32_t li = 0; li < lamps.size(); ++li) {
        const LightVisLamp& L = lamps[li];
        // Выборка клеток светосетки в радиусе: бокс + дистанционный тест.
        const int lc[3] = {
            static_cast<int>(std::floor(L.pos.x / giga::game::kLightVisCellM)),
            static_cast<int>(std::floor(L.pos.y / giga::game::kLightVisCellM)),
            static_cast<int>(std::floor(L.pos.z / giga::game::kLightVisCellM))};
        const int br = static_cast<int>(
            std::ceil(L.radiusM / giga::game::kLightVisCellM)) + 1;
        // 320 проб на лампу: субвоксельная правда пропускает ~10% пар (в 9
        // раз меньше макро-предиката), выборка обязана остаться настоящей.
        for (int k = 0; k < 320; ++k) {
            const int dx = static_cast<int>(rng.next() % (2 * br + 1)) - br;
            const int dy = static_cast<int>(rng.next() % (2 * br + 1)) - br;
            const int dz = static_cast<int>(rng.next() % (2 * br + 1)) - br;
            const int cx = lc[0] + dx, cy = lc[1] + dy, cz = lc[2] + dz;
            if (giga::game::light_cell_score(L.pos, L.radiusM, cx, cy, cz) >
                1.0f)
                continue; // вне досягаемости — шейдер бы тоже не биннил
            const float m = giga::game::kLightVisCellM;
            const vec3 base{cx * m, cy * m, cz * m};
            const vec3 pts[5] = {
                {base.x + 0.5f * m, base.y + 0.5f * m, base.z + 0.5f * m},
                {base.x + 0.25f * m, base.y + 0.25f * m, base.z + 0.75f * m},
                {base.x + 0.75f * m, base.y + 0.25f * m, base.z + 0.25f * m},
                {base.x + 0.25f * m, base.y + 0.75f * m, base.z + 0.25f * m},
                {base.x + 0.75f * m, base.y + 0.75f * m, base.z + 0.75f * m}};
            bool reaches = false;
            for (const vec3& p : pts) {
                if (wrap_dist2(L.pos, p, kWorldExtent) >
                    L.radiusM * L.radiusM)
                    continue;
                if (ray_clear(w, L.pos, p)) {
                    reaches = true;
                    break;
                }
            }
            if (!reaches) continue;
            ++tested;
            if (!lamp_accounted(
                    b, lamps.data(),
                    giga::game::light_vis_index(cx, cy, cz), li))
                ++lost;
        }
    }
    outTested = tested;
    return lost;
}

// Реальный этаж + детерминированные лампы в воздушных клетках.
void make_floor_and_lamps(World& w, std::vector<LightVisLamp>& lamps) {
    generate_floor(w, 0, floor_spec(FloorKind::Padic), 1337u);
    Rng rng{0xBADA55ull};
    const MacroGrid& g = w.grid();
    while (lamps.size() < 24) {
        const int x = static_cast<int>(rng.next() & (kMacroDim - 1));
        const int y = static_cast<int>(rng.next() & (kMacroDim - 1));
        const int z = static_cast<int>(rng.next() & (kMacroDim - 1));
        if (!g.masks()[macro_index(x, y, z)].empty()) continue; // воздух
        lamps.push_back(LightVisLamp{
            vec3{(x + 0.5f) * kCellSize, (y + 0.5f) * kCellSize,
                 (z + 0.5f) * kCellSize},
            12.0f});
    }
}

void solidity_law() {
    World w;
    MacroGrid& g = w.grid();
    const CellType rock = 3; // любой неэмиссивный тип
    const vec3 from{10.1f, 10.125f, 10.125f};
    const vec3 to{22.1f, 10.125f, 10.125f};
    CHECK(giga::game::light_ray_passes(g, from, to)); // пусто — свет идёт
    g.fill_cell(8, 5, 5, rock);
    CHECK(!giga::game::light_ray_passes(g, from, to)); // полная — блок
    // Щель в один субвоксельный ряд по линии луча: клетка 504/512 всё ещё
    // почти полная, но реальная щель ОБЯЗАНА пропускать свет.
    for (int sx = 0; sx < 8; ++sx) g.mask(8, 5, 5).clear(sub_bit(sx, 0, 0));
    CHECK(giga::game::light_ray_passes(g, from, to));
    // Полный неон (материал светит) — эмиттер не окклюдер своего света.
    // ИМЯ, А НЕ ЧИСЛО — см. разбор в suite_console.inl у `sphere`.
    const CellType neon = material_row("neon_tube");
    CHECK(material_emits_light(neon)); // предпосылка закона, не вера
    g.fill_cell(8, 5, 5, neon);
    CHECK(giga::game::light_ray_passes(g, from, to));
    const CellType glass = material_row("glass");
    CHECK(!material_emits_light(glass)); // предпосылка: не эмиттер
    CHECK(material_passes_light(glass)); // но прозрачен — из колонки
    g.fill_cell(8, 5, 5, glass);
    CHECK(giga::game::light_ray_passes(g, from, to));
    // Клетка самой лампы проходима принудительно: замурованная в своём якоре
    // лампа светит наружу, а не гаснет в нулевом сантиметре пути.
    g.clear_cell(8, 5, 5);
    g.fill_cell(5, 5, 5, rock); // клетка from
    CHECK(giga::game::light_ray_passes(g, from, to));
}

void pin_and_oracle_on_a_real_floor() {
    World w;
    std::vector<LightVisLamp> lamps;
    make_floor_and_lamps(w, lamps);

    LightVisBake a, b;
    giga::game::bake_light_visibility(w.grid(), lamps.data(), lamps.size(),
                                      kSlots, a, /*threads=*/1);
    giga::game::bake_light_visibility(w.grid(), lamps.data(), lamps.size(),
                                      kSlots, b, /*threads=*/2);
    CHECK(a.cells.size() == b.cells.size());
    CHECK(std::memcmp(a.cells.data(), b.cells.data(),
                      a.cells.size() * sizeof(std::uint32_t)) == 0);
    CHECK(giga::game::light_vis_fnv(a) == giga::game::light_vis_fnv(b));
    CHECK(a.litCells > 0); // бейк не пустой — иначе пин пинил бы нули
    std::printf("[lightvis-pin] suite floor0 fnv=%016llx lit=%u max=%u\n",
                static_cast<unsigned long long>(giga::game::light_vis_fnv(a)),
                a.litCells, a.maxPerCell);

    std::uint32_t tested = 0;
    const std::uint32_t lost = oracle_lost_pairs(w, a, lamps, tested);
    CHECK(tested > 150); // выборка настоящая, не вырожденная
    CHECK(lost == 0);
}

void oracle_reverse_polarity_constructed() {
    World w;
    MacroGrid& g = w.grid();
    const CellType rock = 3;
    for (int z = 0; z < kMacroDim; ++z)
        for (int y = 0; y < kMacroDim; ++y) {
            g.fill_cell(8, y, z, rock);
            g.fill_cell(9, y, z, rock);
        }

    const std::vector<LightVisLamp> lamps{
        {vec3{10.1f, 9.7f, 9.7f}, 16.0f}}; // клетка (5,4,4)
    // Цель — клетка светосетки (6,2,2), центр (26,10,10): ~15.9 м < R=16,
    // score по AABB ≈ 0.76.
    const int tcx = 6, tcy = 2, tcz = 2;
    const std::size_t targetCell = giga::game::light_vis_index(tcx, tcy, tcz);
    const vec3 centre{26.0f, 10.0f, 10.0f};
    for (int wx = 8; wx <= 9; ++wx)
        for (int sx = 0; sx < 8; ++sx)
            for (int sy = 6; sy < 8; ++sy)
                for (int sz = 6; sz < 8; ++sz)
                    g.mask(wx, 4, 4).clear(sub_bit(sx, sy, sz));

    CHECK(ray_clear(w, lamps[0].pos, centre)); // референс: свет сквозь щель
    LightVisBake real;
    giga::game::bake_light_visibility(g, lamps.data(), lamps.size(), kSlots,
                                      real, /*threads=*/2);
    CHECK(lamp_accounted(real, lamps.data(), targetCell, 0)); // бейк честен

    const auto raw_id_at = [&](const LightVisBake& b, int cx, int cy, int cz,
                               bool* found) -> std::uint32_t {
        const std::size_t cell = giga::game::light_vis_index(cx, cy, cz);
        const std::uint32_t* row = b.cells.data() + cell * (1 + kSlots);
        for (std::uint32_t k = 0; k < row[0]; ++k)
            if ((row[1 + k] & giga::game::kLampIdMask) == 0u) {
                *found = true;
                return row[1 + k];
            }
        *found = false;
        return 0;
    };
    {
        bool found = false;
        const std::uint32_t raw = raw_id_at(real, 5, 2, 2, &found);
        CHECK(found);
        CHECK((raw & giga::game::kLampDilatedBit) == 0); // прямой луч — чист
    }

    // МУТАЦИЯ: щель замурована монолитом.
    g.fill_cell(8, 4, 4, rock);
    g.fill_cell(9, 4, 4, rock);
    LightVisBake bad;
    giga::game::bake_light_visibility(g, lamps.data(), lamps.size(), kSlots,
                                      bad, /*threads=*/2);
    // Референс по настоящей (не замурованной) сетке видел свет, мутант
    // потерял лампу — оракул поймал бы это как lost > 0.
    CHECK(!lamp_accounted(bad, lamps.data(), targetCell, 0));
    {
        bool found = false;
        const std::uint32_t raw = raw_id_at(bad, 5, 2, 2, &found);
        CHECK(found); // дилатация страхует: лампа в списке — свет не потерян
        CHECK((raw & giga::game::kLampDilatedBit) != 0); // но помечена
    }
}

void carve_expands_same_call() {
    World w;
    std::vector<LightVisLamp> lamps;
    make_floor_and_lamps(w, lamps);
    LightVisBake baked;
    giga::game::bake_light_visibility(w.grid(), lamps.data(), lamps.size(),
                                      kSlots, baked, /*threads=*/2);

    // Найти пару (лампа, клетка): в радиусе, но НЕ в списке — за стеной.
    int lampId = -1;
    std::size_t targetCell = 0;
    int tcx = 0, tcy = 0, tcz = 0;
    for (std::uint32_t li = 0; li < lamps.size() && lampId < 0; ++li) {
        const LightVisLamp& L = lamps[li];
        const int lc[3] = {
            static_cast<int>(std::floor(L.pos.x / giga::game::kLightVisCellM)),
            static_cast<int>(std::floor(L.pos.y / giga::game::kLightVisCellM)),
            static_cast<int>(std::floor(L.pos.z / giga::game::kLightVisCellM))};
        const int br =
            static_cast<int>(std::ceil(L.radiusM / giga::game::kLightVisCellM));
        for (int dz = -br; dz <= br && lampId < 0; ++dz)
            for (int dy = -br; dy <= br && lampId < 0; ++dy)
                for (int dx = -br; dx <= br && lampId < 0; ++dx) {
                    const int cx = lc[0] + dx, cy = lc[1] + dy,
                              cz = lc[2] + dz;
                    if (giga::game::light_cell_score(L.pos, L.radiusM, cx, cy,
                                                     cz) > 0.9f)
                        continue;
                    const std::size_t cell =
                        giga::game::light_vis_index(cx, cy, cz);
                    const std::uint32_t* row =
                        baked.cells.data() + cell * (1 + kSlots);
                    bool present = false;
                    for (std::uint32_t k = 0; k < row[0]; ++k)
                        if ((row[1 + k] & giga::game::kLampIdMask) == li)
                            present = true;
                    if (present || row[0] >= kSlots) continue;
                    lampId = static_cast<int>(li);
                    targetCell = cell;
                    tcx = cx; tcy = cy; tcz = cz;
                }
    }
    CHECK(lampId >= 0); // на настоящем этаже перекрытая пара обязана найтись

    const LightVisLamp& L = lamps[static_cast<std::uint32_t>(lampId)];
    const float m4 = giga::game::kLightVisCellM;
    vec3 to{(tcx + 0.5f) * m4, (tcy + 0.5f) * m4, (tcz + 0.5f) * m4};
    to.x = L.pos.x + wrap_delta_f(L.pos.x, to.x, kWorldExtent);
    to.y = L.pos.y + wrap_delta_f(L.pos.y, to.y, kWorldExtent);
    to.z = L.pos.z + wrap_delta_f(L.pos.z, to.z, kWorldExtent);
    std::vector<std::uint32_t> dirty;
    {
        const float steps = 64.0f;
        for (int i = 0; i <= static_cast<int>(steps); ++i) {
            const float t = static_cast<float>(i) / steps;
            const int bx = static_cast<int>(std::floor(
                (L.pos.x + (to.x - L.pos.x) * t) / kCellSize));
            const int by = static_cast<int>(std::floor(
                (L.pos.y + (to.y - L.pos.y) * t) / kCellSize));
            const int bz = static_cast<int>(std::floor(
                (L.pos.z + (to.z - L.pos.z) * t) / kCellSize));
            for (int dz = -1; dz <= 1; ++dz)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int cx = wrap_macro(bx + dx);
                        const int cy = wrap_macro(by + dy);
                        const int cz = wrap_macro(bz + dz);
                        const std::size_t ci = macro_index(cx, cy, cz);
                        if (w.grid().masks()[ci].empty()) continue;
                        w.grid().clear_cell(cx, cy, cz);
                        dirty.push_back(static_cast<std::uint32_t>(ci));
                    }
        }
    }
    CHECK(!dirty.empty()); // стена была настоящей

    LightVisBake after;
    giga::game::bake_light_visibility(w.grid(), lamps.data(), lamps.size(),
                                      kSlots, after, /*threads=*/2);
    const std::uint32_t* row =
        after.cells.data() + targetCell * (1 + kSlots);
    bool present = false;
    for (std::uint32_t k = 0; k < row[0]; ++k)
        if ((row[1 + k] & giga::game::kLampIdMask) ==
            static_cast<std::uint32_t>(lampId))
            present = true;
    CHECK(present); // дыра пробита — ребейк обязан увидеть лампу в клетке
}

void delta_lamp_patch() {
    World w;
    std::vector<LightVisLamp> lamps;
    make_floor_and_lamps(w, lamps);
    LightVisBake baked;
    giga::game::bake_light_visibility(w.grid(), lamps.data(), lamps.size(),
                                      kSlots, baked, /*threads=*/2);

    // Перекрытая пара (лампа, клетка) — тот же поиск, что в
    // carve_expands_same_call: в радиусе, но не в списке — за стеной.
    int lampId = -1;
    std::size_t targetCell = 0;
    int tcx = 0, tcy = 0, tcz = 0;
    for (std::uint32_t li = 0; li < lamps.size() && lampId < 0; ++li) {
        const LightVisLamp& L = lamps[li];
        const int lc[3] = {
            static_cast<int>(std::floor(L.pos.x / giga::game::kLightVisCellM)),
            static_cast<int>(std::floor(L.pos.y / giga::game::kLightVisCellM)),
            static_cast<int>(std::floor(L.pos.z / giga::game::kLightVisCellM))};
        const int br =
            static_cast<int>(std::ceil(L.radiusM / giga::game::kLightVisCellM));
        for (int dz = -br; dz <= br && lampId < 0; ++dz)
            for (int dy = -br; dy <= br && lampId < 0; ++dy)
                for (int dx = -br; dx <= br && lampId < 0; ++dx) {
                    const int cx = lc[0] + dx, cy = lc[1] + dy,
                              cz = lc[2] + dz;
                    if (giga::game::light_cell_score(L.pos, L.radiusM, cx, cy,
                                                     cz) > 0.9f)
                        continue;
                    const std::size_t cell =
                        giga::game::light_vis_index(cx, cy, cz);
                    const std::uint32_t* row =
                        baked.cells.data() + cell * (1 + kSlots);
                    bool present = false;
                    for (std::uint32_t k = 0; k < row[0]; ++k)
                        if ((row[1 + k] & giga::game::kLampIdMask) == li)
                            present = true;
                    if (present || row[0] >= kSlots) continue;
                    lampId = static_cast<int>(li);
                    targetCell = cell;
                    tcx = cx; tcy = cy; tcz = cz;
                }
    }
    CHECK(lampId >= 0);

    // Карв: толстый тоннель лампа -> клетка (копия механики соседнего теста).
    const LightVisLamp& L = lamps[static_cast<std::uint32_t>(lampId)];
    const float m4 = giga::game::kLightVisCellM;
    vec3 to{(tcx + 0.5f) * m4, (tcy + 0.5f) * m4, (tcz + 0.5f) * m4};
    to.x = L.pos.x + wrap_delta_f(L.pos.x, to.x, kWorldExtent);
    to.y = L.pos.y + wrap_delta_f(L.pos.y, to.y, kWorldExtent);
    to.z = L.pos.z + wrap_delta_f(L.pos.z, to.z, kWorldExtent);
    std::vector<std::uint32_t> dirty;
    {
        const float steps = 64.0f;
        for (int i = 0; i <= static_cast<int>(steps); ++i) {
            const float t = static_cast<float>(i) / steps;
            const int bx = static_cast<int>(std::floor(
                (L.pos.x + (to.x - L.pos.x) * t) / kCellSize));
            const int by = static_cast<int>(std::floor(
                (L.pos.y + (to.y - L.pos.y) * t) / kCellSize));
            const int bz = static_cast<int>(std::floor(
                (L.pos.z + (to.z - L.pos.z) * t) / kCellSize));
            for (int dz = -1; dz <= 1; ++dz)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int cx = wrap_macro(bx + dx);
                        const int cy = wrap_macro(by + dy);
                        const int cz = wrap_macro(bz + dz);
                        const std::size_t ci = macro_index(cx, cy, cz);
                        if (w.grid().masks()[ci].empty()) continue;
                        w.grid().clear_cell(cx, cy, cz);
                        dirty.push_back(static_cast<std::uint32_t>(ci));
                    }
        }
    }
    CHECK(!dirty.empty());

    // Патч: затронутые лампы найдены, наша — среди них.
    giga::game::LightVisPatch patch;
    giga::game::bake_light_visibility_patch(w.grid(), lamps.data(),
                                            lamps.size(), dirty.data(),
                                            dirty.size(), patch,
                                            /*threads=*/2);
    CHECK(patch.affectedLamps >= 1);
    bool ourLampHitsTarget = false;
    for (const auto& h : patch.hits)
        if ((h.lamp & giga::game::kLampIdMask) ==
                static_cast<std::uint32_t>(lampId) &&
            h.cell == targetCell)
            ourLampHitsTarget = true;
    CHECK(ourLampHitsTarget); // лучи патча увидели тоннель

    // Бит-идентичность от потоков — тот же контракт, что у полного бейка.
    {
        giga::game::LightVisPatch p1, p3;
        giga::game::bake_light_visibility_patch(w.grid(), lamps.data(),
                                                lamps.size(), dirty.data(),
                                                dirty.size(), p1, 1);
        giga::game::bake_light_visibility_patch(w.grid(), lamps.data(),
                                                lamps.size(), dirty.data(),
                                                dirty.size(), p3, 3);
        CHECK(p1.hits.size() == patch.hits.size());
        CHECK(p3.hits.size() == patch.hits.size());
        bool same = true;
        for (std::size_t i = 0; i < patch.hits.size() && same; ++i)
            same = p1.hits[i].cell == patch.hits[i].cell &&
                   p1.hits[i].lamp == patch.hits[i].lamp &&
                   p3.hits[i].cell == patch.hits[i].cell &&
                   p3.hits[i].lamp == patch.hits[i].lamp;
        CHECK(same);
    }

    // Слияние: старый список клетки цел (только добавки), лампа появилась,
    // клетка — в списке изменённых.
    std::vector<std::uint32_t> oldRow;
    {
        const std::uint32_t* row =
            baked.cells.data() + targetCell * (1 + kSlots);
        oldRow.assign(row + 1, row + 1 + row[0]);
    }
    std::vector<std::uint32_t> changed;
    const std::size_t nChanged = giga::game::light_vis_apply_patch(
        baked, patch, lamps.data(), lamps.size(), &changed);
    CHECK(nChanged > 0);
    CHECK(std::find(changed.begin(), changed.end(),
                    static_cast<std::uint32_t>(targetCell)) != changed.end());
    const std::uint32_t* row = baked.cells.data() + targetCell * (1 + kSlots);
    bool present = false;
    for (std::uint32_t k = 0; k < row[0]; ++k)
        if ((row[1 + k] & giga::game::kLampIdMask) ==
            static_cast<std::uint32_t>(lampId))
            present = true;
    CHECK(present); // свет пришёл через дыру ЧАСТИЧНЫМ допеканием
    for (std::uint32_t oldId : oldRow) {
        bool kept = false;
        for (std::uint32_t k = 0; k < row[0]; ++k)
            if ((row[1 + k] & giga::game::kLampIdMask) ==
                (oldId & giga::game::kLampIdMask))
                kept = true;
        CHECK(kept); // не потерять свет: добавки не вытеснили старое
    }
}

void cache_roundtrip_key_and_corruption() {
    World w;
    std::vector<LightVisLamp> lamps;
    make_floor_and_lamps(w, lamps);

    LightVisBake baked;
    giga::game::bake_light_visibility(w.grid(), lamps.data(), lamps.size(),
                                      kSlots, baked, /*threads=*/2);
    CHECK(baked.valid());
    CHECK(baked.litCells > 0u);
    CHECK(baked.lampCount == static_cast<std::uint32_t>(lamps.size()));

    const std::uint64_t key = giga::game::light_vis_cache_key(
        w.grid(), lamps.data(), lamps.size(), kSlots);
    std::vector<std::uint8_t> blob;
    giga::game::light_vis_cache_encode(baked, key, blob);
    CHECK(blob.size() > 64u);

    // Round-trip into a pre-dirtied destination to prove every field is
    // restored from the encoded .lvc payload.
    LightVisBake decoded;
    decoded.slots = 999u;
    decoded.lampCount = 999u;
    decoded.rMaxM = -1.0f;
    decoded.litCells = 999u;
    decoded.overflowCells = 999u;
    decoded.maxPerCell = 999u;
    decoded.meanPerCell = -1.0f;
    decoded.packedMeanPerCell = -1.0f;
    decoded.bakeMs = 42.0f;
    decoded.cells.assign(16u, 0xDEADBEEFu);

    CHECK(giga::game::light_vis_cache_decode(blob.data(), blob.size(), key,
                                             decoded));
    CHECK(decoded.cells.size() == baked.cells.size());
    CHECK(std::memcmp(decoded.cells.data(), baked.cells.data(),
                      baked.cells.size() * sizeof(std::uint32_t)) == 0);
    CHECK(giga::game::light_vis_fnv(decoded) ==
          giga::game::light_vis_fnv(baked));
    CHECK(decoded.slots == baked.slots);
    CHECK(decoded.lampCount == baked.lampCount);
    CHECK(decoded.rMaxM == baked.rMaxM);
    CHECK(decoded.litCells == baked.litCells);
    CHECK(decoded.overflowCells == baked.overflowCells);
    CHECK(decoded.maxPerCell == baked.maxPerCell);
    CHECK(decoded.meanPerCell == baked.meanPerCell);
    CHECK(decoded.packedMeanPerCell == baked.packedMeanPerCell);
    CHECK(decoded.bakeMs == 0.0f);

    CHECK(giga::game::light_vis_cache_key(w.grid(), lamps.data(),
                                          lamps.size(), kSlots) == key);
    {
        MacroGrid& mg = w.grid();
        const std::uint64_t prevWord = mg.mask(1, 1, 1).words[0];
        mg.mask(1, 1, 1).words[0] = prevWord ^ 1ull;
        const std::uint64_t kSub = giga::game::light_vis_cache_key(
            mg, lamps.data(), lamps.size(), kSlots);
        mg.mask(1, 1, 1).words[0] = prevWord;
        CHECK(kSub != key);
    }
    {
        MacroGrid& mg = w.grid();
        const CellType prevType = mg.cell(1, 1, 1);
        const CellType altType =
            prevType == kCellAir ? CellType{1} : kCellAir;
        mg.set_cell(1, 1, 1, altType);
        const std::uint64_t kType = giga::game::light_vis_cache_key(
            mg, lamps.data(), lamps.size(), kSlots);
        mg.set_cell(1, 1, 1, prevType);
        CHECK(kType != key);
    }
    {
        auto lampsPos = lamps;
        lampsPos[0].pos.x += 0.25f;
        CHECK(giga::game::light_vis_cache_key(w.grid(), lampsPos.data(),
                                              lampsPos.size(), kSlots) != key);
    }
    {
        auto lampsRad = lamps;
        lampsRad[0].radiusM += 0.5f;
        CHECK(giga::game::light_vis_cache_key(w.grid(), lampsRad.data(),
                                              lampsRad.size(), kSlots) != key);
    }
    CHECK(giga::game::light_vis_cache_key(w.grid(), lamps.data(),
                                          lamps.size(), kSlots - 1u) != key);
    CHECK(giga::game::light_vis_cache_key(w.grid(), lamps.data(),
                                          lamps.size() - 1u, kSlots) != key);

    LightVisBake reject;
    reject.slots = 77u;
    CHECK(!giga::game::light_vis_cache_decode(blob.data(), 0u, key, reject));
    CHECK(!giga::game::light_vis_cache_decode(blob.data(), 16u, key, reject));
    CHECK(!giga::game::light_vis_cache_decode(blob.data(), blob.size() - 1u,
                                              key, reject));
    {
        auto badMagic = blob;
        badMagic[0] ^= 0x01u;
        CHECK(!giga::game::light_vis_cache_decode(
            badMagic.data(), badMagic.size(), key, reject));
    }
    CHECK(!giga::game::light_vis_cache_decode(blob.data(), blob.size(),
                                              key ^ 1ull, reject));
    {
        auto badKey = blob;
        badKey[4] ^= 0x01u;
        CHECK(!giga::game::light_vis_cache_decode(
            badKey.data(), badKey.size(), key, reject));
    }
    {
        auto badHdrPayload = blob;
        badHdrPayload[20] ^= 0x01u;
        CHECK(!giga::game::light_vis_cache_decode(
            badHdrPayload.data(), badHdrPayload.size(), key, reject));
    }
    {
        auto badTailPayload = blob;
        badTailPayload.back() ^= 0x01u;
        CHECK(!giga::game::light_vis_cache_decode(
            badTailPayload.data(), badTailPayload.size(), key, reject));
    }
    {
        auto extraByte = blob;
        extraByte.push_back(0x5Au);
        CHECK(!giga::game::light_vis_cache_decode(
            extraByte.data(), extraByte.size(), key, reject));
    }
    CHECK(reject.slots == 77u);
}

void light_ray_and_vis_hardening() {
    World w;
    MacroGrid& g = w.grid();
    for (int x = 6; x <= 11; ++x) g.fill_cell(x, 5, 5, material_row("glass"));
    g.fill_cell(12, 5, 5, material_row("concrete"));
    CHECK(giga::game::light_ray_passes(g, vec3{10.5f, 10.5f, 10.5f},
                                       vec3{23.5f, 10.5f, 10.5f}));
    CHECK(!giga::game::light_ray_passes(g, vec3{10.5f, 10.5f, 10.5f},
                                        vec3{26.5f, 10.5f, 10.5f}));

    g.fill_cell(0, 10, 10, material_row("concrete"));
    for (int sx = 0; sx < kSubDim; ++sx)
        g.mask(0, 10, 10).clear(sub_bit(sx, 3, 3));
    CHECK(giga::game::light_ray_passes(g, vec3{255.0f, 20.875f, 20.875f},
                                       vec3{259.0f, 20.875f, 20.875f}));
    g.fill_cell(0, 10, 10, material_row("concrete"));
    CHECK(!giga::game::light_ray_passes(g, vec3{255.0f, 20.875f, 20.875f},
                                        vec3{259.0f, 20.875f, 20.875f}));

    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    CHECK(!giga::game::light_ray_passes(g, vec3{qnan, 1.0f, 1.0f},
                                        vec3{5.0f, 1.0f, 1.0f}));
    CHECK(giga::game::light_cell_score(vec3{qnan, 0.0f, 0.0f}, 10.0f, 0, 0, 0) >
          1.0f);
    CHECK(giga::game::light_cell_score(vec3{10.0f, 10.0f, 10.0f}, inf, 0, 0, 0) >
          1.0f);
    CHECK(giga::game::lamp_light_at(
              LightVisLamp{vec3{10.0f, 10.0f, 10.0f}, 10.0f}, -5.0f,
              vec3{11.0f, 10.0f, 10.0f}) == 0.0f);
    CHECK(giga::game::hand_lamp_light_at(
              giga::game::HandLamp{vec3{10.0f, 10.0f, 10.0f},
                                   vec3{qnan, 0.0f, 0.0f},
                                   vec3{1.0f, 1.0f, 1.0f}, 10.0f, 2.0f, 0.8f,
                                   0u},
              vec3{12.0f, 10.0f, 10.0f}) == 0.0f);

    World empty;
    const LightVisLamp hugeLamp{vec3{2.0f, 2.0f, 2.0f}, 140.0f};
    LightVisBake hugeBake;
    giga::game::bake_light_visibility(empty.grid(), &hugeLamp, 1u, 4u, hugeBake,
                                      2);
    CHECK(hugeBake.valid() && hugeBake.maxPerCell == 1u);

    const LightVisLamp stacked[4] = {
        {vec3{10.0f, 10.0f, 10.0f}, 12.0f},
        {vec3{10.2f, 10.0f, 10.0f}, 12.0f},
        {vec3{10.4f, 10.0f, 10.0f}, 12.0f},
        {vec3{10.6f, 10.0f, 10.0f}, 12.0f},
    };
    LightVisBake overBake;
    giga::game::bake_light_visibility(empty.grid(), stacked, 4u, 2u, overBake,
                                      2);
    const std::size_t baseCell = giga::game::light_vis_index(2, 2, 2);
    CHECK(overBake.overflowCells > 0u && overBake.maxPerCell == 4u &&
          overBake.cells[baseCell * 3u] == 2u);

    std::atomic<bool> cancelNow{true};
    overBake.meanPerCell = 9.0f;
    giga::game::bake_light_visibility(empty.grid(), stacked, 4u, 2u, overBake,
                                      2, &cancelNow);
    CHECK(!overBake.valid() && overBake.litCells == 0u &&
          overBake.meanPerCell == 0.0f);
}

void light_bake_seam_and_hardening() {
    World seamW;
    seamW.grid().fill_cell(126, 8, 8, material_row("neon_tube"));
    seamW.grid().fill_cell(127, 8, 8, material_row("neon_tube"));
    seamW.grid().fill_cell(0, 8, 8, material_row("neon_tube"));
    giga::game::EmitterField seamF;
    giga::game::EmitterClusters seamC;
    giga::game::rebuild_emitter_field(seamW, seamF);
    const auto seamL = giga::game::bake_material_lights(seamW, seamF, seamC);
    CHECK(seamL.size() == 1u && seamL[0].pos.x >= 0.0f &&
          seamL[0].pos.x < kWorldExtent &&
          std::fabs(seamL[0].pos.x - 255.0f) < 1e-3f);

    World ghostW;
    ghostW.grid().mask(10, 10, 10).set(sub_bit(2, 2, 2));
    set_sub_material(ghostW, 10, 10, 10, 2, 2, 2, material_row("neon_tube"));
    ghostW.grid().mask(10, 10, 10).clear(sub_bit(2, 2, 2));
    giga::game::EmitterField ghostF;
    giga::game::rebuild_emitter_field(ghostW, ghostF);
    CHECK(ghostF.cells.empty());
    CHECK(!giga::game::patch_emitter_field(ghostW, ghostF, nullptr, 4u));

    World multiW;
    for (int i = 0; i < 3; ++i) multiW.grid().fill_cell(10 + i, 5, 5, material_row("neon_tube"));
    for (int i = 0; i < 3; ++i) multiW.grid().fill_cell(30 + i, 5, 5, material_row("neon_tube"));
    multiW.grid().fill_cell(50, 5, 5, material_row("neon_tube"));
    giga::game::EmitterField multiF;
    giga::game::EmitterClusters multiC;
    giga::game::rebuild_emitter_field(multiW, multiF);
    const auto b1 = giga::game::bake_material_lights(multiW, multiF, multiC);
    std::uint32_t id0 = 0xFFFFFFFFu, id1 = 0xFFFFFFFFu, id2 = 0xFFFFFFFFu;
    for (const auto& l : b1) {
        if (l.pos.x < 40.0f) id0 = l.id;
        else if (l.pos.x < 80.0f) id1 = l.id;
        else id2 = l.id;
    }
    multiW.grid().clear_cell(12, 5, 5);
    multiW.grid().clear_cell(31, 5, 5);
    const std::uint32_t dCells[2] = {
        static_cast<std::uint32_t>(macro_index(12, 5, 5)),
        static_cast<std::uint32_t>(macro_index(31, 5, 5))};
    (void)giga::game::patch_emitter_field(multiW, multiF, dCells, 2u);
    const auto b2 = giga::game::bake_material_lights(multiW, multiF, multiC);
    bool kept0 = false, kept1 = false, kept2 = false, splitFresh = false;
    for (const auto& l : b2) {
        if (l.id == id0) kept0 = true;
        else if (l.id == id1) kept1 = true;
        else if (l.id == id2) kept2 = true;
        else splitFresh = true;
    }
    CHECK(b2.size() == 4u && kept0 && kept1 && kept2 && splitFresh);

    World mobW;
    mobW.grid().set_cell(15, 15, 15, material_row("fire"));
    giga::game::MobileEmitterField mobF;
    giga::game::rebuild_mobile_emitter_field(mobW, mobF);
    std::vector<giga::game::BakedLight> mobOut;
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    giga::game::collect_mobile_emitter_lights(mobF, vec3{qnan, 30.0f, 30.0f},
                                              20.0f, mobOut);
    CHECK(mobOut.empty());
    giga::game::collect_mobile_emitter_lights(mobF, vec3{31.0f, 31.0f, 31.0f},
                                              20.0f, mobOut);
    CHECK(mobOut.size() == 1u && std::isfinite(mobOut[0].intensity) &&
          mobOut[0].intensity > 0.0f);
}

void hand_light_six_axis_battery_and_nan() {
    const giga::game::ItemId uvItem =
        giga::game::item_by_string("uv_spotlight");
    Registry reg;
    giga::game::NpcPool pool;
    pool.init();
    const giga::game::NpcId nid = pool.spawn();
    giga::game::Inventory& inv = pool.inventory(nid);
    inv.slots[0] = giga::game::ItemSlot{uvItem, 1u};
    const Entity e = reg.create();
    reg.emplace<Transform>(e, Transform{vec3{20.0f, 20.0f, 20.0f}, 0});
    reg.emplace<AABB>(e, AABB{vec3{0.3f, 0.3f, 0.85f}});
    reg.emplace<giga::game::NpcRef>(
        e, giga::game::NpcRef{nid, pool.generation(nid)});
    giga::game::Equipped eq;
    (void)giga::game::equip_hand(inv, eq, 0u, true);
    reg.emplace<giga::game::Equipped>(e, eq);
    reg.emplace<giga::game::BodyPlan>(e);
    LevelStack poseStack;
    (void)poseStack.push_layer();
    (void)giga::game::body_parts_step(reg, pool, poseStack, 0, 0);

    const GravityRegime regimes[6] = {
        GravityRegime::NegX, GravityRegime::PosX, GravityRegime::NegY,
        GravityRegime::PosY, GravityRegime::NegZ, GravityRegime::PosZ};
    std::vector<giga::game::HandLamp> hands;
    bool sixAxisOk = giga::game::item_lights(uvItem);
    for (int i = 0; i < 6; ++i) {
        const GravityFrame gf = regime_frame(regimes[i]);
        const vec3 up = regime_up(regimes[i]);
        giga::game::equip_lamps_step(reg, pool, 0, gf, hands);
        if (hands.size() != 1u) {
            sixAxisOk = false;
            break;
        }
        const giga::game::HandLamp& h = hands[0];
        const float dirLen = length(h.dir);
        const float ortho = std::fabs(dot(h.dir, up));
        if (!std::isfinite(h.pos.x) || !std::isfinite(h.pos.y) ||
            !std::isfinite(h.pos.z) || std::fabs(dirLen - 1.0f) > 1e-3f ||
            ortho > 1e-3f || !(h.cosOuter > 0.5f))
            sixAxisOk = false;
    }
    CHECK(sixAxisOk);

    giga::game::equip_lamps_step(reg, pool, 0, regime_frame(GravityRegime::NegZ),
                                 hands);
    const bool coneOk =
        !hands.empty() &&
        giga::game::hand_lamp_light_at(
            hands[0], hands[0].pos + hands[0].dir * 3.0f) > 0.0f &&
        giga::game::hand_lamp_light_at(
            hands[0], hands[0].pos - hands[0].dir * 3.0f) == 0.0f;
    CHECK(coneOk);

    inv.slots[0].charge = 0u;
    giga::game::equip_lamps_step(reg, pool, 0, regime_frame(GravityRegime::NegZ),
                                 hands);
    CHECK(hands.empty());

    inv.slots[0].charge = 5u;
    giga::game::equip_lamps_step(reg, pool, 0, regime_frame(GravityRegime::NegZ),
                                 hands);
    CHECK(hands.size() == 1u);

    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    reg.emplace<giga::Look>(e, giga::Look{vec3{qnan, inf, 0.0f}});
    giga::game::equip_lamps_step(reg, pool, 0, regime_frame(GravityRegime::NegZ),
                                 hands);
    CHECK(hands.size() == 1u && std::isfinite(hands[0].dir.x) &&
          std::isfinite(hands[0].pos.x));

    reg.get<Transform>(e).pos = vec3{qnan, 20.0f, 20.0f};
    giga::game::equip_lamps_step(reg, pool, 0, regime_frame(GravityRegime::NegZ),
                                 hands);
    CHECK(hands.empty());
}

} // namespace lightvis_test

void test_lightvis_all() {
    lightvis_test::solidity_law();
    lightvis_test::pin_and_oracle_on_a_real_floor();
    lightvis_test::oracle_reverse_polarity_constructed();
    lightvis_test::carve_expands_same_call();
    lightvis_test::delta_lamp_patch();
    lightvis_test::cache_roundtrip_key_and_corruption();
    lightvis_test::light_ray_and_vis_hardening();
    lightvis_test::light_bake_seam_and_hardening();
    lightvis_test::hand_light_six_axis_battery_and_nan();
}
