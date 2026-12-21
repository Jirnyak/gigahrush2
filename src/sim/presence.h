#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "sim/cell_bins.h"
#include "world/types.h"

namespace giga {

enum class PresenceLevel : std::uint8_t {
    // d ≤ 64 м — где только НАЧИНАЕТСЯ дымка
    kFull = 0,
    // d ≤ 128 м — предел однозначной дальности на торе (tCap)
    kVisible = 1,
};

enum class PresenceClass : std::uint8_t {
    // не считать вовсе; дайджест мира обязан совпасть бит-в-бит
    kFreeze = 0,
    // считать грубее; выход обязан не входить в дайджест вовсе
    kCoarsen = 1,
};

inline constexpr float kPresenceFullRadius = kWorldExtent * kFogStartFrac;
inline constexpr float kPresenceVisibleRadius = kWorldExtent * kFogEndFrac;
static_assert(kPresenceFullRadius == 64.0f, "полный пузырь = старт дымки");
static_assert(kPresenceVisibleRadius == 128.0f, "видный пузырь = tCap марша");

inline constexpr std::uint32_t kMaxPresenceCenters = 8;

void presence_set_centers(const vec3* centers, std::uint32_t n);
std::uint32_t presence_center_count();

using PresenceId = std::uint32_t;
inline constexpr PresenceId kInvalidPresenceId = 0xFFFFFFFFu;

inline constexpr std::uint32_t kMaxPresenceConsumers = 16;

struct PresenceRegistration {
    // ПОИМЁННО: попадёт в печать белого списка
    const char* name = nullptr;
    PresenceLevel level = PresenceLevel::kFull;
    PresenceClass cls = PresenceClass::kFreeze;
    float budget_ms = 0.0f;
    // ЗАМЕР, не оценка — ноль ОТКАЗЫВАЕТ
    float cost_per_item_us = 0.0f;
    // откуда замер: документ, строка, сцена
    const char* cost_source = nullptr;
};

PresenceId presence_register(const PresenceRegistration& reg);

std::uint32_t presence_budget_n(PresenceId id);

// Радиус потребителя = радиус его уровня. Отдельная дверь, чтобы потребитель
// (например отбор ламп в таблицу) мог взять ТОЛЬКО радиус, не трогая счёт.
float presence_radius(PresenceId id);

std::uint32_t presence_query(PresenceId id, const CellBins& bins,
                             const Registry& reg, CellBins::Near* out,
                             std::uint32_t outCap);

}
