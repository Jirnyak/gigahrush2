#include "game/embody.h"

#include <cmath> // sqrt — закон шага (body_walk_scale)

#include "game/appearance.h" // вид тела — функция записи (S28.8, И5б-2)
#include "game/body_pose.h" // BodyPlan — план тела при рождении (S28.2)
#include "game/equip.h"    // Equipped — the empty decision cells on embodiment
#include "game/guide.h"    // kHumanLegsOfWeight/kHumanGripOfWeight — силы хода при рождении (S30)
#include "world/gravity.h"  // GravityField — стандартная тяжесть, мерило сил тела
#include "world/clearance.h"  // face_clearance_at — закон пробы стены
#include "world/macro_grid.h"
#include "game/faction.h"
#include "game/prop_system.h" // Interactable — a living body is a menu ([conversation.md])
#include "game/rpg.h"      // RpgStats — лист строки на теле
#include "game/combat.h" // Corpse, Dead — метки останков в предикате вселения
// NOTE: #include "game/ai.h" (AiBrain) goes back here when the utility AI is
// adapted to main mob_table -- see tools/branch_port_pending/README.md

#include "core/wrap.h"

namespace giga::game {

namespace {

// Resolve a record's stature to millimetres, substituting a default adult
// height for an unset/blank (zeroed reserve) record so it still embodies sanely.
std::uint16_t resolved_height_mm(std::uint16_t stored) {
    return stored != 0 ? stored : kDefaultHeightMm;
}

} // namespace

bool body_wall_adjacent(const MacroGrid& grid, const vec3& pos) {
    const int cx = wrap_macro(static_cast<int>(pos.x / kCellSize));
    const int cy = wrap_macro(static_cast<int>(pos.y / kCellSize));
    const int cz = wrap_macro(static_cast<int>(pos.z / kCellSize));
    // Четыре боковые грани клетки тела; «стена» = грань, в которую тело не
    // пролезает. Бит грани у младшей клетки оси: минус-грани спрашиваются у
    // минус-соседа ([world/clearance.h]).
    return face_clearance_at(grid, cx, cy, cz, 0) < kBodyClearanceSub ||
           face_clearance_at(grid, cx - 1, cy, cz, 0) < kBodyClearanceSub ||
           face_clearance_at(grid, cx, cy, cz, 1) < kBodyClearanceSub ||
           face_clearance_at(grid, cx, cy - 1, cz, 1) < kBodyClearanceSub;
}

float body_half_height(std::uint16_t height_mm) {
    return resolved_height_mm(height_mm) * 0.001f * 0.5f;
}

float body_mass_kg(std::uint16_t height_mm) {
    const float hm = resolved_height_mm(height_mm) * 0.001f;
    return 22.0f * hm * hm;
}

float eye_lift_of_height(float heightM) {
    // Eyes ~7% below the crown, measured from the body centre (Transform::pos).
    return heightM * 0.5f - heightM * 0.07f;
}

float body_eye_height(std::uint16_t height_mm) {
    return eye_lift_of_height(resolved_height_mm(height_mm) * 0.001f);
}

vec3 body_eye(const vec3& pos, const vec3& half, const GravityFrame& gf) {
    const float h = 2.0f * (gf.axis == 0 ? half.x : gf.axis == 1 ? half.y : half.z);
    const float lift = static_cast<float>(gf.upSign) * eye_lift_of_height(h);
    vec3 eye = pos;
    if (gf.axis == 0) eye.x += lift;
    else if (gf.axis == 1) eye.y += lift;
    else eye.z += lift;
    return eye;
}

float body_reach(std::uint16_t height_mm) {
    // Вывод коэффициента — в заголовке: середина табличной полосы 2.2-2.6 м
    // у медианного роста, 2.4 / 1.75 = 1.37 (до центра цели вдоль луча).
    return resolved_height_mm(height_mm) * 0.001f * 1.37f;
}

float body_walk_scale(std::uint16_t height_mm, float gravityMps2) {
    const float g0 = length(GravityField{}.global);
    if (gravityMps2 <= 0.0f || g0 <= 0.0f) return 0.0f;
    return std::sqrt(static_cast<float>(resolved_height_mm(height_mm)) /
                     static_cast<float>(kDefaultHeightMm) * (gravityMps2 / g0));
}

float body_strength(const RpgStats& sheet) {
    return static_cast<float>(carry_capacity_g(sheet)) /
           static_cast<float>(kCarryBaseG);
}

void body_forces(Climb& c, float bodyKg, const RpgStats& sheet) {
    // Мерило — стандартная тяжесть мира (поле по умолчанию, а не литерал 9.81):
    // пустое тело средней силы при 1g поднимается ровно этой долей своей
    // скорости, а ноша и живая тяжесть входят в законе физики.
    const float weight0 = bodyKg * length(GravityField{}.global);
    const float str = body_strength(sheet);
    c.legs = kHumanLegsOfWeight * weight0 * str;
    c.grip = kHumanGripOfWeight * weight0 * str;
}

Entity embody(Registry& reg, NpcPool& pool, NpcId id, LayerId layer) {
    if (!pool.valid(id)) return entt::null;

    Entity e = reg.create();
    reg.emplace<NpcRef>(e, NpcRef{id, pool.generation(id)});

    Transform tr;
    tr.pos = embody_cell_centre(pool, id);
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e);

    // Stature drives the collider: half-width one for all (kBodyHalfWidth —
    // из него же выведен клиренс-габарит), half-height from height.
    float hh = body_half_height(pool.height_mm(id));
    reg.emplace<AABB>(e, AABB{vec3{kBodyHalfWidth, kBodyHalfWidth, hh}});
    // Universal mass from stature ([embody.h] body_mass_kg). Feeds E = m*v^2/2
    // (fall damage) and p = m*v everywhere. This is the BODY only; what it is
    // CARRYING is folded in by `encumbrance_step` ([encumbrance.h]), which is what
    // makes a loaded fall hurt more through the same law rather than a new one.
    reg.emplace<Mass>(e, Mass{body_mass_kg(pool.height_mm(id))});
    reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});
    // Default impulse (5.0, [ecs/components.h]) on purpose: impact.h derives
    // kImpactFreeSpeed = 6.5 FROM a 5 m/s landing plus a step off a 2 m cell
    // (~6.3), so the margin only exists if the jump actually is 5. The 6.5
    // that used to sit here re-used the threshold as the impulse and zeroed
    // the derived margin — a live player landed exactly on the bleed line.
    reg.emplace<Jump>(e, Jump{});
    // ХОД ПРОТИВ ВЕСА (CANON S30) — силы тела дверью `body_forces`: доля СВОЕГО
    // веса без ноши × сила листа (п.7). Здесь — первые, дальше их держит живыми
    // шаг ноши (`encumbrance_step`). Исполнит физика, замысел поставит писатель
    // ходьбы.
    Climb climb;
    body_forces(climb, body_mass_kg(pool.height_mm(id)), pool.rpg(id));
    reg.emplace<Climb>(e, climb);

    // АНКЕТА ТЕЛА — ЛИСТ ЕГО СТРОКИ (шаг 3 анкеты, S30 п.7): любое воплощение
    // кладёт лист записи как есть, без ролла. Живой лист — правда, пока тело
    // стоит (опыт за убитых, очки); `fold_back` сливает его обратно в строку,
    // и следующее воплощение того же жителя продолжает с того же места.
    reg.emplace<RpgStats>(e, pool.rpg(id));

    // Render skin: a faction-tinted box the size of the collider. Cosmetic only
    // (the body pass reads it; the sim never does), so the whole embodied crowd
    // is visible out of the box.
    reg.emplace<Renderable>(e, Renderable{faction_color(pool.faction(id), id)});
    // План тела (CANON S28.2): по нему живой рисуется частями и по нему же
    // умирает. Гуманоид — у всех жителей; вид тела движок не знает.
    reg.emplace<BodyPlan>(e, BodyPlan{FormId::Humanoid});
    // ВИД — чистая функция записи (S28.8): не сейвится, считается заново при
    // каждом воплощении; силуэт выбирает строка data/silhouettes.csv.
    reg.emplace<Appearance>(e, appearance_of(pool.sex(id), pool.age(id),
                                             pool.faction(id), id));

    // Every living body is an interaction target ([conversation.md]): E opens
    // the option menu — talk, quest, barter, the games to come. The player's
    // own body carries it too (no special case; the finders skip self).
    reg.emplace<Interactable>(
        e, Interactable{Interactable::Kind::Npc, true});

    // Utility-AI transient state ([ai.md]): 0..100 needs seeded deterministically
    // from the stable id, and an empty hysteresis/stagger brain. Both materialise
    // on embodiment and fold away with the entity, like Transform/Velocity —
    // hp/inventory stay canonical in the pool row ([npcs.md]). The player gets
    // them too (harmless: ai_step skips camera-holders), so a body-swap needs no
    // special case — the new body simply starts with a fresh, seeded set of needs.
    // PARKED, and this one is a design conflict rather than a missing include. The
    // branch attached Needs as an ECS component here and seeded it per entity. main
    // keeps the survival clock in the POOL ROW on purpose: the elevator fold_back ->
    // embody_as_player DESTROYS the player body, so a component would silently reset
    // the clock on every floor change -- a trip clock quietly becoming a floor clock.
    // AiBrain (hysteresis/stagger) is legitimately per-entity and comes back with the
    // adapted utility AI. See tools/branch_port_pending/README.md.

    pool.set_embodied(id, true);
    return e;
}

Entity embody_as_player(Registry& reg, NpcPool& pool, NpcId id, LayerId layer) {
    Entity e = embody(reg, pool, id, layer);
    if (e == entt::null) return e;

    take_camera(reg, pool, e, id);

    // Лист игрока своего ролла больше не имеет: его положил `embody` из строки,
    // как любому телу (шаг 3 анкеты). Строка рождается с роллом `random_rpg`
    // того же сида (id записи), поэтому лист прежний бит-в-бит.

    // The equip DECISION cells, all empty ([equip.h]): the player decides by
    // hand, so a fresh embodiment fights with fists until `equip` says
    // otherwise. No auto-equip — its absence here is the design, not a gap.
    reg.emplace_or_replace<Equipped>(e, Equipped{});
    return e;
}

void take_camera(Registry& reg, NpcPool& pool, Entity e, NpcId id) {
    // The camera sits at THIS body's eye height, so swapping into a shorter or
    // taller record immediately views from its stature.
    CameraTag cam;
    cam.eyeOffset = vec3{0.0f, 0.0f, body_eye_height(pool.height_mm(id))};
    reg.emplace_or_replace<CameraTag>(e, cam);
    // Скорость — шаг закона походки ([game/guide.h]); дальше её каждый тик
    // переписывает оболочка той же дверью `gait_speed`, что ведёт жителя.
    // (Прежние 7.0 — третий дом особой скорости игрока, снесён 2026-12-01.)
    reg.emplace_or_replace<Controller>(e,
                                       Controller{kWalkSpeedMps, {0, 0, 0}, false});
    pool.set_player(id, true);
    // Фракцию дверь НЕ трогает (владелец 2026-12-01): вселился — стал тем, в
    // кого вселился, вражда и маскировка следуют за телом, как анкета.
    // «Своим» запись делает только старт новой игры ([floor_stream.cpp]).
}

void sheets_to_rows(const Registry& reg, NpcPool& pool) {
    auto view = reg.view<const NpcRef, const RpgStats>();
    for (auto e : view) {
        const NpcRef& ref = view.get<const NpcRef>(e);
        if (!npc_ref_current(pool, ref)) continue;
        pool.rpg(ref.id) = view.get<const RpgStats>(e);
    }
}

SheetCensus sheet_census(const Registry& reg, const NpcPool& pool, LayerId layer) {
    SheetCensus out;
    auto view = reg.view<const NpcRef, const RpgStats, const Transform>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        const NpcRef& ref = view.get<const NpcRef>(e);
        if (!npc_ref_current(pool, ref) || !pool.alive(ref.id)) continue;
        const RpgStats& live = view.get<const RpgStats>(e);
        const RpgStats& row = pool.rpg(ref.id);
        ++out.bodies;
        if (live.level > out.top) out.top = live.level;
        if (live.level > row.level) out.levels += live.level - row.level;
        if (live.level > row.level || live.xp > row.xp) ++out.grown;
    }
    return out;
}

bool possessable(Registry& reg, const NpcPool& pool, Entity e) {
    const NpcRef* ref = reg.try_get<const NpcRef>(e);
    if (!ref) return false;
    // Первая нога — ССЫЛКА ЖИВА ЧЕРЕЗ ВРЕМЯ (S20.3). Голый слот лгал: щуп
    // владельца поймал gen ref=0 против pool=1, то есть слот уже переиспользован.
    if (!npc_ref_current(pool, *ref)) return false;
    if (!pool.alive(ref->id)) return false;
    // Вторая нога — ЭТО НЕ ОСТАНКИ. Слот может совпасть, а тело всё равно быть
    // трупом: Corpse/Dead — метки останков, RigidBody/BodySegment — тело,
    // которым уже владеет солвер (physics_step такие пропускает, и вселившийся
    // игрок просто не ходил бы).
    if (reg.any_of<Corpse, Dead, RigidBody, BodySegment>(e)) return false;
    return true;
}

void fold_back(Registry& reg, NpcPool& pool, const NpcRef& ref, Entity e) {
    const NpcId id = ref.id;
    if (npc_ref_current(pool, ref) && reg.valid(e)) {
        // Freeze the live state back into the cold record: position -> macro
        // cell (clamped into the 0..255 cell range), then de-embody.
        if (auto* tr = reg.try_get<Transform>(e)) {
            pool.cx(id) = cell_of_body(tr->pos.x);
            pool.cy(id) = cell_of_body(tr->pos.y);
            pool.cz(id) = cell_of_body(tr->pos.z);
        }
        // Живой лист — обратно в строку: опыт и очки, нажитые телом, переживают
        // свёртку (обратная дверь к `embody`, шаг 3 анкеты).
        if (const RpgStats* rs = reg.try_get<const RpgStats>(e))
            pool.rpg(id) = *rs;
        pool.set_embodied(id, false);
        pool.set_player(id, false);
    }
    if (reg.valid(e)) reg.destroy(e);
}


} // namespace giga::game
