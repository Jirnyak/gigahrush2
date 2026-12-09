#include "game/floor_catalog.h"

#include "game/floor_kind.h"

namespace giga::game {

static_assert(sizeof(FloorClaimRow) == 8, "FloorClaimRow ABI: 8 bytes");
static_assert(kFloorClaims.size() == kFloorClaimCount,
              "kFloorClaims size must match kFloorClaimCount");
static_assert(kFloorRideMs.size() == kFloorClaimCount,
              "kFloorRideMs size must match kFloorClaimCount");

bool FloorCatalog::claim(int number, const FloorDef& def) {
    const int slot = slot_of(number);
    const bool validKind =
        static_cast<std::size_t>(def.kind) < kFloorKindCount;
    if (slot < 0 || hasClaim_[slot] || !validKind || def.name == nullptr) {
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
