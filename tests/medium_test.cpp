#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "render/gpu_medium_pass.h"
#include "render/vk_buffer.h"
#include "render/vk_device.h"
#include "render/voxel_mirror.h"
#include "world/destruct.h"
#include "world/floor_awaken.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/materials.h"
#include "world/matter_stamp.h"
#include "world/medium.h"
#include "world/stain.h"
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

bool readback(const gpu::VulkanDevice& dev, VkBuffer src, VkDeviceSize bytes,
              void* out) {
    gpu::VulkanBuffer host;
    if (!host.create_host_visible(dev, bytes,
                                  VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                  "medium-test readback"))
        return false;

    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pci.queueFamilyIndex = dev.families.graphics;
    bool ok = vkCreateCommandPool(dev.device, &pci, nullptr, &pool) == VK_SUCCESS;
    if (ok) {
        VkCommandBufferAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        ok = vkAllocateCommandBuffers(dev.device, &ai, &cmd) == VK_SUCCESS;
        if (ok) {
            VkCommandBufferBeginInfo bi{};
            bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            vkBeginCommandBuffer(cmd, &bi);
            VkMemoryBarrier preBar{};
            preBar.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            preBar.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            preBar.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &preBar,
                                 0, nullptr, 0, nullptr);
            VkBufferCopy region{0, 0, bytes};
            vkCmdCopyBuffer(cmd, src, host.buffer, 1, &region);
            VkMemoryBarrier postBar{};
            postBar.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            postBar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            postBar.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &postBar, 0,
                                 nullptr, 0, nullptr);
            vkEndCommandBuffer(cmd);
            VkSubmitInfo si{};
            si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            si.commandBufferCount = 1;
            si.pCommandBuffers = &cmd;
            ok = vkQueueSubmit(dev.graphicsQueue, 1, &si, VK_NULL_HANDLE)
                     == VK_SUCCESS
                 && vkQueueWaitIdle(dev.graphicsQueue) == VK_SUCCESS;
        }
    }
    if (ok) std::memcpy(out, host.mapped, bytes);
    if (pool) vkDestroyCommandPool(dev.device, pool, nullptr);
    host.destroy(dev);
    return ok;
}

void test_headless_roundtrip(const gpu::VulkanDevice& dev) {
    // Паттерн, ломающийся от любого сдвига/обрезания: не константа и не нули.
    constexpr std::size_t kWords = 4096;
    std::vector<std::uint32_t> src(kWords);
    for (std::size_t i = 0; i < kWords; ++i)
        src[i] = static_cast<std::uint32_t>(i * 2654435761u);

    // CPU→GPU тем же путём, что VoxelMirror: staging в device-local.
    gpu::VulkanBuffer devBuf;
    CHECK(devBuf.create_device_local(
        dev, src.data(), src.size() * sizeof(src[0]),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        "medium-test device-local"));

    // GPU→CPU назад и побайтное сравнение.
    std::vector<std::uint32_t> back(kWords, 0);
    CHECK(readback(dev, devBuf.buffer, src.size() * sizeof(src[0]), back.data()));
    CHECK(std::memcmp(src.data(), back.data(), src.size() * sizeof(src[0])) == 0);

    devBuf.destroy(dev);
}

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

void test_automaton_water(gpu::VulkanDevice& dev) {
    static World w; // 128^3 решётка толще стека — статик, тест один
    // Бассейн: дно 10x10 клеток на z=4, борта высотой 2 клетки.
    for (int x = 60; x < 70; ++x)
        for (int y = 60; y < 70; ++y) {
            w.grid().fill_cell(x, y, 4, material_row("concrete"));
            if (x == 60 || x == 69 || y == 60 || y == 69) {
                w.grid().fill_cell(x, y, 5, material_row("concrete"));
                w.grid().fill_cell(x, y, 6, material_row("concrete"));
            }
        }
    const std::uint32_t moundCell =
        static_cast<std::uint32_t>(macro_index(63, 63, 5));
    w.grid().set_cell(63, 63, 5, material_row("rubble"));
    for (int sy = 0; sy < 8; ++sy)
        for (int sx = 0; sx < 8; ++sx)
            for (int sz = 0; sz < 2; ++sz)
                w.grid().mask(63, 63, 5).set(sub_bit(sx, sy, sz));

    {
        w.grid().set_cell(64, 64, 5, material_row("concrete"));
        for (int sy = 0; sy < 8; ++sy)
            for (int sz = 0; sz < 8; ++sz) {
                w.grid().mask(64, 64, 5).set(sub_bit(3, sy, sz));
                w.grid().mask(64, 64, 5).set(sub_bit(4, sy, sz));
            }
    }

    const std::uint32_t pourCell = static_cast<std::uint32_t>(
        macro_index(65, 65, 7));
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    CellType* pg = f.ensure_page(pourCell, w.grid().types()[pourCell]);
    constexpr std::uint32_t kPoured = 128;
    for (int sx = 2; sx < 6; ++sx)
        for (int sy = 2; sy < 6; ++sy)
            for (int sz = 0; sz < 8; ++sz)
                pg[sub_bit(sx, sy, sz)] = material_row("water");

    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    // Писатель будит клетку И грани; счётчик живых теперь GPU-истина и
    // приходит швом с лагом кольца — мгновенных чеков здесь больше нет.
    medium.wake_cells(&pourCell, 1, w, mirror);

    std::uint64_t substep = 0;
    for (int b = 0; b < 25; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 8, substep));
        substep += 8;
        // Кадровый шов: сначала обратный поток в CPU-канон, потом протокол
        // пробуждения — тот же порядок, что в кадре игры.
        medium.apply_readback(w, mirror);
    }
    // Шов до конца: счётчик истаиваний (заголовок пака) обязан догнать
    // состояние пула ДО счёта массы — иначе гонка лага в 3 региона.
    drain_seam(dev, mirror, medium, w, substep);
    std::printf("[medium_test] after %llu substeps: live %u, woken %u, "
                "slept %u\n",
                static_cast<unsigned long long>(substep), medium.live_count(),
                medium.woken_total(), medium.slept_total());
    // Поверхность живой лужи — осознанная цена; live ограничен поверхностью.
    CHECK(medium.live_count() > 0);
    CHECK(medium.live_count() < 200);

    // Ридбек GPU-истины: pageIdx + занятые страницы пула.
    std::vector<std::uint32_t> idx(kMacroCells);
    CHECK(readback(dev, mirror.page_index_buffer(),
                   kMacroCells * sizeof(std::uint32_t), idx.data()));
    const std::uint32_t pages = mirror.pages_in_pool();
    CHECK(pages > 0);
    std::vector<std::uint16_t> poolHost(
        static_cast<std::size_t>(pages) * kSubVoxels);
    CHECK(readback(dev, mirror.page_pool_buffer(),
                   poolHost.size() * sizeof(std::uint16_t), poolHost.data()));

    // Сбор квантов воды: глобальные суб-координаты (тор 1024 на ось).
    std::unordered_set<std::uint64_t> water;
    auto key = [](int gx, int gy, int gz) {
        return (static_cast<std::uint64_t>(gz) << 20) |
               (static_cast<std::uint64_t>(gy) << 10) |
               static_cast<std::uint64_t>(gx);
    };
    int unmaskedSolid = 0;
    std::size_t mobileQ = 0; // ВСЯ подвижная материя пула (вода + рубл)
    for (std::uint32_t ci = 0; ci < kMacroCells; ++ci) {
        if (idx[ci] == gpu::VoxelMirror::kNoPage || idx[ci] >= pages) {
            const CellType base = w.grid().types()[ci];
            if (base != 0 && material_is_medium(base)) {
                const SubMask& pm = w.grid().masks()[ci];
                int bits = 0;
                for (std::size_t wI = 0; wI < kSubMaskWords; ++wI)
                    bits += std::popcount(pm.words[wI]);
                mobileQ += bits ? bits : kSubVoxels;
            }
            continue;
        }
        const std::uint16_t* page =
            poolHost.data() + static_cast<std::size_t>(idx[ci]) * kSubVoxels;
        const SubMask& m = w.grid().masks()[ci];
        const int cx = static_cast<int>(ci & 127u);
        const int cy = static_cast<int>((ci >> 7) & 127u);
        const int cz = static_cast<int>((ci >> 14) & 127u);
        for (int bit = 0; bit < kSubVoxels; ++bit) {
            const CellType mt = static_cast<CellType>(page[bit]);
            if (mt != 0 && !m.test(bit) && !material_is_medium(mt))
                ++unmaskedSolid;
            if (mt != 0 && material_is_medium(mt)) ++mobileQ;
            if (mt != material_row("water") || m.test(bit)) continue;
            const int sx = bit & 7, sy = (bit >> 3) & 7, sz = (bit >> 6) & 7;
            water.insert(key(cx * 8 + sx, cy * 8 + sy, cz * 8 + sz));
        }
    }
    std::printf("[medium_test] mass: mobile %zu + faded %u vs poured %u+128\n",
                mobileQ, medium.fade_total(), kPoured);
    CHECK(mobileQ + medium.fade_total() == kPoured + 128);
    CHECK(unmaskedSolid == 0); // материи из ниоткуда нет (закон чтения)

    {
        std::vector<std::uint8_t> cls(kMacroCells);
        CHECK(readback(dev, mirror.class_buffer(), kMacroCells, cls.data()));
        CHECK(cls[moundCell] == 2);
    }

    drain_seam(dev, mirror, medium, w, substep);
    // Независимый счёт по CPU-страницам.
    {
        std::size_t cpuWater = 0;
        for (std::uint32_t ci = 0; ci < kMacroCells; ++ci) {
            const CellType* cpuPg = f.page(ci);
            if (!cpuPg) continue;
            const SubMask& m = w.grid().masks()[ci];
            for (int bit = 0; bit < kSubVoxels; ++bit)
                if (cpuPg[bit] == material_row("water") && !m.test(bit)) ++cpuWater;
        }
        std::printf("[medium_test] reverse seam: CPU sees %zu quanta\n",
                    cpuWater);
        // CPU-канон == GPU-пул по воде (шов честен) — без счётчика:
        // сходимость шва меряется равенством двух счётов, не массой.
        CHECK(cpuWater == water.size());

        std::size_t aggWater = 0;
        for (std::uint32_t ci = 0; ci < kMacroCells; ++ci)
            aggWater += medium_level_at(w, ci) & 0xFFFFu;
        CHECK(aggWater == cpuWater); // агрегат == прямой счёт воды
    }

    // ОПОРА (гравитация NegZ): под квантом — маска или вода.
    auto solid_at = [&](int gx, int gy, int gz) {
        const int cx = (gx >> 3) & 127, cy = (gy >> 3) & 127,
                  cz = (gz >> 3) & 127;
        return w.grid().masks()[macro_index(cx, cy, cz)].test(
            sub_bit(gx & 7, gy & 7, gz & 7));
    };
    int unsupported = 0;
    for (auto it : water) {
        const int gx = static_cast<int>(it & 0x3FF);
        const int gy = static_cast<int>((it >> 10) & 0x3FF);
        const int gz = static_cast<int>((it >> 20) & 0x3FF);
        const int bz = (gz - 1 + 1024) & 1023;
        if (!solid_at(gx, gy, bz) && !water.count(key(gx, gy, bz)))
            ++unsupported;
    }
    // Марковская лужа дышит: снапшот может застать атом в боковом прыжке
    // над пустотой (упадёт следующим подтиком) — допуск 5%.
    CHECK(unsupported <= static_cast<int>(kPoured) / 20);

    // УРОВЕНЬ: высоты столбов над дном бассейна (внутренность 8x8 клеток =
    // 64x64 столба); перепад соседних столбов с водой <= 1.
    const int bx0 = 61 * 8, bx1 = 69 * 8; // [bx0, bx1) — внутренность
    const int by0 = 61 * 8, by1 = 69 * 8;
    const int zFloor = 4 * 8 + 7; // верхний субвоксель плиты дна
    std::vector<int> height(static_cast<std::size_t>(bx1 - bx0) *
                                static_cast<std::size_t>(by1 - by0),
                            0);
    auto hAt = [&](int gx, int gy) -> int& {
        return height[static_cast<std::size_t>(gy - by0) *
                          static_cast<std::size_t>(bx1 - bx0) +
                      static_cast<std::size_t>(gx - bx0)];
    };
    for (auto it : water) {
        const int gx = static_cast<int>(it & 0x3FF);
        const int gy = static_cast<int>((it >> 10) & 0x3FF);
        const int gz = static_cast<int>((it >> 20) & 0x3FF);
        if (gx < bx0 || gx >= bx1 || gy < by0 || gy >= by1) continue;
        const int h = gz - zFloor;
        if (h > hAt(gx, gy)) hAt(gx, gy) = h;
    }
    int maxStep = 0, wetColumns = 0, maxH = 0;
    for (int gy = by0; gy < by1; ++gy)
        for (int gx = bx0; gx < bx1; ++gx) {
            const int h = hAt(gx, gy);
            if (h > 0) ++wetColumns;
            if (h > maxH) maxH = h;
            if (gx + 1 < bx1 && hAt(gx + 1, gy) > 0 && h > 0)
                maxStep = std::max(maxStep, std::abs(h - hAt(gx + 1, gy)));
            if (gy + 1 < by1 && hAt(gx, gy + 1) > 0 && h > 0)
                maxStep = std::max(maxStep, std::abs(h - hAt(gx, gy + 1)));
        }
    std::printf("[medium_test] water: %zu quanta, %d wet columns, max height "
                "%d, max neighbour step %d\n",
                water.size(), wetColumns, maxH, maxStep);
    CHECK(maxStep <= 2);
    CHECK(wetColumns >= 90);
    CHECK(maxH <= 2);
    // Вода ЗАТЕКЛА в воздушную часть частичной стеновой клетки (репро
    // регрессии): в клетке (64,64,5) есть water-атомы вне маски.
    {
        int inWall = 0;
        const SubField<CellType>* f3 =
            w.subfields().find<CellType>(kSubMaterialName);
        const CellType* pg3 = f3 ? f3->page(macro_index(64, 64, 5)) : nullptr;
        if (pg3)
            for (int bit = 0; bit < kSubVoxels; ++bit)
                if (pg3[bit] == material_row("water")) ++inWall;
        std::printf("[medium_test] partial-wall cell: %d water quanta\n",
                    inWall);
        CHECK(inWall > 0);
    }
    // Протокол пробуждения работал: минимум клетки падения (6, 5) плюс
    // латеральные соседи лужи.
    CHECK(medium.woken_total() >= 4);

    {
        std::vector<std::uint32_t> box;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int bx = 40 + dx, by = 40 + dy, bzc = 40 + dz;
                    const std::size_t bci = macro_index(bx, by, bzc);
                    if (dx == 0 && dy == 0 && dz == 0) {
                        CellType* wp =
                            f.ensure_page(bci, w.grid().types()[bci]);
                        for (int bit = 0; bit < kSubVoxels; ++bit)
                            wp[bit] = material_row("water");
                    } else {
                        w.grid().fill_cell(bx, by, bzc, material_row("concrete"));
                    }
                    box.push_back(static_cast<std::uint32_t>(bci));
                }
        mirror.mark_dirty(box.data(), box.size());
        // Изоляция от вечно живой поверхности бассейна: чистый лист live.
        medium.clear_live();
        const std::uint32_t centre =
            static_cast<std::uint32_t>(macro_index(40, 40, 40));
        medium.wake_cells(&centre, 1, w, mirror);
        for (int b = 0; b < 6; ++b) {
            CHECK(run_batch(dev, mirror, medium, w, 8, substep));
            substep += 8;
        }
        std::printf("[medium_test] entombed water: live after %u\n",
                    medium.live_count());
        CHECK(medium.live_count() == 0); // мешок уснул
    }

    {
        const std::uint32_t rubCell =
            static_cast<std::uint32_t>(macro_index(65, 65, 6));
        CellType* rp2 = materialize_sub_page(w, rubCell);
        for (int sx = 3; sx < 5; ++sx)
            for (int sy = 3; sy < 5; ++sy)
                for (int sz = 3; sz < 5; ++sz) {
                    rp2[sub_bit(sx, sy, sz)] = material_row("rubble");
                    w.grid().mask(65, 65, 6).set(sub_bit(sx, sy, sz));
                }
        mirror.mark_dirty(&rubCell, 1);
        medium.wake_cells(&rubCell, 1, w, mirror);
        for (int b = 0; b < 60; ++b) {
            CHECK(run_batch(dev, mirror, medium, w, 8, substep));
            substep += 8;
            medium.apply_readback(w, mirror);
        }
        drain_seam(dev, mirror, medium, w, substep);

        std::vector<std::uint32_t> idx2(kMacroCells);
        CHECK(readback(dev, mirror.page_index_buffer(),
                       kMacroCells * sizeof(std::uint32_t), idx2.data()));
        std::vector<std::uint32_t> awake(kMacroCells / 32u);
        CHECK(readback(dev, medium.active_bits_buffer(), kMacroCells / 8u,
                       awake.data()));
        const std::uint32_t pages2 = mirror.pages_in_pool();
        std::vector<std::uint16_t> pool2(
            static_cast<std::size_t>(pages2) * kSubVoxels);
        CHECK(readback(dev, mirror.page_pool_buffer(),
                       pool2.size() * sizeof(std::uint16_t), pool2.data()));

        auto gpuMatAt = [&](int gx, int gy, int gz) -> CellType {
            const std::uint32_t c2 = static_cast<std::uint32_t>(
                macro_index((gx >> 3) & 127, (gy >> 3) & 127,
                            (gz >> 3) & 127));
            const int b2 = sub_bit(gx & 7, gy & 7, gz & 7);
            if (idx2[c2] != gpu::VoxelMirror::kNoPage && idx2[c2] < pages2)
                return static_cast<CellType>(
                    pool2[static_cast<std::size_t>(idx2[c2]) * kSubVoxels +
                          b2]);
            const SubMask& mm = w.grid().masks()[c2];
            return (mm.empty() || mm.test(b2)) ? w.grid().types()[c2]
                                               : kCellAir;
        };

        int rubbleQ = 0, floating = 0, onWater = 0, maskMismatch = 0;
        int unlaid = 0;
        for (std::uint32_t c2 = 0; c2 < kMacroCells; ++c2) {
            if (idx2[c2] == gpu::VoxelMirror::kNoPage || idx2[c2] >= pages2)
                continue;
            const std::uint16_t* page =
                pool2.data() + static_cast<std::size_t>(idx2[c2]) * kSubVoxels;
            const SubMask& mm = w.grid().masks()[c2];
            const int cx2 = static_cast<int>(c2 & 127u);
            const int cy2 = static_cast<int>((c2 >> 7) & 127u);
            const int cz2 = static_cast<int>((c2 >> 14) & 127u);
            for (int bit = 0; bit < kSubVoxels; ++bit) {
                const CellType mt = static_cast<CellType>(page[bit]);
                const bool solid =
                    mt != kCellAir && material_phase(mt) == MatPhase::Solid;
                const bool cellAwake =
                    ((awake[c2 >> 5u] >> (c2 & 31u)) & 1u) != 0u;
                if (mm.test(bit) && !solid) ++maskMismatch; // бит-призрак
                if (solid && !mm.test(bit)) {
                    // Статика без бита и рыхлое без бита в СПЯЩЕЙ клетке —
                    // нарушения; рыхлое в бодрой клетке ещё не улеглось.
                    if (!material_is_medium(mt) || !cellAwake) ++maskMismatch;
                    else ++unlaid;
                }
                if (mt != material_row("rubble")) continue;
                ++rubbleQ;
                const int gx = cx2 * 8 + (bit & 7);
                const int gy = cy2 * 8 + ((bit >> 3) & 7);
                const int gz = cz2 * 8 + ((bit >> 6) & 7);
                const CellType below = gpuMatAt(gx, gy, (gz - 1 + 1024) & 1023);
                if (below == kCellAir) ++floating;
                if (below == material_row("water")) ++onWater;
            }
        }
        std::printf("[medium_test] rubble: %d quanta, floating %d, on-water "
                    "%d, mask mismatches %d, не улеглось (бодрая клетка) %d\n",
                    rubbleQ, floating, onWater, maskMismatch, unlaid);
        CHECK(rubbleQ >= 8 + 128 - 5);
        CHECK(floating == 0);      // осел, не левитирует
        CHECK(onWater == 0);       // утонул: вода не под рублом
        CHECK(maskMismatch == 0);
    }

    {
        for (int px = 68; px <= 93; ++px)
            for (int py = 68; py <= 93; ++py)
                w.grid().fill_cell(px, py, 4, material_row("concrete"));
        CellType* sp = materialize_sub_page(
            w, macro_index(80, 80, 5));
        auto put = [&](int sx, int sy, int sz) {
            sp[sub_bit(sx, sy, sz)] = material_row("concrete");
            w.grid().mask(80, 80, 5).set(sub_bit(sx, sy, sz));
        };
        for (int sz = 0; sz < 4; ++sz) put(4, 4, sz); // столбик 4
        for (int sx = 5; sx < 8; ++sx) put(sx, 4, 3); // полка 3 на верхушке
        const std::uint32_t towerCell =
            static_cast<std::uint32_t>(macro_index(80, 80, 5));
        mirror.mark_dirty(&towerCell, 1);

        CarveScratch scratch;
        CarveResult res;
        // Срубить НИЖНИЙ атом столбика: верх (3 столбика + 3 полки = 6)
        // теряет связность с полом.
        CHECK(carve_at(w, 80, 80, 5, 4, 4, 0, 60000, 77, scratch, res));
        CHECK(res.detached.size() == 6);
        // Конверсия НА МЕСТЕ: те же атомы, материал rubble, маска стоит.
        CHECK(sub_material_at(w, 80, 80, 5, 4, 4, 3) == material_detach_product(material_row("concrete")));
        CHECK(w.grid().mask(80, 80, 5).test(sub_bit(5, 4, 3)));

        mirror.mark_dirty(res.dirtyCells.data(), res.dirtyCells.size());
        medium.wake_cells(res.dirtyCells.data(), res.dirtyCells.size(), w,
                          mirror);
        for (int b = 0; b < 40; ++b) {
            CHECK(run_batch(dev, mirror, medium, w, 8, substep));
            substep += 8;
            medium.apply_readback(w, mirror);
        }
        drain_seam(dev, mirror, medium, w, substep);

        int fell = 0, still = 0, floating = 0;
        for (int sx = 0; sx < 8; ++sx)
            for (int sy = 0; sy < 8; ++sy)
                for (int sz = 0; sz < 8; ++sz)
                    for (int cxx = 79; cxx <= 81; ++cxx) {
                        if (sub_material_at(w, cxx, 80, 5, sx, sy, sz) !=
                            material_detach_product(material_row("concrete")))
                            continue;
                        ++fell;
                        if (sz >= 3) ++still;
                        const bool sup =
                            sz > 0
                                ? w.grid().mask(cxx, 80, 5).test(
                                      sub_bit(sx, sy, sz - 1))
                                : w.grid().mask(cxx, 80, 4).test(
                                      sub_bit(sx, sy, 7));
                        if (!sup) ++floating;
                    }
        std::printf("[medium_test] detach: %d rubble quanta, %d at old "
                    "height, %d floating\n",
                    fell, still, floating);
        CHECK(fell == 6);     // масса куска цела — ничего не родилось
        CHECK(still == 0);    // полка не висит где висела
        CHECK(floating == 0); // всё на опоре
    }

    {
        for (int gx = 90; gx < 93; ++gx)
            for (int gy = 90; gy < 93; ++gy) {
                w.grid().fill_cell(gx, gy, 40, material_row("concrete")); // пол
                if (gx == 90 || gx == 92 || gy == 90 || gy == 92) {
                    w.grid().fill_cell(gx, gy, 41, material_row("concrete"));
                    w.grid().fill_cell(gx, gy, 42, material_row("concrete"));
                }
            }
        const std::uint32_t gasCell =
            static_cast<std::uint32_t>(macro_index(91, 91, 42)); // под потолком
        CellType* gp = materialize_sub_page(w, gasCell);
        for (int sx = 2; sx < 6; ++sx)
            for (int sy = 2; sy < 6; ++sy)
                for (int sz = 4; sz < 6; ++sz)
                    gp[sub_bit(sx, sy, sz)] = material_row("toxic_gas"); // 32 кванта
        mirror.mark_dirty(&gasCell, 1);
        const std::uint32_t fadeBeforeGas = medium.fade_total();
        medium.wake_cells(&gasCell, 1, w, mirror);
        for (int b = 0; b < 8; ++b) {
            CHECK(run_batch(dev, mirror, medium, w, 8, substep));
            substep += 8;
            medium.apply_readback(w, mirror);
        }
        drain_seam(dev, mirror, medium, w, substep);
        std::size_t gasLow = 0, gasHigh = 0, gasAll = 0;
        for (int cz2 = 40; cz2 <= 42; ++cz2)
            for (int gx = 90; gx < 93; ++gx)
                for (int gy = 90; gy < 93; ++gy) {
                    const std::uint32_t lvl = medium_level_at(
                        w, macro_index(gx, gy, cz2));
                    const std::uint32_t g2 = lvl >> 16;
                    gasAll += g2;
                    if (cz2 == 41) gasLow += g2;   // нижняя клетка камеры
                    if (cz2 == 42) gasHigh += g2;  // стартовая, под потолком
                }
        std::printf("[medium_test] gas: %zu quanta (low %zu, high %zu)\n",
                    gasAll, gasLow, gasHigh);
        const std::uint32_t gasFaded =
            medium.fade_total() - fadeBeforeGas;
        CHECK(gasAll + gasFaded >= 32);
        CHECK(gasAll <= 32);
        CHECK(gasAll >= 16);
        CHECK(gasLow > gasHigh);  // тяжёлый газ ОСЕЛ — стелется по полу
    }

    {
        auto pour8 = [&](int cx, int cy, int cz) {
            const std::uint32_t ci =
                static_cast<std::uint32_t>(macro_index(cx, cy, cz));
            CellType* pg = materialize_sub_page(w, ci);
            for (int sx = 3; sx < 5; ++sx)
                for (int sy = 3; sy < 5; ++sy)
                    for (int sz = 3; sz < 5; ++sz)
                        pg[sub_bit(sx, sy, sz)] = material_row("water");
            mirror.mark_dirty(&ci, 1);
            medium.wake_cells(&ci, 1, w, mirror);
            return ci;
        };
        auto count_at = [&](int cx, int cy, int cz) {
            const std::size_t ci = macro_index(wrap_macro(cx), wrap_macro(cy),
                                               wrap_macro(cz));
            const SubField<CellType>* f2 =
                w.subfields().find<CellType>(kSubMaterialName);
            const CellType* pg = f2 ? f2->page(ci) : nullptr;
            if (!pg) return 0;
            int n = 0;
            for (int b = 0; b < kSubVoxels; ++b)
                if (pg[b] == material_row("water")) ++n;
            return n;
        };
        const GravityRegime regimes[6] = {
            GravityRegime::NegZ, GravityRegime::PosZ, GravityRegime::NegY,
            GravityRegime::PosY, GravityRegime::NegX, GravityRegime::PosX};
        int rgn = 0;
        for (GravityRegime r : regimes) {
            medium.clear_live();
            w.gravity().regime = r;
            const int cx = 20 + rgn * 12, cy = 20, cz = 100;
            pour8(cx, cy, cz);
            for (int b = 0; b < 4; ++b) {
                CHECK(run_batch(dev, mirror, medium, w, 8, substep));
                substep += 8;
                medium.apply_readback(w, mirror);
            }
            drain_seam(dev, mirror, medium, w, substep);
            const CellStep d = regime_down(r);
            // За 32 подтика свободного падения масса ушла по d и НЕ пошла
            // против d.
            int along = 0, against = 0;
            for (int k = 1; k <= 5; ++k) {
                along += count_at(cx + d.x * k, cy + d.y * k, cz + d.z * k);
                against +=
                    count_at(cx - d.x * k, cy - d.y * k, cz - d.z * k);
            }
            CHECK(along > 0);
            CHECK(against == 0);
            ++rgn;
        }
        medium.clear_live();
        w.gravity().regime = GravityRegime::Zero;
        const int zx = 20 + rgn * 12, zy = 20, zz = 100;
        pour8(zx, zy, zz);
        for (int b = 0; b < 2; ++b) {
            CHECK(run_batch(dev, mirror, medium, w, 8, substep));
            substep += 8;
            medium.apply_readback(w, mirror);
        }
        drain_seam(dev, mirror, medium, w, substep);
        CHECK(count_at(zx + 2, zy, zz) == 0);
        CHECK(count_at(zx - 2, zy, zz) == 0);
        CHECK(count_at(zx, zy, zz + 2) == 0);
        CHECK(count_at(zx, zy, zz - 2) == 0);
        w.gravity().regime = GravityRegime::NegZ;
    }

    medium.destroy();
    mirror.destroy();
}

void test_carve_agnostic() {
    static World w;
    const int cx = 30, cy = 30, cz = 30;
    const std::size_t ci = macro_index(cx, cy, cz);
    // Якорь-клетка снизу: детач-свип не должен судить наш пол «оторванным».
    w.grid().fill_cell(cx, cy, cz - 1, material_row("concrete"));
    // Пол = нижний слой битов бетона; вода — 4 атома страницей над ним.
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    CellType* pg = f.ensure_page(ci, w.grid().types()[ci]);
    for (int sy = 0; sy < 8; ++sy)
        for (int sx = 0; sx < 8; ++sx) {
            w.grid().mask(cx, cy, cz).set(sub_bit(sx, sy, 0));
            pg[sub_bit(sx, sy, 0)] = material_row("concrete");
        }
    for (int sx = 3; sx < 5; ++sx)
        for (int sy = 3; sy < 5; ++sy)
            pg[sub_bit(sx, sy, 1)] = material_row("water");

    CarveScratch scratch;
    CarveResult res;
    // 1) Вода режется: power 256 против твёрдости воды 96 — ролл
    //    гарантирован; маска не тронута (у воды её и не было).
    CHECK(carve_at(w, cx, cy, cz, 3, 3, 1, 256, 42, scratch, res));
    CHECK(sub_material_at(w, cx, cy, cz, 3, 3, 1) == kCellAir);
    CHECK(w.grid().mask(cx, cy, cz).test(sub_bit(3, 3, 0)));
    CHECK(carve_at(w, cx, cy, cz, 0, 0, 0, 60000, 43, scratch, res));
    CHECK(!w.grid().mask(cx, cy, cz).test(sub_bit(0, 0, 0)));
    CHECK(sub_material_at(w, cx, cy, cz, 0, 0, 0) == kCellAir);
    CHECK(sub_material_at(w, cx, cy, cz, 4, 3, 1) == material_row("water"));
    // 3) Однородная водная клетка (без страницы): карв одного атома
    //    раскрывает страницу, а не превращает всю клетку в воздух.
    w.grid().set_cell(cx + 1, cy, cz, material_row("water"));
    CHECK(carve_at(w, cx + 1, cy, cz, 0, 0, 0, 256, 44, scratch, res));
    CHECK(sub_material_at(w, cx + 1, cy, cz, 0, 0, 0) == kCellAir);
    CHECK(sub_material_at(w, cx + 1, cy, cz, 7, 7, 7) == material_row("water"));

    const int mx = cx + 3;
    w.grid().fill_cell(mx, cy, cz, material_row("concrete"));
    w.grid().mask(mx, cy, cz).clear(sub_bit(1, 1, 1));
    const CellType* mp =
        materialize_sub_page(w, macro_index(mx, cy, cz));
    CHECK(mp[sub_bit(1, 1, 1)] == kCellAir);
    CHECK(mp[sub_bit(0, 0, 0)] == material_row("concrete"));

    const int rx = cx + 5;
    w.grid().set_cell(rx, cy, cz, material_row("rubble"));
    w.grid().mask(rx, cy, cz).set(sub_bit(0, 0, 0));
    CHECK(sub_material_at(w, rx, cy, cz, 0, 0, 0) == material_row("rubble"));
    CHECK(sub_material_at(w, rx, cy, cz, 5, 5, 5) == kCellAir);
    const CellType* rp = materialize_sub_page(w, macro_index(rx, cy, cz));
    CHECK(rp[sub_bit(0, 0, 0)] == material_row("rubble"));
    CHECK(rp[sub_bit(5, 5, 5)] == kCellAir);
    const int ux = cx + 6;
    w.grid().set_cell(ux, cy, cz, material_row("water")); // пустая маска = вся вода
    CHECK(sub_material_at(w, ux, cy, cz, 3, 3, 3) == material_row("water"));

    const int lx2 = cx + 10;
    w.grid().fill_cell(lx2, cy, cz - 1, material_row("concrete")); // двухклеточный якорь
    w.grid().fill_cell(lx2 + 1, cy, cz - 1, material_row("concrete"));
    w.grid().set_cell(lx2, cy, cz, material_row("concrete"));
    w.grid().mask(lx2, cy, cz).set(sub_bit(2, 2, 0));
    CHECK(carve_at(w, lx2, cy, cz, 2, 2, 0, 60000, 99, scratch, res));
    CHECK(w.grid().mask(lx2, cy, cz).empty());
    CHECK(sub_material_at(w, lx2, cy, cz, 5, 5, 5) == kCellAir); // НЕ база!
    CHECK(w.grid().cell(lx2, cy, cz) == kCellAir); // схлопнулась в воздух

    CHECK(kMatDetachProduct[material_row("concrete")] == material_id_by_name("rubble_concrete"));
    CHECK(kMatDetachProduct[material_row("water")] == material_row("water"));
    CHECK(kMatDetachProduct[material_row("door")] == material_id_by_name("rubble_door"));
    CHECK(material_is_medium(material_detach_product(material_row("concrete"))));

    const int fx = cx + 8;
    CellType* fp = materialize_sub_page(w, macro_index(fx, cy, cz));
    for (int sx2 = 2; sx2 < 5; ++sx2)
        for (int sy2 = 2; sy2 < 5; ++sy2)
            for (int sz2 = 2; sz2 < 5; ++sz2) {
                fp[sub_bit(sx2, sy2, sz2)] = material_row("concrete");
                w.grid().mask(fx, cy, cz).set(sub_bit(sx2, sy2, sz2));
            }
    CHECK(detach_scan(w, fx, cy, cz, 3, 3, 3, scratch, res) == 27);
    CHECK(sub_material_at(w, fx, cy, cz, 2, 2, 2) == material_detach_product(material_row("concrete")));
    CHECK(w.grid().mask(fx, cy, cz).test(sub_bit(2, 2, 2)));
}

void test_frontier_freeze(gpu::VulkanDevice& dev) {
    static World w;
    // Дно и бокс 2x1 вдоль +x: W=(80,80,5) с водой, D=(81,80,5) — воздух.
    for (int x = 79; x <= 82; ++x)
        for (int y = 79; y <= 81; ++y)
            w.grid().fill_cell(x, y, 4, material_row("concrete"));
    w.grid().fill_cell(79, 80, 5, material_row("concrete"));
    w.grid().fill_cell(82, 80, 5, material_row("concrete"));
    w.grid().fill_cell(80, 79, 5, material_row("concrete"));
    w.grid().fill_cell(80, 81, 5, material_row("concrete"));
    w.grid().fill_cell(81, 79, 5, material_row("concrete"));
    w.grid().fill_cell(81, 81, 5, material_row("concrete"));
    const auto wCell = static_cast<std::uint32_t>(macro_index(80, 80, 5));
    const auto dCell = static_cast<std::uint32_t>(macro_index(81, 80, 5));
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    CellType* pg = f.ensure_page(wCell, w.grid().types()[wCell]);
    constexpr int kPoured = 192; // 3 слоя по 64 — обрыв 3:0 к соседу
    for (int sx = 0; sx < 8; ++sx)
        for (int sy = 0; sy < 8; ++sy)
            for (int sz = 0; sz < 3; ++sz)
                pg[sub_bit(sx, sy, sz)] = material_row("water");
    CHECK(!f.paged(dCell)); // суть сцены: сосед-воздух БЕЗ страницы

    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    const auto above = static_cast<std::uint32_t>(macro_index(80, 80, 6));
    medium.wake_cells(&above, 1, w, mirror);

    std::uint64_t substep = 0;
    for (int b = 0; b < 80; ++b) {
        const std::uint32_t n = (b & 1) ? 0u : 4u;
        CHECK(run_batch(dev, mirror, medium, w, n, substep,
                        static_cast<std::uint32_t>(b) %
                            gpu::kMaxFramesInFlight));
        substep += n;
        medium.apply_readback(w, mirror);
    }
    drain_seam(dev, mirror, medium, w, substep);

    const CellType* dp = f.page(dCell);
    int dq = 0, wq = 0;
    if (dp)
        for (int b2 = 0; b2 < kSubVoxels; ++b2)
            if (dp[b2] == material_row("water")) ++dq;
    const CellType* wp = f.page(wCell);
    if (wp)
        for (int b2 = 0; b2 < kSubVoxels; ++b2)
            if (wp[b2] == material_row("water")) ++wq;
    std::printf("[medium_test] frontier: D page %s, water D %d + W %d\n",
                dp ? "yes" : "NO", dq, wq);
    CHECK(dq + wq + int(medium.fade_total()) == kPoured);
    // Уровень: 192 кванта на 2 клетки дна — в D обязан стоять минимум слой
    // с запасом на рябь диффузии (полслоя).
    CHECK(dq >= 32);
    medium.destroy();
    mirror.destroy();
}

void test_long_fall(gpu::VulkanDevice& dev) {
    {
        const CellStep down = regime_down(World{}.gravity().regime);
        CHECK(down.x == 0 && down.y == 0 && down.z == -1);
    }
    static World w;
    constexpr int kX = 40, kY = 40;
    constexpr int kTop = 100;   // клетка со стартовым раблом

    constexpr int kSlab = 44; // 44^2 = 1936 клеток материи + их округа
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    std::vector<std::uint32_t> seeds;
    for (int ox = 0; ox < kSlab; ++ox)
        for (int oy = 0; oy < kSlab; ++oy) {
            const auto ci = static_cast<std::uint32_t>(
                macro_index(wrap_macro(kX + ox), wrap_macro(kY + oy), kTop));
            CellType* pg = f.ensure_page(ci, w.grid().types()[ci]);
            for (int sx = 0; sx < 8; ++sx)
                for (int sy = 0; sy < 8; ++sy)
                    for (int sz = 0; sz < 2; ++sz)
                        pg[sub_bit(sx, sy, sz)] = material_detach_product(material_row("concrete"));
            seeds.push_back(ci);
        }

    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    medium.wake_cells(seeds.data(), seeds.size(), w, mirror);

    auto column_print = [&]() {
        std::string out;
        for (int z = 0; z < kMacroDim; ++z) {
            const auto ci = static_cast<std::uint32_t>(macro_index(kX, kY, z));
            const CellType* p = f.page(ci);
            if (!p) continue;
            int q = 0;
            for (int b = 0; b < kSubVoxels; ++b)
                if (p[b] == material_detach_product(material_row("concrete"))) ++q;
            if (q) out += std::to_string(z) + ":" + std::to_string(q) + " ";
        }
        return out;
    };

    std::uint64_t substep = 0;
    std::string mark[3];
    // Игровой каденс, как в test_frontier_freeze: половина кадров без
    // подтиков, слоты чередуются.
    for (int b = 0; b < 600; ++b) {
        const std::uint32_t n = (b & 1) ? 0u : 4u;
        CHECK(run_batch(dev, mirror, medium, w, n, substep,
                        static_cast<std::uint32_t>(b) %
                            gpu::kMaxFramesInFlight));
        substep += n;
        medium.apply_readback(w, mirror);
        if (b == 199 || b == 399) {
            CHECK(medium.sync_world(w, mirror));
            mark[b == 199 ? 0 : 1] = column_print();
        }
        if (b % 100 == 0) {
            int stuck = 0, stuckQ = 0;
            for (std::uint32_t ci : seeds) {
                const CellType* p = f.page(ci);
                if (!p) continue;
                int q = 0;
                for (int b2 = 0; b2 < kSubVoxels; ++b2)
                    if (p[b2] == material_detach_product(material_row("concrete"))) ++q;
                if (q) { ++stuck; stuckQ += q; }
            }
            std::printf("[medium_test] long fall b=%d живых=%u квантов=%u | "
                        "ЗАСТРЯЛО на старте: %d колонн из %zu (%d квантов)\n",
                        b, medium.live_count(), medium.live_quanta(),
                        stuck, seeds.size(), stuckQ);
        }
    }
    drain_seam(dev, mirror, medium, w, substep);
    mark[2] = column_print();

    std::printf("[medium_test] long fall @200:  %s\n", mark[0].c_str());
    std::printf("[medium_test] long fall @400:  %s\n", mark[1].c_str());
    std::printf("[medium_test] long fall @600:  %s\n", mark[2].c_str());
    std::printf("[medium_test] long fall: подтиков %llu, истаяло %u\n",
                static_cast<unsigned long long>(substep), medium.fade_total());

    // ОРАКУЛ ДВИЖЕНИЯ. Пока есть подтики и нет дна — материя обязана ехать.
    // Совпавшие отпечатки = встала колом.
    CHECK(!mark[0].empty());
    CHECK(mark[1] != mark[0]);
    CHECK(mark[2] != mark[1]);

    const bool mirrorAgrees = mirror.verify(w);
    std::printf("[medium_test] long fall: зеркало против CPU — %s\n",
                mirrorAgrees ? "СОГЛАСНЫ" : "РАСХОДЯТСЯ");
    CHECK(mirrorAgrees);

    medium.destroy();
    mirror.destroy();
}

void test_rubble_through_aperture(gpu::VulkanDevice& dev) {
    {
        const CellStep down = regime_down(World{}.gravity().regime);
        CHECK(down.x == 0 && down.y == 0 && down.z == -1);
    }
    static World w;
    constexpr int kX = 40, kY = 40;
    constexpr int kSlabZ = 100;  // перекрытие
    constexpr int kPad = 6;      // сколько клеток перекрытия вокруг дыры

    // Перекрытие: сплошной бетон. Под ним — НИЧЕГО до самого низа.
    for (int ox = -kPad; ox <= kPad; ++ox)
        for (int oy = -kPad; oy <= kPad; ++oy)
            w.grid().fill_cell(wrap_macro(kX + ox), wrap_macro(kY + oy),
                               kSlabZ, material_row("concrete"));
    // Слой рабла НА перекрытии — то, что посыплется в дыру.
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    int poured = 0;
    for (int ox = -3; ox <= 3; ++ox)
        for (int oy = -3; oy <= 3; ++oy) {
            const auto ci = static_cast<std::uint32_t>(macro_index(
                wrap_macro(kX + ox), wrap_macro(kY + oy), kSlabZ + 1));
            CellType* pg = f.ensure_page(ci, w.grid().types()[ci]);
            for (int sx = 0; sx < 8; ++sx)
                for (int sy = 0; sy < 8; ++sy)
                    for (int sz = 0; sz < 4; ++sz) {
                        pg[sub_bit(sx, sy, sz)] = material_detach_product(material_row("concrete"));
                        ++poured;
                    }
        }

    // КАРВ — настоящий, тем же глаголом, что игра. Дыра насквозь через
    // перекрытие под самым центром завала.
    static CarveScratch scratch;
    static CarveResult res;
    CarveOp op{};
    op.x = (float(kX) + 0.5f) * kCellSize;
    op.y = (float(kY) + 0.5f) * kCellSize;
    op.z = (float(kSlabZ) + 0.5f) * kCellSize;
    op.radius = 2.5f;
    op.power = 65535;
    op.seed = 0xBEEFu;
    const std::int32_t removed = carve_sphere(w, op, scratch, res);
    std::printf("[medium_test] апертура: карв снёс %d субвокселей, "
                "грязных клеток %zu\n",
                removed, res.dirtyCells.size());
    CHECK(removed > 0);
    CHECK(!res.dirtyCells.empty());

    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    // Пробуждение РЕЗУЛЬТАТОМ КАРВА — как в main.cpp, не рукой.
    medium.wake_cells(res.dirtyCells.data(), res.dirtyCells.size(), w, mirror);

    auto stuck_on_slab = [&]() {
        int cells = 0, q = 0;
        for (int ox = -3; ox <= 3; ++ox)
            for (int oy = -3; oy <= 3; ++oy) {
                const auto ci = static_cast<std::uint32_t>(macro_index(
                    wrap_macro(kX + ox), wrap_macro(kY + oy), kSlabZ + 1));
                const CellType* p = f.page(ci);
                if (!p) continue;
                int n = 0;
                for (int b = 0; b < kSubVoxels; ++b)
                    if (p[b] == material_detach_product(material_row("concrete"))) ++n;
                if (n) { ++cells; q += n; }
            }
        return std::pair<int, int>{cells, q};
    };

    std::uint64_t substep = 0;
    for (int b = 0; b < 600; ++b) {
        const std::uint32_t n = (b & 1) ? 0u : 4u;
        CHECK(run_batch(dev, mirror, medium, w, n, substep,
                        static_cast<std::uint32_t>(b) %
                            gpu::kMaxFramesInFlight));
        substep += n;
        medium.apply_readback(w, mirror);
        if (b % 150 == 0) {
            const auto [c, q] = stuck_on_slab();
            std::printf("[medium_test] апертура b=%d живых=%u | на перекрытии "
                        "%d клеток / %d квантов из %d\n",
                        b, medium.live_count(), c, q, poured);
        }
    }
    drain_seam(dev, mirror, medium, w, substep);
    const auto [cEnd, qEnd] = stuck_on_slab();
    std::printf("[medium_test] апертура ИТОГ: на перекрытии %d клеток / "
                "%d квантов из %d (истаяло %u)\n",
                cEnd, qEnd, poured, medium.fade_total());
    CHECK(mirror.verify(w));

    medium.destroy();
    mirror.destroy();
}

void test_seam_tail(gpu::VulkanDevice& dev) {
    static World w;
    // Газовое одеяло: 96x96 клеток одним слоем на дне из полнотвёрдых.
    // 9216 живых > окна 8192. По 32 кванта газа — бурлит и не спит.
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    for (int y = 16; y < 112; ++y)
        for (int x = 16; x < 112; ++x) {
            w.grid().fill_cell(x, y, 20, material_row("concrete"));
            const auto ci =
                static_cast<std::uint32_t>(macro_index(x, y, 21));
            CellType* pg = f.ensure_page(ci, w.grid().types()[ci]);
            for (int sy = 0; sy < 8; ++sy)
                for (int sx = 0; sx < 8; ++sx)
                    for (int sz = 0; sz < 2; ++sz)
                        pg[sub_bit(sx, sy, sz)] = material_row("toxic_gas");
        }
    // Обрыв воды НИЖЕ одеяла: бокс 2x1, W с водой, D — воздух без страницы.
    for (int x = 59; x <= 62; ++x)
        for (int y = 59; y <= 61; ++y)
            w.grid().fill_cell(x, y, 4, material_row("concrete"));
    w.grid().fill_cell(59, 60, 5, material_row("concrete"));
    w.grid().fill_cell(62, 60, 5, material_row("concrete"));
    w.grid().fill_cell(60, 59, 5, material_row("concrete"));
    w.grid().fill_cell(60, 61, 5, material_row("concrete"));
    w.grid().fill_cell(61, 59, 5, material_row("concrete"));
    w.grid().fill_cell(61, 61, 5, material_row("concrete"));
    const auto wCell = static_cast<std::uint32_t>(macro_index(60, 60, 5));
    const auto dCell = static_cast<std::uint32_t>(macro_index(61, 60, 5));
    CellType* pg = f.ensure_page(wCell, w.grid().types()[wCell]);
    constexpr int kPoured = 192;
    for (int sx = 0; sx < 8; ++sx)
        for (int sy = 0; sy < 8; ++sy)
            for (int sz = 0; sz < 3; ++sz)
                pg[sub_bit(sx, sy, sz)] = material_row("water");
    CHECK(!f.paged(dCell));

    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));

    std::vector<std::uint32_t> wave;
    std::uint64_t substep = 0;
    for (int y = 16; y < 112; ++y) {
        for (int x = 16; x < 112; ++x)
            wave.push_back(
                static_cast<std::uint32_t>(macro_index(x, y, 21)));
        if (wave.size() >= 1000 || y == 111) {
            medium.wake_cells(wave.data(), wave.size(), w, mirror);
            wave.clear();
            CHECK(run_batch(dev, mirror, medium, w, 1, substep));
            substep += 1;
            medium.apply_readback(w, mirror);
        }
    }
    const auto above = static_cast<std::uint32_t>(macro_index(60, 60, 6));
    medium.wake_cells(&above, 1, w, mirror);
    std::uint32_t peakList = 0;
    for (int b = 0; b < 60; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 4, substep));
        substep += 4;
        medium.apply_readback(w, mirror);
        if (medium.list_total() > peakList) peakList = medium.list_total();
    }
    drain_seam(dev, mirror, medium, w, substep);

    const CellType* dp = f.page(dCell);
    int dq = 0;
    if (dp)
        for (int b2 = 0; b2 < kSubVoxels; ++b2)
            if (dp[b2] == material_row("water")) ++dq;
    std::printf("[medium_test] seam tail: list %u (peak %u), D page %s, "
                "D water %d\n",
                medium.list_total(), peakList, dp ? "yes" : "NO", dq);
    CHECK(peakList > gpu::GpuMediumPass::kRbSlotCap);
    CHECK(dq >= 32);
    (void)kPoured;
    medium.destroy();
    mirror.destroy();
}

void test_lone_fade(gpu::VulkanDevice& dev) {
    static World w;
    // Камера: пол, одинокий квант газа в воздухе + полная клетка воды.
    for (int x = 40; x <= 44; ++x)
        for (int y = 40; y <= 44; ++y)
            w.grid().fill_cell(x, y, 30, material_row("concrete"));
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    const auto gCell = static_cast<std::uint32_t>(macro_index(41, 41, 31));
    CellType* gp = f.ensure_page(gCell, w.grid().types()[gCell]);
    gp[sub_bit(4, 4, 0)] = material_row("toxic_gas"); // одиночка — обязан истаять
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy)
            if (dx != 0 || dy != 0)
                w.grid().fill_cell(43 + dx, 43 + dy, 31, material_row("concrete"));
    w.grid().fill_cell(43, 43, 32, material_row("concrete"));
    const auto wCell = static_cast<std::uint32_t>(macro_index(43, 43, 31));
    CellType* wp = f.ensure_page(wCell, w.grid().types()[wCell]);
    for (int b = 0; b < kSubVoxels; ++b)
        wp[b] = material_row("water");

    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    std::uint32_t cells[2] = {gCell, wCell};
    medium.wake_cells(cells, 2, w, mirror);

    std::uint64_t substep = 0;
    for (int b = 0; b < 80; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 8, substep));
        substep += 8;
        medium.apply_readback(w, mirror);
    }
    drain_seam(dev, mirror, medium, w, substep);

    int gas = 0, water = 0;
    for (std::uint32_t ci = 0; ci < kMacroCells; ++ci) {
        const CellType* pg = f.page(ci);
        if (!pg) {
            if (w.grid().masks()[ci].empty()) {
                const CellType t = w.grid().types()[ci];
                if (t == material_row("toxic_gas")) gas += kSubVoxels;
                if (t == material_row("water")) water += kSubVoxels;
            }
            continue;
        }
        for (int b2 = 0; b2 < kSubVoxels; ++b2) {
            if (pg[b2] == material_row("toxic_gas")) ++gas;
            if (pg[b2] == material_row("water")) ++water;
        }
    }
    std::printf("[medium_test] lone fade: gas %d, water %d, faded %u\n",
                gas, water, medium.fade_total());
    CHECK(gas == 0);                        // одиночка истаяла
    CHECK(water == 512);                    // плотное — вечно, ровно
    CHECK(medium.fade_total() == 1);        // истаяла ровно одиночка
    medium.destroy();
    mirror.destroy();
}

void test_transitions(gpu::VulkanDevice& dev) {
    static World w;
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    constexpr int kX0 = 60, kY0 = 60, kZ = 31, kNX = 7, kNY = 4; // 28 склепов
    for (int x = kX0 - 1; x <= kX0 + 2 * kNX - 1; ++x)
        for (int y = kY0 - 1; y <= kY0 + 2 * kNY - 1; ++y)
            for (int z = kZ - 1; z <= kZ + 1; ++z)
                w.grid().fill_cell(x, y, z, material_row("concrete"));
    std::vector<std::uint32_t> crypts;
    for (int j = 0; j < kNY; ++j)
        for (int i = 0; i < kNX; ++i) {
            const int x = kX0 + 2 * i, y = kY0 + 2 * j;
            w.grid().clear_cell(x, y, kZ);
            crypts.push_back(static_cast<std::uint32_t>(macro_index(x, y, kZ)));
        }
    auto fill = [&](std::uint32_t ci, CellType body) -> CellType* {
        CellType* pg = f.ensure_page(ci, w.grid().types()[ci]);
        for (int b = 0; b < kSubVoxels; ++b) pg[b] = body;
        return pg;
    };
    // A: верхний слой — огонь, ниже — топливо.
    {
        CellType* pg = fill(crypts[0], material_row("fuel"));
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) pg[sub_bit(x, y, 7)] = material_row("fire");
    }
    fill(crypts[1], material_row("fuel"));                              // B
    fill(crypts[2], material_row("water"))[sub_bit(3, 3, 0)] = material_row("fire"); // C (огонь снизу)
    for (std::size_t k = 3; k < 3 + 24; ++k)                 // D
        fill(crypts[k], material_row("smoke"))[sub_bit(3, 3, 7)] = material_row("fire");
    crypts.resize(3 + 24);

    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    medium.wake_cells(crypts.data(), static_cast<std::uint32_t>(crypts.size()),
                      w, mirror);

    std::uint64_t substep = 0;
    for (int b = 0; b < 80; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 8, substep));
        substep += 8;
        medium.apply_readback(w, mirror);
    }
    drain_seam(dev, mirror, medium, w, substep);

    auto count = [&](std::uint32_t ci, CellType m) {
        const CellType* pg = f.page(ci);
        if (!pg)
            return (w.grid().masks()[ci].empty() &&
                    w.grid().types()[ci] == m) ? kSubVoxels : 0;
        int c = 0;
        for (int b = 0; b < kSubVoxels; ++b) c += pg[b] == m ? 1 : 0;
        return c;
    };
    const int aFuel = count(crypts[0], material_row("fuel"));
    const int aFire = count(crypts[0], material_row("fire"));
    const int aSmoke = count(crypts[0], material_row("smoke"));
    const int bFuel = count(crypts[1], material_row("fuel"));
    const int cFire = count(crypts[2], material_row("fire"));
    const int cWater = count(crypts[2], material_row("water"));
    int dFire = 0, dBurning = 0, all = 0;
    for (std::size_t k = 3; k < crypts.size(); ++k) {
        const int fk = count(crypts[k], material_row("fire"));
        dFire += fk;
        dBurning += fk > 0 ? 1 : 0;
    }
    for (const std::uint32_t ci : crypts)
        for (const CellType m : {material_row("fuel"), material_row("fire"), material_row("smoke"), material_row("water")})
            all += count(ci, m);
    const int poured = 512 * static_cast<int>(crypts.size());
    std::printf("[medium_test] transitions: A fuel %d fire %d smoke %d | "
                "B fuel %d | C fire %d water %d | D fire %d in %d crypts | "
                "atoms %d + faded %u vs %d\n",
                aFuel, aFire, aSmoke, bFuel, cFire, cWater, dFire, dBurning,
                all, medium.fade_total(), poured);
    CHECK(aFire == 0);                 // пожар догорел
    CHECK(aFuel < 448 && aSmoke > 0);  // и сжёг топливо в дым
    CHECK(bFuel == 512);               // без огня топливо не горит
    CHECK(cFire == 0 && cWater == 511); // вода гасит, сама не тратится
    CHECK(dFire == 0);                 // непокойная клетка не уснула с пламенем
    CHECK(all + static_cast<int>(medium.fade_total()) == poured); // масса ровно
    medium.destroy();
    mirror.destroy();
}

void test_carve_vs_seam(gpu::VulkanDevice& dev) {
    static World w;
    for (int x = 99; x <= 101; ++x)
        for (int y = 99; y <= 101; ++y)
            w.grid().fill_cell(x, y, 50, material_row("concrete"));
    w.grid().fill_cell(99, 100, 51, material_row("concrete"));
    w.grid().fill_cell(101, 100, 51, material_row("concrete"));
    w.grid().fill_cell(100, 99, 51, material_row("concrete"));
    w.grid().fill_cell(100, 101, 51, material_row("concrete"));
    w.grid().fill_cell(100, 100, 52, material_row("concrete"));
    const auto wCell = static_cast<std::uint32_t>(macro_index(100, 100, 51));
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    CellType* pg = f.ensure_page(wCell, w.grid().types()[wCell]);
    for (int sx = 0; sx < 8; ++sx)
        for (int sy = 0; sy < 8; ++sy) {
            pg[sub_bit(sx, sy, 0)] = material_row("water");
            if (sx < 4) pg[sub_bit(sx, sy, 1)] = material_row("water");
        }

    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    medium.wake_cells(&wCell, 1, w, mirror);

    // Клетка живёт и пакуется каждый батч; регионы кольца полны её водой.
    std::uint64_t substep = 0;
    for (int b = 0; b < 10; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 4, substep));
        substep += 4;
        medium.apply_readback(w, mirror);
    }

    {
        int pre = 0;
        const CellType* pp2 = f.page(wCell);
        for (int b4 = 0; b4 < kSubVoxels; ++b4)
            if (pp2 && pp2[b4] == material_row("water")) ++pre;
        std::printf("[medium_test]   pre-carve W water %d\n", pre);
    }
    // КАРВ между паком и применением: CPU выбивает всю воду (путь игры:
    // страница + wake_cells + флеш придёт следующим батчем).
    CellType* cp = f.page(wCell);
    for (int b2 = 0; b2 < kSubVoxels; ++b2)
        if (cp[b2] == material_row("water")) cp[b2] = kCellAir;
    mirror.mark_dirty(&wCell, 1);
    medium.wake_cells(&wCell, 1, w, mirror);

    for (int b3 = 0; b3 < 2; ++b3) {
        CHECK(run_batch(dev, mirror, medium, w, 0, substep));
        medium.apply_readback(w, mirror);
        int dbg = 0;
        const CellType* dp2 = f.page(wCell);
        for (int b4 = 0; b4 < kSubVoxels; ++b4)
            if (dp2 && dp2[b4] == material_row("water")) ++dbg;
        std::printf("[medium_test]   seam tail %d: W water %d, live %u\n",
                    b3, dbg, medium.live_count());
    }

    CHECK(medium.sync_world(w, mirror));
    int resurrected = 0;
    const CellType* rp = f.page(wCell);
    if (rp)
        for (int b2 = 0; b2 < kSubVoxels; ++b2)
            if (rp[b2] == material_row("water")) ++resurrected;
    std::printf("[medium_test] carve vs seam: resurrected %d\n", resurrected);
    CHECK(resurrected == 0); // выбитое НЕ воскресает стейл-швом

    {
        CellType* wp2 = f.page(wCell);
        for (int sx = 0; sx < 8; ++sx)
            for (int sy = 0; sy < 8; ++sy) {
                wp2[sub_bit(sx, sy, 0)] = material_row("water");
                if (sx < 4) wp2[sub_bit(sx, sy, 1)] = material_row("water");
            }
        mirror.mark_dirty(&wCell, 1);
        medium.wake_cells(&wCell, 1, w, mirror);
        for (int b = 0; b < 10; ++b) {
            CHECK(run_batch(dev, mirror, medium, w, 4, substep));
            substep += 4;
            medium.apply_readback(w, mirror);
        }
        static std::vector<std::uint32_t> bulk;
        bulk.clear();
        for (int cz2 = 8; cz2 <= 10 && bulk.size() < 11500; ++cz2)
            for (int cy2 = 8; cy2 < 72 && bulk.size() < 11500; ++cy2)
                for (int cx2 = 8; cx2 < 72 && bulk.size() < 11500; ++cx2) {
                    const auto ci = static_cast<std::uint32_t>(
                        macro_index(cx2, cy2, cz2));
                    f.ensure_page(ci, w.grid().types()[ci]);
                    bulk.push_back(ci);
                }
        mirror.mark_dirty(bulk.data(), bulk.size());
        CellType* cp2 = f.page(wCell);
        int carved2 = 0;
        for (int b2 = 0; b2 < kSubVoxels; ++b2)
            if (cp2[b2] == material_row("water")) { cp2[b2] = kCellAir; ++carved2; }
        mirror.mark_dirty(&wCell, 1);
        medium.wake_cells(&wCell, 1, w, mirror);
        for (int b3 = 0; b3 < 6; ++b3) {
            CHECK(run_batch(dev, mirror, medium, w, 0, substep));
            medium.apply_readback(w, mirror);
        }
        CHECK(medium.sync_world(w, mirror));
        int res2 = 0;
        const CellType* rp2 = f.page(wCell);
        if (rp2)
            for (int b2 = 0; b2 < kSubVoxels; ++b2)
                if (rp2[b2] == material_row("water")) ++res2;
        std::printf("[medium_test] carve vs backlog: carved %d, "
                    "resurrected %d\n",
                    carved2, res2);
        CHECK(res2 == 0); // затор не возвращает до-карвную воду
    }
    medium.destroy();
    mirror.destroy();
}

void cadence_build_scene(World& w, std::uint32_t& pourCell) {
    for (int x = 24; x < 34; ++x)
        for (int y = 24; y < 34; ++y) {
            w.grid().fill_cell(x, y, 4, material_row("concrete"));
            if (x == 24 || x == 33 || y == 24 || y == 33) {
                w.grid().fill_cell(x, y, 5, material_row("concrete"));
                w.grid().fill_cell(x, y, 6, material_row("concrete"));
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

void test_budget_dispatch(gpu::VulkanDevice& dev) {
    constexpr std::uint64_t kSub = 200;
    constexpr std::size_t kPoured = 128;
    std::uint64_t dig[3] = {0, 0, 0};
    std::size_t water[3] = {0, 0, 0};
    std::size_t outside[3] = {0, 0, 0};
    unsigned fade[3] = {0, 0, 0};
    // Бюджет 4 при live ~50 даёт страйд ~13 (нечётный) — окно кусает
    // сильно, траектория обязана отличаться от полного темпа.
    static World w0, w1, w2;
    World* ws[3] = {&w0, &w1, &w2};
    const std::uint32_t kBudget[3] = {0u, 4u, 4u};
    for (int r = 0; r < 3; ++r) {
        World& w = *ws[r];
        std::uint32_t pourCell = 0;
        cadence_build_scene(w, pourCell);
        static gpu::VoxelMirror mirrors[3];
        static gpu::GpuMediumPass mediums[3];
        gpu::VoxelMirror& mirror = mirrors[r];
        gpu::GpuMediumPass& medium = mediums[r];
        CHECK(mirror.init(dev));
        CHECK(mirror.upload_all(w));
        CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
        medium.set_budget(kBudget[r]);
        medium.wake_cells(&pourCell, 1, w, mirror);
        std::uint64_t substep = 0;
        while (substep < kSub) {
            CHECK(run_batch(dev, mirror, medium, w, 8, substep));
            substep += 8;
            medium.apply_readback(w, mirror);
        }
        drain_seam(dev, mirror, medium, w, substep);
        dig[r] = cadence_digest(w, &water[r], &outside[r]);
        fade[r] = medium.fade_total();
        medium.destroy();
        mirror.destroy();
    }
    std::printf("[medium_test] budget: full %016llx water %zu+%u | b4 "
                "%016llx water %zu+%u | b4' %016llx%s\n",
                static_cast<unsigned long long>(dig[0]), water[0], fade[0],
                static_cast<unsigned long long>(dig[1]), water[1], fade[1],
                static_cast<unsigned long long>(dig[2]),
                dig[1] == dig[2] ? "" : "  [BUDGET NONDETERMINISM]");
    for (int r = 0; r < 3; ++r) {
        CHECK(water[r] + fade[r] == kPoured); // масса точна под бюджетом
        CHECK(outside[r] == 0);               // заморозка не телепортирует
    }
    CHECK(dig[1] == dig[2]); // детерминизм бюджетного расписания
    CHECK(dig[0] != dig[1]); // бюджет кусает: тесный темп != полный
}

void test_rubble_settles_fast(gpu::VulkanDevice& dev) {
    static World w;
    for (int x = 40; x < 46; ++x)
        for (int y = 40; y < 46; ++y)
            w.grid().fill_cell(x, y, 30, material_row("concrete"));
    const std::uint32_t pourCell =
        static_cast<std::uint32_t>(macro_index(42, 42, 32));
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    CellType* pg = f.ensure_page(pourCell, w.grid().types()[pourCell]);
    // Узкая БАШНЯ 2x2x8: после падения на плиту обязана расползтись именно
    // СКАТОМ (перепад >= 2) — гравитация одна такой столб не разбирает.
    std::uint32_t poured = 0;
    for (int sx = 3; sx < 5; ++sx)
        for (int sy = 3; sy < 5; ++sy)
            for (int sz = 0; sz < 8; ++sz) {
                pg[sub_bit(sx, sy, sz)] = material_row("rubble");
                ++poured;
            }
    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    medium.wake_cells(&pourCell, 1, w, mirror);
    std::uint64_t substep = 0;
    std::uint32_t liveEarly = ~0u;
    std::uint32_t liveTail[3] = {~0u, ~0u, ~0u};
    for (int b = 0; b < 10; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 8, substep));
        substep += 8;
        medium.apply_readback(w, mirror);
        if (b == 6) liveEarly = medium.live_count();
        if (b >= 7) liveTail[b - 7] = medium.live_count();
    }
    std::printf("[medium_test] rubble-settle: live@7 %u, live %u/%u/%u (батчи 8..10), "
                "fade %u\n",
                liveEarly, liveTail[0], liveTail[1], liveTail[2],
                medium.fade_total());
    CHECK(liveTail[2] == 0);
    CHECK(liveTail[0] == liveTail[1] && liveTail[1] == liveTail[2]);
    CHECK(liveEarly == 0);
    drain_seam(dev, mirror, medium, w, substep);
    // Масса точна: осевшее в CPU-каноне + истаявшие одиночки == налитому.
    std::uint32_t settled = 0;
    for (int cz = 30; cz <= 33; ++cz)
        for (int cx = 40; cx < 46; ++cx)
            for (int cy = 40; cy < 46; ++cy) {
                const CellType* p = f.page(static_cast<std::size_t>(
                    macro_index(cx, cy, cz)));
                if (!p) continue;
                for (int b2 = 0; b2 < kSubVoxels; ++b2)
                    if (p[b2] == material_row("rubble")) ++settled;
            }
    CHECK(settled + medium.fade_total() == poured);
    medium.destroy();
    mirror.destroy();
}

void test_bitset_execution(gpu::VulkanDevice& dev) {
    constexpr std::uint32_t kCells = static_cast<std::uint32_t>(kMacroCells);
    static World w;
    // Плита-бассейн: борта держат воду, рыхлое оседает на плиту.
    for (int x = 40; x < 50; ++x)
        for (int y = 40; y < 50; ++y)
            w.grid().fill_cell(x, y, 30, material_row("concrete"));
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    const std::uint32_t rubbleCell =
        static_cast<std::uint32_t>(macro_index(42, 42, 32));
    const std::uint32_t waterCell =
        static_cast<std::uint32_t>(macro_index(46, 46, 32));
    CellType* rp = f.ensure_page(rubbleCell, w.grid().types()[rubbleCell]);
    CellType* wp = f.ensure_page(waterCell, w.grid().types()[waterCell]);
    for (int sx = 3; sx < 5; ++sx)
        for (int sy = 3; sy < 5; ++sy)
            for (int sz = 0; sz < 8; ++sz) {
                rp[sub_bit(sx, sy, sz)] = material_row("rubble");
                wp[sub_bit(sx, sy, sz)] = material_row("water");
            }
    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    std::uint32_t seeds[2] = {rubbleCell, waterCell};
    medium.wake_cells(seeds, 2, w, mirror);

    // Сверка производства: список-однодневка == CPU-дилатация битсета,
    // снятого ДО подтика, чей гейт его собрал.
    std::vector<std::uint32_t> bits(kCells / 32u);
    std::vector<std::uint8_t> exec(kCells);
    auto gate_check = [&](std::uint64_t& sub) {
        // Битсет B на паузе (queue idle) — вход следующего гейта.
        if (!readback(dev, medium.active_bits_buffer(), kCells / 8u,
                      bits.data()))
            return false;
        // CPU-эталон дилатации «бит мой | 7 „+"-соседей» (тор).
        auto bit_at = [&](int x, int y, int z) {
            std::uint32_t ci = static_cast<std::uint32_t>(macro_index(
                x & (kMacroDim - 1), y & (kMacroDim - 1),
                z & (kMacroDim - 1)));
            return (bits[ci >> 5] >> (ci & 31u)) & 1u;
        };
        std::uint32_t expected = 0;
        for (int z = 0; z < kMacroDim; ++z)
            for (int y = 0; y < kMacroDim; ++y)
                for (int x = 0; x < kMacroDim; ++x) {
                    std::uint32_t e = 0;
                    for (int dz = 0; dz <= 1 && !e; ++dz)
                        for (int dy = 0; dy <= 1 && !e; ++dy)
                            for (int dx = 0; dx <= 1 && !e; ++dx)
                                e |= bit_at(x + dx, y + dy, z + dz);
                    exec[macro_index(x, y, z)] =
                        static_cast<std::uint8_t>(e);
                    expected += e;
                }
        // Один подтик (в общей нумерации — закон каденса): его гейт
        // стартует ровно от B.
        if (!run_batch(dev, mirror, medium, w, 1, sub)) return false;
        sub += 1;
        std::uint32_t cnt[4] = {0};
        if (!readback(dev, medium.counters_buffer(), sizeof(cnt), cnt))
            return false;
        if (cnt[3] != expected) return false; // счёт гейта == эталону
        static std::vector<std::uint32_t> list;
        list.assign(cnt[3], 0u);
        if (cnt[3] > 0 &&
            !readback(dev, medium.exec_list_buffer(),
                      cnt[3] * sizeof(std::uint32_t), list.data()))
            return false;
        for (std::uint32_t ci : list)
            if (!exec[ci]) return false; // клетка списка вне дилатации
        return true; // счёт == |E| и все в E => равенство множеств
    };

    std::uint64_t substep = 0;
    for (int b = 0; b < 6; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 8, substep));
        substep += 8;
        medium.apply_readback(w, mirror);
        CHECK(gate_check(substep)); // внутри ещё +1 подтик сверки
        // Посреди прогона — инжект по уже осевшему рыхлому (путь
        // писателя: спящая клетка входит через run_inject битом).
        if (b == 3) medium.wake_cells(&rubbleCell, 1, w, mirror);
    }
    std::printf("[medium_test] bitset-exec: live %u, сверка 6/6 батчей\n",
                medium.live_count());
    medium.destroy();
    mirror.destroy();
}

void test_recarve_no_floating(gpu::VulkanDevice& dev) {
    static World w;
    for (int x = 60; x < 66; ++x)
        for (int y = 60; y < 66; ++y)
            w.grid().fill_cell(x, y, 30, material_row("concrete"));
    const auto towerCell = static_cast<std::uint32_t>(macro_index(62, 62, 32));
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    CellType* pg = f.ensure_page(towerCell, w.grid().types()[towerCell]);
    std::uint32_t poured = 0;
    for (int sx = 3; sx < 5; ++sx)
        for (int sy = 3; sy < 5; ++sy)
            for (int sz = 0; sz < 8; ++sz) {
                pg[sub_bit(sx, sy, sz)] = material_row("rubble");
                ++poured;
            }
    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    medium.wake_cells(&towerCell, 1, w, mirror);
    std::uint64_t substep = 0;
    for (int b = 0; b < 8; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 8, substep));
        substep += 8;
        medium.apply_readback(w, mirror);
    }
    drain_seam(dev, mirror, medium, w, substep);
    CHECK(medium.live_count() == 0); // куча уснула, тишина насыщена

    CHECK(run_batch(dev, mirror, medium, w, 1, substep));
    substep += 1;

    // Повторный карв: нижний слой осевшей кучи — в воздух (путь игры).
    const auto bedCell = static_cast<std::uint32_t>(macro_index(62, 62, 31));
    CellType* bp = f.page(bedCell);
    CHECK(bp != nullptr);
    std::uint32_t carved = 0;
    for (int sx = 0; sx < 8; ++sx)
        for (int sy = 0; sy < 8; ++sy)
            if (bp[sub_bit(sx, sy, 0)] == material_row("rubble")) {
                bp[sub_bit(sx, sy, 0)] = kCellAir;
                ++carved;
            }
    CHECK(carved > 0);
    mirror.mark_dirty(&bedCell, 1);
    medium.wake_cells(&bedCell, 1, w, mirror);

    for (int b = 0; b < 8; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 8, substep));
        substep += 8;
        medium.apply_readback(w, mirror);
    }
    drain_seam(dev, mirror, medium, w, substep);

    // Ни одного атома без опоры; масса точна; куча доспала.
    auto mat_at = [&](int gx, int gy, int gz) -> CellType {
        const auto ci = static_cast<std::uint32_t>(macro_index(
            (gx >> 3) & (kMacroDim - 1), (gy >> 3) & (kMacroDim - 1),
            (gz >> 3) & (kMacroDim - 1)));
        const CellType* p = f.page(ci);
        if (p) return p[sub_bit(gx & 7, gy & 7, gz & 7)];
        return w.grid().types()[ci];
    };
    int floating = 0;
    std::uint32_t settled = 0;
    for (int cz = 30; cz <= 33; ++cz)
        for (int cx = 60; cx < 66; ++cx)
            for (int cy = 60; cy < 66; ++cy) {
                const CellType* p = f.page(
                    static_cast<std::uint32_t>(macro_index(cx, cy, cz)));
                if (!p) continue;
                for (int bit = 0; bit < kSubVoxels; ++bit) {
                    if (p[bit] != material_row("rubble")) continue;
                    ++settled;
                    const int gx = cx * 8 + (bit & 7);
                    const int gy = cy * 8 + ((bit >> 3) & 7);
                    const int gz = cz * 8 + ((bit >> 6) & 7);
                    if (mat_at(gx, gy, gz - 1) == kCellAir) ++floating;
                }
            }
    std::printf("[medium_test] recarve: carved %u, settled %u, floating %d, "
                "live %u, fade %u\n",
                carved, settled, floating, medium.live_count(),
                medium.fade_total());
    CHECK(floating == 0); // висяков нет: верх упал следом
    CHECK(settled + medium.fade_total() == poured - carved);
    CHECK(medium.live_count() == 0); // и доспала обратно в ЗОМБИ-НОЛЬ
    medium.destroy();
    mirror.destroy();
}

void test_sleep_under_budget(gpu::VulkanDevice& dev) {
    static World w;
    for (int x = 40; x < 46; ++x)
        for (int y = 40; y < 46; ++y)
            w.grid().fill_cell(x, y, 30, material_row("concrete"));
    const auto pourCell = static_cast<std::uint32_t>(macro_index(42, 42, 32));
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    CellType* pg = f.ensure_page(pourCell, w.grid().types()[pourCell]);
    std::uint32_t poured = 0;
    for (int sx = 3; sx < 5; ++sx)
        for (int sy = 3; sy < 5; ++sy)
            for (int sz = 0; sz < 8; ++sz) {
                pg[sub_bit(sx, sy, sz)] = material_row("rubble");
                ++poured;
            }
    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    medium.set_budget(2);
    medium.wake_cells(&pourCell, 1, w, mirror);
    std::uint64_t substep = 0;
    std::uint32_t liveAt = ~0u;
    for (int b = 0; b < 40; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 8, substep));
        substep += 8;
        medium.apply_readback(w, mirror);
        if (b == 39) liveAt = medium.live_count();
    }
    drain_seam(dev, mirror, medium, w, substep);
    std::printf("[medium_test] sleep-under-budget: live@40 %u, fade %u\n",
                liveAt, medium.fade_total());
    CHECK(liveAt == 0);
    // Масса точна и под тесным бюджетом.
    std::uint32_t settled = 0;
    for (int cz = 30; cz <= 33; ++cz)
        for (int cx = 40; cx < 46; ++cx)
            for (int cy = 40; cy < 46; ++cy) {
                const CellType* p = f.page(
                    static_cast<std::uint32_t>(macro_index(cx, cy, cz)));
                if (!p) continue;
                for (int bit = 0; bit < kSubVoxels; ++bit)
                    if (p[bit] == material_row("rubble")) ++settled;
            }
    CHECK(settled + medium.fade_total() == poured);
    medium.destroy();
    mirror.destroy();
}

void test_full_rubble_wakes(gpu::VulkanDevice& dev) {
    static World w;
    for (int x = 70; x < 76; ++x)
        for (int y = 70; y < 76; ++y)
            w.grid().fill_cell(x, y, 29, material_row("concrete"));
    // Клетка ЦЕЛИКОМ из рабла (uniform-тип, маска полна, страницы НЕТ) —
    // в воздухе, зазор в клетку до плиты.
    w.grid().fill_cell(72, 72, 31, material_row("rubble"));
    const auto monoCell = static_cast<std::uint32_t>(macro_index(72, 72, 31));
    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    medium.wake_cells(&monoCell, 1, w, mirror);
    std::uint64_t substep = 0;
    for (int b = 0; b < 14; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 8, substep));
        substep += 8;
        medium.apply_readback(w, mirror);
    }
    drain_seam(dev, mirror, medium, w, substep);
    // Монолит высыпался: в исходной клетке рыхлого не осталось (или
    // остался осевший низ), НИЖЕ появилось, всё на опоре, куча доспала.
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    std::uint32_t inMono = 0, below = 0, total = 0;
    for (int cz = 29; cz <= 32; ++cz)
        for (int cx = 70; cx < 76; ++cx)
            for (int cy = 70; cy < 76; ++cy) {
                const auto ci =
                    static_cast<std::uint32_t>(macro_index(cx, cy, cz));
                const CellType* p = f.page(ci);
                if (!p) {
                    // uniform-клетка: рыхлый монолит без страницы
                    if (w.grid().types()[ci] == material_row("rubble") &&
                        w.grid().masks()[ci].full()) {
                        total += static_cast<std::uint32_t>(kSubVoxels);
                        if (ci == monoCell)
                            inMono += static_cast<std::uint32_t>(kSubVoxels);
                    }
                    continue;
                }
                for (int bit = 0; bit < kSubVoxels; ++bit)
                    if (p[bit] == material_row("rubble")) {
                        ++total;
                        if (ci == monoCell) ++inMono;
                        if (cz == 30) ++below;
                    }
            }
    std::printf("[medium_test] full-rubble: total %u, в монолите %u, ниже "
                "%u, live %u, fade %u\n",
                total, inMono, below, medium.live_count(),
                medium.fade_total());
    CHECK(below > 0);            // рыхлое ВЫСЫПАЛОСЬ вниз
    CHECK(inMono < 512);         // монолит перестал быть монолитом
    CHECK(total + medium.fade_total() == 512); // масса точна
    CHECK(medium.live_count() == 0);           // и доспал (зомби-ноль)
    medium.destroy();
    mirror.destroy();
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
                w.grid().fill_cell(x, y, z, material_row("concrete"));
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
        w.grid().fill_cell(kPadX, kPadY, z, material_row("concrete"));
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
    std::printf("[medium_test] page-req: канал — запрошено %llu, взято %llu "
                "(кап %u), раскрыто %llu страниц за %u кадров\n",
                static_cast<unsigned long long>(medium.page_req_asked()),
                static_cast<unsigned long long>(medium.page_req_taken()),
                gpu::GpuMediumPass::kPageReqCap,
                static_cast<unsigned long long>(medium.page_req_pages()),
                medium.page_req_frames());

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
    CHECK(medium.page_req_asked() > 0);
    CHECK(medium.page_req_taken() > 0);
    // А ЭТОТ — про лечение: по адресам канала реально выделены страницы.
    CHECK(medium.page_req_pages() > 0);
    // (б) МАТЕРИЯ НЕ ВСТАЛА КОЛОМ.
    CHECK(frontAt[0] < kTop);       // пошла
    // Отсечки разнесены на 12 кадров > kRbRegions: между ними применены
    // свежие снимки, и при живом падении второй обязан быть глубже СТРОГО.
    CHECK(frontAt[1] < frontAt[0]);
    CHECK(frontAt[2] <= kTop - 20);
    medium.destroy();
    mirror.destroy();
}

void test_pack_carries_changed_only(gpu::VulkanDevice& dev) {
    static World w;
    // Плита + БАШНЯ 2x2x8 (форма test_rubble_settles_fast, свой угол тора).
    for (int x = 104; x < 110; ++x)
        for (int y = 104; y < 110; ++y)
            w.grid().fill_cell(x, y, 60, material_row("concrete"));
    const auto towerCell =
        static_cast<std::uint32_t>(macro_index(106, 106, 62));
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    CellType* pg = f.ensure_page(towerCell, w.grid().types()[towerCell]);
    std::uint32_t poured = 0;
    for (int sx = 3; sx < 5; ++sx)
        for (int sy = 3; sy < 5; ++sy)
            for (int sz = 0; sz < 8; ++sz) {
                pg[sub_bit(sx, sy, sz)] = material_row("rubble");
                ++poured;
            }

    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    medium.wake_cells(&towerCell, 1, w, mirror);

    std::uint64_t substep = 0;
    std::uint32_t sumScan = 0, sumCarried = 0, maxCarried = 0, quietFrames = 0;
    std::uint32_t peakScan = 0;
    for (int b = 0; b < 24; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 4, substep));
        substep += 4;
        medium.apply_readback(w, mirror);
        const std::uint32_t scan = medium.apply_window();
        const std::uint32_t carried = medium.apply_carried();
        sumScan += scan;
        sumCarried += carried;
        if (carried > maxCarried) maxCarried = carried;
        if (scan > peakScan) peakScan = scan;
        if (scan > 0 && carried == 0) ++quietFrames;
    }
    drain_seam(dev, mirror, medium, w, substep);

    // Масса точна: осевшее в CPU-каноне + истаявшие == налитому. Этот чек
    // ловит мутацию «бит не ставится» — тогда канон не получает НИЧЕГО.
    std::uint32_t settled = 0;
    for (int cz = 60; cz <= 63; ++cz)
        for (int cx = 104; cx < 110; ++cx)
            for (int cy = 104; cy < 110; ++cy) {
                const CellType* p = f.page(static_cast<std::size_t>(
                    macro_index(cx, cy, cz)));
                if (!p) continue;
                for (int b2 = 0; b2 < kSubVoxels; ++b2)
                    if (p[b2] == material_row("rubble")) ++settled;
            }
    const bool mirrorAgrees = mirror.verify(w);
    std::printf("[medium_test] pack-dirty: окно %u (пик %u), нагрузка %u "
                "(%.1f%% от окна, макс %u), тихих кадров без нагрузки %u, "
                "осело %u + fade %u из %u, зеркало %s\n",
                sumScan, peakScan, sumCarried,
                sumScan ? 100.0 * double(sumCarried) / double(sumScan) : 0.0,
                maxCarried, quietFrames, settled, medium.fade_total(), poured,
                mirrorAgrees ? "СОГЛАСНО" : "РАСХОДИТСЯ");
    CHECK(maxCarried > 0);        // пак вообще возит, когда материя едет
    CHECK(quietFrames > 0);       // ЗАКОН: жива, но не менялась = НОЛЬ байт
    CHECK(sumCarried * 2 < sumScan); // доля ниже половины (замер: 11-31%)
    CHECK(mirrorAgrees);          // канон бит-в-бит как при полном паке
    CHECK(settled + medium.fade_total() == poured);
    CHECK(medium.live_count() == 0); // и лавина доспала (зомби-ноль)
    medium.destroy();
    mirror.destroy();
}

int seam_aggregate_mismatches(World& w, int lo, int hi, int z0, int z1,
                              int* harmCells) {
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
                if (harmCells && mf.harm[ci] != 0u) ++*harmCells;
            }
    return bad;
}

int seam_mass_run(gpu::VulkanDevice& dev, gpu::VoxelMirror& mirror,
                  gpu::GpuMediumPass& medium, GravityRegime reg,
                  std::uint32_t subPerFrame, CellType mat = material_row("water"),
                  int* aggBad = nullptr, int* harmCells = nullptr,
                  std::size_t* litPages = nullptr,
                  std::uint32_t* remoteMax = nullptr,
                  int* remoteLit = nullptr) {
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
            w.grid().fill_cell(c[0], c[1], c[2], material_row("glass"));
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
    // Поле излучателей, которое ничего не знает (всё темно): в долг света
    // шов обязан отдать ровно страницы с излучателем — пометку пака.
    static std::vector<CellType> dark(kMacroCells, 0);
    std::vector<std::uint32_t> lit;
    constexpr int kFrames = 60;
    std::uint64_t substep = 0;
    int torn = 0, lo = 0, hi = 0;
    for (int fr = 0; fr < kFrames; ++fr) {
        CHECK(run_batch(dev, mirror, medium, w, subPerFrame, substep));
        substep += subPerFrame;
        lit.clear();
        medium.apply_readback(w, mirror, nullptr, &lit, dark.data());
        if (litPages) *litPages += lit.size();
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
        std::vector<std::size_t> remoteCells;
        for (int dz = -16; dz <= 16; ++dz)
            for (int dy = -16; dy <= 16; ++dy)
                for (int dx = -16; dx <= 16; ++dx) {
                    const auto ci = static_cast<std::size_t>(
                        macro_index(kC + dx, kC + dy, kC + dz));
                    if (f.remote(ci)) remoteCells.push_back(ci);
                }
        CHECK(medium.sync_world(w, mirror));
        if (remoteLit)
            for (std::size_t ci : remoteCells)
                if (const CellType* p = f.page(ci))
                    for (int b2 = 0; b2 < kSubVoxels; ++b2)
                        if (material_emits_light(p[b2])) ++*remoteLit;
        *aggBad = seam_aggregate_mismatches(w, kC - 16, kC + 16, kC - 16,
                                            kC + 16, harmCells);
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
        int badW = -1, badA = -1, harmA = 0;
        std::size_t litW = 0, litA = 0;
        std::uint32_t remoteW = 0, remoteA = 0;
        int remoteLitA = 0;
        CHECK(seam_mass_run(dev, mirror, medium, GravityRegime::NegZ, 8,
                            material_row("water"), &badW, nullptr, &litW, &remoteW) == 0);
        CHECK(seam_mass_run(dev, mirror, medium, GravityRegime::NegZ, 8,
                            material_row("acid"), &badA, &harmA, &litA, &remoteA,
                            &remoteLitA) == 0);
        std::printf("[medium_test] snapshot: агрегаты шва против закона CPU — "
                    "вода %d расхождений, кислота %d (клеток с уроном %d); "
                    "долг света: вода %zu, кислота %zu страниц; страниц у "
                    "автомата: вода до %u, кислота до %u, излучателей в них %d\n",
                    badW, badA, harmA, litW, litA, remoteW, remoteA, remoteLitA);
        CHECK(remoteW > 0);
        CHECK(remoteLitA == 0);
        CHECK(badW == 0);
        CHECK(badA == 0);
        CHECK(harmA > 0);  // путь урона пройден
        CHECK(litW == 0);  // тёмная вода свету ничего не должна
        CHECK(litA > 0);   // светящаяся кислота — должна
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
            w.grid().fill_cell(x, y, kFloorZ, material_row("glass"));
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

void test_falling_is_not_geometry(gpu::VulkanDevice& dev) {
    static World w;
    for (int x = 68; x < 77; ++x)
        for (int y = 68; y < 77; ++y)
            w.grid().fill_cell(x, y, 20, material_row("concrete"));
    const auto originA = static_cast<std::uint32_t>(macro_index(72, 72, 23));
    const auto transitA = static_cast<std::uint32_t>(macro_index(72, 72, 22));
    const auto landA = static_cast<std::uint32_t>(macro_index(72, 72, 21));
    const auto originB = static_cast<std::uint32_t>(macro_index(100, 100, 40));
    constexpr std::uint32_t kTower = 2 * 2 * 8;
    auto seed_tower = [&](int cx, int cy, int cz) {
        CellType* pg = materialize_sub_page(
            w, static_cast<std::size_t>(macro_index(cx, cy, cz)));
        for (int sx = 3; sx < 5; ++sx)
            for (int sy = 3; sy < 5; ++sy)
                for (int sz = 0; sz < 8; ++sz) {
                    pg[sub_bit(sx, sy, sz)] = material_row("rubble");
                    w.grid().mask(cx, cy, cz).set(sub_bit(sx, sy, sz));
                }
    };
    seed_tower(72, 72, 23);
    const int kWitnessBit = sub_bit(0, 0, 7);
    materialize_sub_page(w, macro_index(72, 72, 21))[kWitnessBit] =
        material_row("concrete");
    seed_tower(100, 100, 40);
    const SubField<CellType>& f =
        *w.subfields().find<CellType>(kSubMaterialName);

    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));

    std::uint64_t substep = 0;
    std::vector<std::uint32_t> changed;
    std::uint32_t recTotal = 0, recOrigin = 0, recTransit = 0, recLand = 0;
    std::uint32_t originNow = 0;
    std::uint32_t bitsLaid = 0, bitsGone = 0; // знак записей (прибор [sreda])
    auto frame = [&](std::uint32_t n) {
        CHECK(run_batch(dev, mirror, medium, w, n, substep));
        substep += n;
        changed.clear();
        medium.apply_readback(w, mirror, &changed);
        bitsLaid += medium.apply_bits_laid();
        bitsGone += medium.apply_bits_gone();
        for (std::uint32_t c : changed) {
            ++recTotal;
            if (c == originNow) ++recOrigin;
            if (c == transitA) ++recTransit;
            if (c == landA) ++recLand;
        }
    };
    auto drain = [&] {
        for (std::uint32_t t = 0; t < gpu::GpuMediumPass::kRbRegions + 1; ++t)
            frame(0);
        changed.clear();
        CHECK(medium.sync_world(w, mirror, &changed));
        CHECK(changed.empty());
    };

    originNow = originA;
    medium.wake_cells(&originA, 1, w, mirror);
    for (int b = 0; b < 30; ++b) frame(4);
    drain();
    int laid = 0, lawBreak = 0;
    for (int cz = 20; cz <= 24; ++cz)
        for (int cx = 68; cx < 77; ++cx)
            for (int cy = 68; cy < 77; ++cy) {
                const std::size_t ci =
                    static_cast<std::size_t>(macro_index(cx, cy, cz));
                const CellType* p = f.page(ci);
                if (!p) continue;
                const SubMask& m = w.grid().masks()[ci];
                for (int bit = 0; bit < kSubVoxels; ++bit) {
                    const bool solid = p[bit] != kCellAir &&
                        material_phase(p[bit]) == MatPhase::Solid;
                    // Закон маски автомата — про подвижное и про пустоту;
                    // статика судится отдельно (свидетель ниже).
                    const bool automatons =
                        p[bit] == kCellAir || material_is_medium(p[bit]);
                    if (automatons && m.test(bit) != solid) ++lawBreak;
                    if (p[bit] == material_row("rubble")) ++laid;
                }
            }
    const bool witnessIntact =
        f.page(landA) != nullptr &&
        f.page(landA)[kWitnessBit] == material_row("concrete") &&
        !w.grid().masks()[landA].test(kWitnessBit);
    const std::uint32_t fadeA = medium.fade_total();
    const bool mirrorAgrees = mirror.verify(w);
    std::printf("[medium_test] падающее-не-геометрия, лечь: записей масок "
                "исток %u, транзит %u, приёмник %u, прочие %u; легло %d + "
                "fade %u из %u, нарушений закона маски %d, live %u, зеркало "
                "%s\n",
                recOrigin, recTransit, recLand,
                recTotal - recOrigin - recTransit - recLand, laid, fadeA,
                kTower, lawBreak, medium.live_count(),
                mirrorAgrees ? "СОГЛАСНО" : "РАСХОДИТСЯ");
    CHECK(recTransit == 0);  // ЗАКОН: летящее масок не пишет
    CHECK(recOrigin >= 1);   // ход гасит бит истока...
    CHECK(w.grid().masks()[originA].empty()); // ...и гасит его до конца
    CHECK(recLand >= 1);     // улёгшееся стало геометрией
    CHECK(lawBreak == 0);    // в спящей округе бит ⟺ подвижное твёрдое
    CHECK(witnessIntact);    // статику без бита автомат не трогает
    CHECK(laid + static_cast<int>(fadeA) == static_cast<int>(kTower));
    CHECK(medium.live_count() == 0); // округа спит: зрелость не будит
    CHECK(mirrorAgrees);     // маска зрелости доехала до канона
    // Знак: ушло ровно столько битов, сколько стояло в истоке, и легло ровно
    // столько, сколько атомов в куче — ни одного бита мимо этих двух событий.
    CHECK(bitsGone == kTower);
    CHECK(static_cast<int>(bitsLaid) == laid);

    recTotal = recOrigin = 0;
    bitsLaid = bitsGone = 0;
    originNow = originB;
    medium.wake_cells(&originB, 1, w, mirror);
    for (int b = 0; b < 40; ++b) frame(4);
    drain();
    int flying = 0, nearOrigin = 0, maskedCells = 0;
    for (int cz = 0; cz < kMacroDim; ++cz)
        for (int cx = 92; cx < 109; ++cx)
            for (int cy = 92; cy < 109; ++cy) {
                const std::size_t ci =
                    static_cast<std::size_t>(macro_index(cx, cy, cz));
                if (!w.grid().masks()[ci].empty()) ++maskedCells;
                const CellType* p = f.page(ci);
                if (!p) continue;
                for (int bit = 0; bit < kSubVoxels; ++bit) {
                    if (p[bit] != material_row("rubble")) continue;
                    ++flying;
                    if (cz >= 38 && cz <= 40) ++nearOrigin;
                }
            }
    const std::uint32_t fadeB = medium.fade_total() - fadeA;
    std::printf("[medium_test] падающее-не-геометрия, вечное падение: записей "
                "масок исток %u, прочие %u; летит %d + fade %u из %u, у "
                "истока %d, клеток с битами в колонне %d, live %u\n",
                recOrigin, recTotal - recOrigin, flying, fadeB, kTower,
                nearOrigin, maskedCells, medium.live_count());
    CHECK(recOrigin >= 1);            // исток отдал биты
    CHECK(recTotal == recOrigin);     // ЗАКОН: больше масок не писал никто
    CHECK(nearOrigin == 0);           // материя действительно ушла
    CHECK(flying + static_cast<int>(fadeB) == static_cast<int>(kTower));
    CHECK(maskedCells == 0);          // и геометрии по пути не оставила
    CHECK(bitsGone == kTower && bitsLaid == 0); // ушло всё, не легло ничего
    CHECK(medium.live_count() > 0);   // падает до сих пор
    medium.destroy();
    mirror.destroy();
}

// Один сабмит с ожиданием — команды пишет вызывающий через рекордер.
template <typename RecordFn>
bool stand_submit(const gpu::VulkanDevice& dev, RecordFn record) {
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
        record(cmd);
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

void test_bitmask_gate_stand(gpu::VulkanDevice& dev) {
    constexpr std::uint32_t kCells = static_cast<std::uint32_t>(kMacroCells);
    constexpr std::uint32_t kWords = kCells / 32u;
    constexpr std::uint32_t kGateGroups = kCells / 64u; // 32768
    // Режимы — зеркало bitmask_stand.comp.
    constexpr std::uint32_t kStPrepare = 0, kStGate = 1, kStFinalize = 2,
                            kStWorkList = 3, kStWorkDense = 4, kStGate32 = 5;
    // Прогрев прогоняет пайплайн/кэши, замер делится на kIters.
    constexpr std::uint32_t kWarm = 4, kIters = 32;

    // Замер без таймстампов — не замер: машина без них не даёт числа
    // решению «форма А или Б», это красный, как и машина без GPU.
    CHECK(dev.graphicsTimestampValidBits != 0);

    // --- буферы стенда ---
    gpu::VulkanBuffer listBuf, cntBuf, outBuf;
    CHECK(listBuf.create_device_local_empty(
        dev, kCells * 4ull, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        "bitmask-stand list"));
    CHECK(cntBuf.create_device_local_empty(
        dev, 4 * sizeof(std::uint32_t),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
            | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT
            | VK_BUFFER_USAGE_TRANSFER_SRC_BIT
            | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        "bitmask-stand counters"));
    CHECK(outBuf.create_device_local_empty(
        dev, kCells * 4ull,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT
            | VK_BUFFER_USAGE_TRANSFER_SRC_BIT
            | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        "bitmask-stand out"));

    // --- дескрипторы: 4 storage-биндинга одним сетом ---
    VkDescriptorSetLayoutBinding binds[4]{};
    for (std::uint32_t b = 0; b < 4; ++b) {
        binds[b].binding = b;
        binds[b].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        binds[b].descriptorCount = 1;
        binds[b].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo slci{};
    slci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    slci.bindingCount = 4;
    slci.pBindings = binds;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    CHECK(vkCreateDescriptorSetLayout(dev.device, &slci, nullptr, &setLayout)
          == VK_SUCCESS);
    VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4};
    VkDescriptorPoolCreateInfo dpci{};
    dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.maxSets = 1;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes = &poolSize;
    VkDescriptorPool descPool = VK_NULL_HANDLE;
    CHECK(vkCreateDescriptorPool(dev.device, &dpci, nullptr, &descPool)
          == VK_SUCCESS);
    VkDescriptorSetAllocateInfo dsai{};
    dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsai.descriptorPool = descPool;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &setLayout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    CHECK(vkAllocateDescriptorSets(dev.device, &dsai, &set) == VK_SUCCESS);
    auto bind_buffer = [&](std::uint32_t binding, VkBuffer buf) {
        VkDescriptorBufferInfo info{buf, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet wr{};
        wr.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wr.dstSet = set;
        wr.dstBinding = binding;
        wr.descriptorCount = 1;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        wr.pBufferInfo = &info;
        vkUpdateDescriptorSets(dev.device, 1, &wr, 0, nullptr);
    };
    bind_buffer(1, listBuf.buffer);
    bind_buffer(2, cntBuf.buffer);
    bind_buffer(3, outBuf.buffer);

    // --- пайплайн из bitmask_stand.comp.spv (скелет — create_pipeline
    // боевого пасса; push = uvec4, x = режим) ---
    VkPipelineLayout pipeLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    {
        std::string spv = GIGA_SHADER_DIR;
        spv += "/bitmask_stand.comp.spv";
        std::FILE* f = std::fopen(spv.c_str(), "rb");
        CHECK(f != nullptr);
        std::vector<char> code;
        if (f) {
            std::fseek(f, 0, SEEK_END);
            long n = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
            code.resize(static_cast<std::size_t>(n));
            CHECK(std::fread(code.data(), 1, code.size(), f) == code.size());
            std::fclose(f);
        }
        VkShaderModuleCreateInfo smci{};
        smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        smci.codeSize = code.size();
        smci.pCode = reinterpret_cast<const std::uint32_t*>(code.data());
        VkShaderModule mod = VK_NULL_HANDLE;
        CHECK(vkCreateShaderModule(dev.device, &smci, nullptr, &mod)
              == VK_SUCCESS);
        VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0,
                                4 * sizeof(std::uint32_t)};
        VkPipelineLayoutCreateInfo plci{};
        plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &setLayout;
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pcr;
        CHECK(vkCreatePipelineLayout(dev.device, &plci, nullptr, &pipeLayout)
              == VK_SUCCESS);
        VkComputePipelineCreateInfo cpci{};
        cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cpci.stage.module = mod;
        cpci.stage.pName = "main";
        cpci.layout = pipeLayout;
        CHECK(vkCreateComputePipelines(dev.device, VK_NULL_HANDLE, 1, &cpci,
                                       nullptr, &pipeline)
              == VK_SUCCESS);
        vkDestroyShaderModule(dev.device, mod, nullptr);
    }

    // --- таймстампы: свой пул на 2 запроса; MoltenVK-урок gpu_timer.h —
    // доверять суммарному интервалу, не пер-диспатчным срезам ---
    VkQueryPool queryPool = VK_NULL_HANDLE;
    VkQueryPoolCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = 2;
    CHECK(vkCreateQueryPool(dev.device, &qci, nullptr, &queryPool)
          == VK_SUCCESS);
    const double periodNs = dev.props.limits.timestampPeriod;
    const std::uint64_t tsMask =
        dev.graphicsTimestampValidBits >= 64
            ? ~0ull
            : ((1ull << dev.graphicsTimestampValidBits) - 1ull);

    std::printf("[bitmask-stand] warm %u, iters %u; maxWG %u/%u/%u, "
                "ts period %.3f ns\n",
                kWarm, kIters, dev.props.limits.maxComputeWorkGroupCount[0],
                dev.props.limits.maxComputeWorkGroupCount[1],
                dev.props.limits.maxComputeWorkGroupCount[2], periodNs);

    auto push_mode = [&](VkCommandBuffer cmd, std::uint32_t mode) {
        std::uint32_t pc[4] = {mode, 0, 0, 0};
        vkCmdPushConstants(cmd, pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                           sizeof(pc), pc);
    };
    auto barrier = [](VkCommandBuffer cmd) {
        VkMemoryBarrier mb{};
        mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT
                           | VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
                                 | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
                             0, 1, &mb, 0, nullptr, 0, nullptr);
    };
    enum StandForm { kFormA, kFormA2, kFormB };
    auto iter_form_a = [&](VkCommandBuffer cmd, bool wordGate) {
        push_mode(cmd, kStPrepare);
        vkCmdDispatch(cmd, 1, 1, 1);
        barrier(cmd);
        push_mode(cmd, wordGate ? kStGate32 : kStGate);
        vkCmdDispatch(cmd, wordGate ? kWords / 64u : kGateGroups, 1, 1);
        barrier(cmd);
        push_mode(cmd, kStFinalize);
        vkCmdDispatch(cmd, 1, 1, 1);
        barrier(cmd);
        push_mode(cmd, kStWorkList);
        vkCmdDispatchIndirect(cmd, cntBuf.buffer, 0);
        barrier(cmd);
    };
    // Один «подтик» формы Б: плотный диспатч воркгруппа-на-клетку.
    auto iter_form_b = [&](VkCommandBuffer cmd) {
        push_mode(cmd, kStWorkDense);
        vkCmdDispatch(cmd, static_cast<std::uint32_t>(kMacroDim),
                      static_cast<std::uint32_t>(kMacroDim),
                      static_cast<std::uint32_t>(kMacroDim));
        barrier(cmd);
    };
    // Прогон формы: чистый uOut → прогрев → таймстампы вокруг kIters.
    auto run_form = [&](StandForm form, double& msOut) {
        bool ok = stand_submit(dev, [&](VkCommandBuffer cmd) {
            vkCmdFillBuffer(cmd, outBuf.buffer, 0, VK_WHOLE_SIZE, 0);
            VkMemoryBarrier mb{};
            mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT
                               | VK_ACCESS_SHADER_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
                                 &mb, 0, nullptr, 0, nullptr);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                                    pipeLayout, 0, 1, &set, 0, nullptr);
            auto iter = [&](VkCommandBuffer c) {
                if (form == kFormB) iter_form_b(c);
                else iter_form_a(c, form == kFormA2);
            };
            for (std::uint32_t i = 0; i < kWarm; ++i) iter(cmd);
            vkCmdResetQueryPool(cmd, queryPool, 0, 2);
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                queryPool, 0);
            for (std::uint32_t i = 0; i < kIters; ++i) iter(cmd);
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                queryPool, 1);
        });
        CHECK(ok);
        std::uint64_t ts[2] = {0, 0};
        CHECK(vkGetQueryPoolResults(dev.device, queryPool, 0, 2, sizeof(ts),
                                    ts, sizeof(ts[0]),
                                    VK_QUERY_RESULT_64_BIT
                                        | VK_QUERY_RESULT_WAIT_BIT)
              == VK_SUCCESS);
        msOut = static_cast<double>(((ts[1] & tsMask) - (ts[0] & tsMask))
                                    & tsMask)
                * periodNs / 1.0e6 / kIters;
    };
    // Сверка множества исполненных: uOut == (kWarm+kIters | 0) поклеточно.
    auto verify_out = [&](const std::vector<std::uint8_t>& exec) {
        static std::vector<std::uint32_t> out;
        out.assign(kCells, 0xFFFFFFFFu);
        if (!readback(dev, outBuf.buffer, kCells * 4ull, out.data())) return false;
        for (std::uint32_t ci = 0; ci < kCells; ++ci)
            if (out[ci] != (exec[ci] ? kWarm + kIters : 0u)) return false;
        return true;
    };

    // --- сценарии ---
    struct Scenario {
        const char* name;
        std::uint32_t seeds; // 0 = пусто, ~0 = полный, иначе — счёт
        bool hump;
    };
    const Scenario scenarios[4] = {
        {"пусто   ", 0u, false},
        {"типичный", 2048u, false},
        {"горб    ", 0u, true},
        {"полный  ", ~0u, false},
    };
    std::vector<std::uint32_t> bits(kWords);
    std::vector<std::uint8_t> exec(kCells);
    for (const Scenario& sc : scenarios) {
        std::fill(bits.begin(), bits.end(), 0u);
        if (sc.seeds == ~0u) {
            std::fill(bits.begin(), bits.end(), 0xFFFFFFFFu);
        } else if (sc.hump) {
            for (int z = 40; z < 69; ++z)
                for (int y = 40; y < 69; ++y)
                    for (int x = 40; x < 69; ++x) {
                        std::uint32_t ci = static_cast<std::uint32_t>(
                            macro_index(x, y, z));
                        bits[ci >> 5] |= 1u << (ci & 31u);
                    }
        } else {
            // Рассев мультипликативным хешем — детерминирован, без ГСЧ.
            for (std::uint32_t k = 0; k < sc.seeds; ++k) {
                std::uint32_t ci = (k * 2654435761u) % kCells;
                bits[ci >> 5] |= 1u << (ci & 31u);
            }
        }
        // CPU-эталон предиката «бит мой | 7 „+"-соседей» (тор).
        std::uint32_t active = 0, expected = 0;
        auto bit_at = [&](int x, int y, int z) {
            std::uint32_t ci = static_cast<std::uint32_t>(macro_index(
                x & (kMacroDim - 1), y & (kMacroDim - 1),
                z & (kMacroDim - 1)));
            return (bits[ci >> 5] >> (ci & 31u)) & 1u;
        };
        for (int z = 0; z < kMacroDim; ++z)
            for (int y = 0; y < kMacroDim; ++y)
                for (int x = 0; x < kMacroDim; ++x) {
                    std::uint32_t ci =
                        static_cast<std::uint32_t>(macro_index(x, y, z));
                    active += bit_at(x, y, z);
                    std::uint32_t e = 0;
                    for (int dz = 0; dz <= 1 && !e; ++dz)
                        for (int dy = 0; dy <= 1 && !e; ++dy)
                            for (int dx = 0; dx <= 1 && !e; ++dx)
                                e |= bit_at(x + dx, y + dy, z + dz);
                    exec[ci] = static_cast<std::uint8_t>(e);
                    expected += e;
                }

        gpu::VulkanBuffer bitsBuf;
        CHECK(bitsBuf.create_device_local(dev, bits.data(), kWords * 4ull,
                                          VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                          "bitmask-stand bits"));
        bind_buffer(0, bitsBuf.buffer);

        double msA = 0.0, msA2 = 0.0, msB = 0.0;
        // Счёт компактации гейта == CPU-эталону (последняя итерация
        // оставила его в uCnt[3]) — у ОБЕИХ компактирующих форм.
        std::uint32_t cnt[4] = {0, 0, 0, 0};
        run_form(kFormA, msA);
        CHECK(readback(dev, cntBuf.buffer, sizeof(cnt), cnt));
        CHECK(cnt[3] == expected);
        CHECK(verify_out(exec));
        run_form(kFormA2, msA2);
        CHECK(readback(dev, cntBuf.buffer, sizeof(cnt), cnt));
        CHECK(cnt[3] == expected);
        CHECK(verify_out(exec));
        run_form(kFormB, msB);
        CHECK(verify_out(exec));

        std::printf("[bitmask-stand] %s: A %8.3f | А2-слово %8.3f | Б "
                    "%8.3f мс/подтик (active %u, exec %u)\n",
                    sc.name, msA, msA2, msB, active, expected);
        bitsBuf.destroy(dev);
    }

    vkDestroyQueryPool(dev.device, queryPool, nullptr);
    vkDestroyPipeline(dev.device, pipeline, nullptr);
    vkDestroyPipelineLayout(dev.device, pipeLayout, nullptr);
    vkDestroyDescriptorPool(dev.device, descPool, nullptr);
    vkDestroyDescriptorSetLayout(dev.device, setLayout, nullptr);
    outBuf.destroy(dev);
    cntBuf.destroy(dev);
    listBuf.destroy(dev);
}

void test_collapse_cursor(gpu::VulkanDevice& dev) {
    {
        CellType page[kSubVoxels];
        std::fill_n(page, kSubVoxels, kCellAir);
        CHECK(SubField<CellType>::is_page_uniform(page));
        std::fill_n(page, kSubVoxels, material_row("water"));
        CHECK(SubField<CellType>::is_page_uniform(page));
        for (int pos : {0, 1, 2, 3, 508, 509, 510, 511}) {
            std::fill_n(page, kSubVoxels, material_row("concrete"));
            page[pos] = material_row("plaster");
            CHECK(!SubField<CellType>::is_page_uniform(page));
        }

        StainRGB spage[kSubVoxels];
        std::fill_n(spage, kSubVoxels, StainRGB{});
        CHECK(SubField<StainRGB>::is_page_uniform(spage));
        for (int pos : {0, 7, 8, 511}) {
            std::fill_n(spage, kSubVoxels, StainRGB{});
            spage[pos] = kStainBlood;
            CHECK(!SubField<StainRGB>::is_page_uniform(spage));
        }
    }

    {
        static World w;
        std::uint32_t pourCell = 0;
        cadence_build_scene(w, pourCell);
        const auto heldAir =
            static_cast<std::uint32_t>(macro_index(23, 29, 7));

        // Зона Б: башня рыхлого на далёкой плите (блок 10,10,10) — осядет и
        // уснёт, после чего курсор обязан схлопнуть её воздух (rubbleAir).
        for (int x = 80; x < 86; ++x)
            for (int y = 80; y < 86; ++y)
                w.grid().fill_cell(x, y, 80, material_row("concrete"));
        const auto rubbleCell =
            static_cast<std::uint32_t>(macro_index(82, 82, 82));
        const auto rubbleAir =
            static_cast<std::uint32_t>(macro_index(82, 82, 88));
        SubField<CellType>& f =
            w.subfields().get_or_create<CellType>(kSubMaterialName);
        CellType* rpg = f.ensure_page(rubbleCell, w.grid().types()[rubbleCell]);
        for (int sx = 3; sx < 5; ++sx)
            for (int sy = 3; sy < 5; ++sy)
                for (int sz = 0; sz < 8; ++sz)
                    rpg[sub_bit(sx, sy, sz)] = material_row("rubble");

        for (int x = 50; x <= 52; ++x)
            w.grid().fill_cell(x, 50, 50, material_row("concrete"));
        const auto sZero = static_cast<std::uint32_t>(macro_index(50, 50, 50));
        const auto sPartial =
            static_cast<std::uint32_t>(macro_index(51, 50, 50));
        const auto sFull = static_cast<std::uint32_t>(macro_index(52, 50, 50));
        stain_paint(w, 50 * 8 + 1, 50 * 8 + 1, 50 * 8 + 1, kStainBlood);
        SubField<StainRGB>* stains =
            w.subfields().find<StainRGB>(kStainFieldName);
        if (stains && stains->paged(sZero))
            stains->page(sZero)[sub_bit(1, 1, 1)] = StainRGB{};
        stain_paint(w, 51 * 8 + 1, 50 * 8 + 1, 50 * 8 + 1, kStainBlood);
        for (int sz = 0; sz < 8; ++sz)
            for (int sy = 0; sy < 8; ++sy)
                for (int sx = 0; sx < 8; ++sx)
                    stain_paint(w, 52 * 8 + sx, 50 * 8 + sy, 50 * 8 + sz,
                                kStainBlood);

        static gpu::VoxelMirror mirror;
        CHECK(mirror.init(dev));
        CHECK(mirror.upload_all(w));
        static gpu::GpuMediumPass medium;
        CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));

        const std::uint32_t seeds[2] = {pourCell, rubbleCell};
        medium.wake_cells(seeds, 2, w, mirror);

        std::uint64_t substep = 0;
        // Фаза 1: 96 подтиков — башня Б оседает и засыпает, лужа А жива.
        for (int b = 0; b < 12; ++b) {
            CHECK(run_batch(dev, mirror, medium, w, 8, substep));
            substep += 8;
            medium.apply_readback(w, mirror);
        }
        const PageAuditStats auditBefore = audit_sub_pages(w);
        CHECK(f.paged(heldAir));
        CHECK(auditBefore.uniform_paged > 0u);

        // Фаза 2: 1024 подтика = полный оборот курсора по всему тору 128³.
        for (int b = 0; b < 128; ++b) {
            CHECK(run_batch(dev, mirror, medium, w, 8, substep));
            substep += 8;
            medium.apply_readback(w, mirror);
        }
        drain_seam(dev, mirror, medium, w, substep);

        const PageAuditStats auditAfter = audit_sub_pages(w);
        std::size_t uniformOutsidePool = 0;
        for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
            const CellType* pg = f.page(ci);
            if (!pg || !SubField<CellType>::is_page_uniform(pg) ||
                !uniform_mask(w.grid().masks()[ci]))
                continue;
            const int cx = static_cast<int>(ci % kMacroDim);
            const int cy = static_cast<int>((ci / kMacroDim) % kMacroDim);
            const int cz = static_cast<int>(ci / (kMacroDim * kMacroDim));
            const int bx = cx / kSubDim, by = cy / kSubDim, bz = cz / kSubDim;
            const bool inPoolA = (bx >= 2 && bx <= 4) && (by >= 2 && by <= 4) &&
                                 (bz == 15 || bz == 0 || bz == 1);
            if (!inPoolA) ++uniformOutsidePool;
        }
        std::printf("[medium_test] collapse-cursor: uniform_paged %zu -> %zu "
                    "(вне живого бассейна %zu), matCollapsed %llu, "
                    "stainCollapsed %llu\n",
                    auditBefore.uniform_paged, auditAfter.uniform_paged,
                    uniformOutsidePool,
                    static_cast<unsigned long long>(medium.collapse_mat_total()),
                    static_cast<unsigned long long>(
                        medium.collapse_stain_total()));
        CHECK(f.paged(heldAir));
        CHECK(!f.paged(rubbleAir));
        CHECK(medium.collapse_mat_total() > 0u);
        CHECK(medium.collapse_stain_total() == 1u);
        CHECK(stains != nullptr && !stains->paged(sZero));
        CHECK(stains != nullptr && stains->paged(sPartial));
        CHECK(stains != nullptr && stains->paged(sFull));
        CHECK(auditAfter.orphan_slots == 0u);
        CHECK(uniformOutsidePool == 0u);
        CHECK(mirror.verify(w));

        medium.destroy();
        mirror.destroy();
    }

    {
        constexpr std::uint64_t kTotalSubsteps = 200;
        const std::uint32_t ghosts[16] = {
            1000u, 1001u, 1002u, 1003u, 1004u, 1005u, 1006u, 1007u,
            300000u, 300001u, 300002u, 300003u, 300004u, 300005u, 300006u,
            300007u};
        std::uint64_t dig[2] = {0, 0};
        std::size_t water[2] = {0, 0};
        std::size_t outside[2] = {0, 0};
        std::size_t ghostAlive = 0;

        auto seed_ghosts = [&](World& w) {
            for (std::uint32_t gci : ghosts) materialize_sub_page(w, gci);
        };

        { // Каденс А: батчи по 8
            static World w;
            std::uint32_t pourCell = 0;
            cadence_build_scene(w, pourCell);
            seed_ghosts(w);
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
            CHECK(medium.collapse_mat_total() >= 16u);
            CHECK(mirror.verify(w));
            dig[0] = cadence_digest(w, &water[0], &outside[0]);
            const SubField<CellType>* f =
                w.subfields().find<CellType>(kSubMaterialName);
            for (std::uint32_t gci : ghosts)
                if (f && f->paged(gci)) ++ghostAlive;
            medium.destroy();
            mirror.destroy();
        }

        { // Каденс Б: игровой 0..4 подтика/кадр
            static World w;
            std::uint32_t pourCell = 0;
            cadence_build_scene(w, pourCell);
            seed_ghosts(w);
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
            CHECK(medium.collapse_mat_total() >= 16u);
            CHECK(mirror.verify(w));
            dig[1] = cadence_digest(w, &water[1], &outside[1]);
            const SubField<CellType>* f =
                w.subfields().find<CellType>(kSubMaterialName);
            for (std::uint32_t gci : ghosts)
                if (f && f->paged(gci)) ++ghostAlive;
            medium.destroy();
            mirror.destroy();
        }

        CHECK(water[0] > 0u);
        CHECK(water[0] == water[1]);
        CHECK(dig[0] == dig[1]);
        CHECK(ghostAlive == 0u);
    }
}

void test_move_i_kmode_fill(gpu::VulkanDevice& dev) {
    {
        static World w;
        const auto cAir = static_cast<std::uint32_t>(macro_index(10, 10, 10));
        const auto cWater = static_cast<std::uint32_t>(macro_index(12, 10, 10));
        const auto cConcEmpty =
            static_cast<std::uint32_t>(macro_index(14, 10, 10));
        const auto cPartConc =
            static_cast<std::uint32_t>(macro_index(16, 10, 10));
        const auto cPartRub =
            static_cast<std::uint32_t>(macro_index(18, 10, 10));
        const auto cOverride =
            static_cast<std::uint32_t>(macro_index(20, 10, 10));

        w.grid().set_cell(12, 10, 10, material_row("water"));
        w.grid().set_cell(14, 10, 10, material_row("concrete"));
        w.grid().set_cell(16, 10, 10, material_row("concrete"));
        for (int sz = 0; sz < 8; ++sz)
            for (int sy = 0; sy < 8; ++sy)
                for (int sx = 0; sx < 8; ++sx)
                    if (((sx ^ sy ^ sz) & 1) == 0)
                        w.grid().mask(16, 10, 10).set(sub_bit(sx, sy, sz));
        w.grid().set_cell(18, 10, 10, material_row("rubble"));
        for (int sz = 0; sz < 3; ++sz)
            for (int sy = 0; sy < 8; ++sy)
                for (int sx = 0; sx < 8; ++sx)
                    w.grid().mask(18, 10, 10).set(sub_bit(sx, sy, sz));
        w.grid().set_cell(20, 10, 10, material_row("concrete"));

        static gpu::VoxelMirror mirror;
        CHECK(mirror.init(dev));
        CHECK(mirror.upload_all(w));
        static gpu::GpuMediumPass medium;
        CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));

        const std::uint32_t cells[5] = {cAir, cWater, cConcEmpty, cPartConc,
                                        cPartRub};
        for (std::uint32_t ci : cells) materialize_sub_page(w, ci);
        mirror.mark_page_idx_dirty(cells, 5);

        std::uint64_t substep = 0;
        CHECK(run_batch(dev, mirror, medium, w, 0, substep));
        CHECK(mirror.last_fill_cells().size() == 5u);
        CHECK(mirror.last_flush_bytes() == 5u * sizeof(std::uint32_t));
        CHECK(mirror.verify(w));

        // Перекрытие полным mark_dirty после лёгкой пометки: поздняя мутация
        // страницы обязана поехать полным путём и не затереться kModeFill.
        CellType* op = materialize_sub_page(w, cOverride);
        mirror.mark_page_idx_dirty(&cOverride, 1);
        op[sub_bit(3, 3, 3)] = material_row("water");
        mirror.mark_dirty(&cOverride, 1);
        CHECK(run_batch(dev, mirror, medium, w, 0, substep));
        CHECK(mirror.last_fill_cells().empty());
        CHECK(mirror.verify(w));

        // Обратный порядок: mark_dirty до mark_page_idx_dirty сохраняет полный путь.
        op[sub_bit(4, 4, 4)] = material_row("water");
        mirror.mark_dirty(&cOverride, 1);
        mirror.mark_page_idx_dirty(&cOverride, 1);
        CHECK(run_batch(dev, mirror, medium, w, 0, substep));
        CHECK(mirror.last_fill_cells().empty());
        CHECK(mirror.verify(w));

        medium.destroy();
        mirror.destroy();
    }

    {
        static World w;
        for (int x = 30; x <= 33; ++x)
            for (int y = 30; y <= 33; ++y) {
                w.grid().fill_cell(x, y, 10, material_row("concrete"));
                if (x == 30 || x == 33 || y == 30 || y == 33)
                    w.grid().fill_cell(x, y, 11, material_row("concrete"));
            }
        const auto pourCell =
            static_cast<std::uint32_t>(macro_index(31, 31, 11));
        const auto nbCell =
            static_cast<std::uint32_t>(macro_index(32, 31, 11));
        SubField<CellType>& f =
            w.subfields().get_or_create<CellType>(kSubMaterialName);
        CellType* pg = f.ensure_page(pourCell, w.grid().types()[pourCell]);
        for (int sx = 0; sx < 8; ++sx)
            for (int sy = 0; sy < 8; ++sy)
                for (int sz = 0; sz < 3; ++sz)
                    pg[sub_bit(sx, sy, sz)] = material_row("water");

        static gpu::VoxelMirror mirror;
        CHECK(mirror.init(dev));
        CHECK(mirror.upload_all(w));
        static gpu::GpuMediumPass medium;
        CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
        medium.wake_cells(&pourCell, 1, w, mirror);

        std::uint64_t substep = 0;
        CHECK(run_batch(dev, mirror, medium, w, 4, substep));
        substep += 4;
        CHECK(!mirror.last_fill_cells().empty());
        medium.apply_readback(w, mirror);
        for (int b = 0; b < 20; ++b) {
            CHECK(run_batch(dev, mirror, medium, w, 4, substep));
            substep += 4;
            medium.apply_readback(w, mirror);
        }
        drain_seam(dev, mirror, medium, w, substep);
        const CellType* np = f.page(nbCell);
        int nbWater = 0;
        if (np)
            for (int b = 0; b < kSubVoxels; ++b)
                if (np[b] == material_row("water")) ++nbWater;
        CHECK(nbWater > 0);
        CHECK(mirror.verify(w));

        medium.destroy();
        mirror.destroy();
    }
}

void test_move_d_brick_occupancy(gpu::VulkanDevice& dev) {
    auto occ_bit = [](const std::vector<std::uint32_t>& occ,
                      std::uint32_t ci) -> bool {
        const std::uint32_t cx = ci % static_cast<std::uint32_t>(kMacroDim);
        const std::uint32_t cy =
            (ci / static_cast<std::uint32_t>(kMacroDim)) %
            static_cast<std::uint32_t>(kMacroDim);
        const std::uint32_t cz =
            ci / (static_cast<std::uint32_t>(kMacroDim) *
                  static_cast<std::uint32_t>(kMacroDim));
        const std::uint32_t bi =
            (cx >> 3u) +
            (cy >> 3u) * static_cast<std::uint32_t>(gpu::VoxelMirror::kBrickGridDim) +
            (cz >> 3u) * static_cast<std::uint32_t>(
                             gpu::VoxelMirror::kBrickGridDim *
                             gpu::VoxelMirror::kBrickGridDim);
        const std::uint32_t local =
            (cx & 7u) | ((cy & 7u) << 3u) | ((cz & 7u) << 6u);
        return ((occ[bi * gpu::VoxelMirror::kBrickWords + (local >> 5u)] >>
                 (local & 31u)) &
                1u) != 0u;
    };
    auto summary_bit = [](const std::vector<std::uint32_t>& occ, int bx, int by,
                          int bz) -> bool {
        const std::uint32_t bi = static_cast<std::uint32_t>(
            bx + by * static_cast<int>(gpu::VoxelMirror::kBrickGridDim) +
            bz * static_cast<int>(gpu::VoxelMirror::kBrickGridDim *
                                  gpu::VoxelMirror::kBrickGridDim));
        return ((occ[gpu::VoxelMirror::kOccSummaryWordOffset + (bi >> 5u)] >>
                 (bi & 31u)) &
                1u) != 0u;
    };

    static World w;
    // Брик (1,2,3): полная статика (cls=1); брик (4,5,6): однородная вода (cls=3);
    // брик (7,8,9): пусто (cls=0).
    w.grid().fill_cell(8, 16, 24, material_row("concrete"));
    w.grid().set_cell(33, 41, 49, material_row("water"));
    const auto cBrickA = static_cast<std::uint32_t>(macro_index(8, 16, 24));
    const auto cBrickB = static_cast<std::uint32_t>(macro_index(33, 41, 49));
    const auto cBrickC = static_cast<std::uint32_t>(macro_index(56, 64, 72));

    // Сцена 2: падение осыпи из брика (5,5,3) в брик (5,5,2) на плите (5,5,1).
    for (int x = 41; x <= 45; ++x)
        for (int y = 41; y <= 45; ++y)
            w.grid().fill_cell(x, y, 15, material_row("concrete"));
    const auto rubSrc = static_cast<std::uint32_t>(macro_index(43, 43, 24));
    const auto rubDst = static_cast<std::uint32_t>(macro_index(43, 43, 16));
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    CellType* rpg = f.ensure_page(rubSrc, w.grid().types()[rubSrc]);
    for (int sx = 3; sx < 5; ++sx)
        for (int sy = 3; sy < 5; ++sy)
            for (int sz = 0; sz < 4; ++sz)
                rpg[sub_bit(sx, sy, sz)] = material_row("rubble");

    // Сцена 3: две занятые клетки в одном брике (10,10,10) + якорь в (10,10,9).
    w.grid().fill_cell(80, 80, 79, material_row("concrete"));
    w.grid().fill_cell(81, 80, 79, material_row("concrete"));
    const auto sib1 = static_cast<std::uint32_t>(macro_index(80, 80, 80));
    const auto sib2 = static_cast<std::uint32_t>(macro_index(81, 80, 80));
    w.grid().set_cell(80, 80, 80, material_row("concrete"));
    w.grid().mask(80, 80, 80).set(sub_bit(0, 0, 0));
    w.grid().fill_cell(81, 80, 80, material_row("concrete"));

    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));

    std::vector<std::uint32_t> occ(
        gpu::VoxelMirror::kOccTotalBytes / sizeof(std::uint32_t));
    CHECK(readback(dev, mirror.occ_buffer(), gpu::VoxelMirror::kOccTotalBytes,
                   occ.data()));
    CHECK(occ_bit(occ, cBrickA));
    CHECK(summary_bit(occ, 1, 2, 3));
    CHECK(occ_bit(occ, cBrickB));
    CHECK(summary_bit(occ, 4, 5, 6));
    CHECK(!occ_bit(occ, cBrickC));
    CHECK(!summary_bit(occ, 7, 8, 9));
    CHECK(occ_bit(occ, rubSrc));
    CHECK(summary_bit(occ, 5, 5, 3));
    CHECK(!occ_bit(occ, rubDst));
    CHECK(!summary_bit(occ, 5, 5, 2));

    // Падение из (5,5,3) в (5,5,2): ждём оседания и сна, проверяем 1->0 и 0->1.
    medium.wake_cells(&rubSrc, 1, w, mirror);
    std::uint64_t substep = 0;
    for (int b = 0; b < 24; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 8, substep));
        substep += 8;
        medium.apply_readback(w, mirror);
    }
    drain_seam(dev, mirror, medium, w, substep);
    CHECK(readback(dev, mirror.occ_buffer(), gpu::VoxelMirror::kOccTotalBytes,
                   occ.data()));
    CHECK(!occ_bit(occ, rubSrc));
    CHECK(!summary_bit(occ, 5, 5, 3));
    CHECK(occ_bit(occ, rubDst));
    CHECK(summary_bit(occ, 5, 5, 2));
    CHECK(mirror.verify(w));

    // Сцена 3: карв sib1 очищает её бит в uOcc, но sib2 держит summary (10,10,10).
    CarveScratch scratch;
    CarveResult res;
    CHECK(carve_at(w, 80, 80, 80, 0, 0, 0, 60000, 123, scratch, res));
    mirror.mark_dirty(res.dirtyCells.data(), res.dirtyCells.size());
    CHECK(run_batch(dev, mirror, medium, w, 0, substep));
    CHECK(readback(dev, mirror.occ_buffer(), gpu::VoxelMirror::kOccTotalBytes,
                   occ.data()));
    CHECK(!occ_bit(occ, sib1));
    CHECK(occ_bit(occ, sib2));
    CHECK(summary_bit(occ, 10, 10, 10));

    // Очистка последней клетки брика (10,10,10) обязана обнулить его summary-бит
    // (carve_at рядом мог положить страницу rubble в sib2 -> чистим и страницу).
    w.grid().clear_cell(81, 80, 80);
    f.drop_page(sib2);
    mirror.mark_dirty(&sib2, 1);
    CHECK(run_batch(dev, mirror, medium, w, 0, substep));
    CHECK(readback(dev, mirror.occ_buffer(), gpu::VoxelMirror::kOccTotalBytes,
                   occ.data()));
    CHECK(!occ_bit(occ, sib2));
    CHECK(!summary_bit(occ, 10, 10, 10));
    CHECK(mirror.verify(w));

    medium.destroy();
    mirror.destroy();
}

} // namespace

void test_pool_by_demand(gpu::VulkanDevice& dev) {
    static World w;
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    auto mixed = [&](World& wd, SubField<CellType>& fd, int i) {
        const int x = 10 + (i % 32), y = 10 + (i / 32), z = 20;
        wd.grid().set_cell(x, y, z, material_row("concrete"));
        for (int b = 0; b < kSubVoxels / 2; ++b) wd.grid().mask(x, y, z).set(b);
        const auto ci = static_cast<std::uint32_t>(macro_index(x, y, z));
        CellType* pg = fd.ensure_page(ci, material_row("concrete"));
        for (int b = i % 7; b < kSubVoxels; b += 7) pg[b] = material_row("water");
        return ci;
    };
    for (int i = 0; i < 128; ++i) mixed(w, f, i);
    static gpu::VoxelMirror mirror;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    CHECK(mirror.pool_capacity() == 256); // спрос 128 -> строго над ним
    const std::uint32_t g0 = mirror.pool_generation();
    static gpu::GpuMediumPass medium;
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));

    std::vector<std::uint32_t> born;
    for (int i = 128; i < 328; ++i) born.push_back(mixed(w, f, i));
    mirror.mark_dirty(born.data(), born.size());
    CHECK(run_batch(dev, mirror, medium, w, 0, 0)); // flush: рост + сеты автомата
    std::printf("[medium_test] пул по спросу: 128 -> 328 страниц, ёмкость %u, "
                "поколение +%u\n",
                mirror.pool_capacity(), mirror.pool_generation() - g0);
    CHECK(mirror.pool_capacity() == 512);
    CHECK(mirror.pool_generation() == g0 + 1);
    CHECK(mirror.verify(w)); // старые 128 страниц пережили замену буфера

    static World small;
    SubField<CellType>& fs =
        small.subfields().get_or_create<CellType>(kSubMaterialName);
    for (int i = 0; i < 10; ++i) mixed(small, fs, i);
    CHECK(mirror.upload_all(small));
    CHECK(mirror.pool_capacity() == 512); // без сжатия за сессию

    medium.destroy();
    mirror.destroy();
}

void test_live_matter_writer() {
    auto wp = std::make_unique<World>();
    World& w = *wp;
    matter_write_counters_reset();
    carve_diag_counters_reset();

    w.grid().fill_cell(30, 30, 30, material_row("concrete"));
    const auto ciShield = static_cast<std::uint32_t>(macro_index(30, 30, 30));
    MaskGroup mg;
    mg.props = kMaskShield;
    SubMask fullMask;
    fullMask.set_all();
    mg.cells.push_back(MaskCell{ciShield, fullMask});
    w.masks().groups.push_back(mg);
    w.masks().rebuild_shield_cache();

    std::vector<std::uint32_t> dirty;
    CHECK(write_matter_atom(w, 30, 30, 30, 2, 2, 2, kCellAir,
                            MatterWriteMode::Replace, &dirty) ==
          MatterAtomStatus::Shielded);
    CHECK(w.grid().solid(30, 30, 30, 2, 2, 2));
    CHECK(sub_material_at(w, 30, 30, 30, 2, 2, 2) == material_row("concrete"));
    CHECK(dirty.empty());

    put_atom(w, 30, 30, 30, 3, 3, 3, material_row("acid"));
    CHECK(w.grid().solid(30, 30, 30, 3, 3, 3));
    CHECK(sub_material_at(w, 30, 30, 30, 3, 3, 3) == material_row("concrete"));

    const vec3 shieldPos{30.5f * kCellSize, 30.5f * kCellSize,
                         30.5f * kCellSize};
    const MatterWriteResult shSphere = write_matter_sphere(
        w, shieldPos, 0.5f, kCellAir, kMatterBudgetUnlimited,
        MatterWriteMode::Replace, dirty);
    CHECK(shSphere.written == 0u);
    CHECK(shSphere.skippedShield > 0u);
    CHECK(dirty.empty());

    CarveScratch scratch;
    CarveResult cres;
    CHECK(!carve_at(w, 30, 30, 30, 1, 1, 1, 512, 17u, scratch, cres));
    CHECK(cres.shielded == 1u);
    CarveOp cop;
    cop.x = shieldPos.x;
    cop.y = shieldPos.y;
    cop.z = shieldPos.z;
    cop.radius = 0.6f;
    cop.power = 512;
    cop.seed = 23u;
    CHECK(carve_sphere(w, cop, scratch, cres) == 0);
    CHECK(cres.shielded > 0u);
    CHECK(carve_diag_counters().shieldRejects >= 2u);

    const vec3 openPos{40.5f * kCellSize, 40.5f * kCellSize, 40.5f * kCellSize};
    const MatterWriteResult ptBud = write_matter_point(
        w, openPos, material_row("water"), 20, 7u, MatterWriteMode::AirOnly, dirty);
    CHECK(ptBud.written == 7u);
    CHECK(ptBud.skippedBudget == 13u);
    CHECK(dirty.size() == 1u);
    CHECK(!ptBud.maskChanged);
    CHECK(!ptBud.solidChanged);

    dirty.clear();
    const MatterWriteResult ptZero = write_matter_point(
        w, openPos, material_row("water"), 5, 0u, MatterWriteMode::AirOnly, dirty);
    CHECK(ptZero.written == 0u);
    CHECK(ptZero.skippedBudget == 5u);
    CHECK(dirty.empty());

    const vec3 sphPos{42.5f * kCellSize, 40.5f * kCellSize, 40.5f * kCellSize};
    const MatterWriteResult spBud = write_matter_sphere(
        w, sphPos, 0.75f, material_row("concrete"), 12u, MatterWriteMode::Replace, dirty);
    CHECK(spBud.written == 12u);
    CHECK(spBud.skippedBudget > 0u);
    CHECK(spBud.maskChanged);
    CHECK(spBud.solidChanged);
    CHECK(!dirty.empty());

    (void)medium_fields(w);
    dirty.clear();
    const vec3 acidPos{44.5f * kCellSize, 40.5f * kCellSize, 40.5f * kCellSize};
    const int poured = pour_matter(w, acidPos, material_row("acid"), 13, dirty);
    const std::size_t ci44 = macro_index(44, 40, 40);
    CHECK(poured == 13);
    CHECK(dirty.size() == 1u);
    CHECK(dirty[0] == static_cast<std::uint32_t>(ci44));
    CHECK((medium_level_at(w, ci44) & 0xFFFFu) == 13u);
    CHECK(medium_harm_data(w) != nullptr && medium_harm_data(w)[ci44] != 0u);

    bool mChg = false, sChg = false;
    CHECK(write_matter_atom(w, 46, 40, 40, 2, 2, 2, material_row("plaster"),
                            MatterWriteMode::Replace, &dirty, &mChg, &sChg) ==
          MatterAtomStatus::Written);
    CHECK(mChg && sChg);
    CHECK(write_matter_atom(w, 46, 40, 40, 2, 2, 3, material_row("water"),
                            MatterWriteMode::AirOnly, &dirty) ==
          MatterAtomStatus::Written);
    CHECK(write_matter_atom(w, 46, 40, 40, 2, 2, 2, material_row("acid"),
                            MatterWriteMode::AirOnly, &dirty) ==
          MatterAtomStatus::Occupied);
    CHECK(write_matter_atom(w, 46, 40, 40, 2, 2, 2, material_row("acid"),
                            MatterWriteMode::Replace, &dirty) ==
          MatterAtomStatus::Written);
    CHECK(!w.grid().solid(46, 40, 40, 2, 2, 2));
    CHECK(sub_material_at(w, 46, 40, 40, 2, 2, 2) == material_row("acid"));

    const MaskAuditStats ma = audit_mask_law(w);
    CHECK(ma.ghost_bits == 0u);
    CHECK(ma.static_unmasked == 0u);

    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const MatterWriteResult invPt = write_matter_point(
        w, vec3{qnan, 0.0f, 0.0f}, material_row("water"), 4, kMatterBudgetUnlimited,
        MatterWriteMode::AirOnly, dirty);
    CHECK(invPt.skippedInvalid > 0u);
    const MatterWriteResult invSp = write_matter_sphere(
        w, openPos, 0.0f, material_row("concrete"), kMatterBudgetUnlimited,
        MatterWriteMode::Replace, dirty);
    CHECK(invSp.skippedInvalid > 0u);
    CarveOp badOp;
    badOp.radius = 1.0f;
    badOp.power = 0;
    CHECK(carve_sphere(w, badOp, scratch, cres) == 0);

    const MatterWriteCounters mc = matter_write_counters();
    CHECK(mc.shieldRejects > 0u);
    CHECK(mc.budgetRejects >= 18u);
    CHECK(mc.invalidRejects >= 2u);
    CHECK(carve_diag_counters().invalidCalls >= 1u);
    std::printf("[medium_test] live matter writer: written=%llu shield=%llu "
                "budget=%llu invalid=%llu carveShield=%llu\n",
                static_cast<unsigned long long>(mc.written),
                static_cast<unsigned long long>(mc.shieldRejects),
                static_cast<unsigned long long>(mc.budgetRejects),
                static_cast<unsigned long long>(mc.invalidRejects),
                static_cast<unsigned long long>(
                    carve_diag_counters().shieldRejects));
}

void test_solid_transitions(gpu::VulkanDevice& dev) {
    auto wp = std::make_unique<World>();
    World& w = *wp;
    const CellType matWood = material_id_by_name("wood");
    CHECK(matWood < kMatCount);

    constexpr int kX0 = 20, kY0 = 20, kZ = 24, kN = 5;
    for (int x = kX0 - 1; x <= kX0 + 2 * kN - 1; ++x)
        for (int y = kY0 - 1; y <= kY0 + 1; ++y)
            for (int z = kZ - 1; z <= kZ + 1; ++z)
                w.grid().fill_cell(x, y, z, material_row("concrete"));

    std::uint32_t crypts[kN] = {};
    for (int i = 0; i < kN; ++i) {
        const int x = kX0 + 2 * i;
        w.grid().clear_cell(x, kY0, kZ);
        crypts[i] = static_cast<std::uint32_t>(macro_index(x, kY0, kZ));
    }

    auto put_layer = [&](int idx, int z0, int z1, CellType mat) {
        const int x = kX0 + 2 * idx;
        for (int sz = z0; sz <= z1; ++sz)
            for (int sy = 0; sy < 8; ++sy)
                for (int sx = 0; sx < 8; ++sx)
                    (void)write_matter_atom(w, x, kY0, kZ, sx, sy, sz, mat,
                                            MatterWriteMode::Replace, nullptr);
    };

    put_layer(0, 5, 6, matWood);
    put_layer(0, 2, 4, material_row("fire"));

    put_layer(1, 5, 6, matWood);

    put_layer(2, 0, 1, material_row("plaster"));
    put_layer(2, 2, 3, material_row("acid"));

    put_layer(3, 2, 2, material_row("concrete"));
    put_layer(3, 3, 4, material_row("acid"));

    put_layer(4, 0, 1, material_row("glass"));
    put_layer(4, 2, 3, material_row("acid"));

    auto mirrorOwn = std::make_unique<gpu::VoxelMirror>();
    auto mediumOwn = std::make_unique<gpu::GpuMediumPass>();
    gpu::VoxelMirror& mirror = *mirrorOwn;
    gpu::GpuMediumPass& medium = *mediumOwn;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    medium.wake_cells(crypts, static_cast<std::uint32_t>(kN), w, mirror);

    std::uint64_t substep = 0;
    bool maskChgSeen[kN] = {};
    std::vector<std::uint32_t> maskChg;
    for (int b = 0; b < 160; ++b) {
        CHECK(run_batch(dev, mirror, medium, w, 8, substep));
        substep += 8;
        maskChg.clear();
        medium.apply_readback(w, mirror, &maskChg);
        for (std::uint32_t ci : maskChg)
            for (int i = 0; i < kN; ++i)
                if (ci == crypts[i]) maskChgSeen[i] = true;
    }
    drain_seam(dev, mirror, medium, w, substep);

    auto count_mat = [&](int idx, CellType mat, int z0, int z1) {
        const int x = kX0 + 2 * idx;
        int n = 0;
        for (int sz = z0; sz <= z1; ++sz)
            for (int sy = 0; sy < 8; ++sy)
                for (int sx = 0; sx < 8; ++sx)
                    if (sub_material_at(w, x, kY0, kZ, sx, sy, sz) == mat) ++n;
        return n;
    };
    auto count_mask = [&](int idx) {
        const SubMask& m = w.grid().masks()[crypts[idx]];
        int n = 0;
        for (std::uint64_t wd : m.words) n += std::popcount(wd);
        return n;
    };

    const int aWood = count_mat(0, matWood, 0, 7);
    const int aMask = count_mask(0);
    const int bWood = count_mat(1, matWood, 0, 7);
    const int bMask = count_mask(1);
    const int cPlaster = count_mat(2, material_row("plaster"), 0, 7);
    const int cMask = count_mask(2);
    const int dConcrete = count_mat(3, material_row("concrete"), 0, 7);
    const int dRubble = count_mat(3, material_detach_product(material_row("concrete")), 0, 7);
    const int dRubbleLow = count_mat(3, material_detach_product(material_row("concrete")), 0, 1);
    const int eGlass = count_mat(4, material_row("glass"), 0, 7);
    const int eMask = count_mask(4);
    const MaskAuditStats ma = audit_mask_law(w);

    std::printf("[medium_test] solid transitions: wood+fire %d/128 (mask %d) | "
                "woodCtrl %d/128 | plaster+acid %d/128 (mask %d, fade %u) | "
                "concrete+acid %d/64 rubble=%d low=%d | glass+acid %d/128 | "
                "audit ghost=%zu staticUnmasked=%zu\n",
                aWood, aMask, bWood, cPlaster, cMask, medium.fade_total(),
                dConcrete, dRubble, dRubbleLow, eGlass, ma.ghost_bits,
                ma.static_unmasked);

    CHECK(aWood < 128);
    CHECK(aMask < 128);
    CHECK(maskChgSeen[0]);
    CHECK(bWood == 128 && bMask == 128);
    CHECK(cPlaster < 128);
    CHECK(cMask < 128);
    CHECK(maskChgSeen[2]);
    CHECK(medium.fade_total() > 0u);
    CHECK(dConcrete < 64);
    CHECK(dRubble > 0);
    CHECK(dRubbleLow > 0);
    CHECK(maskChgSeen[3]);
    CHECK(eGlass == 128 && eMask == 128);
    CHECK(ma.ghost_bits == 0u);
    CHECK(ma.static_unmasked == 0u);

    medium.destroy();
    mirror.destroy();
}

void test_medium_cpu_edges() {
    CHECK(medium_harm_pack(0u, 0u) == 0u);
    CHECK(medium_harm_pack(1000u,
                           static_cast<std::uint8_t>(kMediumHarmChannels)) ==
          0u);
    const std::uint32_t sat = medium_harm_pack(0x2000000u, 2u);
    CHECK((sat >> 8) == 0xFFFFFFu && medium_harm_channel(sat) == 2u);
    CHECK(medium_harm_channel(0u) == kNoMatDamageChannel &&
          medium_harm_dose(0u) == 0.0f);

    const MediumDigest dpNull = medium_digest_page(nullptr);
    CHECK(dpNull.liq == 0u && dpNull.gas == 0u && !dpNull.mobile &&
          dpNull.harm == 0u);
    const MediumDigest duAir = medium_digest_uniform(kCellAir, SubMask{});
    CHECK(duAir.liq == 0u && duAir.gas == 0u && !duAir.mobile &&
          duAir.harm == 0u);
    const MediumDigest duAcid = medium_digest_uniform(material_row("acid"), SubMask{});
    CHECK(duAcid.liq == static_cast<std::uint32_t>(kSubVoxels) &&
          duAcid.gas == 0u && duAcid.mobile && duAcid.harm != 0u);
    SubMask fullM;
    fullM.set_all();
    const MediumDigest duConc = medium_digest_uniform(material_row("concrete"), fullM);
    CHECK(duConc.liq == 0u && duConc.gas == 0u && !duConc.mobile &&
          duConc.harm == 0u);

    auto wp = std::make_unique<World>();
    World& w = *wp;
    CHECK(medium_level_at(w, kMacroCells) == 0u);
    const std::size_t ci = macro_index(5, 5, 5);
    medium_recount_if_present(w, ci);
    CHECK(medium_level_data(w) == nullptr);
    w.grid().set_cell(5, 5, 5, material_row("water"));
    (void)medium_fields(w);
    medium_recount_if_present(w, ci);
    CHECK((medium_level_at(w, ci) & 0xFFFFu) ==
              static_cast<std::uint32_t>(kSubVoxels) &&
          std::fabs(liquid_frac_at(w, ci) - 1.0f) < 1e-5f);
}

void test_medium_reactions_and_stratification(gpu::VulkanDevice& dev) {
    auto wp = std::make_unique<World>();
    World& w = *wp;
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);

    constexpr int kX0 = 20, kY0 = 40, kZ = 24, kN = 6;
    for (int x = kX0 - 1; x <= kX0 + 2 * kN - 1; ++x)
        for (int y = kY0 - 1; y <= kY0 + 1; ++y)
            for (int z = kZ - 1; z <= kZ + 1; ++z)
                w.grid().fill_cell(x, y, z, material_row("glass"));

    std::uint32_t crypts[kN] = {};
    for (int i = 0; i < kN; ++i) {
        const int x = kX0 + 2 * i;
        w.grid().clear_cell(x, kY0, kZ);
        crypts[i] = static_cast<std::uint32_t>(macro_index(x, kY0, kZ));
    }

    auto fill_layers = [&](int idx, int z0, int z1, CellType mat) {
        CellType* pg = f.ensure_page(crypts[idx], kCellAir);
        for (int sz = z0; sz <= z1; ++sz)
            for (int sy = 0; sy < 8; ++sy)
                for (int sx = 0; sx < 8; ++sx)
                    pg[sub_bit(sx, sy, sz)] = mat;
    };

    fill_layers(0, 0, 0, material_row("fire"));
    fill_layers(0, 1, 7, material_row("methane"));
    fill_layers(1, 0, 7, material_row("methane"));
    fill_layers(2, 0, 3, material_row("blood"));
    fill_layers(2, 4, 7, material_row("acid"));
    fill_layers(3, 0, 5, material_row("water"));
    fill_layers(3, 6, 7, material_row("acid"));
    fill_layers(4, 0, 5, material_row("water"));
    fill_layers(4, 6, 7, material_row("blood"));
    fill_layers(5, 0, 7, material_row("urine"));
    f.page(crypts[5])[sub_bit(3, 3, 0)] = material_row("fire");

    auto mirrorOwn = std::make_unique<gpu::VoxelMirror>();
    auto mediumOwn = std::make_unique<gpu::GpuMediumPass>();
    gpu::VoxelMirror& mirror = *mirrorOwn;
    gpu::GpuMediumPass& medium = *mediumOwn;
    CHECK(mirror.init(dev));
    CHECK(mirror.upload_all(w));
    CHECK(medium.init(&dev, GIGA_SHADER_DIR, mirror));
    medium.wake_cells(crypts, static_cast<std::uint32_t>(kN), w, mirror);

    std::uint64_t substep = 0;
    bool batchesOk = true;
    for (int b = 0; b < 80; ++b) {
        batchesOk = batchesOk && run_batch(dev, mirror, medium, w, 8, substep);
        substep += 8;
        medium.apply_readback(w, mirror);
    }
    CHECK(batchesOk);
    bool seamOk = true;
    for (std::uint32_t t = 0; t < gpu::GpuMediumPass::kRbRegions + 1; ++t) {
        seamOk = seamOk && run_batch(dev, mirror, medium, w, 0, substep);
        medium.apply_readback(w, mirror);
    }
    CHECK(seamOk);
    CHECK(medium.sync_world(w, mirror));

    auto count_mat = [&](int idx, CellType mat, int z0, int z1) {
        const CellType* pg = f.page(crypts[idx]);
        if (!pg) {
            if (w.grid().masks()[crypts[idx]].empty() &&
                w.grid().types()[crypts[idx]] == mat)
                return (z1 - z0 + 1) * 64;
            return 0;
        }
        int n = 0;
        for (int sz = z0; sz <= z1; ++sz)
            for (int sy = 0; sy < 8; ++sy)
                for (int sx = 0; sx < 8; ++sx)
                    if (pg[sub_bit(sx, sy, sz)] == mat) ++n;
        return n;
    };

    const int c0Fire = count_mat(0, material_row("fire"), 0, 7);
    const int c0Methane = count_mat(0, material_row("methane"), 0, 7);
    const int c0Smoke = count_mat(0, material_row("smoke"), 0, 7);
    const int c1Methane = count_mat(1, material_row("methane"), 0, 7);
    const int c2Blood = count_mat(2, material_row("blood"), 0, 7);
    const int c2Toxic = count_mat(2, material_row("toxic_gas"), 0, 7);
    const int c2Acid = count_mat(2, material_row("acid"), 0, 7);
    const int c3Acid = count_mat(3, material_row("acid"), 0, 7);
    const int c3Water = count_mat(3, material_row("water"), 0, 7);
    const int c3AcidLow = count_mat(3, material_row("acid"), 0, 3);
    const int c3AcidHigh = count_mat(3, material_row("acid"), 4, 7);
    const int c4Blood = count_mat(4, material_row("blood"), 0, 7);
    const int c4Water = count_mat(4, material_row("water"), 0, 7);
    const int c5Fire = count_mat(5, material_row("fire"), 0, 7);
    const int c5Urine = count_mat(5, material_row("urine"), 0, 7);

    int totalAtoms = 0;
    for (int i = 0; i < kN; ++i) {
        const CellType* pg = f.page(crypts[i]);
        if (!pg) {
            if (w.grid().masks()[crypts[i]].empty() &&
                w.grid().types()[crypts[i]] != kCellAir)
                totalAtoms += kSubVoxels;
            continue;
        }
        for (int b = 0; b < kSubVoxels; ++b)
            if (pg[b] != kCellAir) ++totalAtoms;
    }
    const MaskAuditStats ma = audit_mask_law(w);

    std::printf("[medium_test] reactions: ch4=%d smoke=%d | ctrl=%d | "
                "blood+acid=%d tox=%d acid=%d | acid+h2o=%d/%d (lo=%d hi=%d) | "
                "blood+h2o=%d/%d | urine+fire=%d/%d | mass=%d+%u\n",
                c0Methane, c0Smoke, c1Methane, c2Blood, c2Toxic, c2Acid,
                c3Acid, c3Water, c3AcidLow, c3AcidHigh, c4Blood, c4Water,
                c5Urine, c5Fire, totalAtoms, medium.fade_total());

    CHECK(c0Fire == 0);
    CHECK(c0Methane < 448 && c0Smoke > 0);
    CHECK(c1Methane > 400 && c1Methane > c0Methane + 300);
    CHECK(c2Blood < 256 && c2Toxic > 0);
    CHECK(c2Acid > 200);
    CHECK(c3Acid > 100 && c3Water > 350);
    CHECK(c3AcidLow > c3AcidHigh);
    CHECK(c4Blood < 128 && c4Water > 384);
    CHECK(c5Fire == 0 && c5Urine >= 500);
    CHECK(totalAtoms + static_cast<int>(medium.fade_total()) ==
          kN * kSubVoxels);
    CHECK(ma.ghost_bits == 0u && ma.static_unmasked == 0u);
    CHECK(mirror.verify(w));

    medium.destroy();
    mirror.destroy();
}

int main() {
    gpu::VulkanDevice dev;
    CHECK(dev.init_headless(false));
    if (dev.device != VK_NULL_HANDLE) {
        CHECK(dev.families.graphics != UINT32_MAX);
        CHECK(dev.graphicsQueue != VK_NULL_HANDLE);
        test_headless_roundtrip(dev);
        test_automaton_water(dev);
        test_frontier_freeze(dev);
        test_long_fall(dev);
        test_rubble_through_aperture(dev);
        test_seam_tail(dev);
        test_lone_fade(dev);
        test_transitions(dev);
        test_carve_vs_seam(dev);
        test_cadence_equivalence(dev);
        test_budget_dispatch(dev);
        test_rubble_settles_fast(dev);
        test_bitset_execution(dev);
        test_recarve_no_floating(dev);
        test_sleep_under_budget(dev);
        test_full_rubble_wakes(dev);
        test_page_request_channel(dev);
        test_pack_carries_changed_only(dev);
        test_seam_snapshot(dev);
        test_falling_is_not_geometry(dev);
        test_bitmask_gate_stand(dev);
        test_collapse_cursor(dev);
        test_move_i_kmode_fill(dev);
        test_move_d_brick_occupancy(dev);
        test_pool_by_demand(dev);
        test_solid_transitions(dev);
        test_medium_reactions_and_stratification(dev);
    }
    test_carve_agnostic();
    test_live_matter_writer();
    test_medium_cpu_edges();
    dev.destroy();

    std::printf("%d/%d checks passed\n", g_checks - g_fails, g_checks);
    return g_fails == 0 ? 0 : 1;
}
