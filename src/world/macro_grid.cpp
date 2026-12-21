#include "world/macro_grid.h"

namespace giga {

MacroGrid::MacroGrid()
    : types_(kMacroCells, kCellAir), masks_(kMacroCells) {}

void MacroGrid::clear_cell(int x, int y, int z) {
    int wx = wrap_macro(x), wy = wrap_macro(y), wz = wrap_macro(z);
    std::size_t i = macro_index(wx, wy, wz);
    types_[i] = kCellAir;
    masks_[i].clear_all();
}

void AtomPages::add(std::size_t ci, int bit) {
    if (of_.empty()) of_.assign(kMacroCells, kNone);
    std::uint32_t p = of_[ci];
    if (p == kNone) {
        if (!free_.empty()) {
            p = free_.back();
            free_.pop_back();
            pages_[p] = Page{};
        } else {
            p = static_cast<std::uint32_t>(pages_.size());
            pages_.emplace_back();
        }
        of_[ci] = p;
    }
    Page& pg = pages_[p];
    if (pg.count[bit] == 0) {
        pg.bits.set(bit);
        ++pg.live;
    }
    if (pg.count[bit] < 0xFFu) ++pg.count[bit];
}

void AtomPages::assign(std::size_t ci, const SubMask* bits) {
    if (!of_.empty() && of_[ci] != kNone) {
        free_.push_back(of_[ci]);
        of_[ci] = kNone;
    }
    if (bits == nullptr) return;
    for (int bit = 0; bit < kSubVoxels; ++bit)
        if (bits->test(bit)) add(ci, bit);
}

void AtomPages::remove(std::size_t ci, int bit) {
    if (of_.empty() || of_[ci] == kNone) return;
    const std::uint32_t p = of_[ci];
    Page& pg = pages_[p];
    if (pg.count[bit] == 0 || --pg.count[bit] != 0) return;
    pg.bits.clear(bit);
    if (--pg.live != 0) return;
    of_[ci] = kNone;
    free_.push_back(p);
}

} // namespace giga
