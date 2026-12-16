#include "game/focus.h"

#include "ecs/components.h"
#include "game/prop_system.h"
#include "game/prop_verb.h"
#include "world/los.h"
#include "world/world.h"

namespace giga::game {

namespace {

// tan 12° — человеческий разброс сверх габарита цели; вблизи не уже kAimFloorM
constexpr float kAimConeTan = 0.21f;
constexpr float kAimFloorM = 0.20f;

struct Cand {
    float along = 0.0f; // расстояние вдоль луча
    float off = 0.0f;   // отклонение от оси
};

// Тороидальная 3D-дистанция глаз→точка — для диагностики «где ближайший
// кандидат» ([FocusDebug]); выбор цели её не читает, он живёт на (along, off).
float wrap_dist(const vec3& eye, const vec3& p) {
    const float dx = wrap_delta_f(eye.x, p.x, kWorldExtent);
    const float dy = wrap_delta_f(eye.y, p.y, kWorldExtent);
    const float dz = wrap_delta_f(eye.z, p.z, kWorldExtent);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Проекция точки на луч: (along, off). along < 0 — цель позади.
Cand project(const vec3& eye, const vec3& dir, const vec3& p) {
    const float dx = wrap_delta_f(eye.x, p.x, kWorldExtent);
    const float dy = wrap_delta_f(eye.y, p.y, kWorldExtent);
    const float dz = wrap_delta_f(eye.z, p.z, kWorldExtent);
    Cand c;
    c.along = dx * dir.x + dy * dir.y + dz * dir.z;
    const float ox = dx - dir.x * c.along;
    const float oy = dy - dir.y * c.along;
    const float oz = dz - dir.z * c.along;
    c.off = std::sqrt(ox * ox + oy * oy + oz * oz);
    return c;
}

// Стена между глазом и целью? Марш — субвоксельный (единственный в дереве);
// касание ЗА целью не считается заслоном.
bool blocked(const Registry& reg, const World& w, LayerId layer,
             const vec3& eye, const vec3& dir, const vec3& target, float along,
             Entity self) {
    if (along <= 0.05f) return false;
    const vec3 from{eye.x + dir.x * kVoxelSize, eye.y + dir.y * kVoxelSize,
                    eye.z + dir.z * kVoxelSize};
    SubRayHit hit;
    Entity prop = entt::null;
    if (!solid_march(reg, w.grid(), layer, from, target, hit, prop))
        return false;
    if (hit.pinned) return prop != self;
    // Заслон засчитан, только если он ближе цели на полклетки — иначе марш
    // ловит саму цель (полотно двери, корпус пропа).
    const float seg = along - kVoxelSize;
    return hit.t * seg < seg - kCellSize * 0.5f;
}

} // namespace

Focus focus_pick_debug(const Registry& reg, const World& w, LayerId layer,
                       const vec3& eye, const vec3& dir, float reachM,
                       const Doors& doors, FocusDebug& dbg, Entity self) {
    Focus best;
    float bestAlong = 1e9f;

    auto slack_for = [](float along, float halfExtent) {
        const float ang = along * kAimConeTan;
        return halfExtent + (ang > kAimFloorM ? ang : kAimFloorM);
    };
    auto consider = [&](float along, float off, float reach, float halfExt) {
        if (along <= 0.0f || along > reach) return false;
        if (off > slack_for(along, halfExt)) return false;
        return along < bestAlong;
    };

    // 1. Сущности с Interactable — вид и досягаемость из таблицы.
    auto view = reg.view<const Interactable, const Transform>();
    for (auto e : view) {
        // Своё тело — не цель: оно тоже Interactable ([game/embody.cpp],
        // «finders skip self») и без пропуска перебивает всё как ближайшее.
        if (e == self) continue;
        const Interactable& it = view.get<const Interactable>(e);
        if (!it.active) continue;
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        ++dbg.entTotal;
        const float d3 = wrap_dist(eye, tr.pos);
        if (d3 < dbg.nearEntDist) {
            dbg.nearEntDist = d3;
            dbg.nearEntPos = tr.pos;
        }
        const Cand c = project(eye, dir, tr.pos);
        float half = 0.45f; // последняя страховка: габарита нет вовсе
        if (const auto* pm = reg.try_get<PropMesh>(e)) {
            const float mx =
                pm->scale.x > pm->scale.y ? pm->scale.x : pm->scale.y;
            half = 0.5f * (mx > pm->scale.z ? mx : pm->scale.z);
        } else if (const auto* bb = reg.try_get<AABB>(e)) {
            const float mx =
                bb->half.x > bb->half.y ? bb->half.x : bb->half.y;
            half = mx > bb->half.z ? mx : bb->half.z;
        }
        if (c.along > 0.0f && c.along <= reachM) ++dbg.entReach;
        if (c.along > 0.0f && c.along <= reachM &&
            c.off <= slack_for(c.along, half))
            ++dbg.entCone;
        if (!consider(c.along, c.off, reachM, half)) continue;
        if (blocked(reg, w, layer, eye, dir, tr.pos, c.along, e)) continue;
        ++dbg.entSeen;
        bestAlong = c.along;
        best.what = Focus::What::Entity;
        best.entity = e;
        best.portal = kNoPortal;
        best.kind = it.kind;
        best.pos = tr.pos;
        best.dist = c.along;
    }

    for (std::uint32_t i = 0; i < doors.list.size(); ++i) {
        const MaskGroup& p = doors.list[i];
        if (p.mechanism) continue;
        ++dbg.portTotal;
        const vec3 pp = p.centre;
        const float d3 = wrap_dist(eye, pp);
        if (d3 < dbg.nearPortDist) {
            dbg.nearPortDist = d3;
            dbg.nearPortPos = pp;
        }
        const Cand c = project(eye, dir, pp);
        const float halfDoor = kCellSize * 0.5f;
        if (c.along > 0.0f && c.along <= reachM) ++dbg.portReach;
        if (c.along > 0.0f && c.along <= reachM &&
            c.off <= slack_for(c.along, halfDoor))
            ++dbg.portCone;
        if (!consider(c.along, c.off, reachM, halfDoor)) continue;
        if (blocked(reg, w, layer, eye, dir, pp, c.along, entt::null))
            continue;
        ++dbg.portSeen;
        bestAlong = c.along;
        best.what = Focus::What::Portal;
        best.entity = entt::null;
        best.portal = i;
        best.pos = pp;
        best.dist = c.along;
    }

    return best;
}

Focus focus_pick(const Registry& reg, const World& w, LayerId layer,
                 const vec3& eye, const vec3& dir, float reachM,
                 const Doors& doors, Entity self) {
    FocusDebug ignored;
    return focus_pick_debug(reg, w, layer, eye, dir, reachM, doors, ignored,
                            self);
}

const char* focus_prompt(const Focus& f, const World& w, const Doors& doors,
                         const Registry* reg) {
    switch (f.what) {
    case Focus::What::Entity:
        if (reg != nullptr && reg->valid(f.entity)) {
            if (const Interactable* ia = reg->try_get<Interactable>(f.entity)) {
                if (f.kind == Interactable::Kind::Serve) {
                    const VerbId v = serve_interact_verb(ia->row);
                    if (v < kVerbCount)
                        return kActionNames[serve_interact_act(ia->row, v)];
                }
                if (interact_valid(ia->row))
                    return interact_def(ia->row).prompt;
            }
        }
        return interact_def(f.kind).prompt; // текст — из таблицы, не литерал
    case Focus::What::Portal:
        if (f.portal >= doors.list.size()) return nullptr;
        return door_closed(w, doors.list[f.portal]) ? "ОТКРЫТЬ ДВЕРЬ"
                                                    : "ЗАКРЫТЬ ДВЕРЬ";
    default:
        return nullptr;
    }
}

} // namespace giga::game
