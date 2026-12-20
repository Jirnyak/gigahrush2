#include "game/anomalies/lock/lock.h"

#include "core/rng.h"
#include "core/wrap.h"

namespace giga::game {
namespace {

// проб клетки под ключ: куб вокруг клетки рождения наполовину твёрд, восемь проб находят воздух 255 раз из 256
constexpr std::uint32_t kKeyTries = 8;
constexpr std::uint32_t kKeySalt = 0x6B657973u;

}

void lock_act(AnomalyCall& a) {
    const int cx = static_cast<int>(a.cell % kMacroDim);
    const int cy = static_cast<int>((a.cell / kMacroDim) % kMacroDim);
    const int cz = static_cast<int>(a.cell / (kMacroDim * kMacroDim));
    (void)anomaly_claim(a, cx, cy, cz);
    if (a.elapsed != 0) return;
    const int r = static_cast<int>(a.amount);
    const std::uint32_t span = static_cast<std::uint32_t>(2 * r + 1);
    for (std::uint32_t k = 0; k < kKeyTries; ++k) {
        const std::uint32_t h = hash2(a.seed ^ kKeySalt, k);
        const int x = wrap_macro(cx - r + static_cast<int>(h % span));
        const int y = wrap_macro(cy - r + static_cast<int>((h >> 10) % span));
        const int z = wrap_macro(cz - r + static_cast<int>((h >> 20) % span));
        if (!a.world->grid().mask(x, y, z).empty()) continue;
        (void)anomaly_lock(a, place_of(x, y, z, kSubDim / 2, kSubDim / 2, kSubDim / 2));
        return;
    }
}

}
