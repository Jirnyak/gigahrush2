#include "world/floor_awaken.h"

#include <array>
#include <bit>
#include <chrono>
#include <cstring>
#include <vector>

#include "core/jobs.h"
#include "world/destruct.h"
#include "world/gravity.h"
#include "world/medium.h"
#include "world/stain.h"
#include "world/subfield.h"
#include "world/types.h"

namespace giga {

namespace {

inline constexpr std::uint8_t kAwakenLiquid = 1u << 0;
inline constexpr std::uint8_t kAwakenGas = 1u << 1;
inline constexpr std::uint8_t kAwakenMobile = 1u << 2;
inline constexpr std::uint8_t kAwakenHarm = 1u << 3;
inline constexpr std::uint8_t kAwakenLoadBearing = 1u << 4;
inline constexpr std::uint8_t kAwakenSolid = 1u << 5;
inline constexpr std::uint8_t kAwakenQuantMask =
    kAwakenLiquid | kAwakenGas | kAwakenHarm;
inline constexpr std::uint8_t kAwakenDigestMask =
    kAwakenQuantMask | kAwakenMobile;

constexpr std::array<std::uint8_t, kMatCount> make_awaken_flags() {
    std::array<std::uint8_t, kMatCount> f{};
    for (std::size_t t = 1; t < kMatCount; ++t) {
        std::uint8_t bits = 0u;
        const auto ph = static_cast<MatPhase>(kMatPhase[t]);
        if (ph == MatPhase::Liquid) bits |= kAwakenLiquid;
        else if (ph == MatPhase::Gas) bits |= kAwakenGas;
        else bits |= kAwakenSolid;
        const bool med = (kMatFlow[t] > 0.0f || kMatDiffusion[t] > 0.0f);
        if (med) bits |= kAwakenMobile;
        else bits |= kAwakenLoadBearing;
        if (kMatDamageChannel[t] < kMediumHarmChannels && kMatDamageMhps[t] > 0u)
            bits |= kAwakenHarm;
        f[t] = bits;
    }
    return f;
}

inline constexpr std::array<std::uint8_t, kMatCount> kAwakenFlags =
    make_awaken_flags();

inline std::uint8_t awaken_flags_of(CellType t) {
    return t < kMatCount ? kAwakenFlags[t] : 0u;
}

inline void set_cell_by_index(MacroGrid& grid, std::size_t ci, CellType t) {
    static_assert(kMacroDim == 128, "set_cell_by_index shifts assume kMacroDim=128");
    const int cx = static_cast<int>(ci & static_cast<std::size_t>(kMacroDim - 1));
    const int cy = static_cast<int>((ci >> 7) & static_cast<std::size_t>(kMacroDim - 1));
    const int cz = static_cast<int>(ci >> 14);
    grid.set_cell(cx, cy, cz, t);
}

inline bool cell_full_static_unpaged(const std::vector<CellType>& types,
                                     const std::vector<SubMask>& masks,
                                     const SubField<CellType>* mats,
                                     std::uint32_t ci) {
    if ((awaken_flags_of(types[ci]) & kAwakenLoadBearing) == 0u) return false;
    if (!masks[ci].full()) return false;
    return !mats || !mats->remote(ci);
}

inline bool cell_full_static_with(const std::vector<CellType>& types,
                                  const std::vector<SubMask>& masks,
                                  const SubField<CellType>* mats,
                                  std::uint32_t ci) {
    if (!cell_full_static_unpaged(types, masks, mats, ci)) return false;
    if (!mats) return true;
    const CellType* pg = mats->page(ci);
    if (!pg) return true;
    for (int b = 0; b < kSubVoxels; ++b)
        if ((awaken_flags_of(pg[b]) & kAwakenLoadBearing) == 0u) return false;
    return true;
}

inline void materialize_unpaged_cell(SubField<CellType>& f,
                                     const std::vector<CellType>& types,
                                     const std::vector<SubMask>& masks,
                                     std::size_t ci) {
    const CellType base = types[ci];
    const SubMask& m = masks[ci];
    if (m.full()) {
        f.ensure_page(ci, base);
        return;
    }
    if (m.empty()) {
        const CellType fill =
            (awaken_flags_of(base) & kAwakenMobile) ? base : kCellAir;
        f.ensure_page(ci, fill);
        return;
    }
    CellType* pg = f.ensure_page(ci, base);
    if (base == kCellAir) return;
    for (std::size_t wi = 0; wi < kSubMaskWords; ++wi) {
        std::uint64_t inv = ~m.words[wi];
        const std::size_t baseBit = wi << 6;
        while (inv) {
            const int b = std::countr_zero(inv);
            inv &= inv - 1;
            pg[baseBit + static_cast<std::size_t>(b)] = kCellAir;
        }
    }
}

inline void dilate_x_row_r6(std::uint64_t w0, std::uint64_t w1,
                            std::uint64_t& o0, std::uint64_t& o1) {
    static_assert(kFrontierRadius == 6 && kMacroDim == 128,
                  "X-dilation bit-ring assumes kMacroDim=128, kFrontierRadius=6");
    auto rotl = [](std::uint64_t a0, std::uint64_t a1, int s,
                   std::uint64_t& r0, std::uint64_t& r1) {
        r0 = (a0 << s) | (a1 >> (64 - s));
        r1 = (a1 << s) | (a0 >> (64 - s));
    };
    auto rotr = [](std::uint64_t a0, std::uint64_t a1, int s,
                   std::uint64_t& r0, std::uint64_t& r1) {
        r0 = (a0 >> s) | (a1 << (64 - s));
        r1 = (a1 >> s) | (a0 << (64 - s));
    };
    std::uint64_t t0, t1;
    rotl(w0, w1, 1, t0, t1);
    w0 |= t0;
    w1 |= t1;
    rotl(w0, w1, 2, t0, t1);
    w0 |= t0;
    w1 |= t1;
    rotl(w0, w1, 3, t0, t1);
    w0 |= t0;
    w1 |= t1;
    rotr(w0, w1, 6, t0, t1);
    o0 = w0 | t0;
    o1 = w1 | t1;
}

} // namespace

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
    const CellType* typeData = types.data();
    const SubMask* maskData = masks.data();

    const bool hasMats = mats.pages_in_use() > 0u;
    const bool hasStains = stains != nullptr && stains->pages_in_use() > 0u;
    const std::uint32_t* matPageTbl = hasMats ? mats.page_table() : nullptr;
    const CellType* matPages = hasMats ? mats.pages_data() : nullptr;
    const bool matHasRemote = hasMats && !mats.remote_bits().empty();

    static_assert(kMacroCells % 64 == 0, "срез z не делит слово");
    std::vector<std::uint64_t> uniformBits(
        hasMats ? (kMacroCells / 64u) : 0u, 0ull);
    std::uint64_t* ub = uniformBits.empty() ? nullptr : uniformBits.data();
    std::vector<std::uint64_t> stainZeroBits(
        hasStains ? (kMacroCells / 64u) : 0u, 0ull);
    std::uint64_t* szb = stainZeroBits.empty() ? nullptr : stainZeroBits.data();

    std::array<std::size_t, kMacroDim> pagedPerZ{};
    std::array<std::size_t, kMacroDim> mobilePerZ{};
    std::array<std::uint8_t, kMacroDim> sliceUniform{};
    std::array<std::uint8_t, kMacroDim> sliceStainZero{};

    constexpr std::size_t kSlice =
        static_cast<std::size_t>(kMacroDim) * kMacroDim;
    constexpr std::uint32_t kNoPage = SubField<CellType>::kNoPage;
    parallel_for(kMacroDim, [&](int z) {
        const std::size_t lo = static_cast<std::size_t>(z) * kSlice;
        std::size_t zPaged = 0u;
        std::size_t zMobile = 0u;
        std::uint8_t zUnif = 0u;
        std::uint8_t zStain = 0u;
        for (std::size_t ci = lo; ci < lo + kSlice; ++ci) {
            if (hasStains) {
                const StainRGB* sp = stains->page(ci);
                if (sp && *sp == StainRGB{} &&
                    SubField<StainRGB>::is_page_uniform(sp)) {
                    szb[ci >> 6] |= 1ull << (ci & 63u);
                    zStain = 1u;
                }
            }
            const std::uint32_t p = hasMats ? matPageTbl[ci] : kNoPage;
            if (p == kNoPage) {
                const CellType t = typeData[ci];
                const std::uint8_t f = awaken_flags_of(t);
                if ((f & kAwakenDigestMask) == 0u) {
                    lvl[ci] = 0u;
                    mob[ci] = 0u;
                    harm[ci] = 0u;
                } else if ((f & kAwakenQuantMask) == 0u) {
                    lvl[ci] = 0u;
                    mob[ci] = 1u;
                    harm[ci] = 0u;
                    ++zMobile;
                } else {
                    std::uint32_t lv = 0u;
                    std::uint32_t hm = 0u;
                    if (maskData[ci].empty()) {
                        if (f & kAwakenLiquid)
                            lv = static_cast<std::uint32_t>(kSubVoxels);
                        else if (f & kAwakenGas)
                            lv = static_cast<std::uint32_t>(kSubVoxels) << 16;
                        if (f & kAwakenHarm)
                            hm = medium_harm_pack(material_damage_mhps(t),
                                                  material_damage_channel(t));
                    }
                    lvl[ci] = lv;
                    const bool isMob = (f & kAwakenMobile) != 0u;
                    mob[ci] = isMob ? 1u : 0u;
                    harm[ci] = hm;
                    if (isMob) ++zMobile;
                }
                continue;
            }
            ++zPaged;
            const CellType* pg =
                matPages + static_cast<std::size_t>(p) * kSubVoxels;
            const CellType first = pg[0];
            const std::uint64_t pat =
                static_cast<std::uint64_t>(first) * 0x0001000100010001ull;
            std::uint64_t diff = 0ull;
            std::uint8_t anyFlags = 0u;
            for (int b = 0; b < kSubVoxels; b += 4) {
                std::uint64_t word = 0ull;
                std::memcpy(&word, pg + b, sizeof(word));
                diff |= (word ^ pat);
                anyFlags |= awaken_flags_of(pg[b]);
                anyFlags |= awaken_flags_of(pg[b + 1]);
                anyFlags |= awaken_flags_of(pg[b + 2]);
                anyFlags |= awaken_flags_of(pg[b + 3]);
            }
            if ((anyFlags & kAwakenDigestMask) == 0u) {
                lvl[ci] = 0u;
                mob[ci] = 0u;
                harm[ci] = 0u;
            } else if (diff == 0ull) {
                std::uint32_t lv = 0u;
                if (anyFlags & kAwakenLiquid)
                    lv = static_cast<std::uint32_t>(kSubVoxels);
                else if (anyFlags & kAwakenGas)
                    lv = static_cast<std::uint32_t>(kSubVoxels) << 16;
                lvl[ci] = lv;
                const bool isMob = (anyFlags & kAwakenMobile) != 0u;
                mob[ci] = isMob ? 1u : 0u;
                harm[ci] = (anyFlags & kAwakenHarm)
                               ? medium_harm_pack(
                                     material_damage_mhps(first),
                                     material_damage_channel(first))
                               : 0u;
                if (isMob) ++zMobile;
            } else if ((anyFlags & kAwakenQuantMask) == 0u) {
                lvl[ci] = 0u;
                mob[ci] = 1u;
                harm[ci] = 0u;
                ++zMobile;
            } else {
                const MediumDigest d = medium_digest_page(pg);
                lvl[ci] = d.liq | (d.gas << 16);
                mob[ci] = d.mobile ? 1u : 0u;
                harm[ci] = d.harm;
                if (d.mobile) ++zMobile;
            }
            if (diff == 0ull && (!matHasRemote || !mats.remote(ci)) &&
                uniform_mask(maskData[ci])) {
                ub[ci >> 6] |= 1ull << (ci & 63u);
                zUnif = 1u;
            }
        }
        pagedPerZ[static_cast<std::size_t>(z)] = zPaged;
        mobilePerZ[static_cast<std::size_t>(z)] = zMobile;
        sliceUniform[static_cast<std::size_t>(z)] = zUnif;
        sliceStainZero[static_cast<std::size_t>(z)] = zStain;
    });

    for (std::size_t z = 0; z < static_cast<std::size_t>(kMacroDim); ++z) {
        st.paged += pagedPerZ[z];
        st.mobile += mobilePerZ[z];
    }
    constexpr std::size_t kSliceWords = kSlice / 64u;
    if (hasMats) {
        MacroGrid& grid = w.grid();
        for (std::size_t z = 0; z < static_cast<std::size_t>(kMacroDim); ++z) {
            if (!sliceUniform[z]) continue;
            const std::size_t wLo = z * kSliceWords;
            for (std::size_t wi = wLo; wi < wLo + kSliceWords; ++wi) {
                std::uint64_t word = uniformBits[wi];
                while (word) {
                    const int b = std::countr_zero(word);
                    word &= word - 1;
                    const std::size_t ci =
                        (wi << 6) + static_cast<std::size_t>(b);
                    const CellType* pg = mats.page(ci);
                    if (!pg) continue;
                    const CellType uniform = pg[0];
                    mats.drop_page(ci);
                    set_cell_by_index(grid, ci, uniform);
                    ++st.settled;
                }
            }
        }
    }
    if (hasStains) {
        for (std::size_t z = 0; z < static_cast<std::size_t>(kMacroDim); ++z) {
            if (!sliceStainZero[z]) continue;
            const std::size_t wLo = z * kSliceWords;
            for (std::size_t wi = wLo; wi < wLo + kSliceWords; ++wi) {
                std::uint64_t word = stainZeroBits[wi];
                while (word) {
                    const int b = std::countr_zero(word);
                    word &= word - 1;
                    stains->drop_page((wi << 6) + static_cast<std::size_t>(b));
                }
            }
        }
    }
    if (stains && stains->page_count() != stains->pages_in_use())
        stains->compact();

    constexpr std::size_t kFullPoolBytes =
        kMacroCells * static_cast<std::size_t>(kSubVoxels) * sizeof(CellType);
    if (mats.page_count() != mats.pages_in_use()) {
        if (mats.pages_in_use() == 0u || mats.bytes() >= kFullPoolBytes) {
            mats.compact();
            mats.reserve_pages(kMacroCells);
        } else {
            SubField<CellType> dst;
            dst.reserve_pages(kMacroCells);
            const std::uint32_t* pt = mats.page_table();
            const CellType* srcPages = mats.pages_data();
            const bool hadRemote = !mats.remote_bits().empty();
            for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
                const std::uint32_t p = pt[ci];
                if (p == kNoPage) continue;
                CellType* out = dst.ensure_page(ci, CellType{});
                std::memcpy(
                    out, srcPages + static_cast<std::size_t>(p) * kSubVoxels,
                    static_cast<std::size_t>(kSubVoxels) * sizeof(CellType));
                if (hadRemote && mats.remote(ci)) dst.set_remote(ci, true);
            }
            mats = std::move(dst);
        }
    } else {
        mats.reserve_pages(kMacroCells);
    }

    st.ms = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - t0)
                .count();
    return st;
}

std::size_t settle_uniform_pages(World& w) {
    SubField<CellType>* mats = w.subfields().find<CellType>(kSubMaterialName);
    SubField<StainRGB>* stains = w.subfields().find<StainRGB>(kStainFieldName);
    const bool hasMats = mats && mats->pages_in_use() > 0u;
    const bool hasStains = stains && stains->pages_in_use() > 0u;
    if (!hasMats && !hasStains) return 0;
    std::size_t settled = 0;
    MacroGrid& grid = w.grid();
    const SubMask* maskData = grid.masks().data();
    const std::uint32_t* matPt = hasMats ? mats->page_table() : nullptr;
    const std::uint32_t* stPt = hasStains ? stains->page_table() : nullptr;
    constexpr std::uint32_t kNoPage = SubField<CellType>::kNoPage;
    // Серийно: путь фонового кодека, не кадра; settle_sub_page правит общий
    // свободный список — тот же довод, что у серийного схлопывания рождения.
    for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
        if (hasMats && matPt[ci] != kNoPage && uniform_mask(maskData[ci])) {
            CellType uniform{};
            if (mats->collapse_if_uniform(ci, &uniform)) {
                set_cell_by_index(grid, ci, uniform);
                ++settled;
            }
        }
        if (hasStains && stPt[ci] != kNoPage) {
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
    const bool hasMats = mats && mats->pages_in_use() > 0u;
    const std::vector<CellType>& types = w.grid().types();
    const std::vector<SubMask>& masks = w.grid().masks();
    auto solid = [](CellType m) {
        return m < kMatCount ? (kAwakenFlags[m] & kAwakenSolid) != 0u : true;
    };
    const GravityRegime reg = w.gravity().regime == GravityRegime::Custom
                                  ? regime_from_vector(w.gravity().global)
                                  : w.gravity().regime;
    const CellStep down = regime_down(reg);
    // Серийно: путь прибора и гейта, не кадра.
    for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
        const SubMask& mk = masks[ci];
        const CellType* pg = hasMats ? mats->page(ci) : nullptr;
        std::size_t ghost = 0;
        if (!pg) {
            // Бесстраничная: маскированный атом есть тип клетки.
            if (mk.empty() || solid(types[ci])) continue;
            for (std::size_t wi = 0; wi < kSubMaskWords; ++wi)
                ghost += static_cast<std::size_t>(std::popcount(mk.words[wi]));
        } else {
            for (int b = 0; b < kSubVoxels; ++b) {
                const CellType m = pg[b];
                const bool bit = mk.test(b);
                const bool s = solid(m);
                if (bit && !s) ++ghost;
                if (!s) continue;
                if ((awaken_flags_of(m) & kAwakenMobile) != 0u) {
                    ++st.loose;
                    if (!bit) {
                        ++st.loose_unlaid;
                        const int cx = static_cast<int>(ci % kMacroDim);
                        const int cy = static_cast<int>((ci / kMacroDim) % kMacroDim);
                        const int cz = static_cast<int>(ci / (kMacroDim * kMacroDim));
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
    if (ci >= kMacroCells) return false;
    const SubField<CellType>* mats =
        w.subfields().find<CellType>(kSubMaterialName);
    return cell_full_static_with(w.grid().types(), w.grid().masks(), mats, ci);
}

std::size_t open_frontier_cube(World& w, std::uint32_t ci,
                               std::vector<std::uint32_t>* opened) {
    if (ci >= kMacroCells) return 0;
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    const std::vector<CellType>& types = w.grid().types();
    const std::vector<SubMask>& masks = w.grid().masks();
    const int cx = static_cast<int>(ci % kMacroDim);
    const int cy = static_cast<int>((ci / kMacroDim) % kMacroDim);
    const int cz = static_cast<int>(ci / (kMacroDim * kMacroDim));
    constexpr int kSide = 2 * kFrontierRadius + 1;
    int wx[kSide], wy[kSide], wz[kSide];
    for (int d = -kFrontierRadius; d <= kFrontierRadius; ++d) {
        const int idx = d + kFrontierRadius;
        wx[idx] = wrap_macro(cx + d);
        wy[idx] = wrap_macro(cy + d);
        wz[idx] = wrap_macro(cz + d);
    }
    std::size_t pages = 0;
    for (int iz = 0; iz < kSide; ++iz) {
        const std::size_t zBase =
            static_cast<std::size_t>(wz[iz]) * kMacroDim * kMacroDim;
        for (int iy = 0; iy < kSide; ++iy) {
            const std::size_t yzBase =
                zBase + static_cast<std::size_t>(wy[iy]) * kMacroDim;
            for (int ix = 0; ix < kSide; ++ix) {
                const auto ci2 = static_cast<std::uint32_t>(
                    yzBase + static_cast<std::size_t>(wx[ix]));
                if (f.paged(ci2)) continue;
                // Полная СТАТИКА страницы не получает (входа материи нет);
                // полный РЫХЛЫЙ — получает: он поедет целиком.
                if (cell_full_static_unpaged(types, masks, &f, ci2)) continue;
                materialize_unpaged_cell(f, types, masks, ci2);
                if (opened) opened->push_back(ci2);
                ++pages;
            }
        }
    }
    return pages;
}

FloorFrontierStats floor_open_frontier(World& w) {
    const auto t0 = std::chrono::steady_clock::now();
    FloorFrontierStats st;
    const std::uint8_t* mob = medium_mobile_data(w);
    if (!mob) return st;
    const std::vector<CellType>& types = w.grid().types();
    const std::vector<SubMask>& masks = w.grid().masks();
    SubField<CellType>* matsPtr = w.subfields().find<CellType>(kSubMaterialName);

    std::vector<std::uint32_t> smallSources;
    smallSources.reserve(32u);
    std::vector<std::uint64_t> srcBits;
    for (std::uint32_t ci = 0; ci < kMacroCells; ++ci) {
        if (mob[ci] == 0u || cell_full_static_with(types, masks, matsPtr, ci))
            continue;
        ++st.sources;
        if (srcBits.empty()) {
            if (smallSources.size() < 32u) {
                smallSources.push_back(ci);
            } else {
                srcBits.assign(kMacroCells / 64u, 0ull);
                for (std::uint32_t s : smallSources)
                    srcBits[s >> 6] |= 1ull << (s & 63u);
                srcBits[ci >> 6] |= 1ull << (ci & 63u);
            }
        } else {
            srcBits[ci >> 6] |= 1ull << (ci & 63u);
        }
    }

    if (st.sources == 0u) {
        st.ms = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - t0)
                    .count();
        return st;
    }

    if (srcBits.empty()) {
        for (std::uint32_t ci : smallSources)
            st.pages += open_frontier_cube(w, ci, nullptr);
    } else {
        constexpr std::size_t kRowWords = kMacroDim / 64u;
        constexpr std::size_t kSliceWords = kMacroDim * kRowWords;
        std::vector<std::uint64_t> bufB(kMacroCells / 64u, 0ull);

        std::array<std::uint64_t, kSliceWords> tmpA{};
        std::array<std::uint64_t, kSliceWords> tmpB{};
        for (std::size_t z = 0; z < static_cast<std::size_t>(kMacroDim); ++z) {
            const std::size_t zOff = z * kSliceWords;
            bool anyRow = false;
            for (std::size_t y = 0; y < static_cast<std::size_t>(kMacroDim); ++y) {
                const std::size_t r = zOff + y * kRowWords;
                const std::uint64_t w0 = srcBits[r];
                const std::uint64_t w1 = srcBits[r + 1];
                if ((w0 | w1) != 0ull) {
                    dilate_x_row_r6(w0, w1, tmpB[y * 2u], tmpB[y * 2u + 1u]);
                    anyRow = true;
                } else {
                    tmpB[y * 2u] = 0ull;
                    tmpB[y * 2u + 1u] = 0ull;
                }
            }
            if (!anyRow) continue;
            constexpr std::size_t kMaskY = static_cast<std::size_t>(kMacroDim - 1);
            for (std::size_t y = 0; y < static_cast<std::size_t>(kMacroDim); ++y) {
                const std::size_t p = (y - 1u) & kMaskY;
                tmpA[y * 2u] = tmpB[y * 2u] | tmpB[p * 2u];
                tmpA[y * 2u + 1u] = tmpB[y * 2u + 1u] | tmpB[p * 2u + 1u];
            }
            for (std::size_t y = 0; y < static_cast<std::size_t>(kMacroDim); ++y) {
                const std::size_t p = (y - 2u) & kMaskY;
                tmpB[y * 2u] = tmpA[y * 2u] | tmpA[p * 2u];
                tmpB[y * 2u + 1u] = tmpA[y * 2u + 1u] | tmpA[p * 2u + 1u];
            }
            for (std::size_t y = 0; y < static_cast<std::size_t>(kMacroDim); ++y) {
                const std::size_t p = (y - 3u) & kMaskY;
                tmpA[y * 2u] = tmpB[y * 2u] | tmpB[p * 2u];
                tmpA[y * 2u + 1u] = tmpB[y * 2u + 1u] | tmpB[p * 2u + 1u];
            }
            for (std::size_t y = 0; y < static_cast<std::size_t>(kMacroDim); ++y) {
                const std::size_t p = (y + 6u) & kMaskY;
                srcBits[zOff + y * 2u] = tmpA[y * 2u] | tmpA[p * 2u];
                srcBits[zOff + y * 2u + 1u] = tmpA[y * 2u + 1u] | tmpA[p * 2u + 1u];
            }
        }

        constexpr std::size_t kMaskZ = static_cast<std::size_t>(kMacroDim - 1);
        auto z_or = [&](const std::vector<std::uint64_t>& in,
                        std::vector<std::uint64_t>& out, int dz) {
            for (std::size_t z = 0; z < static_cast<std::size_t>(kMacroDim); ++z) {
                const std::size_t zp =
                    static_cast<std::size_t>(static_cast<int>(z) + dz) & kMaskZ;
                const std::uint64_t* a = in.data() + z * kSliceWords;
                const std::uint64_t* b = in.data() + zp * kSliceWords;
                std::uint64_t* dst = out.data() + z * kSliceWords;
                for (std::size_t i = 0; i < kSliceWords; ++i) dst[i] = a[i] | b[i];
            }
        };
        z_or(srcBits, bufB, -1);
        z_or(bufB, srcBits, -2);
        z_or(srcBits, bufB, -3);
        z_or(bufB, srcBits, 6);

        SubField<CellType>& f =
            matsPtr ? *matsPtr
                    : w.subfields().get_or_create<CellType>(kSubMaterialName);
        for (std::size_t wi = 0; wi < srcBits.size(); ++wi) {
            std::uint64_t word = srcBits[wi];
            while (word) {
                const int b = std::countr_zero(word);
                word &= word - 1;
                const auto ci =
                    static_cast<std::uint32_t>((wi << 6) + static_cast<std::size_t>(b));
                if (f.paged(ci)) continue;
                if (cell_full_static_unpaged(types, masks, &f, ci)) continue;
                materialize_unpaged_cell(f, types, masks, ci);
                ++st.pages;
            }
        }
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

    if (!mats && !stains) {
        st.scanned = cellsToScan;
        cursor = (cursor + cellsToScan) % kMacroCells;
        return st;
    }

    const bool hasMats = mats && mats->pages_in_use() > 0u;
    const bool hasStains = stains && stains->pages_in_use() > 0u;
    MacroGrid& grid = w.grid();
    const SubMask* maskData = grid.masks().data();
    const std::uint32_t* matPt = hasMats ? mats->page_table() : nullptr;
    const std::uint32_t* stPt = hasStains ? stains->page_table() : nullptr;
    constexpr std::uint32_t kNoPage = SubField<CellType>::kNoPage;

    std::size_t ci = cursor;
    bool held = holdGrid && holdGrid[hold_block_of_cell(ci)] != 0u;
    for (std::size_t k = 0; k < cellsToScan; ++k) {
        ++st.scanned;
        bool dirty = false;
        if (holdGrid && k != 0u && (ci & static_cast<std::size_t>(kSubDim - 1)) == 0u)
            held = holdGrid[hold_block_of_cell(ci)] != 0u;
        if (held) {
            ++st.heldSkipped;
        } else {
            if (fd) fd[ci >> 6] &= ~(std::uint64_t{1} << (ci & 63u));
            if (hasMats && matPt[ci] != kNoPage && uniform_mask(maskData[ci])) {
                CellType uniform{};
                if (mats->collapse_if_uniform(ci, &uniform)) {
                    set_cell_by_index(grid, ci, uniform);
                    ++st.matCollapsed;
                    dirty = true;
                }
            }
        }
        if (hasStains && stPt[ci] != kNoPage) {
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
