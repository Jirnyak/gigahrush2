#include "world/stand.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <thread>
#include <vector>

#include "core/jobs.h"
#include "world/macro_grid.h"

namespace giga {
namespace {

static_assert(kSubDim == 8 && kSubMaskWords == 8,
              "сдвиги масок написаны для 8³: слово — слой z, байт — ряд y, бит — x");

constexpr std::uint64_t kRowLow = 0x0101010101010101ull;

constexpr std::uint64_t row_keep(int j) { return kRowLow * (0xFFull >> j); }

SubMask solid_of(const MacroGrid& g, int x, int y, int z) {
    const std::size_t ci = macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z));
    SubMask m = g.masks()[ci];
    if (const SubMask* p = g.pinned(ci))
        for (std::size_t w = 0; w < kSubMaskWords; ++w) m.words[w] |= p->words[w];
    return m;
}

template <int Axis>
inline SubMask shift_up_t(const SubMask& a, const SubMask& b, int j) {
    if (j == 0) return a;
    if (j >= kSubDim) return b;
    SubMask r;
    if constexpr (Axis == 0) {
        const std::uint64_t keep = row_keep(j);
        for (int w = 0; w < kSubDim; ++w)
            r.words[w] = ((a.words[w] >> j) & keep) | ((b.words[w] << (kSubDim - j)) & ~keep);
    } else if constexpr (Axis == 1) {
        for (int w = 0; w < kSubDim; ++w)
            r.words[w] = (a.words[w] >> (kSubDim * j)) | (b.words[w] << (64 - kSubDim * j));
    } else {
        for (int w = 0; w < kSubDim; ++w)
            r.words[w] = w + j < kSubDim ? a.words[w + j] : b.words[w + j - kSubDim];
    }
    return r;
}

SubMask shift_up(const SubMask& a, const SubMask& b, int axis, int j) {
    if (axis == 0) return shift_up_t<0>(a, b, j);
    if (axis == 1) return shift_up_t<1>(a, b, j);
    return shift_up_t<2>(a, b, j);
}

SubMask shift_down1(const SubMask& cur, const SubMask& prev, int axis) {
    SubMask r;
    if (axis == 0) {
        for (int w = 0; w < kSubDim; ++w)
            r.words[w] = ((cur.words[w] << 1) & ~kRowLow) | ((prev.words[w] >> 7) & kRowLow);
    } else if (axis == 1) {
        for (int w = 0; w < kSubDim; ++w)
            r.words[w] = (cur.words[w] << kSubDim) | (prev.words[w] >> (64 - kSubDim));
    } else {
        r.words[0] = prev.words[kSubDim - 1];
        for (int w = 1; w < kSubDim; ++w) r.words[w] = cur.words[w - 1];
    }
    return r;
}

template <int Axis>
inline SubMask dilate_t(const SubMask& a, const SubMask& b, int n) {
    SubMask r = a;
    for (int j = 1; j < n; ++j) {
        const SubMask s = shift_up_t<Axis>(a, b, j);
        for (int w = 0; w < kSubDim; ++w) r.words[w] |= s.words[w];
    }
    return r;
}

SubMask dilate(const SubMask& a, const SubMask& b, int axis, int n) {
    if (axis == 0) return dilate_t<0>(a, b, n);
    if (axis == 1) return dilate_t<1>(a, b, n);
    return dilate_t<2>(a, b, n);
}

SubMask and_of(const SubMask& a, const SubMask& b) {
    SubMask r;
    for (int w = 0; w < kSubDim; ++w) r.words[w] = a.words[w] & b.words[w];
    return r;
}

std::uint8_t span8(int lo, int hi) {
    std::uint32_t r = 0;
    for (int s = std::max(lo, 0); s < std::min(hi, kSubDim); ++s) r |= 1u << s;
    return static_cast<std::uint8_t>(r);
}

SubMask box_mask(const std::uint8_t (&range)[3]) {
    SubMask m;
    std::uint64_t layer = 0;
    for (int y = 0; y < kSubDim; ++y)
        if ((range[1] >> y) & 1u) layer |= std::uint64_t{range[0]} << (kSubDim * y);
    for (int z = 0; z < kSubDim; ++z) m.words[z] = ((range[2] >> z) & 1u) ? layer : 0;
    return m;
}

struct StandFrame {
    int g = 2;
    bool pull = false;
    bool downNeg = true;
    int n[3] = {};
    int off[3] = {};
    SubMask rest[8];
    SubMask win[3][4];
};

StandFrame make_frame(StandBox b, GravityRegime r) {
    StandFrame f;
    const GravityFrame gf = regime_frame(r);
    f.g = gf.axis;
    f.pull = gf.pull;
    f.downNeg = gf.upSign > 0;
    std::uint8_t anchor[3][2];
    std::uint8_t plane[3];
    for (int a = 0; a < 3; ++a) {
        f.n[a] = b.n[a];
        f.off[a] = (f.pull && a == f.g) ? (f.downNeg ? 0 : f.n[a] - 1) : f.n[a] / 2;
        anchor[a][0] = span8(kSubDim - f.off[a], kSubDim);
        anchor[a][1] = span8(0, kSubDim - f.off[a]);
        plane[a] = span8(kSubDim - (f.n[a] + 1) / 2, kSubDim - f.n[a] / 2 + 1);
    }
    for (int d = 0; d < 8; ++d) {
        const std::uint8_t range[3] = {anchor[0][d & 1], anchor[1][(d >> 1) & 1],
                                       anchor[2][(d >> 2) & 1]};
        f.rest[d] = box_mask(range);
    }
    for (int a = 0; a < 3; ++a) {
        const int t1 = a == 0 ? 1 : 0;
        const int t2 = a == 2 ? 1 : 2;
        for (int d = 0; d < 4; ++d) {
            std::uint8_t range[3];
            range[a] = plane[a];
            range[t1] = anchor[t1][d & 1];
            range[t2] = anchor[t2][(d >> 1) & 1];
            f.win[a][d] = box_mask(range);
        }
    }
    return f;
}

struct Block {
    int o[3] = {};
    int m[3] = {};
    std::size_t stride[3] = {};
    std::vector<SubMask> f;
    std::vector<SubMask> fit;
    std::vector<std::uint8_t> nz;
};

template <class F>
void each_local(const Block& bk, F&& body) {
    std::size_t at = 0;
    int l[3];
    for (l[2] = 0; l[2] < bk.m[2]; ++l[2])
        for (l[1] = 0; l[1] < bk.m[1]; ++l[1])
            for (l[0] = 0; l[0] < bk.m[0]; ++l[0], ++at) body(at, l);
}

template <class F>
void each_local_rev(const Block& bk, F&& body) {
    std::size_t at = bk.stride[2] * static_cast<std::size_t>(bk.m[2]);
    int l[3];
    for (l[2] = bk.m[2] - 1; l[2] >= 0; --l[2])
        for (l[1] = bk.m[1] - 1; l[1] >= 0; --l[1])
            for (l[0] = bk.m[0] - 1; l[0] >= 0; --l[0]) body(--at, l);
}

bool any_of(const SubMask& a) {
    std::uint64_t r = 0;
    for (int w = 0; w < kSubDim; ++w) r |= a.words[w];
    return r != 0;
}

void stand_block(const MacroGrid& grid, const StandFrame& fr, const int (&lo)[3],
                 const int (&dim)[3], Block& bk) {
    for (int a = 0; a < 3; ++a) {
        bk.o[a] = lo[a] - 2;
        bk.m[a] = dim[a] + 3;
    }
    bk.stride[0] = 1;
    bk.stride[1] = static_cast<std::size_t>(bk.m[0]);
    bk.stride[2] = bk.stride[1] * static_cast<std::size_t>(bk.m[1]);
    const std::size_t total = bk.stride[2] * static_cast<std::size_t>(bk.m[2]);
    bk.f.resize(total);
    bk.fit.resize(total);
    const int g = fr.g;
    const int t1 = g == 0 ? 1 : 0;
    const int t2 = g == 2 ? 1 : 2;

    std::size_t idx = 0;
    for (int k = 0; k < bk.m[2]; ++k)
        for (int j = 0; j < bk.m[1]; ++j) {
            const int c1 = bk.o[1] + j;
            const int c2 = bk.o[2] + k;
            SubMask here = solid_of(grid, bk.o[0], c1, c2);
            for (int i = 0; i < bk.m[0]; ++i, ++idx) {
                const int c0 = bk.o[0] + i;
                const SubMask nextX = solid_of(grid, c0 + 1, c1, c2);
                const SubMask next = t1 == 0 ? nextX
                                             : solid_of(grid, c0, c1 + (t1 == 1), c2 + (t1 == 2));
                bk.f[idx] = dilate(here, next, t1, fr.n[t1]);
                here = nextX;
            }
        }

    each_local(bk, [&](std::size_t at, const int (&l)[3]) {
        if (l[t2] < bk.m[t2] - 1)
            bk.f[at] = dilate(bk.f[at], bk.f[at + bk.stride[t2]], t2, fr.n[t2]);
    });
    each_local(bk, [&](std::size_t at, const int (&l)[3]) {
        if (l[g] >= bk.m[g] - 1) return;
        const SubMask d = dilate(bk.f[at], bk.f[at + bk.stride[g]], g, fr.n[g]);
        for (int w = 0; w < kSubDim; ++w) bk.fit[at].words[w] = ~d.words[w];
    });
    if (!fr.pull) {
        bk.f = bk.fit;
    } else if (fr.downNeg) {
        each_local_rev(bk, [&](std::size_t at, const int (&l)[3]) {
            if (l[g] < 1 || l[g] >= bk.m[g] - 1) return;
            bk.f[at] = and_of(bk.fit[at], shift_down1(bk.f[at], bk.f[at - bk.stride[g]], g));
        });
    } else {
        each_local(bk, [&](std::size_t at, const int (&l)[3]) {
            if (l[g] >= bk.m[g] - 1) return;
            bk.f[at] = and_of(bk.fit[at],
                              shift_up(bk.f[at], bk.f[at + bk.stride[g]], g, fr.n[g]));
        });
    }
    bk.nz.resize(total);
    for (std::size_t at = 0; at < total; ++at)
        bk.nz[at] = static_cast<std::uint8_t>((any_of(bk.f[at]) ? 1u : 0u) |
                                              (any_of(bk.fit[at]) ? 2u : 0u));
}

bool any_and(const SubMask& a, const SubMask& b) {
    for (int w = 0; w < kSubDim; ++w)
        if (a.words[w] & b.words[w]) return true;
    return false;
}

std::uint32_t summary_at(const Block& bk, const StandFrame& fr, std::size_t at) {
    std::uint8_t near = 0;
    for (int d = 0; d < 8; ++d) {
        std::size_t c = at;
        for (int a = 0; a < 3; ++a)
            if (((d >> a) & 1) == 0) c -= bk.stride[a];
        near |= bk.nz[c];
    }
    if (near == 0) return 0;
    std::uint32_t out = 0;
    for (int d = 0; d < 8 && (near & 1u) != 0; ++d) {
        std::size_t c = at;
        for (int a = 0; a < 3; ++a)
            if (((d >> a) & 1) == 0) c -= bk.stride[a];
        if (any_and(bk.f[c], fr.rest[d])) {
            out |= 1u << StandField::kRestBit;
            break;
        }
    }
    for (int a = 0; a < 3; ++a) {
        const int t[2] = {a == 0 ? 1 : 0, a == 2 ? 1 : 2};
        const bool useFit = fr.pull && a == fr.g;
        if ((near & (useFit ? 2u : 1u)) == 0) continue;
        const std::vector<SubMask>& q = useFit ? bk.fit : bk.f;
        int best = 1 << 30;
        std::uint32_t face = 0;
        for (int d = 0; d < 4; ++d) {
            const int delta[2] = {(d & 1) - 1, ((d >> 1) & 1) - 1};
            const std::size_t c = at - (delta[0] == 0 ? 0 : bk.stride[t[0]]) -
                                  (delta[1] == 0 ? 0 : bk.stride[t[1]]);
            const SubMask cand = and_of(q[c], fr.win[a][d]);
            for (int w = 0; w < kSubDim; ++w) {
                std::uint64_t bits = cand.words[w];
                while (bits != 0) {
                    const int b = std::countr_zero(bits);
                    bits &= bits - 1;
                    const int s[3] = {b & 7, b >> 3, w};
                    int o[2];
                    int cost = 0;
                    for (int e = 0; e < 2; ++e) {
                        o[e] = kSubDim * delta[e] + s[t[e]] + fr.off[t[e]];
                        if (fr.pull && t[e] == fr.g)
                            cost += fr.downNeg ? o[e] : kSubDim - 1 - o[e];
                        else
                            cost += 16 * std::abs(o[e] - kSubDim / 2);
                    }
                    if (cost < best) {
                        best = cost;
                        face = 1u | (static_cast<std::uint32_t>(o[0]) << 1) |
                               (static_cast<std::uint32_t>(o[1]) << 4);
                    }
                }
            }
        }
        out |= face << (StandField::kFaceBits * a);
    }
    return out;
}

void write_summaries(const Block& bk, const StandFrame& fr, std::uint32_t* cells) {
    for (int k = 2; k < bk.m[2] - 1; ++k)
        for (int j = 2; j < bk.m[1] - 1; ++j)
            for (int i = 2; i < bk.m[0] - 1; ++i) {
                const std::size_t at = static_cast<std::size_t>(i) + j * bk.stride[1] +
                                       k * bk.stride[2];
                cells[macro_index(wrap_macro(bk.o[0] + i), wrap_macro(bk.o[1] + j),
                                  wrap_macro(bk.o[2] + k))] = summary_at(bk, fr, at);
            }
}

bool box_ok(StandBox b) {
    for (int a = 0; a < 3; ++a)
        if (b.n[a] < 1 || b.n[a] > kSubDim) return false;
    return true;
}

} // namespace

StandBox stand_box(vec3 half) {
    const float e[3] = {half.x, half.y, half.z};
    StandBox b;
    for (int a = 0; a < 3; ++a) {
        const float atoms = std::floor(2.0f * e[a] / kVoxelSize) + 1.0f;
        b.n[a] = static_cast<std::uint8_t>(std::clamp(atoms, 0.0f, 255.0f));
    }
    return b;
}

bool StandField::build(const MacroGrid& grid, StandBox b, GravityRegime r, int threads) {
    cells.clear();
    if (!box_ok(b)) return false;
    box = b;
    regime = r;
    cells.assign(kMacroCells, 0u);
    const StandFrame fr = make_frame(b, r);
    constexpr int kChunk = 4;
    constexpr int kChunks = kMacroDim / kChunk;
    int hw = static_cast<int>(std::thread::hardware_concurrency());
    if (hw < 1) hw = 1;
    const int t = std::min(threads > 0 ? threads : hw, kChunks);
    std::uint32_t* out = cells.data();
    parallel_for(
        t,
        [&grid, &fr, out, t](int w) {
            Block bk;
            for (int c = w; c < kChunks; c += t) {
                const int lo[3] = {0, 0, c * kChunk};
                const int dim[3] = {kMacroDim, kMacroDim, kChunk};
                stand_block(grid, fr, lo, dim, bk);
                write_summaries(bk, fr, out);
            }
        },
        t);
    return true;
}

void StandField::patch(const MacroGrid& grid, int x, int y, int z) {
    if (cells.empty()) return;
    const StandFrame fr = make_frame(box, regime);
    Block bk;
    const int lo[3] = {x - 2, y - 2, z - 2};
    const int dim[3] = {5, 5, 5};
    stand_block(grid, fr, lo, dim, bk);
    write_summaries(bk, fr, cells.data());
}

bool stand_cell_masks(const MacroGrid& grid, StandBox b, GravityRegime r, int x, int y,
                      int z, SubMask& fit, SubMask& stand) {
    if (!box_ok(b)) return false;
    const StandFrame fr = make_frame(b, r);
    Block bk;
    const int lo[3] = {x, y, z};
    const int dim[3] = {1, 1, 1};
    stand_block(grid, fr, lo, dim, bk);
    const std::size_t at = 2 + 2 * bk.stride[1] + 2 * bk.stride[2];
    fit = bk.fit[at];
    stand = bk.f[at];
    return true;
}

} // namespace giga
