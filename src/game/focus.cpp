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
    float along = 0.0f;
    float off = 0.0f;
};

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

// Полуразмер вещи: модель, иначе коробка тела; последняя страховка — габарита нет вовсе
float interact_half(const Registry& reg, Entity e) {
    if (const auto* pm = reg.try_get<const PropMesh>(e)) {
        const float mx = pm->scale.x > pm->scale.y ? pm->scale.x : pm->scale.y;
        return 0.5f * (mx > pm->scale.z ? mx : pm->scale.z);
    }
    if (const auto* bb = reg.try_get<const AABB>(e)) {
        const float mx = bb->half.x > bb->half.y ? bb->half.x : bb->half.y;
        return mx > bb->half.z ? mx : bb->half.z;
    }
    return 0.45f;
}

// Заслон засчитан, только если он ближе цели на полклетки: иначе марш ловит саму цель
bool walled(const Registry& reg, const World& w, LayerId layer, const vec3& eye,
            const vec3& target, Entity self) {
    const vec3 d{wrap_delta_f(eye.x, target.x, kWorldExtent),
                 wrap_delta_f(eye.y, target.y, kWorldExtent),
                 wrap_delta_f(eye.z, target.z, kWorldExtent)};
    const float dist = length(d);
    if (dist <= kVoxelSize) return false;
    const float step = kVoxelSize / dist;
    const vec3 from{eye.x + d.x * step, eye.y + d.y * step, eye.z + d.z * step};
    SubRayHit hit;
    Entity prop = entt::null;
    const vec3 to{eye.x + d.x, eye.y + d.y, eye.z + d.z};
    if (!solid_march(reg, w.grid(), layer, from, to, hit, prop)) return false;
    if (hit.pinned) return prop != self;
    const float seg = dist - kVoxelSize;
    return hit.t * seg < seg - kCellSize * 0.5f;
}

}

bool interactor_in_reach(const Registry& reg, const World& w, LayerId layer, Entity e,
                         const vec3& eye, float reachM) {
    if (!reg.valid(e)) return false;
    const Interactable* it = reg.try_get<const Interactable>(e);
    const Transform* tr = reg.try_get<const Transform>(e);
    if (it == nullptr || tr == nullptr || tr->layer != layer) return false;
    const float dx = wrap_delta_f(eye.x, tr->pos.x, kWorldExtent);
    const float dy = wrap_delta_f(eye.y, tr->pos.y, kWorldExtent);
    const float dz = wrap_delta_f(eye.z, tr->pos.z, kWorldExtent);
    const float lim = reachM + interact_half(reg, e);
    if (dx * dx + dy * dy + dz * dz > lim * lim) return false;
    return !walled(reg, w, layer, eye, tr->pos, e);
}

Focus focus_pick(const Registry& reg, const World& w, LayerId layer,
                 const vec3& eye, const vec3& dir, float reachM, Entity self) {
    Focus best;
    float bestAlong = 1e9f;

    auto view = reg.view<const Interactable, const Transform>();
    for (auto e : view) {
        // своё тело — тоже интерактор и без пропуска перебивает всё как ближайшее
        if (e == self) continue;
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const Cand c = project(eye, dir, tr.pos);
        if (c.along <= 0.0f || c.along >= bestAlong) continue;
        const float cone = c.along * kAimConeTan;
        if (c.off > interact_half(reg, e) + (cone > kAimFloorM ? cone : kAimFloorM)) continue;
        if (!interactor_in_reach(reg, w, layer, e, eye, reachM)) continue;
        bestAlong = c.along;
        best.entity = e;
        best.kind = interact_def(view.get<const Interactable>(e).row).kind;
        best.pos = tr.pos;
        best.dist = c.along;
    }
    return best;
}

const char* focus_prompt(const Focus& f, const Registry* reg) {
    if (!f.valid()) return nullptr;
    if (reg != nullptr && reg->valid(f.entity)) {
        if (const Interactable* ia = reg->try_get<const Interactable>(f.entity)) {
            if (f.kind == InteractKind::Serve) {
                const VerbId v = serve_interact_verb(ia->row);
                if (v < kVerbCount) return kActionNames[serve_interact_act(ia->row, v)];
            }
            return interact_def(ia->row).prompt;
        }
    }
    return interact_def(f.kind).prompt;
}

}
