#include "game/anomalies/samosbor/samosbor.h"

#include <algorithm>
#include <cmath>

#include "core/tick.h"

namespace giga::game {
namespace {

// фронт идёт 1,25 м/с: шагом от него уходят, стоя на месте — нет
constexpr float kFrontCellsPerTick = 1.25f / kCellSize / static_cast<float>(kSimHz);

// дальше четверти тора шар встретил бы сам себя через шов
constexpr float kReachMaxCells = static_cast<float>(kMacroDim / 4 - 1);

float wave_radius(const AnomalyCall& a) {
    const float grown = kFrontCellsPerTick * static_cast<float>(a.elapsed);
    const float fading = kFrontCellsPerTick * static_cast<float>(a.left);
    const float reach = std::min(static_cast<float>(a.amount), kReachMaxCells);
    return std::min(reach, std::min(grown, fading));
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

} // namespace

void samosbor_act(AnomalyCall& a) {
    claim_ball(a, wave_radius(a));
}

} // namespace giga::game
