#include "game/noise.h"

#include <cmath>

#include "core/wrap.h"
#include "game/ranged_table.h"
#include "world/types.h"

namespace giga::game {

namespace {

// Reference constants, cited so they can be checked without reopening the source
// (../gigahrush/src/systems/noise.ts and src/systems/ai/monster.ts).
constexpr float kWeaponBaseRadius = 9.0f;     // fallback formula's floor
constexpr float kWeaponDmgDivisor = 7.0f;
constexpr float kWeaponPelletCap = 8.0f;
constexpr float kWeaponRadiusCap = 24.0f;     // min(24, ...) in the formula
constexpr std::uint16_t kWeaponTtlMs = 2800;  // 2.8 s

constexpr float kBlastRadiusMult = 4.0f;
constexpr float kBlastRadiusCap = 24.0f;
constexpr std::uint16_t kBlastTtlMs = 4000;

constexpr float kBodyRadius = 6.0f;
constexpr std::uint16_t kBodyTtlMs = 1600;

constexpr float kContainerRadius = 7.0f;      // the reference's plain-door profile
constexpr std::uint16_t kContainerTtlMs = 2200;

// The reference's scoring weights, from `findNoiseForActor`.
constexpr float kScoreSeverity = 10.0f;
constexpr float kScoreNearness = 8.0f;
constexpr float kScoreAgePerSec = 0.5f;

std::uint8_t clamp_severity(int s) {
    if (s < 0) return 0;
    if (s > static_cast<int>(kNoiseSeverityMax)) return kNoiseSeverityMax;
    return static_cast<std::uint8_t>(s);
}

} // namespace

std::uint32_t noise_publish(NoiseField& field, LayerId layer, const vec3& pos,
                            const NoiseProfile& p, std::uint32_t actor) {
    if (!(p.radius > 0.0f) || p.ttlMs == 0 || p.source == NoiseSource::None) {
        ++field.dropped;
        return 0;
    }
    // Отказ, не id % 256: иначе выстрел на одном этаже был бы слышен на другом
    if (layer > kNoiseLayerMax) {
        ++field.dropped;
        return 0;
    }

    float radius = p.radius;
    if (radius > kNoiseRadiusCap) radius = kNoiseRadiusCap;
    if (radius < kNoiseRadiusMin) radius = kNoiseRadiusMin;
    const std::uint8_t sev = clamp_severity(p.severity);

    // Find a free slot, and while walking remember the weakest live one in case
    // there is none. One pass, not two.
    std::size_t free = kNoiseCap;
    std::size_t weakest = kNoiseCap;
    std::uint8_t weakestSev = 0xFFu;
    std::uint16_t weakestTtl = 0xFFFFu;
    for (std::size_t i = 0; i < kNoiseCap; ++i) {
        const Noise& s = field.slot[i];
        if (s.id == 0) {
            if (free == kNoiseCap) free = i;
            continue;
        }
        // Weakest = lowest severity, then least remaining life. Ties keep the
        // earlier slot, so eviction is deterministic and a test can pin it.
        if (s.severity < weakestSev ||
            (s.severity == weakestSev && s.ttlMs < weakestTtl)) {
            weakestSev = s.severity;
            weakestTtl = s.ttlMs;
            weakest = i;
        }
    }

    std::size_t at = free;
    if (at == kNoiseCap) {
        if (weakest == kNoiseCap) {
            ++field.dropped;
            return 0;
        }
        if (sev < weakestSev ||
            (sev == weakestSev && p.ttlMs <= weakestTtl)) {
            ++field.dropped;
            return 0;
        }
        at = weakest;
        // The evicted slot was live, so liveCount is about to be re-incremented
        // for the replacement; net zero. Decrement here so the two paths converge.
        --field.liveCount;
    }

    Noise& n = field.slot[at];
    n.x = pos.x;
    n.y = pos.y;
    n.z = pos.z;
    n.radius = radius;
    n.id = field.nextId++;
    if (field.nextId == 0) field.nextId = 1;
    n.actor = actor;
    n.ttlMs = p.ttlMs;
    n.lifeMs = p.ttlMs;
    n.layer = static_cast<std::uint8_t>(layer);
    n.source = static_cast<std::uint8_t>(p.source);
    n.severity = sev;
    n.pad_ = 0;
    ++field.liveCount;
    return n.id;
}

std::uint32_t noise_step(NoiseField& field, std::uint32_t dtMs) {
    if (field.liveCount == 0) return 0;   // the common case, and it costs nothing
    const std::uint16_t d = dtMs > 0xFFFFu ? 0xFFFFu
                                           : static_cast<std::uint16_t>(dtMs);
    std::uint32_t expired = 0;
    for (Noise& s : field.slot) {
        if (s.id == 0) continue;
        if (s.ttlMs > d) {
            s.ttlMs = static_cast<std::uint16_t>(s.ttlMs - d);
            continue;
        }
        // Expired. The slot is zeroed rather than merely id-cleared so a stale
        // position can never be read back through a bug elsewhere.
        s = Noise{};
        ++expired;
        --field.liveCount;
    }
    return expired;
}

// nextId не сбрасывается: помнящий последний id иначе пропустил бы шумы нового этажа
void noise_clear(NoiseField& field) {
    for (Noise& s : field.slot) s = Noise{};
    field.liveCount = 0;
}

NoiseProfile weapon_fire_noise(const RangedDef& d) {
    float pellets = static_cast<float>(d.pellets);
    if (pellets > kWeaponPelletCap) pellets = kWeaponPelletCap;
    float radius = kWeaponBaseRadius +
                   static_cast<float>(d.dmg) / kWeaponDmgDivisor + pellets;
    if (radius > kWeaponRadiusCap) radius = kWeaponRadiusCap;

    NoiseProfile p;
    p.radius = radius;
    p.ttlMs = kWeaponTtlMs;
    p.severity = radius >= 21.0f ? 4u : (radius >= 13.0f ? 3u : 2u);
    p.source = NoiseSource::WeaponFire;
    return p;
}

NoiseProfile blast_noise(float blastRadiusM) {
    float radius = blastRadiusM * kBlastRadiusMult;
    if (radius > kBlastRadiusCap) radius = kBlastRadiusCap;
    NoiseProfile p;
    p.radius = radius;
    p.ttlMs = kBlastTtlMs;
    p.severity = kNoiseSeverityMax;
    p.source = NoiseSource::Explosion;
    return p;
}

NoiseProfile body_fall_noise() {
    NoiseProfile p;
    p.radius = kBodyRadius;
    p.ttlMs = kBodyTtlMs;
    p.severity = 2;   // exactly the investigation threshold: worth one look
    p.source = NoiseSource::Body;
    return p;
}

NoiseProfile container_open_noise() {
    NoiseProfile p;
    p.radius = kContainerRadius;
    p.ttlMs = kContainerTtlMs;
    p.severity = 2;
    p.source = NoiseSource::Container;
    return p;
}

const char* noise_source_name(NoiseSource s) {
    switch (s) {
        case NoiseSource::None:       return "-";
        case NoiseSource::WeaponFire: return "shot";
        case NoiseSource::Melee:      return "metal";
        case NoiseSource::Footstep:   return "steps";
        case NoiseSource::Door:       return "door";
        case NoiseSource::Container:  return "crate";
        case NoiseSource::Body:       return "body";
        case NoiseSource::Siren:      return "siren";
        case NoiseSource::Explosion:  return "blast";
        case NoiseSource::Decoy:      return "decoy";
        case NoiseSource::Count:      break;
    }
    return "?";
}

float noise_score(const Noise& n, float effectiveDistM,
                  float audibleRadiusM) noexcept {
    const float denom = audibleRadiusM > 0.1f ? audibleRadiusM : 0.1f;
    const float nearness = 1.0f - effectiveDistM / denom;
    const float ageSec = static_cast<float>(n.lifeMs - n.ttlMs) * 0.001f;
    return static_cast<float>(n.severity) * kScoreSeverity +
           nearness * kScoreNearness - ageSec * kScoreAgePerSec;
}

float noise_distance(const Noise& n, const vec3& pos) {
    // z тоже по тору: стопка этажей — W, в расстояние слуха она не входит
    const float dx = wrap_delta_f(pos.x, n.x, kWorldExtent);
    const float dy = wrap_delta_f(pos.y, n.y, kWorldExtent);
    const float dz = wrap_delta_f(pos.z, n.z, kWorldExtent);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool noise_audible(const Noise& n, const vec3& pos, float hearingMult) {
    if (n.id == 0 || hearingMult <= 0.0f) return false;
    const float r = n.radius * hearingMult;
    return noise_distance(n, pos) <= r;
}

const Noise* loudest_heard(const NoiseField& field, LayerId layer, const vec3& pos,
                           float hearingMult, std::uint8_t minSeverity,
                           std::uint32_t ignoreActor, float* outDist) {
    if (outDist) *outDist = 0.0f;
    if (field.quiet() || hearingMult <= 0.0f) return nullptr;
    if (layer > kNoiseLayerMax) return nullptr;
    const std::uint8_t wantLayer = static_cast<std::uint8_t>(layer);
    const float mult = hearingMult;

    const Noise* best = nullptr;
    float bestScore = 0.0f;
    float bestDist = 0.0f;
    for (const Noise& s : field.slot) {
        if (s.id == 0) continue;
        if (s.layer != wantLayer) continue;
        if (s.severity < minSeverity) continue;
        // 0 — «без фильтра»: иначе слушатель с 0 отбросил бы все безымянные шумы (actor = 0)
        if (ignoreActor != 0 && s.actor == ignoreActor) continue;

        const float r = s.radius * mult;
        const float d = noise_distance(s, pos);
        if (d > r) continue;

        const float score = noise_score(s, d, r);
        if (best && score <= bestScore) continue;
        best = &s;
        bestScore = score;
        bestDist = d;
    }
    if (best && outDist) *outDist = bestDist;
    return best;
}

} // namespace giga::game
