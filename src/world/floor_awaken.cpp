#include "world/floor_awaken.h"

#include <bit> // countr_zero — НЕ __builtin_ctzll: тот ломал сборку под MSVC
#include <chrono>
#include <vector>

#include "core/jobs.h"        // parallel_for — рождение этажа, время бейка
#include "world/destruct.h"   // kSubMaterialName, settle_sub_page
#include "world/gravity.h"    // regime_down — ось низа для аудита маски
#include "world/medium.h"     // medium_digest_* — тот же разбор, что у шва
#include "world/stain.h"      // kStainFieldName, StainRGB — схлопывание нулевых пятен
#include "world/subfield.h"
#include "world/types.h"

namespace giga {

FloorAwakenStats floor_awaken(World& w) {
    const auto t0 = std::chrono::steady_clock::now();
    FloorAwakenStats st;

    SubField<CellType>& mats =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    SubField<StainRGB>* stains = w.subfields().find<StainRGB>(kStainFieldName);
    // Поля создаём ДО параллели: get_or_create трогает реестр полей, и делать
    // это из воркеров значило бы гонку на самом реестре.
    std::uint32_t* lvl = medium_level_field(w).data().data();
    std::uint8_t* mob = medium_mobile_field(w).data().data();
    std::uint32_t* harm = medium_harm_field(w).data().data();
    const std::vector<CellType>& types = w.grid().types();
    const std::vector<SubMask>& masks = w.grid().masks();

    // Однородные страницы копим битсетом, а не списком: слово принадлежит
    // ровно одному воркеру (срез z кратен 64 клеткам), значит запись
    // дизъюнктна и результат бит-идентичен расписанию потоков.
    static_assert(kMacroCells % 64 == 0, "срез z не делит слово");
    std::vector<std::uint64_t> uniformBits(kMacroCells / 64, 0ull);
    std::uint64_t* ub = uniformBits.data();
    std::vector<std::uint64_t> stainZeroBits(
        stains ? (kMacroCells / 64) : 0u, 0ull);
    std::uint64_t* szb = stainZeroBits.empty() ? nullptr : stainZeroBits.data();

    constexpr int kSlice = kMacroDim * kMacroDim;
    parallel_for(kMacroDim, [&](int z) {
        const std::size_t lo = static_cast<std::size_t>(z) * kSlice;
        for (std::size_t ci = lo; ci < lo + kSlice; ++ci) {
            if (stains) {
                const StainRGB* sp = stains->page(ci);
                if (sp && *sp == StainRGB{} &&
                    SubField<StainRGB>::is_page_uniform(sp))
                    szb[ci >> 6] |= 1ull << (ci & 63u);
            }
            const CellType* pg = mats.page(ci);
            if (!pg) {
                const MediumDigest d = medium_digest_uniform(types[ci], masks[ci]);
                lvl[ci] = d.liq | (d.gas << 16);
                mob[ci] = d.mobile ? 1u : 0u;
                harm[ci] = d.harm;
                continue;
            }
            const MediumDigest d = medium_digest_page(pg);
            lvl[ci] = d.liq | (d.gas << 16);
            mob[ci] = d.mobile ? 1u : 0u;
            harm[ci] = d.harm;
            // Однородность — тем же единственным проходом по странице, что и
            // агрегаты: по 128 словам u64 без повторного цикла по 512 атомам.
            if (SubField<CellType>::is_page_uniform(pg))
                ub[ci >> 6] |= 1ull << (ci & 63u);
        }
    });

    // Счёт страниц и схлопывание — серийно: свободный список SubField один на
    // этаж, и тип клетки правит тот же вызов.
    for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
        if (mats.paged(ci)) ++st.paged;
        if (mob[ci]) ++st.mobile;
    }
    for (std::size_t wi = 0; wi < uniformBits.size(); ++wi) {
        std::uint64_t word = uniformBits[wi];
        while (word) {
            const int b = std::countr_zero(word);
            word &= word - 1;
            if (settle_sub_page(w, (wi << 6) + static_cast<std::size_t>(b)))
                ++st.settled;
        }
    }
    if (stains) {
        for (std::size_t wi = 0; wi < stainZeroBits.size(); ++wi) {
            std::uint64_t word = stainZeroBits[wi];
            while (word) {
                const int b = std::countr_zero(word);
                word &= word - 1;
                stains->drop_page((wi << 6) + static_cast<std::size_t>(b));
            }
        }
        stains->compact();
    }
    // КОМПАКТ ПУЛА — сразу за схлопыванием, тем же серийным участком:
    // потребители гонят пул по page_count() (верхняя вода), а не по занятым,
    // и без компакта только что освобождённые сотни тысяч слотов (floor 6 —
    // 649k) ехали бы в каждую заливку зеркала и сидели в ОЗУ до смерти
    // слота. Дыры от живого settle душит та же точка: рождение —
    // единственный массовый освободитель, и после него пул плотный
    // (page_count == pages_in_use — гейт аудита страниц).
    mats.compact();
    // ПУЛ НЕ РАСТЁТ РЫВКОМ. Страниц в мире не больше, чем клеток: у клетки одна
    // страница, а освобождённые слоты переиспользуются раньше роста. Значит
    // kMacroCells — точный потолок вместимости (он же потолок зеркала), и одна
    // резервация здесь, в рождении этажа у воркера пребилда, снимает все
    // будущие реаллокации. Без неё вектор растёт удвоением: фронтир шва
    // доводит пул до границы вместимости и платит копией ВСЕГО пула на главном
    // потоке (лог владельца 2026-11-13: кадр 227 мс, из них med_apply 217 мс,
    // пул 1,36 млн страниц — 1,3 ГиБ копии, а в миг копии живут оба буфера).
    // Резервация — адресное пространство: физически заняты только тронутые
    // страницы. НЕ ПРОВЕРЕНО на Windows, где резерв кучи засчитывается в
    // лимит фиксации (2 ГиБ на мир).
    mats.reserve_pages(kMacroCells);

    st.ms = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - t0)
                .count();
    return st;
}

std::size_t settle_uniform_pages(World& w) {
    SubField<CellType>* mats = w.subfields().find<CellType>(kSubMaterialName);
    SubField<StainRGB>* stains = w.subfields().find<StainRGB>(kStainFieldName);
    if (!mats && !stains) return 0;
    std::size_t settled = 0;
    // Серийно: путь фонового кодека, не кадра; settle_sub_page правит общий
    // свободный список — тот же довод, что у серийного схлопывания рождения.
    for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
        if (mats && mats->paged(ci) && settle_sub_page(w, ci)) ++settled;
        if (stains && stains->paged(ci)) {
            const StainRGB* sp = stains->page(ci);
            if (sp && *sp == StainRGB{} &&
                stains->collapse_if_uniform(ci, nullptr))
                ++settled;
        }
    }
    return settled;
}

MaskAuditStats audit_mask_law(const World& w) {
    MaskAuditStats st;
    const SubField<CellType>* mats =
        w.subfields().find<CellType>(kSubMaterialName);
    const std::vector<CellType>& types = w.grid().types();
    const std::vector<SubMask>& masks = w.grid().masks();
    auto solid = [](CellType m) {
        return m != kCellAir && material_phase(m) == MatPhase::Solid;
    };
    const CellStep down = regime_down(w.gravity().regime);
    // Серийно: путь прибора и гейта, не кадра.
    for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
        const int cx = static_cast<int>(ci % kMacroDim);
        const int cy = static_cast<int>((ci / kMacroDim) % kMacroDim);
        const int cz = static_cast<int>(ci / (kMacroDim * kMacroDim));
        const SubMask& mk = masks[ci];
        const CellType* pg = mats ? mats->page(ci) : nullptr;
        std::size_t ghost = 0;
        if (!pg) {
            // Бесстраничная: маскированный атом есть тип клетки.
            if (mk.empty() || solid(types[ci])) continue;
            for (int b = 0; b < kSubVoxels; ++b)
                if (mk.test(b)) ++ghost;
        } else {
            for (int b = 0; b < kSubVoxels; ++b) {
                const CellType m = pg[b];
                const bool bit = mk.test(b);
                const bool s = solid(m);
                if (bit && !s) ++ghost;
                if (!s) continue;
                if (material_is_medium(m)) {
                    ++st.loose;
                    if (!bit) {
                        ++st.loose_unlaid;
                        // Сосед по оси низа: глобальная суб-координата с
                        // заворотом тора.
                        const int gx = (cx * kSubDim + (b % kSubDim) + down.x) &
                                       (kMacroDim * kSubDim - 1);
                        const int gy = (cy * kSubDim +
                                        ((b / kSubDim) % kSubDim) + down.y) &
                                       (kMacroDim * kSubDim - 1);
                        const int gz = (cz * kSubDim +
                                        (b / (kSubDim * kSubDim)) + down.z) &
                                       (kMacroDim * kSubDim - 1);
                        const std::size_t nci = macro_index(
                            gx / kSubDim, gy / kSubDim, gz / kSubDim);
                        const int nb = (gx % kSubDim) +
                                       (gy % kSubDim) * kSubDim +
                                       (gz % kSubDim) * kSubDim * kSubDim;
                        if (masks[nci].test(nb)) ++st.loose_unlaid_supported;
                    }
                } else if (!bit) {
                    ++st.static_unmasked;
                }
            }
        }
        st.ghost_bits += ghost;
        if (ghost != 0) ++st.ghost_cells;
    }
    return st;
}

bool cell_full_static(const World& w, std::uint32_t ci) {
    return w.grid().masks()[ci].full() &&
           !material_is_medium(w.grid().types()[ci]);
}

std::size_t open_frontier_cube(World& w, std::uint32_t ci,
                               std::vector<std::uint32_t>* opened) {
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    const int cx = static_cast<int>(ci % kMacroDim);
    const int cy = static_cast<int>((ci / kMacroDim) % kMacroDim);
    const int cz = static_cast<int>(ci / (kMacroDim * kMacroDim));
    std::size_t pages = 0;
    for (int dz = -kFrontierRadius; dz <= kFrontierRadius; ++dz)
        for (int dy = -kFrontierRadius; dy <= kFrontierRadius; ++dy)
            for (int dx = -kFrontierRadius; dx <= kFrontierRadius; ++dx) {
                const auto ci2 = static_cast<std::uint32_t>(macro_index(
                    wrap_macro(cx + dx), wrap_macro(cy + dy),
                    wrap_macro(cz + dz)));
                if (f.paged(ci2)) continue;
                // Полная СТАТИКА страницы не получает (входа материи нет);
                // полный РЫХЛЫЙ — получает: он поедет целиком.
                if (cell_full_static(w, ci2)) continue;
                materialize_sub_page(w, ci2);
                if (opened) opened->push_back(ci2);
                ++pages;
            }
    return pages;
}

FloorFrontierStats floor_open_frontier(World& w) {
    const auto t0 = std::chrono::steady_clock::now();
    FloorFrontierStats st;
    // Источники — ровно те, кого разбудит будильник этажа ([app] блок смены
    // слоя: клетки с подвижной материей, кроме полной статики), и в том же
    // порядке. Серийно: материализация растит общий пул страниц.
    const std::uint8_t* mob = medium_mobile_data(w);
    if (!mob) return st;
    for (std::uint32_t ci = 0; ci < kMacroCells; ++ci) {
        if (mob[ci] == 0u || cell_full_static(w, ci)) continue;
        ++st.sources;
        st.pages += open_frontier_cube(w, ci, nullptr);
    }
    st.ms = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - t0)
                .count();
    return st;
}

PageAuditStats audit_sub_pages(const World& w) {
    PageAuditStats st;

    const SubField<CellType>* mats =
        w.subfields().find<CellType>(kSubMaterialName);
    if (mats) {
        st.pages_in_use = mats->pages_in_use();
        st.page_slots = mats->page_count();
        for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
            const CellType* pg = mats->page(ci);
            if (!pg) continue;
            ++st.paged_cells;
            if (SubField<CellType>::is_page_uniform(pg) &&
                uniform_mask(w.grid().masks()[ci]))
                ++st.uniform_paged;
        }
        if (st.pages_in_use > st.paged_cells)
            st.orphan_slots = st.pages_in_use - st.paged_cells;
        else if (st.paged_cells > st.pages_in_use)
            st.orphan_slots = st.paged_cells - st.pages_in_use;
    }

    const SubField<StainRGB>* stains = w.subfields().find<StainRGB>(kStainFieldName);
    if (stains) {
        st.stain_pages_in_use = stains->pages_in_use();
        st.stain_page_slots = stains->page_count();
        for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
            const StainRGB* sp = stains->page(ci);
            if (!sp) continue;
            ++st.stain_paged_cells;
            if (*sp == StainRGB{} && SubField<StainRGB>::is_page_uniform(sp))
                ++st.stain_uniform_paged;
        }
        if (st.stain_pages_in_use > st.stain_paged_cells)
            st.stain_orphan_slots = st.stain_pages_in_use - st.stain_paged_cells;
        else if (st.stain_paged_cells > st.stain_pages_in_use)
            st.stain_orphan_slots = st.stain_paged_cells - st.stain_pages_in_use;
    }

    return st;
}

void stamp_hold_block_27(std::uint8_t holdGrid[kHoldGridCells],
                         std::uint64_t stampedCenterBits[kHoldGridCells / 64],
                         std::uint32_t ci, std::uint8_t ttl) {
    if (!holdGrid || ci >= kMacroCells || ttl == 0u) return;
    const int cx = static_cast<int>(ci % static_cast<std::uint32_t>(kMacroDim));
    const int cy = static_cast<int>((ci / static_cast<std::uint32_t>(kMacroDim)) %
                                    static_cast<std::uint32_t>(kMacroDim));
    const int cz = static_cast<int>(
        ci / (static_cast<std::uint32_t>(kMacroDim) *
              static_cast<std::uint32_t>(kMacroDim)));
    const int bx = cx / kSubDim;
    const int by = cy / kSubDim;
    const int bz = cz / kSubDim;
    const int bi = bx + by * kHoldGridDim + bz * kHoldGridDim * kHoldGridDim;
    const std::uint64_t bit = std::uint64_t{1} << (bi & 63);
    if (stampedCenterBits) {
        if (stampedCenterBits[bi >> 6] & bit) return;
        stampedCenterBits[bi >> 6] |= bit;
    }
    constexpr int kMask = kHoldGridDim - 1;
    for (int dz = -1; dz <= 1; ++dz) {
        const int nbz = (bz + dz) & kMask;
        for (int dy = -1; dy <= 1; ++dy) {
            const int nby = (by + dy) & kMask;
            for (int dx = -1; dx <= 1; ++dx) {
                const int nbx = (bx + dx) & kMask;
                const int nbi =
                    nbx + nby * kHoldGridDim + nbz * kHoldGridDim * kHoldGridDim;
                if (holdGrid[nbi] < ttl) holdGrid[nbi] = ttl;
            }
        }
    }
}

PageCollapseStats collapse_uniform_cursor_step(
    World& w, std::size_t& cursor, std::size_t cellsToScan,
    const std::uint8_t* holdGrid, std::vector<std::uint64_t>* frontierDoneBits,
    std::vector<std::uint32_t>& collapsedOut) {
    PageCollapseStats st;
    if (cellsToScan == 0u) return st;
    if (cellsToScan > kMacroCells) cellsToScan = kMacroCells;
    if (cursor >= kMacroCells) cursor %= kMacroCells;

    SubField<CellType>* mats = w.subfields().find<CellType>(kSubMaterialName);
    SubField<StainRGB>* stains = w.subfields().find<StainRGB>(kStainFieldName);
    const bool hasFrontier =
        frontierDoneBits && frontierDoneBits->size() >= kMacroCells / 64u;
    std::uint64_t* fd = hasFrontier ? frontierDoneBits->data() : nullptr;

    // Если в мире нет ни одной страницы в обоих полях — просто сдвигаем
    // курсор без обхода 2048 записей (но сбрасывать frontierDone не нужно,
    // т.к. страниц для отрыва и так нет).
    if (!mats && !stains) {
        st.scanned = cellsToScan;
        cursor = (cursor + cellsToScan) % kMacroCells;
        return st;
    }

    std::size_t ci = cursor;
    for (std::size_t k = 0; k < cellsToScan; ++k) {
        ++st.scanned;
        bool dirty = false;
        const bool held = holdGrid && holdGrid[hold_block_of_cell(ci)] != 0u;
        if (held) {
            ++st.heldSkipped;
        } else {
            if (fd) fd[ci >> 6] &= ~(std::uint64_t{1} << (ci & 63u));
            if (mats && mats->paged(ci) && settle_sub_page(w, ci)) {
                ++st.matCollapsed;
                dirty = true;
            }
        }
        if (stains && stains->paged(ci)) {
            const StainRGB* sp = stains->page(ci);
            if (sp && *sp == StainRGB{} &&
                stains->collapse_if_uniform(ci, nullptr)) {
                ++st.stainCollapsed;
                dirty = true;
            }
        }
        if (dirty) collapsedOut.push_back(static_cast<std::uint32_t>(ci));
        if (++ci == kMacroCells) ci = 0u;
    }
    cursor = ci;
    return st;
}

} // namespace giga
