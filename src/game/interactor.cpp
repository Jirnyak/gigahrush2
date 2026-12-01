#include "game/interactor.h"

#include <cstring>

#include "ecs/components.h"   // Transform
#include "game/prop_system.h" // Interactable, PropOf

namespace giga::game {

namespace {

// FNV-1a по байтам значения: отпечаток одного навеса.
inline void fnv_bytes(std::uint64_t& h, const void* p, std::size_t n) {
    const auto* b = static_cast<const unsigned char*>(p);
    for (std::size_t i = 0; i < n; ++i) {
        h ^= b[i];
        h *= 0x100000001b3ull;
    }
}
inline void fnv_f(std::uint64_t& h, float v) {
    std::uint32_t u;
    std::memcpy(&u, &v, sizeof u);
    fnv_bytes(h, &u, sizeof u);
}

} // namespace

InteractorCensus interactor_census(const Registry& reg, LayerId layer) {
    InteractorCensus c{};
    auto view = reg.view<const Transform, const Interactable, const PropOf>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const Interactable& ia = view.get<const Interactable>(e);
        ++c.hangs;
        if (ia.kind == Interactable::Kind::Serve) ++c.serve;
        std::uint64_t h = 0xcbf29ce484222325ull;
        fnv_f(h, tr.pos.x);
        fnv_f(h, tr.pos.y);
        fnv_f(h, tr.pos.z);
        const std::uint8_t kind = static_cast<std::uint8_t>(ia.kind);
        const std::uint8_t active = ia.active ? 1u : 0u;
        fnv_bytes(h, &kind, 1);
        fnv_bytes(h, &active, 1);
        c.print += h;
    }
    return c;
}

} // namespace giga::game
