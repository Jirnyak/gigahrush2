#pragma once
#include "world/field.h"
#include "world/gravity.h"
#include "world/mask.h"
#include "world/macro_grid.h"
#include "world/subfield.h"

namespace giga {

class World {
public:
    MacroGrid& grid() { return grid_; }
    const MacroGrid& grid() const { return grid_; }

    FieldRegistry& fields() { return fields_; }
    const FieldRegistry& fields() const { return fields_; }

    SubFieldRegistry& subfields() { return subfields_; }
    const SubFieldRegistry& subfields() const { return subfields_; }

    GravityField& gravity() { return gravity_; }
    const GravityField& gravity() const { return gravity_; }

    FloorMasks& masks() { return masks_; }
    const FloorMasks& masks() const { return masks_; }

private:
    MacroGrid grid_;
    FieldRegistry fields_;
    SubFieldRegistry subfields_;
    GravityField gravity_;
    FloorMasks masks_;
};

} // namespace giga
