#pragma once

#include <cstdint>

#include "core/math.h"
#include "core/tick.h"
#include "ecs/registry.h"
#include "game/faction.h"
#include "game/item_table.h"
#include "game/mob_table.h"
#include "game/npc_pool.h"
#include "game/samosbor.h"
#include "world/level_stack.h"

namespace giga::game {

enum class RumourKind : std::uint8_t {
    Threat = 0,
    Wealth,
    Fog,
    Territory,
    Depth,
    Imminent,
    Variant,
    Veteran,
    Lull,
    Count
};

struct Rumour {
    RumourKind kind = RumourKind::Threat;
    std::uint16_t subject = 0;
    std::int32_t value = 0;
    bool valid = false;
};

// Шире ближнего боя, уже kAggroRadius: реплики ловятся на ходу мимо группы, не с порога этажа
inline constexpr float kOverhearRange = 6.0f;

inline constexpr std::uint32_t kOverhearCooldownTicks =
    2u * static_cast<std::uint32_t>(kSimHz);   // 250 ticks = 2 s, exactly

// 5 мин — горизонт решения «доделать или уйти»; в мс, не в тиках: срок не зависит от kSimHz
inline constexpr std::uint32_t kRumourLullSpeakMs = 5u * 60u * 1000u;
// Предикат пишется вычитанием: сумма с битым phaseMs у UINT32_MAX перевалила бы в малое число
static_assert(kRumourLullSpeakMs > kSamosborWarningMs,
              "the lull horizon must be longer than the warning window it contains");

Faction dominant_faction(const NpcPool& pool, int floorNumber);

// Перегрузки без часов нет: забытый SamosborState молча заглушил бы четыре вида слухов самосбора
Rumour rumour_for(const Registry& reg, const NpcPool& pool, NpcId speaker,
                  LayerId layer, int floorZ, const SamosborState& sb);

// Closest living NpcRef within kOverhearRange of `earPos` on `layer`, skipping `self`.
NpcId nearest_speaker(const Registry& reg, LayerId layer, const vec3& earPos,
                      Entity self = entt::null);

bool rumour_text(const Rumour& r, char* out, std::size_t cap);

} // namespace giga::game
