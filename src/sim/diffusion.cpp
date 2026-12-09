#include "sim/diffusion.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "world/clearance.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga {
namespace {

// Words in the walkability bitset: 2,097,152 bits = 32,768 uint64 = 256 KiB.
constexpr std::size_t kOpenWords = (kMacroCells + 63) / 64;

constexpr std::size_t kRow = static_cast<std::size_t>(kMacroDim);
constexpr std::size_t kPlane = kRow * kRow;
constexpr std::size_t kSpan = kPlane * kRow;

static_assert(kSpan == kMacroCells,
              "macro_index must stay x + y*kMacroDim + z*kMacroDim^2");

constexpr std::size_t kWordsPerRow = kRow / 64;
static_assert(kRow % 64 == 0,
              "a row must be a whole number of walkability words: the sweep resolves "
              "the six neighbour word pairs once per row, which needs every row (and "
              "every +-kRow / +-kPlane neighbour row) to start on a word boundary");
static_assert(kWordsPerRow * 64 == kRow, "kWordsPerRow tiles a row exactly");

// One bit per macro cell, indexed by the same flat macro_index the field uses.
inline bool bit_open(const std::uint64_t* words, std::size_t i) {
    return ((words[i >> 6] >> (i & 63)) & 1ull) != 0ull;
}

// memcmp, не `== 0.0f`: пропуску нужен побитовый +0.0f, а сравнение float пропустит −0.0f
alignas(64) constexpr float kZeroGroup[64] = {};

// Words in the non-zero-group bitset: one bit per 64-cell group.
constexpr std::size_t kGroupWords = (kOpenWords + 63) / 64;

inline bool cell_open(const MacroGrid& g, int x, int y, int z) {
    return !g.mask(x, y, z).full();
}
inline bool face_open(const MacroGrid& g, int x, int y, int z, int axis) {
    return face_clearance_at(g, x, y, z, axis) >= 1;
}

inline int cell_of(float coord) {
    if (!std::isfinite(coord)) return 0;
    if (std::fabs(coord) > 1e8f) coord = wrapf(coord, kWorldExtent);
    return wrap_macro(static_cast<int>(std::floor(coord / kCellSize)));
}

inline void set_bit(std::vector<std::uint64_t>& words, std::size_t i, bool on) {
    const std::uint64_t bit = 1ull << (i & 63);
    if (on)
        words[i >> 6] |= bit;
    else
        words[i >> 6] &= ~bit;
}

template <class FaceFn>
vec3 gradient_impl(const Field<float>& f, FaceFn openFace, int x, int y, int z) {
    const float here = f.at(x, y, z);
    auto slope = [&](int ax) -> float {
        int p[3] = {x, y, z};
        int m[3] = {x, y, z};
        p[ax] += 1;
        m[ax] -= 1;
        // Грань (here → p) лежит у here; грань (m → here) — у m.
        const bool pOpen = openFace(x, y, z, ax);
        const bool mOpen = openFace(m[0], m[1], m[2], ax);
        const float hp = pOpen ? f.at(p[0], p[1], p[2]) : here;
        const float hm = mOpen ? f.at(m[0], m[1], m[2]) : here;
        if (pOpen && mOpen) return 0.5f * (hp - hm);
        if (pOpen) return hp - here;
        if (mOpen) return here - hm;
        return 0.0f;
    };
    return vec3{slope(0), slope(1), slope(2)};
}

} // namespace

void diffusion_refresh_walkable(const MacroGrid& grid, DiffusionScratch& scratch) {
    const auto t0 = std::chrono::steady_clock::now();
    // assign() rather than resize() so a rebuild starts from all-solid and cannot
    // inherit stale open bits from the previous floor's geometry.
    scratch.open.assign(kOpenWords, 0ull);
    scratch.faceX.assign(kOpenWords, 0ull);
    scratch.faceY.assign(kOpenWords, 0ull);
    scratch.faceZ.assign(kOpenWords, 0ull);
    std::uint64_t* words = scratch.open.data();
    std::uint64_t* fx = scratch.faceX.data();
    std::uint64_t* fy = scratch.faceY.data();
    std::uint64_t* fz = scratch.faceZ.data();
    for (int z = 0; z < kMacroDim; ++z)
        for (int y = 0; y < kMacroDim; ++y) {
            std::size_t i = macro_index(0, y, z); // x is the contiguous axis
            for (int x = 0; x < kMacroDim; ++x, ++i) {
                const std::uint64_t bit = 1ull << (i & 63);
                if (cell_open(grid, x, y, z)) {
                    words[i >> 6] |= bit;
                    if (face_open(grid, x, y, z, 0)) fx[i >> 6] |= bit;
                    if (face_open(grid, x, y, z, 1)) fy[i >> 6] |= bit;
                    if (face_open(grid, x, y, z, 2)) fz[i >> 6] |= bit;
                }
            }
        }
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
    std::fprintf(stderr, "[diffuse] walkable bitset rebuilt in %.1f ms\n", ms);
}

void diffusion_mark_cell(const MacroGrid& grid, DiffusionScratch& scratch, int x, int y,
                         int z) {
    if (!scratch.walkable_ready()) return;
    const int cx = wrap_macro(x);
    const int cy = wrap_macro(y);
    const int cz = wrap_macro(z);
    const std::size_t i = macro_index(cx, cy, cz);
    const bool isOpen = cell_open(grid, cx, cy, cz);
    set_bit(scratch.open, i, isOpen);
    set_bit(scratch.faceX, i, isOpen && face_open(grid, cx, cy, cz, 0));
    set_bit(scratch.faceY, i, isOpen && face_open(grid, cx, cy, cz, 1));
    set_bit(scratch.faceZ, i, isOpen && face_open(grid, cx, cy, cz, 2));
    const int mx = wrap_macro(cx - 1);
    const int my = wrap_macro(cy - 1);
    const int mz = wrap_macro(cz - 1);
    set_bit(scratch.faceX, macro_index(mx, cy, cz),
            cell_open(grid, mx, cy, cz) && face_open(grid, mx, cy, cz, 0));
    set_bit(scratch.faceY, macro_index(cx, my, cz),
            cell_open(grid, cx, my, cz) && face_open(grid, cx, my, cz, 1));
    set_bit(scratch.faceZ, macro_index(cx, cy, mz),
            cell_open(grid, cx, cy, mz) && face_open(grid, cx, cy, mz, 2));
}

void diffusion_on_floor_built(World& world, DiffusionScratch& scratch,
                              const std::string& field) {
    diffusion_refresh_walkable(world.grid(), scratch);
    // find, не get_or_create: этаж, где никто не ранен, не заводит 8 МиБ поля от загрузки
    if (Field<float>* f = world.fields().find<float>(field)) f->fill(0.0f);
}

float diffusion_add(World& world, int x, int y, int z, float amount,
                    const std::string& field) {
    if (!std::isfinite(amount)) return 0.0f;
    const int cx = wrap_macro(x);
    const int cy = wrap_macro(y);
    const int cz = wrap_macro(z);
    if (!cell_open(world.grid(), cx, cy, cz)) return 0.0f;

    Field<float>& f = world.fields().get_or_create<float>(field, 0.0f);
    float& cell = f.at(cx, cy, cz);
    cell += amount;
    if (!std::isfinite(cell) || cell < 0.0f) cell = 0.0f;
    return cell;
}

float diffusion_add_at(World& world, vec3 pos, float amount,
                       const std::string& field) {
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z))
        return 0.0f;
    return diffusion_add(world, cell_of(pos.x), cell_of(pos.y), cell_of(pos.z), amount,
                         field);
}

DiffusionStep diffusion_step(World& world, DiffusionScratch& scratch,
                             const DiffusionParams& params) {
    DiffusionStep out;
    Field<float>* fp = world.fields().find<float>(params.field);
    if (fp == nullptr) return out;
    out.present = true;
    Field<float>& f = *fp;

    if (!scratch.walkable_ready())
        diffusion_refresh_walkable(world.grid(), scratch);
    if (scratch.back.size() != kMacroCells) scratch.back.resize(kMacroCells);

    if (scratch.hotGroups.size() != kGroupWords) scratch.hotGroups.resize(kGroupWords);

    const float* __restrict src = f.data().data();
    float* __restrict dst = scratch.back.data();
    const std::uint64_t* __restrict open = scratch.open.data();
    const std::uint64_t* __restrict faceXp = scratch.faceX.data();
    const std::uint64_t* __restrict faceYp = scratch.faceY.data();
    const std::uint64_t* __restrict faceZp = scratch.faceZ.data();

    const float rate = std::isfinite(params.rate)
        ? std::clamp(params.rate, 0.0f, kDiffusionMaxRate) : 0.0f;
    const float keep = 1.0f - (std::isfinite(params.decay)
        ? std::clamp(params.decay, 0.0f, 1.0f) : 0.0f);
    const float minLevel = (std::isfinite(params.minLevel) && params.minLevel > 0.0f)
        ? params.minLevel : 0.0f;

    // Пропуск честен, пока стенсил читает лишь группу и 6 соседних: все нули ⇒ ровно +0.0f
    std::uint64_t* __restrict hot = scratch.hotGroups.data();
    std::memset(hot, 0, kGroupWords * sizeof(std::uint64_t));
    for (std::size_t g = 0; g < kOpenWords; ++g)
        if (std::memcmp(src + g * 64u, kZeroGroup, sizeof(kZeroGroup)) != 0)
            hot[g >> 6] |= 1ull << (g & 63);
    const auto group_hot = [hot](std::size_t g) {
        return ((hot[g >> 6] >> (g & 63)) & 1ull) != 0ull;
    };

    double total = 0.0;
    std::uint32_t live = 0;

    std::size_t openSwept = 0;
    for (std::size_t g = 0; g < kOpenWords; ++g)
        openSwept += static_cast<std::size_t>(std::popcount(open[g]));

    for (int z = 0; z < kMacroDim; ++z) {
        // ALL THREE axes wrap ([world.md]). Hoisted to the plane and the row, where the
        // wrap is a property of the coordinate rather than of the cell.
        const std::size_t zm = (z == 0) ? (kSpan - kPlane) : (std::size_t(0) - kPlane);
        const std::size_t zp =
            (z == kMacroDim - 1) ? (std::size_t(0) - (kSpan - kPlane)) : kPlane;
        for (int y = 0; y < kMacroDim; ++y) {
            const std::size_t ym = (y == 0) ? (kPlane - kRow) : (std::size_t(0) - kRow);
            const std::size_t yp =
                (y == kMacroDim - 1) ? (std::size_t(0) - (kPlane - kRow)) : kRow;
            const std::size_t i0 = macro_index(0, y, z);
            const std::size_t w0 = i0 >> 6;
            const std::size_t wym = (i0 + ym) >> 6, wyp = (i0 + yp) >> 6;
            const std::size_t wzm = (i0 + zm) >> 6, wzp = (i0 + zp) >> 6;
            const float* __restrict rs = src + i0;
            const float* __restrict rym = src + i0 + ym;
            const float* __restrict ryp = src + i0 + yp;
            const float* __restrict rzm = src + i0 + zm;
            const float* __restrict rzp = src + i0 + zp;
            float* __restrict rd = dst + i0;

            // Звать строго по возрастанию x: total — упорядоченная цепь double, иначе сдвинутся младшие биты
            const auto edge_cell = [&](int x) {
                const std::size_t i = i0 + static_cast<std::size_t>(x);
                if (!bit_open(open, i)) return; // a wall; the group memset already did it
                const int xm = (x == 0) ? (kMacroDim - 1) : (x - 1);
                const int xp = (x == kMacroDim - 1) ? 0 : (x + 1);
                const float c = rs[x];
                // Гейт потока — ГРАННЫЙ бит; бит грани лежит у младшей клетки
                // оси, поэтому «минус»-сосед проверяется по СВОЕМУ индексу.
                float acc = 0.0f;
                if (bit_open(faceXp, i0 + static_cast<std::size_t>(xm))) acc += rs[xm] - c;
                if (bit_open(faceXp, i)) acc += rs[xp] - c;
                if (bit_open(faceYp, i + ym)) acc += rym[x] - c;
                if (bit_open(faceYp, i)) acc += ryp[x] - c;
                if (bit_open(faceZp, i + zm)) acc += rzm[x] - c;
                if (bit_open(faceZp, i)) acc += rzp[x] - c;
                float next = (c + rate * acc) * keep;
                if (!(next >= minLevel) || !std::isfinite(next)) next = 0.0f;
                rd[x] = next;
                total += static_cast<double>(next);
                if (next > 0.0f) ++live;
            };

            for (std::size_t g = 0; g < kWordsPerRow; ++g) {
                const std::uint64_t self = open[w0 + g];
                const int xg = static_cast<int>(g) * 64;
                std::memset(rd + xg, 0, 64u * sizeof(float));
                if (self == 0ull) continue;
                if (!group_hot(w0 + g) &&
                    !group_hot(w0 + (g + kWordsPerRow - 1) % kWordsPerRow) &&
                    !group_hot(w0 + (g + 1) % kWordsPerRow) && !group_hot(wym + g) &&
                    !group_hot(wyp + g) && !group_hot(wzm + g) && !group_hot(wzp + g))
                    continue; // provably all zero — see the PASS 1 proof above
                // Гранные слова группы: x-грани свои (бит b = грань b→b+1),
                // минус-грани y/z лежат в СЛОВЕ МИНУС-СОСЕДА по своей оси.
                const std::uint64_t fxw = faceXp[w0 + g];
                const std::uint64_t fym = faceYp[wym + g], fyp = faceYp[w0 + g];
                const std::uint64_t fzm = faceZp[wzm + g], fzp = faceZp[w0 + g];

                edge_cell(xg); // x order: bit 0, then bits 1..62, then bit 63

                std::uint64_t m = self & 0x7FFFFFFFFFFFFFFEull;
                while (m != 0ull) {
                    const int b = std::countr_zero(m);
                    m &= m - 1ull;
                    const int x = xg + b;
                    const float c = rs[x];
                    float acc = 0.0f;
                    if ((fxw >> (b - 1)) & 1ull) acc += rs[x - 1] - c;
                    if ((fxw >> b) & 1ull) acc += rs[x + 1] - c;
                    if ((fym >> b) & 1ull) acc += rym[x] - c;
                    if ((fyp >> b) & 1ull) acc += ryp[x] - c;
                    if ((fzm >> b) & 1ull) acc += rzm[x] - c;
                    if ((fzp >> b) & 1ull) acc += rzp[x] - c;
                    float next = (c + rate * acc) * keep;
                    if (!(next >= minLevel) || !std::isfinite(next)) next = 0.0f;
                    rd[x] = next;
                    total += static_cast<double>(next);
                    // next is either exactly 0 or >= minLevel after the clamp above, so
                    // this IS the "cells >= minLevel" count the header promises.
                    if (next > 0.0f) ++live;
                }

                edge_cell(xg + 63);
            }
        }
    }

    // Swap rather than copy: the old field data becomes next sweep's scratch, so the
    // 8.00 MiB pair is allocated once for the lifetime of the World.
    f.data().swap(scratch.back);
    out.total = static_cast<float>(total);
    out.liveCells = live;
    out.openCells = static_cast<std::uint32_t>(openSwept);
    return out;
}

DiffusionStep diffusion_step(World& world, const DiffusionParams& params) {
    DiffusionScratch once;
    return diffusion_step(world, once, params);
}

vec3 diffusion_gradient(const Field<float>& f, const MacroGrid& g, int x, int y,
                        int z) {
    return gradient_impl(
        f,
        [&g](int cx, int cy, int cz, int ax) {
            return face_open(g, wrap_macro(cx), wrap_macro(cy), wrap_macro(cz),
                             ax);
        },
        x, y, z);
}

vec3 diffusion_gradient(const Field<float>& f, const DiffusionScratch& scratch, int x,
                        int y, int z) {
    // Без битсетов все грани читались бы стенами и градиент — ложным нулём; берём голую разность
    if (!scratch.walkable_ready())
        return gradient_impl(f, [](int, int, int, int) { return true; }, x, y, z);
    const std::uint64_t* fX = scratch.faceX.data();
    const std::uint64_t* fY = scratch.faceY.data();
    const std::uint64_t* fZ = scratch.faceZ.data();
    return gradient_impl(
        f,
        [fX, fY, fZ](int cx, int cy, int cz, int ax) {
            const std::uint64_t* v = ax == 0 ? fX : (ax == 1 ? fY : fZ);
            return bit_open(v, macro_index(wrap_macro(cx), wrap_macro(cy),
                                           wrap_macro(cz)));
        },
        x, y, z);
}

float diffusion_at(const World& world, int x, int y, int z, const std::string& field) {
    // The one const_cast. FieldRegistry::find is non-const only because it hands back a
    // mutable Field; nothing on this path writes one. [sim/fluid.cpp] does the same.
    const Field<float>* f = const_cast<World&>(world).fields().find<float>(field);
    return f ? f->at(wrap_macro(x), wrap_macro(y), wrap_macro(z)) : 0.0f;
}

float diffusion_driver_add(DiffusionDriver& driver, World& world, int x, int y, int z,
                           float amount, const std::string& field) {
    const float level = diffusion_add(world, x, y, z, amount, field);
    if (level > 0.0f) {
        driver.hot = true;
        ++driver.deposits;
    }
    return level;
}

float diffusion_driver_add_at(DiffusionDriver& driver, World& world, vec3 pos,
                              float amount, const std::string& field) {
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z))
        return 0.0f;
    return diffusion_driver_add(driver, world, cell_of(pos.x), cell_of(pos.y),
                                cell_of(pos.z), amount, field);
}

void diffusion_driver_on_floor_built(DiffusionDriver& driver, World& world, LayerId layer,
                                     const std::string& field) {
    diffusion_on_floor_built(world, driver.scratch, field);
    driver.layer = layer;
    driver.hot = false;
    driver.last = DiffusionStep{};
}

bool diffusion_tick(DiffusionDriver& driver, World& world, LayerId layer,
                    std::uint64_t simTick, const DiffusionParams& params) {
    // Лишь страховка: переработанный слот вернёт тот же LayerId с другой геометрией — нужен on_floor_built
    if (layer != driver.layer) {
        driver.layer = layer;
        diffusion_refresh_walkable(world.grid(), driver.scratch);
        // One sweep on the new floor, so `last` describes where we ARE. It costs the
        // non-creating early-out when the floor has no field, which is the usual case.
        driver.hot = true;
    }
    if (simTick % static_cast<std::uint64_t>(kDiffusionSweepTicks) != 0) return false;
    if (!driver.hot) return false;

    driver.last = diffusion_step(world, driver.scratch, params);
    ++driver.sweeps;
    driver.hot = driver.last.present && driver.last.liveCells != 0u;
    return true;
}

} // namespace giga
