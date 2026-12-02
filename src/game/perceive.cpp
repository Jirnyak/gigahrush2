#include "game/perceive.h"

#include <cmath>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "game/combat.h"            // Dead — труп не воспринимает и не воспринимается
#include "game/embody.h"            // NpcRef
#include "game/faction_relations.h" // вражда: ОДИН вопрос «враждебны ли двое»
#include "game/prey.h"              // mob_hostile_to — монстр судит тело
#include "game/guide.h"             // steer_claim, SteerRank, цели
#include "game/investigate.h"       // kInvestigateMinSeverity — порог слуха
#include "game/look.h"              // Look, looking_at — конус любого тела
#include "game/mob_behaviour.h"     // behaviour_aggro_radius, kGazeCosHalfAngle
#include "game/mob_spawn.h"         // MobRef
#include "game/mob_table.h"         // mob_def — строка монстра
#include "game/noise.h"             // loudest_heard — поле шума
#include "game/npc_pool.h"
#include "game/wander.h"            // kAggroRadius — дефолт зрения монстра
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga::game {

// Глаз жителя и взгляд поведений — одна дальность (CANON S25.7: «вижу» у
// одного тела — одно число). Литерал в perceive.h, источник — kGazeRange.
static_assert(kWitnessSightM == kGazeRange,
              "дальность глаза жителя (perceive.h) обязана равняться kGazeRange");

// ЕДИНСТВЕННЫЙ ЧИТАТЕЛЬ ЗАСЛОНЕНИЯ В ВОСПРИЯТИИ. Довод за дверь — в заголовке.
bool sight_blocked(const MacroGrid& grid, const vec3& eye, const vec3& at) {
    SubRayHit hit;
    return sub_march(grid, eye, at, hit);
}

const SenseRow kSenseRows[kSenseClassCount] = {
    {SenseClass::Monster, "монстр", kAggroRadius, kGazeCosHalfAngle,
     kInvestigateHearing},
    {SenseClass::Resident, "житель", kWitnessSightM, kGazeCosHalfAngle,
     kInvestigateHearing},
    {SenseClass::Human, "человек", kWitnessSightM, kGazeCosHalfAngle,
     kInvestigateHearing},
};

float sense_sight_m(SenseClass cls, const MobRef* mr) {
    const SenseRow& row = kSenseRows[static_cast<std::size_t>(cls)];
    if (cls != SenseClass::Monster || mr == nullptr) return row.sightM;
    if (static_cast<std::size_t>(mr->kind) >= kMobKindCount) return row.sightM;
    // Переопределение строкой монстра — та же форма «дефолт + поведение»,
    // которой `behaviour_aggro_radius` работает с 2026-09: авторская дальность
    // 2.15…30 м остаётся ровно той, что была, и перенос ничего не сдвигает.
    return behaviour_aggro_radius(
        static_cast<MobBehaviour>(mob_def(static_cast<MobKind>(mr->kind)).behaviour),
        row.sightM);
}

float sense_hearing_mult(SenseClass cls, const MobRef* mr) {
    const SenseRow& row = kSenseRows[static_cast<std::size_t>(cls)];
    if (cls != SenseClass::Monster || mr == nullptr) return row.hearingMult;
    if (static_cast<std::size_t>(mr->kind) >= kMobKindCount) return row.hearingMult;
    const MobBehaviour beh = static_cast<MobBehaviour>(
        mob_def(static_cast<MobKind>(mr->kind)).behaviour);
    // Довод Безэхого — перенос референса дословно: «deadEcho && !revealed ->
    // return false», а «revealed» в этом дереве не существует, поэтому отказ И
    // ЕСТЬ его до-раскрытое поведение. Ноль множителя выражает это данными.
    return beh == MobBehaviour::DeadEcho ? 0.0f : row.hearingMult;
}

namespace {

// «Враждебны ли двое» — ОДИН вопрос, две сегодняшние двери под ним. Монстр
// судит фракцию жертвы таблицей `kMobVsFaction` (`mob_hostile_to`), житель —
// изменяемой матрицей фракций (`bodies_hostile`). Это НЕ ветка «если игрок»:
// развилка идёт по тождеству СУБЪЕКТА, что и требует S13.7a.
bool hostile_pair(const NpcPool& pool, const FactionRelations& rel,
                  bool selfIsMob, NpcId selfId, bool otherIsMob, NpcId otherId) {
    if (selfIsMob) {
        // Монстр и монстр не враждуют — у монстра нет строки алайфа вовсе,
        // поэтому вопрос к нему невыразим (и это перепись, не выбор).
        if (otherIsMob) return false;
        return mob_hostile_to(pool, otherId);
    }
    if (otherIsMob) return true;  // монстр враждебен любому телу с тождеством
    return bodies_hostile(rel, pool, selfId, otherId);
}

// ПЕРЕПИСЬ ТЕЛ С ТОЖДЕСТВОМ — по ней идут ОБА цикла прохода, наблюдатели и
// цели.
//
// ЗАЧЕМ ОНА ЕСТЬ: ЛЕЧЕНИЕ ЗАМЕРЕННОГО ДЕФЕКТА (2026-11-12, этаж 0, Release,
// `--prof`). Первая редакция прохода обходила `view<const Transform>` дважды
// вложенно, а `Transform` носит ВСЁ, что стоит в мире: на этаже 0 это ~32 тысячи
// пропов против ~500 тел. Проход стоил **77.6 мс на кадр из 98.7** (~9.7 мс на
// тик, восемь тиков в кадре, остальные отброшены) — игра шла в 10 кадров в
// секунду, и дело было не в лучах: маршей в тике пять. Шапка заголовка при этом
// сообщала «0.166 мс на проход» — она мерила МАРШ и не мерила ПРОХОД (AGENTS.md
// «Measure the thing»: метрика была зелёной, а кадр — нет).
//
// ФОРМА — «обход по записям» ([sim/cell_bins.h] `nearest_in_radius`): дальность
// зрения 20-30 м накрывает тысячи клеток, поэтому поиск идёт по ТЕЛАМ, а не по
// клеткам, и стоит O(тел) на наблюдателя независимо от радиуса. Перепись
// собирается из видов ТОЖДЕСТВА (`MobRef`, `NpcRef`): EnTT ведёт многокомпонентный
// вид по меньшему пулу, поэтому сборка стоит O(тел), а не O(сущностей).
//
// Указатели на строки тождества живут до конца прохода: проход рождает только
// `Senses` и `Steer`, пулы `MobRef`/`NpcRef` он не трогает.
struct Body {
    Entity e;
    vec3 pos;
    const MobRef* mr;
    const NpcRef* nr;
    vec3 eye; // глаз тела (`body_eye@game/embody.h`) — один на движок, Ш2б
};

// Глаз из габарита тела; тело без AABB смотрит из центра.
vec3 eye_of(const Registry& reg, Entity e, const vec3& pos,
            const GravityFrame& gf) {
    const AABB* box = reg.try_get<const AABB>(e);
    return box != nullptr ? body_eye(pos, box->half, gf) : pos;
}

void census_bodies(Registry& reg, LayerId layer, const GravityFrame& gf,
                   std::vector<Body>& out) {
    out.clear();
    auto mobs = reg.view<const Transform, const MobRef>();
    for (auto e : mobs) {
        const Transform& tr = mobs.get<const Transform>(e);
        if (tr.layer != layer) continue;
        // ТРУП НЕ ВОСПРИНИМАЕТ И НЕ ВОСПРИНИМАЕТСЯ — и `Dead` (тик смерти), и
        // `Corpse` (после `finalize_deaths`, который снимает `Dead`, а `NpcRef`
        // оставляет). Одного `Dead` мало: ревизор шутера 2026-11-30 нашёл, что
        // осевший труп жителя оставался в переписи «врагом» — `bodies_hostile`
        // спрашивает `pool.valid`, а не `alive`, — и к нему шла погоня.
        if (reg.any_of<Dead, Corpse>(e)) continue;
        out.push_back(Body{e, tr.pos, &mobs.get<const MobRef>(e),
                           reg.try_get<NpcRef>(e), eye_of(reg, e, tr.pos, gf)});
    }
    auto npcs = reg.view<const Transform, const NpcRef>();
    for (auto e : npcs) {
        if (reg.all_of<MobRef>(e)) continue;  // уже вписан первым видом
        const Transform& tr = npcs.get<const Transform>(e);
        if (tr.layer != layer) continue;
        if (reg.any_of<Dead, Corpse>(e)) continue;  // довод — выше
        out.push_back(Body{e, tr.pos, nullptr, &npcs.get<const NpcRef>(e),
                           eye_of(reg, e, tr.pos, gf)});
    }
}

static_assert(kAimFreshTicks == kPerceivePeriod,
              "заявка прицела живёт ровно период восприятия: восприятие "
              "перезаявляет её раз в свой период ([look.h] Aim)");

} // namespace

PerceiveTick perceive_step(Registry& reg, const MacroGrid& grid,
                           const NoiseField& noise, NpcPool& pool,
                           const FactionRelations& rel, LayerId layer,
                           std::uint64_t tick, const GravityField* gravity,
                           const ZoneNav* zones) {
    PerceiveTick out{};
    const GravityFrame gf = steer_frame_of(gravity);
    // Земля сторожа края — та же, что возьмёт писатель: дверь пеленга судит
    // исполнимость шага к зоне цели ею же ([game/guide.h] `steer_pursue`).
    const SteerGround ground = steer_ground_of(&grid, gravity);
    const std::uint64_t phase = tick % kPerceivePeriod;
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);

    // ПРОГРЕВ ПУЛОВ — снятие УБ, а не удобство: `Senses` и `Steer` рождаются
    // ВНУТРИ живого вида, и закон дерева требует, чтобы хранилище существовало
    // до его открытия (тот же довод, что у `steer_pool_warm` в [game/guide.h]).
    (void)reg.storage<Senses>();
    (void)reg.storage<Aim>(); // заявка прицела рождается внутри обхода (Ш2б)
    steer_pool_warm(reg);
    // Буфер переживает проходы — аллокаций в тике нет (тот же приём, что у
    // бинов в [game/combat.cpp]).
    static thread_local std::vector<Body> bodies;
    census_bodies(reg, layer, gf, bodies);
    for (const Body& self : bodies) {
        const Entity e = self.e;
        const vec3& pos = self.pos;
        const MobRef* mr = self.mr;
        const NpcRef* nr = self.nr;
        const bool human = reg.all_of<CameraTag>(e);
        if (hash_u32(static_cast<std::uint32_t>(entt::to_integral(e))) %
                kPerceivePeriod !=
            phase)
            continue;
        ++out.bodies;

        const SenseClass cls = human      ? SenseClass::Human
                               : mr != nullptr ? SenseClass::Monster
                                               : SenseClass::Resident;
        const SenseRow& row = kSenseRows[static_cast<std::size_t>(cls)];
        const float sightM = sense_sight_m(cls, mr);
        const float sight2 = sightM * sightM;
        const Look* look = reg.try_get<Look>(e);
        // СЛЕПОТА — СТРОКА, А НЕ ВЕТКА: `fovCos > 1` значит «конус пуст».
        // Телу без взгляда зрение тоже невыразимо, и это тот же случай.
        const bool blind = row.fovCos > 1.0f || look == nullptr;
        if (blind) ++out.blind;

        Senses& sen = reg.get_or_emplace<Senses>(e);
        sen.foe = entt::null;
        sen.foeDist = -1.0f;
        sen.visible = 0;
        sen.heardSev = 0;
        sen.tick = stamp;

        const vec3 eye = self.eye;
        float bestDist2 = sight2;
        vec3 bestBearing{0.0f, 0.0f, 0.0f};

        if (!blind) {
            for (const Body& other : bodies) {
                const Entity t = other.e;
                if (t == e) continue;
                ++out.scanned;
                const MobRef* tmr = other.mr;
                const NpcRef* tnr = other.nr;
                // ОТСЕЧКА 1 — дистанция, тороидальная.
                const float d2 = wrap_dist2(pos, other.pos, kWorldExtent);
                if (d2 > sight2) continue;
                if (!hostile_pair(pool, rel, mr != nullptr,
                                  nr != nullptr ? nr->id : kInvalidNpc,
                                  tmr != nullptr,
                                  tnr != nullptr ? tnr->id : kInvalidNpc))
                    continue;
                ++out.pairsNear;
                // ПЕЛЕНГ «ОТ СЕБЯ К ЦЕЛИ», и порядок аргументов тут несущий:
                // `wrap_delta_f(a,b)` есть `b − a`. Первая редакция этого
                // файла держала его НАОБОРОТ — конус смотрел назад, а погоня
                // вела ОТ врага; поймано гейтом нового сьюта до прогона.
                // Конвенция — та же, что у погони (`wander.cpp`) и у
                // `steer_to_zone`.
                // ГЛАЗ К ГЛАЗУ (Ш2б): конус и луч судят одну пару точек —
                // прежде пеленг шёл центр→центр, а луч глаз→глаз.
                const float bx = wrap_delta_f(eye.x, other.eye.x, kWorldExtent);
                const float by = wrap_delta_f(eye.y, other.eye.y, kWorldExtent);
                const float bz = wrap_delta_f(eye.z, other.eye.z, kWorldExtent);
                // ОТСЕЧКА 2 — КОНУС. Агностичен к тому, что в клетке: это
                // чистая геометрия над направлением взгляда любого тела.
                if (!looking_at(look->dir, bx, by, bz, row.fovCos)) continue;
                ++out.pairsCone;
                // ОТСЕЧКА 3 — ЗАСЛОНЕНИЕ, одной дверью и ПОСЛЕДНЕЙ.
                ++out.rays;
                // БЛИЖАЙШИЙ ОБРАЗ, А НЕ СЫРАЯ КООРДИНАТА. `sub_march` берёт
                // конец «как дан» (его контракт — снарядный интегратор ходит в
                // непрерывных координатах), поэтому пара на шве тора
                // маршировалась бы через ПОЛМИРА и была заслонена всегда.
                // Пеленг выше уже свёрнут — здесь тот же ответ, в точке.
                const vec3 at{eye.x + bx, eye.y + by, eye.z + bz};
                if (sight_blocked(grid, eye, at)) {
                    ++out.occluded;
                    continue;
                }
                if (sen.visible < 255) ++sen.visible;
                // РАВНЫЕ РАССТОЯНИЯ РАЗВОДИТ id, А НЕ ПОРЯДОК ОБХОДА: «ближайший
                // враг» обязан быть свойством мира, а не памяти (тот же закон,
                // что у `CellBins::nearest_in_radius`). Иначе смена порядка
                // переписи меняла бы исход на симметричной сцене.
                if (sen.foe == entt::null || d2 < bestDist2 ||
                    (d2 == bestDist2 && t < sen.foe)) {
                    bestDist2 = d2;
                    bestBearing = vec3{bx, by, bz};
                    sen.foe = t;
                    sen.foeDist = std::sqrt(d2);
                }
            }
        }

        // ЗАЯВКА ЦЕЛИ. Восприятие СКОРОСТИ НЕ ПИШЕТ — у него нет `Velocity` в
        // виде, поэтому второй писатель здесь НЕВЫРАЗИМ, а не запрещён
        // (сильнейшая форма гейта, CANON S25.4).
        const bool immobile =
            mr != nullptr &&
            static_cast<std::size_t>(mr->kind) < kMobKindCount &&
            (mob_def(static_cast<MobKind>(mr->kind)).aiFlags &
             static_cast<std::uint8_t>(AiFlag::Immobile)) != 0;
        if (sen.foe != entt::null) {
            ++out.sawFoe;
            // ЗАЯВКА ПРИЦЕЛА (Ш2б): тело смотрит НА того, кого видит — глазом на
            // его глаз, с вертикалью; `look_step` читает её старше хода.
            // Носитель камеры смотрит камерой — заявка ему не нужна.
            if (!human) {
                ++out.claimAim;
                reg.emplace_or_replace<Aim>(
                    e, Aim{vec3{eye.x + bestBearing.x, eye.y + bestBearing.y,
                                eye.z + bestBearing.z},
                           stamp});
            }
            if (!immobile && !human) {
                const float sp =
                    mr != nullptr
                        ? static_cast<float>(
                              mob_def(static_cast<MobKind>(mr->kind)).speedMmps) *
                              0.001f
                        : kWalkSpeedMps;
                // К СУЩНОСТИ — ОДНОЙ ДВЕРЬЮ ПЕЛЕНГА (CANON S30 п.5): враг в
                // другой зоне — нав в его зону, хоть он и виден; в моей —
                // пеленг; упёрся — цель брошена, тело ведёт слабейший.
                Target chase;
                if (steer_pursue(reg, e, zones, gf, ground, pos, bestBearing,
                                 bestBearing, sp, SteerRank::Chase, chase) &&
                    steer_claim(reg, e, tick, SteerRank::Chase, chase))
                    ++out.claimSight;
            }
            continue;  // ЗРЕНИЕ СТАРШЕ СЛУХА — услышанное уже не нужно
        }

        // СЛУХ — диффузное поле шума, тот же вопрос, что задавал `investigate`.
        // ГЛУХОЙ НЕ СПРАШИВАЕТ ПОЛЕ ВОВСЕ. Ноль множителя нельзя отдать
        // `loudest_heard`: он начинается с `mult > 0 ? mult : 1.0f`, то есть
        // КОЭРСИТ ноль в единицу, и «глухой по построению» стало бы ложью
        // шапки. Поймано гейтом нового сьюта (блок 3b) до прогона.
        const float hearMult = sense_hearing_mult(cls, mr);
        if (hearMult <= 0.0f) continue;
        float dist = 0.0f;
        const Noise* n = loudest_heard(
            noise, layer, pos, hearMult,
            kInvestigateMinSeverity,
            static_cast<std::uint32_t>(entt::to_integral(e)), &dist);
        if (n == nullptr) continue;
        ++out.heard;
        sen.heardSev = n->severity;
        if (immobile || human) continue;
        if (dist <= kInvestigateArriveRadius) {
            // ПРИБЫЛ. Стоит у звука, а не вращается вокруг точки: это и есть
            // «ищет», и это единственный устойчивый ответ — рулить на цель, на
            // которой стоишь, значит нормировать ноль. Перенос из снесённого
            // прохода слуха вместе с его доводом.
            if (steer_claim(reg, e, tick, SteerRank::Noise, target_hold()))
                ++out.claimNoise;
            continue;
        }
        const float hx = wrap_delta_f(pos.x, n->x, kWorldExtent);
        const float hy = wrap_delta_f(pos.y, n->y, kWorldExtent);
        const float hz = wrap_delta_f(pos.z, n->z, kWorldExtent);
        const float sp = mr != nullptr
                             ? static_cast<float>(
                                   mob_def(static_cast<MobKind>(mr->kind)).speedMmps) *
                                   0.001f
                             : kWalkSpeedMps;
        // К ТОЧКЕ — той же дверью, что к сущности (CANON S30 п.5).
        const vec3 toNoise{hx, hy, hz};
        Target heard;
        if (steer_pursue(reg, e, zones, gf, ground, pos, toNoise, toNoise, sp,
                         SteerRank::Noise, heard) &&
            steer_claim(reg, e, tick, SteerRank::Noise, heard))
            ++out.claimNoise;
    }
    return out;
}

} // namespace giga::game
