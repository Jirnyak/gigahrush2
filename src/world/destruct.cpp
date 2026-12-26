#include "world/destruct.h"

#include <bit>

#include <algorithm>
#include <cmath>
#include <numbers>

#include "world/matter_stamp.h"
#include "world/medium.h"

namespace giga {
namespace {

void dedup_dirty_tail(std::vector<std::uint32_t>& dirty, std::size_t from) {
    if (dirty.size() <= from + 1u) return;
    auto beg = dirty.begin() + static_cast<std::ptrdiff_t>(from);
    std::sort(beg, dirty.end());
    dirty.erase(std::unique(beg, dirty.end()), dirty.end());
}

inline bool remove_key_raw(World& w, SubField<CellType>*& mats,
                           std::uint32_t ci, int bit, bool cellShielded,
                           std::vector<std::uint32_t>& dirty) {
    if (cellShielded && w.masks().shielded(ci, bit)) return false;
    MacroGrid& grid = w.grid();
    SubMask& m = grid.masks_mut()[ci];
    const bool wasUniformMedium =
        m.empty() && material_is_medium(grid.types()[ci]);
    const bool hadBit = m.test(bit);
    if (hadBit) {
        m.clear(bit);
        w.support().touch(place_of_index(ci, bit).key);
    }
    dirty.push_back(ci);
    CellType* pg = mats ? mats->page(ci) : nullptr;
    if (!pg && (mats || wasUniformMedium)) {
        SubField<CellType>& sm =
            mats ? *mats : w.get_or_create_sub_material();
        mats = &sm;
        pg = matter_page(w.grid(), sm, ci);
    }
    if (pg) {
        pg[bit] = kCellAir;
    } else if (m.empty()) {
        grid.types_mut()[ci] = kCellAir;
    }
    return true;
}

void settle_carved_dirty(World& w, SubField<CellType>* mats,
                         const std::vector<std::uint32_t>& dirty) {
    MacroGrid& grid = w.grid();
    for (const std::uint32_t ci : dirty) {
        if (mats && grid.masks()[ci].empty()) {
            CellType uniform{};
            if (mats->collapse_if_uniform(ci, &uniform))
                grid.types_mut()[ci] = uniform;
        }
    }
}

void recount_dirty_medium(World& w, const std::vector<std::uint32_t>& dirty) {
    if (!w.has_any_medium_field()) return;
    for (const std::uint32_t ci : dirty) medium_recount_if_present(w, ci);
}

void finalize_dirty(CarveResult& out) {
    std::sort(out.dirtyCells.begin(), out.dirtyCells.end());
    out.dirtyCells.erase(
        std::unique(out.dirtyCells.begin(), out.dirtyCells.end()),
        out.dirtyCells.end());
}

template <bool kPour>
inline bool write_matter_atom_impl(
    World& w, int cx, int cy, int cz, int sx, int sy, int sz, CellType mat,
    std::vector<std::uint32_t>* dirtyCells, bool* outMaskChanged, bool* outSolidChanged) {
    if (mat >= kMatCount || sx < 0 || sx >= kSubDim || sy < 0 ||
        sy >= kSubDim || sz < 0 || sz >= kSubDim)
        return false;
    cx = wrap_macro(cx);
    cy = wrap_macro(cy);
    cz = wrap_macro(cz);
    const std::size_t ci = macro_index(cx, cy, cz);
    const int bit = sub_bit(sx, sy, sz);
    if (w.masks().shielded(ci, bit)) return false;
    MacroGrid& grid = w.grid();
    const SubMask& mask = grid.masks()[ci];
    const bool hadBit = mask.test(bit);
    SubField<CellType>* sf = w.cached_sub_material();
    const CellType* pg = sf ? sf->page(ci) : nullptr;
    CellType curMat;
    if (pg) {
        curMat = pg[bit];
    } else {
        const CellType base = grid.types()[ci];
        if (mask.empty())
            curMat = material_is_medium(base) ? base : kCellAir;
        else
            curMat = hadBit ? base : kCellAir;
    }
    if (kPour && (hadBit || curMat != kCellAir)) return false;
    const bool wantBit =
        mat != kCellAir && material_phase(mat) == MatPhase::Solid;
    if (hadBit == wantBit && curMat == mat) return false;
    SubField<CellType>& sm = sf ? *sf : w.get_or_create_sub_material();
    matter_page(grid, sm, ci);
    matter_row(grid, sm, ci, bit >> 6, std::uint64_t{1} << (bit & 63), mat);
    const bool maskChg = hadBit != wantBit;
    const bool solidChg = maskChg || material_bears_load(curMat) ||
                          material_bears_load(mat);
    if (solidChg) w.support().touch(place_of_index(ci, bit).key);
    if (!kPour && w.has_any_medium_field()) medium_recount_if_present(w, ci);
    if (dirtyCells) dirtyCells->push_back(static_cast<std::uint32_t>(ci));
    if (outMaskChanged && maskChg) *outMaskChanged = true;
    if (outSolidChanged && solidChg) *outSolidChanged = true;
    return true;
}

void settle_and_recount_dirty_cells(World& w,
                                    const std::vector<std::uint32_t>& dirty,
                                    std::size_t from) {
    if (from >= dirty.size()) return;
    SubField<CellType>* mats = w.cached_sub_material();
    const bool hasMed = w.has_any_medium_field();
    MacroGrid& grid = w.grid();
    for (std::size_t i = from; i < dirty.size(); ++i) {
        const std::uint32_t ci = dirty[i];
        if (mats && uniform_mask(grid.masks()[ci])) {
            CellType uniform{};
            if (mats->collapse_if_uniform(ci, &uniform))
                grid.types_mut()[ci] = uniform;
        }
        if (hasMed) medium_recount_if_present(w, ci);
    }
}

}

std::uint32_t carve_hash(std::uint32_t seed, std::uint32_t cell,
                         std::uint32_t bit) {
    std::uint32_t h = seed * 0x9E3779B9u;
    h ^= cell + 0x7F4A7C15u + (h << 6) + (h >> 2);
    h *= 0x85EBCA6Bu;
    h ^= bit + (h << 6) + (h >> 2);
    h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h;
}

bool carve_roll(std::uint32_t h, std::uint16_t power, std::uint16_t hardness) {
    if (power == 0) return false;
    if (hardness == 0) return true;
    if (static_cast<std::uint32_t>(power) * kCarveEnduranceInv < hardness)
        return false;
    // P(remove) = min(1, power / hardness), decided against a 16-bit slice of
    // the hash. power == hardness makes the inequality unconditionally true.
    return static_cast<std::uint64_t>(h & 0xFFFFu) * hardness <
           (static_cast<std::uint64_t>(power) << 16);
}

CellType atom_at(const World& w, const vec3& p) {
    const auto sub = [](float m) {
        return static_cast<int>(std::floor(m / kVoxelSize)) & (kSubDim - 1);
    };
    return sub_material_at(w, cell_of_metres(p.x), cell_of_metres(p.y), cell_of_metres(p.z),
                           sub(p.x), sub(p.y), sub(p.z));
}

CellType sub_material_at(const World& w, int cx, int cy, int cz, int sx,
                         int sy, int sz) {
    if (sx < 0 || sx >= kSubDim || sy < 0 || sy >= kSubDim || sz < 0 ||
        sz >= kSubDim)
        return kCellAir;
    const std::size_t ci =
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
    const SubField<CellType>* f = w.cached_sub_material();
    if (f) {
        if (const CellType* pg = f->page(ci)) return pg[sub_bit(sx, sy, sz)];
    }
    const CellType base = w.grid().types()[ci];
    const SubMask& m = w.grid().masks()[ci];
    if (m.empty()) return material_is_medium(base) ? base : kCellAir;
    return m.test(sub_bit(sx, sy, sz)) ? base : kCellAir;
}

bool settle_sub_page(World& w, std::size_t ci) {
    if (ci >= kMacroCells) return false;
    SubField<CellType>* f = w.cached_sub_material();
    if (!f) return false;
    if (!uniform_mask(w.grid().masks()[ci])) return false;
    CellType uniform{};
    if (!f->collapse_if_uniform(ci, &uniform)) return false;
    w.grid().types_mut()[ci] = uniform;
    return true;
}

bool write_matter_atom(World& w, int cx, int cy, int cz, int sx, int sy, int sz,
                       CellType mat, std::vector<std::uint32_t>* dirtyCells,
                       bool* outMaskChanged, bool* outSolidChanged) {
    return write_matter_atom_impl<false>(w, cx, cy, cz, sx, sy, sz, mat, dirtyCells,
                                         outMaskChanged, outSolidChanged);
}

void write_matter_cell(World& w, const MaskCell& cell, CellType mat,
                       std::vector<std::uint32_t>& dirtyCells) {
    if (cell.ci >= kMacroCells || mat >= kMatCount || cell.allow.empty()) return;
    const std::size_t ci = cell.ci;
    MacroGrid& grid = w.grid();
    SubField<CellType>& sm = w.get_or_create_sub_material();
    matter_page(grid, sm, ci);
    SupportCourt& court = w.support();
    for (int layer = 0; layer < kSubDim; ++layer) {
        matter_row(grid, sm, ci, layer, cell.allow.words[layer], mat);
        for (std::uint64_t b = cell.allow.words[layer]; b != 0ull; b &= b - 1ull)
            court.touch(place_of_index(ci, layer * 64 + std::countr_zero(b)).key);
    }
    medium_recount_if_present(w, ci);
    dirtyCells.push_back(static_cast<std::uint32_t>(ci));
}

int pour_matter(World& w, const vec3& pos, CellType mat, int count,
                std::vector<std::uint32_t>& dirtyCells) {
    if (count <= 0 || mat >= kMatCount || mat == kCellAir ||
        !std::isfinite(pos.x) || !std::isfinite(pos.y) ||
        !std::isfinite(pos.z))
        return 0;
    const std::uint32_t limit = static_cast<std::uint32_t>(count);
    std::uint32_t written = 0;
    const float sv = kVoxelSize;
    const int gx = static_cast<int>(std::floor(wrapf(pos.x, kWorldExtent) / sv));
    const int gy = static_cast<int>(std::floor(wrapf(pos.y, kWorldExtent) / sv));
    const int gz = static_cast<int>(std::floor(wrapf(pos.z, kWorldExtent) / sv));
    // Куб (2*span+1)^3 >= limit: 1->27, 2->125, 3->343, 4->729 (потолок 1 м).
    const int baseSpan = limit <= 27u ? 1 : (limit <= 125u ? 2 : (limit <= 343u ? 3 : 4));
    const std::size_t dirtyStart = dirtyCells.size();
    auto sweep_shell = [&](int span, int minRing, int skipInner) {
        const int maxRing = span * span * 3;
        for (int ring = minRing; ring <= maxRing && written < limit; ++ring) {
            for (int dz = -span; dz <= span && written < limit; ++dz) {
                for (int dy = -span; dy <= span && written < limit; ++dy) {
                    for (int dx = -span; dx <= span && written < limit; ++dx) {
                        if (dx * dx + dy * dy + dz * dz != ring) continue;
                        if (skipInner >= 0 && std::abs(dx) <= skipInner &&
                            std::abs(dy) <= skipInner && std::abs(dz) <= skipInner)
                            continue;
                        const int ax = (gx + dx) & kSubGridMask;
                        const int ay = (gy + dy) & kSubGridMask;
                        const int az = (gz + dz) & kSubGridMask;
                        if (write_matter_atom_impl<true>(
                                w, ax >> 3, ay >> 3, az >> 3, ax & 7, ay & 7,
                                az & 7, mat, &dirtyCells, nullptr, nullptr))
                            ++written;
                    }
                }
            }
        }
    };
    sweep_shell(baseSpan, 0, -1);
    if (written > 0u && written < limit) {
        const int extSpan = baseSpan < 5 ? baseSpan + 1 : 5;
        sweep_shell(extSpan, (baseSpan + 1) * (baseSpan + 1), baseSpan);
    }
    dedup_dirty_tail(dirtyCells, dirtyStart);
    settle_and_recount_dirty_cells(w, dirtyCells, dirtyStart);
    return static_cast<int>(written);
}

namespace {

constexpr std::uint16_t min_solid_hardness() {
    std::uint16_t m = 0xFFFF;
    for (std::size_t i = 0; i < kMatCount; ++i)
        if (kMatPhase[i] == static_cast<std::uint8_t>(MatPhase::Solid) &&
            kMatHardness[i] > 0 && kMatHardness[i] < m)
            m = kMatHardness[i];
    return m;
}
constexpr std::uint16_t kMinSolidHardness = min_solid_hardness();
// доля ниже предела выносливости самого мягкого твёрдого не ломает ничего
constexpr float kStrikeFloorShare =
    static_cast<float>(kMinSolidHardness) / static_cast<float>(kCarveEnduranceInv);

constexpr std::uint32_t kStrikeRelBias = 128u;

std::uint32_t pack_rel(int rx, int ry, int rz) {
    return static_cast<std::uint32_t>(rx + static_cast<int>(kStrikeRelBias)) |
           (static_cast<std::uint32_t>(ry + static_cast<int>(kStrikeRelBias)) << 8) |
           (static_cast<std::uint32_t>(rz + static_cast<int>(kStrikeRelBias)) << 16);
}

int unpack_rel(std::uint32_t v, int shift) {
    return static_cast<int>((v >> shift) & 0xFFu) - static_cast<int>(kStrikeRelBias);
}

bool strike_nearer(const StrikeAtom& a, const StrikeAtom& b) {
    return a.d2 > b.d2 || (a.d2 == b.d2 && a.tie > b.tie);
}

float cell_dmin(float c, int m) {
    const float lo = static_cast<float>(m * kSubDim) + 0.5f;
    const float hi = static_cast<float>(m * kSubDim + kSubDim) - 0.5f;
    return c < lo ? lo - c : (c > hi ? c - hi : 0.0f);
}

}

std::int32_t carve_sphere(World& w, const CarveOp& op, CarveScratch& scratch,
                          CarveResult& out) {
    out.clear();
    if (!(op.energy > 0.0f) || !std::isfinite(op.energy) ||
        !std::isfinite(op.x) || !std::isfinite(op.y) || !std::isfinite(op.z))
        return 0;
    SubField<CellType>* mats = w.cached_sub_material();
    const MacroGrid& grid = w.grid();

    const float inv = 1.0f / kVoxelSize;
    const float c[3] = {wrapf(op.x, kWorldExtent) * inv,
                        wrapf(op.y, kWorldExtent) * inv,
                        wrapf(op.z, kWorldExtent) * inv};
    const float fourPi = 4.0f * std::numbers::pi_v<float>;
    // Досягаемость зажата до четверти тора (64 м): коробка обхода не перекрывает сама себя через шов
    const float reach =
        std::min(std::sqrt(op.energy / (fourPi * kStrikeFloorShare)),
                 static_cast<float>(kSubGridDim) * 0.25f);
    const float reach2 = reach * reach;
    int home[3];
    int lo[3];
    int hi[3];
    for (int a = 0; a < 3; ++a) {
        home[a] = static_cast<int>(std::floor(c[a])) / kSubDim;
        lo[a] = static_cast<int>(std::floor((c[a] - reach) / kSubDim));
        hi[a] = static_cast<int>(std::floor((c[a] + reach) / kSubDim));
    }

    const std::size_t buckets = static_cast<std::size_t>(std::ceil(reach)) + 2u;
    scratch.strikeCellCount.assign(buckets + 1u, 0u);
    scratch.strikeCells.clear();
    for (int mz = lo[2]; mz <= hi[2]; ++mz) {
        const float dz = cell_dmin(c[2], mz);
        for (int my = lo[1]; my <= hi[1]; ++my) {
            const float dy = cell_dmin(c[1], my);
            for (int mx = lo[0]; mx <= hi[0]; ++mx) {
                const float dx = cell_dmin(c[0], mx);
                const float dmin2 = dx * dx + dy * dy + dz * dz;
                if (dmin2 > reach2) continue;
                const std::size_t ci =
                    macro_index(wrap_macro(mx), wrap_macro(my), wrap_macro(mz));
                if (grid.masks()[ci].empty()) continue;
                if ((mats == nullptr || mats->page(ci) == nullptr) &&
                    static_cast<std::uint32_t>(strike_power(op.energy, dmin2)) *
                            kCarveEnduranceInv <
                        material_hardness(grid.types()[ci]))
                    continue;
                const std::uint32_t b =
                    static_cast<std::uint32_t>(std::sqrt(dmin2));
                ++scratch.strikeCellCount[b];
                scratch.strikeCells.push_back(b);
                scratch.strikeCells.push_back(
                    pack_rel(mx - home[0], my - home[1], mz - home[2]));
            }
        }
    }
    const std::size_t nCells = scratch.strikeCells.size() / 2u;
    std::uint32_t run = 0;
    for (std::size_t b = 0; b <= buckets; ++b) {
        const std::uint32_t n = scratch.strikeCellCount[b];
        scratch.strikeCellCount[b] = run;
        run += n;
    }
    scratch.strikeCells.resize(nCells * 3u);
    for (std::size_t i = 0; i < nCells; ++i) {
        const std::uint32_t b = scratch.strikeCells[2u * i];
        scratch.strikeCells[2u * nCells + scratch.strikeCellCount[b]++] =
            scratch.strikeCells[2u * i + 1u];
    }
    const std::uint32_t* sorted = scratch.strikeCells.data() + 2u * nCells;

    auto activate = [&](std::uint32_t rel) {
        const int m[3] = {home[0] + unpack_rel(rel, 0), home[1] + unpack_rel(rel, 8),
                          home[2] + unpack_rel(rel, 16)};
        const std::uint32_t ci = static_cast<std::uint32_t>(
            macro_index(wrap_macro(m[0]), wrap_macro(m[1]), wrap_macro(m[2])));
        const SubMask& mask = grid.masks()[ci];
        const CellType* pg = mats ? mats->page(ci) : nullptr;
        const CellType base = grid.types()[ci];
        for (std::size_t word = 0; word < kSubMaskWords; ++word) {
            std::uint64_t bits = mask.words[word];
            while (bits != 0u) {
                const int bit = static_cast<int>(word) * 64 + std::countr_zero(bits);
                bits &= bits - 1u;
                const float dx = static_cast<float>(m[0] * kSubDim + (bit & 7)) + 0.5f - c[0];
                const float dy =
                    static_cast<float>(m[1] * kSubDim + ((bit >> 3) & 7)) + 0.5f - c[1];
                const float dz = static_cast<float>(m[2] * kSubDim + (bit >> 6)) + 0.5f - c[2];
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 > reach2) continue;
                if (static_cast<std::uint32_t>(strike_power(op.energy, d2)) * kCarveEnduranceInv <
                    material_hardness(pg ? pg[bit] : base))
                    continue;
                scratch.strikeAtoms.push_back(StrikeAtom{
                    d2, carve_hash(~op.seed, ci, static_cast<std::uint32_t>(bit)), ci,
                    static_cast<std::uint32_t>(bit)});
                std::push_heap(scratch.strikeAtoms.begin(), scratch.strikeAtoms.end(),
                               strike_nearer);
            }
        }
    };

    scratch.strikeAtoms.clear();
    float budget = op.energy;
    std::size_t next = 0;
    while (budget >= static_cast<float>(kMinSolidHardness)) {
        const bool haveAtom = !scratch.strikeAtoms.empty();
        if (next < nCells) {
            const std::uint32_t rel = sorted[next];
            const int m[3] = {home[0] + unpack_rel(rel, 0),
                              home[1] + unpack_rel(rel, 8),
                              home[2] + unpack_rel(rel, 16)};
            const float ddx = cell_dmin(c[0], m[0]);
            const float ddy = cell_dmin(c[1], m[1]);
            const float ddz = cell_dmin(c[2], m[2]);
            const float cellD2 = ddx * ddx + ddy * ddy + ddz * ddz;
            if (!haveAtom || cellD2 <= scratch.strikeAtoms.front().d2) {
                activate(rel);
                ++next;
                continue;
            }
        } else if (!haveAtom) {
            break;
        }
        std::pop_heap(scratch.strikeAtoms.begin(), scratch.strikeAtoms.end(),
                      strike_nearer);
        const StrikeAtom at = scratch.strikeAtoms.back();
        scratch.strikeAtoms.pop_back();
        const std::uint16_t power = strike_power(op.energy, at.d2);
        if (static_cast<float>(power) < kStrikeFloorShare) break;
        const CellType* pg = mats ? mats->page(at.cell) : nullptr;
        const CellType mat = pg ? pg[at.bit] : grid.types()[at.cell];
        const std::uint16_t hardness = material_hardness(mat);
        if (static_cast<float>(hardness) > budget) continue;
        if (!carve_roll(carve_hash(op.seed, at.cell, at.bit), power, hardness)) continue;
        // Твёрдое под маской берёт из удара свою твёрдость, как сломанное, но остаётся: стена — щит
        budget -= static_cast<float>(hardness);
        if (!remove_key_raw(w, mats, at.cell, static_cast<int>(at.bit),
                            material_bears_load(mat) && w.masks().shielded_cell(at.cell),
                            out.dirtyCells))
            continue;
        out.destroyed.push_back(
            CarvedVoxel{at.cell, static_cast<std::uint16_t>(at.bit), mat});
    }

    if (!out.dirtyCells.empty()) {
        finalize_dirty(out);
        settle_carved_dirty(w, mats, out.dirtyCells);
        recount_dirty_medium(w, out.dirtyCells);
    }
    return static_cast<std::int32_t>(out.destroyed.size());
}

}
