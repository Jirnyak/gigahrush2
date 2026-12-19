#include "core/jobs.h"
#include "world/destruct.h"

#include <bit>
#include <cstdio>

#include <algorithm>
#include <cmath>

#include "world/medium.h"
#include "world/stain.h"

namespace giga {
namespace {

static_assert(kSubDim == 8,
              "pack_key/unpack_key/key_at hardcode the 8^3 sub-voxel packing");
inline std::uint32_t pack_key(std::uint32_t ci, std::uint32_t bit) {
    return place_of_index(ci, static_cast<int>(bit)).key;
}

struct SubCoord {
    int cx, cy, cz; // macro cell, canonical range
    int sx, sy, sz; // sub-voxel inside the cell
};

inline SubCoord unpack_key(std::uint32_t key) {
    const std::uint32_t ci = key >> 9, bit = key & 511u;
    SubCoord c;
    c.cx = static_cast<int>(ci & 127u);
    c.cy = static_cast<int>((ci >> 7) & 127u);
    c.cz = static_cast<int>(ci >> 14);
    c.sx = static_cast<int>(bit & 7u);
    c.sy = static_cast<int>((bit >> 3) & 7u);
    c.sz = static_cast<int>(bit >> 6);
    return c;
}

// Key from ABSOLUTE sub-voxel coordinates; wraps on the 1024^3 sub torus with
// a mask (power of two).
inline std::uint32_t key_at(int ax, int ay, int az) {
    ax &= kSubGridMask;
    ay &= kSubGridMask;
    az &= kSubGridMask;
    const std::uint32_t ci = static_cast<std::uint32_t>(
        macro_index(ax >> 3, ay >> 3, az >> 3));
    const std::uint32_t bit =
        static_cast<std::uint32_t>(sub_bit(ax & 7, ay & 7, az & 7));
    return pack_key(ci, bit);
}

inline bool solid_key(const MacroGrid& g, std::uint32_t key) {
    return g.masks()[key >> 9].test(static_cast<int>(key & 511u));
}

std::uint64_t g_supportGen = 0;
MatterWriteCounters g_matterCounters{};
CarveDiagCounters g_carveDiag{};

void dedup_dirty_tail(std::vector<std::uint32_t>& dirty, std::size_t from) {
    if (dirty.size() <= from + 1u) return;
    auto beg = dirty.begin() + static_cast<std::ptrdiff_t>(from);
    std::sort(beg, dirty.end());
    dirty.erase(std::unique(beg, dirty.end()), dirty.end());
}

inline CellType mat_key(const World& w, const SubField<CellType>* mats,
                        std::uint32_t key) {
    const std::size_t ci = key >> 9;
    const CellType base = w.grid().types()[ci];
    return mats ? mats->at(ci, static_cast<int>(key & 511u), base) : base;
}

inline bool atom_exists(const World& w, const SubField<CellType>* mats,
                        std::uint32_t key) {
    if (solid_key(w.grid(), key)) return true;
    const std::size_t ci = key >> 9;
    if (mats && mats->paged(ci))
        return mats->page(ci)[key & 511u] != kCellAir;
    return w.grid().masks()[ci].empty() &&
           material_is_medium(w.grid().types()[ci]);
}

inline CellType* materialize_sub_page_cached(World& w, SubField<CellType>& f,
                                             std::size_t ci) {
    if (CellType* pg = f.page(ci)) return pg;
    const CellType base = w.grid().types()[ci];
    CellType* pg = f.ensure_page(ci, base);
    const SubMask& m = w.grid().masks()[ci];
    const bool uniformMedium = m.empty() && material_is_medium(base);
    if (!m.full() && !uniformMedium) {
        if (m.empty()) {
            if (base != kCellAir) std::fill_n(pg, kSubVoxels, kCellAir);
        } else {
            for (int layer = 0; layer < kSubDim; ++layer) {
                std::uint64_t inv = ~m.words[layer];
                if (inv == 0ull) continue;
                const int baseBit = layer * 64;
                if (inv == ~std::uint64_t{0}) {
                    std::fill_n(pg + baseBit, 64, kCellAir);
                } else {
                    while (inv != 0ull) {
                        const int b = std::countr_zero(inv);
                        inv &= inv - 1ull;
                        pg[baseBit + b] = kCellAir;
                    }
                }
            }
        }
    }
    return pg;
}

inline bool remove_key_raw(World& w, SubField<CellType>*& mats,
                           SubField<StainRGB>* stains, std::uint32_t ci,
                           int bit, bool cellShielded,
                           std::vector<std::uint32_t>& dirty,
                           std::uint32_t* shieldedOut = nullptr) {
    if (cellShielded && w.masks().shielded(ci, bit)) {
        ++g_carveDiag.shieldRejects;
        if (shieldedOut) ++(*shieldedOut);
        return false;
    }
    MacroGrid& grid = w.grid();
    SubMask& m = grid.masks_mut()[ci];
    const bool wasUniformMedium =
        m.empty() && material_is_medium(grid.types()[ci]);
    const bool hadBit = m.test(bit);
    if (hadBit) {
        m.clear(bit);
        ++g_supportGen;
    }
    dirty.push_back(ci);
    CellType* pg = mats ? mats->page(ci) : nullptr;
    if (!pg && (mats || wasUniformMedium)) {
        SubField<CellType>& sm =
            mats ? *mats : w.get_or_create_sub_material();
        mats = &sm;
        pg = materialize_sub_page_cached(w, sm, ci);
    }
    if (pg) {
        pg[bit] = kCellAir;
    } else if (m.empty()) {
        grid.types_mut()[ci] = kCellAir;
    }
    if (stains && stains->paged(ci)) stains->page(ci)[bit] = StainRGB{};
    return true;
}

void settle_carved_dirty(World& w, SubField<CellType>* mats,
                         SubField<StainRGB>* stains,
                         const std::vector<std::uint32_t>& dirty) {
    MacroGrid& grid = w.grid();
    for (const std::uint32_t ci : dirty) {
        if (mats && grid.masks()[ci].empty()) {
            CellType uniform{};
            if (mats->collapse_if_uniform(ci, &uniform))
                grid.types_mut()[ci] = uniform;
        }
        if (stains && stains->paged(ci)) {
            const StainRGB* sp = stains->page(ci);
            if (sp[0] == StainRGB{}) stains->collapse_if_uniform(ci, nullptr);
        }
    }
}

void recount_dirty_medium(World& w, const std::vector<std::uint32_t>& dirty) {
    if (!w.has_any_medium_field()) return;
    for (const std::uint32_t ci : dirty) medium_recount_if_present(w, ci);
}

class VisitedSet {
public:
    VisitedSet(CarveScratch& s, std::size_t hint) : s_(s) {
        std::size_t want = 64;
        while (want < hint * 4) want <<= 1;
        if (s_.slots.size() < want) {
            s_.slots.assign(want, 0);
            s_.runs.assign(want, 0);
            s_.used.clear();
        } else {
            for (std::uint32_t i : s_.used) s_.slots[i] = 0;
            s_.used.clear();
        }
        mask_ = static_cast<std::uint32_t>(s_.slots.size() - 1);
    }

    int probe(std::uint32_t key, std::uint32_t run) {
        if ((s_.used.size() + 1) * 2 > s_.slots.size()) grow();
        const std::uint32_t v = key + 1;
        std::uint32_t i = mix(key) & mask_;
        while (true) {
            const std::uint32_t cur = s_.slots[i];
            if (cur == 0) {
                s_.slots[i] = v;
                s_.runs[i] = run;
                s_.used.push_back(i);
                return 1;
            }
            if (cur == v) {
                if (s_.runs[i] == kEscalatedRun) return -2;
                return s_.runs[i] == run ? 0 : -1;
            }
            i = (i + 1) & mask_;
        }
    }

    static constexpr std::uint32_t kEscalatedRun = 0xFFFFFFFFu;
    void mark_escalated(std::size_t usedMark) {
        for (std::size_t k = usedMark; k < s_.used.size(); ++k)
            s_.runs[s_.used[k]] = kEscalatedRun;
    }
    std::size_t used_mark() const { return s_.used.size(); }

private:
    static std::uint32_t mix(std::uint32_t k) {
        k *= 0x9E3779B9u;
        k ^= k >> 16;
        return k;
    }
    void grow() {
        std::vector<std::uint32_t> keys, runs;
        keys.reserve(s_.used.size());
        runs.reserve(s_.used.size());
        for (std::uint32_t i : s_.used) {
            keys.push_back(s_.slots[i] - 1);
            runs.push_back(s_.runs[i]);
        }
        const std::size_t n = s_.slots.size() * 2;
        s_.slots.assign(n, 0);
        s_.runs.assign(n, 0);
        s_.used.clear();
        mask_ = static_cast<std::uint32_t>(n - 1);
        for (std::size_t j = 0; j < keys.size(); ++j) {
            std::uint32_t i = mix(keys[j]) & mask_;
            while (s_.slots[i]) i = (i + 1) & mask_;
            s_.slots[i] = keys[j] + 1;
            s_.runs[i] = runs[j];
            s_.used.push_back(i);
        }
    }

    CarveScratch& s_;
    std::uint32_t mask_ = 0;
};

const int kDir6[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                         {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};

constexpr std::uint64_t kSxNo7 = 0x7F7F7F7F7F7F7F7Full; // sx<=6 (перед <<1)
constexpr std::uint64_t kSxNo0 = 0xFEFEFEFEFEFEFEFEull; // sx>=1 (перед >>1)
constexpr std::uint64_t kSx7 = ~kSxNo7;
constexpr std::uint64_t kSx0 = ~kSxNo0;
constexpr std::uint64_t kSy7 = 0xFF00000000000000ull;
constexpr std::uint64_t kSy0 = 0x00000000000000FFull;

// Один шаг роста компонента внутри клетки (на месте; сходится к неподвижной
// точке — рост монотонный). Возвращает «изменилось ли».
inline bool comp_grow(std::uint64_t* b, const std::uint64_t* mask) {
    bool changed = false;
    for (int i = 0; i < 8; ++i) {
        std::uint64_t g = ((b[i] & kSxNo7) << 1) | ((b[i] & kSxNo0) >> 1) |
                          (b[i] << 8) | (b[i] >> 8);
        if (i > 0) g |= b[i - 1];
        if (i < 7) g |= b[i + 1];
        g = (b[i] | g) & mask[i];
        if (g != b[i]) {
            b[i] = g;
            changed = true;
        }
    }
    return changed;
}

void load_bearing_words(const World& w, const SubField<CellType>* mats,
                        std::uint32_t ci, std::uint64_t out[8]) {
    const SubMask& m = w.grid().masks()[ci];
    const CellType* pg = (mats && mats->paged(ci)) ? mats->page(ci) : nullptr;
    if (!pg) {
        // Бесстраничная клетка однородна: kMatFlow решает за все атомы разом.
        const std::uint64_t keep =
            material_bears_load(w.grid().types()[ci]) ? ~std::uint64_t{0}
                                                      : std::uint64_t{0};
        for (int i = 0; i < 8; ++i) out[i] = m.words[i] & keep;
        return;
    }
    const CellType base = w.grid().types()[ci];
    for (int i = 0; i < 8; ++i) {
        std::uint64_t bits = m.words[i], keep = 0;
        while (bits != 0) {
            const int b = std::countr_zero(bits);
            bits &= bits - 1;
            CellType mt = pg[i * 64 + b];
            if (mt == kCellAir) mt = base;
            if (material_bears_load(mt)) keep |= std::uint64_t{1} << b;
        }
        out[i] = keep;
    }
}

void part_cache_reset(CarveScratch& s) {
    if (s.cellSlotKey.size() < 16384) {
        s.cellSlotKey.assign(16384, 0);
        s.cellSlotVal.assign(16384, 0);
        s.cellSlotUsed.clear();
    } else {
        for (std::uint32_t i : s.cellSlotUsed) s.cellSlotKey[i] = 0;
        s.cellSlotUsed.clear();
    }
    s.partFirst.clear();
    s.partCount.clear();
    s.compWords.clear();
}

void part_cache_grow(CarveScratch& s) {
    std::vector<std::uint32_t> keys, vals;
    keys.reserve(s.cellSlotUsed.size());
    vals.reserve(s.cellSlotUsed.size());
    for (std::uint32_t i : s.cellSlotUsed) {
        keys.push_back(s.cellSlotKey[i]);
        vals.push_back(s.cellSlotVal[i]);
    }
    const std::size_t n = s.cellSlotKey.size() * 2;
    s.cellSlotKey.assign(n, 0);
    s.cellSlotVal.assign(n, 0);
    s.cellSlotUsed.clear();
    const std::uint32_t mask = static_cast<std::uint32_t>(n - 1);
    for (std::size_t j = 0; j < keys.size(); ++j) {
        std::uint32_t i = (keys[j] * 0x9E3779B9u) >> 3 & mask;
        while (s.cellSlotKey[i]) i = (i + 1) & mask;
        s.cellSlotKey[i] = keys[j];
        s.cellSlotVal[i] = vals[j];
        s.cellSlotUsed.push_back(i);
    }
}

std::uint32_t cell_partition(const World& w, const SubField<CellType>* mats,
                             CarveScratch& s, std::uint32_t ci) {
    if ((s.cellSlotUsed.size() + 1) * 2 > s.cellSlotKey.size())
        part_cache_grow(s);
    const std::uint32_t mask =
        static_cast<std::uint32_t>(s.cellSlotKey.size() - 1);
    std::uint32_t i = ((ci + 1) * 0x9E3779B9u) >> 3 & mask;
    while (true) {
        const std::uint32_t k = s.cellSlotKey[i];
        if (k == ci + 1) return s.cellSlotVal[i];
        if (k == 0) break;
        i = (i + 1) & mask;
    }
    std::uint64_t sw[8];
    load_bearing_words(w, mats, ci, sw);
    bool full = true;
    for (int wi = 0; wi < 8 && full; ++wi) full = sw[wi] == ~std::uint64_t{0};
    const std::uint32_t entry = static_cast<std::uint32_t>(s.partFirst.size());
    const std::uint32_t first =
        static_cast<std::uint32_t>(s.compWords.size() / 8);
    std::uint16_t count = 0;
    if (full) {
        for (int wi = 0; wi < 8; ++wi) s.compWords.push_back(~std::uint64_t{0});
        count = 1;
    } else {
        std::uint64_t rest[8];
        for (int wi = 0; wi < 8; ++wi) rest[wi] = sw[wi];
        std::uint64_t comp[8];
        for (;;) {
            int seedW = -1;
            for (int wi = 0; wi < 8; ++wi)
                if (rest[wi] != 0) {
                    seedW = wi;
                    break;
                }
            if (seedW < 0) break;
            for (int wi = 0; wi < 8; ++wi) comp[wi] = 0;
            comp[seedW] = rest[seedW] & (~rest[seedW] + 1); // низший бит
            while (comp_grow(comp, sw)) {
            }
            for (int wi = 0; wi < 8; ++wi) {
                s.compWords.push_back(comp[wi]);
                rest[wi] &= ~comp[wi];
            }
            ++count;
        }
    }
    s.partFirst.push_back(first);
    s.partCount.push_back(count);
    s.cellSlotKey[i] = ci + 1;
    s.cellSlotVal[i] = entry;
    s.cellSlotUsed.push_back(i);
    return entry;
}

std::uint32_t node_of_atom(const World& w, const SubField<CellType>* mats,
                           CarveScratch& s, std::uint32_t key) {
    const std::uint32_t ci = key >> 9;
    const std::uint32_t bit = key & 511u;
    const std::uint32_t e = cell_partition(w, mats, s, ci);
    const std::uint32_t first = s.partFirst[e];
    const int wi = static_cast<int>(bit >> 6);
    const std::uint64_t b = std::uint64_t{1} << (bit & 63u);
    for (std::uint16_t j = 0; j < s.partCount[e]; ++j)
        if (s.compWords[(first + j) * 8 + static_cast<std::uint32_t>(wi)] & b)
            return (ci << 8) | j;
    return 0xFFFFFFFFu;
}

std::uint32_t g_detachCapEvents = 0;

inline std::uint64_t face_overlap(const std::uint64_t cw[8], int d,
                                  const SubMask& nm, std::uint64_t nb[8]) {
    std::uint64_t any = 0;
    switch (d) {
    case 0:
        for (int w = 0; w < 8; ++w)
            any |= nb[w] = ((cw[w] & kSx7) >> 7) & nm.words[w];
        break;
    case 1:
        for (int w = 0; w < 8; ++w)
            any |= nb[w] = ((cw[w] & kSx0) << 7) & nm.words[w];
        break;
    case 2:
        for (int w = 0; w < 8; ++w)
            any |= nb[w] = ((cw[w] & kSy7) >> 56) & nm.words[w];
        break;
    case 3:
        for (int w = 0; w < 8; ++w)
            any |= nb[w] = ((cw[w] & kSy0) << 56) & nm.words[w];
        break;
    case 4:
        any = nb[0] = cw[7] & nm.words[0];
        break;
    case 5:
        any = nb[7] = cw[0] & nm.words[7];
        break;
    }
    return any;
}

bool flood_nodes(const World& w, const SubField<CellType>* mats,
                 VisitedSet& vis, CarveScratch& s, std::uint32_t seedNode,
                 std::uint32_t run, int* why) {
    auto set_why = [&](int v) { if (why) *why = v; };
    set_why(0);
    s.nodeQueue.clear();
    const std::size_t usedMark = vis.used_mark();
    {
        const int seedR = vis.probe(seedNode, run);
        if (seedR != 1) { set_why(seedR == -2 ? 5 : 1); return false; }
    }
    s.nodeQueue.push_back(seedNode);
    std::size_t head = 0;
    while (head < s.nodeQueue.size()) {
        const std::uint32_t node = s.nodeQueue[head++];
        const std::uint32_t ci = node >> 8;
        const std::uint32_t e = cell_partition(w, mats, s, ci);
        // Копия слов компонента: cell_partition соседей ниже растит
        // compWords, указатель внутрь вектора пережил бы реаллокацию.
        std::uint64_t cw[8];
        {
            const std::uint64_t* src =
                &s.compWords[(s.partFirst[e] + (node & 255u)) * 8];
            for (int k = 0; k < 8; ++k) cw[k] = src[k];
        }
        if (w.masks().shielded_cell(ci) &&
            w.masks().shield_overlap(ci, cw)) {
            set_why(4);
            return false;
        }
        const int cx = static_cast<int>(ci & 127u);
        const int cy = static_cast<int>((ci >> 7) & 127u);
        const int cz = static_cast<int>((ci >> 14) & 127u);
        for (int d = 0; d < 6; ++d) {
            const std::size_t nci =
                macro_index(wrap_macro(cx + kDir6[d][0]),
                            wrap_macro(cy + kDir6[d][1]),
                            wrap_macro(cz + kDir6[d][2]));
            // Сырая маска соседа — только ПРЕДФИЛЬТР (надмножество опорной):
            // решает пересечение с его опорными компонентами ниже.
            const SubMask& nm = w.grid().masks()[nci];
            std::uint64_t nb[8] = {};
            const std::uint64_t any = face_overlap(cw, d, nm, nb);
            if (any == 0) continue;
            const std::uint32_t ne =
                cell_partition(w, mats, s, static_cast<std::uint32_t>(nci));
            const std::uint32_t nfirst = s.partFirst[ne];
            for (std::uint16_t j = 0; j < s.partCount[ne]; ++j) {
                const std::uint64_t* jw = &s.compWords[(nfirst + j) * 8];
                bool touch = false;
                for (int k = 0; k < 8 && !touch; ++k)
                    touch = (jw[k] & nb[k]) != 0;
                if (!touch) continue;
                const std::uint32_t nk =
                    (static_cast<std::uint32_t>(nci) << 8) | j;
                const int r = vis.probe(nk, run);
                if (r == 0) continue;    // свой фронтир
                if (r < 0) { set_why(r == -2 ? 5 : 2); return false; } // слился с осуждённым/заведённым
                s.nodeQueue.push_back(nk);
            }
        }
        if (static_cast<std::int32_t>(s.nodeQueue.size()) >
            kDetachNodeBudget) {
            ++g_detachCapEvents;
            if (g_detachCapEvents == 1 || (g_detachCapEvents & 1023u) == 0)
                std::fprintf(stderr,
                             "[detach] бюджет суда: компонент > %d узлов — "
                             "считаю опёртым (отсечек всего: %u)\n",
                             kDetachNodeBudget, g_detachCapEvents);
            set_why(3);
            big_judge_enqueue(s.nodeQueue[0] >> 8);
            vis.mark_escalated(usedMark);
            return false;
        }
    }
    return true;
}

void convert_nodes(World& w, SubField<CellType>*& mats, CarveScratch& s,
                   CarveResult& out) {
    for (const std::uint32_t node : s.nodeQueue) {
        const std::uint32_t ci = node >> 8;
        const bool cellShielded = w.masks().shielded_cell(ci);
        const std::uint32_t e = cell_partition(w, mats, s, ci); // кэш-хит
        const std::uint32_t base = (s.partFirst[e] + (node & 255u)) * 8;
        bool wrote = false;
        CellType* pg = mats ? mats->page(ci) : nullptr;
        for (int wi = 0; wi < 8; ++wi) {
            std::uint64_t bits = s.compWords[base + static_cast<std::uint32_t>(wi)];
            while (bits != 0) {
                const int b = std::countr_zero(bits);
                bits &= bits - 1;
                const std::uint32_t bit =
                    static_cast<std::uint32_t>(wi * 64 + b);
                if (cellShielded && w.masks().shielded(ci, static_cast<int>(bit)))
                    continue;
                const CellType src = pg ? pg[bit] : w.grid().types()[ci];
                const CellType dst = material_detach_product(src);
                if (dst == src) continue;
                wrote = true;
                out.detached.push_back(
                    CarvedVoxel{ci, static_cast<std::uint16_t>(bit), src});
                if (!pg) {
                    SubField<CellType>& sm =
                        mats ? *mats : w.get_or_create_sub_material();
                    mats = &sm;
                    pg = materialize_sub_page_cached(w, sm, ci);
                }
                pg[bit] = dst;
            }
        }
        if (wrote) {
            out.dirtyCells.push_back(ci);
            ++g_supportGen; // конверсия выводит атомы из опорного множества
        }
    }
}

void judge_atom_neighbours(World& w, SubField<CellType>*& mats, VisitedSet& vis,
                           CarveScratch& s, CarveResult& out,
                           std::uint32_t& run, std::uint32_t cell,
                           std::uint16_t bit, bool dbg) {
    const SubCoord c = unpack_key(pack_key(cell, bit));
    const int ax = c.cx * kSubDim + c.sx;
    const int ay = c.cy * kSubDim + c.sy;
    const int az = c.cz * kSubDim + c.sz;
    static const int kSelf6[7][3] = {{0, 0, 0},  {1, 0, 0},  {-1, 0, 0},
                                     {0, 1, 0},  {0, -1, 0}, {0, 0, 1},
                                     {0, 0, -1}};
    for (const auto& d : kSelf6) {
        const std::uint32_t nk = key_at(ax + d[0], ay + d[1], az + d[2]);
        // May have gone air already — as part of the carve itself.
        if (!solid_key(w.grid(), nk)) continue;
        const std::uint32_t node = node_of_atom(w, mats, s, nk);
        if (node == 0xFFFFFFFFu) continue;
        ++run;
        int why = 0;
        const bool loose = flood_nodes(w, mats, vis, s, node, run, &why);
        if (dbg)
            std::fprintf(
                stderr,
                "[detach-dbg] seed atom (%d,%d,%d) -> node cell (%u,%u,%u) "
                "comp %u: %s\n",
                ax + d[0], ay + d[1], az + d[2], (node >> 8) % kMacroDim,
                ((node >> 8) / kMacroDim) % kMacroDim,
                (node >> 8) / (kMacroDim * kMacroDim), node & 255u,
                loose ? "LOOSE"
                      : (why == 1   ? "seen-seed"
                         : why == 2 ? "merged-judged"
                         : why == 3 ? "budget"
                         : why == 5 ? "big-court-already"
                                    : "shield"));
        if (!loose) continue;
        convert_nodes(w, mats, s, out);
    }
}

void detach_sweep(World& w, SubField<CellType>*& mats, std::int32_t enabled,
                  CarveScratch& s, CarveResult& out) {
    if (out.destroyed.empty() || enabled <= 0) return;
    part_cache_reset(s);
    VisitedSet vis(s, static_cast<std::size_t>(kDetachNodeBudget) * 2);
    std::uint32_t run = 0;
    static const bool kDbg = std::getenv("GIGA_DETACH_DBG") != nullptr;
    const std::size_t nSeeds = out.destroyed.size();
    for (std::size_t i = 0; i < nSeeds; ++i)
        judge_atom_neighbours(w, mats, vis, s, out, run, out.destroyed[i].cell,
                              out.destroyed[i].bit, kDbg);
}

void judge_cells(World& w, SubField<CellType>*& mats,
                 const std::uint32_t* cells, std::size_t n, CarveScratch& s,
                 CarveResult& out) {
    if (n == 0 || cells == nullptr) return;
    part_cache_reset(s);
    VisitedSet vis(s, static_cast<std::size_t>(kDetachNodeBudget) * 2 + n * 2);
    std::uint32_t run = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t ci = cells[i];
        if (ci >= kMacroCells) continue;
        if (w.grid().masks()[ci].empty()) continue;
        const std::uint32_t e = cell_partition(w, mats, s, ci);
        const std::uint16_t cnt = s.partCount[e];
        for (std::uint16_t j = 0; j < cnt; ++j) {
            ++run;
            if (!flood_nodes(w, mats, vis, s, (ci << 8) | j, run, nullptr))
                continue;
            convert_nodes(w, mats, s, out);
        }
    }
}


void finalize_dirty(CarveResult& out) {
    std::sort(out.dirtyCells.begin(), out.dirtyCells.end());
    out.dirtyCells.erase(
        std::unique(out.dirtyCells.begin(), out.dirtyCells.end()),
        out.dirtyCells.end());
}

template <bool kImmediatePost>
inline MatterAtomStatus write_matter_atom_impl(
    World& w, int cx, int cy, int cz, int sx, int sy, int sz, CellType mat,
    MatterWriteMode mode, std::vector<std::uint32_t>* dirtyCells,
    bool* outMaskChanged, bool* outSolidChanged) {
    if (mat >= kMatCount || sx < 0 || sx >= kSubDim || sy < 0 ||
        sy >= kSubDim || sz < 0 || sz >= kSubDim) {
        ++g_matterCounters.invalidRejects;
        if (g_matterCounters.invalidRejects == 1u ||
            (g_matterCounters.invalidRejects & 1023u) == 0u)
            std::fprintf(stderr,
                         "[matter] invalid atom write: mat=%u sub=(%d,%d,%d) "
                         "(invalid total %llu)\n",
                         static_cast<std::uint32_t>(mat), sx, sy, sz,
                         static_cast<unsigned long long>(
                             g_matterCounters.invalidRejects));
        return MatterAtomStatus::Invalid;
    }
    cx = wrap_macro(cx);
    cy = wrap_macro(cy);
    cz = wrap_macro(cz);
    const std::size_t ci = macro_index(cx, cy, cz);
    const int bit = sub_bit(sx, sy, sz);
    if (w.masks().shielded(ci, bit)) {
        ++g_matterCounters.shieldRejects;
        return MatterAtomStatus::Shielded;
    }
    MacroGrid& grid = w.grid();
    SubMask& mask = grid.masks_mut()[ci];
    const bool hadBit = mask.test(bit);
    SubField<CellType>* sf = w.cached_sub_material();
    CellType* pg = sf ? sf->page(ci) : nullptr;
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
    if (mode == MatterWriteMode::AirOnly && (hadBit || curMat != kCellAir))
        return MatterAtomStatus::Occupied;
    if (mode == MatterWriteMode::ReplaceAirAndMedium && hadBit &&
        material_bears_load(curMat))
        return MatterAtomStatus::Occupied;
    const bool wantBit =
        mat != kCellAir && material_phase(mat) == MatPhase::Solid;
    if (hadBit == wantBit && curMat == mat) return MatterAtomStatus::Unchanged;
    if (!pg) {
        SubField<CellType>& sm = sf ? *sf : w.get_or_create_sub_material();
        sf = &sm;
        pg = materialize_sub_page_cached(w, sm, ci);
        if (!pg) return MatterAtomStatus::Invalid;
    }
    if (wantBit)
        mask.set(bit);
    else
        mask.clear(bit);
    pg[bit] = mat;
    if (!wantBit) {
        SubField<StainRGB>* stains = w.cached_stain();
        if (stains && stains->paged(ci)) {
            StainRGB* sp = stains->page(ci);
            sp[bit] = StainRGB{};
            if constexpr (kImmediatePost) {
                if (sp[0] == StainRGB{})
                    stains->collapse_if_uniform(ci, nullptr);
            }
        }
    }
    const bool maskChg = hadBit != wantBit;
    const bool solidChg = maskChg || material_bears_load(curMat) ||
                          material_bears_load(mat);
    if (solidChg) ++g_supportGen;
    if constexpr (kImmediatePost) {
        if (uniform_mask(mask) && pg[0] == mat && pg[kSubVoxels - 1] == mat &&
            pg[bit ^ 1] == mat) {
            CellType uniform{};
            if (sf->collapse_if_uniform(ci, &uniform))
                grid.types_mut()[ci] = uniform;
        }
        if (w.has_any_medium_field()) medium_recount_if_present(w, ci);
    }
    if (dirtyCells) dirtyCells->push_back(static_cast<std::uint32_t>(ci));
    if (outMaskChanged && maskChg) *outMaskChanged = true;
    if (outSolidChanged && solidChg) *outSolidChanged = true;
    ++g_matterCounters.written;
    return MatterAtomStatus::Written;
}

void settle_and_recount_dirty_cells(World& w,
                                    const std::vector<std::uint32_t>& dirty,
                                    std::size_t from) {
    if (from >= dirty.size()) return;
    SubField<CellType>* mats = w.cached_sub_material();
    SubField<StainRGB>* stains = w.cached_stain();
    const bool hasMed = w.has_any_medium_field();
    MacroGrid& grid = w.grid();
    for (std::size_t i = from; i < dirty.size(); ++i) {
        const std::uint32_t ci = dirty[i];
        if (mats && uniform_mask(grid.masks()[ci])) {
            CellType uniform{};
            if (mats->collapse_if_uniform(ci, &uniform))
                grid.types_mut()[ci] = uniform;
        }
        if (stains && stains->paged(ci)) {
            const StainRGB* sp = stains->page(ci);
            if (sp[0] == StainRGB{}) stains->collapse_if_uniform(ci, nullptr);
        }
        if (hasMed) medium_recount_if_present(w, ci);
    }
}

} // namespace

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
    // Ниже предела выносливости — ничего (вывод доли у kCarveEnduranceInv).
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

CellType* materialize_sub_page(World& w, std::size_t ci) {
    if (ci >= kMacroCells) return nullptr;
    return materialize_sub_page_cached(w, w.get_or_create_sub_material(), ci);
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

MatterWriteCounters matter_write_counters() { return g_matterCounters; }

void matter_write_counters_reset() { g_matterCounters = MatterWriteCounters{}; }

CarveDiagCounters carve_diag_counters() { return g_carveDiag; }

void carve_diag_counters_reset() { g_carveDiag = CarveDiagCounters{}; }

MatterAtomStatus write_matter_atom(World& w, int cx, int cy, int cz, int sx,
                                   int sy, int sz, CellType mat,
                                   MatterWriteMode mode,
                                   std::vector<std::uint32_t>* dirtyCells,
                                   bool* outMaskChanged,
                                   bool* outSolidChanged) {
    return write_matter_atom_impl<true>(w, cx, cy, cz, sx, sy, sz, mat, mode,
                                        dirtyCells, outMaskChanged,
                                        outSolidChanged);
}

std::uint32_t write_matter_bits(World& w, int cx, int cy, int cz, int wz,
                                std::uint64_t bits, CellType mat,
                                std::vector<std::uint32_t>* dirtyCells) {
    if (bits == 0u) return 0u;
    if (wz < 0 || wz >= kSubDim || mat == kCellAir || mat >= kMatCount ||
        material_phase(mat) != MatPhase::Solid) {
        ++g_matterCounters.invalidRejects;
        return 0u;
    }
    cx = wrap_macro(cx);
    cy = wrap_macro(cy);
    cz = wrap_macro(cz);
    const std::size_t ci = macro_index(cx, cy, cz);
    if (w.masks().shielded_cell(ci)) {
        std::uint64_t allowed = bits;
        std::uint64_t scan = bits;
        while (scan != 0u) {
            const int b = std::countr_zero(scan);
            scan &= scan - 1u;
            if (w.masks().shielded(ci, wz * 64 + b)) {
                allowed &= ~(std::uint64_t{1} << b);
                ++g_matterCounters.shieldRejects;
            }
        }
        bits = allowed;
        if (bits == 0u) return 0u;
    }
    MacroGrid& g = w.grid();
    SubMask& mask = g.masks_mut()[ci];
    const CellType cur = g.types()[ci];
    SubField<CellType>* sf = w.cached_sub_material();
    CellType* page = sf ? sf->page(ci) : nullptr;
    std::uint32_t written = 0u;
    if (!page && cur == kCellAir && mask.empty()) {
        g.types_mut()[ci] = mat;
        mask.words[wz] |= bits;
        written = static_cast<std::uint32_t>(std::popcount(bits));
    } else if (!page && cur == mat) {
        const std::uint64_t added = bits & ~mask.words[wz];
        if (added == 0u) return 0u;
        mask.words[wz] |= added;
        written = static_cast<std::uint32_t>(std::popcount(added));
    } else {
        SubField<CellType>& sm = sf ? *sf : w.get_or_create_sub_material();
        sf = &sm;
        CellType* pg = page ? page : materialize_sub_page_cached(w, sm, ci);
        if (!pg) return 0u;
        std::uint64_t scan = bits;
        while (scan != 0u) {
            const int b = std::countr_zero(scan);
            scan &= scan - 1u;
            const int bit = wz * 64 + b;
            const bool had = ((mask.words[wz] >> b) & 1u) != 0u;
            if (!had || pg[bit] != mat) {
                pg[bit] = mat;
                ++written;
            }
        }
        if (written == 0u) return 0u;
        mask.words[wz] |= bits;
        if (uniform_mask(mask) && pg[0] == mat && pg[kSubVoxels - 1] == mat) {
            CellType uniform{};
            if (sf->collapse_if_uniform(ci, &uniform))
                g.types_mut()[ci] = uniform;
        }
    }
    ++g_supportGen;
    if (w.has_any_medium_field()) medium_recount_if_present(w, ci);
    if (dirtyCells) dirtyCells->push_back(static_cast<std::uint32_t>(ci));
    g_matterCounters.written += written;
    return written;
}

void set_sub_material(World& w, int cx, int cy, int cz, int sx, int sy, int sz,
                      CellType mat) {
    (void)write_matter_atom(w, cx, cy, cz, sx, sy, sz, mat,
                            MatterWriteMode::Replace, nullptr);
}

static MatterWriteResult write_matter_point(World& w, const vec3& pos, CellType mat,
                                            int count, std::uint32_t maxAtoms,
                                            MatterWriteMode mode,
                                            std::vector<std::uint32_t>& dirtyCells) {
    ++g_matterCounters.calls;
    MatterWriteResult res;
    if (count <= 0 || mat >= kMatCount ||
        (mode == MatterWriteMode::AirOnly && mat == kCellAir) ||
        !std::isfinite(pos.x) || !std::isfinite(pos.y) ||
        !std::isfinite(pos.z)) {
        res.skippedInvalid =
            count > 0 ? static_cast<std::uint32_t>(count) : 1u;
        g_matterCounters.invalidRejects += res.skippedInvalid;
        if (g_matterCounters.invalidRejects == res.skippedInvalid ||
            (g_matterCounters.invalidRejects & 1023u) == 0u)
            std::fprintf(stderr,
                         "[matter] invalid point write: mat=%u count=%d at "
                         "(%.1f, %.1f, %.1f) (invalid total %llu)\n",
                         static_cast<std::uint32_t>(mat), count, pos.x, pos.y,
                         pos.z,
                         static_cast<unsigned long long>(
                             g_matterCounters.invalidRejects));
        return res;
    }
    const std::uint32_t want = static_cast<std::uint32_t>(count);
    const std::uint32_t limit = maxAtoms < want ? maxAtoms : want;
    if (limit < want) {
        res.skippedBudget = want - limit;
        g_matterCounters.budgetRejects += res.skippedBudget;
    }
    if (limit == 0u) {
        ++g_matterCounters.shortEvents;
        g_matterCounters.lostAtoms += want;
        if (g_matterCounters.shortEvents == 1u ||
            (g_matterCounters.shortEvents & 1023u) == 0u)
            std::fprintf(stderr,
                         "[matter] budget zero: %s wrote 0/%u (budget %u) at "
                         "(%.1f, %.1f, %.1f)\n",
                         kMatNames[mat], want, res.skippedBudget, pos.x, pos.y,
                         pos.z);
        return res;
    }
    const float sv = kVoxelSize;
    const int gx = static_cast<int>(std::floor(wrapf(pos.x, kWorldExtent) / sv));
    const int gy = static_cast<int>(std::floor(wrapf(pos.y, kWorldExtent) / sv));
    const int gz = static_cast<int>(std::floor(wrapf(pos.z, kWorldExtent) / sv));
    // Куб (2*span+1)^3 >= limit: 1->27, 2->125, 3->343, 4->729 (потолок 1 м).
    const int baseSpan = limit <= 27u ? 1 : (limit <= 125u ? 2 : (limit <= 343u ? 3 : 4));
    const std::size_t dirtyStart = dirtyCells.size();
    auto sweep_shell = [&](int span, int minRing, int skipInner) {
        const int maxRing = span * span * 3;
        for (int ring = minRing; ring <= maxRing && res.written < limit; ++ring) {
            for (int dz = -span; dz <= span && res.written < limit; ++dz) {
                for (int dy = -span; dy <= span && res.written < limit; ++dy) {
                    for (int dx = -span; dx <= span && res.written < limit; ++dx) {
                        if (dx * dx + dy * dy + dz * dz != ring) continue;
                        if (skipInner >= 0 && std::abs(dx) <= skipInner &&
                            std::abs(dy) <= skipInner && std::abs(dz) <= skipInner)
                            continue;
                        const int ax = (gx + dx) & kSubGridMask;
                        const int ay = (gy + dy) & kSubGridMask;
                        const int az = (gz + dz) & kSubGridMask;
                        const MatterAtomStatus st =
                            write_matter_atom_impl<false>(
                                w, ax >> 3, ay >> 3, az >> 3, ax & 7, ay & 7,
                                az & 7, mat, mode, &dirtyCells,
                                &res.maskChanged, &res.solidChanged);
                        if (st == MatterAtomStatus::Written)
                            ++res.written;
                        else if (st == MatterAtomStatus::Shielded)
                            ++res.skippedShield;
                        else if (st == MatterAtomStatus::Occupied)
                            ++res.skippedOccupied;
                    }
                }
            }
        }
    };
    sweep_shell(baseSpan, 0, -1);
    if (res.written > 0u && res.written < limit) {
        const int extSpan = baseSpan < 5 ? baseSpan + 1 : 5;
        sweep_shell(extSpan, (baseSpan + 1) * (baseSpan + 1), baseSpan);
    }
    dedup_dirty_tail(dirtyCells, dirtyStart);
    settle_and_recount_dirty_cells(w, dirtyCells, dirtyStart);
    if (res.written < want) {
        ++g_matterCounters.shortEvents;
        g_matterCounters.lostAtoms += static_cast<std::uint64_t>(want - res.written);
        if (g_matterCounters.shortEvents == 1u ||
            (g_matterCounters.shortEvents & 1023u) == 0u)
            std::fprintf(stderr,
                         "[matter] short point write: %s wrote %u/%u "
                         "(shield %u, occ %u, budget %u) at (%.1f, %.1f, %.1f) "
                         "— short %llu, lost %llu\n",
                         kMatNames[mat], res.written, want, res.skippedShield,
                         res.skippedOccupied, res.skippedBudget, pos.x, pos.y,
                         pos.z,
                         static_cast<unsigned long long>(
                             g_matterCounters.shortEvents),
                         static_cast<unsigned long long>(
                             g_matterCounters.lostAtoms));
    }
    return res;
}

MatterWriteResult write_matter_sphere(World& w, const vec3& centre,
                                      float radius, CellType mat,
                                      std::uint32_t maxAtoms,
                                      MatterWriteMode mode,
                                      std::vector<std::uint32_t>& dirtyCells) {
    ++g_matterCounters.calls;
    MatterWriteResult res;
    if (!(radius > 0.0f) || !std::isfinite(radius) || !std::isfinite(centre.x) ||
        !std::isfinite(centre.y) || !std::isfinite(centre.z) ||
        mat >= kMatCount ||
        (mode == MatterWriteMode::AirOnly && mat == kCellAir)) {
        res.skippedInvalid = 1u;
        ++g_matterCounters.invalidRejects;
        if (g_matterCounters.invalidRejects == 1u ||
            (g_matterCounters.invalidRejects & 1023u) == 0u)
            std::fprintf(stderr,
                         "[matter] invalid sphere write: mat=%u r=%.3f at "
                         "(%.1f, %.1f, %.1f) (invalid total %llu)\n",
                         static_cast<std::uint32_t>(mat), radius, centre.x,
                         centre.y, centre.z,
                         static_cast<unsigned long long>(
                             g_matterCounters.invalidRejects));
        return res;
    }
    const float inv = 1.0f / kVoxelSize;
    const float cx = wrapf(centre.x, kWorldExtent) * inv;
    const float cy = wrapf(centre.y, kWorldExtent) * inv;
    const float cz = wrapf(centre.z, kWorldExtent) * inv;
    const float r =
        std::min(radius * inv, static_cast<float>(kSubGridDim) * 0.25f);
    const float r2 = r * r;
    const int lo[3] = {static_cast<int>(std::floor(cx - r)),
                       static_cast<int>(std::floor(cy - r)),
                       static_cast<int>(std::floor(cz - r))};
    const int hi[3] = {static_cast<int>(std::ceil(cx + r)),
                       static_cast<int>(std::ceil(cy + r)),
                       static_cast<int>(std::ceil(cz + r))};
    const std::size_t dirtyStart = dirtyCells.size();
    for (int az = lo[2]; az <= hi[2]; ++az) {
        const float dz = (static_cast<float>(az) + 0.5f) - cz;
        for (int ay = lo[1]; ay <= hi[1]; ++ay) {
            const float dy = (static_cast<float>(ay) + 0.5f) - cy;
            for (int ax = lo[0]; ax <= hi[0]; ++ax) {
                const float dx = (static_cast<float>(ax) + 0.5f) - cx;
                if (dx * dx + dy * dy + dz * dz >= r2) continue;
                if (res.written >= maxAtoms) {
                    ++res.skippedBudget;
                    continue;
                }
                const int wx = ax & kSubGridMask;
                const int wy = ay & kSubGridMask;
                const int wz = az & kSubGridMask;
                const MatterAtomStatus st = write_matter_atom_impl<false>(
                    w, wx >> 3, wy >> 3, wz >> 3, wx & 7, wy & 7, wz & 7, mat,
                    mode, &dirtyCells, &res.maskChanged, &res.solidChanged);
                if (st == MatterAtomStatus::Written)
                    ++res.written;
                else if (st == MatterAtomStatus::Shielded)
                    ++res.skippedShield;
                else if (st == MatterAtomStatus::Occupied)
                    ++res.skippedOccupied;
            }
        }
    }
    dedup_dirty_tail(dirtyCells, dirtyStart);
    settle_and_recount_dirty_cells(w, dirtyCells, dirtyStart);
    if (res.skippedBudget > 0u) {
        g_matterCounters.budgetRejects += res.skippedBudget;
        ++g_matterCounters.shortEvents;
        g_matterCounters.lostAtoms += res.skippedBudget;
        if (g_matterCounters.shortEvents == 1u ||
            (g_matterCounters.shortEvents & 1023u) == 0u)
            std::fprintf(stderr,
                         "[matter] sphere budget hit: %s wrote %u "
                         "(budget %u, shield %u) at (%.1f, %.1f, %.1f)\n",
                         kMatNames[mat], res.written, res.skippedBudget,
                         res.skippedShield, centre.x, centre.y, centre.z);
    }
    return res;
}

int pour_matter(World& w, const vec3& pos, CellType mat, int count,
                std::vector<std::uint32_t>& dirtyCells) {
    return static_cast<int>(
        write_matter_point(w, pos, mat, count, kMatterBudgetUnlimited,
                           MatterWriteMode::AirOnly, dirtyCells)
            .written);
}

std::int32_t carve_sphere(World& w, const CarveOp& op, CarveScratch& scratch,
                          CarveResult& out) {
    out.clear();
    if (!(op.radius > 0.0f) || !std::isfinite(op.radius) ||
        !std::isfinite(op.x) || !std::isfinite(op.y) ||
        !std::isfinite(op.z) || op.power == 0) {
        ++g_carveDiag.invalidCalls;
        if (g_carveDiag.invalidCalls == 1u ||
            (g_carveDiag.invalidCalls & 1023u) == 0u)
            std::fprintf(stderr,
                         "[carve] invalid op: r=%.3f power=%u at "
                         "(%.1f, %.1f, %.1f) (invalid total %llu)\n",
                         op.radius, static_cast<std::uint32_t>(op.power), op.x,
                         op.y, op.z,
                         static_cast<unsigned long long>(
                             g_carveDiag.invalidCalls));
        return 0;
    }
    SubField<CellType>* mats = w.cached_sub_material();
    SubField<StainRGB>* stains = w.cached_stain();

    // Радиус зажат до четверти тора (64 м): коробка обхода не перекрывает сама себя через шов
    const float inv = 1.0f / kVoxelSize;
    const float cx = wrapf(op.x, kWorldExtent) * inv;
    const float cy = wrapf(op.y, kWorldExtent) * inv;
    const float cz = wrapf(op.z, kWorldExtent) * inv;
    const float r =
        std::min(op.radius * inv, static_cast<float>(kSubGridDim) * 0.25f);
    const float r2 = r * r;
    const int lo[3] = {static_cast<int>(std::floor(cx - r)),
                       static_cast<int>(std::floor(cy - r)),
                       static_cast<int>(std::floor(cz - r))};
    const int hi[3] = {static_cast<int>(std::ceil(cx + r)),
                       static_cast<int>(std::ceil(cy + r)),
                       static_cast<int>(std::ceil(cz + r))};

    for (int az = lo[2]; az <= hi[2]; ++az) {
        const float dz = (static_cast<float>(az) + 0.5f) - cz;
        const float dz2 = dz * dz;
        if (dz2 >= r2) continue;
        const int waz = az & kSubGridMask;
        const int czM = waz >> 3;
        const int sz = waz & 7;
        for (int ay = lo[1]; ay <= hi[1]; ++ay) {
            const float dy = (static_cast<float>(ay) + 0.5f) - cy;
            const float dy2 = dy * dy;
            if (dy2 + dz2 >= r2) continue;
            const int way = ay & kSubGridMask;
            const int cyM = way >> 3;
            const int sy = way & 7;
            const int rowBitBase = (sz << 6) | (sy << 3);
            for (int ax = lo[0]; ax <= hi[0];) {
                const int wax = ax & kSubGridMask;
                const int cxM = wax >> 3;
                const int sx0 = wax & 7;
                const int run = std::min(7 - sx0, hi[0] - ax) + 1;
                const std::uint32_t ci =
                    static_cast<std::uint32_t>(macro_index(cxM, cyM, czM));
                const SubMask& m = w.grid().masks()[ci];
                const CellType* pg = mats ? mats->page(ci) : nullptr;
                const CellType base = w.grid().types()[ci];
                const bool uniformMed =
                    !pg && m.empty() && material_is_medium(base);
                if (!pg && !uniformMed &&
                    ((m.words[sz] >> (sy << 3)) & 0xFFull) == 0ull) {
                    ax += run;
                    continue;
                }
                const bool cellShielded = w.masks().shielded_cell(ci);
                for (int k = 0; k < run; ++k, ++ax) {
                    const float dx = (static_cast<float>(ax) + 0.5f) - cx;
                    const float d2 = (dx * dx + dy2) + dz2;
                    if (d2 >= r2) continue;
                    const int bit = rowBitBase | (sx0 + k);
                    if (!m.test(bit)) {
                        if (pg) {
                            if (pg[bit] == kCellAir) continue;
                        } else if (!uniformMed) {
                            continue;
                        }
                    }
                    const CellType mat = pg ? pg[bit] : base;
                    const std::uint16_t hardness = material_hardness(mat);
                    // Quadratic falloff: full power at the centre, zero at the
                    // rim. Stays within uint16 because the scale factor is <= 1.
                    const std::uint16_t peff = static_cast<std::uint16_t>(
                        static_cast<float>(op.power) * (r2 - d2) / r2);
                    if (peff == 0) continue;
                    if (!carve_roll(carve_hash(op.seed, ci,
                                               static_cast<std::uint32_t>(bit)),
                                    peff, hardness))
                        continue;
                    if (!remove_key_raw(w, mats, stains, ci, bit, cellShielded,
                                        out.dirtyCells, &out.shielded))
                        continue;
                    pg = mats ? mats->page(ci) : nullptr;
                    out.destroyed.push_back(CarvedVoxel{
                        ci, static_cast<std::uint16_t>(bit), mat});
                }
            }
        }
    }

    if (!out.dirtyCells.empty()) {
        finalize_dirty(out);
        settle_carved_dirty(w, mats, stains, out.dirtyCells);
    }
    detach_sweep(w, mats, op.detachLimit, scratch, out);
    finalize_dirty(out);
    recount_dirty_medium(w, out.dirtyCells);
    return static_cast<std::int32_t>(out.destroyed.size() +
                                     out.detached.size());
}

std::int32_t detach_scan(World& w, int cx, int cy, int cz, int sx, int sy,
                         int sz, CarveScratch& scratch, CarveResult& out) {
    out.clear();
    SubField<CellType>* mats = w.cached_sub_material();
    const std::uint32_t key =
        key_at(wrap_macro(cx) * kSubDim + sx, wrap_macro(cy) * kSubDim + sy,
               wrap_macro(cz) * kSubDim + sz);
    if (!solid_key(w.grid(), key)) return 0;
    part_cache_reset(scratch);
    VisitedSet vis(scratch, static_cast<std::size_t>(kDetachNodeBudget) * 2);
    const std::uint32_t node = node_of_atom(w, mats, scratch, key);
    if (node == 0xFFFFFFFFu) return 0;
    if (!flood_nodes(w, mats, vis, scratch, node, /*run=*/1, nullptr))
        return 0;
    convert_nodes(w, mats, scratch, out);
    finalize_dirty(out);
    recount_dirty_medium(w, out.dirtyCells);
    return static_cast<std::int32_t>(out.detached.size());
}

bool carve_at(World& w, int cx, int cy, int cz, int sx, int sy, int sz,
              std::uint16_t power, std::uint32_t seed, CarveScratch& scratch,
              CarveResult& out) {
    out.clear();
    if (sx < 0 || sx >= kSubDim || sy < 0 || sy >= kSubDim || sz < 0 ||
        sz >= kSubDim) {
        ++g_carveDiag.invalidCalls;
        return false;
    }
    const std::uint32_t ci = static_cast<std::uint32_t>(
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)));
    const std::uint32_t bit =
        static_cast<std::uint32_t>(sub_bit(sx, sy, sz));
    const std::uint32_t key = pack_key(ci, bit);
    SubField<CellType>* mats = w.cached_sub_material();
    SubField<StainRGB>* stains = w.cached_stain();
    if (!atom_exists(w, mats, key)) return false;
    const CellType mat = mat_key(w, mats, key);
    if (!carve_roll(carve_hash(seed, ci, bit), power, material_hardness(mat)))
        return false;
    if (!remove_key_raw(w, mats, stains, ci, static_cast<int>(bit),
                        w.masks().shielded_cell(ci), out.dirtyCells,
                        &out.shielded))
        return false;
    settle_carved_dirty(w, mats, stains, out.dirtyCells);
    out.destroyed.push_back(
        CarvedVoxel{ci, static_cast<std::uint16_t>(bit), mat});
    detach_sweep(w, mats, /*enabled=*/1, scratch, out);
    finalize_dirty(out);
    recount_dirty_medium(w, out.dirtyCells);
    return true;
}

std::int32_t detach_judge_cells(World& w, const std::uint32_t* cells,
                                std::size_t n, CarveScratch& scratch,
                                CarveResult& out) {
    out.clear();
    if (cells == nullptr || n == 0) return 0;
    SubField<CellType>* mats = w.cached_sub_material();
    judge_cells(w, mats, cells, n, scratch, out);
    finalize_dirty(out);
    recount_dirty_medium(w, out.dirtyCells);
    return static_cast<std::int32_t>(out.detached.size());
}

void collect_mobile_support_cells(const World& w,
                                  std::vector<std::uint32_t>& out) {
    out.clear();
    const SubField<CellType>* mats = w.cached_sub_material();
    // Плоский битсет пометок: клетка + 6 соседей, дубли гасятся даром.
    static_assert(kMacroCells % 64 == 0, "битсет пометок словами");
    std::vector<std::uint64_t> marked(kMacroCells / 64, 0);
    auto mark = [&](int x, int y, int z) {
        const std::size_t ci =
            macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z));
        marked[ci >> 6] |= std::uint64_t{1} << (ci & 63u);
    };
    // Предикат параллелен по z-срезам; пометка соседей пишет через срезы — только серийно
    static_assert((kMacroDim * kMacroDim) % 64 == 0,
                  "срез z обязан быть кратен слову битсета");
    std::vector<std::uint64_t> mobileBits(kMacroCells / 64, 0);
    {
        std::uint64_t* mb = mobileBits.data();
        const SubMask* masks = w.grid().masks().data();
        const CellType* types = w.grid().types().data();
        constexpr int kSlice = kMacroDim * kMacroDim;
        parallel_for(kMacroDim, [mb, masks, types, mats](int z) {
            const std::size_t lo = static_cast<std::size_t>(z) * kSlice;
            for (std::size_t ci = lo; ci < lo + kSlice; ++ci) {
                const SubMask& m = masks[ci];
                bool mobile = false;
                if (m.empty()) {
                    // Пустая маска = вся клетка типа только у материи сред
                    // (закон чтения) — это и есть однородная жидкость/газ.
                    mobile = material_is_medium(types[ci]);
                } else if (mats && mats->paged(ci)) {
                    const CellType* pg = mats->page(ci);
                    for (int wi = 0; wi < 8 && !mobile; ++wi) {
                        std::uint64_t bits = m.words[wi];
                        while (bits != 0) {
                            const int b = std::countr_zero(bits);
                            bits &= bits - 1;
                            const CellType mt = pg[wi * 64 + b];
                            if (mt != kCellAir && !material_bears_load(mt)) {
                                mobile = true;
                                break;
                            }
                        }
                    }
                } else {
                    mobile = !material_bears_load(types[ci]);
                }
                if (mobile) mb[ci >> 6] |= std::uint64_t{1} << (ci & 63u);
            }
        });
    }
    for (std::uint32_t wi = 0; wi < kMacroCells / 64; ++wi) {
        std::uint64_t bits = mobileBits[wi];
        while (bits != 0) {
            const int b = std::countr_zero(bits);
            bits &= bits - 1;
            const std::uint32_t ci = wi * 64 + static_cast<std::uint32_t>(b);
            const int x = static_cast<int>(ci & 127u);
            const int y = static_cast<int>((ci >> 7) & 127u);
            const int z = static_cast<int>(ci >> 14);
            mark(x, y, z);
            mark(x + 1, y, z);
            mark(x - 1, y, z);
            mark(x, y + 1, z);
            mark(x, y - 1, z);
            mark(x, y, z + 1);
            mark(x, y, z - 1);
        }
    }
    for (std::uint32_t wi = 0; wi < kMacroCells / 64; ++wi) {
        std::uint64_t bits = marked[wi];
        while (bits != 0) {
            const int b = std::countr_zero(bits);
            bits &= bits - 1;
            out.push_back(wi * 64 + static_cast<std::uint32_t>(b));
        }
    }
}

namespace {

std::uint32_t g_bigFloodBudget = [] {
    const char* e = std::getenv("GIGA_BIGJUDGE_NODES");
    return e ? static_cast<std::uint32_t>(std::atol(e)) : 4096u;
}();
std::uint32_t g_bigConvertBudget = [] {
    const char* e = std::getenv("GIGA_BIGJUDGE_CONVERT");
    return e ? static_cast<std::uint32_t>(std::atol(e)) : 512u;
}();
// Счётчики работы суда, монотонные за прогон ([destruct.h] BigJudgeCounters).
BigJudgeCounters g_bigCounters;

struct BigCourt {
    // Очередь дел (A): кольцо на векторе + дедуп-битсет по клеткам.
    std::vector<std::uint32_t> pending;
    std::size_t pendingHead = 0;
    std::vector<std::uint64_t> pendingBits =
        std::vector<std::uint64_t>(kMacroCells / 64, 0ull);
    std::vector<std::uint64_t> acqBits =
        std::vector<std::uint64_t>(kMacroCells / 64, 0ull);
    std::uint64_t acqEpoch = ~0ull;

    int phase = 0; // 0 idle / 1 флуд / 2 конверсия
    std::uint32_t seedCell = 0;
    std::uint64_t genAtStart = 0;
    bool retried = false;
    CarveScratch s; // партиции клеток — свои, не карвовые

    // Пройденные узлы: open addressing node+1 → индекс в offs (перколяция).
    std::vector<std::uint32_t> vKey;
    std::vector<std::uint32_t> vVal;
    std::vector<std::uint32_t> vUsed;
    // Очередь дела + развёрнутое смещение КЛЕТКИ узла от сида (обмотка).
    std::vector<std::uint32_t> queue;
    std::vector<std::int32_t> qOff; // 3 на узел
    std::size_t head = 0;

    struct StoredNode {
        std::uint32_t ci;
        std::uint64_t wv[8];
    };
    std::vector<StoredNode> convert;
    std::size_t convertHead = 0;

    BigCourtStatus stat;
};
BigCourt g_bigCourt;

// visited-проба: 1 = новый (вставлен с off), 0 = виден (outIdx = слот qOff).
int big_probe(BigCourt& c, std::uint32_t node, std::uint32_t offIdx,
              std::uint32_t* seenOffIdx) {
    if ((c.vUsed.size() + 1) * 2 > c.vKey.size()) {
        // Перехэш ростом ×2 (тот же приём, что part_cache_grow).
        std::vector<std::uint32_t> keys, vals;
        keys.reserve(c.vUsed.size());
        vals.reserve(c.vUsed.size());
        for (std::uint32_t i : c.vUsed) {
            keys.push_back(c.vKey[i]);
            vals.push_back(c.vVal[i]);
        }
        const std::size_t n = c.vKey.size() * 2;
        c.vKey.assign(n, 0);
        c.vVal.assign(n, 0);
        c.vUsed.clear();
        const auto mask = static_cast<std::uint32_t>(n - 1);
        for (std::size_t j = 0; j < keys.size(); ++j) {
            std::uint32_t i = (keys[j] * 0x9E3779B9u) >> 3 & mask;
            while (c.vKey[i]) i = (i + 1) & mask;
            c.vKey[i] = keys[j];
            c.vVal[i] = vals[j];
            c.vUsed.push_back(i);
        }
    }
    const auto mask = static_cast<std::uint32_t>(c.vKey.size() - 1);
    std::uint32_t i = ((node + 1) * 0x9E3779B9u) >> 3 & mask;
    while (true) {
        const std::uint32_t k = c.vKey[i];
        if (k == node + 1) {
            *seenOffIdx = c.vVal[i];
            return 0;
        }
        if (k == 0) break;
        i = (i + 1) & mask;
    }
    c.vKey[i] = node + 1;
    c.vVal[i] = offIdx;
    c.vUsed.push_back(i);
    return 1;
}

void big_close_case(bool supported) {
    BigCourt& c = g_bigCourt;
    if (supported) {
        ++c.stat.verdictsSupported;
        // Оправдание РЕГИОНОМ: все пройденные клетки — при этой эпохе.
        if (c.acqEpoch != g_supportGen) {
            std::fill(c.acqBits.begin(), c.acqBits.end(), 0ull);
            c.acqEpoch = g_supportGen;
        }
        for (const std::uint32_t node : c.queue) {
            const std::uint32_t ci = node >> 8;
            c.acqBits[ci >> 6] |= 1ull << (ci & 63u);
        }
    }
    c.phase = 0;
    c.queue.clear();
    c.qOff.clear();
    c.head = 0;
    c.convert.clear();
    c.convertHead = 0;
}

// Открыть дело: партиции сида в очередь со смещением {0,0,0}.
// false = дело пустое (клетка стала воздухом/подвижной) — закрыто молча.
bool big_open_case(const World& w, const SubField<CellType>* mats) {
    BigCourt& c = g_bigCourt;
    part_cache_reset(c.s);
    if (c.vKey.size() < 4096) {
        c.vKey.assign(4096, 0);
        c.vVal.assign(4096, 0);
    } else {
        for (std::uint32_t i : c.vUsed) c.vKey[i] = 0;
    }
    c.vUsed.clear();
    c.queue.clear();
    c.qOff.clear();
    c.head = 0;
    c.genAtStart = g_supportGen;
    const std::uint32_t e = cell_partition(w, mats, c.s, c.seedCell);
    for (std::uint16_t j = 0; j < c.s.partCount[e]; ++j) {
        const std::uint32_t node = (c.seedCell << 8) | j;
        std::uint32_t seen = 0;
        if (big_probe(c, node, static_cast<std::uint32_t>(c.queue.size()),
                      &seen) == 1) {
            c.queue.push_back(node);
            c.qOff.push_back(0);
            c.qOff.push_back(0);
            c.qOff.push_back(0);
        }
    }
    if (c.queue.empty()) return false;
    c.phase = 1;
    ++g_bigCounters.opens;
    return true;
}

} // namespace

BigJudgeCounters big_judge_counters() { return g_bigCounters; }

std::uint32_t big_judge_flood_budget() { return g_bigFloodBudget; }

void big_judge_budgets(std::uint32_t floodNodes, std::uint32_t convertCells) {
    if (floodNodes) g_bigFloodBudget = floodNodes;
    if (convertCells) g_bigConvertBudget = convertCells;
}

std::uint32_t detach_cap_events() { return g_detachCapEvents; }

void big_judge_enqueue(std::uint32_t cell) {
    BigCourt& c = g_bigCourt;
    if (cell >= kMacroCells) return;
    const std::uint64_t bit = 1ull << (cell & 63u);
    if (c.pendingBits[cell >> 6] & bit) return; // уже в очереди/деле
    if (c.acqEpoch == g_supportGen && (c.acqBits[cell >> 6] & bit))
        return; // регион оправдан при этом же поколении опоры
    c.pendingBits[cell >> 6] |= bit;
    c.pending.push_back(cell);
    static bool said = false;
    if (!said) {
        said = true;
        std::fprintf(stderr,
                     "[big-judge] первое дело принято: клетка (%u,%u,%u)\n",
                     cell % kMacroDim, (cell / kMacroDim) % kMacroDim,
                     cell / (kMacroDim * kMacroDim));
    }
}

void big_judge_reset() {
    BigCourt& c = g_bigCourt;
    c.pending.clear();
    c.pendingHead = 0;
    std::fill(c.pendingBits.begin(), c.pendingBits.end(), 0ull);
    std::fill(c.acqBits.begin(), c.acqBits.end(), 0ull);
    c.acqEpoch = ~0ull;
    big_close_case(false);
    c.stat = BigCourtStatus{};
}

BigCourtStatus big_judge_status() {
    BigCourt& c = g_bigCourt;
    BigCourtStatus st = c.stat;
    st.pending =
        static_cast<std::uint32_t>(c.pending.size() - c.pendingHead);
    st.phase = static_cast<std::uint32_t>(c.phase);
    st.caseNodes = static_cast<std::uint32_t>(c.queue.size());
    st.convertLeft =
        static_cast<std::uint32_t>(c.convert.size() - c.convertHead);
    return st;
}

void big_judge_step(World& w, std::vector<std::uint32_t>& dirtyOut) {
    BigCourt& c = g_bigCourt;
    SubField<CellType>* mats = w.cached_sub_material();
    ++g_bigCounters.steps;

    if (c.phase == 0) {
        // Взять следующее дело.
        while (c.pendingHead < c.pending.size()) {
            ++g_bigCounters.cases;
            c.seedCell = c.pending[c.pendingHead++];
            c.pendingBits[c.seedCell >> 6] &=
                ~(1ull << (c.seedCell & 63u));
            if (c.acqEpoch == g_supportGen &&
                (c.acqBits[c.seedCell >> 6] &
                 (1ull << (c.seedCell & 63u))))
                continue;
            c.retried = false;
            if (big_open_case(w, mats)) break;
        }
        if (c.pendingHead >= c.pending.size()) {
            c.pending.clear();
            c.pendingHead = 0;
        }
        if (c.phase != 1) return;
    }

    if (c.phase == 1) {
        // Порция флуда.
        std::uint32_t budget = g_bigFloodBudget;
        while (budget-- > 0 && c.head < c.queue.size()) {
            ++g_bigCounters.floodNodes;
            const std::uint32_t node = c.queue[c.head];
            const std::int32_t ox = c.qOff[c.head * 3 + 0];
            const std::int32_t oy = c.qOff[c.head * 3 + 1];
            const std::int32_t oz = c.qOff[c.head * 3 + 2];
            ++c.head;
            const std::uint32_t ci = node >> 8;
            const std::uint32_t e = cell_partition(w, mats, c.s, ci);
            std::uint64_t cw[8];
            {
                const std::uint64_t* src =
                    &c.s.compWords[(c.s.partFirst[e] + (node & 255u)) * 8];
                for (int wi = 0; wi < 8; ++wi) cw[wi] = src[wi];
            }
            if (w.masks().shielded_cell(ci) &&
                w.masks().shield_overlap(ci, cw)) {
                big_close_case(true);
                return;
            }
            const int cx = static_cast<int>(ci & 127u);
            const int cy = static_cast<int>((ci >> 7) & 127u);
            const int cz = static_cast<int>((ci >> 14) & 127u);
            for (int d = 0; d < 6; ++d) {
                const std::size_t nci =
                    macro_index(wrap_macro(cx + kDir6[d][0]),
                                wrap_macro(cy + kDir6[d][1]),
                                wrap_macro(cz + kDir6[d][2]));
                const SubMask& nm = w.grid().masks()[nci];
                std::uint64_t nb[8] = {};
                if (face_overlap(cw, d, nm, nb) == 0) continue;
                const std::int32_t nOff[3] = {ox + kDir6[d][0],
                                              oy + kDir6[d][1],
                                              oz + kDir6[d][2]};
                const std::uint32_t ne = cell_partition(
                    w, mats, c.s, static_cast<std::uint32_t>(nci));
                const std::uint32_t nfirst = c.s.partFirst[ne];
                for (std::uint16_t j = 0; j < c.s.partCount[ne]; ++j) {
                    const std::uint64_t* jw = &c.s.compWords[(nfirst + j) * 8];
                    bool touch = false;
                    for (int wi = 0; wi < 8 && !touch; ++wi)
                        touch = (jw[wi] & nb[wi]) != 0;
                    if (!touch) continue;
                    const std::uint32_t nk =
                        (static_cast<std::uint32_t>(nci) << 8) | j;
                    std::uint32_t seenIdx = 0;
                    if (big_probe(c, nk,
                                  static_cast<std::uint32_t>(c.queue.size()),
                                  &seenIdx) == 1) {
                        c.queue.push_back(nk);
                        c.qOff.push_back(nOff[0]);
                        c.qOff.push_back(nOff[1]);
                        c.qOff.push_back(nOff[2]);
                    } else if (c.qOff[seenIdx * 3 + 0] != nOff[0] ||
                               c.qOff[seenIdx * 3 + 1] != nOff[1] ||
                               c.qOff[seenIdx * 3 + 2] != nOff[2]) {
                        big_close_case(true);
                        return;
                    }
                }
            }
        }
        if (c.head < c.queue.size()) return; // порция кончилась — дособерём
        // Дособрали: валидация грязи (big-judge.md C).
        if (g_supportGen != c.genAtStart) {
            ++c.stat.retries;
            if (!c.retried) {
                c.retried = true;
                if (!big_open_case(w, mats)) big_close_case(false);
                return;
            }
            // Дважды грязно — в хвост очереди, судить позже.
            big_close_case(false);
            big_judge_enqueue(c.seedCell);
            return;
        }
        c.convert.clear();
        c.convert.reserve(c.queue.size());
        for (const std::uint32_t node : c.queue) {
            const std::uint32_t ci = node >> 8;
            const std::uint32_t e = cell_partition(w, mats, c.s, ci);
            BigCourt::StoredNode sn;
            sn.ci = ci;
            const std::uint64_t* src =
                &c.s.compWords[(c.s.partFirst[e] + (node & 255u)) * 8];
            for (int wi = 0; wi < 8; ++wi) sn.wv[wi] = src[wi];
            c.convert.push_back(sn);
        }
        ++c.stat.verdictsLoose;
        std::fprintf(stderr,
                     "[big-judge] вердикт: БЕЗ ОПОРЫ, %zu узлов — конверсия "
                     "порциями по %u\n",
                     c.convert.size(), g_bigConvertBudget);
        c.convertHead = 0;
        c.phase = 2;
        return;
    }

    std::uint32_t budget = g_bigConvertBudget;
    bool wroteAny = false;
    while (budget-- > 0 && c.convertHead < c.convert.size()) {
        const BigCourt::StoredNode& sn = c.convert[c.convertHead++];
        const std::uint32_t ci = sn.ci;
        const bool cellShielded = w.masks().shielded_cell(ci);
        const SubMask& m = w.grid().masks()[ci];
        bool wrote = false;
        CellType* pg = mats ? mats->page(ci) : nullptr;
        for (int wi = 0; wi < 8; ++wi) {
            // AND с живой маской: выбитое карвом после вердикта не воскрешаем
            std::uint64_t bits = sn.wv[wi] & m.words[wi];
            while (bits != 0) {
                const int b = std::countr_zero(bits);
                bits &= bits - 1;
                const auto bit = static_cast<std::uint32_t>(wi * 64 + b);
                if (cellShielded &&
                    w.masks().shielded(ci, static_cast<int>(bit)))
                    continue;
                const CellType src = pg ? pg[bit] : w.grid().types()[ci];
                const CellType dst = material_detach_product(src);
                if (dst == src) continue; // уже рыхлое/не конвертируемо
                if (!pg) {
                    SubField<CellType>& sm =
                        mats ? *mats : w.get_or_create_sub_material();
                    mats = &sm;
                    pg = materialize_sub_page_cached(w, sm, ci);
                }
                pg[bit] = dst;
                wrote = true;
            }
        }
        if (wrote) {
            if (w.has_any_medium_field()) medium_recount_if_present(w, ci);
            dirtyOut.push_back(ci);
            wroteAny = true;
        }
    }
    if (wroteAny) ++g_supportGen; // конверсия — писатель опоры
    if (c.convertHead >= c.convert.size()) {
        std::fprintf(stderr, "[big-judge] конверсия завершена (%zu узлов)\n",
                     c.convert.size());
        big_close_case(false);
    }
}

} // namespace giga
