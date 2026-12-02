#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "world/world.h"

namespace giga {

struct FloorAwakenStats {
    std::size_t paged = 0;   // страниц было на входе
    std::size_t settled = 0;
    std::size_t mobile = 0;  // клеток с материей, которую автомат может двинуть
    double ms = 0.0;
};

// Зовётся ОДИН раз на рождение этажа, обеими ветками, после того как геометрия
// и жидкости легли ([game/floor_stream.cpp] build_world_half).
FloorAwakenStats floor_awaken(World& w);

struct PageAuditStats {
    std::size_t paged_cells = 0;   // клеток, у которых есть страница
    std::size_t pages_in_use = 0;  // слотов занято по учёту пула
    std::size_t page_slots = 0;
    std::size_t uniform_paged = 0; // НАРУШЕНИЕ: страница при однородной клетке
    std::size_t orphan_slots = 0;  // НАРУШЕНИЕ: слот занят, клетки на него нет

    std::size_t stain_paged_cells = 0;
    std::size_t stain_pages_in_use = 0;
    std::size_t stain_page_slots = 0;
    std::size_t stain_uniform_paged = 0; // НАРУШЕНИЕ: полностью {0,0,0} страница пятен
    std::size_t stain_orphan_slots = 0;  // НАРУШЕНИЕ: потерянный/делёный слот StainRGB

    // Одно число для CHECK'а — сумма нарушений. Ноль на честном дереве.
    std::size_t violations() const {
        return uniform_paged + orphan_slots + stain_uniform_paged + stain_orphan_slots;
    }
};

PageAuditStats audit_sub_pages(const World& w);

struct MaskAuditStats {
    std::size_t loose = 0;         // атомов подвижной твёрдой материи
    std::size_t loose_unlaid = 0;  // из них без бита: летит или не улеглось
    std::size_t loose_unlaid_supported = 0;
    // НАРУШЕНИЕ: бит над не-твёрдым (воздух, жидкость, газ) — в страничной
    // клетке по материалу атома, в бесстраничной по её типу.
    std::size_t ghost_bits = 0;
    std::size_t ghost_cells = 0;
    std::size_t static_unmasked = 0;
};

MaskAuditStats audit_mask_law(const World& w);

// Не на живом мире: зеркало держит GPU-индекс страниц по слотам, снятая страница покажет чужое
std::size_t settle_uniform_pages(World& w);

// Доставка страницы kRbRegions+2 = 5 кадров × 8 подтиков ÷ 8 подтиков на клетку + 1 запаса
inline constexpr int kFrontierRadius = 6;

bool cell_full_static(const World& w, std::uint32_t ci);

std::size_t open_frontier_cube(World& w, std::uint32_t ci,
                               std::vector<std::uint32_t>* opened);

struct FloorFrontierStats {
    std::size_t sources = 0; // клеток с подвижной материей (не полная статика)
    std::size_t pages = 0;   // страниц раскрыто
    double ms = 0.0;
};

FloorFrontierStats floor_open_frontier(World& w);

inline constexpr int kHoldGridDim = kMacroDim / kSubDim;
inline constexpr std::size_t kHoldGridCells =
    static_cast<std::size_t>(kHoldGridDim) * kHoldGridDim * kHoldGridDim;
static_assert(kHoldGridDim * kSubDim == kMacroDim,
              "kMacroDim обязан делиться на kSubDim без остатка");
static_assert((kHoldGridDim & (kHoldGridDim - 1)) == 0,
              "kHoldGridDim обязан быть степенью двойки для масок тора");
static_assert(kFrontierRadius < kSubDim,
              "радиус фронтира R=6 обязан помещаться в соседний блок 8^3");
static_assert(kHoldGridCells == 4096u, "держ-решётка 16^3 = 4096 байт");

// Степень двойки над бюджетом 0.1 мс/кадр (~1875 стр./подтик); оборот 2^21 клеток ≈ 33 с
inline constexpr std::size_t kCollapseCellsPerSubstep = 2048u;

struct PageCollapseStats {
    std::size_t scanned = 0;        // клеток пройдено курсором
    std::size_t heldSkipped = 0;    // пропущено по держ-решётке 16³
    std::size_t matCollapsed = 0;   // схлопнуто однородных страниц sub_material
    std::size_t stainCollapsed = 0; // схлопнуто все-нулевых страниц stain
};

// Индекс блока 8³ в держ-решётке 16³ для клетки `ci`.
inline std::size_t hold_block_of_cell(std::size_t ci) {
    const std::size_t d = static_cast<std::size_t>(kMacroDim);
    const std::size_t sd = static_cast<std::size_t>(kSubDim);
    const std::size_t hd = static_cast<std::size_t>(kHoldGridDim);
    const std::size_t cx = ci % d;
    const std::size_t cy = (ci / d) % d;
    const std::size_t cz = ci / (d * d);
    return (cx / sd) + (cy / sd) * hd + (cz / sd) * hd * hd;
}

void stamp_hold_block_27(std::uint8_t holdGrid[kHoldGridCells],
                         std::uint64_t stampedCenterBits[kHoldGridCells / 64],
                         std::uint32_t ci, std::uint8_t ttl);

PageCollapseStats collapse_uniform_cursor_step(
    World& w, std::size_t& cursor, std::size_t cellsToScan,
    const std::uint8_t* holdGrid, std::vector<std::uint64_t>* frontierDoneBits,
    std::vector<std::uint32_t>& collapsedOut);

} // namespace giga
