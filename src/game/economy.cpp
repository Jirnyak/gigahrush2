#include "game/economy.h"

#include <cstdint>


namespace giga::game {

void record_floor(RunLedger& led, int floorZ) {
    const std::int64_t a = floorZ < 0 ? -static_cast<std::int64_t>(floorZ)
                                      : static_cast<std::int64_t>(floorZ);
    const std::int64_t best = led.deepestFloor < 0
                                  ? -static_cast<std::int64_t>(led.deepestFloor)
                                  : static_cast<std::int64_t>(led.deepestFloor);
    if (a > best) led.deepestFloor = floorZ;
}

}
