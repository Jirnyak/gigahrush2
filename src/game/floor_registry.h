#pragma once

#include <cstdint>

#include "world/level_stack.h"

namespace giga::game {

// Stable identity of a loaded module. A small dense handle: the id indexes the
// residency tables directly, so a lookup masks/indexes without a divide.
using ModuleId = std::uint16_t;
inline constexpr ModuleId kInvalidModule = 0xFFFFu;

inline constexpr int kMinFloor = -127;
inline constexpr int kMaxFloor = 127;
inline constexpr int kFloorSlots = kMaxFloor - kMinFloor + 1; // 255

inline constexpr int kMaxModules = 256;

class FloorRegistry {
public:
    // Sentinel returned by number_of() when a module carries no floor number.
    static constexpr int kNoFloor = 0x7fffffff;

    FloorRegistry();

    void assign(int number, ModuleId module);

    // Floor `number` maps to nothing (its module, if any, keeps its residency but
    // loses this label). No-op if unassigned / out of range.
    void clear_number(int number);

    // The module currently labelled `number`, or kInvalidModule.
    ModuleId module_at(int number) const;

    // The number currently labelling `module`, or kNoFloor if none / out of range.
    int number_of(ModuleId module) const;

    // Record that `module`'s World is resident in LevelStack slot `layer`.
    void set_resident(ModuleId module, LayerId layer);

    void evict(ModuleId module);

    // The resident layer backing `module`, or kInvalidLayer if not resident.
    LayerId layer_of(ModuleId module) const;

    bool resident(ModuleId module) const {
        return layer_of(module) != kInvalidLayer;
    }

    LayerId layer_at(int number) const;

    // True when floor `number` is both assigned and resident in the stack.
    bool loaded(int number) const { return layer_at(number) != kInvalidLayer; }

    static bool valid_number(int number) {
        return number >= kMinFloor && number <= kMaxFloor;
    }
    static bool valid_module(ModuleId m) {
        return m != kInvalidModule && static_cast<int>(m) < kMaxModules;
    }

private:
    // number -> dense array index in [0, kFloorSlots), or -1 if out of range.
    static int slot_of(int number) {
        return valid_number(number) ? number - kMinFloor : -1;
    }

    ModuleId numberToModule_[kFloorSlots]; // floor label -> module
    int moduleToNumber_[kMaxModules];      // module -> floor label (kNoFloor if none)
    LayerId moduleToLayer_[kMaxModules];   // module -> resident slot (kInvalidLayer)
};

int next_labelled_floor(const FloorRegistry& reg, int from, int dir);

} // namespace giga::game
