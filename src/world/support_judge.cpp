#include "world/support_judge.h"

#include <algorithm>
#include <bit>
#include <cstdio>

#include "core/jobs.h"
#include "world/matter_stamp.h"
#include "world/medium.h"

namespace giga {
namespace {

static_assert(kSubDim == 8 && kPlaceAtomBits == 9,
              "ключ узла и слова маски считают клетку 8^3: атом — девять бит ключа места");

constexpr std::int32_t kSmallNodeBudget = 512;
constexpr std::uint32_t kBigFloodBudget = 4096u;
constexpr std::uint32_t kBigConvertBudget = 512u;

inline std::uint32_t key_at(int ax, int ay, int az) {
    return place_of(ax >> 3, ay >> 3, az >> 3, ax & 7, ay & 7, az & 7).key;
}

inline bool solid_key(const MacroGrid& g, std::uint32_t key) {
    return g.masks()[key >> 9].test(static_cast<int>(key & 511u));
}

class VisitedSet {
public:
    VisitedSet(SupportScratch& s, std::size_t hint) : s_(s) {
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
            if (cur == v) return s_.runs[i] == run ? 0 : -1;
            i = (i + 1) & mask_;
        }
    }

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

    SupportScratch& s_;
    std::uint32_t mask_ = 0;
};

const int kDir6[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                         {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};

// sx<=6 (перед <<1)
constexpr std::uint64_t kSxNo7 = 0x7F7F7F7F7F7F7F7Full;
// sx>=1 (перед >>1)
constexpr std::uint64_t kSxNo0 = 0xFEFEFEFEFEFEFEFEull;
constexpr std::uint64_t kSx7 = ~kSxNo7;
constexpr std::uint64_t kSx0 = ~kSxNo0;
constexpr std::uint64_t kSy7 = 0xFF00000000000000ull;
constexpr std::uint64_t kSy0 = 0x00000000000000FFull;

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
    for (int i = 0; i < 8; ++i) {
        std::uint64_t bits = m.words[i], keep = 0;
        while (bits != 0) {
            const int b = std::countr_zero(bits);
            bits &= bits - 1;
            if (material_bears_load(pg[i * 64 + b])) keep |= std::uint64_t{1} << b;
        }
        out[i] = keep;
    }
}

void part_cache_reset(SupportScratch& s) {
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

void part_cache_grow(SupportScratch& s) {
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
                             SupportScratch& s, std::uint32_t ci) {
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
            comp[seedW] = rest[seedW] & (~rest[seedW] + 1);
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
                           SupportScratch& s, std::uint32_t key) {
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

void big_enqueue(SupportCourt& c, std::uint32_t cell) {
    if (cell >= kMacroCells) return;
    if (c.pendingBits.empty()) {
        c.pendingBits.assign(kMacroCells / 64, 0ull);
        c.acqBits.assign(kMacroCells / 64, 0ull);
    }
    const std::uint64_t bit = 1ull << (cell & 63u);
    if (c.pendingBits[cell >> 6] & bit) return;
    if (c.acqEpoch == c.gen && (c.acqBits[cell >> 6] & bit)) return;
    c.pendingBits[cell >> 6] |= bit;
    c.pending.push_back(cell);
}

// false — кусок стоит: уткнулся в маску, в уже судимый узел либо вырос за бюджет и ушёл большому суду
bool flood_nodes(const World& w, const SubField<CellType>* mats, SupportCourt& c,
                 VisitedSet& vis, std::uint32_t seedNode, std::uint32_t run) {
    SupportScratch& s = c.small;
    s.nodeQueue.clear();
    if (vis.probe(seedNode, run) != 1) return false;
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
            w.masks().shield_overlap(ci, cw))
            return false;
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
                if (r == 0) continue;
                if (r < 0) return false;
                s.nodeQueue.push_back(nk);
            }
        }
        if (static_cast<std::int32_t>(s.nodeQueue.size()) > kSmallNodeBudget) {
            big_enqueue(c, s.nodeQueue[0] >> 8);
            return false;
        }
    }
    return true;
}

bool crumble_atoms(World& w, SubField<CellType>*& mats, std::uint32_t ci,
                   const std::uint64_t words[8]) {
    const bool cellShielded = w.masks().shielded_cell(ci);
    const SubMask& m = w.grid().masks()[ci];
    CellType* pg = mats ? mats->page(ci) : nullptr;
    bool wrote = false;
    for (int wi = 0; wi < 8; ++wi) {
        // AND с живой маской: выбитое карвом после вердикта не воскрешаем
        std::uint64_t bits = words[wi] & m.words[wi];
        while (bits != 0) {
            const int bit = wi * 64 + std::countr_zero(bits);
            bits &= bits - 1;
            if (cellShielded && w.masks().shielded(ci, bit)) continue;
            const CellType src = pg ? pg[bit] : w.grid().types()[ci];
            const CellType dst = material_detach_product(src);
            if (dst == src) continue;
            if (!pg) {
                if (!mats) mats = &w.get_or_create_sub_material();
                pg = matter_page(w.grid(), *mats, ci);
            }
            pg[bit] = dst;
            wrote = true;
        }
    }
    // конверсия выводит атомы из опорного множества
    if (wrote) ++w.support().gen;
    return wrote;
}

void convert_nodes(World& w, SubField<CellType>*& mats, std::vector<std::uint32_t>& dirty) {
    SupportScratch& s = w.support().small;
    for (const std::uint32_t node : s.nodeQueue) {
        const std::uint32_t ci = node >> 8;
        const std::uint32_t e = cell_partition(w, mats, s, ci);
        if (crumble_atoms(w, mats, ci, &s.compWords[(s.partFirst[e] + (node & 255u)) * 8]))
            dirty.push_back(ci);
    }
}

void judge_node(World& w, SubField<CellType>*& mats, VisitedSet& vis, std::uint32_t& run,
                std::uint32_t node, std::vector<std::uint32_t>& dirty) {
    ++run;
    if (flood_nodes(w, mats, w.support(), vis, node, run)) convert_nodes(w, mats, dirty);
}

void judge_touched(World& w, SubField<CellType>*& mats, std::vector<std::uint32_t>& dirty) {
    SupportCourt& c = w.support();
    part_cache_reset(c.small);
    VisitedSet vis(c.small, static_cast<std::size_t>(kSmallNodeBudget) * 2);
    std::uint32_t run = 0;
    static const int kSelf6[7][3] = {{0, 0, 0},  {1, 0, 0},  {-1, 0, 0},
                                     {0, 1, 0},  {0, -1, 0}, {0, 0, 1},
                                     {0, 0, -1}};
    for (const std::uint32_t key : c.touched) {
        const std::uint32_t ci = key >> 9;
        const int bit = static_cast<int>(key & 511u);
        const int ax = static_cast<int>(ci & 127u) * kSubDim + (bit & 7);
        const int ay = static_cast<int>((ci >> 7) & 127u) * kSubDim + ((bit >> 3) & 7);
        const int az = static_cast<int>(ci >> 14) * kSubDim + (bit >> 6);
        for (const auto& d : kSelf6) {
            const std::uint32_t nk = key_at(ax + d[0], ay + d[1], az + d[2]);
            if (!solid_key(w.grid(), nk)) continue;
            const std::uint32_t node = node_of_atom(w, mats, c.small, nk);
            if (node != 0xFFFFFFFFu) judge_node(w, mats, vis, run, node, dirty);
        }
    }
    c.touched.clear();
}

void judge_cells(World& w, SubField<CellType>*& mats, const std::vector<std::uint32_t>& cells,
                 std::vector<std::uint32_t>& dirty) {
    SupportCourt& c = w.support();
    part_cache_reset(c.small);
    VisitedSet vis(c.small, static_cast<std::size_t>(kSmallNodeBudget) * 2 + cells.size() * 2);
    std::uint32_t run = 0;
    for (const std::uint32_t ci : cells) {
        if (w.grid().masks()[ci].empty()) continue;
        const std::uint32_t e = cell_partition(w, mats, c.small, ci);
        const std::uint16_t cnt = c.small.partCount[e];
        for (std::uint16_t j = 0; j < cnt; ++j) judge_node(w, mats, vis, run, (ci << 8) | j, dirty);
    }
}

// клетка, осыпанная целиком, остаётся без страницы, как после подъёма из записи: иначе записи этажа разойдутся
void settle_fell(World& w, std::vector<std::uint32_t>& cells) {
    std::sort(cells.begin(), cells.end());
    cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
    SubField<CellType>* mats = w.cached_sub_material();
    for (const std::uint32_t ci : cells) {
        const SubMask& m = w.grid().masks()[ci];
        CellType uniform{};
        if (mats && (m.empty() || m.full()) && mats->collapse_if_uniform(ci, &uniform))
            w.grid().types_mut()[ci] = uniform;
        medium_recount_if_present(w, ci);
    }
}

void collect_mobile_cells(const World& w, std::vector<std::uint32_t>& out) {
    out.clear();
    const SubField<CellType>* mats = w.cached_sub_material();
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
            for (const auto& d : kDir6) mark(x + d[0], y + d[1], z + d[2]);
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

int big_probe(SupportCourt& c, std::uint32_t node, std::uint32_t offIdx,
              std::uint32_t* seenOffIdx) {
    if ((c.vUsed.size() + 1) * 2 > c.vKey.size()) {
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

void big_close_case(SupportCourt& c, bool supported) {
    if (supported) {
        if (c.acqEpoch != c.gen) {
            std::fill(c.acqBits.begin(), c.acqBits.end(), 0ull);
            c.acqEpoch = c.gen;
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

bool big_open_case(const World& w, const SubField<CellType>* mats, SupportCourt& c) {
    part_cache_reset(c.big);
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
    c.genAtStart = c.gen;
    const std::uint32_t e = cell_partition(w, mats, c.big, c.seedCell);
    for (std::uint16_t j = 0; j < c.big.partCount[e]; ++j) {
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
    return true;
}

void big_step(World& w, SubField<CellType>*& mats, std::vector<std::uint32_t>& dirtyOut) {
    SupportCourt& c = w.support();

    if (c.phase == 0) {
        while (c.pendingHead < c.pending.size()) {
            c.seedCell = c.pending[c.pendingHead++];
            c.pendingBits[c.seedCell >> 6] &=
                ~(1ull << (c.seedCell & 63u));
            if (c.acqEpoch == c.gen &&
                (c.acqBits[c.seedCell >> 6] &
                 (1ull << (c.seedCell & 63u))))
                continue;
            c.retried = false;
            if (big_open_case(w, mats, c)) break;
        }
        if (c.pendingHead >= c.pending.size()) {
            c.pending.clear();
            c.pendingHead = 0;
        }
        if (c.phase != 1) return;
    }

    if (c.phase == 1) {
        std::uint32_t budget = kBigFloodBudget;
        while (budget-- > 0 && c.head < c.queue.size()) {
            const std::uint32_t node = c.queue[c.head];
            const std::int32_t ox = c.qOff[c.head * 3 + 0];
            const std::int32_t oy = c.qOff[c.head * 3 + 1];
            const std::int32_t oz = c.qOff[c.head * 3 + 2];
            ++c.head;
            const std::uint32_t ci = node >> 8;
            const std::uint32_t e = cell_partition(w, mats, c.big, ci);
            std::uint64_t cw[8];
            {
                const std::uint64_t* src =
                    &c.big.compWords[(c.big.partFirst[e] + (node & 255u)) * 8];
                for (int wi = 0; wi < 8; ++wi) cw[wi] = src[wi];
            }
            if (w.masks().shielded_cell(ci) &&
                w.masks().shield_overlap(ci, cw)) {
                big_close_case(c, true);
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
                    w, mats, c.big, static_cast<std::uint32_t>(nci));
                const std::uint32_t nfirst = c.big.partFirst[ne];
                for (std::uint16_t j = 0; j < c.big.partCount[ne]; ++j) {
                    const std::uint64_t* jw = &c.big.compWords[(nfirst + j) * 8];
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
                        big_close_case(c, true);
                        return;
                    }
                }
            }
        }
        if (c.head < c.queue.size()) return;
        if (c.gen != c.genAtStart) {
            if (!c.retried) {
                c.retried = true;
                if (!big_open_case(w, mats, c)) big_close_case(c, false);
                return;
            }
            big_close_case(c, false);
            big_enqueue(c, c.seedCell);
            return;
        }
        c.convert.clear();
        c.convert.reserve(c.queue.size());
        for (const std::uint32_t node : c.queue) {
            const std::uint32_t ci = node >> 8;
            const std::uint32_t e = cell_partition(w, mats, c.big, ci);
            SupportCourt::StoredNode sn;
            sn.ci = ci;
            const std::uint64_t* src =
                &c.big.compWords[(c.big.partFirst[e] + (node & 255u)) * 8];
            for (int wi = 0; wi < 8; ++wi) sn.wv[wi] = src[wi];
            c.convert.push_back(sn);
        }
        std::fprintf(stderr,
                     "[big-judge] вердикт: БЕЗ ОПОРЫ, %zu узлов — конверсия "
                     "порциями по %u\n",
                     c.convert.size(), kBigConvertBudget);
        c.convertHead = 0;
        c.phase = 2;
        return;
    }

    std::uint32_t budget = kBigConvertBudget;
    while (budget-- > 0 && c.convertHead < c.convert.size()) {
        const SupportCourt::StoredNode& sn = c.convert[c.convertHead++];
        if (crumble_atoms(w, mats, sn.ci, sn.wv)) dirtyOut.push_back(sn.ci);
    }
    if (c.convertHead >= c.convert.size()) big_close_case(c, false);
}

}

void support_judge_entry(World& w) {
    SubField<CellType>* mats = w.cached_sub_material();
    std::vector<std::uint32_t> cells, fell;
    collect_mobile_cells(w, cells);
    judge_cells(w, mats, cells, fell);
    settle_fell(w, fell);
    w.support().touched.clear();
    std::fprintf(stderr, "[judge] суд входа: клеток у подвижного %zu, осыпалось клеток %zu\n",
                 cells.size(), fell.size());
}

void support_judge_step(World& w, std::vector<std::uint32_t>& dirtyOut) {
    SubField<CellType>* mats = w.cached_sub_material();
    if (!w.support().touched.empty()) judge_touched(w, mats, dirtyOut);
    big_step(w, mats, dirtyOut);
    if (!dirtyOut.empty()) settle_fell(w, dirtyOut);
}

}
