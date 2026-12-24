#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "world/types.h"

namespace giga {

enum class PresenceLevel : std::uint8_t {
    // d ≤ 128 м — предел однозначной дальности на торе (tCap)
    kVisible = 1,
    // весь тор: дальше √3·128 м ≈ 222 м точек нет, радиус 256 м берёт всех — очередь по дальности
    kFloor = 2,
};

inline constexpr float kPresenceVisibleRadius = kWorldExtent * kFogEndFrac;
static_assert(kPresenceVisibleRadius == 128.0f, "видный пузырь = tCap марша");

inline constexpr std::uint32_t kMaxPresenceCenters = 8;

void presence_set_centers(const vec3* centers, std::uint32_t n);
std::uint32_t presence_center_count();

using PresenceId = std::uint32_t;
inline constexpr PresenceId kInvalidPresenceId = 0xFFFFFFFFu;

inline constexpr std::uint32_t kMaxPresenceConsumers = 16;

struct PresenceRegistration {
    const char* name = nullptr;
    PresenceLevel level = PresenceLevel::kFloor;
    float budget_ms = 0.0f;
    // ЗАМЕР, не оценка — ноль ОТКАЗЫВАЕТ
    float cost_per_item_us = 0.0f;
    // откуда замер: документ, строка, сцена
    const char* cost_source = nullptr;
};

PresenceId presence_register(const PresenceRegistration& reg);

std::uint32_t presence_budget_n(PresenceId id);

struct PresenceNear {
    // квадрат расстояния по тору до ближайшего центра
    float d2;
    Entity e;
};

std::uint32_t presence_query(PresenceId id, const Entity* items, std::uint32_t n,
                             const Registry& reg, PresenceNear* out, std::uint32_t outCap);

}
