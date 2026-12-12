#include "game/noise.h"

#include <cmath>

namespace giga::game {

std::uint32_t noise_publish(NoiseField& field, LayerId layer, const vec3& pos,
                            const NoiseProfile& p, std::uint32_t actor) {
    if (!(p.levelDb > 0.0f) || p.ttlMs == 0 || p.sound >= SoundRow::Count) {
        ++field.dropped;
        return 0;
    }
    // Отказ, не id % 256: иначе выстрел на одном этаже был бы слышен на другом
    if (layer > kNoiseLayerMax) {
        ++field.dropped;
        return 0;
    }

    std::size_t free = kNoiseCap;
    std::size_t weakest = kNoiseCap;
    float weakestDb = 0.0f;
    std::uint16_t weakestTtl = 0xFFFFu;
    for (std::size_t i = 0; i < kNoiseCap; ++i) {
        const Noise& s = field.slot[i];
        if (s.id == 0) {
            if (free == kNoiseCap) free = i;
            continue;
        }
        if (weakest == kNoiseCap || s.levelDb < weakestDb ||
            (s.levelDb == weakestDb && s.ttlMs < weakestTtl)) {
            weakestDb = s.levelDb;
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
        if (p.levelDb < weakestDb ||
            (p.levelDb == weakestDb && p.ttlMs <= weakestTtl)) {
            ++field.dropped;
            return 0;
        }
        at = weakest;
        --field.liveCount;
    }

    const SoundDef& snd = sound_def(p.sound);
    Noise& n = field.slot[at];
    n.x = pos.x;
    n.y = pos.y;
    n.z = pos.z;
    n.levelDb = p.levelDb;
    n.id = field.nextId++;
    if (field.nextId == 0) field.nextId = 1;
    n.actor = actor;
    n.ttlMs = p.ttlMs;
    n.lifeMs = p.ttlMs;
    n.layer = static_cast<std::uint8_t>(layer);
    n.source = snd.kind;
    n.sound = static_cast<std::uint8_t>(p.sound);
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

NoiseProfile sound_noise(SoundRow r) {
    const SoundDef& snd = sound_def(r);
    NoiseProfile p;
    p.levelDb = snd.levelDb;
    p.ttlMs = snd.lifeMs;
    p.sound = r;
    return p;
}

NoiseProfile sound_noise_energy(SoundRow r, float joules) {
    NoiseProfile p = sound_noise(r);
    const float refJ = sound_def(r).refJ;
    p.levelDb = refJ > 0.0f && joules > 0.0f ? p.levelDb + 10.0f * std::log10(joules / refJ)
                                             : 0.0f;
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

} // namespace giga::game
