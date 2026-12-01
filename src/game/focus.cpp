#include "game/focus.h"

#include "ecs/components.h"    // Transform
#include "game/prop_system.h"  // Interactable, PropMesh, PropOf
#include "game/prop_verb.h"    // serve_prop_verb — табличка навеса деяния
#include "world/los.h"         // sub_march — единственный субвоксельный луч
#include "world/world.h"

namespace giga::game {

namespace {

// Полураствор конуса прицеливания: цель засчитана, если её центр лежит не
// дальше kAimSlackM метров от оси взгляда. Выведено, а не назначено:
// самая мелкая цель — кнопка лифта 0.18×0.26 м (data/props.csv), и по
// центру такой в упор попасть нельзя без «липкости» примерно её половины;
// 0.35 м = радиус, при котором прицел прощает промах в полкнопки и всё ещё
// не хватает соседнюю дверь (проёмы разнесены на клетку, 2 м).
// ИСПРАВЛЕНО ЗАМЕРОМ (GIGA_FOCUS_DBG, 2026-08-28): линейный допуск 0.35 м
// давал «209 целей в досягаемости, В КОНУСЕ НОЛЬ» — на дистанции 2.5 м это
// 8°, то есть требование попасть почти в центр объекта. Прицел стал
// УГЛОВЫМ и от СИЛУЭТА: цель наведена, если луч проходит внутри её
// габарита (PropMesh::scale из props.csv; у дверного проёма — клетка) плюс
// человеческий разброс tan(12°) с полом 0.20 м вблизи.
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
    // ПОРЯДОК АРГУМЕНТОВ: wrap_delta_f(a, b) = b - a ([core/wrap.h]), то
    // есть «от eye к p» — это (eye, p), а не (p, eye). Инверсия знака здесь
    // считала ВСЕ цели стоящими позади игрока: третья причина немого
    // прицела (первые две — своя формула взгляда и марш из материи).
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
bool blocked(const World& w, const vec3& eye, const vec3& dir,
             const vec3& target, float along) {
    if (along <= 0.05f) return false;
    // Старт СМЕЩЁН вперёд на четверть метра: у sub_march «стартовый
    // субвоксель участвует» (пуля, рождённая в материи, ею и стоит), а глаз
    // стоит в клетке, где почти всегда есть материя — марш возвращал
    // касание t=0 и заслонял ВСЁ. Это и была вторая половина дефекта «двери
    // не реагируют, таблички нет».
    const vec3 from{eye.x + dir.x * kVoxelSize, eye.y + dir.y * kVoxelSize,
                    eye.z + dir.z * kVoxelSize};
    SubRayHit hit;
    if (!sub_march(w.grid(), from, target, hit)) return false;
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
        // СИЛУЭТ — ИЗ ГАБАРИТА САМОЙ ЦЕЛИ; у тела он объявлен так же
        // честно, как у пропа: AABB::half ставят И embody (стать →
        // полуросты), И посев мобов; труп — ТА ЖЕ сущность, что моб.
        // Литерал 0.45 был вдвое меньше тела (по z ~0.9) и запрещал прицел
        // в упор: центр тела ~0.75 м ниже глаза, допуск сходился только
        // дальше 1.43 м — труп под ногами и NPC вплотную были ненаводимы.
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
        if (blocked(w, eye, dir, tr.pos, c.along)) continue;
        ++dbg.entSeen;
        bestAlong = c.along;
        best.what = Focus::What::Entity;
        best.entity = e;
        best.portal = kNoPortal;
        best.kind = it.kind;
        best.pos = tr.pos;
        best.dist = c.along;
    }

    // 2. Дверные группы — механизм-створки пропускаются (ими владеет
    // машина, актор их не трогает: [game/door.h]). Представитель объёма —
    // centre группы, выведенный при объявлении ([world/mask.h]).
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
        if (blocked(w, eye, dir, pp, c.along)) continue;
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
        // НАВЕС ДЕЯНИЯ НУЖДЫ (CANON S27.1, S32 П4б): у интерактора табличка —
        // имя ЕЁ деяния («сон», «трапеза», «питьё», «облегчение»), из строки
        // actions.csv по глаголу строки `interactables.csv`.
        if (reg != nullptr && reg->valid(f.entity)) {
            if (const Interactable* ia = reg->try_get<Interactable>(f.entity)) {
                if (f.kind == Interactable::Kind::Serve) {
                    const VerbId v = serve_interact_verb(ia->row);
                    if (v < kVerbCount) return kActionNames[kVerbAction[v]];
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
