#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <vector>

#include "render/gpu_medium_pass.h"
#include "render/vk_device.h"
#include "render/voxel_mirror.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/medium.h"
#include "world/subfield.h"
#include "world/world.h"

using namespace giga;

namespace {
int g_fails = 0;
int g_checks = 0;
}

#define CHECK(cond)                                                            \
    do {                                                                       \
        ++g_checks;                                                            \
        if (!(cond)) {                                                         \
            ++g_fails;                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,       \
                         #cond);                                               \
        }                                                                      \
    } while (0)

namespace {

bool run_batch(gpu::VulkanDevice& dev, gpu::VoxelMirror& mirror,
               gpu::GpuMediumPass& medium, World& w, std::uint32_t n,
               std::uint64_t base, std::uint32_t frameSlot = 0) {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pci.queueFamilyIndex = dev.families.graphics;
    if (vkCreateCommandPool(dev.device, &pci, nullptr, &pool) != VK_SUCCESS)
        return false;
    bool ok = false;
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(dev.device, &ai, &cmd) == VK_SUCCESS) {
        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd, &bi);
        // Как в кадре игры: дренаж очереди пробуждений ДО flush (страницы
        // фронтира порции уезжают этим же кадром), инжект — в record ниже.
        medium.drain_wakes(w, mirror);
        mirror.flush(cmd, 0, w);
        medium.record_substeps(cmd, n, regime_down(w.gravity().regime), base,
                               w, frameSlot, mirror.flush_gen());
        vkEndCommandBuffer(cmd);
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        ok = vkQueueSubmit(dev.graphicsQueue, 1, &si, VK_NULL_HANDLE)
                 == VK_SUCCESS
             && vkQueueWaitIdle(dev.graphicsQueue) == VK_SUCCESS;
    }
    vkDestroyCommandPool(dev.device, pool, nullptr);
    return ok;
}

// Слить хвост обратного шва: фенсовая дисциплина применяет запись возрастом
// kRbRegions кадров — спокойные кадры досылают всё в CPU-канон.
void drain_seam(gpu::VulkanDevice& dev, gpu::VoxelMirror& mirror,
                gpu::GpuMediumPass& medium, World& w, std::uint64_t& substep) {
    for (std::uint32_t t = 0; t < gpu::GpuMediumPass::kRbRegions + 1; ++t) {
        CHECK(run_batch(dev, mirror, medium, w, 0, substep));
        medium.apply_readback(w, mirror);
    }
    CHECK(medium.sync_world(w, mirror));
}

void cadence_build_scene(World& w, std::uint32_t& pourCell) {
    for (int x = 24; x < 34; ++x)
        for (int y = 24; y < 34; ++y) {
            put_cell(w.grid(), w.get_or_create_sub_material(), x, y, 4, material_row("concrete"));
            if (x == 24 || x == 33 || y == 24 || y == 33) {
                put_cell(w.grid(), w.get_or_create_sub_material(), x, y, 5, material_row("concrete"));
                put_cell(w.grid(), w.get_or_create_sub_material(), x, y, 6, material_row("concrete"));
            }
        }
    pourCell = static_cast<std::uint32_t>(macro_index(29, 29, 7));
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    CellType* pg = f.ensure_page(pourCell, w.grid().types()[pourCell]);
    for (int sx = 2; sx < 6; ++sx)
        for (int sy = 2; sy < 6; ++sy)
            for (int sz = 0; sz < 8; ++sz)
                pg[sub_bit(sx, sy, sz)] = material_row("water");
}

// FNV-дайджест всего CPU-канона: тип клетки, маска, страница материалов.
// Пустые клетки хеш не кормят — дайджест не зависит от порядка обхода пула.
std::uint64_t cadence_digest(World& w, std::size_t* waterOut,
                              std::size_t* outsideOut) {
    const SubField<CellType>* f =
        w.subfields().find<CellType>(kSubMaterialName);
    std::uint64_t h = 1469598103934665603ull;
    auto fold = [&h](std::uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= (v >> (i * 8)) & 0xFFull;
            h *= 1099511628211ull;
        }
    };
    std::size_t water = 0;
    std::size_t outside = 0;
    std::size_t ci = 0;
    for (int z = 0; z < kMacroDim; ++z)
        for (int y = 0; y < kMacroDim; ++y)
            for (int x = 0; x < kMacroDim; ++x, ++ci) {
                const CellType t = w.grid().types()[ci];
                const SubMask& m = w.grid().mask(x, y, z);
                const CellType* pg = f ? f->page(ci) : nullptr;
                bool any = t != kCellAir || pg != nullptr;
                for (int wi = 0; wi < 8 && !any; ++wi)
                    if (m.words[wi] != 0) any = true;
                if (!any) continue;
                fold(ci);
                fold(t);
                for (int wi = 0; wi < 8; ++wi) fold(m.words[wi]);
                if (pg)
                    for (int b = 0; b < kSubVoxels; ++b) {
                        fold(pg[b]);
                        if (pg[b] == material_row("water") && !m.test(b)) {
                            ++water;
                            // Бассейн сцены + столб налива над ним.
                            const bool inBox = x >= 24 && x < 34 &&
                                               y >= 24 && y < 34 &&
                                               z >= 4 && z <= 7;
                            if (!inBox) ++outside;
                        }
                    }
            }
    if (waterOut) *waterOut = water;
    if (outsideOut) *outsideOut = outside;
    return h;
}

void test_cadence_equivalence(gpu::VulkanDevice& dev) {
    constexpr std::uint64_t kTotalSubsteps = 200; // как пины формы: 6.4 с
    constexpr std::size_t kPoured = 128;
    std::uint64_t dig[2] = {0, 0};
    std::size_t water[2] = {0, 0};
    std::size_t outside[2] = {0, 0};
    unsigned live[2] = {0, 0};
    unsigned fade[2] = {0, 0};

    { // Каденс А — стендовый: батчи по 8, слот всегда 0.
        static World w;
        std::uint32_t pourCell = 0;
        cadence_build_scene(w, pourCell);
        static gpu::VoxelMirror mirror;
        CHECK(mirror.init(dev));
        CHECK(mirror.upload_all(w));
        static gpu::GpuMediumPass medium;
        CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
        medium.wake_cells(&pourCell, 1, w, mirror);
        std::uint64_t substep = 0;
        while (substep < kTotalSubsteps) {
            CHECK(run_batch(dev, mirror, medium, w, 8, substep));
            substep += 8;
            medium.apply_readback(w, mirror);
        }
        drain_seam(dev, mirror, medium, w, substep);
        live[0] = medium.live_count();
        fade[0] = medium.fade_total();
        dig[0] = cadence_digest(w, &water[0], &outside[0]);
        medium.destroy();
        mirror.destroy();
    }

    { // Каденс Б — игровой: 0..4 подтика/кадр, слот 0/1, шов каждый кадр.
        static World w;
        std::uint32_t pourCell = 0;
        cadence_build_scene(w, pourCell);
        static gpu::VoxelMirror mirror;
        CHECK(mirror.init(dev));
        CHECK(mirror.upload_all(w));
        static gpu::GpuMediumPass medium;
        CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
        medium.wake_cells(&pourCell, 1, w, mirror);
        static const std::uint32_t kPat[8] = {1, 0, 2, 1, 0, 4, 3, 1};
        std::uint64_t substep = 0;
        std::uint32_t frame = 0;
        while (substep < kTotalSubsteps) {
            std::uint32_t n = kPat[frame & 7u];
            const std::uint64_t left = kTotalSubsteps - substep;
            if (n > left) n = static_cast<std::uint32_t>(left);
            CHECK(run_batch(dev, mirror, medium, w, n, substep, frame & 1u));
            substep += n;
            medium.apply_readback(w, mirror);
            ++frame;
        }
        drain_seam(dev, mirror, medium, w, substep);
        live[1] = medium.live_count();
        fade[1] = medium.fade_total();
        dig[1] = cadence_digest(w, &water[1], &outside[1]);
        medium.destroy();
        mirror.destroy();
    }

    std::printf("[medium_test] cadence: batch %016llx water %zu+%u fade "
                "(live %u) vs game %016llx water %zu+%u fade (live %u)%s\n",
                static_cast<unsigned long long>(dig[0]), water[0], fade[0],
                live[0], static_cast<unsigned long long>(dig[1]), water[1],
                fade[1], live[1],
                dig[0] == dig[1] ? "" : "  [CADENCE DIVERGENCE — REGRESSION]");
    for (int c = 0; c < 2; ++c) {
        CHECK(water[c] > 0);                      // сцена не пустая
        CHECK(water[c] + fade[c] == kPoured);     // масса точна в КАЖДОМ каденсе
        CHECK(outside[c] == 0);                   // вся вода в бассейне
    }
    CHECK(dig[0] == dig[1]);      // ЗАКОН: физика не зависит от нарезки кадров
    CHECK(water[0] == water[1]);  // и кванты сходятся квант в квант
}

void test_page_request_channel(gpu::VulkanDevice& dev) {
    {
        const CellStep down = regime_down(World{}.gravity().regime);
        CHECK(down.x == 0 && down.y == 0 && down.z == -1);
    }
    static World w;
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);

    constexpr int kLatXY = 24;  // клеток решётки по x и y
    constexpr int kLatZ = 12;   // и по z
    constexpr int kOrg = 8;     // угол решётки
    // Коробка бетона: запас 7 клеток (> kFrontierRadius = 6) — шар фронтира
    // упирается в полнотвёрдое, которое страницы не получает.
    constexpr int kBoxLo = kOrg - 7;
    constexpr int kBoxHiXY = kOrg + 2 * (kLatXY - 1) + 7;
    constexpr int kBoxHiZ = kOrg + 2 * (kLatZ - 1) + 7;
    for (int z = kBoxLo; z <= kBoxHiZ; ++z)
        for (int y = kBoxLo; y <= kBoxHiXY; ++y)
            for (int x = kBoxLo; x <= kBoxHiXY; ++x)
                put_cell(w.grid(), w.get_or_create_sub_material(), x, y, z, material_row("concrete"));
    std::vector<std::uint32_t> ballast;
    ballast.reserve(static_cast<std::size_t>(kLatXY) * kLatXY * kLatZ);
    for (int iz = 0; iz < kLatZ; ++iz)
        for (int iy = 0; iy < kLatXY; ++iy)
            for (int ix = 0; ix < kLatXY; ++ix) {
                const int x = kOrg + 2 * ix, y = kOrg + 2 * iy,
                          z = kOrg + 2 * iz;
                w.grid().clear_cell(x, y, z); // снять бетон: вода безмасочна
                const auto ci =
                    static_cast<std::uint32_t>(macro_index(x, y, z));
                CellType* pg = f.ensure_page(ci, w.grid().types()[ci]);
                for (int sy = 0; sy < 8; ++sy)
                    for (int sx = 0; sx < 8; ++sx) {
                        pg[sub_bit(sx, sy, 0)] = material_row("water");
                        if (((sx ^ sy) & 1) == 0)
                            pg[sub_bit(sx, sy, 1)] = material_row("water");
                    }
                ballast.push_back(ci);
            }

    constexpr int kFx = 96, kFy = 96, kTop = 100;
    constexpr int kBottom = 40;
    // Ширина: столб 2x2 клетки, рыхлое с flow = 1.0 расползается скатом уже
    // в полёте — берём 6 клеток запаса в каждую сторону.
    constexpr int kScan = 6;
    std::vector<std::uint32_t> fallSeeds;
    std::uint32_t poured = 0;
    for (int ox = 0; ox < 2; ++ox)
        for (int oy = 0; oy < 2; ++oy) {
            const auto ci = static_cast<std::uint32_t>(
                macro_index(kFx + ox, kFy + oy, kTop));
            CellType* pg = f.ensure_page(ci, w.grid().types()[ci]);
            for (int sz = 0; sz < 4; ++sz)
                for (int sy = 0; sy < 8; ++sy)
                    for (int sx = 0; sx < 8; ++sx) {
                        pg[sub_bit(sx, sy, sz)] = material_detach_product(material_row("concrete"));
                        ++poured;
                    }
            fallSeeds.push_back(ci);
        }

    constexpr int kPads = 6, kPadX = 100, kPadY = 20;
    constexpr std::uint32_t kPadTower = 2 * 2 * 8;
    std::vector<std::uint32_t> padSeeds;
    for (int k = 0; k < kPads; ++k) {
        const int z = kOrg + 2 + 6 * k;
        put_cell(w.grid(), w.get_or_create_sub_material(), kPadX, kPadY, z, material_row("concrete"));
        const auto ci = static_cast<std::uint32_t>(
            macro_index(kPadX, kPadY, z + 2));
        CellType* pg = f.ensure_page(ci, w.grid().types()[ci]);
        for (int sx = 3; sx < 5; ++sx)
            for (int sy = 3; sy < 5; ++sy)
                for (int sz = 0; sz < 8; ++sz)
                    pg[sub_bit(sx, sy, sz)] = material_row("rubble");
        padSeeds.push_back(ci);
    }

    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));

    // Фронт падающей материи: самая глубокая клетка с её материалом (плюс
    // кванты — ДИАГНОСТИКА, не оракул: канон отстаёт от окна, см. выше).
    std::uint32_t fallQuanta = 0;
    auto front_z = [&]() {
        int minZ = kTop + 1;
        fallQuanta = 0;
        for (int z = kBottom; z <= kTop; ++z)
            for (int y = kFy - kScan; y <= kFy + kScan + 1; ++y)
                for (int x = kFx - kScan; x <= kFx + kScan + 1; ++x) {
                    const CellType* p = f.page(static_cast<std::size_t>(
                        macro_index(x, y, z)));
                    if (!p) continue;
                    for (int b2 = 0; b2 < kSubVoxels; ++b2)
                        if (p[b2] == material_detach_product(material_row("concrete"))) {
                            ++fallQuanta;
                            if (z < minZ) minZ = z;
                        }
                }
        return minZ;
    };

    std::uint64_t substep = 0;
    medium.wake_cells(ballast.data(), ballast.size(), w, mirror);
    for (int b = 0; b < 12; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 1, substep));
        substep += 1;
        medium.apply_readback(w, mirror);
    }
    CHECK(!medium.wakes_pending()); // балласт разбужен целиком

    // И только теперь — падение: материя идёт при УЖЕ толстом списке.
    medium.wake_cells(fallSeeds.data(), fallSeeds.size(), w, mirror);
    medium.wake_cells(padSeeds.data(), padSeeds.size(), w, mirror);
    std::uint32_t peakList = 0;
    std::uint32_t listAt[3] = {0, 0, 0};
    int frontAt[3] = {0, 0, 0};
    std::uint32_t quantaAt[3] = {0, 0, 0};
    for (int b = 0; b < 56; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 8, substep));
        substep += 8;
        medium.apply_readback(w, mirror);
        if (medium.list_total() > peakList) peakList = medium.list_total();
        const int mark = b == 15 ? 0 : (b == 27 ? 1 : (b == 55 ? 2 : -1));
        if (mark >= 0) {
            listAt[mark] = medium.list_total();
            CHECK(medium.sync_world(w, mirror));
            frontAt[mark] = front_z();
            quantaAt[mark] = fallQuanta;
        }
    }
    drain_seam(dev, mirror, medium, w, substep);

    std::uint32_t startQ = 0;
    for (std::uint32_t ci : fallSeeds)
        if (const CellType* p = f.page(ci))
            for (int b2 = 0; b2 < kSubVoxels; ++b2)
                if (p[b2] == material_detach_product(material_row("concrete"))) ++startQ;

    const std::uint32_t cap = gpu::GpuMediumPass::kRbSlotCap;
    std::printf("[medium_test] page-req: список %u (пик %u, chunks %u), "
                "фронт z %d/%d/%d (старт %d), квантов в каноне %u/%u/%u из "
                "%u, на старте %u, fade %u\n",
                medium.list_total(), peakList, (peakList + cap - 1) / cap,
                frontAt[0], frontAt[1], frontAt[2], kTop, quantaAt[0],
                quantaAt[1], quantaAt[2], poured, startQ,
                medium.fade_total());

    int padLaid = 0, padLawBreak = 0, padGhosts = 0, padsWithPile = 0;
    for (int k = 0; k < kPads; ++k) {
        const int z = kOrg + 2 + 6 * k;
        const int laidBefore = padLaid;
        if (const CellType* po = f.page(static_cast<std::size_t>(
                macro_index(kPadX, kPadY, z + 2))))
            for (int b2 = 0; b2 < kSubVoxels; ++b2)
                if (po[b2] == material_row("rubble")) ++padGhosts;
        // Слой приёмника: клетка под башней и её восемь соседей.
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const std::size_t ci = static_cast<std::size_t>(
                    macro_index(kPadX + dx, kPadY + dy, z + 1));
                const CellType* p = f.page(ci);
                if (!p) continue;
                const SubMask& m = w.grid().masks()[ci];
                for (int b2 = 0; b2 < kSubVoxels; ++b2) {
                    const bool solid = p[b2] != kCellAir &&
                        material_phase(p[b2]) == MatPhase::Solid;
                    if (m.test(b2) != solid) ++padLawBreak;
                    if (p[b2] == material_row("rubble")) ++padLaid;
                }
            }
        // «Куча легла», а не пара крошек: больше половины башни на месте.
        if (padLaid - laidBefore > static_cast<int>(kPadTower) / 2)
            ++padsWithPile;
    }
    std::printf("[medium_test] page-req: площадки — в каноне легло %d из %u "
                "(куч %d из %d), призраков в истоках %d, нарушений закона "
                "маски %d\n",
                padLaid, kPads * kPadTower, padsWithPile, kPads, padGhosts,
                padLawBreak);
    CHECK(padsWithPile == kPads); // каждая куча доехала до канона
    CHECK(padGhosts == 0);        // исток отдал материю, и канон это знает
    CHECK(padLawBreak == 0);      // улёгшееся несёт биты

    // (а) РЕЖИМ ВОСПРОИЗВЕДЁН — и не мельком: список выше ДВУХ окон на
    // каждой отсечке, то есть chunks > 2 всю дорогу падения.
    CHECK(peakList > 2 * cap);
    CHECK(listAt[0] > 2 * cap);
    CHECK(listAt[1] > 2 * cap);
    CHECK(listAt[2] > 2 * cap);
    // (б) МАТЕРИЯ НЕ ВСТАЛА КОЛОМ.
    CHECK(frontAt[0] < kTop);       // пошла
    // Отсечки разнесены на 12 кадров > kRbRegions: между ними применены
    // свежие снимки, и при живом падении второй обязан быть глубже СТРОГО.
    CHECK(frontAt[1] < frontAt[0]);
    CHECK(frontAt[2] <= kTop - 20);
    medium.destroy();
    mirror.destroy();
}

int seam_aggregate_mismatches(World& w, int lo, int hi, int z0, int z1) {
    const SubField<CellType>* f =
        w.subfields().find<CellType>(kSubMaterialName);
    const MediumFields mf = medium_fields(w);
    int bad = 0;
    for (int z = z0; z <= z1; ++z)
        for (int y = lo; y <= hi; ++y)
            for (int x = lo; x <= hi; ++x) {
                const std::size_t ci =
                    static_cast<std::size_t>(macro_index(x, y, z));
                const CellType* p = f ? f->page(ci) : nullptr;
                if (!p) continue;
                const MediumDigest d = medium_digest_page(p);
                if (mf.level[ci] != (d.liq | (d.gas << 16)) ||
                    mf.mobile[ci] != (d.mobile ? 1u : 0u) ||
                    mf.harm[ci] != d.harm)
                    ++bad;
            }
    return bad;
}

int seam_mass_run(gpu::VulkanDevice& dev, gpu::VoxelMirror& mirror,
                  gpu::GpuMediumPass& medium, GravityRegime reg,
                  std::uint32_t subPerFrame, CellType mat = material_row("water"),
                  int* aggBad = nullptr,
                  std::uint32_t* remoteMax = nullptr) {
    auto wp = std::make_unique<World>();
    World& w = *wp;
    w.gravity().regime = reg;
    const CellStep d = regime_down(reg);
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    // Клетка по (поперёк a, поперёк b, глубина вдоль «вниз») от центра kC:
    // одна сцена на все режимы — закон изотропии, ось не литерал.
    constexpr int kC = 64;
    auto at = [&](int a, int b, int depth) {
        if (d.x != 0) return std::array<int, 3>{kC + d.x * depth, kC + a, kC + b};
        if (d.y != 0) return std::array<int, 3>{kC + a, kC + d.y * depth, kC + b};
        return std::array<int, 3>{kC + a, kC + b, kC + d.z * depth};
    };
    // Плита 28x28 клеток на 7 клеток «ниже» налива: растекание 60 кадров по
    // 8 подтиков до края не доходит, рамка подсчёта (±16) держит всю массу.
    for (int a = -14; a < 14; ++a)
        for (int b = -14; b < 14; ++b) {
            const auto c = at(a, b, 7);
            put_cell(w.grid(), w.get_or_create_sub_material(), c[0], c[1], c[2], material_row("glass"));
        }
    std::vector<std::uint32_t> seeds;
    std::uint32_t poured = 0;
    for (int a = 0; a < 2; ++a)
        for (int b = 0; b < 2; ++b) {
            const auto c = at(a, b, 0);
            const auto ci =
                static_cast<std::uint32_t>(macro_index(c[0], c[1], c[2]));
            CellType* pg = f.ensure_page(ci, w.grid().types()[ci]);
            for (int k = 0; k < kSubVoxels; k += 2) {
                pg[k] = mat;
                ++poured;
            }
            medium_recount(w, ci, pg); // агрегаты рождения — как у этажа
            seeds.push_back(ci);
        }
    medium.clear_live();
    CHECK(mirror.upload_all(w));
    medium.wake_cells(seeds.data(), seeds.size(), w, mirror);
    const bool gasMat = material_phase(mat) == MatPhase::Gas;
    auto canon_mass = [&]() {
        const std::uint32_t* lv = medium_level_data(w);
        std::uint32_t n = 0;
        for (int dz = -16; dz <= 16; ++dz)
            for (int dy = -16; dy <= 16; ++dy)
                for (int dx = -16; dx <= 16; ++dx) {
                    const std::uint32_t l =
                        lv[macro_index(kC + dx, kC + dy, kC + dz)];
                    n += gasMat ? (l >> 16) : (l & 0xFFFFu);
                }
        return n;
    };
    constexpr int kFrames = 60;
    std::uint64_t substep = 0;
    int torn = 0, lo = 0, hi = 0;
    for (int fr = 0; fr < kFrames; ++fr) {
        CHECK(run_batch(dev, mirror, medium, w, subPerFrame, substep));
        substep += subPerFrame;
        medium.apply_readback(w, mirror);
        if (remoteMax && mirror.remote_count() > *remoteMax)
            *remoteMax = mirror.remote_count();
        // Первые kRbRegions кадров канон честно пуст от автомата (кольцо).
        if (fr < static_cast<int>(gpu::GpuMediumPass::kRbRegions)) continue;
        const int diff = static_cast<int>(canon_mass()) +
                         static_cast<int>(medium.fade_total()) -
                         static_cast<int>(poured);
        if (diff != 0) ++torn;
        lo = std::min(lo, diff);
        hi = std::max(hi, diff);
    }
    std::printf("[medium_test] snapshot: режим %d, подтиков/кадр %u — рваных "
                "кадров %d (канон−налито [%d, %d]), список %u, налито %u\n",
                static_cast<int>(reg), subPerFrame, torn, lo, hi,
                medium.list_total(), poured);
    if (aggBad) {
        for (std::uint32_t t = 0; t < gpu::GpuMediumPass::kRbRegions + 1; ++t) {
            CHECK(run_batch(dev, mirror, medium, w, 0, substep));
            medium.apply_readback(w, mirror);
        }
        CHECK(medium.sync_world(w, mirror));
        *aggBad = seam_aggregate_mismatches(w, kC - 16, kC + 16, kC - 16,
                                            kC + 16);
    }
    return torn;
}

void test_seam_snapshot(gpu::VulkanDevice& dev) {
    auto mirrorOwn = std::make_unique<gpu::VoxelMirror>();
    auto mediumOwn = std::make_unique<gpu::GpuMediumPass>();
    gpu::VoxelMirror& mirror = *mirrorOwn;
    gpu::GpuMediumPass& medium = *mediumOwn;
    {
        auto w0 = std::make_unique<World>();
        CHECK(mirror.init(dev));
        CHECK(mirror.upload_all(*w0));
        CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    }
    for (GravityRegime reg :
         {GravityRegime::NegX, GravityRegime::PosX, GravityRegime::NegY,
          GravityRegime::PosY, GravityRegime::NegZ, GravityRegime::PosZ})
        for (std::uint32_t n : {1u, 8u})
            CHECK(seam_mass_run(dev, mirror, medium, reg, n) == 0);
    {
        int badW = -1, badA = -1;
        std::uint32_t remoteW = 0, remoteA = 0;
        CHECK(seam_mass_run(dev, mirror, medium, GravityRegime::NegZ, 8,
                            material_row("water"), &badW, &remoteW) == 0);
        CHECK(seam_mass_run(dev, mirror, medium, GravityRegime::NegZ, 8,
                            material_row("acid"), &badA, &remoteA) == 0);
        std::printf("[medium_test] snapshot: агрегаты шва против закона CPU — "
                    "вода %d расхождений, кислота %d; страниц у автомата: "
                    "вода до %u, кислота до %u\n",
                    badW, badA, remoteW, remoteA);
        CHECK(remoteW > 0);
        CHECK(badW == 0);
        CHECK(badA == 0);
    }

    auto wp = std::make_unique<World>();
    World& w = *wp;
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    constexpr int kFloorZ = 20;
    std::vector<std::uint32_t> wet;
    std::uint32_t poured = 0;
    for (int y = 0; y < kMacroDim; ++y)
        for (int x = 0; x < kMacroDim; ++x) {
            put_cell(w.grid(), w.get_or_create_sub_material(), x, y, kFloorZ, material_row("glass"));
            const auto ci =
                static_cast<std::uint32_t>(macro_index(x, y, kFloorZ + 1));
            CellType* pg = f.ensure_page(ci, w.grid().types()[ci]);
            for (int sy = 0; sy < 8; ++sy)
                for (int sx = 0; sx < 8; ++sx)
                    if (((sx ^ sy) & 1) == 0) {
                        pg[sub_bit(sx, sy, 0)] = material_row("acid");
                        ++poured;
                    }
            wet.push_back(ci);
        }
    medium.clear_live();
    CHECK(mirror.upload_all(w));
    medium.wake_cells(wet.data(), wet.size(), w, mirror);
    auto canon_mass = [&]() {
        std::uint32_t n = 0;
        for (int z = kFloorZ; z <= kFloorZ + 2; ++z)
            for (int y = 0; y < kMacroDim; ++y)
                for (int x = 0; x < kMacroDim; ++x) {
                    const CellType* p =
                        f.page(static_cast<std::size_t>(macro_index(x, y, z)));
                    if (!p) continue;
                    for (int b2 = 0; b2 < kSubVoxels; ++b2)
                        if (p[b2] == material_row("acid")) ++n;
                }
        return n;
    };
    constexpr int kFrames = 40;
    std::uint64_t substep = 0, replay = 0;
    int torn = 0, lo = 0, hi = 0;
    for (int fr = 0; fr < kFrames; ++fr) {
        CHECK(run_batch(dev, mirror, medium, w, 2, substep));
        substep += 2;
        medium.apply_readback(w, mirror);
        replay += medium.take_frozen_substeps();
        if (fr < static_cast<int>(gpu::GpuMediumPass::kRbRegions)) continue;
        const int diff = static_cast<int>(canon_mass()) +
                         static_cast<int>(medium.fade_total()) -
                         static_cast<int>(poured);
        if (diff != 0) ++torn;
        lo = std::min(lo, diff);
        hi = std::max(hi, diff);
    }
    // Слив: спокойные кадры довозят остаток снимка и кольцо применения.
    for (std::uint32_t t = 0; t < 2 * gpu::GpuMediumPass::kRbRegions; ++t) {
        CHECK(run_batch(dev, mirror, medium, w, 0, substep));
        medium.apply_readback(w, mirror);
        replay += medium.take_frozen_substeps();
    }
    CHECK(mirror.remote_count() == 0);
    const bool agrees = mirror.verify(w);
    std::printf("[medium_test] snapshot: переполнение — рваных кадров %d "
                "(канон−налито [%d, %d]), кадров ожидания %u, снимок до %u "
                "клеток (окно %u), стояло подтиков %llu, отдано на доигрыш "
                "%llu, зеркало %s\n",
                torn, lo, hi, medium.seam_wait_frames(),
                medium.seam_snapshot_max(), gpu::GpuMediumPass::kRbSlotCap,
                static_cast<unsigned long long>(
                    medium.frozen_substeps_total()),
                static_cast<unsigned long long>(replay),
                agrees ? "СОГЛАСНО" : "РАСХОДИТСЯ");
    CHECK(torn == 0);                    // масса точна на каждом кадре
    CHECK(medium.seam_snapshot_max() > gpu::GpuMediumPass::kRbSlotCap);
    CHECK(medium.seam_snapshot_max() <=
          static_cast<std::uint32_t>(3 * kMacroDim * kMacroDim));
    CHECK(medium.seam_wait_frames() > 0);         // автомат ждал шов
    CHECK(medium.frozen_substeps_total() > 0);    // и подтики стояли
    CHECK(replay == medium.frozen_substeps_total()); // все отданы доигрышу
    CHECK(agrees);                       // после слива канон == GPU
    medium.destroy();
    mirror.destroy();
}

} // namespace

int main() {
    gpu::VulkanDevice dev;
    CHECK(dev.init_headless(false));
    if (dev.device != VK_NULL_HANDLE) {
        CHECK(dev.families.graphics != UINT32_MAX);
        CHECK(dev.graphicsQueue != VK_NULL_HANDLE);
        test_cadence_equivalence(dev);
        test_page_request_channel(dev);
        test_seam_snapshot(dev);
    }
    dev.destroy();

    std::printf("%d/%d checks passed\n", g_checks - g_fails, g_checks);
    return g_fails == 0 ? 0 : 1;
}
