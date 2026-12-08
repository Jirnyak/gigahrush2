#include "world/macro_grid.h"

namespace giga {

MacroGrid::MacroGrid()
    : types_(kMacroCells, kCellAir), masks_(kMacroCells) {}

void MacroGrid::fill_cell(int x, int y, int z, CellType t) {
    int wx = wrap_macro(x), wy = wrap_macro(y), wz = wrap_macro(z);
    std::size_t i = macro_index(wx, wy, wz);
    types_[i] = t;
    masks_[i].set_all();
}

void MacroGrid::clear_cell(int x, int y, int z) {
    int wx = wrap_macro(x), wy = wrap_macro(y), wz = wrap_macro(z);
    std::size_t i = macro_index(wx, wy, wz);
    types_[i] = kCellAir;
    masks_[i].clear_all();
}

void MacroGrid::pin_add(std::size_t ci, int bit) {
    if (pinOf_.empty()) pinOf_.assign(kMacroCells, kNoPin);
    std::uint32_t p = pinOf_[ci];
    if (p == kNoPin) {
        if (!pinFree_.empty()) {
            p = pinFree_.back();
            pinFree_.pop_back();
            pins_[p] = PinPage{};
        } else {
            p = static_cast<std::uint32_t>(pins_.size());
            pins_.emplace_back();
        }
        pinOf_[ci] = p;
    }
    PinPage& pg = pins_[p];
    if (pg.count[bit] == 0) {
        pg.bits.set(bit);
        ++pg.live;
    }
    if (pg.count[bit] < 0xFFu) ++pg.count[bit];
}

void MacroGrid::pin_remove(std::size_t ci, int bit) {
    if (pinOf_.empty() || pinOf_[ci] == kNoPin) return;
    const std::uint32_t p = pinOf_[ci];
    PinPage& pg = pins_[p];
    if (pg.count[bit] == 0 || --pg.count[bit] != 0) return;
    pg.bits.clear(bit);
    if (--pg.live != 0) return;
    pinOf_[ci] = kNoPin;
    pinFree_.push_back(p);
}

} // namespace giga
