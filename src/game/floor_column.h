#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "core/row_law.h"
#include "game/floor_kind.h"
#include "game/floor_registry.h"
#include "game/npc_pool.h"

namespace giga::game {

struct FloorRow {
    FloorKind kind = FloorKind::Count;
    std::uint8_t tier = 0;
    std::uint16_t pad = 0;
    std::uint32_t seed = 0;
    NpcHandle candidate = kInvalidHandle;
    std::uint32_t mobs = 0;
    std::uint32_t value = 0;
};

struct FloorColumn {
    FloorRow rows[kFloorSlots] = {};
    std::int16_t numbers[kFloorSlots] = {};
    std::int16_t pad = 0;
    std::uint32_t count = 0;

    FloorRow* at(int number) {
        if (!FloorRegistry::valid_number(number)) return nullptr;
        FloorRow& r = rows[number - kMinFloor];
        return r.kind != FloorKind::Count ? &r : nullptr;
    }
    const FloorRow* at(int number) const {
        if (!FloorRegistry::valid_number(number)) return nullptr;
        const FloorRow& r = rows[number - kMinFloor];
        return r.kind != FloorKind::Count ? &r : nullptr;
    }
    std::uint32_t seed_of(int number) const {
        const FloorRow* r = at(number);
        return r != nullptr ? r->seed : 0u;
    }
};

struct FloorDeltas {
    std::vector<std::uint8_t> bytes[kFloorSlots];
    std::uint32_t stamp[kFloorSlots] = {};

    const std::vector<std::uint8_t>* at(int number) const {
        if (!FloorRegistry::valid_number(number)) return nullptr;
        const std::vector<std::uint8_t>& b = bytes[number - kMinFloor];
        return b.empty() ? nullptr : &b;
    }
    void put(int number, std::vector<std::uint8_t>&& b) {
        if (!FloorRegistry::valid_number(number)) return;
        bytes[number - kMinFloor] = std::move(b);
        ++stamp[number - kMinFloor];
    }
    void clear() {
        for (std::vector<std::uint8_t>& b : bytes) b = {};
        for (std::uint32_t& s : stamp) ++s;
    }
};

} // namespace giga::game

GIGA_ROW(giga::game::FloorRow);
