#include "game/prop_light.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <vector>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/flicker.h"
#include "game/interact_table.h"
#include "game/room.h"
#include "game/verb_table.h"
#include "sim/cell_bins.h"
#include "world/types.h"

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

LightCensus light_census(const Registry& reg, LayerId layer) {
    LightCensus c{};
    auto view = reg.view<const Transform, const PropLight>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const PropLight& pl = view.get<const PropLight>(e);
        ++c.lights;
        if (static_cast<FlickerProfile>(pl.flicker) == FlickerProfile::Mains)
            ++c.mains;
        std::uint64_t h = 0xcbf29ce484222325ull;
        fnv_f(h, tr.pos.x);
        fnv_f(h, tr.pos.y);
        fnv_f(h, tr.pos.z);
        fnv_f(h, pl.color.x);
        fnv_f(h, pl.color.y);
        fnv_f(h, pl.color.z);
        fnv_f(h, pl.radiusM);
        fnv_f(h, pl.intensity);
        fnv_f(h, pl.dropM);
        fnv_bytes(h, &pl.coneDeg, 1);
        fnv_bytes(h, &pl.flicker, 1);
        const PropMesh* pm = reg.try_get<const PropMesh>(e);
        const std::uint8_t meshFlags = pm != nullptr ? pm->flags : 0xFFu;
        fnv_bytes(h, &meshFlags, 1);
        c.print += h;
    }
    return c;
}

Entity attach_prop_light(Registry& reg, Entity prop, LightId id) {
    if (prop == entt::null || !reg.valid(prop) || !light_valid(id))
        return entt::null;
    const LightDef& ld = light_def(id);
    PropLight pl{};
    pl.color     = light_color(ld);
    pl.radiusM   = static_cast<float>(ld.radiusMm) * 0.001f;
    pl.intensity = static_cast<float>(ld.intensityE3) * 0.001f;
    pl.coneDeg   = ld.coneDeg;
    pl.flicker   = ld.flicker;
    pl.lightId   = static_cast<std::uint16_t>(id);
    if (auto* pm = reg.try_get<PropMesh>(prop)) {
        pl.dropM = pm->scale.z * 0.5f;
        // Профиль мерцания едет в биты 0..2 PropMesh.flags → vFlags → prop.frag:
        // emissive поверхности мигает ТОЙ ЖЕ функцией, что свет ([game/flicker.h]).
        pm->flags = static_cast<std::uint8_t>((pm->flags & ~0x07u) |
                                              (ld.flicker & 0x07u));
    }
    reg.emplace_or_replace<PropLight>(prop, pl);
    return prop;
}

std::uint32_t stamp_shield_programs(Registry& reg, const FloorRooms* rooms,
                                    LayerId layer) {
    // Жилой ритм — четыре фазы по две вахты: полный → рабочий → дежурный →
    // тьма (уровни — решение владельца 2026-08-20, план time-watch шаг 2).
    static constexpr std::uint8_t kDwellLevels[4] = {100, 60, 25, 0};
    std::uint32_t n = 0;
    auto view = reg.view<const Transform, const Interactable>();
    for (auto e : view) {
        if (view.get<const Interactable>(e).kind !=
            Interactable::Kind::ElectricalShield)
            continue;
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        ShieldProgram prog{}; // дефолт — круглосуточный полный (S10)
        if (rooms != nullptr) {
            const int cx = static_cast<int>(tr.pos.x / kCellSize);
            const int cy = static_cast<int>(tr.pos.y / kCellSize);
            const int cz = static_cast<int>(tr.pos.z / kCellSize);
            const RoomId rid = room_at(*rooms, cx, cy, cz);
            // Программа — из ДАННЫХ модуля, не из ветки по виду (правило
            // владельца 2026-08-23): объявил «спать» — район дышит жилым
            // ритмом; коридор/цех/улица — круглосуточно.
            if (rid != kNoRoom && rooms->room_declared(rid)[kVerbSleep] > 0)
                std::copy(std::begin(kDwellLevels), std::end(kDwellLevels),
                          std::begin(prog.levels));
        }
        reg.emplace_or_replace<ShieldProgram>(e, prog);
        ++n;
    }
    return n;
}

std::uint32_t assign_lamp_shields(Registry& reg, LayerId layer) {
    struct ShieldRef { vec3 pos; ShieldProgram prog; };
    static std::vector<ShieldRef> shields;
    shields.clear();
    auto sview = reg.view<const Transform, const ShieldProgram>();
    for (auto e : sview) {
        const Transform& tr = sview.get<const Transform>(e);
        if (tr.layer != layer) continue;
        shields.push_back({tr.pos, sview.get<const ShieldProgram>(e)});
    }

    constexpr int kEdge = kRoomBinEdge;
    constexpr int kDim = kMacroDim / kEdge;
    constexpr float kEdgeM = static_cast<float>(kEdge) * kCellSize;
    static_assert(kMacroDim % kEdge == 0, "корзины делят ось тора нацело");
    const auto bin_axis = [](float m) {
        return static_cast<int>(wrapf(m, kWorldExtent) / kEdgeM) & (kDim - 1);
    };
    const auto bin_of = [&](const vec3& p) {
        return (bin_axis(p.z) * kDim + bin_axis(p.y)) * kDim + bin_axis(p.x);
    };
    static std::vector<std::uint32_t> binStart, binItems;
    binStart.assign(static_cast<std::size_t>(kDim) * kDim * kDim + 1, 0);
    for (const ShieldRef& s : shields) ++binStart[bin_of(s.pos) + 1];
    for (std::size_t b = 1; b < binStart.size(); ++b)
        binStart[b] += binStart[b - 1];
    binItems.assign(shields.size(), 0);
    {
        static std::vector<std::uint32_t> cursor;
        cursor.assign(binStart.begin(), binStart.end() - 1);
        for (std::uint32_t i = 0; i < shields.size(); ++i)
            binItems[cursor[bin_of(shields[i].pos)]++] = i;
    }

    std::uint32_t n = 0;
    auto lamps = reg.view<const Transform, PropLight>();
    for (auto e : lamps) {
        const Transform& tr = lamps.get<const Transform>(e);
        if (tr.layer != layer) continue;
        PropLight& pl = lamps.get<PropLight>(e);
        // Фазы — только у общей сети, ровно как power cut (S15.4).
        if (static_cast<FlickerProfile>(pl.flicker) != FlickerProfile::Mains)
            continue;
        if (shields.empty()) continue; // этаж без щитков — круглосуточно

        const int bx = bin_axis(tr.pos.x), by = bin_axis(tr.pos.y),
                  bz = bin_axis(tr.pos.z);
        std::uint32_t best = 0;
        float bestD2 = 0.0f;
        bool have = false;
        for (int r = 0; r <= kDim / 2; ++r) {
            if (have && r >= 2) {
                const float bound = static_cast<float>(r - 1) * kEdgeM;
                if (bestD2 < bound * bound) break;
            }
            for (int dz = -r; dz <= r; ++dz)
                for (int dy = -r; dy <= r; ++dy)
                    for (int dx = -r; dx <= r; ++dx) {
                        const int adx = dx < 0 ? -dx : dx;
                        const int ady = dy < 0 ? -dy : dy;
                        const int adz = dz < 0 ? -dz : dz;
                        if (adx != r && ady != r && adz != r) continue;
                        const int b = (((bz + dz) & (kDim - 1)) * kDim +
                                       ((by + dy) & (kDim - 1))) *
                                          kDim +
                                      ((bx + dx) & (kDim - 1));
                        for (std::uint32_t k = binStart[b]; k < binStart[b + 1];
                             ++k) {
                            const std::uint32_t idx = binItems[k];
                            const float d2 = wrap_dist2(shields[idx].pos,
                                                        tr.pos, kWorldExtent);
                            if (!have || d2 < bestD2 ||
                                (d2 == bestD2 && idx < best)) {
                                best = idx;
                                bestD2 = d2;
                                have = true;
                            }
                        }
                    }
        }
        const ShieldRef& s = shields[best];
        std::copy(std::begin(s.prog.levels), std::end(s.prog.levels),
                  std::begin(pl.phaseLevels));
        pl.phaseOffset = s.prog.phaseOffset;
        ++n;
    }
    return n;
}

std::uint32_t collect_static_prop_mesh_instances(const Registry& reg, LayerId layer,
                                                 std::uint64_t tick,
                                                 std::vector<PropMeshInstance>& out) {
    std::uint32_t n = 0;
    auto view = reg.view<const Transform, const PropMesh, const StaticPropTag>();
    for (auto e : view) {
        const auto& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const auto& mesh = view.get<const PropMesh>(e);
        PropMeshInstance inst{};
        inst.shape     = mesh.shape;
        inst.origin    = tr.pos;
        inst.yaw       = mesh.yaw;
        inst.scale     = mesh.scale;
        inst.matId     = mesh.matId;
        inst.emissive  = mesh.emissive;
        inst.flags     = mesh.flags;
        inst.animPhase = mesh.animPhase;
        // Фаза щитка гасит ПЛАФОН вместе со светом (S15.4 шаг 4): иначе
        // обесточенная фазой лампа светила бы арматурой.
        if (const auto* pl = reg.try_get<const PropLight>(e);
            pl != nullptr &&
            static_cast<FlickerProfile>(pl->flicker) == FlickerProfile::Mains) {
            inst.emissive = static_cast<std::uint8_t>(
                static_cast<float>(inst.emissive) *
                shield_phase_level(pl->phaseLevels, pl->phaseOffset, tick));
        }
        if (reg.all_of<Renderable>(e))
            inst.color = reg.get<Renderable>(e).color;
        out.push_back(inst);
        ++n;
    }
    return n;
}

} // namespace giga::game
