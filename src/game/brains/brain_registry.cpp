#include "game/brains/brain_registry.h"

#include <cstring>

namespace giga::game {

namespace {

struct BrainRegistryStore {
    BrainModuleDesc entries[kMaxBrainModules]{};
    std::size_t count = 0;
};

BrainRegistryStore& registry_store() {
    static BrainRegistryStore store;
    return store;
}

} // namespace

bool brain_register(const BrainModuleDesc& desc) {
    if (desc.id == nullptr || desc.id[0] == '\0') return false;
    BrainRegistryStore& s = registry_store();
    for (std::size_t i = 0; i < s.count; ++i) {
        if (std::strcmp(s.entries[i].id, desc.id) == 0) {
            s.entries[i] = desc;
            return true;
        }
    }
    if (s.count >= kMaxBrainModules) return false;
    s.entries[s.count++] = desc;
    return true;
}

const BrainModuleDesc* brain_find(const char* id) {
    if (id == nullptr || id[0] == '\0') return nullptr;
    const BrainRegistryStore& s = registry_store();
    for (std::size_t i = 0; i < s.count; ++i) {
        if (std::strcmp(s.entries[i].id, id) == 0) return &s.entries[i];
    }
    return nullptr;
}

} // namespace giga::game
