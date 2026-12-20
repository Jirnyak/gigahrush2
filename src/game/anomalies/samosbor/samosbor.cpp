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

// нарост на стене раз в 16 тиков (8 в секунду), 12 атомов — ком в 0,19 м³
constexpr std::uint64_t kGrowthPeriodTicks = 16;
constexpr std::uint32_t kGrowthAtoms = 12;

// язва в стене с тем же тактом и объёмом, на полтакта позже нароста
constexpr std::uint64_t kSorePhaseTicks = kGrowthPeriodTicks / 2;
constexpr std::uint32_t kSoreAtoms = kGrowthAtoms;
constexpr std::uint32_t kSoreSalt = 0x7F4A7C15u;

// проб места на одну запись: шар этажа наполовину твёрд, четыре пробы находят воздух 15 раз из 16
constexpr std::uint32_t kPlaceTries = 4;
constexpr std::uint32_t kGrowthSalt = 0x9E3779B9u;

constexpr std::uint64_t kBeastPeriodTicks = 4 * static_cast<std::uint64_t>(kSimHz);
constexpr std::uint32_t kBeastSalt = 0x62656173u;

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

// луч вдоль оси до первой тверди: air — последний атом перед ней, wall — первый атом тверди
bool wall_ahead(const World& w, const vec3& from, std::uint32_t h, vec3& air, vec3& wall) {
    const int axis = static_cast<int>(h % 3u);
    const float step = (h & 4u) != 0 ? kVoxelSize : -kVoxelSize;
    vec3 prev = from;
    for (int k = 1; k <= kWallReachAtoms; ++k) {
        vec3 q = prev;
        if (axis == 0) q.x = wrapf(q.x + step, kWorldExtent);
        else if (axis == 1) q.y = wrapf(q.y + step, kWorldExtent);
        else q.z = wrapf(q.z + step, kWorldExtent);
        if (solid_at(w, q)) {
            air = prev;
            wall = q;
            return true;
        }
        prev = q;
    }
    return false;
}

vec3 atom_near(const vec3& p, int dx, int dy, int dz) {
    return vec3{p.x + static_cast<float>(dx) * kVoxelSize,
                p.y + static_cast<float>(dy) * kVoxelSize,
                p.z + static_cast<float>(dz) * kVoxelSize};
}

Place place_at(const vec3& p) { return place_at_metres(p.x, p.y, p.z); }

void puff(AnomalyCall& a, const vec3& p) {
    for (int dz = -1; dz <= 1; ++dz)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const vec3 q = atom_near(p, dx, dy, dz);
                if (atom_at(*a.world, q) == kCellAir) (void)anomaly_put(a, place_at(q), kFog);
            }
}

void lump(AnomalyCall& a, const vec3& p, CellType mat, std::uint32_t atoms, bool intoSolid) {
    for (int ring = 0; ring <= 3; ++ring)
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (atoms == 0) return;
                    if (dx * dx + dy * dy + dz * dz != ring) continue;
                    const vec3 q = atom_near(p, dx, dy, dz);
                    if (solid_at(*a.world, q) != intoSolid) continue;
                    if (anomaly_put(a, place_at(q), mat)) --atoms;
                }
}

void pour_fog(AnomalyCall& a, float radius) {
    const std::uint32_t tick = static_cast<std::uint32_t>(a.elapsed);
    for (std::uint32_t n = 0; n < kPuffsPerTick; ++n) {
        for (std::uint32_t t = 0; t < kPlaceTries; ++t) {
            vec3 p;
            if (!ball_point(a, radius, hash3(a.seed, tick, n * kPlaceTries + t), p)) continue;
            if (atom_at(*a.world, p) != kCellAir) continue;
            puff(a, p);
            break;
        }
    }
}

bool wall_point(AnomalyCall& a, float radius, std::uint32_t salt, vec3& air, vec3& wall) {
    const std::uint32_t tick = static_cast<std::uint32_t>(a.elapsed);
    for (std::uint32_t t = 0; t < kPlaceTries * kPlaceTries; ++t) {
        const std::uint32_t h = hash3(a.seed ^ salt, tick, t);
        vec3 p;
        if (!ball_point(a, radius, h, p) || solid_at(*a.world, p)) continue;
        if (wall_ahead(*a.world, p, hash_u32(h), air, wall)) return true;
    }
    return false;
}

void grow_walls(AnomalyCall& a, float radius) {
    if (a.elapsed % kGrowthPeriodTicks != 0) return;
    vec3 air;
    vec3 wall;
    if (wall_point(a, radius, kGrowthSalt, air, wall)) lump(a, air, kGrowth, kGrowthAtoms, false);
}

void sore_walls(AnomalyCall& a, float radius) {
    if (a.elapsed % kGrowthPeriodTicks != kSorePhaseTicks) return;
    vec3 air;
    vec3 wall;
    if (wall_point(a, radius, kSoreSalt, air, wall)) lump(a, wall, kCellAir, kSoreAtoms, true);
}

vec3 shifted(const vec3& p, int axis, int atoms) {
    vec3 q = p;
    const float d = static_cast<float>(atoms) * kVoxelSize;
    if (axis == 0) q.x = wrapf(q.x + d, kWorldExtent);
    else if (axis == 1) q.y = wrapf(q.y + d, kWorldExtent);
    else q.z = wrapf(q.z + d, kWorldExtent);
    return q;
}

bool slab_free(const World& w, const vec3& p, int upAxis, int side) {
    const int a1 = (upAxis + 1) % 3;
    const int a2 = (upAxis + 2) % 3;
    for (int i = -side / 2; i <= side / 2; ++i)
        for (int j = -side / 2; j <= side / 2; ++j)
            if (solid_at(w, shifted(shifted(p, a1, i), a2, j))) return false;
    return true;
}

void spawn_beast(AnomalyCall& a, float radius) {
    if (a.elapsed == 0 || a.elapsed % kBeastPeriodTicks != 0) return;
    const CellStep d = regime_down(a.world->gravity().effective_regime());
    const int upAxis = d.x != 0 ? 0 : (d.y != 0 ? 1 : (d.z != 0 ? 2 : -1));
    if (upAxis < 0) return;
    const int down = d.x + d.y + d.z;
    const std::uint32_t tick = static_cast<std::uint32_t>(a.elapsed);
    for (std::uint32_t t = 0; t < kPlaceTries * kPlaceTries; ++t) {
        vec3 foot;
        if (!ball_point(a, radius, hash3(a.seed ^ kBeastSalt, tick, t), foot) ||
            solid_at(*a.world, foot))
            continue;
        bool stands = false;
        for (int k = 0; k < kWallReachAtoms && !stands; ++k) {
            const vec3 below = shifted(foot, upAxis, down);
            if (solid_at(*a.world, below)) stands = true;
            else foot = below;
        }
        if (!stands) continue;
        for (int side = 8; side >= 4; side -= 2) {
            int h = 0;
            while (h < 16 &&
                   slab_free(*a.world, shifted(foot, upAxis, -down * h), upAxis, side))
                ++h;
            if (h >= 4) {
                (void)anomaly_spawn(a, place_at(foot), spawn_fit(side, h));
                return;
            }
        }
    }
}

} // namespace

void samosbor_act(AnomalyCall& a) {
    const float radius = wave_radius(a);
    claim_ball(a, radius);
    pour_fog(a, radius);
    grow_walls(a, radius);
    sore_walls(a, radius);
    spawn_beast(a, radius);
}

} // namespace giga::game
