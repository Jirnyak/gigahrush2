#include <cmath>
#include <cstdio>
#include <vector>

#include "core/rng.h"
#include "core/wrap.h"
#include "game/combat.h"
#include "game/detection_table.h"
#include "game/embody.h"
#include "game/faction.h"
#include "game/faction_relations.h"
#include "game/light_vis_bake.h"
#include "game/prey.h"
#include "game/guide.h"
#include "game/investigate.h"
#include "game/look.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/noise.h"
#include "game/npc_pool.h"
#include "game/perceive.h"
#include "game/sight_probe.h"
#include "game/wander.h"
#include "game/perceive.h"
#include "game/zone_nav.h"
#include "sim/camera.h"
#include "world/gravity.h"
#include "world/los.h"
#include "world/macro_grid.h"
#include "world/materials.h"
#include "world/types.h"

namespace perceive_detail {

inline const SenseRow& sense_row(SenseClass c) {
    return kSenseRows[static_cast<std::size_t>(c)];
}

inline bool near_eq(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

inline float mob_speed_mps(MobKind k) {
    return static_cast<float>(mob_def(k).speedMmps) * 0.001f;
}

inline float len3(const vec3& v) {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

inline int sub_index_of(float m) {
    return static_cast<int>(std::floor(m / kVoxelSize));
}

inline constexpr float kEyeZ = 10.125f;
// Тела стенда — рост 1.75 м (AABB ниже), глаз — `body_eye` (Ш2б): подъём глаза
// той же долей роста, что у камеры.
inline constexpr float kStandHalfH = 0.875f;
inline const float kStandZ =
    kEyeZ - eye_lift_of_height(2.0f * kStandHalfH);   // ≈ 9.3725 м — высота тела
inline constexpr int kEyeCellZ = 5;
inline constexpr int kEyeSubZ = 0;
inline constexpr int kRaySubY = 0;

inline constexpr std::uint32_t kAnon = 0u;

inline NoiseProfile loud_noise() {
    NoiseProfile p;
    p.levelDb = 100.0f;
    p.ttlMs = 60000;
    p.sound = SoundRow::Shot;
    return p;
}

// above the look threshold at 20 m (62 dB), under it at 32 m (58 dB)
inline NoiseProfile rifle_noise() {
    NoiseProfile p = loud_noise();
    p.levelDb = 88.0f;
    return p;
}

inline void tick_add(PerceiveTick& a, const PerceiveTick& b) {
    a.bodies += b.bodies;
    a.blind += b.blind;
    a.scanned += b.scanned;
    a.pairsNear += b.pairsNear;
    a.pairsCone += b.pairsCone;
    a.rays += b.rays;
    a.occluded += b.occluded;
    a.sawFoe += b.sawFoe;
    a.heard += b.heard;
    a.claimSight += b.claimSight;
    a.claimAim += b.claimAim;
    a.claimNoise += b.claimNoise;
}

inline void guide_add(GuideTick& a, const GuideTick& b) {
    a.led += b.led;
    a.held += b.held;
    a.stale += b.stale;
    a.bogus += b.bogus;
    a.unresolved += b.unresolved;
    a.foreign += b.foreign;
    for (std::size_t i = 0; i < kSteerRankCount; ++i) a.byRank[i] += b.byRank[i];
}

// Что случилось с ОДНИМ телом за полный период восприятия.
struct Watched {
    PerceiveTick sum{};                 // счётчики прохода, сложенные по окну
    GuideTick guide{};                  // то же у писателя, если он звался
    Senses sen{};                       // слепок компонента В ТИК ВИЗИТА
    Target target{};                    // цель живой заявки того же тика
    SteerRank rank = SteerRank::None;   // и её ранг
    std::uint32_t visits = 0;           // тиков окна, в которых тело посещено
    std::uint64_t at = 0;               // номер последнего такого тика
    bool claimed = false;               // заявка в тик визита вообще была
};

struct Stand {
    Registry reg;
    NoiseField noise;
    NpcPool pool;
    FactionRelations rel = kBaseFactionMatrix;
    ZoneNav zn;
    LayerId layer = 0;
    const GravityField* gravity = nullptr;

    Stand() {
        pool.init();
        zone_fixture::arm_zones_one(zn);
    }

    Entity mob(MobKind k, const vec3& at) {
        const Entity e = reg.create();
        reg.emplace<Transform>(e, Transform{at, layer});
        reg.emplace<Velocity>(e, Velocity{});
        const std::int16_t hp = static_cast<std::int16_t>(mob_def(k).hp);
        reg.emplace<MobRef>(e, MobRef{static_cast<std::uint8_t>(k), 1, hp, hp});
        // Габарит — рост стенда: глаз обоих тел в одном субвоксельном ряду.
        reg.emplace<AABB>(e, AABB{vec3{0.4f, 0.4f, kStandHalfH}});
        return e;
    }

    Entity resident(Faction f, const vec3& at) {
        const NpcId id = pool.spawn();
        pool.hp(id) = 100;
        pool.rpg(id) = RpgStats{};
        pool.faction(id) = static_cast<std::uint16_t>(f);
        pool.height_mm(id) = 1750;
        const Entity e = reg.create();
        reg.emplace<Transform>(e, Transform{at, layer});
        reg.emplace<Velocity>(e, Velocity{});
        reg.emplace<NpcRef>(e, NpcRef{id});
        reg.emplace<AABB>(e, AABB{vec3{0.4f, 0.4f, kStandHalfH}});
        return e;
    }

    void aim(Entity e, const vec3& dir) {
        reg.emplace_or_replace<Look>(e, Look{normalize(dir)});
    }

    std::uint32_t publish(const vec3& at, const NoiseProfile& p) {
        const std::uint32_t id = noise_publish(noise, layer, at, p, kAnon);
        noise_step(noise, kFlightMs);
        return id;
    }

    template <class Fn>
    Watched window(const MacroGrid& grid, Entity watch, std::uint64_t from,
                   Fn&& after) {
        Watched out{};
        for (std::uint64_t t = from; t < from + kPerceivePeriod; ++t) {
            tick_add(out.sum, perceive_step(reg, grid, noise, pool, foe_masks(rel), layer,
                                            t, gravity));
            const Senses* s =
                watch == entt::null ? nullptr : reg.try_get<Senses>(watch);
            if (s != nullptr && s->tick == static_cast<std::uint32_t>(t)) {
                ++out.visits;
                out.at = t;
                out.sen = *s;
                const Steer* st = reg.try_get<Steer>(watch);
                if (st != nullptr && steer_claim_live(*st, t)) {
                    out.claimed = true;
                    out.rank = st->rank;
                    out.target = st->target;
                }
            }
            after(t);
        }
        return out;
    }

    Watched window(const MacroGrid& grid, Entity watch, std::uint64_t from) {
        return window(grid, watch, from, [](std::uint64_t) {});
    }

    // ...то же окно, но с ЕДИНСТВЕННЫМ ПИСАТЕЛЕМ СКОРОСТИ в том же тике и с
    // той же гравитацией. Иначе блок судил бы скорость, записанную ДО вызова.
    Watched window_led(const MacroGrid& grid, Entity watch, std::uint64_t from) {
        GuideTick acc{};
        Watched out = window(grid, watch, from, [&](std::uint64_t t) {
            guide_add(acc, guide_step(reg, zn, layer, t, gravity, nullptr));
        });
        out.guide = acc;
        return out;
    }
};

inline void stamp_panel(MacroGrid& g, int cx, int cy, int cz, int sx) {
    for (int sy = 0; sy < kSubDim; ++sy)
        for (int sz = 0; sz < kSubDim; ++sz)
            g.mask(cx, cy, cz).set(sub_bit(sx, sy, sz));
}

inline void wipe_cell(MacroGrid& g, int cx, int cy, int cz) {
    g.mask(cx, cy, cz).clear_all();
    g.set_cell(cx, cy, cz, kCellAir);
}

} // namespace perceive_detail

static void test_perceive_all() {
    using namespace perceive_detail;

    MacroGrid grid;

    {
        std::size_t blindRows = 0;
        for (std::size_t i = 0; i < kSenseClassCount; ++i) {
            const SenseRow& row = kSenseRows[i];
            CHECK(row.cls == static_cast<SenseClass>(i));
            CHECK(row.name != nullptr);
            CHECK(row.sightM > 0.0f);
            CHECK(row.hearingMult > 0.0f);
            if (row.fovCos > 1.0f) ++blindRows;
        }
        // Та же проверка у таблицы РАНГОВ: имя ранга ищется индексом, и
        // переставленная строка переименовала бы заявку в печати (и в приборе).
        for (std::size_t i = 0; i < kSteerRankCount; ++i)
            CHECK(kSteerRankRows[i].rank == static_cast<SteerRank>(i));

        const SenseRow& mon = kSenseRows[static_cast<std::size_t>(SenseClass::Monster)];
        const SenseRow& res = kSenseRows[static_cast<std::size_t>(SenseClass::Resident)];
        const SenseRow& hum = kSenseRows[static_cast<std::size_t>(SenseClass::Human)];
        CHECK(mon.sightM == kAggroRadius);
        CHECK(res.sightM == kWitnessSightM);
        CHECK(hum.sightM == kWitnessSightM);
        CHECK(mon.fovCos == kGazeCosHalfAngle);
        CHECK(res.fovCos == kGazeCosHalfAngle);
        CHECK(hum.fovCos == kGazeCosHalfAngle);
        CHECK(mon.hearingMult == kInvestigateHearing);
        CHECK(res.hearingMult == kInvestigateHearing);
        CHECK(hum.hearingMult == kInvestigateHearing);
        static_assert(kGazeCosHalfAngle > 0.0f && kGazeCosHalfAngle < 1.0f,
                      "конус обязан быть конусом, а не полусферой и не лучом");

        static_assert(SteerRank::Noise < SteerRank::Chase,
                      "слух обязан быть СЛАБЕЕ зрения: это и есть арбитраж");
        static_assert(SteerRank::Walk < SteerRank::Noise,
                      "...и сильнее прогулки, иначе услышанное не перебивает "
                      "даже блуждание");
        static_assert(SteerRank::Chase < SteerRank::Flee,
                      "бегство остаётся сильнейшим: увидел врага — не повод "
                      "перестать убегать");
        static_assert(kPerceivePeriod == kWanderPeriod,
                      "период восприятия обязан совпадать с периодом прогулки");


        std::printf("[восприятие] таблица: %zu строк, слепых по строке "
                    "(fovCos > 1) сегодня %zu; зрение монстра %.1f м, жителя "
                    "%.1f м, конус 2x%.0f градусов\n",
                    kSenseClassCount, blindRows,
                    static_cast<double>(mon.sightM),
                    static_cast<double>(res.sightM),
                    static_cast<double>(std::acos(kGazeCosHalfAngle) * 180.0 /
                                        3.14159265358979));
    }

    {
        const vec3 fwd{1.0f, 0.0f, 0.0f};
        CHECK(looking_at(fwd, 10.0f, 0.0f, 0.0f, kGazeCosHalfAngle));
        CHECK(!looking_at(fwd, -10.0f, 0.0f, 0.0f, kGazeCosHalfAngle));

        // ...И ТОТ ЖЕ ВОПРОС ПРОХОДУ. Два тела, чистая линия, враг СТРОГО
        // ВПЕРЕДИ по направлению взгляда.
        const float y = 44.125f;
        Stand st;
        const vec3 obsAt{30.1f, y, kStandZ};
        const vec3 aheadAt{42.1f, y, kStandZ};
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        const Entity foe = st.resident(Faction::Citizens, aheadAt);
        st.aim(obs, fwd);
        const Watched w = st.window(grid, obs, 1);
        std::printf("[восприятие] ПОЛЯРНОСТЬ: тело смотрит в +x, враг в +x на "
                    "%.0f м → pairsNear %u, pairsCone %u, sawFoe %u "
                    "(обязаны быть 1/1/1)\n",
                    static_cast<double>(aheadAt.x - obsAt.x),
                    static_cast<unsigned>(w.sum.pairsNear),
                    static_cast<unsigned>(w.sum.pairsCone),
                    static_cast<unsigned>(w.sum.sawFoe));
        CHECK(w.sum.pairsNear == 1u);
        CHECK(w.sum.pairsCone == 1u);
        CHECK(w.sen.foe == foe);
    }

    {
        const float y = 40.125f;                 // клетка 20, ряд sy = 0
        const int cy = cell_of_metres(y);
        CHECK(cy == 20);
        CHECK(cell_of_metres(kEyeZ) == kEyeCellZ);
        CHECK(sub_index_of(kEyeZ) == kEyeCellZ * kSubDim + kEyeSubZ);
        CHECK(sub_index_of(y) == cy * kSubDim + kRaySubY);

        Stand st;
        const vec3 obsAt{30.1f, y, kStandZ};
        const vec3 foeAt{42.1f, y, kStandZ};     // РОВНО 12 м по +x
        const float want = foeAt.x - obsAt.x;    // независимый расчёт: 12 м
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        const Entity foe = st.resident(Faction::Citizens, foeAt);
        st.aim(obs, vec3{1.0f, 0.0f, 0.0f});     // смотрит ПРЯМО на цель
        // Предпосылки, без которых блок прошёл бы вакуумно.
        CHECK(mob_hostile_to(st.pool, st.reg.get<const NpcRef>(foe).id));
        CHECK(want < perceive_detail::sense_row(SenseClass::Monster).sightM);
        CHECK(st.reg.try_get<Look>(foe) == nullptr);

        std::uint64_t t0 = 1;

        const Watched clear = st.window(grid, obs, t0);
        t0 += kPerceivePeriod;
        CHECK(clear.visits == 1u);               // стаггер: ровно один визит
        CHECK(clear.sum.bodies == 2u);
        CHECK(clear.sum.blind == 1u);            // цель без взгляда
        CHECK(clear.sum.pairsNear == 1u);
        CHECK(clear.sum.pairsCone == 1u);
        CHECK(clear.sum.rays == 1u);             // луч заплачен РОВНО ОДИН
        CHECK(clear.sum.occluded == 0u);
        CHECK(clear.sum.sawFoe == 1u);
        CHECK(clear.sen.foe == foe);
        CHECK(clear.sen.visible == 1u);
        CHECK(near_eq(clear.sen.foeDist, want));
        CHECK(clear.sen.tick == static_cast<std::uint32_t>(clear.at));
        CHECK(clear.claimed);
        CHECK(clear.rank == SteerRank::Chase);
        CHECK(clear.target.kind == TargetKind::Dir);
        CHECK(clear.sum.claimSight == 1u);
        CHECK(clear.sum.claimNoise == 0u);

        const int wallCx = 18;                   // 36.00..36.25 м — внутри зазора
        CHECK(wallCx > cell_of_metres(obsAt.x));
        CHECK(wallCx < cell_of_metres(foeAt.x));
        stamp_panel(grid, wallCx, cy, kEyeCellZ, 0);
        CHECK(grid.cell(wallCx, cy, kEyeCellZ) == kCellAir);
        CHECK(grid.solid(wallCx, cy, kEyeCellZ, 0, kRaySubY, kEyeSubZ));
        // Дверь заслонения — ПРЯМО, до всякого прохода: один вопрос, один
        // читатель. Отрезок тот же, что построит проход (глаз → глаз).
        const GravityFrame gf0 = steer_frame_of(nullptr);
        const vec3 eye = body_eye(obsAt, vec3{0.4f, 0.4f, kStandHalfH}, gf0);
        const vec3 at = body_eye(foeAt, vec3{0.4f, 0.4f, kStandHalfH}, gf0);
        CHECK(near_eq(eye.z, kEyeZ));
        CHECK(sight_blocked(grid, eye, at));
        CHECK(sight_blocked(grid, at, eye));     // заслон симметричен

        const Watched walled = st.window(grid, obs, t0);
        t0 += kPerceivePeriod;
        CHECK(walled.visits == 1u);
        CHECK(walled.sum.pairsNear == 1u);       // дистанция пройдена...
        CHECK(walled.sum.pairsCone == 1u);       // ...и конус пройден...
        CHECK(walled.sum.rays == 1u);
        CHECK(walled.sum.occluded == 1u);        // ...а ОТКЛОНИЛ ЛУЧ
        CHECK(walled.sum.sawFoe == 0u);
        CHECK(walled.sen.foe == entt::null);
        CHECK(walled.sen.visible == 0u);
        CHECK(walled.sen.foeDist < 0.0f);        // «врага не видно» — не ноль
        CHECK(walled.sum.claimSight == 0u);
        CHECK(walled.sen.tick == static_cast<std::uint32_t>(walled.at));
        CHECK(walled.sen.tick != clear.sen.tick);

        grid.mask(wallCx, cy, kEyeCellZ).clear(sub_bit(0, kRaySubY, kEyeSubZ));
        CHECK(!sight_blocked(grid, eye, at));
        const Watched slit = st.window(grid, obs, t0);
        t0 += kPerceivePeriod;
        CHECK(slit.sum.occluded == 0u);
        CHECK(slit.sen.foe == foe);
        CHECK(slit.sen.visible == 1u);
        CHECK(near_eq(slit.sen.foeDist, want));

        grid.fill_cell(wallCx, cy, kEyeCellZ, material_row("concrete"));
        CHECK(grid.cell(wallCx, cy, kEyeCellZ) != kCellAir);
        CHECK(sight_blocked(grid, eye, at));
        const Watched solid = st.window(grid, obs, t0);
        CHECK(solid.sum.occluded == 1u);
        CHECK(solid.sen.visible == 0u);
        CHECK(solid.sen.foe == entt::null);

        wipe_cell(grid, wallCx, cy, kEyeCellZ);
        CHECK(!sight_blocked(grid, eye, at));    // арена сдана чистой
        std::printf("[восприятие] заслонение на %.0f м: чисто — вижу (%u луч), "
                    "панель в 1 атом (тип клетки ВОЗДУХ) — не вижу, щель в "
                    "1 атом — снова вижу, полная клетка — не вижу\n",
                    static_cast<double>(want),
                    static_cast<unsigned>(clear.sum.rays));
    }

    {
        const float y = 60.125f;
        Stand st;
        const vec3 obsAt{30.1f, y, kStandZ};
        const vec3 behindAt{20.1f, y, kStandZ};   // 10 м по −x, за спиной
        const Entity obs = st.resident(Faction::Citizens, obsAt);
        const Entity foe = st.mob(MobKind::Zombie, behindAt);
        CHECK(st.reg.try_get<Controller>(obs) == nullptr);  // НЕ носитель камеры
        CHECK(st.reg.try_get<Look>(foe) == nullptr);       // враг не смотрит
        const float gap = obsAt.x - behindAt.x;
        CHECK(gap < perceive_detail::sense_row(SenseClass::Resident).sightM);

        std::uint64_t t0 = 1;

        st.aim(obs, vec3{1.0f, 0.0f, 0.0f});
        const Watched back = st.window(grid, obs, t0);
        t0 += kPerceivePeriod;
        CHECK(back.visits == 1u);
        CHECK(back.sum.pairsNear == 1u);   // дистанция и вражда пройдены...
        CHECK(back.sum.pairsCone == 0u);   // ...и ОТКЛОНИЛ КОНУС
        CHECK(back.sum.rays == 0u);        // за конусом луч не заплачен
        CHECK(back.sum.occluded == 0u);    // и отказ НЕ списан на материю
        CHECK(back.sen.visible == 0u);
        CHECK(back.sen.foe == entt::null);
        CHECK(back.sum.claimSight == 0u);

        st.aim(obs, vec3{-1.0f, 0.0f, 0.0f});
        const Watched front = st.window(grid, obs, t0);
        CHECK(front.visits == 1u);
        CHECK(front.sum.pairsCone == 1u);
        CHECK(front.sum.rays == 1u);
        CHECK(front.sen.visible == 1u);
        CHECK(front.sen.foe == foe);
        CHECK(near_eq(front.sen.foeDist, gap));
        CHECK(front.claimed);
        CHECK(front.rank == SteerRank::Chase);
        CHECK(near_eq(front.target.speed, kWalkSpeedMps));

        const float half = std::acos(kGazeCosHalfAngle);
        const vec3 fwd{1.0f, 0.0f, 0.0f};
        CHECK(looking_at(fwd, std::cos(half) * 10.0f, std::sin(half) * 10.0f,
                         0.0f, kGazeCosHalfAngle));
        CHECK(!looking_at(fwd, std::cos(half + 0.02f) * 10.0f,
                          std::sin(half + 0.02f) * 10.0f, 0.0f,
                          kGazeCosHalfAngle));
        CHECK(looking_at(fwd, std::cos(half) * 10.0f, 0.0f,
                         std::sin(half) * 10.0f, kGazeCosHalfAngle));
        CHECK(looking_at(fwd, std::cos(half) * 10.0f, 0.0f,
                         -std::sin(half) * 10.0f, kGazeCosHalfAngle));
        // Длина пеленга НЕ входит в ответ (это угол, а не дальность): та же
        // сторона на 100 м и на 1 см отвечается одинаково.
        CHECK(looking_at(fwd, 100.0f, 0.0f, 0.0f, kGazeCosHalfAngle));
        CHECK(looking_at(fwd, 0.01f, 0.0f, 0.0f, kGazeCosHalfAngle));
        // Взгляда нет — не смотрит. Мутация: убрать отказ по `f2 < 1e-6` —
        // нулевой взгляд дал бы деление на ноль и «вижу всё» при `cosHalf <= 0`.
        CHECK(!looking_at(vec3{0.0f, 0.0f, 0.0f}, 1.0f, 0.0f, 0.0f,
                          kGazeCosHalfAngle));
        std::printf("[восприятие] конус на теле БЕЗ камеры: за спиной — "
                    "pairsNear %u / pairsCone %u, после поворота — %u / %u\n",
                    static_cast<unsigned>(back.sum.pairsNear),
                    static_cast<unsigned>(back.sum.pairsCone),
                    static_cast<unsigned>(front.sum.pairsNear),
                    static_cast<unsigned>(front.sum.pairsCone));
    }

    {
        const float blindCos = 2.0f;
        std::size_t seen = 0, probes = 0;
        for (int deg = 0; deg < 360; ++deg) {
            const float a = static_cast<float>(deg) * 3.14159265f / 180.0f;
            for (float r : {0.5f, 10.0f, 100.0f}) {
                ++probes;
                if (looking_at(vec3{1.0f, 0.0f, 0.0f}, std::cos(a) * r,
                               std::sin(a) * r, 0.0f, blindCos))
                    ++seen;
            }
        }
        CHECK(probes == 1080u);
        CHECK(seen == 0u);
        CHECK(looking_at(vec3{1.0f, 0.0f, 0.0f}, 0.0f, 0.0f, 0.0f, blindCos));

        // ...А ТЕПЕРЬ ПРОД: слепое тело слышит и заявляет СЛУХ.
        const float y = 240.125f;
        Stand st;
        const vec3 obsAt{30.1f, y, kStandZ};
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        const Entity foe = st.resident(Faction::Citizens,
                                       vec3{obsAt.x + 6.0f, y, kStandZ});
        (void)foe;
        // Взгляда НЕТ — тот самый случай, который проход считает слепотой.
        CHECK(st.reg.try_get<Look>(obs) == nullptr);
        const vec3 noiseAt{obsAt.x - 20.0f, y, kStandZ};
        CHECK(st.publish(noiseAt, loud_noise()) != 0u);

        const Watched w = st.window(grid, obs, 1);
        CHECK(w.visits == 1u);
        CHECK(w.sum.blind == 2u);          // оба тела без взгляда
        CHECK(w.sum.pairsNear == 0u);      // слепой НЕ ХОДИТ по парам вовсе
        CHECK(w.sum.rays == 0u);           // и не платит за луч
        CHECK(w.sum.sawFoe == 0u);
        CHECK(w.sen.visible == 0u);
        CHECK(w.sen.foe == entt::null);
        // ...зато СЛЫШИТ, и это второй канал того же прохода.
        CHECK(w.sum.heard == 2u);
        CHECK(w.sen.heardDb > kInvestigateDb);
        CHECK(w.claimed);
        CHECK(w.rank == SteerRank::Noise);
        CHECK(w.target.kind == TargetKind::Dir);
        CHECK(w.target.dir.x < 0.0f);      // НА ШУМ, то есть в −x
        CHECK(w.sum.claimNoise == 2u);
        CHECK(w.sum.claimSight == 0u);
    }

    {
        NoiseField f;
        const NoiseProfile p = rifle_noise();
        const vec3 src{10.0f, 10.0f, 2.0f};
        const vec3 ear{20.0f, 10.0f, 2.0f};
        CHECK(noise_publish(f, 0, src, p, kAnon) != 0u);
        noise_step(f, kFlightMs);
        CHECK(f.slot[0].id != 0u);
        const Noise* deafHeard =
            sound_loudest_heard(nullptr, grid, nullptr, f, 0, ear, 0.0f, kAnon);
        CHECK(deafHeard == nullptr);
        const Noise* negHeard =
            sound_loudest_heard(nullptr, grid, nullptr, f, 0, ear, -1.0f, kAnon);
        CHECK(negHeard == nullptr);
        const Noise* normalHeard =
            sound_loudest_heard(nullptr, grid, nullptr, f, 0, ear, 1.0f, kAnon);
        CHECK(normalHeard != nullptr);

    }

    {
        const float y = 80.125f;
        const int cy = cell_of_metres(y);
        Stand st;
        const vec3 obsAt{30.1f, y, kStandZ};
        const vec3 foeAt{42.1f, y, kStandZ};
        const vec3 noiseAt{10.1f, y, kStandZ};
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        const Entity foe = st.resident(Faction::Citizens, foeAt);
        st.aim(obs, vec3{1.0f, 0.0f, 0.0f});
        CHECK(st.publish(noiseAt, rifle_noise()) != 0u);
        // Предпосылки: наблюдатель идёт на шум, цель его слышит тише порога похода.
        const float mult = perceive_detail::sense_row(SenseClass::Monster).hearingMult;
        SoundEval heardAt{};
        CHECK(sound_loudest_heard(nullptr, grid, nullptr, st.noise, st.layer, obsAt,
                                  mult, kAnon, &heardAt) != nullptr);
        CHECK(heardAt.heardDb > kInvestigateDb);
        CHECK(heardAt.pathM > kInvestigateArriveRadius);
        SoundEval foeHeard{};
        sound_loudest_heard(nullptr, grid, nullptr, st.noise, st.layer, foeAt,
                            perceive_detail::sense_row(SenseClass::Resident).hearingMult,
                            kAnon, &foeHeard);
        CHECK(!(foeHeard.heardDb > kInvestigateDb));

        std::uint64_t t0 = 1;
        const Watched sight = st.window(grid, obs, t0);
        t0 += kPerceivePeriod;
        CHECK(sight.visits == 1u);
        CHECK(sight.sen.foe == foe);
        CHECK(sight.rank == SteerRank::Chase);
        CHECK(sight.target.dir.x > 0.0f);     // НА ВРАГА, а не на шум
        CHECK(sight.sum.claimSight == 1u);
        CHECK(sight.sum.claimNoise == 0u);
        // Увидевшее тело слух даже не СПРАШИВАЕТ: `heardDb` остаётся нулём, и
        // это наблюдаемая форма «услышанное уже не нужно».
        CHECK(sight.sen.heardDb == 0u);
        CHECK(sight.sum.heard == 1u);   // цель: выстрел ей тише порога похода

        stamp_panel(grid, 18, cy, kEyeCellZ, 0);
        const Watched sound = st.window(grid, obs, t0);
        wipe_cell(grid, 18, cy, kEyeCellZ);
        CHECK(sound.visits == 1u);
        CHECK(sound.sum.occluded == 1u);
        CHECK(sound.sen.foe == entt::null);
        CHECK(sound.rank == SteerRank::Noise);
        CHECK(sound.target.dir.x < 0.0f);     // НА ШУМ, то есть в −x
        CHECK(sound.sum.claimSight == 0u);
        CHECK(sound.sum.claimNoise == 1u);
        CHECK(sound.sen.heardDb > kInvestigateDb);
        CHECK(sight.rank > sound.rank);
        std::printf("[восприятие] арбитраж: вижу врага и слышу выстрел с "
                    "ДРУГОЙ стороны → заявка «%s» на +x; стена перед врагом → "
                    "«%s» на −x\n",
                    kSteerRankRows[static_cast<std::size_t>(sight.rank)].name,
                    kSteerRankRows[static_cast<std::size_t>(sound.rank)].name);
    }

    {
        const float y = 100.125f;
        Stand st;
        const vec3 obsAt{30.1f, y, kStandZ};
        const vec3 foeAt{42.1f, y, kStandZ};
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        const Entity foe = st.resident(Faction::Citizens, foeAt);
        st.aim(obs, vec3{1.0f, 0.0f, 0.0f});
        constexpr float kSentinel = 97.0f;

        std::uint64_t t0 = 1;
        st.reg.get<Velocity>(obs).v = vec3{kSentinel, kSentinel, 0.0f};
        const Watched seen = st.window(grid, obs, t0);
        t0 += kPerceivePeriod;
        CHECK(seen.visits == 1u);
        CHECK(seen.sen.foe == foe);                 // проход тело ПОСЕТИЛ...
        CHECK(seen.claimed);                        // ...и заявку подал...
        CHECK(st.reg.get<const Velocity>(obs).v.x == kSentinel);  // ...а скорость НЕ ТРОНУЛ
        CHECK(st.reg.get<const Velocity>(obs).v.y == kSentinel);

        // ...И ТЕПЕРЬ ЕДИНСТВЕННЫЙ ПИСАТЕЛЬ, в том же тике.
        const Watched led = st.window_led(grid, obs, t0);
        CHECK(led.visits == 1u);
        CHECK(led.claimed);
        const vec3 v = st.reg.get<const Velocity>(obs).v;
        CHECK(v.x != kSentinel);
        CHECK(v.y != kSentinel);
        const float sp = mob_speed_mps(MobKind::Zombie);
        CHECK(near_eq(v.x, sp));
        CHECK(near_eq(v.y, 0.0f));
        CHECK(v.z == 0.0f);                         // ось гравитации не его дело
        CHECK(led.guide.led == 1u);
        CHECK(led.guide.held == 0u);
        CHECK(led.guide.byRank[static_cast<std::size_t>(SteerRank::Chase)] == 1u);
        CHECK(led.guide.byRank[static_cast<std::size_t>(SteerRank::Noise)] == 0u);
        CHECK(led.guide.bogus == 0u);
        CHECK(led.guide.unresolved == 0u);
        CHECK(led.guide.foreign == 0u);
        std::printf("[восприятие] писатель один: после прохода восприятия "
                    "сентинель %.0f цел; после ведения v = (%.3f, %.3f) при "
                    "табличной %.3f м/с\n",
                    static_cast<double>(kSentinel), static_cast<double>(v.x),
                    static_cast<double>(v.y), static_cast<double>(sp));
    }

    {
        const float y = 120.125f;
        Stand st;
        const vec3 obsAt{30.1f, y, kStandZ};
        const vec3 nearBehind{26.1f, y, kStandZ};   // 4 м, но ЗА СПИНОЙ
        const vec3 farFront{42.1f, y, kStandZ};     // 12 м, в лицо
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        const Entity nearFoe = st.resident(Faction::Citizens, nearBehind);
        const Entity farFoe = st.resident(Faction::Citizens, farFront);
        st.aim(obs, vec3{1.0f, 0.0f, 0.0f});

        std::uint64_t t0 = 1;
        const Watched w = st.window(grid, obs, t0);
        t0 += kPerceivePeriod;
        CHECK(w.visits == 1u);
        CHECK(w.sum.pairsNear == 2u);        // оба прошли дистанцию и вражду
        CHECK(w.sum.pairsCone == 1u);        // в конусе только дальний
        CHECK(w.sen.visible == 1u);
        CHECK(w.sen.foe == farFoe);
        CHECK(w.sen.foe != nearFoe);
        CHECK(near_eq(w.sen.foeDist, farFront.x - obsAt.x));
        CHECK(w.sen.foeDist > 0.0f);

        // ДВА ВИДИМЫХ: счёт растёт, цель — БЛИЖАЙШИЙ ИЗ ВОСПРИНЯТЫХ. Третий
        // враг кладётся по диагонали (пеленг (6, 2, 0) внутри конуса 45°).
        const Entity diag = st.resident(Faction::Citizens,
                                        vec3{obsAt.x + 6.0f, y + 2.0f, kStandZ});
        const Watched two = st.window(grid, obs, t0);
        t0 += kPerceivePeriod;
        CHECK(two.sen.visible == 2u);        // дальний и диагональный
        CHECK(two.sen.foe == diag);          // он ближе: 6.3 м против 12 м
        CHECK(two.sen.foeDist < w.sen.foeDist);
        CHECK(near_eq(two.sen.foeDist, std::sqrt(6.0f * 6.0f + 2.0f * 2.0f)));

        st.reg.get<Transform>(farFoe).pos = vec3{obsAt.x + 100.0f, y, kStandZ};
        st.reg.get<Transform>(diag).pos = vec3{obsAt.x + 100.0f, y + 2.0f, kStandZ};
        const Watched gone = st.window(grid, obs, t0);
        CHECK(gone.visits == 1u);
        CHECK(gone.sen.visible == 0u);
        CHECK(gone.sen.foe == entt::null);
        CHECK(gone.sen.foeDist < 0.0f);
        CHECK(gone.sen.tick > two.sen.tick);
        // ...а дальность — именно ДАЛЬНОСТЬ СТРОКИ: 100 м мимо, 12 м внутри.
        CHECK(100.0f > perceive_detail::sense_row(SenseClass::Monster).sightM);
        std::printf("[восприятие] каналы: враг в %.0f м за спиной проигрывает "
                    "врагу в %.0f м в лицо; visible 1 → 2 → 0\n",
                    static_cast<double>(obsAt.x - nearBehind.x),
                    static_cast<double>(farFront.x - obsAt.x));
    }

    {
        const float y = 20.125f;
        Stand st;
        const vec3 obsAt{1.0f, y, kStandZ};
        const vec3 foeAt{kWorldExtent - 3.0f, y, kStandZ};   // 253 м, то есть −4 м
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        const Entity foe = st.resident(Faction::Citizens, foeAt);
        st.aim(obs, vec3{-1.0f, 0.0f, 0.0f});    // смотрит ЧЕРЕЗ шов
        // Независимый расчёт: 1 м от нуля + 3 м до периода = 4 м.
        const float want = 4.0f;
        CHECK(foeAt.x - obsAt.x > kWorldExtent * 0.5f);  // «наивно» — пол мира

        std::uint64_t t0 = 1;
        const Watched w = st.window_led(grid, obs, t0);
        t0 += kPerceivePeriod;
        CHECK(w.visits == 1u);
        CHECK(w.sen.visible == 1u);
        CHECK(w.sen.foe == foe);
        CHECK(near_eq(w.sen.foeDist, want, 1e-2f));
        CHECK(w.rank == SteerRank::Chase);
        CHECK(w.target.dir.x < 0.0f);            // К ШВУ, не через весь мир
        CHECK(st.reg.get<const Velocity>(obs).v.x < 0.0f);
        CHECK(near_eq(st.reg.get<const Velocity>(obs).v.x,
                      -mob_speed_mps(MobKind::Zombie)));
        CHECK(w.guide.led == 1u);
        CHECK(w.guide.unresolved == 0u);

        const int cyS = cell_of_metres(y);
        const int farCx = 64;                    // 128..130 м — середина ДЛИННОЙ дороги
        CHECK(static_cast<float>(farCx) * kCellSize > obsAt.x + want);
        CHECK(static_cast<float>(farCx) * kCellSize < foeAt.x - want);
        grid.fill_cell(farCx, cyS, kEyeCellZ, material_row("concrete"));
        const Watched blocked = st.window(grid, obs, t0);
        wipe_cell(grid, farCx, cyS, kEyeCellZ);
        CHECK(blocked.visits == 1u);
        CHECK(blocked.sum.occluded == 0u);       // стена ВОКРУГ МИРА не при чём
        CHECK(blocked.sen.visible == 1u);        // пара видна через шов
        std::printf("[восприятие] шов мира: %.0f м по разности координат, "
                    "%.2f м по тору, пеленг в −x; стена в 128 м (вне зазора) "
                    "эту пару НЕ гасит — луч идёт к ближайшему образу\n",
                    static_cast<double>(foeAt.x - obsAt.x),
                    static_cast<double>(w.sen.foeDist));
    }

    {
        const float y = 140.125f;
        Stand st;
        GravityField sideways;
        sideways.regime = GravityRegime::PosX;
        sideways.global = vec3{9.81f, 0.0f, 0.0f};
        st.gravity = &sideways;
        const GravityFrame gf = steer_frame_of(&sideways);
        CHECK(gf.axis == 0);
        CHECK(gf.pull);

        const vec3 obsAt{30.1f, y, kStandZ};
        const vec3 foeAt{30.1f, y + 8.0f, kStandZ + 6.0f};   // 10 м по диагонали y/z
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        const Entity foe = st.resident(Faction::Citizens, foeAt);
        st.aim(obs, vec3{0.0f, 0.8f, 0.6f});
        // Сентинель во ВСЕХ ТРЁХ осях: x — ось гравитации (её не смеет трогать
        // ни заявитель, ни писатель), y и z — плоскость ходьбы.
        st.reg.get<Velocity>(obs).v = vec3{0.125f, 3.0f, 4.0f};

        const Watched w = st.window_led(grid, obs, 1);
        CHECK(w.visits == 1u);
        CHECK(w.sen.foe == foe);
        CHECK(near_eq(w.sen.foeDist, 10.0f));
        CHECK(w.rank == SteerRank::Chase);
        // ЗАЯВКА ЛЕЖИТ В ПЛОСКОСТИ ХОДЬБЫ: компонента вдоль гравитации — ноль
        // ещё в ЦЕЛИ, а не только в записи.
        CHECK(w.target.kind == TargetKind::Dir);
        CHECK(w.target.dir.x == 0.0f);
        CHECK(w.target.dir.y > 0.0f);
        CHECK(w.target.dir.z > 0.0f);
        const vec3 v = st.reg.get<const Velocity>(obs).v;
        const float sp = mob_speed_mps(MobKind::Zombie);
        CHECK(v.x == 0.125f);                    // падение принадлежит физике
        CHECK(near_eq(v.y, sp * 0.8f));
        CHECK(near_eq(v.z, sp * 0.6f));
        CHECK(near_eq(std::sqrt(v.y * v.y + v.z * v.z), sp));
        CHECK(w.guide.led == 1u);
        CHECK(w.guide.foreign == 0u);
        std::printf("[восприятие] PosX: заявка (%.2f, %.2f, %.2f), "
                    "v = (%+.3f, %+.3f, %+.3f) — ось гравитации x цела, ведём "
                    "в плоскости y/z\n",
                    static_cast<double>(w.target.dir.x),
                    static_cast<double>(w.target.dir.y),
                    static_cast<double>(w.target.dir.z),
                    static_cast<double>(v.x), static_cast<double>(v.y),
                    static_cast<double>(v.z));
    }

    {
        Registry reg;
        const GravityFrame gf = steer_frame_of(nullptr);
        const LayerId layer = 0;

        NpcPool pool;
        pool.init();
        const NpcId standerId = pool.spawn();
        pool.height_mm(standerId) = 1750;
        pool.faction(standerId) = static_cast<std::uint16_t>(Faction::Citizens);
        const NpcId pid = pool.spawn();
        pool.height_mm(pid) = 1750;
        pool.faction(pid) = static_cast<std::uint16_t>(Faction::Citizens);

        // Проп: ни тождества, ни взгляда. Мутация: выдать взгляд всем телам —
        // обломки и снаряды «смотрят», и цена прохода растёт на всю геометрию.
        const Entity prop = reg.create();
        reg.emplace<Transform>(prop, Transform{vec3{200.0f, 200.0f, 2.0f}, layer});
        reg.emplace<Velocity>(prop, Velocity{vec3{5.0f, 0.0f, 0.0f}});

        // Тело на ЧУЖОМ слое — проход обязан его не видеть.
        const Entity other = reg.create();
        reg.emplace<Transform>(other, Transform{vec3{200.0f, 204.0f, 2.0f},
                                                static_cast<LayerId>(1)});
        reg.emplace<Velocity>(other, Velocity{vec3{5.0f, 0.0f, 0.0f}});
        reg.emplace<MobRef>(other, MobRef{static_cast<std::uint8_t>(MobKind::Zombie),
                                          1, 10, 10});

        const Entity walker = reg.create();
        reg.emplace<Transform>(walker, Transform{vec3{200.0f, 208.0f, 2.0f}, layer});
        reg.emplace<Velocity>(walker, Velocity{vec3{0.0f, -3.0f, 0.0f}});
        reg.emplace<MobRef>(walker, MobRef{static_cast<std::uint8_t>(MobKind::Zombie),
                                           1, 10, 10});

        const Entity stander = reg.create();
        reg.emplace<Transform>(stander, Transform{vec3{200.0f, 212.0f, 2.0f}, layer});
        reg.emplace<Velocity>(stander, Velocity{});
        reg.emplace<NpcRef>(stander, NpcRef{standerId});

        const Entity human = embody_as_player(reg, pool, pid, layer);
        CHECK(human != entt::null);
        reg.get<Transform>(human).pos = vec3{200.0f, 216.0f, 2.0f};
        reg.emplace_or_replace<Velocity>(human, Velocity{vec3{0.0f, -5.0f, 0.0f}});
        reg.get<Controller>(human).yaw = 0.0f;     // камера смотрит в +x
        reg.get<Controller>(human).pitch = 0.0f;

        const LookTick born = look_step(reg, layer, gf, 0);
        CHECK(born.bodies == 3u);                 // walker, stander, human
        CHECK(born.born == 3u);                   // чужой слой и проп не считаны
        CHECK(reg.try_get<Look>(prop) == nullptr);
        CHECK(reg.try_get<Look>(other) == nullptr);
        for (Entity e : {walker, stander, human}) {
            const Look* lk = reg.try_get<Look>(e);
            CHECK(lk != nullptr);
            if (lk != nullptr) CHECK(len3(lk->dir) > 0.5f);
        }
        // В ЭТОМ ЖЕ проходе ход и камера уже перебили румб рождения.
        CHECK(born.moved == 1u);                  // walker
        CHECK(born.held == 1u);                   // stander
        CHECK(born.human == 1u);                  // носитель камеры

        const vec3 wd = reg.get<const Look>(walker).dir;
        CHECK(near_eq(wd.x, 0.0f));
        CHECK(near_eq(wd.y, -1.0f));
        CHECK(near_eq(wd.z, 0.0f));
        CHECK(near_eq(len3(wd), 1.0f));

        const vec3 kept{0.6f, 0.8f, 0.0f};
        reg.get<Look>(stander).dir = kept;
        const LookTick again = look_step(reg, layer, gf, 0);
        CHECK(again.born == 0u);
        CHECK(again.held == 1u);
        CHECK(reg.get<const Look>(stander).dir.x == kept.x);
        CHECK(reg.get<const Look>(stander).dir.y == kept.y);
        CHECK(len3(reg.get<const Look>(stander).dir) > 0.5f);
        const float thresh = kWalkSpeedMps * kLookMovingFrac;
        reg.get<Velocity>(stander).v = vec3{thresh * 0.5f, 0.0f, 0.0f};
        look_step(reg, layer, gf, 0);
        CHECK(reg.get<const Look>(stander).dir.x == kept.x);
        reg.get<Velocity>(stander).v = vec3{thresh * 2.0f, 0.0f, 0.0f};
        look_step(reg, layer, gf, 0);
        CHECK(near_eq(reg.get<const Look>(stander).dir.x, 1.0f));

        // --- D. КАМЕРА СТАРШЕ ХОДА -----------------------------------------
        // Тело едет в −y, камера глядит в +x: взгляд обязан быть камерным.
        const vec3 hd = reg.get<const Look>(human).dir;
        const vec3 cam = camera_forward(reg.get<const Controller>(human).yaw,
                                        reg.get<const Controller>(human).pitch, gf);
        CHECK(near_eq(hd.x, cam.x));
        CHECK(near_eq(hd.y, cam.y));
        CHECK(near_eq(hd.z, cam.z));
        CHECK(near_eq(hd.x, 1.0f));
        CHECK(near_eq(hd.y, 0.0f));          // НЕ −1: ход не победил камеру
        reg.get<Controller>(human).yaw = 1.5707963f;    // +y
        look_step(reg, layer, gf, 0);
        CHECK(near_eq(reg.get<const Look>(human).dir.y, 1.0f));
        CHECK(near_eq(reg.get<const Look>(human).dir.x, 0.0f));

        std::size_t sameAsFirst = 0;
        const vec3 first = look_birth_dir(gf, 0u);
        for (std::uint32_t seed = 0; seed < 64u; ++seed) {
            const vec3 d = look_birth_dir(gf, seed);
            CHECK(near_eq(len3(d), 1.0f));
            CHECK(d.z == 0.0f);              // в плоскости ходьбы NegZ
            if (near_eq(d.x, first.x) && near_eq(d.y, first.y)) ++sameAsFirst;
        }
        CHECK(sameAsFirst < 8u);
        std::printf("[восприятие] взгляд: тел %u, рождено %u, по ходу %u, "
                    "держат %u, из камеры %u; из 64 румбов рождения совпали с "
                    "первым %zu\n",
                    static_cast<unsigned>(born.bodies),
                    static_cast<unsigned>(born.born),
                    static_cast<unsigned>(born.moved),
                    static_cast<unsigned>(born.held),
                    static_cast<unsigned>(born.human), sameAsFirst);

        GravityField side;
        side.regime = GravityRegime::PosX;
        side.global = vec3{9.81f, 0.0f, 0.0f};
        const GravityFrame sgf = steer_frame_of(&side);
        const vec3 atAngleZero = steer_tangent(sgf, 1.0f, 0.0f, 0.0f);
        CHECK(len3(atAngleZero) == 0.0f);
        CHECK(!looking_at(atAngleZero, 0.0f, 1.0f, 0.0f, kGazeCosHalfAngle));
        float minLen = 2.0f;
        std::size_t inZ = 0, blindSeeds = 0;
        for (std::uint32_t seed = 0; seed < 256u; ++seed) {
            const vec3 d = look_birth_dir(sgf, seed);
            const float l = len3(d);
            if (l < minLen) minLen = l;
            if (d.z != 0.0f) ++inZ;
            if (l < 1e-3f) ++blindSeeds;
        }
        CHECK(inZ > 200u);
        CHECK(minLen > 0.99f);
        CHECK(blindSeeds == 0u);
        std::printf("[восприятие] румб рождения под PosX: z занята у %zu из "
                    "256, min|dir| = %.4f, слепых тождеств %zu из 256\n",
                    inZ, static_cast<double>(minLen), blindSeeds);
    }

    {
        const float y = 88.125f;
        Stand st;
        const vec3 obsAt{30.1f, y, kStandZ};
        const vec3 foeAt{42.1f, y, kStandZ};
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        const Entity foe = st.resident(Faction::Citizens, foeAt);
        st.aim(obs, vec3{1.0f, 0.0f, 0.0f});

        std::uint64_t t0 = 1;
        const Watched alive = st.window(grid, obs, t0);
        t0 += kPerceivePeriod;
        CHECK(alive.sen.foe == foe);              // контроль: живого видит

        st.reg.emplace<Dead>(foe, Dead{});
        const Watched dead = st.window(grid, obs, t0);
        t0 += kPerceivePeriod;
        CHECK(dead.visits == 1u);                 // наблюдатель посещён...
        CHECK(dead.sum.pairsNear == 0u);          // ...а пары нет вовсе
        CHECK(dead.sum.rays == 0u);
        CHECK(dead.sen.visible == 0u);
        CHECK(dead.sen.foe == entt::null);
        CHECK(dead.sum.bodies == 1u);             // труп не посещён и сам

        st.reg.remove<Dead>(foe);
        st.reg.emplace<Corpse>(foe);
        const Watched corpse = st.window(grid, obs, t0);
        t0 += kPerceivePeriod;
        CHECK(corpse.sum.pairsNear == 0u);
        CHECK(corpse.sen.foe == entt::null);
        CHECK(corpse.sum.claimSight == 0u);
        CHECK(corpse.sum.bodies == 1u);

        st.reg.emplace<Dead>(obs, Dead{});
        const Watched both = st.window(grid, obs, t0);
        CHECK(both.visits == 0u);                 // мёртвый не воспринимает
        CHECK(both.sum.bodies == 0u);
        CHECK(both.sum.claimSight == 0u);
        CHECK(both.sum.claimNoise == 0u);
    }

    {
        const float y = 160.125f;
        Stand st;
        const vec3 manAt{30.1f, y, kStandZ};
        const vec3 mobAt{42.1f, y, kStandZ};
        const NpcId pid = st.pool.spawn();
        st.pool.hp(pid) = 100;
        st.pool.rpg(pid) = RpgStats{};
        st.pool.height_mm(pid) = 1750;
        st.pool.faction(pid) = static_cast<std::uint16_t>(Faction::Citizens);
        const Entity man = embody_as_player(st.reg, st.pool, pid, st.layer);
        CHECK(man != entt::null);
        st.reg.get<Transform>(man).pos = manAt;
        st.reg.get<Controller>(man).yaw = 0.0f;              // глядит в +x
        const Entity mob = st.mob(MobKind::Zombie, mobAt);
        look_step(st.reg, st.layer, steer_frame_of(nullptr), 0);
        CHECK(near_eq(st.reg.get<const Look>(man).dir.x, 1.0f));
        // ...а мобу взгляд ОТВОДИТСЯ рукой: проход выдал румб рождения и ему
        // тоже, а его заявка смазала бы атрибуцию счётчиков.
        st.aim(mob, vec3{1.0f, 0.0f, 0.0f});
        CHECK(mob_hostile_to(st.pool, pid));

        const Watched w = st.window_led(grid, man, 1);
        CHECK(w.visits == 1u);
        CHECK(w.sum.bodies == 2u);
        CHECK(w.sum.pairsNear == 2u);             // вражда взаимна...
        CHECK(w.sum.pairsCone == 1u);             // ...а в конусе только у человека
        CHECK(w.sen.visible == 1u);               // ВОСПРИНЯЛ...
        CHECK(w.sen.foe == mob);
        CHECK(near_eq(w.sen.foeDist, mobAt.x - manAt.x));
        CHECK(w.sum.sawFoe == 1u);
        CHECK(!w.claimed);                        // ...а заявки НЕ ПОЛУЧИЛ
        CHECK(w.sum.claimSight == 0u);
        CHECK(w.sum.claimNoise == 0u);
        CHECK(w.guide.led == 0u);
        CHECK(w.guide.foreign == 0u);             // заявки нет — и жалобы нет
        CHECK(w.guide.byRank[static_cast<std::size_t>(SteerRank::Chase)] == 0u);
    }

    {
        const float y = 180.125f;
        Stand st;
        constexpr int kHerd = 32;
        static_assert(kHerd >= 4 * static_cast<int>(kPerceivePeriod),
                      "вчетверо больше, чем слотов — чтобы пустой слот был "
                      "неожиданностью, а не нормой");
        std::vector<Entity> herd;
        for (int i = 0; i < kHerd; ++i)
            herd.push_back(st.mob(MobKind::Zombie,
                                  vec3{60.0f + 0.5f * static_cast<float>(i), y,
                                       kStandZ}));
        // Взгляд всем — ПРОХОДОМ, а не рукой: иначе этот блок стал бы ещё
        // одним блоком слепоты.
        const LookTick lt = look_step(st.reg, st.layer, steer_frame_of(nullptr), 0);
        CHECK(lt.bodies == static_cast<std::uint32_t>(kHerd));
        CHECK(lt.born == static_cast<std::uint32_t>(kHerd));
        // Один громкий шум: слышат ВСЕ (иначе «не посещён» слилось бы с «не
        // услышал»), и ни одно тело не стоит внутри радиуса прибытия.
        CHECK(st.publish(vec3{40.0f, y, kStandZ}, loud_noise()) != 0u);
        for (int i = 0; i < kHerd; ++i) {
            CHECK(st.reg.try_get<Senses>(herd[static_cast<std::size_t>(i)]) ==
                  nullptr);
            CHECK(st.reg.try_get<Steer>(herd[static_cast<std::size_t>(i)]) ==
                  nullptr);
        }

        std::vector<int> visits(kHerd, 0);
        std::size_t occupied = 0;
        PerceiveTick sum{};
        for (std::uint64_t t = 1; t <= kPerceivePeriod; ++t) {
            const PerceiveTick pt = perceive_step(st.reg, grid, st.noise, st.pool,
                                                  foe_masks(st.rel), st.layer, t, nullptr);
            tick_add(sum, pt);
            std::size_t here = 0;
            for (int i = 0; i < kHerd; ++i) {
                const Senses* s =
                    st.reg.try_get<Senses>(herd[static_cast<std::size_t>(i)]);
                if (s != nullptr && s->tick == static_cast<std::uint32_t>(t)) {
                    ++visits[static_cast<std::size_t>(i)];
                    ++here;
                }
            }
            // Счётчик прохода и наблюдение по телам обязаны сойтись — иначе
            // штамп лжёт и всё выше мерит не то.
            CHECK(here == static_cast<std::size_t>(pt.bodies));
            if (here != 0) ++occupied;
        }
        for (int i = 0; i < kHerd; ++i)
            CHECK(visits[static_cast<std::size_t>(i)] == 1);
        CHECK(sum.bodies == static_cast<std::uint32_t>(kHerd));
        CHECK(occupied > 1u);                    // стаггер РАЗНОСИТ толпу
        CHECK(occupied <= static_cast<std::size_t>(kPerceivePeriod));
        CHECK(sum.blind == 0u);                  // взгляд есть у всех
        CHECK(sum.pairsNear == 0u);              // моб мобу не враг
        CHECK(sum.heard == static_cast<std::uint32_t>(kHerd));
        CHECK(sum.claimNoise == static_cast<std::uint32_t>(kHerd));
        std::size_t withSenses = 0, withSteer = 0;
        for (int i = 0; i < kHerd; ++i) {
            if (st.reg.try_get<Senses>(herd[static_cast<std::size_t>(i)]) !=
                nullptr)
                ++withSenses;
            if (st.reg.try_get<Steer>(herd[static_cast<std::size_t>(i)]) !=
                nullptr)
                ++withSteer;
        }
        CHECK(withSenses == static_cast<std::size_t>(kHerd));
        CHECK(withSteer == static_cast<std::size_t>(kHerd));
        std::printf("[восприятие] стаггер: %d тел, занятых слотов %zu из %u, "
                    "каждое посещено ровно раз; пулы Senses/Steer родились "
                    "ВНУТРИ живого вида\n",
                    kHerd, occupied, static_cast<unsigned>(kPerceivePeriod));
    }

    {
        const float y = 200.125f;
        Stand st;
        const vec3 obsAt{30.1f, y, kStandZ};
        const Entity obs = st.mob(MobKind::Borshchevik, obsAt);
        const Entity foe = st.resident(Faction::Citizens,
                                       vec3{obsAt.x + 5.0f, y, kStandZ});
        st.aim(obs, vec3{1.0f, 0.0f, 0.0f});
        CHECK(has_flag(mob_def(MobKind::Borshchevik).aiFlags, AiFlag::Immobile));
        // Предпосылка: 5 м внутри дальности строки, иначе блок прошёл бы «потому что не увидел».
        CHECK(perceive_detail::sense_row(SenseClass::Monster).sightM > 5.0f);
        constexpr float kSentinel = 97.0f;
        st.reg.get<Velocity>(obs).v = vec3{kSentinel, -kSentinel, 0.0f};

        const Watched w = st.window_led(grid, obs, 1);
        CHECK(w.visits == 1u);
        CHECK(w.sen.visible == 1u);              // УВИДЕЛ...
        CHECK(w.sen.foe == foe);
        CHECK(w.sum.sawFoe == 1u);
        CHECK(!w.claimed);                       // ...и заявки не подал
        CHECK(w.sum.claimSight == 0u);
        CHECK(w.guide.led == 0u);
        CHECK(st.reg.get<const Velocity>(obs).v.x == kSentinel);
        CHECK(st.reg.get<const Velocity>(obs).v.y == -kSentinel);
    }

    {
        const float y = 228.125f;
        Stand st;
        constexpr int kInert = 1000;  // пропы: позиция есть, тождества нет
        for (int i = 0; i < kInert; ++i) {
            const Entity p = st.reg.create();
            st.reg.emplace<Transform>(
                p, Transform{vec3{30.1f + 0.01f * static_cast<float>(i), y,
                                  kStandZ},
                             st.layer});
            // Половине — ещё и скорость: обломок и снаряд её носят, и
            // тождеством она от этого не становится.
            if ((i & 1) != 0) st.reg.emplace<Velocity>(p, Velocity{});
        }
        const vec3 obsAt{30.1f, y, kStandZ};
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        const Entity foe = st.resident(Faction::Citizens,
                                       vec3{obsAt.x + 5.0f, y, kStandZ});
        st.aim(obs, vec3{1.0f, 0.0f, 0.0f});
        st.aim(foe, vec3{-1.0f, 0.0f, 0.0f});

        const Watched w = st.window(grid, obs, 1);
        CHECK(w.visits == 1u);
        CHECK(w.sum.bodies == 2u);               // тел ДВА, а не 1002
        CHECK(w.sum.blind == 0u);
        // Каждое из двух зрячих тел перебрало ОДНОГО кандидата — другое тело.
        CHECK(w.sum.scanned == 2u);
        CHECK(w.sen.foe == foe);                 // и пара при этом НАЙДЕНА
        std::printf("[восприятие] цена: %d сущностей без тождества рядом с "
                    "двумя телами — перебрано кандидатов %u (закон: 2)\n",
                    kInert, static_cast<unsigned>(w.sum.scanned));
    }

    {
        const float y = 232.125f;
        Stand st;
        const vec3 obsAt{30.0f, y, kStandZ};
        const Entity foeMob =
            st.mob(MobKind::Zombie, vec3{obsAt.x + 5.0f, y + 1.0f, kStandZ});
        const Entity foeRes = st.resident(
            Faction::Wild, vec3{obsAt.x + 5.0f, y - 1.0f, kStandZ});
        const Entity obs = st.resident(Faction::Citizens, obsAt);
        st.aim(obs, vec3{1.0f, 0.0f, 0.0f});
        CHECK(foeMob < foeRes);                  // предпосылка сцены
        CHECK(wrap_dist2(obsAt, st.reg.get<const Transform>(foeMob).pos,
                         kWorldExtent) ==
              wrap_dist2(obsAt, st.reg.get<const Transform>(foeRes).pos,
                         kWorldExtent));
        const Watched w = st.window(grid, obs, 1);
        CHECK(w.visits == 1u);
        CHECK(w.sen.visible == 2u);              // оба врага восприняты
        CHECK(w.sen.foe == foeMob);              // ...и выбран МЕНЬШИЙ id
    }
    {
        const float y = 236.125f;
        Stand st;
        const vec3 obsAt{30.0f, y, kStandZ};
        // Сцена (б): два врага-жителя; меньший id обходится ПОСЛЕДНИМ.
        const Entity foeA = st.resident(
            Faction::Citizens, vec3{obsAt.x + 5.0f, y + 1.0f, kStandZ});
        const Entity foeB = st.resident(
            Faction::Citizens, vec3{obsAt.x + 5.0f, y - 1.0f, kStandZ});
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        st.aim(obs, vec3{1.0f, 0.0f, 0.0f});
        CHECK(foeA < foeB);                      // предпосылка сцены
        const Watched w = st.window(grid, obs, 1);
        CHECK(w.visits == 1u);
        CHECK(w.sen.visible == 2u);
        CHECK(w.sen.foe == foeA);                // МЕНЬШИЙ id, а не первый в обходе
    }

    {
        // Карманы: пустая клетка — один, твёрдая — ноль, стена по центру —
        // два, крест из двух стен — четыре.
        SubMask m;
        CHECK(cell_air_pockets(m) == 1);
        m.set_all();
        CHECK(cell_air_pockets(m) == 0);
        m.clear_all();
        for (int a = 0; a < kSubDim; ++a)
            for (int b = 0; b < kSubDim; ++b)
                for (int s = 3; s <= 4; ++s) m.set(sub_bit(s, a, b));
        CHECK(cell_air_pockets(m) == 2);
        for (int a = 0; a < kSubDim; ++a)
            for (int b = 0; b < kSubDim; ++b)
                for (int s = 3; s <= 4; ++s) m.set(sub_bit(a, s, b));
        CHECK(cell_air_pockets(m) == 4);
        // Связность — по ГРАНЯМ: два пустых атома, сошедшиеся ребром, суть два
        // кармана; сошедшиеся гранью — один.
        m.set_all();
        m.clear(sub_bit(0, 0, 0));
        m.clear(sub_bit(1, 1, 0));
        CHECK(cell_air_pockets(m) == 2);
        m.clear(sub_bit(1, 0, 0));
        CHECK(cell_air_pockets(m) == 1);
        // Шов слова маски: x = 7 и x = 0 СОСЕДНЕЙ строки y лежат в слове
        // рядом, но в мире не соседи — заливка не имеет права их склеить.
        m.set_all();
        m.clear(sub_bit(7, 0, 0));
        m.clear(sub_bit(0, 1, 0));
        CHECK(cell_air_pockets(m) == 2);
    }
    {
        const float y = 248.125f;
        Stand st;
        // Наблюдатель у самого шва и ИДЁТ к нему (взгляд прибора — из хода);
        // обе цели — по ту сторону шва, в 2 и 4 м по тору.
        const vec3 obsAt{1.0f, y, kStandZ};
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        st.reg.get<Velocity>(obs).v = vec3{-kWalkSpeedMps, 0.0f, 0.0f};
        st.resident(Faction::Citizens, vec3{255.0f, y, kStandZ});
        st.resident(Faction::Citizens, vec3{253.0f, y + 0.5f, kStandZ});
        // Стена ПОСРЕДИ МИРА на том же ряду: её видит только марш, пошедший
        // к сырой координате цели (254 м вместо 2).
        const int wallCx = kMacroDim / 2;
        const int rowCy = cell_of_metres(y);
        stamp_panel(grid, wallCx, rowCy, kEyeCellZ, 0);
        // Второй монстр — далеко от всех и в клетке, которую стена делит
        // пополам: его глаз обязан быть сосчитан как глаз в расщеплённой клетке.
        const int splitCx = 50;
        const Entity loner =
            st.mob(MobKind::Zombie,
                   vec3{static_cast<float>(splitCx) * kCellSize + 0.1f, y,
                        kStandZ});
        (void)loner;
        stamp_panel(grid, splitCx, rowCy, kEyeCellZ, 3);
        stamp_panel(grid, splitCx, rowCy, kEyeCellZ, 4);

        SightProbe p;
        sight_probe_pass(st.reg, grid, st.noise, st.layer,
                         steer_frame_of(nullptr), p, nullptr, nullptr);
        const std::size_t mon = static_cast<std::size_t>(SightWho::Monster);
        CHECK(p.observers[mon] == 2u);
        CHECK(p.seen[mon] == 2u);       // обе цели в радиусе — ЧЕРЕЗ ШОВ
        CHECK(p.inCone[mon] == 2u);     // и обе ВПЕРЕДИ, а не за спиной
        CHECK(p.clear[mon] == 2u);      // луч идёт к ближайшему образу
        CHECK(p.thruWall[mon] == 0u);   // стена в 127 м пару не гасит
        CHECK(p.coneClear[mon] == 2u);
        CHECK(p.eyesSplit[mon] == 1u);  // одиночка в расщеплённой клетке
        CHECK(p.pairsSplit == 0u);      // ...и ни в одной паре не участвует
        wipe_cell(grid, wallCx, rowCy, kEyeCellZ);
        wipe_cell(grid, splitCx, rowCy, kEyeCellZ);
    }
    {
        const float y = 252.125f;
        Stand st;
        const GravityFrame gf0 = steer_frame_of(nullptr);
        const vec3 half{0.4f, 0.4f, kStandHalfH};
        const vec3 obsAt{30.1f, y, kStandZ};
        const vec3 foeAt{40.1f, y, kStandZ + 3.0f};   // на 3 м выше — вертикаль
        const Entity obs = st.mob(MobKind::Zombie, obsAt);
        const Entity foe = st.resident(Faction::Citizens, foeAt);
        const vec3 obsEye = body_eye(obsAt, half, gf0);
        const vec3 foeEye = body_eye(foeAt, half, gf0);
        st.aim(obs, foeEye - obsEye);                 // враг в конусе
        const Watched w = st.window(grid, obs, 4000);
        CHECK(w.visits == 1u && w.sen.foe == foe);
        const Aim* aim = st.reg.try_get<Aim>(obs);
        CHECK(aim != nullptr && aim->tick == static_cast<std::uint32_t>(w.at));
        CHECK(aim != nullptr && length(aim->point - foeEye) < 1e-3f);
        CHECK(w.sum.claimAim >= 1u);

        st.reg.get<Velocity>(obs).v = vec3{0.0f, kWalkSpeedMps, 0.0f}; // идёт вбок
        const LookTick lt = look_step(st.reg, st.layer, gf0, w.at);
        CHECK(lt.aimed == 1u);
        const vec3 want = normalize(foeEye - obsEye);
        CHECK(length(st.reg.get<Look>(obs).dir - want) < 1e-4f);
        CHECK(st.reg.get<Look>(obs).dir.z > 0.2f);    // вертикаль, не только ход
        // Заявка гаснет сама: через период восприятия — снова по ходу.
        const LookTick late =
            look_step(st.reg, st.layer, gf0, w.at + kAimFreshTicks);
        CHECK(late.aimed == 0u);
        CHECK(std::fabs(st.reg.get<Look>(obs).dir.z) < 1e-4f);
        CHECK(st.reg.get<Look>(obs).dir.y > 0.99f);
    }

    {
        for (std::size_t i = 0; i < kDetectionProfileCount; ++i) {
            const auto pid = static_cast<DetectionProfileId>(i);
            const DetectionProfileDef& d = detection_profile(pid);
            CHECK(detection_profile_from_id(detection_profile_id(pid)) == pid);
            CHECK(std::isfinite(d.visionRangeLitM) && d.visionRangeLitM >= 0.0f);
            CHECK(std::isfinite(d.visionRangeDarkM) && d.visionRangeDarkM >= 0.0f);
            CHECK(std::isfinite(d.fovCos));
            CHECK(std::isfinite(d.hearingMult) && d.hearingMult >= 0.0f);
            CHECK(std::isfinite(d.suspicionRiseS) && d.suspicionRiseS > 0.0f);
            CHECK(std::isfinite(d.alertRiseS) && d.alertRiseS > 0.0f);
            CHECK(std::isfinite(d.searchTimeS) && d.searchTimeS > 0.0f);
            CHECK(std::isfinite(d.coolDownS) && d.coolDownS > 0.0f);
            CHECK(std::isfinite(d.crouchStealthMult) && d.crouchStealthMult > 0.0f);
            CHECK(std::isfinite(d.flashlightBeaconMult) && d.flashlightBeaconMult >= 1.0f);
            CHECK(std::isfinite(d.packAlertRadiusM) && d.packAlertRadiusM >= 0.0f);
        }
        CHECK(detection_profile_from_id("no_such_profile") == DetectionProfileId::Count);
        const DetectionProfileDef& shadow =
            detection_profile(DetectionProfileId::ShadowAmbusher);
        CHECK(stealth_effective_sight_m(shadow, 0.0f, false, false) >
              stealth_effective_sight_m(shadow, 1.0f, false, false));
        const float nanVal = std::numeric_limits<float>::quiet_NaN();
        const float safeSight = stealth_effective_sight_m(shadow, nanVal, false, false);
        CHECK(std::isfinite(safeSight) && safeSight >= 0.0f);
    }

    {
        const float y = 172.125f;
        const int cy = cell_of_metres(y);
        Stand st;
        LightVisBake darkVis;
        LampTable lamps;

        const vec3 guardAt{30.1f, y, kStandZ};
        const vec3 allyAt{30.1f, y + 8.0f, kStandZ};
        const vec3 farAllyAt{30.1f, y + 32.0f, kStandZ};
        const vec3 targetAt{36.1f, y, kStandZ};

        const Entity guard = st.resident(Faction::Liquidators, guardAt);
        const NpcId guardId = st.reg.get<const NpcRef>(guard).id;
        st.pool.brain(guardId) = kModuleLiquidators;
        st.aim(guard, vec3{1.0f, 0.0f, 0.0f});
        CHECK(detection_profile_for(st.reg, st.pool, guard) ==
              DetectionProfileId::LiquidatorPatrol);

        const Entity ally = st.resident(Faction::Liquidators, allyAt);
        const NpcId allyId = st.reg.get<const NpcRef>(ally).id;
        st.pool.brain(allyId) = kModuleLiquidators;
        st.aim(ally, vec3{0.0f, 1.0f, 0.0f});

        const Entity farAlly = st.resident(Faction::Liquidators, farAllyAt);
        const NpcId farAllyId = st.reg.get<const NpcRef>(farAlly).id;
        st.pool.brain(farAllyId) = kModuleLiquidators;
        st.aim(farAlly, vec3{0.0f, 1.0f, 0.0f});

        const NpcId pid = st.pool.spawn();
        st.pool.hp(pid) = 100;
        st.pool.rpg(pid) = RpgStats{};
        st.pool.height_mm(pid) = 1750;
        st.pool.faction(pid) = static_cast<std::uint16_t>(Faction::Wild);
        const Entity player = embody_as_player(st.reg, st.pool, pid, st.layer);
        st.reg.get<Transform>(player).pos = targetAt;
        st.reg.get<Controller>(player).crouch = true;

        std::uint64_t t = 1;
        auto step_stealth = [&](std::uint64_t periods) {
            for (std::uint64_t p = 0; p < periods; ++p) {
                for (std::uint64_t k = 0; k < kPerceivePeriod; ++k, ++t) {
                    (void)perceive_step(st.reg, grid, st.noise, st.pool,
                                        foe_masks(st.rel), st.layer, t,
                                        st.gravity, &st.zn, nullptr, nullptr,
                                        &darkVis, &lamps);
                }
            }
        };

        step_stealth(16);
        const Senses* gsen = st.reg.try_get<const Senses>(guard);
        CHECK(gsen != nullptr);
        CHECK(gsen != nullptr && gsen->alertState == AlertState::Unaware);
        CHECK(gsen != nullptr && gsen->suspicion == 0.0f);
        CHECK(gsen != nullptr && gsen->foe == entt::null);
        const StealthHudState hudDark = highest_threat_stealth_state(
            st.reg, st.pool, foe_masks(st.rel), player, st.layer);
        CHECK(hudDark.highest == AlertState::Unaware);
        CHECK(!hudDark.visibleInHud());

        st.reg.get<Transform>(player).pos = vec3{guardAt.x + 1.5f, y, kStandZ};
        step_stealth(2);
        gsen = st.reg.try_get<const Senses>(guard);
        CHECK(gsen != nullptr && gsen->foe == player);
        CHECK(gsen != nullptr && gsen->suspicion > 0.0f);

        st.reg.get<Senses>(guard) = Senses{};
        st.reg.get<Senses>(ally) = Senses{};
        st.reg.get<Transform>(player).pos = targetAt;
        HandLamp flashlight;
        flashlight.pos = targetAt;
        flashlight.dir = vec3{-1.0f, 0.0f, 0.0f};
        flashlight.color = vec3{1.0f, 0.96f, 0.88f};
        flashlight.radiusM = 14.0f;
        flashlight.level = 1.6f;
        flashlight.cosOuter = kLampOmni;
        lamps.hands.push_back(flashlight);

        step_stealth(1);
        gsen = st.reg.try_get<const Senses>(guard);
        CHECK(gsen != nullptr && gsen->foe == player);
        CHECK(gsen != nullptr && gsen->alertState == AlertState::Suspicious);
        CHECK(gsen != nullptr && gsen->suspicion > 0.0f && gsen->suspicion < 1.0f);
        const StealthHudState hudSusp = highest_threat_stealth_state(
            st.reg, st.pool, foe_masks(st.rel), player, st.layer);
        CHECK(hudSusp.highest == AlertState::Suspicious);
        CHECK(hudSusp.visibleInHud());
        CHECK(hudSusp.suspiciousCount >= 1u);

        step_stealth(40);
        gsen = st.reg.try_get<const Senses>(guard);
        CHECK(gsen != nullptr && gsen->alertState == AlertState::Alerted);
        CHECK(gsen != nullptr && near_eq(gsen->suspicion, 1.0f));
        const StealthHudState hudAlert = highest_threat_stealth_state(
            st.reg, st.pool, foe_masks(st.rel), player, st.layer);
        CHECK(hudAlert.highest == AlertState::Alerted);
        CHECK(hudAlert.alertedCount >= 1u);

        const Senses* asen = st.reg.try_get<const Senses>(ally);
        CHECK(asen != nullptr && asen->alertState != AlertState::Unaware);
        CHECK(asen != nullptr && asen->suspicion >= 0.65f);
        CHECK(asen != nullptr && asen->foe == entt::null);
        const Senses* fsen = st.reg.try_get<const Senses>(farAlly);
        CHECK(fsen != nullptr && fsen->alertState == AlertState::Unaware);
        CHECK(fsen != nullptr && fsen->suspicion == 0.0f);

        const vec3 movedBehindWall{44.1f, y, kStandZ};
        const int wallCx = cell_of_metres(33.0f);
        stamp_panel(grid, wallCx, cy, kEyeCellZ, 0);
        st.reg.get<Transform>(player).pos = movedBehindWall;
        lamps.hands.clear();

        step_stealth(1);
        gsen = st.reg.try_get<const Senses>(guard);
        CHECK(gsen != nullptr && gsen->foe == entt::null);
        CHECK(gsen != nullptr && gsen->alertState == AlertState::Searching);
        CHECK(gsen != nullptr && length(gsen->lastKnownPos - targetAt) < 1e-2f);
        CHECK(gsen != nullptr && length(gsen->lastKnownPos - movedBehindWall) > 4.0f);
        CHECK(gsen != nullptr && gsen->memoryTimer > 0.0f);
        const StealthHudState hudSearch = highest_threat_stealth_state(
            st.reg, st.pool, foe_masks(st.rel), player, st.layer);
        CHECK(hudSearch.highest == AlertState::Searching);

        step_stealth(450);
        gsen = st.reg.try_get<const Senses>(guard);
        CHECK(gsen != nullptr && gsen->alertState == AlertState::Unaware);
        CHECK(gsen != nullptr && gsen->suspicion == 0.0f);
        CHECK(gsen != nullptr && gsen->memoryTimer == 0.0f);
        const StealthHudState hudCool = highest_threat_stealth_state(
            st.reg, st.pool, foe_masks(st.rel), player, st.layer);
        CHECK(hudCool.highest == AlertState::Unaware);
        CHECK(!hudCool.visibleInHud());
        wipe_cell(grid, wallCx, cy, kEyeCellZ);

        std::printf("[стелс] тень+присед -> Unaware, 1.5м -> контакт, фонарь -> "
                    "Suspicious -> Alerted (+стая), стена -> Searching(LKP) -> Unaware\n");
    }

    {
        const float y = 192.125f;
        Stand st;
        const vec3 mobAt{30.1f, y, kStandZ};
        const vec3 decoyAt{38.1f, y + 4.0f, kStandZ};
        const Entity mob = st.mob(MobKind::Tvar, mobAt);
        st.aim(mob, vec3{-1.0f, 0.0f, 0.0f});

        const NoiseProfile canProf = sound_noise(SoundRow::CanClatter);
        CHECK(noise_publish(st.noise, st.layer, decoyAt, canProf, kAnon) != 0u);
        CHECK(st.noise.slot[0].source == static_cast<std::uint8_t>(NoiseSource::Decoy));
        noise_step(st.noise, kFlightMs);

        const Watched w = st.window(grid, mob, 1);
        CHECK(w.visits == 1u);
        CHECK(w.sen.alertState == AlertState::Searching);
        CHECK(w.sen.suspicion >= 0.55f);
        CHECK(length(w.sen.investigatePos - decoyAt) < 0.5f);
        CHECK(w.sen.foe == entt::null);
        CHECK(w.claimed && w.rank == SteerRank::Noise);
        CHECK(w.target.dir.x > 0.0f && w.target.dir.y > 0.0f);
        std::printf("[стелс] приманка noise_can (Decoy): alertState=Searching, "
                    "suspicion=%.2f, investigate=(%.1f, %.1f)\n",
                    static_cast<double>(w.sen.suspicion),
                    static_cast<double>(w.sen.investigatePos.x),
                    static_cast<double>(w.sen.investigatePos.y));
    }

    {
        const float y = 212.125f;
        Stand st;
        const vec3 stalkerAt{30.1f, y, kStandZ};
        const vec3 resAt{30.1f, y + 1.0f, kStandZ};
        const vec3 foeAt{36.1f, y, kStandZ};
        const Entity stalker = st.mob(MobKind::Slepoglaz, stalkerAt);
        const Entity residentObs = st.resident(Faction::Citizens, resAt);
        const Entity foe = st.resident(Faction::Wild, foeAt);
        st.aim(stalker, vec3{1.0f, 0.0f, 0.0f});
        st.aim(residentObs, vec3{1.0f, 0.0f, 0.0f});
        CHECK(detection_profile_for(st.reg, st.pool, stalker) ==
              DetectionProfileId::BlindStalker);

        const Watched vision = st.window(grid, stalker, 1);
        CHECK(vision.visits == 1u);
        CHECK(vision.sen.foe == entt::null);
        CHECK(vision.sen.alertState == AlertState::Unaware);

        st.reg.get<Transform>(foe).pos = vec3{150.0f, y, kStandZ};
        const vec3 farSoundAt{62.1f, y, kStandZ};
        CHECK(st.publish(farSoundAt, rifle_noise()) != 0u);
        const Watched hearStalker = st.window(grid, stalker, 1 + kPerceivePeriod);
        const Senses* rsen = st.reg.try_get<const Senses>(residentObs);
        CHECK(hearStalker.sen.heardDb > kInvestigateDb);
        CHECK(hearStalker.claimed && hearStalker.rank == SteerRank::Noise);
        CHECK(hearStalker.sen.alertState == AlertState::Searching);
        CHECK(rsen != nullptr && !(rsen->heardDb > kInvestigateDb));

        st.reg.get<Senses>(stalker).suspicion = std::numeric_limits<float>::quiet_NaN();
        st.reg.get<Senses>(stalker).memoryTimer = std::numeric_limits<float>::infinity();
        const Watched cleanNan = st.window(grid, stalker, 1 + 2u * kPerceivePeriod);
        CHECK(std::isfinite(cleanNan.sen.suspicion));
        CHECK(std::isfinite(cleanNan.sen.memoryTimer));
        std::printf("[стелс] blind_stalker: слеп на 6м (Unaware), слышит 32м "
                    "выстрел (%.0f дБ vs житель %.0f дБ), 0 NaN/Inf\n",
                    static_cast<double>(hearStalker.sen.heardDb),
                    rsen != nullptr ? static_cast<double>(rsen->heardDb) : 0.0);
    }
}
