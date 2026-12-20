#include "game/light_bake.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/colour.h"
#include "core/jobs.h"
#include "core/wrap.h"
#include "world/macro_grid.h"
#include "world/destruct.h"
#include "world/material_props.h"
#include "world/subfield.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

// Плоский индекс ячейки (равен macro_index: 128 = 2^7).
inline std::uint32_t cell_index(int x, int y, int z) {
    x &= (kMacroDim - 1);
    y &= (kMacroDim - 1);
    z &= (kMacroDim - 1);
    return static_cast<std::uint32_t>(x) |
           (static_cast<std::uint32_t>(y) << 7) |
           (static_cast<std::uint32_t>(z) << 14);
}

// Плоский индекс АТОМА в субвоксельной сетке тора 1024³ (10 бит на ось).
inline std::uint32_t atom_index(int ax, int ay, int az) {
    ax &= kSubGridMask;
    ay &= kSubGridMask;
    az &= kSubGridMask;
    return static_cast<std::uint32_t>(ax) |
           (static_cast<std::uint32_t>(ay) << 10) |
           (static_cast<std::uint32_t>(az) << 20);
}

constexpr std::array<std::uint8_t, kMatCount> make_emit_kind() {
    std::array<std::uint8_t, kMatCount> t{};
    for (CellType i = 0; i < kMatCount; ++i) {
        if (kMatLightRadiusMm[i] == 0 || kMatLightIntensityE3[i] == 0) continue;
        t[i] = kMatPhase[i] == 0u ? std::uint8_t{1} : std::uint8_t{2};
    }
    return t;
}

inline constexpr auto kEmitKind = make_emit_kind();

inline std::uint8_t emit_kind(CellType t) noexcept {
    return t < kMatCount ? kEmitKind[t] : std::uint8_t{0};
}

struct SubLookup {
    const SubMask* masks;
    const CellType* types;
    const std::uint32_t* pageTab = nullptr;
    const CellType* pages = nullptr;

    explicit SubLookup(const World& world)
        : masks(world.grid().masks().data()),
          types(world.grid().types().data()) {
        const SubField<CellType>* sub =
            world.subfields().find<CellType>(kSubMaterialName);
        if (sub) {
            pageTab = sub->page_table();
            pages = sub->pages_data();
        }
    }

    CellType emitting_scan(std::uint32_t idx, SubMask* out) const {
        const SubMask& occ = masks[idx];
        if (occ.empty()) return 0;
        const std::uint32_t pg =
            pageTab ? pageTab[idx] : SubField<CellType>::kNoPage;
        if (pg == SubField<CellType>::kNoPage) {
            const CellType t = types[idx];
            if ((emit_kind(t) & 1u) == 0u) return 0;
            if (out) *out = occ;
            return t;
        }
        const CellType* atoms =
            pages + static_cast<std::size_t>(pg) * kSubVoxels;
        if (out == nullptr) {
            for (int b = 0; b < kSubVoxels; b += 8) {
                const std::uint8_t any = static_cast<std::uint8_t>(
                    emit_kind(atoms[b + 0]) | emit_kind(atoms[b + 1]) |
                    emit_kind(atoms[b + 2]) | emit_kind(atoms[b + 3]) |
                    emit_kind(atoms[b + 4]) | emit_kind(atoms[b + 5]) |
                    emit_kind(atoms[b + 6]) | emit_kind(atoms[b + 7]));
                if ((any & 1u) == 0u) continue;
                const std::uint8_t maskByte = static_cast<std::uint8_t>(
                    (occ.words[b >> 6] >> (b & 63)) & 0xFFu);
                if (maskByte == 0u) continue;
                for (int k = 0; k < 8; ++k) {
                    if (((maskByte >> k) & 1u) == 0u) continue;
                    const CellType a = atoms[b + k];
                    if ((emit_kind(a) & 1u) != 0u) return a;
                }
            }
            return 0;
        }
        CellType first = 0;
        SubMask m;
        for (std::size_t w = 0; w < kSubMaskWords; ++w) {
            std::uint64_t bits = occ.words[w];
            while (bits != 0ull) {
                const int tz = std::countr_zero(bits);
                bits &= bits - 1ull;
                const int b = static_cast<int>(w << 6) + tz;
                const CellType a = atoms[b];
                if ((emit_kind(a) & 1u) == 0u) continue;
                m.words[w] |= 1ull << tz;
                if (first == 0) first = a;
            }
        }
        if (first != 0) *out = m;
        return first;
    }

    CellType mobile_scan(std::uint32_t idx, MobileEmitterCell* out) const {
        const std::uint32_t pg =
            pageTab ? pageTab[idx] : SubField<CellType>::kNoPage;
        if (pg == SubField<CellType>::kNoPage) {
            const CellType t = types[idx];
            if ((emit_kind(t) & 2u) == 0u) return 0;
            if (out) {
                out->cell = idx;
                out->mat = t;
                out->atoms = static_cast<std::uint16_t>(kSubVoxels);
                out->sumX =
                    static_cast<std::uint16_t>(kSubVoxels * (kSubDim - 1) / 2);
                out->sumY = out->sumX;
                out->sumZ = out->sumX;
                out->loX = out->loY = out->loZ = 0;
                out->hiX = out->hiY = out->hiZ =
                    static_cast<std::uint8_t>(kSubDim - 1);
            }
            return t;
        }
        const CellType* atoms =
            pages + static_cast<std::size_t>(pg) * kSubVoxels;
        if (out == nullptr) {
            for (int b = 0; b < kSubVoxels; b += 8) {
                const std::uint8_t any = static_cast<std::uint8_t>(
                    emit_kind(atoms[b + 0]) | emit_kind(atoms[b + 1]) |
                    emit_kind(atoms[b + 2]) | emit_kind(atoms[b + 3]) |
                    emit_kind(atoms[b + 4]) | emit_kind(atoms[b + 5]) |
                    emit_kind(atoms[b + 6]) | emit_kind(atoms[b + 7]));
                if ((any & 2u) == 0u) continue;
                for (int k = 0; k < 8; ++k) {
                    const CellType a = atoms[b + k];
                    if ((emit_kind(a) & 2u) != 0u) return a;
                }
            }
            return 0;
        }
        CellType best = 0;
        std::uint16_t bestIntensity = 0;
        std::uint16_t count = 0;
        std::uint32_t sx = 0, sy = 0, sz = 0;
        std::uint8_t loX = kSubDim, loY = kSubDim, loZ = kSubDim;
        std::uint8_t hiX = 0, hiY = 0, hiZ = 0;
        for (int b = 0; b < kSubVoxels; ++b) {
            const CellType a = atoms[b];
            if ((emit_kind(a) & 2u) == 0u) continue;
            ++count;
            const std::uint16_t inten = kMatLightIntensityE3[a];
            if (best == 0 || inten > bestIntensity) {
                best = a;
                bestIntensity = inten;
            }
            const std::uint8_t x =
                static_cast<std::uint8_t>(b & (kSubDim - 1));
            const std::uint8_t y =
                static_cast<std::uint8_t>((b / kSubDim) & (kSubDim - 1));
            const std::uint8_t z =
                static_cast<std::uint8_t>(b / (kSubDim * kSubDim));
            sx += x;
            sy += y;
            sz += z;
            if (x < loX) loX = x;
            if (y < loY) loY = y;
            if (z < loZ) loZ = z;
            if (x > hiX) hiX = x;
            if (y > hiY) hiY = y;
            if (z > hiZ) hiZ = z;
        }
        if (count == 0) return 0;
        out->cell = idx;
        out->mat = best;
        out->atoms = count;
        out->sumX = static_cast<std::uint16_t>(sx);
        out->sumY = static_cast<std::uint16_t>(sy);
        out->sumZ = static_cast<std::uint16_t>(sz);
        out->loX = loX;
        out->loY = loY;
        out->loZ = loZ;
        out->hiX = hiX;
        out->hiY = hiY;
        out->hiZ = hiZ;
        return best;
    }

    CellType emitting_atom_mat(std::uint32_t cellIdx, int bit) const {
        const std::uint32_t pg =
            pageTab ? pageTab[cellIdx] : SubField<CellType>::kNoPage;
        if (pg == SubField<CellType>::kNoPage) return types[cellIdx];
        return pages[static_cast<std::size_t>(pg) * kSubVoxels +
                     static_cast<std::size_t>(bit)];
    }
};

inline bool same_mask(const SubMask& a, const SubMask& b) {
    return std::memcmp(a.words, b.words, sizeof(a.words)) == 0;
}

BakedLight make_cluster_light(CellType mat, std::uint32_t atomCount,
                              std::int64_t sumX, std::int64_t sumY,
                              std::int64_t sumZ, int loX, int loY, int loZ,
                              int hiX, int hiY, int hiZ, std::uint32_t id) {
    if (atomCount == 0u || !material_emits_light(mat)) return BakedLight{};
    const float invN = 1.0f / static_cast<float>(atomCount);
    BakedLight l;
    l.pos = wrap_pos(
        vec3{(static_cast<float>(sumX) * invN + 0.5f) * kVoxelSize,
             (static_cast<float>(sumY) * invN + 0.5f) * kVoxelSize,
             (static_cast<float>(sumZ) * invN + 0.5f) * kVoxelSize},
        kWorldExtent);
    const int spanX = std::clamp(hiX - loX + 1, 1, kSubGridDim);
    const int spanY = std::clamp(hiY - loY + 1, 1, kSubGridDim);
    const int spanZ = std::clamp(hiZ - loZ + 1, 1, kSubGridDim);
    const vec3 half{static_cast<float>(spanX) * 0.5f * kVoxelSize,
                    static_cast<float>(spanY) * 0.5f * kVoxelSize,
                    static_cast<float>(spanZ) * 0.5f * kVoxelSize};
    const float halfDiag =
        std::sqrt(half.x * half.x + half.y * half.y + half.z * half.z);
    const float tableR =
        static_cast<float>(kMatLightRadiusMm[mat]) * 0.001f;
    l.radiusM = tableR + halfDiag;
    l.color = display_to_linear(vec3{kMatAlbedoR[mat], kMatAlbedoG[mat], kMatAlbedoB[mat]});
    const float r1 = tableR + std::sqrt(3.0f) * (kCellSize * 0.5f);
    const float rr = l.radiusM > 1e-6f ? (r1 / l.radiusM) : 0.0f;
    l.intensity = static_cast<float>(kMatLightIntensityE3[mat]) * 0.001f *
                  (static_cast<float>(atomCount) /
                   static_cast<float>(kSubVoxels)) *
                  rr * rr * rr;
    l.id = id;
    return l;
}

} // namespace

void rebuild_emitter_field(const World& world, EmitterField& f) {
    const auto t0 = std::chrono::steady_clock::now();
    const SubLookup sub(world);
    f.mat.assign(kMacroCells, 0);
    f.cells.clear();
    f.emitMask.clear();
    {
        CellType* mat = f.mat.data();
        constexpr int kSlice = kMacroDim * kMacroDim;
        parallel_for(kMacroDim, [&sub, mat](int z) {
            const std::size_t lo = static_cast<std::size_t>(z) * kSlice;
            for (std::size_t i = lo; i < lo + kSlice; ++i)
                mat[i] = sub.emitting_scan(static_cast<std::uint32_t>(i),
                                           nullptr);
        });
    }
    for (std::uint32_t base = 0; base < kMacroCells; base += 4) {
        std::uint64_t chunk = 0;
        std::memcpy(&chunk, &f.mat[base], sizeof(chunk));
        if (chunk == 0) continue;
        for (std::uint32_t idx = base; idx < base + 4; ++idx) {
            if (f.mat[idx] == 0) continue;
            SubMask m;
            sub.emitting_scan(idx, &m);
            f.cells.push_back(idx);
            f.emitMask.push_back(m);
        }
    }
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
    std::fprintf(stderr, "[lights] field rebuilt: %zu emitting cells in %.1f ms\n",
                 f.cells.size(), ms);
}

bool patch_emitter_field(const World& world, EmitterField& f,
                         const std::uint32_t* dirty, std::size_t n) {
    // Поле обязано быть построено входом этажа (rebuild_emitter_field);
    // латать пустоту нечего — как и до постройки нечему светить.
    if (f.mat.size() != kMacroCells || f.emitMask.size() != f.cells.size() ||
        dirty == nullptr || n == 0u)
        return false;
    const SubLookup sub(world);
    bool changed = false;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t idx = dirty[i];
        if (idx >= kMacroCells) continue;
        SubMask now;
        const CellType matNow = sub.emitting_scan(idx, &now);
        if (matNow == 0 && f.mat[idx] == 0) continue;
        const auto it = std::lower_bound(f.cells.begin(), f.cells.end(), idx);
        const std::size_t pos =
            static_cast<std::size_t>(it - f.cells.begin());
        const bool present = it != f.cells.end() && *it == idx;
        if (matNow == 0) {
            if (!present) continue;
            f.cells.erase(it);
            f.emitMask.erase(f.emitMask.begin() +
                             static_cast<std::ptrdiff_t>(pos));
            f.mat[idx] = 0;
            changed = true;
            continue;
        }
        if (!present) {
            f.cells.insert(it, idx);
            f.emitMask.insert(
                f.emitMask.begin() + static_cast<std::ptrdiff_t>(pos), now);
            f.mat[idx] = matNow;
            changed = true;
            continue;
        }
        if (f.mat[idx] != matNow || !same_mask(f.emitMask[pos], now)) {
            f.mat[idx] = matNow;
            f.emitMask[pos] = now;
            changed = true;
        }
    }
    return changed;
}

std::vector<BakedLight> bake_material_lights(const World& world,
                                             const EmitterField& f,
                                             EmitterClusters& c) {
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<BakedLight> out;
    if (f.cells.empty() || f.emitMask.size() != f.cells.size()) {
        c.atomOwner.clear();
        return out;
    }
    const SubLookup sub(world);
    const bool haveMatIndex = f.mat.size() == kMacroCells;

    const auto cell_pos = [&f, haveMatIndex](std::uint32_t idx) -> std::ptrdiff_t {
        if (haveMatIndex && f.mat[idx] == 0) return -1;
        const auto it = std::lower_bound(f.cells.begin(), f.cells.end(), idx);
        if (it == f.cells.end() || *it != idx) return -1;
        return it - f.cells.begin();
    };

    struct Comp {
        CellType t = 0;
        std::vector<std::uint32_t> atoms;
        std::int64_t sx = 0, sy = 0, sz = 0;
        ivec3 lo{0, 0, 0}, hi{0, 0, 0};
        std::uint32_t id = 0;
    };
    struct OpenNode {
        ivec3 pos;
        std::uint32_t cellIdx;
        std::uint32_t cellSlot;
    };
    std::vector<Comp> comps;
    std::vector<SubMask> visited(f.cells.size());
    std::vector<OpenNode> open;

    for (std::size_t k = 0; k < f.cells.size(); ++k) {
        const std::uint32_t idx = f.cells[k];
        if (idx >= kMacroCells) continue;
        const int cx = static_cast<int>(idx & static_cast<std::uint32_t>(kMacroDim - 1));
        const int cy = static_cast<int>((idx >> 7) & static_cast<std::uint32_t>(kMacroDim - 1));
        const int cz = static_cast<int>(idx >> 14);
        for (std::size_t w = 0; w < kSubMaskWords; ++w) {
            std::uint64_t rem = f.emitMask[k].words[w] & ~visited[k].words[w];
            while (rem != 0ull) {
                const int tz = std::countr_zero(rem);
                const int bit = static_cast<int>(w << 6) + tz;
                if (visited[k].test(bit)) {
                    rem &= rem - 1ull;
                    continue;
                }
                const int ax = cx * kSubDim + (bit & (kSubDim - 1));
                const int ay = cy * kSubDim + ((bit / kSubDim) & (kSubDim - 1));
                const int az = cz * kSubDim + bit / (kSubDim * kSubDim);

                Comp comp;
                comp.t = sub.emitting_atom_mat(idx, bit);
                visited[k].set(bit);
                comp.atoms.push_back(atom_index(ax, ay, az));
                comp.sx = ax; comp.sy = ay; comp.sz = az;
                comp.lo = ivec3{ax, ay, az};
                comp.hi = ivec3{ax, ay, az};
                open.clear();
                open.push_back(OpenNode{ivec3{ax, ay, az}, idx,
                                        static_cast<std::uint32_t>(k)});

                while (!open.empty()) {
                    const OpenNode cur = open.back();
                    open.pop_back();
                    const ivec3 a = cur.pos;
                    static constexpr int kD[6][3] = {
                        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
                        {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
                    };
                    for (const auto& d : kD) {
                        const ivec3 nb{a.x + d[0], a.y + d[1], a.z + d[2]};
                        const int wx = nb.x & kSubGridMask;
                        const int wy = nb.y & kSubGridMask;
                        const int wz = nb.z & kSubGridMask;
                        const std::uint32_t nIdx = cell_index(
                            wx >> 3, wy >> 3, wz >> 3);
                        std::size_t npu = cur.cellSlot;
                        if (nIdx != cur.cellIdx) {
                            const std::ptrdiff_t np = cell_pos(nIdx);
                            if (np < 0) continue;
                            npu = static_cast<std::size_t>(np);
                        }
                        const int nBit = sub_bit(wx & (kSubDim - 1),
                                                 wy & (kSubDim - 1),
                                                 wz & (kSubDim - 1));
                        if (!f.emitMask[npu].test(nBit)) continue;
                        if (visited[npu].test(nBit)) continue;
                        if (sub.emitting_atom_mat(nIdx, nBit) != comp.t) continue;
                        visited[npu].set(nBit);
                        open.push_back(OpenNode{nb, nIdx,
                                                static_cast<std::uint32_t>(npu)});
                        comp.atoms.push_back(atom_index(wx, wy, wz));
                        comp.sx += nb.x; comp.sy += nb.y; comp.sz += nb.z;
                        comp.lo.x = nb.x < comp.lo.x ? nb.x : comp.lo.x;
                        comp.lo.y = nb.y < comp.lo.y ? nb.y : comp.lo.y;
                        comp.lo.z = nb.z < comp.lo.z ? nb.z : comp.lo.z;
                        comp.hi.x = nb.x > comp.hi.x ? nb.x : comp.hi.x;
                        comp.hi.y = nb.y > comp.hi.y ? nb.y : comp.hi.y;
                        comp.hi.z = nb.z > comp.hi.z ? nb.z : comp.hi.z;
                    }
                }
                comps.push_back(std::move(comp));
                rem = f.emitMask[k].words[w] & ~visited[k].words[w];
            }
        }
    }

    // НАСЛЕДОВАНИЕ ID ЧЕРЕЗ СВЯЗНОСТЬ. Все светящиеся атомы нового бейка,
    // отсортированные для поиска.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> newAtoms; // атом→комп
    std::size_t totalNewAtoms = 0;
    for (const Comp& comp : comps) totalNewAtoms += comp.atoms.size();
    newAtoms.reserve(totalNewAtoms);
    for (std::size_t i = 0; i < comps.size(); ++i)
        for (const std::uint32_t a : comps[i].atoms)
            newAtoms.emplace_back(a, static_cast<std::uint32_t>(i));
    std::sort(newAtoms.begin(), newAtoms.end());

    std::uint32_t maxOldId = 0u;
    for (const auto& [atom, oldId] : c.atomOwner)
        if (oldId > maxOldId) maxOldId = oldId;
    const std::size_t claimCap =
        maxOldId < (1u << 18) ? static_cast<std::size_t>(maxOldId) + 1u : 0u;
    std::vector<std::uint8_t> oldClaimed(claimCap, 0u);
    std::vector<std::uint32_t> overflowClaimed;
    std::vector<std::uint32_t> compMinId(comps.size(), 0u);
    std::vector<std::uint8_t> compInherited(comps.size(), 0u);

    const bool oldSorted = std::is_sorted(
        c.atomOwner.begin(), c.atomOwner.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; });
    std::size_t ni = 0u;
    for (const auto& [atom, oldId] : c.atomOwner) {
        if (oldId < claimCap) {
            if (oldClaimed[oldId] != 0u) continue;
        } else if (std::find(overflowClaimed.begin(), overflowClaimed.end(),
                             oldId) != overflowClaimed.end()) {
            continue;
        }
        std::uint32_t compIdx = 0u;
        bool matched = false;
        if (oldSorted) {
            while (ni < newAtoms.size() && newAtoms[ni].first < atom) ++ni;
            if (ni < newAtoms.size() && newAtoms[ni].first == atom) {
                compIdx = newAtoms[ni].second;
                matched = true;
            }
        } else {
            const auto it = std::lower_bound(
                newAtoms.begin(), newAtoms.end(),
                std::pair<std::uint32_t, std::uint32_t>{atom, 0u});
            if (it != newAtoms.end() && it->first == atom) {
                compIdx = it->second;
                matched = true;
            }
        }
        if (!matched) continue;
        if (oldId < claimCap) oldClaimed[oldId] = 1u;
        else overflowClaimed.push_back(oldId);
        if (compInherited[compIdx] == 0u || oldId < compMinId[compIdx]) {
            compMinId[compIdx] = oldId;
            compInherited[compIdx] = 1u;
        }
    }
    for (std::size_t i = 0; i < comps.size(); ++i)
        comps[i].id = compInherited[i] != 0u ? compMinId[i] : c.nextId++;
    c.atomOwner.clear();
    c.atomOwner.reserve(totalNewAtoms);
    for (const Comp& comp : comps)
        for (const std::uint32_t a : comp.atoms)
            c.atomOwner.emplace_back(a, comp.id);
    std::sort(c.atomOwner.begin(), c.atomOwner.end());

    for (const Comp& comp : comps)
        out.push_back(make_cluster_light(
            comp.t, static_cast<std::uint32_t>(comp.atoms.size()), comp.sx,
            comp.sy, comp.sz, comp.lo.x, comp.lo.y, comp.lo.z, comp.hi.x,
            comp.hi.y, comp.hi.z, comp.id));
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
    std::fprintf(stderr, "[lights] baked %zu emitters in %.2f ms\n", out.size(),
                 ms);
    return out;
}

void rebuild_mobile_emitter_field(const World& world, MobileEmitterField& f) {
    const SubLookup sub(world);
    f.mat.assign(kMacroCells, 0);
    f.slotOf.assign(kMacroCells, MobileEmitterField::kNoSlot);
    f.cells.clear();
    if (f.cells.capacity() < MobileEmitterField::kReserveCells)
        f.cells.reserve(MobileEmitterField::kReserveCells);
    {
        CellType* mat = f.mat.data();
        constexpr int kSlice = kMacroDim * kMacroDim;
        parallel_for(kMacroDim, [&sub, mat](int z) {
            const std::size_t lo = static_cast<std::size_t>(z) * kSlice;
            for (std::size_t i = lo; i < lo + kSlice; ++i)
                mat[i] =
                    sub.mobile_scan(static_cast<std::uint32_t>(i), nullptr);
        });
    }
    for (std::uint32_t base = 0; base < kMacroCells; base += 4) {
        std::uint64_t chunk = 0;
        std::memcpy(&chunk, &f.mat[base], sizeof(chunk));
        if (chunk == 0) continue;
        for (std::uint32_t idx = base; idx < base + 4; ++idx) {
            if (f.mat[idx] == 0) continue;
            MobileEmitterCell info;
            const CellType best = sub.mobile_scan(idx, &info);
            if (best == 0) {
                f.mat[idx] = 0;
                continue;
            }
            f.mat[idx] = best;
            f.slotOf[idx] = static_cast<std::uint32_t>(f.cells.size());
            f.cells.push_back(info);
        }
    }
}

void patch_mobile_emitter_field(const World& world, MobileEmitterField& f,
                                const std::uint32_t* dirty, std::size_t n) {
    if (f.mat.size() != kMacroCells ||
        f.slotOf.size() != kMacroCells ||
        dirty == nullptr || n == 0u)
        return;
    const SubLookup sub(world);
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t idx = dirty[i];
        if (idx >= kMacroCells) continue;
        MobileEmitterCell info;
        const CellType matNow = sub.mobile_scan(idx, &info);
        if (matNow == 0) {
            if (f.mat[idx] == 0) continue;
            const std::uint32_t slot = f.slotOf[idx];
            if (slot != MobileEmitterField::kNoSlot && slot < f.cells.size()) {
                const std::uint32_t last =
                    static_cast<std::uint32_t>(f.cells.size() - 1);
                if (slot != last) {
                    const MobileEmitterCell moved = f.cells[last];
                    f.cells[slot] = moved;
                    f.slotOf[moved.cell] = slot;
                }
                f.cells.pop_back();
            }
            f.slotOf[idx] = MobileEmitterField::kNoSlot;
            f.mat[idx] = 0;
            continue;
        }
        f.mat[idx] = matNow;
        const std::uint32_t slot = f.slotOf[idx];
        if (slot == MobileEmitterField::kNoSlot || slot >= f.cells.size()) {
            f.slotOf[idx] = static_cast<std::uint32_t>(f.cells.size());
            f.cells.push_back(info);
        } else {
            f.cells[slot] = info;
        }
    }
}

void collect_mobile_emitter_lights(const MobileEmitterField& f,
                                   const vec3& cullCenter, float cullRadiusM,
                                   std::vector<BakedLight>& out,
                                   std::size_t maxLights) {
    out.clear();
    if (f.cells.empty() || maxLights == 0) return;
    if (cullRadiusM > 0.0f &&
        (!std::isfinite(cullCenter.x) || !std::isfinite(cullCenter.y) ||
         !std::isfinite(cullCenter.z) || !std::isfinite(cullRadiusM)))
        return;

    constexpr std::size_t kCap = kMaxMobileLightClusters;
    constexpr std::size_t kHashSize = 1024;
    static_assert((kHashSize & (kHashSize - 1)) == 0);
    const std::size_t cap = std::min(maxLights, kCap);

    struct BlockAcc {
        std::uint64_t key = 0;
        CellType mat = 0;
        std::uint32_t atoms = 0;
        std::int64_t sumX = 0;
        std::int64_t sumY = 0;
        std::int64_t sumZ = 0;
        std::uint16_t loX = 0, loY = 0, loZ = 0;
        std::uint16_t hiX = 0, hiY = 0, hiZ = 0;
    };

    std::uint64_t keys[kHashSize]{};
    std::uint16_t slotAt[kHashSize]{};
    BlockAcc accs[kCap]{};
    std::size_t accCount = 0;

    for (const MobileEmitterCell& e : f.cells) {
        if (e.atoms == 0 || !material_emits_light(e.mat) ||
            e.cell >= kMacroCells)
            continue;
        const int cx = static_cast<int>(e.cell & (kMacroDim - 1));
        const int cy = static_cast<int>((e.cell >> 7) & (kMacroDim - 1));
        const int cz = static_cast<int>(e.cell >> 14);
        if (cullRadiusM > 0.0f) {
            const float cxM = (static_cast<float>(cx) + 0.5f) * kCellSize;
            const float cyM = (static_cast<float>(cy) + 0.5f) * kCellSize;
            const float czM = (static_cast<float>(cz) + 0.5f) * kCellSize;
            const float dx = wrap_delta_f(cullCenter.x, cxM, kWorldExtent);
            const float dy = wrap_delta_f(cullCenter.y, cyM, kWorldExtent);
            const float dz = wrap_delta_f(cullCenter.z, czM, kWorldExtent);
            const float reach =
                cullRadiusM +
                static_cast<float>(kMatLightRadiusMm[e.mat]) * 0.001f +
                kCellSize;
            if (dx * dx + dy * dy + dz * dz > reach * reach) continue;
        }

        static_assert(kMacroDim == 128, "blockIdx packs 6 bits per axis");
        const std::uint32_t bx = static_cast<std::uint32_t>(cx >> 1);
        const std::uint32_t by = static_cast<std::uint32_t>(cy >> 1);
        const std::uint32_t bz = static_cast<std::uint32_t>(cz >> 1);
        const std::uint32_t blockIdx = bx | (by << 6) | (bz << 12);
        const std::uint64_t key =
            (static_cast<std::uint64_t>(blockIdx) << 16) | e.mat;

        std::size_t h =
            static_cast<std::size_t>((key * 0x9E3779B97F4A7C15ull) >> 54) &
            (kHashSize - 1);
        while (keys[h] != 0 && keys[h] != key) h = (h + 1) & (kHashSize - 1);

        const int ox = cx * kSubDim;
        const int oy = cy * kSubDim;
        const int oz = cz * kSubDim;
        if (keys[h] == 0) {
            if (accCount >= cap) continue;
            keys[h] = key;
            slotAt[h] = static_cast<std::uint16_t>(accCount);
            BlockAcc& a = accs[accCount++];
            a.key = key;
            a.mat = e.mat;
            a.atoms = e.atoms;
            a.sumX = ox * e.atoms + e.sumX;
            a.sumY = oy * e.atoms + e.sumY;
            a.sumZ = oz * e.atoms + e.sumZ;
            a.loX = static_cast<std::uint16_t>(ox + e.loX);
            a.loY = static_cast<std::uint16_t>(oy + e.loY);
            a.loZ = static_cast<std::uint16_t>(oz + e.loZ);
            a.hiX = static_cast<std::uint16_t>(ox + e.hiX);
            a.hiY = static_cast<std::uint16_t>(oy + e.hiY);
            a.hiZ = static_cast<std::uint16_t>(oz + e.hiZ);
        } else {
            BlockAcc& a = accs[slotAt[h]];
            a.atoms += e.atoms;
            a.sumX += ox * e.atoms + e.sumX;
            a.sumY += oy * e.atoms + e.sumY;
            a.sumZ += oz * e.atoms + e.sumZ;
            a.loX = std::min<std::uint16_t>(
                a.loX, static_cast<std::uint16_t>(ox + e.loX));
            a.loY = std::min<std::uint16_t>(
                a.loY, static_cast<std::uint16_t>(oy + e.loY));
            a.loZ = std::min<std::uint16_t>(
                a.loZ, static_cast<std::uint16_t>(oz + e.loZ));
            a.hiX = std::max<std::uint16_t>(
                a.hiX, static_cast<std::uint16_t>(ox + e.hiX));
            a.hiY = std::max<std::uint16_t>(
                a.hiY, static_cast<std::uint16_t>(oy + e.hiY));
            a.hiZ = std::max<std::uint16_t>(
                a.hiZ, static_cast<std::uint16_t>(oz + e.hiZ));
        }
    }

    for (std::size_t i = 0; i < accCount; ++i) {
        const BlockAcc& a = accs[i];
        out.push_back(make_cluster_light(
            a.mat, a.atoms, a.sumX, a.sumY, a.sumZ, a.loX, a.loY, a.loZ,
            a.hiX, a.hiY, a.hiZ, static_cast<std::uint32_t>(a.key >> 16)));
    }
}

} // namespace giga::game
