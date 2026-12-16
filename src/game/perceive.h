#pragma once

#include <cstdint>

#include "core/table_guard.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/detection_table.h"
#include "world/level_stack.h"
#include "world/los.h"

namespace giga {
class MacroGrid;
struct GravityField;
template <class T>
class SubField;

namespace game {

class NpcPool;
struct NoiseField;
struct FoeMasks;
struct MobRef;
struct ZoneNav;
struct SoundField;
struct LightVisBake;
struct LampTable;

inline constexpr float kWitnessSightM = 25.0f;
inline constexpr float kGazeCosHalfAngle = 0.7071068f;

bool sight_blocked(const MacroGrid& grid, const vec3& eye, const vec3& at);

enum class SenseClass : std::uint8_t { Monster = 0, Resident, Human, Count };
constexpr std::size_t kSenseClassCount =
    static_cast<std::size_t>(SenseClass::Count);

struct SenseRow {
    SenseClass cls;
    const char* name;
    float sightM;
    float fovCos;
    float hearingMult;
};

extern const SenseRow kSenseRows[kSenseClassCount];

enum class AlertState : std::uint8_t {
    Unaware = 0,
    Suspicious = 1,
    Searching = 2,
    Alerted = 3,
    Count
};

inline constexpr std::uint8_t kStealthHasLastKnown = 1u << 0;
inline constexpr std::uint8_t kStealthHasInvestigate = 1u << 1;

struct Senses {
    Entity foe = entt::null;
    float foeDist = -1.0f;
    std::uint8_t visible = 0;
    std::uint8_t heardDb = 0;
    std::uint32_t tick = 0;
    float suspicion = 0.0f;
    float memoryTimer = 0.0f;
    vec3 lastKnownPos{0.0f, 0.0f, 0.0f};
    vec3 investigatePos{0.0f, 0.0f, 0.0f};
    AlertState alertState = AlertState::Unaware;
    std::uint8_t profile = kDetectionProfileAuto;
    std::uint8_t stealthFlags = 0;
    std::uint8_t pad_ = 0;
};

inline constexpr std::uint64_t kPerceivePeriod = 8;

struct PerceiveTick {
    std::uint32_t bodies = 0;
    std::uint32_t blind = 0;
    std::uint32_t scanned = 0;
    std::uint32_t pairsNear = 0;
    std::uint32_t pairsCone = 0;
    std::uint32_t rays = 0;
    std::uint32_t occluded = 0;
    std::uint32_t sawFoe = 0;
    std::uint32_t heard = 0;
    std::uint32_t claimSight = 0;
    std::uint32_t claimAim = 0;
    std::uint32_t claimNoise = 0;
    std::uint32_t claimSearch = 0;
    std::uint32_t offended = 0;
    std::uint32_t turned = 0;
};

struct StealthHudState {
    AlertState highest = AlertState::Unaware;
    float maxSuspicion = 0.0f;
    std::uint16_t suspiciousCount = 0;
    std::uint16_t searchingCount = 0;
    std::uint16_t alertedCount = 0;
    bool visibleInHud() const noexcept { return highest != AlertState::Unaware; }
};

DetectionProfileId detection_profile_for(const Registry& reg, const NpcPool& pool,
                                         Entity e) noexcept;

float stealth_effective_sight_m(const DetectionProfileDef& prof, float light01,
                                bool crouching, bool hasBeacon) noexcept;

StealthHudState highest_threat_stealth_state(const Registry& reg, const NpcPool& pool,
                                             const FoeMasks& foes, Entity target,
                                             LayerId layer) noexcept;

PerceiveTick perceive_step(Registry& reg, const MacroGrid& grid,
                           const NoiseField& noise, NpcPool& pool,
                           const FoeMasks& foes, LayerId layer,
                           std::uint64_t tick, const GravityField* gravity,
                           const ZoneNav* zones = nullptr,
                           const SoundField* sound = nullptr,
                           const SubField<std::uint16_t>* subMat = nullptr,
                           const LightVisBake* lightVis = nullptr,
                           const LampTable* lamps = nullptr);

} // namespace game
} // namespace giga

GIGA_ROW(giga::game::Senses);
