#include "game/floor_catalog.h"

#include "game/floors/blame/blame.h"     // register_blame_floor — the folder claims its number
#include "game/floors/khrushi/khrushi.h" // register_khrushi_floor — the folder claims its number
#include "game/floors/padic/padic.h"     // register_padic_floor — the folder claims its number

namespace giga::game {

bool FloorCatalog::claim(int number, const FloorDef& def) {
    const int slot = slot_of(number);
    if (slot < 0 || hasClaim_[slot]) {
        ++conflicts_;
        if (firstConflict_ == kNoConflict) firstConflict_ = number;
        return false;
    }
    claims_[slot] = def;
    hasClaim_[slot] = true;
    ++claimCount_;
    return true;
}

const FloorDef* FloorCatalog::claimed(int number) const {
    const int slot = slot_of(number);
    return (slot >= 0 && hasClaim_[slot]) ? &claims_[slot] : nullptr;
}

bool build_default_floor_catalog(FloorCatalog& cat) {
    bool ok = true;

    // Каждая папка модуля заявляет свой номер; других этажей нет.
    ok &= register_padic_floor(cat);
    ok &= register_blame_floor(cat);
    ok &= register_khrushi_floor(cat);

    return ok;
}

int start_floor_number() { return kKhrushiFloorNumber; }

} // namespace giga::game
