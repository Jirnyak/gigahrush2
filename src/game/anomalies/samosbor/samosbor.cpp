#include "game/anomalies/samosbor/samosbor.h"

#include <algorithm>
#include <cmath>

#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "world/material_props.h"
#include "world/materials.h"

namespace giga::game {
namespace {

// фронт идёт 1,25 м/с: шагом от него уходят, стоя на месте — нет
constexpr float kFrontCellsPerTick = 1.25f / kCellSize / static_cast<float>(kSimHz);

// дальше четверти тора шар встретил бы сам себя через шов
constexpr float kReachMaxCells = static_cast<float>(kMacroDim / 4 - 1);

constexpr CellType kFog = material_row("samosbor_fog");
constexpr CellType kGrowth = material_row("flesh");

// четыре клуба по 27 атомов (куб 3×3×3, 0,42 м³) на тик — 13 500 атомов тумана в секунду
constexpr std::uint32_t kPuffsPerTick = 4;
constexpr std::uint32_t kPuffAtoms = 27;

// нарост на стене раз в 16 тиков (8 в секунду), 12 атомов — ком в 0,19 м³
constexpr std::uint64_t kGrowthPeriodTicks = 16;
constexpr std::uint32_t kGrowthAtoms = 12;

// проб места на одну запись: шар этажа наполовину твёрд, четыре пробы находят воздух 15 раз из 16
constexpr std::uint32_t kPlaceTries = 4;
constexpr std::uint32_t kGrowthSalt = 0x9E3779B9u;

// луч до стены — 16 атомов (4 м): в комнате и коридоре стена ближе
constexpr int kWallReachAtoms = 16;

float wave_radius(const AnomalyCall& a) {
    const float grown = kFrontCellsPerTick * static_cast<float>(a.elapsed);
    const float fading = kFrontCellsPerTick * static_cast<float>(a.left);
    const float reach = std::min(static_cast<float>(a.amount), kReachMaxCells);
    return std::min(reach, std::min(grown, fading));
}

vec3 birth_centre(const AnomalyCall& a) {
    return vec3{(static_cast<float>(a.cell % kMacroDim) + 0.5f) * kCellSize,
                (static_cast<float>((a.cell / kMacroDim) % kMacroDim) + 0.5f) * kCellSize,
                (static_cast<float>(a.cell / (kMacroDim * kMacroDim)) + 0.5f) * kCellSize};
}

void claim_ball(AnomalyCall& a, float radius) {
    const int cx = static_cast<int>(a.cell % kMacroDim);
    const int cy = static_cast<int>((a.cell / kMacroDim) % kMacroDim);
    const int cz = static_cast<int>(a.cell / (kMacroDim * kMacroDim));
    const int r = static_cast<int>(radius);
    const float r2 = radius * radius;
    for (int dz = -r; dz <= r; ++dz) {
        for (int dy = -r; dy <= r; ++dy) {
            const float rest = r2 - static_cast<float>(dz * dz + dy * dy);
            if (rest < 0.0f) continue;
            const int hx = static_cast<int>(std::sqrt(rest));
            for (int dx = -hx; dx <= hx; ++dx)
                (void)anomaly_claim(a, cx + dx, cy + dy, cz + dz);
        }
    }
}

// десять бит хеша на ось — точка куба; вне шара пробу отбрасывает вызывающий
bool ball_point(const AnomalyCall& a, float radius, std::uint32_t h, vec3& out) {
    const float ux = static_cast<float>(h & 1023u) / 511.5f - 1.0f;
    const float uy = static_cast<float>((h >> 10) & 1023u) / 511.5f - 1.0f;
    const float uz = static_cast<float>((h >> 20) & 1023u) / 511.5f - 1.0f;
    if (ux * ux + uy * uy + uz * uz > 1.0f) return false;
    const vec3 c = birth_centre(a);
    const float reach = radius * kCellSize;
    out = vec3{wrapf(c.x + ux * reach, kWorldExtent), wrapf(c.y + uy * reach, kWorldExtent),
               wrapf(c.z + uz * reach, kWorldExtent)};
    return true;
}

bool solid_at(const World& w, const vec3& p) {
    const CellType m = atom_at(w, p);
    return m != kCellAir && material_phase(m) == MatPhase::Solid;
}

// луч вдоль оси до первой тверди: последний атом воздуха перед ней — место нароста
bool wall_ahead(const World& w, const vec3& from, std::uint32_t h, vec3& out) {
    const int axis = static_cast<int>(h % 3u);
    const float step = (h & 4u) != 0 ? kVoxelSize : -kVoxelSize;
    vec3 prev = from;
    for (int k = 1; k <= kWallReachAtoms; ++k) {
        vec3 q = prev;
        if (axis == 0) q.x = wrapf(q.x + step, kWorldExtent);
        else if (axis == 1) q.y = wrapf(q.y + step, kWorldExtent);
        else q.z = wrapf(q.z + step, kWorldExtent);
        if (solid_at(w, q)) {
            out = prev;
            return true;
        }
        prev = q;
    }
    return false;
}

void pour_fog(AnomalyCall& a, float radius) {
    const std::uint32_t tick = static_cast<std::uint32_t>(a.elapsed);
    for (std::uint32_t puff = 0; puff < kPuffsPerTick; ++puff) {
        for (std::uint32_t t = 0; t < kPlaceTries; ++t) {
            vec3 p;
            if (!ball_point(a, radius, hash3(a.seed, tick, puff * kPlaceTries + t), p)) continue;
            if (atom_at(*a.world, p) != kCellAir) continue;
            (void)anomaly_pour(a, p, kFog, kPuffAtoms);
            break;
        }
    }
}

void grow_walls(AnomalyCall& a, float radius) {
    if (a.elapsed % kGrowthPeriodTicks != 0) return;
    const std::uint32_t tick = static_cast<std::uint32_t>(a.elapsed);
    for (std::uint32_t t = 0; t < kPlaceTries * kPlaceTries; ++t) {
        const std::uint32_t h = hash3(a.seed ^ kGrowthSalt, tick, t);
        vec3 p;
        vec3 at;
        if (!ball_point(a, radius, h, p) || solid_at(*a.world, p)) continue;
        if (!wall_ahead(*a.world, p, hash_u32(h), at)) continue;
        (void)anomaly_pour(a, at, kGrowth, kGrowthAtoms);
        return;
    }
}

} // namespace

void samosbor_act(AnomalyCall& a) {
    const float radius = wave_radius(a);
    claim_ball(a, radius);
    pour_fog(a, radius);
    grow_walls(a, radius);
}

} // namespace giga::game
