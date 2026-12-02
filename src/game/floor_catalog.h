#pragma once

#include "game/floor_registry.h"
#include "game/floor_spec.h"

namespace giga::game {

// One floor definition: what a resolved number builds. POD row, static strings.
struct FloorDef {
    const char* name = "";                   // module label (HUD / console / debug)
    FloorKind kind = FloorKind::Count; // модуль заявки; Count — «не задан»
};

class FloorCatalog {
public:
    static constexpr int kMaxClaims = kFloorSlots; // one per number, by invariant

    bool claim(int number, const FloorDef& def);

    // The claim on `number`, or nullptr: an unclaimed number has NO floor.
    const FloorDef* claimed(int number) const;

    // How many claim() calls were refused for a number already taken. A healthy
    // catalog has 0; the test suite pins that on the default game catalog.
    int conflicts() const { return conflicts_; }
    // The first refused number (kNoConflict when conflicts() == 0), so the red
    // test names the collision instead of just counting it.
    static constexpr int kNoConflict = 0x7fffffff;
    int first_conflict() const { return firstConflict_; }

    int claim_count() const { return claimCount_; }

private:
    // Dense over the label range, like FloorRegistry: number -> claim slot.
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
