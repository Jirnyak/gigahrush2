#include "game/floor_catalog.h"

#include "game/floor_kind.h"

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

    for (const FloorClaimRow& r : kFloorClaims)
        ok &= cat.claim(r.number, {kFloorKindNames[static_cast<std::size_t>(r.kind)], r.kind});

    return ok;
}

int start_floor_number() { return kStartFloorNumber; }

} // namespace giga::game
