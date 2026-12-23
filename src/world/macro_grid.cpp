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

AtomOwners::Cell& AtomOwners::cell_make(std::size_t ci) {
    if (of_.empty()) of_.assign(kMacroCells, kNone);
    std::uint32_t& at = of_[ci];
    if (at == kNone) {
        if (freeCell_ != kNone) {
            at = freeCell_;
            freeCell_ = cells_[at].head;
            cells_[at] = Cell{};
        } else {
            at = static_cast<std::uint32_t>(cells_.size());
            cells_.emplace_back();
        }
    }
    return cells_[at];
}

void AtomOwners::cell_free(std::size_t ci) {
    cells_[of_[ci]].head = freeCell_;
    freeCell_ = of_[ci];
    of_[ci] = kNone;
}

std::uint32_t AtomOwners::put(std::size_t ci, const SubMask& bits, std::uint32_t id,
                              std::uint8_t part, std::uint8_t solid, std::uint32_t mate) {
    Cell& c = cell_make(ci);
    std::uint32_t r = freeRow_;
    if (r != kNone) {
        freeRow_ = rows_[r].next;
    } else {
        r = static_cast<std::uint32_t>(rows_.size());
        rows_.emplace_back();
    }
    rows_[r] = AtomOwner{bits, id, c.head, mate, static_cast<std::uint32_t>(ci), part, solid};
    c.head = r;
    (solid != 0 ? c.solid : c.strike).merge(bits);
    if (solid != 0) {
        ++c.solids;
        solidAtoms_ += static_cast<std::uint64_t>(bits.count());
    }
    return r;
}

void AtomOwners::drop(std::uint32_t head, std::uint32_t id,
                      std::vector<std::uint32_t>* cells) {
    // Голова переживает свою сетку («новая игра»): на новой она за краем либо у чужой записи
    if (head >= rows_.size() || rows_[head].id != id) return;
    // У сорванной вещи цепочек две: твёрдая ждёт снятия, свободная уже мишень — снимается только род головы
    const std::uint8_t solid = rows_[head].solid;
    for (std::uint32_t r = head; r != kNone; r = rows_[r].mate) {
        if (rows_[r].id != id) continue;
        const std::uint32_t ci = rows_[r].cell;
        if (cells != nullptr) cells->push_back(ci);
        Cell& c = cells_[of_[ci]];
        SubMask& mask = solid != 0 ? c.solid : c.strike;
        mask.clear_all();
        std::uint32_t* link = &c.head;
        while (*link != kNone) {
            const std::uint32_t at = *link;
            AtomOwner& o = rows_[at];
            if (o.id != id || o.solid != solid) {
                if (o.solid == solid) mask.merge(o.bits);
                link = &o.next;
                continue;
            }
            if (solid != 0) {
                --c.solids;
                solidAtoms_ -= static_cast<std::uint64_t>(o.bits.count());
            }
            *link = o.next;
            // mate снятой записи цел до put: по нему обход идёт дальше
            o.id = kNone;
            o.next = freeRow_;
            freeRow_ = at;
        }
        if (c.head == kNone) cell_free(ci);
    }
}

void AtomOwners::assign(std::size_t ci, const SubMask* bits) {
    if (bits == nullptr && cell_at(ci) == nullptr) return;
    Cell& c = cell_make(ci);
    c.solid = bits != nullptr ? *bits : SubMask{};
    c.solids = bits != nullptr ? 1u : 0u;
    if (bits == nullptr && c.head == kNone) cell_free(ci);
}

}
