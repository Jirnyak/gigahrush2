#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "sim/cell_bins.h"
#include "world/types.h"

namespace giga {

enum class PresenceLevel : std::uint8_t {
    kFull = 0,    // d ≤ 64 м — где только НАЧИНАЕТСЯ дымка
    kVisible = 1, // d ≤ 128 м — предел однозначной дальности на торе (tCap)
};

enum class PresenceClass : std::uint8_t {
    kFreeze = 0,  // не считать вовсе; дайджест мира обязан совпасть бит-в-бит
    kCoarsen = 1, // считать грубее; выход обязан не входить в дайджест вовсе
};

inline constexpr float kPresenceFullRadius = kWorldExtent * kFogStartFrac;
inline constexpr float kPresenceVisibleRadius = kWorldExtent * kFogEndFrac;
static_assert(kPresenceFullRadius == 64.0f, "полный пузырь = старт дымки");
static_assert(kPresenceVisibleRadius == 128.0f, "видный пузырь = tCap марша");

// Радиус уровня в метрах. ЕДИНСТВЕННАЯ дверь к радиусу пузыря во всём дереве.
float presence_level_radius(PresenceLevel level);

inline constexpr std::uint32_t kMaxPresenceCenters = 8;

void presence_set_centers(const vec3* centers, std::uint32_t n);
std::uint32_t presence_center_count();

using PresenceId = std::uint32_t;
inline constexpr PresenceId kInvalidPresenceId = 0xFFFFFFFFu;

inline constexpr std::uint32_t kMaxPresenceConsumers = 16;

struct PresenceRegistration {
    const char* name = nullptr;       // ПОИМЁННО: попадёт в печать белого списка
    PresenceLevel level = PresenceLevel::kFull;
    PresenceClass cls = PresenceClass::kFreeze;
    float budget_ms = 0.0f;
    float cost_per_item_us = 0.0f;    // ЗАМЕР, не оценка — ноль ОТКАЗЫВАЕТ
    const char* cost_source = nullptr; // откуда замер: документ, строка, сцена
};

PresenceId presence_register(const PresenceRegistration& reg);

// N = budget_ms × 1000 / cost_per_item_us, усечённое вниз. Выведено, не
// назначено; печатается presence_report() вместе со слагаемыми вывода.
std::uint32_t presence_budget_n(PresenceId id);

// Радиус потребителя = радиус его уровня. Отдельная дверь, чтобы потребитель
// (например отбор ламп в таблицу) мог взять ТОЛЬКО радиус, не трогая счёт.
float presence_radius(PresenceId id);

std::uint32_t presence_consumer_count();

std::uint32_t presence_generation();

std::uint32_t presence_query(PresenceId id, const CellBins& bins,
                             const Registry& reg, CellBins::Near* out,
                             std::uint32_t outCap);

void presence_note(PresenceId id, std::uint32_t considered,
                   std::uint32_t passed);

void presence_force_infinite(bool on);
bool presence_forced_infinite();

void presence_report();

void presence_reset();

} // namespace giga
