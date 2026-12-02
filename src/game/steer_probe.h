#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/table_guard.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/ai.h"
#include "game/embody.h"
#include "game/guide.h"
#include "game/wander.h"
#include "world/gravity.h"
#include "world/level_stack.h"

namespace giga::game {

enum class SteerLink : std::uint8_t {
    Flee = 0,  // ai_step
    Player,    // controller_step
    Patrol,    // ai_patrol_step
    Errand,    // place_errand_step (ход по делам + «держать на месте»)
    Walk,      // wander_step (прогулка + погоня + заморозка взглядом)
    Guide,     // guide_step — ОДИН проход ведения (единственный писатель)
    Noise,     // investigate_step
    Feud,      // faction_feud_step
    Count
};
constexpr std::size_t kSteerLinkCount = static_cast<std::size_t>(SteerLink::Count);

struct SteerLinkRow {
    SteerLink link;
    const char* name;
};
inline constexpr SteerLinkRow kSteerLinkRows[] = {
    {SteerLink::Flee, "бегство"},  {SteerLink::Player, "игрок"},
    {SteerLink::Patrol, "наряд"},  {SteerLink::Errand, "дело"},
    {SteerLink::Walk, "прогулка"}, {SteerLink::Guide, "ВЕДЕНИЕ"},
    {SteerLink::Noise, "слух"},    {SteerLink::Feud, "вражда"}};
GIGA_TABLE_BY_ENUM(kSteerLinkRows, &SteerLinkRow::link, kSteerLinkCount);

constexpr float steer_sentinel_a(std::size_t link) {
    return -98765.0f - static_cast<float>(link);
}
constexpr float steer_sentinel_b(std::size_t link) {
    return -87654.0f - static_cast<float>(link);
}

inline float steer_axis(const vec3& v, int axis) {
    return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
}
inline void steer_axis_set(vec3& v, int axis, float value) {
    if (axis == 0) v.x = value;
    else if (axis == 1) v.y = value;
    else v.z = value;
}

struct SteerProbe {
    struct Row {
        Entity e = entt::null;
        vec3 before{0.0f, 0.0f, 0.0f};  // скорость ДО цепочки
        vec3 last{0.0f, 0.0f, 0.0f};    // что написал последний писатель
        std::uint8_t writers = 0;       // сколько звеньев написали это тело
        std::uint8_t dec = 0;           // Decider: чьё тело
        std::uint8_t firstLink = 0;     // кто написал ПЕРВЫМ
        bool agent = false;             // тело с тождеством, а не проп/обломок
    };
    std::vector<Row> rows;  // переживает тики — вектор не переаллоцируется зря
    GravityFrame gf{};

    std::uint64_t ticks = 0;
    std::uint64_t bodies = 0;                      // Σ тел под часовым
    std::uint64_t agents = 0;                      // из них с тождеством
    std::uint64_t otherWritten = 0;
    std::uint64_t wrote[kSteerLinkCount] = {};     // Σ записей звена
    std::uint64_t stole[kSteerLinkCount] = {};     // из них — поверх чужой записи
    std::uint64_t firstBy[kSteerLinkCount] = {};   // Σ «написал первым»
    std::uint64_t writersHist[kSteerLinkCount + 1] = {};  // тел с 0,1,2... писателями
    std::uint64_t twice = 0;                       // Σ тел с ≥2 писателями
    std::uint64_t never = 0;                       // Σ тел без писателя (дрейф)
    std::uint64_t neverByDec[4] = {};              // дрейф по решателю
};

inline void steer_probe_begin(Registry& reg, LayerId layer,
                              const GravityFrame& gf, SteerProbe& p) {
    p.gf = gf;
    p.rows.clear();
    const float sa = steer_sentinel_a(0), sb = steer_sentinel_b(0);
    auto view = reg.view<const Transform, Velocity>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        Velocity& vel = view.get<Velocity>(e);
        SteerProbe::Row r;
        r.e = e;
        r.before = vel.v;
        r.dec = static_cast<std::uint8_t>(decider_of(reg, e));
        r.agent = reg.all_of<NpcRef>(e) || reg.all_of<MobRef>(e) ||
                  reg.all_of<CameraTag>(e);
        p.rows.push_back(r);
        steer_axis_set(vel.v, gf.tanA, sa);
        steer_axis_set(vel.v, gf.tanB, sb);
    }
    ++p.ticks;
}

inline void steer_probe_after(Registry& reg, SteerLink link, SteerProbe& p) {
    const std::size_t k = static_cast<std::size_t>(link);
    const float sa = steer_sentinel_a(k), sb = steer_sentinel_b(k);
    const bool more = (k + 1) < kSteerLinkCount;
    const float na = steer_sentinel_a(k + 1), nb = steer_sentinel_b(k + 1);
    const int a = p.gf.tanA, b = p.gf.tanB;
    for (SteerProbe::Row& r : p.rows) {
        Velocity* vel = reg.try_get<Velocity>(r.e);
        if (vel == nullptr) continue;
        if (steer_axis(vel->v, a) != sa || steer_axis(vel->v, b) != sb) {
            if (r.writers == 0) {
                r.firstLink = static_cast<std::uint8_t>(k);
                ++p.firstBy[k];
            } else {
                ++p.stole[k];
            }
            ++r.writers;
            ++p.wrote[k];
            r.last = vel->v;
        }
        if (more) {
            steer_axis_set(vel->v, a, na);
            steer_axis_set(vel->v, b, nb);
        }
    }
}

// Снять часовых: тело получает значение последнего писателя, а не писанное
// никем — свою прошлую скорость. Здесь же копятся итоги тика.
inline void steer_probe_end(Registry& reg, SteerProbe& p) {
    const int a = p.gf.tanA, b = p.gf.tanB;
    for (const SteerProbe::Row& r : p.rows) {
        Velocity* vel = reg.try_get<Velocity>(r.e);
        if (vel != nullptr) {
            const vec3& src = r.writers != 0 ? r.last : r.before;
            steer_axis_set(vel->v, a, steer_axis(src, a));
            steer_axis_set(vel->v, b, steer_axis(src, b));
        }
        ++p.bodies;
        if (!r.agent) {
            if (r.writers != 0) ++p.otherWritten;
            continue;
        }
        ++p.agents;
        const std::size_t w = r.writers < kSteerLinkCount ? r.writers
                                                          : kSteerLinkCount;
        ++p.writersHist[w];
        if (r.writers >= 2) ++p.twice;
        if (r.writers == 0) {
            ++p.never;
            ++p.neverByDec[r.dec < 4 ? r.dec : 3];
        }
    }
}

struct SteerCensus {
    std::uint32_t led[kSteerRankCount] = {};
    std::uint32_t peleng[kSteerRankCount] = {};
    std::uint32_t stalled[kSteerRankCount] = {};
    std::uint32_t stalledPeleng[kSteerRankCount] = {};
};

inline SteerCensus steer_census(const Registry& reg, LayerId layer,
                                std::uint64_t tick) {
    SteerCensus out;
    auto view = reg.view<const Steer, const Transform>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        const Steer& s = view.get<const Steer>(e);
        if (s.rank == SteerRank::None || s.rank >= SteerRank::Count) continue;
        if (static_cast<std::uint32_t>(tick) - s.tick >= kWanderPeriod) continue;
        const Decider dec = decider_of(reg, e);
        if (dec == Decider::Human || dec == Decider::None) continue;
        const std::size_t r = static_cast<std::size_t>(s.rank);
        const bool dir = s.target.kind == TargetKind::Dir;
        ++out.led[r];
        if (dir) ++out.peleng[r];
        const SteerProgress* p = reg.try_get<SteerProgress>(e);
        if (p == nullptr || !p->stalled) continue;
        ++out.stalled[r];
        if (dir) ++out.stalledPeleng[r];
    }
    return out;
}

} // namespace giga::game
