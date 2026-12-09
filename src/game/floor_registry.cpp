#include "game/floor_registry.h"

#include <cstdio>

namespace giga::game {

FloorRegistry::FloorRegistry() {
    for (int i = 0; i < kFloorSlots; ++i) numberToModule_[i] = kInvalidModule;
    for (int m = 0; m < kMaxModules; ++m) {
        moduleToNumber_[m] = kNoFloor;
        moduleToLayer_[m] = kInvalidLayer;
    }
}

void FloorRegistry::assign(int number, ModuleId module) {
    int slot = slot_of(number);
    if (slot < 0 || !valid_module(module)) {
        ++invalidAssigns_;
        return;
    }

    ModuleId prevModule = numberToModule_[slot];
    if (valid_module(prevModule)) moduleToNumber_[prevModule] = kNoFloor;

    int prevNumber = moduleToNumber_[module];
    int prevSlot = slot_of(prevNumber);
    if (prevSlot >= 0) numberToModule_[prevSlot] = kInvalidModule;

    numberToModule_[slot] = module;
    moduleToNumber_[module] = number;
}

void FloorRegistry::clear_number(int number) {
    int slot = slot_of(number);
    if (slot < 0) return;
    ModuleId m = numberToModule_[slot];
    if (valid_module(m)) moduleToNumber_[m] = kNoFloor;
    numberToModule_[slot] = kInvalidModule;
}

ModuleId FloorRegistry::module_at(int number) const {
    int slot = slot_of(number);
    return slot < 0 ? kInvalidModule : numberToModule_[slot];
}

int FloorRegistry::number_of(ModuleId module) const {
    return valid_module(module) ? moduleToNumber_[module] : kNoFloor;
}

void FloorRegistry::set_resident(ModuleId module, LayerId layer) {
    if (!valid_module(module)) {
        ++invalidAssigns_;
        return;
    }
    if (layer != kInvalidLayer) {
        for (int m = 0; m < kMaxModules; ++m) {
            if (static_cast<ModuleId>(m) != module && moduleToLayer_[m] == layer) {
                ++layerCollisions_;
                std::fprintf(stderr,
                             "[floor_registry] WARN layer %u reassigned from module %d to %u\n",
                             layer, m, static_cast<std::uint32_t>(module));
                moduleToLayer_[m] = kInvalidLayer;
            }
        }
    }
    moduleToLayer_[module] = layer;
}

void FloorRegistry::evict(ModuleId module) {
    if (!valid_module(module)) return;
    moduleToLayer_[module] = kInvalidLayer;
}

LayerId FloorRegistry::layer_of(ModuleId module) const {
    return valid_module(module) ? moduleToLayer_[module] : kInvalidLayer;
}

ModuleId FloorRegistry::module_on_layer(LayerId layer) const {
    if (layer == kInvalidLayer) return kInvalidModule;
    for (int m = 0; m < kMaxModules; ++m)
        if (moduleToLayer_[m] == layer) return static_cast<ModuleId>(m);
    return kInvalidModule;
}

LayerId FloorRegistry::layer_at(int number) const {
    ModuleId m = module_at(number);
    if (m == kInvalidModule) return kInvalidLayer;
    return layer_of(m);
}

int next_labelled_floor(const FloorRegistry& reg, int from, int dir) {
    if (dir == 0) return from;
    const std::int64_t step = dir > 0 ? 1 : -1;
    int best = from;
    std::int64_t bestGap = 0;
    for (int f = kMinFloor; f <= kMaxFloor; ++f) {
        if (reg.module_at(f) == kInvalidModule) continue;
        const std::int64_t gap =
            (static_cast<std::int64_t>(f) - static_cast<std::int64_t>(from)) * step;
        if (gap <= 0) continue;
        if (bestGap == 0 || gap < bestGap) { bestGap = gap; best = f; }
    }
    return best;
}

} // namespace giga::game
