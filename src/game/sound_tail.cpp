#include "game/sound_tail.h"

#include <bit>
#include <cstdint>
#include <vector>

#include "world/material_props.h"
#include "world/subfield.h"
#include "world/types.h"

namespace giga::game {

namespace {

constexpr std::uint64_t kX0 = 0x0101010101010101ull;
constexpr std::uint64_t kX7 = 0x8080808080808080ull;
constexpr std::uint64_t kY0 = 0x00000000000000FFull;
constexpr std::uint64_t kY7 = 0xFF00000000000000ull;
static_assert(kSubDim == 8 && kSubMaskWords == 8,
              "слово маски — слой z из 8×8 атомов: сдвиги граней выведены под 8³");

struct Tally {
    std::uint32_t air = 0;
    std::uint32_t faces = 0;
    std::uint32_t open = 0;
    double absorb = 0.0;
};

inline float alpha_of(CellType c) noexcept {
    return c < kMatCount ? kMatAbsorb[c] : 0.0f;
}

void add_faces(Tally& t, std::uint64_t face, int word, int offset,
               const CellType* page, CellType base) noexcept {
    if (face == 0ull) return;
    t.faces += static_cast<std::uint32_t>(std::popcount(face));
    if (page == nullptr) {
        t.absorb += static_cast<double>(alpha_of(base)) * std::popcount(face);
        return;
    }
    while (face != 0ull) {
        const int b = std::countr_zero(face);
        face &= face - 1ull;
        t.absorb += alpha_of(page[word * 64 + b + offset]);
    }
}

void add_open(Tally& t, std::uint64_t face) noexcept {
    t.open += static_cast<std::uint32_t>(std::popcount(face));
}

}

void bake_node_acoustics(const MacroGrid& grid, const SubField<CellType>* subMat,
                         const std::uint16_t* cellNode, std::size_t nodeCount,
                         NodeAcoustics& out) {
    out.airM3.assign(nodeCount, 0.0f);
    out.wallM2.assign(nodeCount, 0.0f);
    out.wallAbsorbM2.assign(nodeCount, 0.0f);
    out.openM2.assign(nodeCount, 0.0f);
    if (cellNode == nullptr || nodeCount == 0u) return;
    std::vector<Tally> tally(nodeCount);
    const std::vector<SubMask>& masks = grid.masks();
    const std::vector<CellType>& types = grid.types();
    for (int z = 0; z < kMacroDim; ++z) {
        for (int y = 0; y < kMacroDim; ++y) {
            for (int x = 0; x < kMacroDim; ++x) {
                const std::size_t ci = macro_index(x, y, z);
                const std::uint16_t nid = cellNode[ci];
                if (nid >= nodeCount) continue;
                Tally& t = tally[nid];
                const SubMask& m = masks[ci];
                const CellType* page = subMat != nullptr ? subMat->page(ci) : nullptr;
                const CellType base = types[ci];
                std::uint64_t air[kSubMaskWords];
                std::uint32_t airN = 0;
                for (std::size_t w = 0; w < kSubMaskWords; ++w) {
                    air[w] = ~m.words[w];
                    airN += static_cast<std::uint32_t>(std::popcount(air[w]));
                }
                t.air += airN;
                if (airN == 0u) continue;
                for (int w = 0; w < static_cast<int>(kSubMaskWords) && airN != static_cast<std::uint32_t>(kSubVoxels); ++w) {
                    const std::uint64_t s = m.words[w];
                    add_faces(t, air[w] & (s >> 1) & ~kX7, w, 1, page, base);
                    add_faces(t, air[w] & (s << 1) & ~kX0, w, -1, page, base);
                    add_faces(t, air[w] & (s >> 8), w, 8, page, base);
                    add_faces(t, air[w] & (s << 8), w, -8, page, base);
                    if (w < 7) add_faces(t, air[w] & m.words[w + 1], w, 64, page, base);
                    if (w > 0) add_faces(t, air[w] & m.words[w - 1], w, -64, page, base);
                }
                const int nx[6] = {x + 1, x - 1, x, x, x, x};
                const int ny[6] = {y, y, y + 1, y - 1, y, y};
                const int nz[6] = {z, z, z, z, z + 1, z - 1};
                for (int d = 0; d < 6; ++d) {
                    const std::size_t n =
                        macro_index(wrap_macro(nx[d]), wrap_macro(ny[d]), wrap_macro(nz[d]));
                    const SubMask& nm = masks[n];
                    const bool other = cellNode[n] >= nodeCount;
                    if (!other && nm.empty()) continue;
                    const CellType* npage =
                        subMat != nullptr ? subMat->page(n) : nullptr;
                    const CellType nbase = types[n];
                    if (d == 4) {
                        add_faces(t, air[7] & nm.words[0], 7, -448, npage, nbase);
                        if (other) add_open(t, air[7] & ~nm.words[0]);
                        continue;
                    }
                    if (d == 5) {
                        add_faces(t, air[0] & nm.words[7], 0, 448, npage, nbase);
                        if (other) add_open(t, air[0] & ~nm.words[7]);
                        continue;
                    }
                    for (int w = 0; w < static_cast<int>(kSubMaskWords); ++w) {
                        const std::uint64_t ns = nm.words[w];
                        const std::uint64_t no = ~ns;
                        std::uint64_t solid = 0ull, open = 0ull;
                        int offset = 0;
                        switch (d) {
                        case 0:
                            solid = air[w] & kX7 & ((ns & kX0) << 7);
                            open = air[w] & kX7 & ((no & kX0) << 7);
                            offset = -7;
                            break;
                        case 1:
                            solid = air[w] & kX0 & ((ns & kX7) >> 7);
                            open = air[w] & kX0 & ((no & kX7) >> 7);
                            offset = 7;
                            break;
                        case 2:
                            solid = air[w] & kY7 & ((ns & kY0) << 56);
                            open = air[w] & kY7 & ((no & kY0) << 56);
                            offset = -56;
                            break;
                        default:
                            solid = air[w] & kY0 & ((ns & kY7) >> 56);
                            open = air[w] & kY0 & ((no & kY7) >> 56);
                            offset = 56;
                            break;
                        }
                        add_faces(t, solid, w, offset, npage, nbase);
                        if (other) add_open(t, open);
                    }
                }
            }
        }
    }
    const float v = kVoxelSize;
    for (std::size_t i = 0; i < nodeCount; ++i) {
        const Tally& t = tally[i];
        out.airM3[i] = static_cast<float>(t.air) * v * v * v;
        out.wallM2[i] = static_cast<float>(t.faces) * v * v;
        out.wallAbsorbM2[i] = static_cast<float>(t.absorb) * v * v;
        out.openM2[i] = static_cast<float>(t.open) * v * v;
    }
}

}
