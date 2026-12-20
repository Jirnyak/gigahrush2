#include "game/anomalies/lock/lock.h"

namespace giga::game {

void lock_act(AnomalyCall& a) {
    const int cx = static_cast<int>(a.cell % kMacroDim);
    const int cy = static_cast<int>((a.cell / kMacroDim) % kMacroDim);
    const int cz = static_cast<int>(a.cell / (kMacroDim * kMacroDim));
    (void)anomaly_claim(a, cx, cy, cz);
    if (a.elapsed == 0)
        (void)anomaly_lock(a, place_of(cx, cy, cz, kSubDim / 2, kSubDim / 2, kSubDim / 2),
                           a.amount);
}

}
