#pragma once

#include <cstdint>

#include "world/level_stack.h"

namespace giga::game {

// Dense handle indexing residency tables directly without a divide.
using ModuleId = std::uint16_t;
inline constexpr ModuleId kInvalidModule = 0xFFFFu;

inline constexpr int kMinFloor = -127;
inline constexpr int kMaxFloor = 127;
inline constexpr int kFloorSlots = kMaxFloor - kMinFloor + 1; // 255

inline constexpr int kMaxModules = 256;

class FloorRegistry {
public:
    static constexpr int kNoFloor = 0x7fffffff;

    FloorRegistry();

    void assign(int number, ModuleId module);

    void clear_number(int number);

    ModuleId module_at(int number) const;

    int number_of(ModuleId module) const;

    void set_resident(ModuleId module, LayerId layer);

    void evict(ModuleId module);

    LayerId layer_of(ModuleId module) const;

    ModuleId module_on_layer(LayerId layer) const;

    bool resident(ModuleId module) const {
        return layer_of(module) != kInvalidLayer;
    }

    LayerId layer_at(int number) const;

    bool loaded(int number) const { return layer_at(number) != kInvalidLayer; }

    std::uint32_t invalid_assigns() const { return invalidAssigns_; }
    std::uint32_t layer_collisions() const { return layerCollisions_; }

    static bool valid_number(int number) {
        return number >= kMinFloor && number <= kMaxFloor;
    }
    static bool valid_module(ModuleId m) {
        return m != kInvalidModule && static_cast<int>(m) < kMaxModules;
    }

private:
    static int slot_of(int number) {
        return valid_number(number) ? number - kMinFloor : -1;
    }

    ModuleId numberToModule_[kFloorSlots];
    int moduleToNumber_[kMaxModules];
    LayerId moduleToLayer_[kMaxModules];
    std::uint32_t invalidAssigns_ = 0;
    std::uint32_t layerCollisions_ = 0;
};

int next_labelled_floor(const FloorRegistry& reg, int from, int dir);

} // namespace giga::game
