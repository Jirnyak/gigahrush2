#include "game/prop_system.h"
#include "ecs/components.h"
#include "game/body_look.h"       // body_part_mesh/layer — части трупа видом (И5в)
#include "game/body_mesh_table.h" // силуэт × сегмент -> меш — части трупа (И5б-3)
#include "game/body_pose.h"       // поза покоя формы — раскладка трупа (S28)
#include "game/room.h"            // room_at/declared — room_stand_spots
#include "game/room_supply.h"     // живые хуки: проп встал += / умер −= (S12.4)
#include "game/verb_table.h"      // prop_fits_room
#include "sim/cell_bins.h"
#include "sim/rigid.h"            // rigid_attach_* — детач на рагдолл-ядро
#include "world/anchor.h"
#include "world/destruct.h"       // pour_matter — вылив наполнения (всё — материя)
#include "world/gravity.h"        // GravityFrame/gravity_frames — «пол» и «потолок» СЛОВА ФРЕЙМА
#include "world/material_props.h" // kMatDensity/kMatHardness — масса и e/μ
#include "world/surface.h"
#include "sim/physics.h"          // aabb_overlaps_solid — габарит вещи по атомам
#include "world/macro_grid.h"
#include "world/materials.h"
#include "world/types.h"
#include "world/world.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include <unordered_set>
#include <cstdio>
#include "core/wrap.h"
#include "core/rng.h"

namespace giga::game {


// Map table ordinals (data/props.csv) onto the live enums. Unknown values
// fall back to safe defaults so a bad CSV row cannot crash the seeder.
static PropFallMode fall_mode_from_u8(std::uint8_t v) {
    switch (v) {
    case 1:  return PropFallMode::RagdollRoll;
    case 2:  return PropFallMode::GpuHandoff;
    default: return PropFallMode::SimpleFall;
    }
}

// Swap StaticPropTag -> DynamicBodyTag without destroying the entity
// ([jirnyak.md] §18 — static set / body collector filter, no recreate).
static void mark_dynamic(Registry& reg, Entity prop) {
    if (reg.all_of<StaticPropTag>(prop)) {
        reg.remove<StaticPropTag>(prop);
        // Сорванный носитель перестаёт давать ОСНАЩЕНИЕ комнаты (живой хук
        // supply, S12.4, S32 П4б): сожгли диван — предложение вернулось к
        // объявленному.
        if (const auto* ia = reg.try_get<Interactable>(prop))
            if (interact_valid(ia->row))
                if (const auto* t = reg.try_get<Transform>(prop))
                    supply_interact_at(reg, t->pos, ia->row, -1);
    }
    reg.emplace_or_replace<DynamicBodyTag>(prop);
}

static void destroy_prop_at(Registry& reg, World* world, Entity prop,
                            const vec3& impulse, const vec3& pos,
                            EventBus& bus, ParticleBurstQueue* bursts,
                            std::vector<std::uint32_t>* dirtyCells,
                            std::uint32_t seed) {
    bus.publish(EventType::PropDetached,
                static_cast<std::uint32_t>(pos.x),
                static_cast<std::uint32_t>(pos.y),
                static_cast<std::uint32_t>(pos.z));
    if (bursts != nullptr) {
        // Оболочка — из меша, а у тела без PropMesh (граната — RagdollRoll
        // с Renderable) из строки модели: иначе черепки красились строкой air.
        std::uint16_t matId = 0;
        if (reg.all_of<PropMesh>(prop))
            matId = reg.get<PropMesh>(prop).matId;
        else if (const PropOf* po = reg.try_get<PropOf>(prop);
                 po && prop_valid(po->id))
            matId = prop_def(po->id).matId;
        const float iLen = length(impulse);
        const vec3 dir = iLen > 1e-6f ? impulse * (0.35f / iLen)
                                      : vec3{0.0f, 0.0f, 0.35f};
        // ЧЕРЕПКИ ОБОЛОЧКИ — пары верле-точек с материалом пропа + пыль.
        bursts->push(pos, dir, ParticleKind::Shard, 5,
                     matId, seed ^ 0xD3B15u);
        bursts->push(pos, dir, ParticleKind::Dust, 3,
                     matId, seed ^ 0xD157u);
    }
    if (world != nullptr && dirtyCells != nullptr) {
        if (const PropOf* po = reg.try_get<PropOf>(prop);
            po && prop_valid(po->id)) {
            const PropDef& d = prop_def(po->id);
            if (prop_has_filling(d) &&
                !(material_blast_g_per_kg(d.fillMatId) > 0.0f)) {
                (void)pour_matter(*world, pos, d.fillMatId, prop_fill_atoms(d),
                                  *dirtyCells);
            }
        }
    }
    if (reg.all_of<StaticPropTag>(prop)) {
        if (const auto* ia = reg.try_get<Interactable>(prop))
            if (interact_valid(ia->row))
                supply_interact_at(reg, pos, ia->row, -1);
    }
    reg.destroy(prop);
}

void destroy_prop(Registry& reg, World* world, Entity prop,
                  const vec3& impulse, EventBus& bus,
                  ParticleBurstQueue* bursts,
                  std::vector<std::uint32_t>* dirtyCells,
                  std::uint32_t seed) {
    if (!reg.valid(prop)) return;
    const vec3 pos = reg.all_of<Transform>(prop)
                         ? reg.get<Transform>(prop).pos
                         : vec3{};
    destroy_prop_at(reg, world, prop, impulse, pos, bus, bursts, dirtyCells,
                    seed);
}

static void detach_single_prop(Registry& reg, Entity prop, PropFallMode mode,
                               const vec3& impulse, const vec3& pos, const vec3& color,
                               std::uint32_t meshKind, EventBus& bus,
                               ParticleBurstQueue* bursts, std::uint32_t seed,
                               World* world,
                               std::vector<std::uint32_t>* matterDirty)
{
    constexpr float kSimpleFallPush = 0.5f;
    // Resolve skin payload from the live entity when the caller left zeros
    // (anchor_validate / projectile hit historically passed meshKind=0).
    vec3 col = color;
    if ((col.x == 0.0f && col.y == 0.0f && col.z == 0.0f) &&
        reg.all_of<Renderable>(prop)) {
        col = reg.get<Renderable>(prop).color;
    }
    std::uint32_t mk = meshKind;
    if (mk == 0u && reg.all_of<PropMesh>(prop))
        mk = static_cast<std::uint32_t>(reg.get<PropMesh>(prop).shape);

    // GpuHandoff-проп телом не становится — уходит ОДНОЙ дверью уничтожения,
    // и сосуд (сгусток крови) возвращается своей материей. Мира-писателя нет
    // (restore, консоль) — наполнение не льётся: так же, как у destroy_prop.
    if (mode == PropFallMode::GpuHandoff) {
        destroy_prop_at(reg, world, prop, impulse, pos, bus, bursts,
                        matterDirty, seed);
        return;
    }

    // Always announce detach so render/GPU handoff and tests can observe it
    // ([jirnyak.md] section 18 PropDetached -- a/b/c = packed world pos).
    bus.publish(EventType::PropDetached,
                static_cast<std::uint32_t>(pos.x),
                static_cast<std::uint32_t>(pos.y),
                static_cast<std::uint32_t>(pos.z));

    // Рычаг отрыва — вектор от центра тела к ТОЧКЕ КРЕПЛЕНИЯ (запись якоря
    // S20.2), снятый ДО смерти якоря. Тороидальная дельта поосно. Нет якоря
    // (снаряд в свободный проп, restore) — рычага нет, кувырок будет нулевым.
    vec3 detachArm{};
    if (const auto* an = reg.try_get<SubVoxelAnchor>(prop)) {
        const vec3 ap{
            (static_cast<float>(an->cx) * 8.0f + an->subX + 0.5f) * 0.25f,
            (static_cast<float>(an->cy) * 8.0f + an->subY + 0.5f) * 0.25f,
            (static_cast<float>(an->cz) * 8.0f + an->subZ + 0.5f) * 0.25f};
        detachArm = ap - pos;
        detachArm.x -= kWorldExtent * std::floor(detachArm.x / kWorldExtent + 0.5f);
        detachArm.y -= kWorldExtent * std::floor(detachArm.y / kWorldExtent + 0.5f);
        detachArm.z -= kWorldExtent * std::floor(detachArm.z / kWorldExtent + 0.5f);
    }

    // Keep entity identity; drop anchor and flip the static/dynamic tag pair.
    if (reg.all_of<SubVoxelAnchor>(prop))
        reg.remove<SubVoxelAnchor>(prop);
    mark_dynamic(reg, prop);

    // Сорванный проп — тело РАГДОЛЛ-ЯДРА ([markoaudit/plans/ragdoll.md]
    // инкремент 6): интегратор — rigid_body_step (гравитация его; старые
    // GravityAffected + AngularVelocity-косметика умерли). Габарит — из
    // авторского размера строки props.csv (PropMesh.scale), масса — из
    // плотности материала × объём (S11).
    vec3 half{0.2f, 0.2f, 0.2f};
    std::uint8_t matId = 0;
    quat meshQ{};
    if (const auto* pm = reg.try_get<PropMesh>(prop)) {
        half = pm->scale * 0.5f;
        matId = pm->matId;
        meshQ = pm->q;
    } else if (const auto* box = reg.try_get<AABB>(prop)) {
        half = box->half;
    }
    // Пол плотности 200 кг/м³: бытовой предмет — не сплошной слиток
    // материала своей поверхности (лампа — жесть и стекло вокруг воздуха);
    // matId=0 (generic) дал бы ноль и бесконечную обратную массу.
    const float density =
        std::max(200.0f, matId < kMatCount ? kMatDensity[matId] : 200.0f);
    const float hardness = static_cast<float>(
        matId < kMatCount ? kMatHardness[matId] : 64);
    const float e_ = restitution_from_hardness(hardness);
    const float mu = friction_from_hardness(hardness);

    if (mode == PropFallMode::RagdollRoll) {
        // Roll: примерно равногабаритное тело (аспект ≤ 1.25 — мяч, ведро,
        // лампа-плафон) честнее и дешевле сферой; вытянутое (стул) —
        // боксом, иначе оно КАТИТСЯ, а должно кувыркаться.
        const float hMin = std::min({half.x, half.y, half.z});
        const float hMax = std::max({half.x, half.y, half.z});
        reg.emplace_or_replace<Velocity>(prop, Velocity{impulse});
        if (hMax <= hMin * 1.25f) {
            const float r = hMin;
            const float mass =
                density * (4.0f / 3.0f) * 3.14159265f * r * r * r;
            rigid_attach_sphere(reg, prop, r, mass, e_, mu);
        } else {
            const float mass =
                density * 8.0f * half.x * half.y * half.z;
            rigid_attach_box(reg, prop, half, mass, e_, mu);
        }
    } else {
        // SimpleFall: push outward along caller's impulse (wall normal from
        // anchor_validate_step or shot impulse from prop_hit) instead of
        // negating it back into the remaining wall.
        const float iLen = length(impulse);
        const vec3 down =
            iLen > 1e-6f ? impulse * (kSimpleFallPush / iLen)
                         : vec3{0.0f, 0.0f, -kSimpleFallPush};
        reg.emplace_or_replace<Velocity>(prop, Velocity{down});
        const float mass = density * 8.0f * half.x * half.y * half.z;
        rigid_attach_box(reg, prop, half, mass, e_, mu);
    }

    // ОРИЕНТАЦИЯ ТЕЛА = ОРИЕНТАЦИЯ МЕША: тот же поворот вокруг Z на yaw, что
    // prop.vert применяет к якорному пропу. rigid_attach_* создаёт RigidBody
    // с identity-кватернионом, и до этой строки настенный проп (yaw = π/2)
    // скакал ровно на -90° в кадр отрыва, а restore повторял скачок каждую
    // загрузку (баг владельца 2026-08-31). Солвер и сборщик тел вращают форму
    // и меш кватернионом, поэтому half честно остаётся в авторском фрейме.
    {
        RigidBody& rb = reg.get<RigidBody>(prop);
        rb.q = meshQ;
        // КУВЫРОК ВЫВЕДЕН, НЕ НАЗНАЧЕН (S11; прежний w.z = 1.0 рад/с был
        // константой из ниоткуда и крутил даже лежащий restore-проп).
        // Скорость v приложена в точке крепления с рычагом arm от центра:
        // ω = (arm × v) / rg², rg² = (hx²+hy²+hz²)/3 — радиус инерции
        // бокса по трём осям. Симметричный подвес (arm ∥ v) даёт ноль —
        // вещь падает плашмя, и это физика; смещённая точка крепления даёт
        // честный кувырок. Нулевой импульс (restore) → ноль.
        const float rg2 = std::max(
            (half.x * half.x + half.y * half.y + half.z * half.z) / 3.0f,
            1e-4f);
        rb.w = cross(detachArm, impulse) * (1.0f / rg2);
    }

    // The body collector needs AABB -- without it a detached prop is invisible.
    reg.emplace_or_replace<AABB>(prop, AABB{half});
}

void prop_detach(Registry& reg, Entity prop, EventBus& bus,
                 ParticleBurstQueue* bursts, std::uint32_t seed) {
    if (!reg.valid(prop)) return;
    const PropFallMode mode = reg.all_of<PropFallMode>(prop)
                                  ? reg.get<PropFallMode>(prop)
                                  : PropFallMode::SimpleFall;
    const vec3 pos = reg.all_of<Transform>(prop)
                         ? reg.get<Transform>(prop).pos
                         : vec3{};
    // Нулевой импульс: детач без удара (restore, закон 3) — тело просто
    // ложится физикой; ветки внутри честно берут свой запасной вектор.
    detach_single_prop(reg, prop, mode, vec3{}, pos, vec3{}, 0u, bus, bursts,
                       seed, nullptr, nullptr);
}

// §59.2: снаряд платил полный проход по ВСЕМ якорным пропам каждый тик ради
// брод-фейза «якорь в ±1 клетке» — 20 пуль × 12646 пропов × 125 Гц ≈ 32 млн
// итераций/с, худшая per-tick находка каталога. Контейнер и закон ключа —
// общий примитив [sim/cell_bins.h]; политика этого потребителя —
// ПЕРСИСТЕНТНОСТЬ: якорь неподвижен по построению, множество меняется только
// спавном/детачем/смертью. Живёт в reg.ctx(): состояние едет с реестром,
// глобала нет, тесты получают индекс даром. Грязнится сигналами EnTT на
// SubVoxelAnchor — emplace, remove и destroy сущности будят один флаг, и
// любой БУДУЩИЙ мутатор якоря платит тот же долг автоматически, без списка
// мест.
namespace {

struct AnchorBins {
    CellBins bins;
    bool dirty = true;
};

void mark_anchor_bins_dirty(Registry& reg, Entity) {
    if (AnchorBins* b = reg.ctx().find<AnchorBins>()) b->dirty = true;
}

AnchorBins& anchor_bins(Registry& reg) {
    if (AnchorBins* b = reg.ctx().find<AnchorBins>()) return *b;
    AnchorBins& b = reg.ctx().emplace<AnchorBins>();
    reg.on_construct<SubVoxelAnchor>().connect<&mark_anchor_bins_dirty>();
    reg.on_update<SubVoxelAnchor>().connect<&mark_anchor_bins_dirty>();
    reg.on_destroy<SubVoxelAnchor>().connect<&mark_anchor_bins_dirty>();
    return b;
}

void rebuild_anchor_bins(Registry& reg, AnchorBins& ab) {
    ab.bins.clear();
    auto view = reg.view<Transform, SubVoxelAnchor, PropFallMode>();
    for (auto entity : view) {
        const auto& a = view.get<SubVoxelAnchor>(entity);
        const auto& tr = view.get<Transform>(entity);
        ab.bins.add(cell_bin_key(tr.layer, a.cx, a.cy, a.cz), entity);
    }
    ab.bins.build();
    ab.dirty = false;
}

} // namespace

bool check_projectile_prop_hits(Registry& reg, LayerId layer, const vec3& projPos,
                                const vec3& projVel,
                                float projHitRadius, EventBus& bus,
                                ParticleBurstQueue* bursts, std::uint32_t seed,
                                Entity source, World* world,
                                std::vector<std::uint32_t>* dirtyCells,
                                Entity* outBurstProp)
{
    (void)source;
    // Соседство ±1 клетки покрывает радиус попадания только пока он не
    // перерос клетку — контракт for_each_near ([sim/cell_bins.h]); заявлен
    // static_assert-ом у владельца константы (kProjHitRadius, combat.cpp).
    const float radiusSq = projHitRadius * projHitRadius;
    const int pcx = cell_coord(projPos.x);
    const int pcy = cell_coord(projPos.y);
    const int pcz = cell_coord(projPos.z);

    AnchorBins& ab = anchor_bins(reg);
    if (ab.dirty) rebuild_anchor_bins(reg, ab);

    Entity hitEntity = entt::null;
    PropFallMode hitMode = PropFallMode::SimpleFall;
    vec3 hitPos{0.0f, 0.0f, 0.0f};
    vec3 hitColor{0.8f, 0.8f, 0.8f};

    // 27 соседних бакетов вместо полного view — то же множество кандидатов,
    // что давал старый фильтр |wrap_delta(anchor, pc)| ≤ 1 по каждой оси;
    // узкая фаза (точная wrap-дистанция по позиции) не менялась. Ключ
    // слойный: проп чужого слоя больше не кандидат (латентный межслойный
    // хит по совпавшим xyz умер вместе со старым бесслойным фильтром).
    auto view = reg.view<Transform, SubVoxelAnchor, PropFallMode>();
    ab.bins.for_each_near(layer, pcx, pcy, pcz, [&](Entity entity) {
        if (hitEntity != entt::null) return; // первый найденный уже взят
        // Потеря компонента-соседа (Transform/PropFallMode) не грязнит
        // индекс якорей — страховка членством во view.
        if (!view.contains(entity)) return;

        const auto& tr = view.get<Transform>(entity);
        const float ddx = wrap_delta_f(projPos.x, tr.pos.x, kWorldExtent);
        const float ddy = wrap_delta_f(projPos.y, tr.pos.y, kWorldExtent);
        const float ddz = wrap_delta_f(projPos.z, tr.pos.z, kWorldExtent);

        if (ddx * ddx + ddy * ddy + ddz * ddz <= radiusSq) {
            hitEntity = entity;
            hitMode = view.get<PropFallMode>(entity);
            hitPos = tr.pos;
            hitColor = reg.all_of<Renderable>(entity)
                           ? reg.get<Renderable>(entity).color
                           : vec3{0.8f, 0.8f, 0.8f};
        }
    });

    if (hitEntity != entt::null) {
        vec3 impulse = normalize(projVel) * 3.0f + vec3{0.0f, 0.0f, 1.0f};
        if (const PropOf* po = reg.try_get<PropOf>(hitEntity);
            po && prop_valid(po->id)) {
            const PropDef& d = prop_def(po->id);
            if (prop_blast_eq_g(d) > 0u) {
                if (outBurstProp != nullptr) {
                    *outBurstProp = hitEntity;
                    return true;
                }
            } else if (prop_has_filling(d)) {
                destroy_prop_at(reg, world, hitEntity, impulse, hitPos, bus,
                                bursts, dirtyCells, seed);
                return true;
            }
        }
        detach_single_prop(reg, hitEntity, hitMode, impulse, hitPos, hitColor, 0,
                           bus, bursts, seed, world, dirtyCells);
        return true;
    }
    return false;
}

Entity link_attach_world(Registry& reg, Entity body, const vec3& anchorA,
                         const SubVoxelAnchor& a, float restLen, bool rope) {
    if (!reg.valid(body)) return entt::null;
    Entity link = reg.create();
    JointLink jl;
    jl.a = body;
    jl.b = entt::null; // мировой якорь
    jl.anchorA = anchorA;
    // Точка солвера — ПРОИЗВОДНАЯ записи якоря: центр субвокселя точки
    // крепления, выдвинутый на полсубвокселя по нормали грани (подвес
    // висит НА поверхности опоры, не в её толще). Единственный писатель
    // пары — этот; запись остаётся источником правды для пробы живости.
    {
        const float sub = kCellSize / static_cast<float>(kSubDim); // 0.25 м
        vec3 p{(static_cast<float>(wrap_macro(a.cx)) * kSubDim +
                static_cast<float>(a.subX) + 0.5f) *
                   sub,
               (static_cast<float>(wrap_macro(a.cy)) * kSubDim +
                static_cast<float>(a.subY) + 0.5f) *
                   sub,
               (static_cast<float>(wrap_macro(a.cz)) * kSubDim +
                static_cast<float>(a.subZ) + 0.5f) *
                   sub};
        const int axis = anchor_face_axis(a.face);
        const float dir = static_cast<float>(anchor_face_dir(a.face));
        if (axis == 0) p.x += dir * 0.5f * sub;
        else if (axis == 1) p.y += dir * 0.5f * sub;
        else p.z += dir * 0.5f * sub;
        jl.anchorB = p;
    }
    jl.restLen = restLen;
    jl.rope = rope;
    reg.emplace<JointLink>(link, jl);
    reg.emplace<SubVoxelAnchor>(link, a); // карв рвёт подвес той же пробой
    return link;
}

Entity link_attach(Registry& reg, Entity a, Entity b, const vec3& anchorA,
                   const vec3& anchorB, float restLen, bool rope) {
    if (!reg.valid(a) || !reg.valid(b)) return entt::null;
    Entity link = reg.create();
    JointLink jl;
    jl.a = a;
    jl.b = b;
    jl.anchorA = anchorA;
    jl.anchorB = anchorB;
    jl.restLen = restLen;
    jl.rope = rope;
    reg.emplace<JointLink>(link, jl);
    return link;
}

void link_detach(Registry& reg, Entity link) {
    if (!reg.valid(link) || !reg.all_of<JointLink>(link)) return;
    const JointLink jl = reg.get<JointLink>(link);
    rigid_wake_body(reg, jl.a);
    rigid_wake_body(reg, jl.b);
    reg.destroy(link);
}

std::uint32_t attachment_reaper_step(Registry& reg) {
    static thread_local std::vector<Entity> doomed;
    doomed.clear();
    auto links = reg.view<JointLink>();
    for (auto le : links) {
        const JointLink& jl = links.get<JointLink>(le);
        const bool aDead = jl.a != entt::null && !reg.valid(jl.a);
        const bool bDead = jl.b != entt::null && !reg.valid(jl.b);
        const bool empty = jl.a == entt::null && jl.b == entt::null;
        if (aDead || bDead || empty) doomed.push_back(le);
    }
    for (Entity le : doomed) link_detach(reg, le);
    const std::uint32_t linksReaped =
        static_cast<std::uint32_t>(doomed.size());
    doomed.clear();
    auto segs = reg.view<BodySegment>();
    for (auto se : segs) {
        const Entity root = segs.get<BodySegment>(se).root;
        if (root == entt::null || !reg.valid(root)) doomed.push_back(se);
    }
    for (Entity se : doomed) {
        if (reg.valid(se)) reg.destroy(se);
    }
    return linksReaped + static_cast<std::uint32_t>(doomed.size());
}

void prop_make_dynamic(Registry& reg, Entity prop, EventBus& bus) {
    if (!reg.valid(prop) || !reg.all_of<Transform, PropFallMode>(prop)) return;
    const vec3 pos = reg.get<Transform>(prop).pos;
    const vec3 color = reg.all_of<Renderable>(prop)
                           ? reg.get<Renderable>(prop).color
                           : vec3{0.8f, 0.8f, 0.8f};
    detach_single_prop(reg, prop, reg.get<PropFallMode>(prop),
                       vec3{0.0f, 0.0f, -0.1f}, pos, color, 0, bus, nullptr, 1u,
                       nullptr, nullptr);
}

std::uint32_t anchor_validate_step(Registry& reg, World& world,
                                   LayerId layer, EventBus& bus,
                                   const std::vector<std::uint32_t>& dirtyCells,
                                   ParticleBurstQueue* bursts, std::uint32_t seed,
                                   std::vector<std::uint32_t>* matterDirty)
{
    if (dirtyCells.empty()) return 0;

    // dirtyCells are flat macro_index keys (CarveResult / DoorSet contract).
    static thread_local std::unordered_set<std::uint32_t> dirtySet;
    dirtySet.clear();
    dirtySet.insert(dirtyCells.begin(), dirtyCells.end());

    static thread_local std::vector<PendingDetachedProp> detached;
    detached.clear();

    // Пропы — через персистентные AnchorBins точными бакетами dirty-клеток
    // (§59.2-семья: полный view на каждый карв — тот же класс, что чинили
    // для снарядов). Ключ бина СЛОЙНЫЙ: якорь чужого резидентного этажа с
    // совпавшим macro_index не кандидат — прежний бесслойный проход ронял
    // проп этажа B карвом этажа A (S20.4: слой — часть ключа).
    AnchorBins& ab = anchor_bins(reg);
    if (ab.dirty) rebuild_anchor_bins(reg, ab);
    auto view = reg.view<Transform, SubVoxelAnchor, PropFallMode>();
    for (const std::uint32_t key : dirtySet) {
        if (key >= kMacroCells) continue;
        const int cx = static_cast<int>(key & 127u);
        const int cy = static_cast<int>((key >> 7) & 127u);
        const int cz = static_cast<int>(key >> 14);
        ab.bins.for_each_in(
            cell_bin_key(layer, cx, cy, cz), [&](Entity entity) {
                // Потеря компонента-соседа не грязнит индекс якорей —
                // страховка членством во view.
                if (!view.contains(entity)) return;
                const auto& anchor = view.get<SubVoxelAnchor>(entity);
                // Опора потеряна, когда умерла КОЛОНКА субвокселей у грани
                // крепления ([world/anchor.h] anchor_alive, окно 2×2 в точке
                // крепления) — тот же вопрос, что у антуража, второй пробы
                // больше нет (S11). Прежний тест одного бита из 512 врал в
                // обе стороны: потолок выкарвлен вокруг лампы, а её бит цел
                // — висит на игле; и жизнь вещи была привязана к точке,
                // которой игрок не видит (S2).
                const AnchorUV uv = anchor_face_uv(anchor.face, anchor.subX,
                                                   anchor.subY, anchor.subZ);
                if (anchor_alive(world, cx, cy, cz, anchor.face, uv.u, uv.v))
                    return;
                const auto& tr = view.get<Transform>(entity);
                vec3 col = reg.all_of<Renderable>(entity)
                               ? reg.get<Renderable>(entity).color
                               : vec3{0.8f, 0.8f, 0.8f};
                std::uint32_t mk = 0;
                if (reg.all_of<PropMesh>(entity))
                    mk = static_cast<std::uint32_t>(
                        reg.get<PropMesh>(entity).shape);
                // Направление отрыва = НОРМАЛЬ ГРАНИ крепления (от опоры к
                // вещи) — face наконец читается, как S10 и требовал; провис
                // дальше делает гравитация (S1: геометрия — фрейм, сила —
                // провис). Так уже жил антураж. Прежний толчок «против
                // гравитации» пинал потолочную лампу ВВЕРХ — в только что
                // выкарванный потолок.
                const int fAxis = anchor_face_axis(anchor.face);
                const float fDir =
                    static_cast<float>(anchor_face_dir(anchor.face));
                const vec3 n{fAxis == 0 ? fDir : 0.0f,
                             fAxis == 1 ? fDir : 0.0f,
                             fAxis == 2 ? fDir : 0.0f};
                detached.push_back({entity, view.get<PropFallMode>(entity),
                                    tr.pos, n, col, mk});
            });
    }

    for (std::size_t i = 0; i < detached.size(); ++i) {
        const auto& item = detached[i];
        detach_single_prop(reg, item.entity, item.mode, item.impulse, item.pos,
                           item.color, item.meshKind, bus, bursts,
                           seed ^ static_cast<std::uint32_t>(i) * 0x9E3779B9u,
                           &world, matterDirty);
    }

    // ЛИНКИ С МИРОВЫМ ЯКОРЕМ ([markoaudit/plans/ragdoll.md] §8, решение
    // владельца 2026-08-21: «линк к миру — через единую систему якорей»):
    // линк-сущность несёт SubVoxelAnchor рядом с JointLink, живость — ТА ЖЕ
    // проба anchor_alive, что у пропов выше и у антуража (S2: выкарвил
    // субвоксель — вещь отвалилась; теперь и ПОДВЕС отваливается). Опора
    // умерла → линк уничтожен, обе стороны разбужены — цепь/люстра падает.
    // Счётчик detached не трогаем: это контракт перестройки проп-скина.
    static thread_local std::vector<Entity> severedLinks;
    severedLinks.clear();
    auto linkView = reg.view<JointLink, SubVoxelAnchor>();
    for (auto le : linkView) {
        const auto& anchor = linkView.get<SubVoxelAnchor>(le);
        const int cx = wrap_macro(anchor.cx);
        const int cy = wrap_macro(anchor.cy);
        const int cz = wrap_macro(anchor.cz);
        const std::uint32_t key =
            static_cast<std::uint32_t>(macro_index(cx, cy, cz));
        if (!dirtySet.contains(key)) continue;
        // Слой линка — от его тел: своего Transform у линк-сущности нет
        // (долг S20.3 «линк со слоем»); до посадки E фильтруем по стороне.
        {
            const auto& jl0 = linkView.get<JointLink>(le);
            LayerId linkLayer = layer;
            for (Entity side : {jl0.a, jl0.b})
                if (side != entt::null && reg.valid(side) &&
                    reg.all_of<Transform>(side)) {
                    linkLayer = reg.get<Transform>(side).layer;
                    break;
                }
            if (linkLayer != layer) continue;
        }
        const AnchorUV uv =
            anchor_face_uv(anchor.face, anchor.subX, anchor.subY, anchor.subZ);
        if (anchor_alive(world, cx, cy, cz, anchor.face, uv.u, uv.v))
            continue;
        const auto& jl = linkView.get<JointLink>(le);
        rigid_wake_body(reg, jl.a);
        rigid_wake_body(reg, jl.b);
        severedLinks.push_back(le);
    }
    for (Entity le : severedLinks) reg.destroy(le);

    return static_cast<std::uint32_t>(detached.size());
}


Entity spawn_prop(Registry& reg, const World& world, const vec3& worldPos,
                  const SubVoxelAnchor& anchor, Interactable::Kind kind,
                  PropFallMode fallMode, const vec3& color, std::uint32_t meshKind,
                  LayerId layer, float yaw, std::uint8_t emissive,
                  std::uint8_t matId, std::uint8_t animPhase, std::uint8_t flags,
                  bool gateAnchor)
{
    int cx = wrap_macro(anchor.cx);
    int cy = wrap_macro(anchor.cy);
    int cz = wrap_macro(anchor.cz);

    // Гейт спавна и проба живости обязаны задавать ОДИН вопрос (иначе вещь
    // спавнится и отваливается первым же карвом соседнего бита): колонка у
    // грани крепления, как в anchor_validate_step выше. Строго шире прежнего
    // побитового теста — всё, что спавнилось, спавнится. Обход гейта — только
    // путь записи снимка, который платит якорной пробой сам (шапка в .h).
    const AnchorUV uv =
        anchor_face_uv(anchor.face, anchor.subX, anchor.subY, anchor.subZ);
    if (gateAnchor &&
        !anchor_alive(world, cx, cy, cz, anchor.face, uv.u, uv.v)) {
        return entt::null;
    }

    Entity prop = reg.create();
    reg.emplace<Transform>(prop, worldPos, layer);
    reg.emplace<SubVoxelAnchor>(prop, SubVoxelAnchor{cx, cy, cz, anchor.subX,
                                                     anchor.subY, anchor.subZ,
                                                     anchor.face});
    // Kind::Count — санкционированное «интерактива нет» (None-строка таблицы):
    // компонент НЕ ставится вовсе, вместо старого «поставить лутом и снять».
    if (kind != Interactable::Kind::Count)
        reg.emplace<Interactable>(prop, kind, true);
    reg.emplace<PropFallMode>(prop, fallMode);
    // Номер меша строки (И5б-3): сорванный проп рисуется своей формой, а не
    // формой физики (бочка — цилиндром, не кубом). Статику рисует PropMesh.
    reg.emplace<Renderable>(
        prop, Renderable{color, meshKind < kMeshCount
                                    ? static_cast<std::uint16_t>(meshKind)
                                    : kMeshNone});
    // Static anchored + mesh-filter tags ([jirnyak.md] §18). Detach swaps
    // StaticPropTag -> DynamicBodyTag without destroying the entity.
    reg.emplace<StaticPropTag>(prop);
    reg.emplace<PropMeshTag>(prop);
    // PropMesh carries PropShape ordinal + instance payload for PropPass skin.
    PropMesh mesh{};
    mesh.shape     = static_cast<std::uint8_t>(meshKind);
    mesh.q         = quat_about_z(yaw);
    mesh.matId     = matId;
    mesh.emissive  = emissive;
    mesh.flags     = flags;
    mesh.animPhase = animPhase;
    reg.emplace<PropMesh>(prop, mesh);

    return prop;
}

Entity spawn_prop_from_id(Registry& reg, const World& world, const vec3& worldPos,
                          const SubVoxelAnchor& anchor, PropId id,
                          LayerId layer, float yaw,
                          std::uint8_t animPhase, std::uint8_t flags,
                          bool gateAnchor)
{
    if (!prop_valid(id)) return entt::null;
    const PropDef& d = prop_def(id);
    // Модель не знает смысла (CANON S32 П4б/П4в): интерактор и свет вешает
    // модуль или restore поверх через attach_prop_interact / attach_prop_light.
    Entity e = spawn_prop(reg, world, worldPos, anchor,
                          Interactable::Kind::Count,
                          fall_mode_from_u8(d.fallMode),
                          prop_color(d),
                          d.shape,
                          layer, yaw, d.emissive, d.matId, animPhase, flags,
                          gateAnchor);
    if (e == entt::null) return entt::null;
    reg.emplace<PropOf>(e, PropOf{id});
    // Universal mass from the table ([ecs/components.h] Mass): a falling or
    // thrown prop hits with E = m*v^2/2 like everything else in the game.
    reg.emplace_or_replace<Mass>(e, Mass{static_cast<float>(d.massG) * 0.001f});
    // Authored size: the unit shape is scaled to the table's exact metres.
    if (auto* pm = reg.try_get<PropMesh>(e))
        pm->scale = vec3{static_cast<float>(d.sizeXMm) * 0.001f,
                         static_cast<float>(d.sizeYMm) * 0.001f,
                         static_cast<float>(d.sizeZMm) * 0.001f};
    return e;
}

Entity spawn_anchor_carrier(Registry& reg, const World& world,
                            const vec3& worldPos, const SubVoxelAnchor& anchor,
                            LayerId layer, bool gateAnchor)
{
    const int cx = wrap_macro(anchor.cx);
    const int cy = wrap_macro(anchor.cy);
    const int cz = wrap_macro(anchor.cz);
    const AnchorUV uv =
        anchor_face_uv(anchor.face, anchor.subX, anchor.subY, anchor.subZ);
    if (gateAnchor &&
        !anchor_alive(world, cx, cy, cz, anchor.face, uv.u, uv.v)) {
        return entt::null;
    }
    Entity carrier = reg.create();
    reg.emplace<Transform>(carrier, worldPos, layer);
    reg.emplace<SubVoxelAnchor>(
        carrier, SubVoxelAnchor{cx, cy, cz, anchor.subX, anchor.subY,
                                anchor.subZ, anchor.face});
    return carrier;
}

Entity attach_prop_interact(Registry& reg, Entity prop, InteractId id)
{
    if (prop == entt::null || !reg.valid(prop)) return entt::null;
    const Transform* tr = reg.try_get<Transform>(prop);
    const bool isStatic = reg.all_of<StaticPropTag>(prop) ||
                          !reg.all_of<DynamicBodyTag>(prop);
    if (const auto* prev = reg.try_get<Interactable>(prop)) {
        if (interact_valid(prev->row) && isStatic && tr != nullptr)
            supply_interact_at(reg, tr->pos, prev->row, -1);
    }
    if (!interact_valid(id)) {
        reg.remove<Interactable>(prop);
        return prop;
    }
    const InteractDef& d = interact_def(id);
    reg.emplace_or_replace<Interactable>(prop, Interactable{d.kind, true, id});
    if (isStatic && tr != nullptr)
        supply_interact_at(reg, tr->pos, id, +1);
    return prop;
}


std::uint32_t clear_layer_props(Registry& reg, LayerId layer) {

    std::vector<Entity> old_;
    // StaticPropTag marks the floor roster (terminals, shields, padic bulbs) —
    // spawn_prop attaches it. The roster is NOT "whatever carries an anchor":
    // containers hold a SubVoxelAnchor too ([container.cpp] spawn) and never
    // the tag, and when this view keyed on the anchor it wiped every crate on
    // every floor at arrival, refresh_floor_props being called right after
    // refresh_floor_containers (markoaudit-systems.md §1.2 — 38 of 38 crates,
    // including ones just restored from the save). Detached ragdolls lose the
    // tag on detach and are left alone — they belong to the live sim.
    auto view = reg.view<const StaticPropTag, const SubVoxelAnchor, const Transform>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer == layer)
            old_.push_back(e);
    }
    for (Entity e : old_) reg.destroy(e);
    return static_cast<std::uint32_t>(old_.size());
}

// ── «ПОЛ», «ПОТОЛОК» И «СТЕНА» — СЛОВА ФРЕЙМА, А НЕ БУКВЫ ОСИ ──────────────
// Закон проекта (CANON §«Гравитация — это ФРЕЙМ, а не буква оси… „вверх“ —
// производная от фрейма в данной точке, а не +Z») плюс закон изотропии
// ([isotropy-law]: x/y/z равноправны, ни одна ось не привилегирована). До
// 2026-11-08 три сеялки ниже писали «пол» как `cell(x, y, z - 1)`, «потолок»
// как `cell(x, y, z + 1)`, а «стену» как соседей по x/y, — и шапка первой из
// них при этом ОБЕЩАЛА «isotropically». При боковом режиме щиток искал стену в
// плоскости, перпендикулярной настоящей тяге, а лампы вешались в стену.
//
// ИДИОМА ВЗЯТА ЦЕЛИКОМ У АНТУРАЖА: bake_antourage@antourage.cpp:712 спрашивает
// у поля мира `gravity_frames()` ([world/gravity.h]) и при режиме Zero одевает
// ВСЕ ШЕСТЬ граней, потому что без тяги «потолок» и «пол» — одно слово. Здесь
// тот же словарь: вертикаль — `f.axis`, «вверх» — `f.upSign`, две «горизонтали»
// — `f.tanA`/`f.tanB`, и ни одна строка ниже не пишет `z + 1`.
//
// РАЗНИЦА С АНТУРАЖЕМ — В СЧЁТЧИКЕ, И ЭТО РЕШЕНИЕ, А НЕ ДЕТАЛЬ (мой выбор для
// Zero, названный вслух). Антураж тратит БЮДЖЕТ ходоков на фрейм и потому
// делит его на число фреймов — так велит doc-comment `gravity_frames`.
// Сеялки пропов бюджета на фрейм не тратят: они бросают ОДИН жребий НА КЛЕТКУ
// (per2000 из строки этажа) или держат ОДНУ лампу на блок решётки. Поэтому
// шесть граней Zero входят сюда не шестью проходами, а РАСШИРЕНИЕМ НАБОРА
// КАНДИДАТНЫХ ГРАНЕЙ при ОДНОМ проходе:
//   • жребий остаётся один на клетку — плотность, заказанная строкой этажа,
//     означает одно и то же число устройств при любом режиме. Шесть проходов
//     дали бы до шести щитков в одной клетке и шестикратный ковёр — ровно та
//     ошибка «бюджет умножился на фреймы», от которой предупреждает
//     [world/gravity.h];
//   • какую из граней вещь займёт, решает ДЕТЕРМИНИРОВАННЫЙ приоритет (порядок
//     `gravity_frames`, т.е. ось по возрастанию): первая подходящая забирает.
//     Перебора «на этой не вышло — пробуем следующую» нет: он сделал бы
//     плотность функцией порядка фреймов;
//   • занятая грань задаёт вещи её ЛОКАЛЬНЫЙ фрейм: станок, выбравший опору по
//     −X, ищет стену за спиной в плоскости, перпендикулярной −X. При ОСЕВОМ
//     режиме выбора нет (грань одна), локальный фрейм тождественно равен
//     объявленному — расстановка NegZ остаётся бит-в-бит той же, что была.

// Грань-кандидат: ось + знак шага ОТ клетки вещи К опоре (та же полярность,
// что `dir` у якоря, только с противоположного конца — см. anchor_face_pack).

// Касательные оси ОДНОЙ грани — тот же единственный словарь: ось 0 → (1,2),
// 1 → (0,2), 2 → (0,1). Нужен сеялкам, чей локальный фрейм выведен из занятой
// грани, а не из объявленного (режим Zero).
static inline GravityFrame seed_axis_frame(int axis) {
    return axis_frame(axis, 1, /*pull*/false);
}

// Осевые помощники фрейма постановки (шаг `seed_step` и `SeedCell` — в
// [prop_system.h], их делят сеялки сборщика).
static inline int seed_cell_axis(const SeedCell& c, int axis) {
    return axis == 0 ? c.x : axis == 1 ? c.y : c.z;
}
static inline void seed_vec_set(vec3& v, int axis, float s) {
    if (axis == 0) v.x = s;
    else if (axis == 1) v.y = s;
    else v.z = s;
}
static inline void seed_vec_add(vec3& v, int axis, float s) {
    seed_vec_set(v, axis, axis == 0 ? v.x + s : axis == 1 ? v.y + s : v.z + s);
}
// Центр клетки в метрах — ось-агностично (все три равноправны).
static inline vec3 seed_cell_centre(int x, int y, int z) {
    return vec3{(static_cast<float>(x) + 0.5f) * kCellSize,
                (static_cast<float>(y) + 0.5f) * kCellSize,
                (static_cast<float>(z) + 0.5f) * kCellSize};
}

// Насколько реальная поверхность грани УТОПЛЕНА внутрь клетки, в метрах.
// Лепленые стены не кончаются на границе клетки: «заподлицо с границей» вешало
// панель в воздухе (скрин владельца 2026-08-20, парящий щиток).
static inline float surface_recess_m(const SurfaceFace& sf) {
    return static_cast<float>(anchor_face_dir(sf.face) > 0
                                  ? kSubDim - 1 - sf.layer
                                  : sf.layer) *
           kVoxelSize;
}

// Плоскость реальной поверхности грани в МЕТРАХ по оси грани. `cellAxisCoord`
// — НЕврапнутая координата опорной клетки (метры обязаны остаться смежными с
// клеткой вещи). Правило кромки — то же, что у антуража (`ceiling_face`):
// воздушная сторона слоя, а она зависит от знака грани, не от буквы оси.
static inline float surface_plane_m(const SurfaceFace& sf, int cellAxisCoord) {
    const int edge = anchor_face_dir(sf.face) > 0 ? sf.layer + 1 : sf.layer;
    return static_cast<float>(cellAxisCoord) * kCellSize +
           static_cast<float>(edge) * kVoxelSize;
}

// Запись якоря ИЗ записи примитива поверхностей — обратное отображение
// `anchor_face_uv` ([world/anchor.h]: X-грань → (y,z), Y → (x,z), Z → (x,y)):
// слой поверхности едет по ОСИ грани, представительная колонка (su,sv) — по её
// тангенсам. Три сеялки писали это руками, каждая со своей буквой оси, — и
// Z-вариант у них был просто ДРУГИМ кодом, а не тем же законом.
SubVoxelAnchor anchor_from_surface(const SurfaceFace& sf) {
    const GravityFrame t = seed_axis_frame(anchor_face_axis(sf.face));
    std::uint8_t sub[3] = {0, 0, 0};
    sub[t.axis] = sf.layer;
    sub[t.tanA] = sf.su;
    sub[t.tanB] = sf.sv;
    SubVoxelAnchor a;
    a.cx = sf.cx;
    a.cy = sf.cy;
    a.cz = sf.cz;
    a.subX = sub[0];
    a.subY = sub[1];
    a.subZ = sub[2];
    a.face = sf.face;
    return a;
}

// ---- ТРИ ГЛАГОЛА ПОСТАНОВКИ (контракт — в шапке [prop_system.h]) ----------
// Арифметика ниже — ТА САМАЯ, что жила внутри трёх сеялок; теперь она здесь
// одна, а сеялки стали вызывающими. Половина кельи, от которой зависит
// бит-в-бит воспроизводимость прежней расстановки: сдвиг «заподлицо» считается
// от ПОЛУКЛЕТКИ (`0.5 * kCellSize` — там стоял литерал 1.0, число без
// происхождения при kCellSize == 2), а шаг к опоре берётся из грани
// (`anchor_face_dir`), а не из локальной переменной знака.

// Шаг ОТ опоры К вещи: нормаль грани. Клетка вещи = клетка опоры + этот шаг.
static inline SeedCell face_step_from(int cx, int cy, int cz,
                                      std::uint8_t face) {
    return seed_step(cx, cy, cz, anchor_face_axis(face), anchor_face_dir(face));
}

Entity place_prop_on_wall(Registry& reg, const World& world, LayerId layer,
                          int wallCx, int wallCy, int wallCz,
                          std::uint8_t wallFace, PropId id,
                          std::uint8_t animPhase) {
    const MacroGrid& grid = world.grid();
    const SurfaceFace sf =
        surface_face_at(grid, wallCx, wallCy, wallCz, wallFace);
    if (sf.columns == 0) return entt::null; // грань не экспонирована — отказ
    const int axis = anchor_face_axis(wallFace);
    const int dir = anchor_face_dir(wallFace);
    // Клетка вещи — соседняя по нормали; её центр и есть база позиции.
    const SeedCell at = face_step_from(wallCx, wallCy, wallCz, wallFace);
    const PropDef& d = prop_def(id);
    const float thick = static_cast<float>(d.sizeYMm) * 0.001f;
    // Заподлицо: от центра клетки НАЗАД к реальной поверхности стены
    // (утопленность — `surface_recess_m`), на полтолщины корпуса + волос.
    const float slide = 0.5f * kCellSize - (0.5f * thick + 0.02f);
    vec3 pos = seed_cell_centre(at.x, at.y, at.z);
    seed_vec_add(pos, axis,
                 static_cast<float>(-dir) * (slide + surface_recess_m(sf)));
    return spawn_prop_from_id(reg, world, pos, anchor_from_surface(sf), id, layer,
                              prop_wall_yaw(wallFace), animPhase, /*flags*/ 0);
}

Entity place_prop_standing(Registry& reg, const World& world, LayerId layer,
                           int floorCx, int floorCy, int floorCz,
                           std::uint8_t floorFace, std::uint8_t backFace,
                           PropId id, std::uint8_t animPhase) {
    const MacroGrid& grid = world.grid();
    // ПОЛ: реальная грань опоры, смотрящая «вверх» фрейма.
    const SurfaceFace sff =
        surface_face_at(grid, floorCx, floorCy, floorCz, floorFace);
    if (sff.columns == 0) return entt::null;
    const int upAxis = anchor_face_axis(floorFace);
    const int upSign = anchor_face_dir(floorFace);
    const SeedCell at = face_step_from(floorCx, floorCy, floorCz, floorFace);

    // СТЕНА ЗА СПИНОЙ: её клетка — шаг ПРОТИВ нормали `backFace` из клетки
    // вещи (нормаль смотрит на вещь, значит стена с другой стороны).
    const int backAxis = anchor_face_axis(backFace);
    const int backDir = anchor_face_dir(backFace);
    const SeedCell wc = seed_step(at.x, at.y, at.z, backAxis, -backDir);
    const SurfaceFace sfw = surface_face_at(grid, wc.x, wc.y, wc.z, backFace);
    if (sfw.columns == 0) return entt::null;

    const PropDef& d = prop_def(id);
    const float depth = static_cast<float>(d.sizeYMm) * 0.001f;
    const float slide = 0.5f * kCellSize - (0.5f * depth + 0.02f);
    const float standM = surface_plane_m(sff, seed_cell_axis(
                                                  SeedCell{floorCx, floorCy,
                                                           floorCz},
                                                  upAxis));
    vec3 pos = seed_cell_centre(at.x, at.y, at.z);
    seed_vec_add(pos, backAxis,
                 static_cast<float>(-backDir) * (slide + surface_recess_m(sfw)));
    // Высота корпуса — авторский размер Z строки: меш крутится ТОЛЬКО по yaw,
    // второй «высоты» у него нет (см. prop_wall_yaw).
    seed_vec_set(pos, upAxis,
                 standM + static_cast<float>(upSign) *
                              (0.5f * static_cast<float>(d.sizeZMm) * 0.001f +
                               0.01f));
    // Якорь — В ПОЛ, не в стену (вырезали пол — вещь падает).
    return spawn_prop_from_id(reg, world, pos, anchor_from_surface(sff), id,
                              layer, prop_wall_yaw(backFace), animPhase,
                              /*flags*/ 0);
}

Entity place_prop_hanging(Registry& reg, const World& world, LayerId layer,
                          int supCx, int supCy, int supCz,
                          std::uint8_t hangFace, PropId id, float dropM,
                          float yaw, std::uint8_t animPhase) {
    const MacroGrid& grid = world.grid();
    const SurfaceFace sf = surface_face_at(grid, supCx, supCy, supCz, hangFace);
    if (sf.columns == 0) return entt::null; // нет честной опоры — не вешаем
    const int axis = anchor_face_axis(hangFace);
    const int dir = anchor_face_dir(hangFace);
    const float faceM =
        surface_plane_m(sf, seed_cell_axis(SeedCell{supCx, supCy, supCz}, axis));
    // Центр клетки ОПОРЫ по касательным осям (клетка вещи совпала бы с ней по
    // тангенсам — подвес смещён только по оси грани, поэтому разницы нет).
    vec3 pos = seed_cell_centre(supCx, supCy, supCz);
    seed_vec_set(pos, axis, faceM + static_cast<float>(dir) * dropM);
    return spawn_prop_from_id(reg, world, pos, anchor_from_surface(sf), id, layer,
                              yaw, animPhase, /*flags*/ 0);
}

Entity place_prop_at(Registry& reg, const World& world, LayerId layer,
                     const PropPlace& at, PropId id, std::uint8_t animPhase) {
    const MacroGrid& grid = world.grid();
    const SurfaceFace sf =
        surface_column_at(grid, at.cx, at.cy, at.cz, at.face, at.su, at.sv);
    if (sf.columns == 0) return entt::null; // колонка не экспонирована — отказ
    const int axis = anchor_face_axis(at.face);
    const int dir = anchor_face_dir(at.face);

    const PropDef& d = prop_def(id);
    const float hx0 = 0.5f * static_cast<float>(d.sizeXMm) * 0.001f;
    const float hy0 = 0.5f * static_cast<float>(d.sizeYMm) * 0.001f;
    const float hz0 = 0.5f * static_cast<float>(d.sizeZMm) * 0.001f;
    // Габарит ПОВЁРНУТОЙ коробки по осям мира: |R| · h.
    const vec3 ex = quat_rotate(at.q, vec3{1.0f, 0.0f, 0.0f});
    const vec3 ey = quat_rotate(at.q, vec3{0.0f, 1.0f, 0.0f});
    const vec3 ez = quat_rotate(at.q, vec3{0.0f, 0.0f, 1.0f});
    const vec3 half{std::fabs(ex.x) * hx0 + std::fabs(ey.x) * hy0 + std::fabs(ez.x) * hz0,
                    std::fabs(ex.y) * hx0 + std::fabs(ey.y) * hy0 + std::fabs(ez.y) * hz0,
                    std::fabs(ex.z) * hx0 + std::fabs(ey.z) * hy0 + std::fabs(ez.z) * hz0};
    const float alongN = axis == 0 ? half.x : axis == 1 ? half.y : half.z;

    const SeedCell sup{at.cx, at.cy, at.cz};
    const GravityFrame t = seed_axis_frame(axis);
    vec3 pos = seed_cell_centre(at.cx, at.cy, at.cz);
    // Центр вещи — над центром НАЗВАННОГО атома по тангенсам грани.
    seed_vec_set(pos, t.tanA,
                 static_cast<float>(seed_cell_axis(sup, t.tanA)) * kCellSize +
                     (static_cast<float>(at.su) + 0.5f) * kVoxelSize);
    seed_vec_set(pos, t.tanB,
                 static_cast<float>(seed_cell_axis(sup, t.tanB)) * kCellSize +
                     (static_cast<float>(at.sv) + 0.5f) * kVoxelSize);
    // По нормали — от реальной поверхности этой колонки, зазор тот же, что у
    // стоячего глагола (1 см).
    constexpr float kPlaceGapM = 0.01f;
    seed_vec_set(pos, axis,
                 surface_plane_m(sf, seed_cell_axis(sup, axis)) +
                     static_cast<float>(dir) * (alongN + kPlaceGapM));
    // ГАБАРИТ ПО АТОМАМ — тем же предикатом, которым судит физика. Кожа в два
    // зазора: вещь заподлицо со стеной — законна, вещь В стене — отказ.
    constexpr float kFootSkinM = 2.0f * kPlaceGapM;
    const vec3 probe{half.x > kFootSkinM ? half.x - kFootSkinM : half.x,
                     half.y > kFootSkinM ? half.y - kFootSkinM : half.y,
                     half.z > kFootSkinM ? half.z - kFootSkinM : half.z};
    if (aabb_overlaps_solid(world, pos, probe)) return entt::null;
    const Entity e = spawn_prop_from_id(reg, world, pos, anchor_from_surface(sf),
                                        id, layer, 0.0f, animPhase, /*flags*/ 0);
    if (e != entt::null)
        if (PropMesh* pm = reg.try_get<PropMesh>(e)) pm->q = at.q;
    return e;
}

quat prop_orient_on_face(std::uint8_t face, float spin) {
    const int axis = anchor_face_axis(face);
    const float dir = static_cast<float>(anchor_face_dir(face));
    // Наклон, переводящий +Z модели в нормаль грани, затем поворот вокруг неё.
    quat tilt{};
    constexpr float kHalfPi = 1.5707963267948966f;
    if (axis == 2) {
        if (dir < 0.0f) tilt = quat{1.0f, 0.0f, 0.0f, 0.0f};  // 180° вокруг X
    } else {
        // +Z → ±X: поворот вокруг Y на ±90°; +Z → ±Y: вокруг X на ∓90°.
        const float a = (axis == 0 ? dir : -dir) * kHalfPi * 0.5f;
        tilt = axis == 0 ? quat{0.0f, std::sin(a), 0.0f, std::cos(a)}
                         : quat{std::sin(a), 0.0f, 0.0f, std::cos(a)};
    }
    // Поворот вокруг нормали в мире = поворот вокруг +Z модели до наклона.
    return quat_mul(tilt, quat_about_z(spin));
}

bool interact_fits_room(InteractId id,
                        std::span<const std::int16_t, kVerbCount> declared) {
    if (!interact_valid(id)) return false;
    const std::array<std::int16_t, kVerbCount>& pv =
        kInteractVerbs[static_cast<std::size_t>(id)];
    for (std::size_t v = 0; v < kVerbCount; ++v)
        if (pv[v] > 0 && declared[v] >= pv[v]) return true;
    return false;
}

bool interact_fits_room(InteractId id, const Room& r) {
    return interact_fits_room(id, r.declared);
}

int room_stand_spots(const World& world, const FloorRooms& rooms,
                     std::uint16_t id, std::uint32_t salt, StandSpot* out,
                     int max) {
    if (out == nullptr || max <= 0) return 0;
    const auto boxes = rooms.room_boxes(id);
    if (boxes.empty()) return 0;
    const MacroGrid& grid = world.grid();
    const SeedFaces faces = seed_faces(world.gravity());

    // Кандидаты с лучшим (наименьшим) хешем — вставка в отсортированный хвост
    // длины max; комнат на этаже тысячи, аллокатору тут делать нечего.
    std::uint32_t score[kMaxStandSpots];
    const int cap = max > kMaxStandSpots ? kMaxStandSpots : max;
    int n = 0;

    for (const RoomBox& b : boxes) {
        for (int dz = 0; dz < b.sz; ++dz)
            for (int dy = 0; dy < b.sy; ++dy)
                for (int dx = 0; dx < b.sx; ++dx) {
                    // НЕврапнутые координаты уходят наружу (метры обязаны
                    // остаться смежными); врап — только для вопросов к сетке.
                    const int x = b.x + dx, y = b.y + dy, z = b.z + dz;
                    if (room_at(rooms, x, y, z) != id) continue; // чужая клетка
                    // МЕСТО ДЛЯ ВЕЩИ — ВОПРОС К АТОМАМ, А НЕ К ТИПУ КЛЕТКИ.
                    // Здесь стояло `grid.cell(...) != kCellAir -> continue`, и
                    // ЗАМЕР назвал цену: на этаже хрущей 17 100 клеток из
                    // 18 810 отлетали ровно этим тестом и НИ ОДНА — отсутствием
                    // пола или стены. Причина архитектурная: перегородки
                    // квартиры — субвоксельные ПОЛОСЫ ВНУТРИ своей же клетки
                    // (`put_hlayer`, khrushi_gen.cpp), поэтому почти каждая
                    // клетка квартиры типизирована «не воздух», оставаясь на
                    // 90% воздухом. Тип клетки — кэш «тут есть материя» (S2), и
                    // как предикат «сюда нельзя встать» он врёт в ОБЕ стороны.
                    // Честный вопрос — «клетка не забита целиком».
                    if (grid.mask(x, y, z).full()) continue;

                    // ВЕС КЛЕТКИ — ОТ ВРАПНУТОЙ КООРДИНАТЫ, и это не
                    // косметика: `spatial_hash` сам не врапает, а бокс
                    // комнаты на шве тора законно даёт x = 128..130. Без
                    // врапа одна и та же физическая клетка получала бы
                    // РАЗНЫЙ вес в зависимости от того, какой бокс её накрыл,
                    // — второй ответ на вопрос «вес этой клетки». Все три
                    // сеялки хешируют врапнутые 0..127.
                    const std::uint32_t sc = giga::spatial_hash(
                        wrap_macro(x), wrap_macro(y), wrap_macro(z), salt);
                    // ОТСЕЧКА ПО ХЕШУ ИДЁТ ПЕРЕД ГЕОМЕТРИЕЙ, и выход от этого
                    // бит-в-бит тот же: годность — ЧИСТЫЙ предикат клетки, а
                    // для кандидата, который и так не попадёт в выдачу,
                    // вставка есть no-op. Цена вопроса измерена: запрос
                    // поверхностей — 64 колонки, и на падике их 1.18 млн
                    // клеток × до пяти запросов.
                    int at = n;
                    while (at > 0 && score[at - 1] > sc) --at;
                    if (at >= cap) continue; // хуже всех, кого уже держим

                    // Опора снизу — «пол» СЛОВО ФРЕЙМА (не z-1), и вопрос
                    // задаётся АТОМАМ (S2: «вопрос локальный, отвечают
                    // атомы»), а не типу клетки. Дешёвая НЕОБХОДИМАЯ отсечка
                    // впереди — в клетке опоры обязана быть материя
                    // (`cell != kCellAir` и есть S2-кэш «маска непуста»).
                    int di = -1;
                    for (int i = 0; i < faces.nDown && di < 0; ++i) {
                        const SeedCell s = seed_step(x, y, z, faces.down[i].axis,
                                                     faces.down[i].sign);
                        if (grid.cell(s.x, s.y, s.z) == kCellAir) continue;
                        const SurfaceFace f = surface_face_at(
                            grid, s.x, s.y, s.z,
                            anchor_face_pack(faces.down[i].axis,
                                             -faces.down[i].sign));
                        // ТРЕТИЙ ВОПРОС — ТОТ ЖЕ, ЧТО У ГЕЙТА СПАВНА (S20.5):
                        // грань может быть экспонирована, а материя под ней
                        // не держать нагрузки (рубл, среда), и тогда
                        // `spawn_prop_from_id` откажет уже ПОСЛЕ того, как
                        // искатель назвал место. Спрашиваем здесь — и
                        // «искатель = глагол» становится тождеством.
                        if (f.columns > 0 &&
                            anchor_alive(world, anchor_from_surface(f)))
                            di = i;
                    }
                    if (di < 0) continue;
                    const int upAxis = faces.down[di].axis;
                    const int upSign = -faces.down[di].sign;

                    // ...и стена сбоку — касательная плоскость ЭТОЙ опоры,
                    // тем же вопросом к атомам.
                    bool haveWall = false;
                    SeedFace wall{0, 0};
                    for (int a = 0; a < 3 && !haveWall; ++a) {
                        if (a == upAxis || !faces.tangent[a]) continue;
                        for (int sg = -1; sg <= 1 && !haveWall; sg += 2) {
                            const SeedCell nb = seed_step(x, y, z, a, sg);
                            if (grid.cell(nb.x, nb.y, nb.z) == kCellAir)
                                continue;
                            if (surface_face_at(grid, nb.x, nb.y, nb.z,
                                                anchor_face_pack(a, -sg))
                                    .columns == 0)
                                continue;
                            haveWall = true;
                            wall = SeedFace{a, sg};
                        }
                    }
                    if (!haveWall) continue;

                    for (int k = (n < cap ? n : cap - 1); k > at; --k) {
                        score[k] = score[k - 1];
                        out[k] = out[k - 1];
                    }
                    score[at] = sc;
                    // Наружу уходит клетка ОПОРЫ (её и берёт глагол
                    // постановки), а не воздушная клетка вещи.
                    const SeedCell sup = seed_step(x, y, z, upAxis, -upSign);
                    out[at] = StandSpot{
                        static_cast<std::int16_t>(sup.x),
                        static_cast<std::int16_t>(sup.y),
                        static_cast<std::int16_t>(sup.z),
                        anchor_face_pack(upAxis, upSign),
                        anchor_face_pack(wall.axis, -wall.sign)};
                    if (n < cap) ++n;
                }
    }
    return n;
}

std::uint32_t collect_interactable_positions(const Registry& reg, LayerId layer,
                                             Interactable::Kind kind,
                                             std::vector<vec3>& out)
{
    std::uint32_t n = 0;
    auto view = reg.view<const Transform, const Interactable>();
    for (auto e : view) {
        const auto& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        const auto& ia = view.get<const Interactable>(e);
        if (!ia.active || ia.kind != kind) continue;
        out.push_back(tr.pos);
        ++n;
    }
    return n;
}

// stamp_shield_programs, assign_lamp_shields и collect_static_prop_mesh_instances
// переехали в L5 навес света ([game/prop_light.cpp], П4а).

// find_nearest_interactable / interaction_step / prop_interact_step СНЕСЕНЫ
// 2026-11-07 — см. надгробие в prop_system.h: прод-вызовов ноль (отложки
// wired §52), жили только тестами на сами символы; выбор цели — закон фокуса.

std::uint32_t spawn_form_segments(Registry& reg, Entity root, FormId form,
                                  vec3 bodyHalf, float totalKg,
                                  float restitution, float friction,
                                  const GravityFrame& gf, vec3 look) {
    if (!reg.valid(root) || !reg.all_of<Transform>(root)) return 0;
    const FormDef& def = form_def(form);
    if (def.count == 0) return 0;
    // СМЕНА ВОДИТЕЛЯ (CANON S28.3): с этой строки частями тела владеет
    // солвер, и кинематическая поза живого (`BodyParts`) мертва — иначе
    // корень трупа рисовал бы поверх своих сегментов застывшую позу живого.
    reg.remove<BodyParts>(root);

    const Transform& rootTr = reg.get<Transform>(root);
    const vec3 basePos = rootTr.pos;
    const LayerId layer = rootTr.layer;
    const vec3 vel0 = reg.all_of<Velocity>(root)
                          ? reg.get<Velocity>(root).v
                          : vec3{0.0f, 0.0f, 0.0f};
    const vec3 tint = reg.all_of<Renderable>(root)
                          ? reg.get<Renderable>(root).color
                          : vec3{0.5f, 0.5f, 0.5f};
    // МЕШИ ЧАСТЕЙ (И5б-3): вид тела (`Appearance` корня — тот же, что у
    // живого) называет силуэт ЭТОГО плана — труп лежит частями той же модели,
    // что ходила; нет — формой физики, как прежде.
    std::uint16_t silFirst = kMeshNone;
    if (const Appearance* ap = reg.try_get<const Appearance>(root);
        ap != nullptr && ap->silhouette < kSilhouetteCount &&
        kSilhouettes[ap->silhouette].planForm == form &&
        kSilhouettes[ap->silhouette].segCount == def.count)
        silFirst = kSilhouettes[ap->silhouette].firstMesh;
    const Appearance bodyLook = silFirst != kMeshNone
                                    ? reg.get<const Appearance>(root)
                                    : Appearance{};
    auto seg_mesh = [&](std::uint16_t i) {
        return silFirst != kMeshNone ? body_part_mesh(bodyLook, i) : kMeshNone;
    };
    auto seg_layer = [&](std::uint16_t i) {
        return silFirst != kMeshNone ? body_part_layer(bodyLook, i)
                                     : static_cast<std::uint16_t>(0);
    };
    if (Renderable* rr = reg.try_get<Renderable>(root)) {
        rr->mesh = seg_mesh(0);
        rr->layer = seg_layer(0);
    }

    // РАСКЛАДКА — ОДНА ФУНКЦИЯ ПОЗЫ ([game/body_pose.h], CANON S28.3): доли
    // строк — от габарита ЭТОГО тела (S11) в КАДРЕ тела — верх против
    // гравитации этажа, перёд по взгляду, — а не по мировым осям. Та же поза
    // покоя, которую нарисует живое тело, — второй раскладки нет.
    PartPose pose[kMaxFormSegs];
    const BodyScale scale = body_scale(gf, bodyHalf);
    form_rest_pose(form, scale, body_frame(gf, look), basePos, pose);
    auto attach = [&](Entity e, const FormSegDef& sd, const PartPose& pp,
                      float kg) {
        reg.emplace_or_replace<AABB>(e, AABB{pp.half});
        if (sd.prim == FormPrim::Sphere)
            rigid_attach_sphere(reg, e, pp.half.x, kg, restitution, friction);
        else
            rigid_attach_box(reg, e, pp.half, kg, restitution, friction);
        reg.get<RigidBody>(e).q = pp.q;
    };

    // Сегмент 0 — САМ корень: на нём лут, интеракция и сейв-идентичность.
    // Корень остаётся на месте живого тела (поза кладёт его в rootPos).
    Entity made[kMaxFormSegs];
    attach(root, kFormSegs[def.first], pose[0],
           totalKg * kFormSegs[def.first].massFrac);
    made[0] = root;

    std::uint32_t n = 0;
    for (std::uint16_t i = 1; i < def.count; ++i) {
        const FormSegDef& sd = kFormSegs[def.first + i];
        Entity seg = reg.create();
        reg.emplace<Transform>(seg, Transform{pose[i].pos, layer});
        reg.emplace<Velocity>(seg, Velocity{vel0});
        reg.emplace<Renderable>(seg, Renderable{tint, seg_mesh(i), seg_layer(i)});
        // Вид корня — каждой части: сборщик тел берёт из него зерно, фракцию
        // и возраст палитры (рендер связи сегмента с корнем не видит).
        if (silFirst != kMeshNone) reg.emplace<Appearance>(seg, bodyLook);
        reg.emplace<DynamicBodyTag>(seg);
        reg.emplace<BodySegment>(seg, BodySegment{root});
        attach(seg, sd, pose[i], totalKg * sd.massFrac);
        made[i] = seg;
        ++n;

        // СВЯЗЬ — ШАРНИР В ТОЧКЕ СУСТАВА (CANON S28, И1б): якоря — точка
        // сустава в осях части и в осях родителя ([game/body_pose.h]
        // `form_part_joint`), длина ноль — точки совпадают, и рука висит на
        // плече, а не на штанге от центра торса. До 2026-11-25 связь шла
        // центр-к-центру длиной в расстояние между ними: рычаг нулевой,
        // момента связь не давала, и часть вертелась вокруг своего центра.
        // Верёвка (`rope`) остаётся строкой данных: длина ноль у неё значит
        // «не дальше сустава».
        const Entity parent =
            (sd.parent == kFormNoParent) ? root : made[sd.parent];
        const PartJoint pj = form_part_joint(form, scale, i);
        Entity link = reg.create();
        JointLink jl;
        jl.a = seg;
        jl.b = parent;
        jl.anchorA = pj.inPart;
        jl.anchorB = pj.inParent;
        jl.restLen = 0.0f;
        jl.rope = sd.rope != 0;
        reg.emplace<JointLink>(link, jl);
        reg.emplace<BodySegment>(link, BodySegment{root});
        ++n;
    }
    return n;
}


Entity carry_nearest_body(Registry& reg, Entity carrier, const vec3& forward,
                          float reachM, std::uint8_t freeHands) {
    if ((freeHands & 0x3u) == 0) return entt::null; // обе руки заняты
    if (!reg.valid(carrier) || !reg.all_of<Transform>(carrier))
        return entt::null;
    const Transform& ctr = reg.get<Transform>(carrier);
    const float reachSq = reachM * reachM;

    Entity best = entt::null;
    float bestD2 = reachSq;
    auto view = reg.view<RigidBody, Transform>();
    for (auto e : view) {
        if (e == carrier) continue;
        if (reg.all_of<CarriedBy>(e)) continue; // уже в чьих-то руках
        // Сегмент чужого тела не берётся сам — берётся его КОРЕНЬ, иначе
        // игрок таскал бы труп за голову, а таз оставался на полу.
        if (reg.all_of<BodySegment>(e)) continue;
        const Transform& tr = view.get<Transform>(e);
        if (tr.layer != ctr.layer) continue;
        const float d2 = wrap_dist2(ctr.pos, tr.pos, kWorldExtent);
        if (d2 < bestD2) {
            bestD2 = d2;
            best = e;
        }
    }
    if (best == entt::null) return entt::null;

    // Держим перед собой: вперёд на радиус тела плюс полшага, чуть выше
    // центра носителя — вывод из габаритов, не подобранное число.
    const float bodyR = reg.get<RigidBody>(best).radius;
    const float carrierR = reg.all_of<AABB>(carrier)
                               ? std::max(reg.get<AABB>(carrier).half.x,
                                          reg.get<AABB>(carrier).half.y)
                               : 0.4f;
    const vec3 fwd = normalize(forward);
    CarriedBy cb;
    cb.carrier = carrier;
    cb.offset = fwd * (carrierR + bodyR + 0.1f) + vec3{0.0f, 0.0f, 0.2f};
    cb.hand = (freeHands & 0x1u) != 0 ? 0u : 1u; // младшая свободная рука
    reg.emplace_or_replace<CarriedBy>(best, cb);
    return best;
}

std::uint32_t drop_carried(Registry& reg, Entity carrier, const vec3& forward,
                           float throwSpeed, int hand) {
    static thread_local std::vector<Entity> dropped;
    dropped.clear();
    auto view = reg.view<CarriedBy>();
    for (auto e : view) {
        const CarriedBy& cb = view.get<CarriedBy>(e);
        if (cb.carrier != carrier) continue;
        if (hand >= 0 && cb.hand != static_cast<std::uint8_t>(hand)) continue;
        dropped.push_back(e);
    }
    const vec3 fwd = normalize(forward);
    for (Entity e : dropped) {
        reg.remove<CarriedBy>(e);
        // Скорость носителя уже в теле (кинематический follow её зеркалит) —
        // бросок добавляется поверх, поэтому на бегу летит дальше.
        if (auto* vel = reg.try_get<Velocity>(e)) vel->v += fwd * throwSpeed;
        if (auto* rb = reg.try_get<RigidBody>(e)) {
            rb->asleep = false;
            rb->sleepTicks = 0;
        }
    }
    return static_cast<std::uint32_t>(dropped.size());
}

void destroy_body_segments(Registry& reg, const std::vector<Entity>& roots) {
    if (roots.empty()) return;
    static thread_local std::vector<Entity> doomed;
    doomed.clear();
    auto view = reg.view<BodySegment>();
    for (auto e : view) {
        const Entity root = view.get<BodySegment>(e).root;
        for (Entity r : roots) {
            if (r == root) {
                doomed.push_back(e);
                break;
            }
        }
    }
    for (Entity e : doomed) reg.destroy(e);
}

} // namespace giga::game
