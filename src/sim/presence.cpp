#include "sim/presence.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

#include "core/wrap.h"
#include "ecs/components.h"

namespace giga {
namespace {

struct Consumer {
    const char* name = nullptr;
    const char* costSource = nullptr;
    PresenceLevel level = PresenceLevel::kFull;
    PresenceClass cls = PresenceClass::kFreeze;
    float budgetMs = 0.0f;
    float costUs = 0.0f;
    std::uint32_t n = 0;
};

Consumer g_consumers[kMaxPresenceConsumers];
std::uint32_t g_consumerCount = 0;

vec3 g_centers[kMaxPresenceCenters];
std::uint32_t g_centerCount = 0;

const char* level_name(PresenceLevel l) {
    return l == PresenceLevel::kFull ? "full" : l == PresenceLevel::kVisible ? "visible" : "floor";
}
const char* class_name(PresenceClass c) {
    return c == PresenceClass::kFreeze ? "freeze/класс1" : "coarsen/класс2";
}

float presence_level_radius(PresenceLevel level) {
    return level == PresenceLevel::kFull      ? kPresenceFullRadius
           : level == PresenceLevel::kVisible ? kPresenceVisibleRadius
                                              : kWorldExtent;
}

}

void presence_set_centers(const vec3* centers, std::uint32_t n) {
    g_centerCount = 0;
    if (!centers) return;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (!std::isfinite(centers[i].x) || !std::isfinite(centers[i].y) ||
            !std::isfinite(centers[i].z))
            continue;
        if (g_centerCount >= kMaxPresenceCenters) continue;
        g_centers[g_centerCount++] = centers[i];
    }
}

std::uint32_t presence_center_count() { return g_centerCount; }

PresenceId presence_register(const PresenceRegistration& reg) {
    if (reg.name == nullptr || *reg.name == '\0') {
        std::fprintf(stderr,
                     "[presence] ОТКАЗ: потребитель без имени. Белый список "
                     "обязан быть поимённым (matwej.md §23.6) — строка в "
                     "отчёте и есть доказательство, что регистрация законна.\n");
        return kInvalidPresenceId;
    }
    if (!(reg.cost_per_item_us > 0.0f) || !std::isfinite(reg.cost_per_item_us)) {
        std::fprintf(stderr,
                     "[presence] ОТКАЗ '%s': cost_per_item_us = %.3f. Цена "
                     "штуки обязана быть ЗАМЕРОМ: ноль даёт N = ∞, то есть "
                     "'бюджета нет', одетое в язык бюджета. Померь свой проход "
                     "и назови сцену.\n",
                     reg.name, static_cast<double>(reg.cost_per_item_us));
        return kInvalidPresenceId;
    }
    if (!(reg.budget_ms >= 0.0f) || !std::isfinite(reg.budget_ms)) {
        std::fprintf(stderr,
                     "[presence] ОТКАЗ '%s': budget_ms = %.3f — бюджет обязан "
                     "быть конечным и неотрицательным.\n",
                     reg.name, static_cast<double>(reg.budget_ms));
        return kInvalidPresenceId;
    }
    if (reg.cost_source == nullptr || *reg.cost_source == '\0') {
        std::fprintf(stderr,
                     "[presence] ОТКАЗ '%s': цена есть, источника замера нет. "
                     "Число без происхождения — дефект (закон «константы "
                     "обязаны выводиться»): назови документ, строку и сцену.\n",
                     reg.name);
        return kInvalidPresenceId;
    }
    if (g_consumerCount >= kMaxPresenceConsumers) {
        std::fprintf(stderr,
                     "[presence] ОТКАЗ '%s': таблица потребителей полна (%u). "
                     "Это размер встроенной таблицы, а не правило мира — "
                     "поднимай kMaxPresenceConsumers вместе с новым выводом.\n",
                     reg.name, kMaxPresenceConsumers);
        return kInvalidPresenceId;
    }

    const PresenceId id = g_consumerCount++;
    Consumer& c = g_consumers[id];
    c.name = reg.name;
    c.costSource = reg.cost_source;
    c.level = reg.level;
    c.cls = reg.cls;
    c.budgetMs = reg.budget_ms;
    c.costUs = reg.cost_per_item_us;
    const double rawN =
        static_cast<double>(c.budgetMs) * 1000.0 / static_cast<double>(c.costUs);
    const double maxN =
        static_cast<double>(std::numeric_limits<std::uint32_t>::max());
    // Ближайшее целое, не отсечение: 2,56 мс во float чуть меньше, и 1024 штуки стали бы 1023
    c.n = rawN >= maxN ? std::numeric_limits<std::uint32_t>::max()
                       : static_cast<std::uint32_t>(std::llround(rawN));

    std::fprintf(stderr,
                 "[presence] register '%s': level=%s (R=%.1f м) class=%s | "
                 "N = %.3f мс × 1000 / %.3f мкс = %u | цена: %s\n",
                 c.name, level_name(c.level),
                 static_cast<double>(presence_level_radius(c.level)),
                 class_name(c.cls), static_cast<double>(c.budgetMs),
                 static_cast<double>(c.costUs), c.n, c.costSource);
    return id;
}

std::uint32_t presence_budget_n(PresenceId id) {
    if (id >= g_consumerCount) return 0;
    return g_consumers[id].n;
}

float presence_radius(PresenceId id) {
    if (id >= g_consumerCount) return 0.0f;
    return presence_level_radius(g_consumers[id].level);
}

std::uint32_t presence_query(PresenceId id, const Entity* items, std::uint32_t n,
                             const Registry& reg, PresenceNear* out, std::uint32_t outCap) {
    if (id >= g_consumerCount || items == nullptr || out == nullptr || g_centerCount == 0) return 0;
    const Consumer& c = g_consumers[id];
    const std::uint32_t cap = c.n < outCap ? c.n : outCap;
    if (cap == 0) return 0;
    const float radius = presence_level_radius(c.level);
    const float r2 = radius * radius;
    auto closer = [](const PresenceNear& a, const PresenceNear& b) {
        return a.d2 != b.d2 ? a.d2 < b.d2 : a.e < b.e;
    };
    std::uint32_t got = 0;
    for (std::uint32_t i = 0; i < n; ++i) {
        const Transform* tr = reg.try_get<const Transform>(items[i]);
        if (tr == nullptr) continue;
        float best = std::numeric_limits<float>::infinity();
        for (std::uint32_t k = 0; k < g_centerCount; ++k) {
            const float d2 = wrap_dist2(g_centers[k], tr->pos, kWorldExtent);
            if (d2 < best) best = d2;
        }
        // Сравнение, ложное для NaN: сущность с нечисловым местом в пузырь не входит
        if (!(best <= r2)) continue;
        const PresenceNear cand{best, items[i]};
        if (got < cap) {
            out[got++] = cand;
            std::push_heap(out, out + got, closer);
        } else if (closer(cand, out[0])) {
            std::pop_heap(out, out + got, closer);
            out[got - 1] = cand;
            std::push_heap(out, out + got, closer);
        }
    }
    std::sort(out, out + got, closer);
    return got;
}

}
