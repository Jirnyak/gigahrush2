#include "game/floor_catalog.h"

#include "game/floors/blame/blame.h"     // kBlameFloorNumber — номер, который папка заявляет
#include "game/floors/khrushi/khrushi.h" // kKhrushiFloorNumber
#include "game/floors/padic/padic.h"     // kPadicFloorNumber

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

    // Каждая папка модуля заявляет свой номер; других этажей нет. Заявку
    // делает шов по константе манифеста: каталога в окне модуля нет
    // (game/floor_window.h), и модуль чужих номеров не видит.
    ok &= cat.claim(kPadicFloorNumber, {"padic", FloorKind::Padic});
    ok &= cat.claim(kBlameFloorNumber, {"blame", FloorKind::Blame});
    ok &= cat.claim(kKhrushiFloorNumber, {"khrushi", FloorKind::Khrushi});

    return ok;
}

int start_floor_number() { return kKhrushiFloorNumber; }

} // namespace giga::game
