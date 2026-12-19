#include "game/prop_light.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "ecs/components.h"
#include "game/flicker.h"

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

float lamp_network_level_01(const NetworkField& network, NetworkDomain dom,
                            const vec3& pos, const SubVoxelAnchor* anchor,
                            std::uint64_t simTick) {
    static constexpr int kOff[7][3] = {
        {0, 0, 0},
        {1, 0, 0}, {-1, 0, 0},
        {0, 1, 0}, {0, -1, 0},
        {0, 0, 1}, {0, 0, -1},
    };
    std::uint8_t best = 0u;
    if (std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z)) {
        const int cx = cell_of_metres(pos.x);
        const int cy = cell_of_metres(pos.y);
        const int cz = cell_of_metres(pos.z);
        for (const auto& d : kOff) {
            const std::uint8_t lv = network_cell_level(
                network, dom, cx + d[0], cy + d[1], cz + d[2], simTick);
            if (lv > best) best = lv;
        }
    }
    if (anchor != nullptr) {
        const std::uint8_t lv = network_cell_level(
            network, dom, anchor->cx, anchor->cy, anchor->cz, simTick);
        if (lv > best) best = lv;
    }
    return static_cast<float>(best) * (1.0f / 255.0f);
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
        if (pl.slot != kNoLightSlot) {
            ++c.glowing;
            if (pl.slot > c.maxSlot) c.maxSlot = pl.slot;
        }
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
    const auto fl = static_cast<FlickerProfile>(ld.flicker);
    if (fl == FlickerProfile::Mains || fl == FlickerProfile::Crt ||
        fl == FlickerProfile::Arc)
        pl.networkDomain = static_cast<std::uint8_t>(NetworkDomain::Power);
    if (auto* pm = reg.try_get<PropMesh>(prop)) {
        pl.dropM = pm->scale.z * 0.5f;
        pm->flags = static_cast<std::uint8_t>((pm->flags & ~0x07u) |
                                              (ld.flicker & 0x07u));
    }
    reg.emplace_or_replace<PropLight>(prop, pl);
    return prop;
}

vec3 lamp_point(const Registry& reg, Entity e, const vec3& pos, const PropLight& pl) {
    const Transform* tr = reg.try_get<const Transform>(e);
    return pos + quat_rotate(tr != nullptr ? tr->q : quat{}, vec3{0.0f, 0.0f, -pl.dropM});
}

void lamp_levels_step(const Registry& reg, LayerId layer, LampTable& t,
                      const NetworkField* network, std::uint64_t simTick) {
    t.level.assign(t.base.begin(), t.base.end());
    t.level.resize(t.lamps.size(), 0.0f);
    auto view = reg.view<const Transform, const PropLight, const StaticPropTag>();
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        const PropLight& pl = view.get<const PropLight>(e);
        if (tr.layer != layer || pl.slot >= t.level.size()) continue;
        const Interactable* ia = reg.try_get<const Interactable>(e);
        float level = ia != nullptr && !ia->active ? 0.0f : pl.intensity;
        if (level > 0.0f && network != nullptr && network->built() &&
            pl.networkDomain < kNetworkCount) {
            const auto dom = static_cast<NetworkDomain>(pl.networkDomain);
            if (network->has_domain(dom)) {
                const SubVoxelAnchor* anc = reg.try_get<const SubVoxelAnchor>(e);
                level *= lamp_network_level_01(*network, dom, tr.pos, anc, simTick);
            }
        }
        t.level[pl.slot] = level;
    }
}

void lamp_table_rebuild(FloorLights& fl, Registry& reg, LayerId layer, bool reset,
                        std::uint32_t bakedTag, const NetworkField* network,
                        std::uint64_t simTick) {
    constexpr std::uint32_t kSlotAlive = 0xFFFFFFFFu;
    LampTable& t = fl.table;
    if (reset) {
        t.lamps.clear();
        t.base.clear();
        t.hands.clear();
        fl.bakedSlotById.clear();
        fl.slotDeadGen.clear();
    }
    fl.slotDeadGen.resize(t.lamps.size(), kSlotAlive);
    fl.bakedSlots.clear();
    fl.bakedSlots.reserve(fl.baked.size());
    fl.confirmed.assign(t.lamps.size(), 0u);
    std::uint32_t recycleCursor = 0;
    const auto take_dead_slot = [&]() -> std::uint32_t {
        for (; recycleCursor < t.lamps.size(); ++recycleCursor) {
            const std::uint32_t i = recycleCursor;
            if (fl.confirmed[i] || fl.slotDeadGen[i] == kSlotAlive) continue;
            if (fl.slotDeadGen[i] >= bakedTag) continue;
            ++recycleCursor;
            return i;
        }
        return kNoLightSlot;
    };
    const auto put_lamp = [&](std::uint32_t slot, const vec3& pos, float radiusM,
                              const vec3& color, float baseLevel) -> std::uint32_t {
        if (slot >= t.lamps.size()) slot = take_dead_slot();
        if (slot >= t.lamps.size()) {
            slot = static_cast<std::uint32_t>(t.lamps.size());
            t.lamps.emplace_back();
            t.base.push_back(0.0f);
            fl.slotDeadGen.push_back(kSlotAlive);
            fl.confirmed.push_back(0u);
        }
        t.lamps[slot] = {pos, radiusM, color};
        t.base[slot] = baseLevel;
        fl.confirmed[slot] = 1u;
        fl.slotDeadGen[slot] = kSlotAlive;
        return slot;
    };
    auto lampView = reg.view<const Transform, PropLight>();
    for (auto e : lampView) {
        const Transform& tr = lampView.get<const Transform>(e);
        PropLight& pl = lampView.get<PropLight>(e);
        if (tr.layer != layer || !reg.all_of<StaticPropTag>(e)) {
            pl.slot = kNoLightSlot;
            continue;
        }
        pl.slot = put_lamp(pl.slot, lamp_point(reg, e, tr.pos, pl), pl.radiusM,
                           pl.color, 0.0f);
    }
    fl.byId.clear();
    fl.byId.swap(fl.bakedSlotById);
    std::sort(fl.byId.begin(), fl.byId.end());
    fl.bakedSlotById.reserve(fl.baked.size());
    for (const BakedLight& bl : fl.baked) {
        std::uint32_t slot = kNoLightSlot;
        const auto it = std::lower_bound(
            fl.byId.begin(), fl.byId.end(),
            std::pair<std::uint32_t, std::uint32_t>{bl.id, 0u});
        if (it != fl.byId.end() && it->first == bl.id) slot = it->second;
        slot = put_lamp(slot, bl.pos, bl.radiusM, bl.color, bl.intensity);
        fl.bakedSlots.push_back(slot);
        if (slot != kNoLightSlot) fl.bakedSlotById.emplace_back(bl.id, slot);
    }
    std::uint32_t tombstoned = 0;
    for (std::size_t i = 0; i < t.lamps.size(); ++i) {
        if (fl.confirmed[i]) continue;
        if (t.lamps[i].radiusM == 0.0f) continue;
        t.lamps[i].radiusM = 0.0f;
        t.base[i] = 0.0f;
        fl.slotDeadGen[i] = fl.tableGen;
        ++tombstoned;
    }
    if (tombstoned > 0)
        std::fprintf(stderr,
                     "[свет] ламп погасло %u: слоты остаются до следующего бейка "
                     "видимости, номера остальных не сдвигаются; слотов %zu\n",
                     tombstoned, t.lamps.size());
    ++fl.tableGen;
    lamp_levels_step(reg, layer, t, network, simTick);
}

std::uint32_t collect_static_prop_mesh_instances(const Registry& reg, LayerId layer,
                                                 std::vector<PropMeshInstance>& out) {
    std::uint32_t n = 0;
    auto view = reg.view<const Transform, const PropMesh, const StaticPropTag>();
    for (auto e : view) {
        const auto& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const auto& mesh = view.get<const PropMesh>(e);
        PropMeshInstance inst{};
        inst.origin    = tr.pos;
        inst.rot       = tr.q;
        inst.scale     = mesh.scale;
        inst.matId     = mesh.matId;
        inst.flags     = mesh.flags;
        if (const auto* pl = reg.try_get<const PropLight>(e)) inst.lightSlot = pl->slot;
        if (const auto* r = reg.try_get<const Renderable>(e)) {
            inst.color = r->color;
            inst.mesh = r->mesh;
            inst.layer = r->layer;
        }
        out.push_back(inst);
        ++n;
    }
    return n;
}

} // namespace giga::game
