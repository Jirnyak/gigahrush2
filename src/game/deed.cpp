#include "game/deed.h"

#include <cmath>

#include "world/types.h"

namespace giga::game {

const char* deed_refusal_text(DeedRefusal r) {
    switch (r) {
        case DeedRefusal::None: return "";
        case DeedRefusal::Busy: return "ЗАНЯТ";
        case DeedRefusal::NoRow: return "ЭТИМ НЕ УТОЛИТЬ";
        case DeedRefusal::NoItem: return "ПРЕДМЕТА НЕТ";
        case DeedRefusal::Full: return "НЕ ХОЧЕТСЯ";
        case DeedRefusal::NoPlace: return "ЗДЕСЬ НЕЧЕМ";
        case DeedRefusal::Far: return "НЕ ДОСТАТЬ";
        case DeedRefusal::Dead: return "НЕ РАБОТАЕТ";
        case DeedRefusal::Body: return "МЕШАЕТ ТЕЛО";
        case DeedRefusal::Locked: return "ЗАПЕРТО";
        case DeedRefusal::NoRoom: return "НЕТ МЕСТА";
        case DeedRefusal::Moving: return "НА ХОДУ";
    }
    return "";
}

void deed_publish(EventBus& bus, const Deed& what, Entity actor, const vec3& pos,
                  std::uint64_t tick, std::uint32_t value, std::uint8_t flags) {
    if (what.verb >= kVerbCount) return;
    const int cx = wrap_macro(static_cast<int>(std::floor(pos.x / kCellSize)));
    const int cy = wrap_macro(static_cast<int>(std::floor(pos.y / kCellSize)));
    const int cz = wrap_macro(static_cast<int>(std::floor(pos.z / kCellSize)));
    Fact f;
    f.tick = tick;
    f.what = what;
    f.value = value;
    f.flags = flags;
    f.cell = static_cast<std::uint32_t>(macro_index(cx, cy, cz));
    bus.deed_put(f, actor);
}

}
