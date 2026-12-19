#pragma once

#include "game/floor_registry.h"
#include "game/floor_spec.h"

namespace giga::game {

struct FloorDef {
    const char* name = "";
    FloorKind kind = FloorKind::Count;
};

class FloorCatalog {
public:
    static constexpr int kMaxClaims = kFloorSlots;

    const FloorDef* claimed(int number) const;

    int conflicts() const { return conflicts_; }
    static constexpr int kNoConflict = 0x7fffffff;
    int first_conflict() const { return firstConflict_; }

    int claim_count() const { return claimCount_; }

private:
    friend bool build_default_floor_catalog(FloorCatalog& cat);
    bool claim(int number, const FloorDef& def);

    static int slot_of(int number) {
        return FloorRegistry::valid_number(number) ? number - kMinFloor : -1;
    }

    FloorDef claims_[kFloorSlots] = {};
    bool hasClaim_[kFloorSlots] = {};
    int claimCount_ = 0;
    int conflicts_ = 0;
    int firstConflict_ = kNoConflict;
};

bool build_default_floor_catalog(FloorCatalog& cat);

int start_floor_number();

} // namespace giga::game
