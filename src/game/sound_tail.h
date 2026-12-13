#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "world/macro_grid.h"

namespace giga {
template <class T> class SubField;
}

namespace giga::game {

struct NodeAcoustics {
    std::vector<float> airM3;
    std::vector<float> wallM2;
    std::vector<float> wallAbsorbM2;
    std::vector<float> openM2;

    std::size_t bytes() const noexcept {
        return (airM3.capacity() + wallM2.capacity() + wallAbsorbM2.capacity() +
                openM2.capacity()) *
               sizeof(float);
    }
};

void bake_node_acoustics(const MacroGrid& grid, const SubField<CellType>* subMat,
                         const std::uint16_t* cellNode, std::size_t nodeCount,
                         NodeAcoustics& out);

}
