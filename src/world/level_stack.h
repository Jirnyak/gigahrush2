#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "world/world.h"

namespace giga {

using LayerId = std::uint32_t;
inline constexpr LayerId kInvalidLayer = 0xFFFFFFFFu;

class LevelStack {
public:
    // Create a fresh empty layer, returning its W index.
    LayerId push_layer() {
        layers_.push_back(std::make_unique<World>());
        return static_cast<LayerId>(layers_.size() - 1);
    }

    std::size_t size() const { return layers_.size(); }
    bool valid(LayerId w) const { return w < layers_.size(); }

    World& layer(LayerId w) { return *layers_[w]; }
    const World& layer(LayerId w) const { return *layers_[w]; }

    // `w < size()` не лишнее: above(kInvalidLayer) = 0xFFFFFFFF+1 = 0 завернул бы W в слой 0
    LayerId above(LayerId w) const {
        return (w < layers_.size() && w + 1 < layers_.size()) ? w + 1
                                                             : kInvalidLayer;
    }
    LayerId below(LayerId w) const {
        return (w > 0 && w < layers_.size()) ? w - 1 : kInvalidLayer;
    }

private:
    std::vector<std::unique_ptr<World>> layers_;
};

} // namespace giga
