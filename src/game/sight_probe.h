#pragma once

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/table_guard.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/combat.h"
#include "game/embody.h"
#include "game/faction_relations.h"
#include "game/guide.h"
#include "game/investigate.h"
#include "game/light_vis_bake.h"
#include "game/mob_behaviour.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/noise.h"
#include "game/wander.h"
#include "game/perceive.h"
#include "sim/camera.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/los.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga::game {

enum class SightWho : std::uint8_t {
    Monster = 0,  // MobRef: радиус из поведения
    Resident,     // NpcRef без камеры: радиус вражды
    Human,        // носитель камеры: радиус свидетеля
    Count
};
constexpr std::size_t kSightWhoCount = static_cast<std::size_t>(SightWho::Count);

struct SightWhoRow {
    SightWho who;
    const char* name;
};
inline constexpr SightWhoRow kSightWhoRows[] = {{SightWho::Monster, "монстр"},
                                                {SightWho::Resident, "житель"},
                                                {SightWho::Human, "человек"}};
GIGA_TABLE_BY_ENUM(kSightWhoRows, &SightWhoRow::who, kSightWhoCount);

inline constexpr float kSightMovingMps = kWalkSpeedMps * 0.01f;

// Сегодняшний радиус обнаружения наблюдателя — ТРИ разных закона, по одному на
// класс, и это перепись дерева, а не выбор прибора.
inline float sight_radius_today(SightWho who, const MobRef* mr) {
    if (who == SightWho::Monster && mr != nullptr &&
        static_cast<std::size_t>(mr->kind) < kMobKindCount)
        return behaviour_aggro_radius(
            static_cast<MobBehaviour>(
                mob_def(static_cast<MobKind>(mr->kind)).behaviour),
            kAggroRadius);
    if (who == SightWho::Resident) return kFeudRadius;
    return kWitnessSightM;
}

inline int cell_air_pockets(const SubMask& m) {
    static_assert(kSubDim == 8 && kSubMaskWords == 8,
                  "заливка стоит на раскладке «слово = слой z, 8×8 бит»");
    constexpr std::uint64_t kNotCol0 = 0xFEFEFEFEFEFEFEFEull;  // sx != 0
    constexpr std::uint64_t kNotCol7 = 0x7F7F7F7F7F7F7F7Full;  // sx != 7
    std::uint64_t air[kSubMaskWords];
    for (std::size_t i = 0; i < kSubMaskWords; ++i) air[i] = ~m.words[i];
    int pockets = 0;
    for (;;) {
        int seedZ = -1;
        for (int z = 0; z < kSubDim; ++z)
            if (air[z] != 0) {
                seedZ = z;
                break;
            }
        if (seedZ < 0) break;
        ++pockets;
        std::uint64_t comp[kSubMaskWords] = {};
        comp[seedZ] = air[seedZ] & (~air[seedZ] + 1);  // младший бит пустоты
        for (bool grew = true; grew;) {
            grew = false;
            for (int z = 0; z < kSubDim; ++z) {
                const std::uint64_t c = comp[z];
                std::uint64_t n = c | ((c << 1) & kNotCol0) |
                                  ((c >> 1) & kNotCol7) | (c << 8) | (c >> 8);
                if (z > 0) n |= comp[z - 1];
                if (z + 1 < kSubDim) n |= comp[z + 1];
                n &= air[z];
                if (n != c) {
                    comp[z] = n;
                    grew = true;
                }
            }
        }
        for (int z = 0; z < kSubDim; ++z) air[z] &= ~comp[z];
    }
    return pockets;
}

struct SightProbe {
    struct Cand {           // пара, прошедшая слой и дистанцию
        vec3 eye{0, 0, 0};  // глаз наблюдателя
        vec3 at{0, 0, 0};   // глаз цели
        std::uint8_t who = 0;
        bool inCone = false;
        bool targetHuman = false;
        bool split = false;  // глаз хоть одного из пары — в расщеплённой клетке
    };
    struct Ear {            // наблюдатель, который кого-то слышит
        vec3 ear{0, 0, 0};
        vec3 src{0, 0, 0};
    };
    struct Seen {           // тело с тождеством на слое — строка переписи
        Entity e;
        vec3 pos{0, 0, 0};
        const MobRef* mr = nullptr;
        bool human = false;
        bool split = false;  // клетка ГЛАЗА расщеплена на 2+ кармана
        vec3 eye{0, 0, 0};   // глаз тела — тот же `body_eye`, что у восприятия
    };
    std::vector<Seen> census;
    std::vector<Cand> cand;  // переживают проходы — векторы не переаллоцируются зря
    std::vector<Ear> ears;

    std::uint64_t passes = 0;                      // посещений (проходов прибора)
    std::uint64_t observers[kSightWhoCount] = {};  // Σ наблюдателей по классу
    std::uint64_t standing[kSightWhoCount] = {};   // из них стоят: взгляда из скорости НЕТ
    std::uint64_t seen[kSightWhoCount] = {};       // Σ пар в сегодняшнем радиусе
    std::uint64_t inCone[kSightWhoCount] = {};     // из них попали бы в конус ±45°
    std::uint64_t clear[kSightWhoCount] = {};      // из них луч ЧИСТ
    std::uint64_t thruWall[kSightWhoCount] = {};   // из них луч ПЕРЕКРЫТ (видит сквозь стену)
    std::uint64_t coneClear[kSightWhoCount] = {};  // конус И луч — что отдал бы новый проход
    std::uint64_t humanSeen = 0;                   // пар «кто-то видит человека»
    std::uint64_t humanThruWall = 0;               // из них сквозь стену

    std::uint64_t distTests = 0;   // Σ тестов дистанции (цена сегодняшнего скана)
    std::uint64_t rays = 0;        // Σ маршей
    std::uint64_t cheapNanos = 0;  // нс на отсечки (слой + дистанция + конус)
    std::uint64_t rayNanos = 0;    // нс на марши — ГЛАВНОЕ ЧИСЛО замера

    static constexpr std::size_t kSightBins = 10;  // 0-4, 4-8, ... 36+ метров
    std::uint64_t distHist[kSightBins] = {};
    std::uint64_t cellsTotal = 0;   // клеток светосетки на этаже (одна перепись)
    std::uint64_t cellsSolid = 0;   // из них полностью твёрдые — поле им не нужно
    std::uint64_t cellsAir = 0;     // полностью пустые
    std::uint64_t cellsMixed = 0;   // смешанные: там и стоят тела
    std::uint64_t cellsStandable = 0;
    bool cellsCounted = false;

    static constexpr std::size_t kPocketBins = 5;
    std::uint64_t pocketHist[kPocketBins] = {};
    std::uint64_t eyesSplit[kSightWhoCount] = {};  // Σ наблюдателей в расщеплённой клетке
    std::uint64_t pairsSplit = 0;         // пар, где расщеплена клетка хоть одного глаза
    std::uint64_t pairsSplitBlocked = 0;  // из них луч ПЕРЕКРЫТ
    std::uint64_t pairsBlocked = 0;       // всего пар с перекрытым лучом

    std::uint64_t earsTotal = 0;      // Σ мобов, спросивших поле шума
    std::uint64_t heard = 0;          // из них услышали хоть что-то
    std::uint64_t heardThruWall = 0;  // из них звук шёл через материю
    std::uint64_t blockersSum = 0;    // Σ клеток материи на путях звука
    std::uint64_t thickNanos = 0;     // нс на толщину
};

inline void sight_probe_pass(Registry& reg, const MacroGrid& grid,
                             const NoiseField& noise, LayerId layer,
                             const GravityFrame& gf, SightProbe& p) {
    ++p.passes;
    p.cand.clear();
    p.ears.clear();

    if (!p.cellsCounted) {
        p.cellsCounted = true;
        for (const SubMask& m : grid.masks()) {
            // Пустая и полная клетки — без заливки: их на этаже большинство.
            const int n = m.empty() ? 1 : (m.full() ? 0 : cell_air_pockets(m));
            ++p.pocketHist[static_cast<std::size_t>(n) < SightProbe::kPocketBins
                               ? static_cast<std::size_t>(n)
                               : SightProbe::kPocketBins - 1];
        }
        for (int cz = 0; cz < kLightVisDim; ++cz)
            for (int cy = 0; cy < kLightVisDim; ++cy)
                for (int cx = 0; cx < kLightVisDim; ++cx) {
                    ++p.cellsTotal;
                    int solid = 0, empty = 0;
                    for (int oz = 0; oz < 2; ++oz)
                        for (int oy = 0; oy < 2; ++oy)
                            for (int ox = 0; ox < 2; ++ox) {
                                const SubMask& m = grid.mask(cx * 2 + ox,
                                                             cy * 2 + oy,
                                                             cz * 2 + oz);
                                if (m.full()) ++solid;
                                else if (m.empty()) ++empty;
                            }
                    if (solid == 8) ++p.cellsSolid;
                    else if (empty == 8) ++p.cellsAir;
                    else ++p.cellsMixed;
                    if (solid == 8) continue;  // в тверди не стоят
                    bool support = solid != 0 || empty != 8;
                    if (!support)  // пустая клетка: опора — в клетке под ней
                        for (int oy = 0; oy < 2 && !support; ++oy)
                            for (int ox = 0; ox < 2 && !support; ++ox) {
                                const SubMask& m =
                                    grid.mask(cx * 2 + ox, cy * 2 + oy,
                                              cz * 2 - 1);
                                support = !m.empty();
                            }
                    if (support) ++p.cellsStandable;
                }
    }

    p.census.clear();
    {
        auto add = [&](Entity e, const Transform& tr) {
            if (tr.layer != layer) return;
            if (reg.all_of<Dead>(e)) return;
            // Клетка ГЛАЗА, а не центра тела: поле обзора спрашивают глазом.
            // Глаз — тот же, что у прохода восприятия (`body_eye`, Ш2б).
            const AABB* box = reg.try_get<const AABB>(e);
            const vec3 eye = box != nullptr ? body_eye(tr.pos, box->half, gf)
                                            : tr.pos;
            const SubMask& eyeCell =
                grid.mask(cell_of_metres(eye.x), cell_of_metres(eye.y),
                          cell_of_metres(eye.z));
            const bool split = !eyeCell.empty() && !eyeCell.full() &&
                               cell_air_pockets(eyeCell) >= 2;
            p.census.push_back(SightProbe::Seen{e, tr.pos,
                                                reg.try_get<MobRef>(e),
                                                reg.all_of<CameraTag>(e),
                                                split, eye});
        };
        auto mobs = reg.view<const Transform, const MobRef>();
        for (auto e : mobs) add(e, mobs.get<const Transform>(e));
        auto npcs = reg.view<const Transform, const NpcRef>();
        for (auto e : npcs)
            if (!reg.all_of<MobRef>(e)) add(e, npcs.get<const Transform>(e));
        auto cams = reg.view<const Transform, const CameraTag>();
        for (auto e : cams)
            if (!reg.any_of<MobRef, NpcRef>(e))
                add(e, cams.get<const Transform>(e));
    }

    const auto t0 = std::chrono::steady_clock::now();
    for (const SightProbe::Seen& self : p.census) {
        const Entity e = self.e;
        const vec3& pos = self.pos;
        const MobRef* mr = self.mr;
        const bool human = self.human;
        const SightWho who = human      ? SightWho::Human
                             : mr != nullptr ? SightWho::Monster
                                             : SightWho::Resident;
        const std::size_t wi = static_cast<std::size_t>(who);
        ++p.observers[wi];
        if (self.split) ++p.eyesSplit[wi];

        vec3 fwd{0, 0, 0};
        bool haveDir = false;
        if (human) {
            const CameraTag& cam = reg.get<const CameraTag>(e);
            fwd = camera_forward(cam.yaw, cam.pitch);
            haveDir = true;
        } else if (const Velocity* vel = reg.try_get<Velocity>(e)) {
            const vec3 tan = steer_tangent(gf, vel->v.x, vel->v.y, vel->v.z);
            const float len = std::sqrt(tan.x * tan.x + tan.y * tan.y +
                                        tan.z * tan.z);
            if (len >= kSightMovingMps) {
                fwd = vec3{tan.x / len, tan.y / len, tan.z / len};
                haveDir = true;
            }
        }
        if (!haveDir) ++p.standing[wi];

        const float radius = sight_radius_today(who, mr);
        const float r2 = radius * radius;
        const vec3 eye = self.eye;

        for (const SightProbe::Seen& other : p.census) {
            if (other.e == e) continue;
            const bool tHuman = other.human;
            ++p.distTests;
            const float d2 = wrap_dist2(pos, other.pos, kWorldExtent);
            if (d2 > r2) continue;
            ++p.seen[wi];
            if (tHuman) ++p.humanSeen;

            const float bx = wrap_delta_f(eye.x, other.eye.x, kWorldExtent);
            const float by = wrap_delta_f(eye.y, other.eye.y, kWorldExtent);
            const float bz = wrap_delta_f(eye.z, other.eye.z, kWorldExtent);
            bool cone = false;
            if (haveDir && d2 > 1e-6f) {
                const float bl = std::sqrt(d2);
                cone = (bx * fwd.x + by * fwd.y + bz * fwd.z) / bl >=
                       kGazeCosHalfAngle;
            } else if (haveDir) {
                cone = true;  // стою внутри цели — тот же закон, что у заморозки
            }
            if (cone) ++p.inCone[wi];
            {   // ОКНО: на какой дальности живёт этот контакт
                const std::size_t bin = static_cast<std::size_t>(
                    std::sqrt(d2) / kLightVisCellM);
                ++p.distHist[bin < SightProbe::kSightBins
                                 ? bin
                                 : SightProbe::kSightBins - 1];
            }
            p.cand.push_back(SightProbe::Cand{
                eye, vec3{eye.x + bx, eye.y + by, eye.z + bz},
                static_cast<std::uint8_t>(wi), cone, tHuman,
                self.split || other.split});
        }
    }
    const auto t1 = std::chrono::steady_clock::now();
    p.cheapNanos += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());

    const auto t2 = std::chrono::steady_clock::now();
    for (const SightProbe::Cand& c : p.cand) {
        SubRayHit hit;
        const bool blocked = sub_march(grid, c.eye, c.at, hit);
        const std::size_t wi = c.who;
        if (blocked) ++p.pairsBlocked;
        if (c.split) {
            ++p.pairsSplit;
            if (blocked) ++p.pairsSplitBlocked;
        }
        if (blocked) {
            ++p.thruWall[wi];
            if (c.targetHuman) ++p.humanThruWall;
        } else {
            ++p.clear[wi];
            if (c.inCone) ++p.coneClear[wi];
        }
    }
    const auto t3 = std::chrono::steady_clock::now();
    p.rays += p.cand.size();
    p.rayNanos += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t3 - t2).count());

    for (auto e : reg.view<const MobRef, const Transform>()) {
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) continue;
        ++p.earsTotal;
        float dist = 0.0f;
        const Noise* n = loudest_heard(noise, layer, tr.pos, kInvestigateHearing,
                                       kInvestigateMinSeverity,
                                       static_cast<std::uint32_t>(
                                           entt::to_integral(e)),
                                       &dist);
        if (n == nullptr) continue;
        ++p.heard;
        p.ears.push_back(SightProbe::Ear{
            reg.all_of<AABB>(e) ? body_eye(tr.pos, reg.get<const AABB>(e).half, gf)
                                : tr.pos,
            vec3{n->x, n->y, n->z}});
    }
    const auto t4 = std::chrono::steady_clock::now();
    for (const SightProbe::Ear& ea : p.ears) {
        const int blockers = sub_thickness_cells(grid, ea.ear, ea.src);
        if (blockers > 0) {
            ++p.heardThruWall;
            p.blockersSum += static_cast<std::uint64_t>(blockers);
        }
    }
    const auto t5 = std::chrono::steady_clock::now();
    p.thickNanos += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t5 - t4).count());
}

} // namespace giga::game
