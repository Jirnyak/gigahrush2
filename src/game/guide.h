#pragma once

#include <cstdint>

#include "core/row_law.h"
#include "core/tick.h"
#include "core/table_guard.h"
#include "ecs/components.h"
#include "ecs/registry.h"
#include "game/body_const.h"
#include "game/room.h"
#include "game/zone_nav.h"
#include "world/gravity.h"
#include "world/level_stack.h"
#include "world/types.h"

namespace giga::game {

// (1e-5 м)²: нормировка вектора короче сотой миллиметра несёт шум float, а не пеленг
inline constexpr float kSteerMinBearing2 = 1e-10f;

enum class SteerFail : std::uint8_t {
    None = 0,    // шаг есть
    NoRoute,     // маршрута нет: другая компонента связности либо цель в толще
    StepUp,      // единственный шаг — вдоль гравитации: ступенька и есть выход
    NoBearing,   // шаг есть, но пеленга нет (см. kSteerMinBearing2)
    Edge,        // шаг есть, но за ним обрыв, падение с которого ранит
};

struct SteerGround {
    const MacroGrid* grid = nullptr; // nullptr — мира не дали, сторожить нечего
    CellStep down{};                 // низ фрейма
    int dropLayers = 0;              // безвредная высота, субвокселей
};

SteerGround steer_ground_of(const MacroGrid* grid, const GravityField* gravity);

inline constexpr std::uint8_t kDropSafe = 0xFEu;
inline constexpr std::uint8_t kDropAny = 0xFFu;

// Постоянная, не скорость тела: заявитель и писатель зовут одну дверь и видят одну кромку
inline constexpr float kEdgeReachM = kRunSpeedMps * kSimDt;

// Обрыв ли по ходу `dir` (единичный, в плоскости ходьбы) для тела габарита
// `half` в точке `pos` — с запасом хода тика `kEdgeReachM`.
bool steer_off_edge(const SteerGround& ground, const vec3& pos,
                    const vec3& half, const vec3& dir, std::uint8_t drop = kDropSafe);

struct SteerStep {
    vec3 dir{0.0f, 0.0f, 0.0f};
    SteerFail fail = SteerFail::None;
    bool up = false;
};

inline bool steer_climbs(const Registry& reg, Entity e) {
    const Climb* c = reg.try_get<Climb>(e);
    return c != nullptr && c->grip > 0.0f;
}

inline vec3 steer_body_half(const Registry& reg, Entity e) {
    const AABB* box = reg.try_get<AABB>(e);
    return box != nullptr ? box->half : vec3{0.4f, 0.4f, 0.4f};
}

inline RoomId steer_zone_at(const ZoneNav& zones, const vec3& p) {
    return zone_of_body(zones, cell_of_metres(p.x), cell_of_metres(p.y),
                        cell_of_metres(p.z));
}

SteerStep steer_to_zone(const ZoneNav& zones, const GravityFrame& gf,
                        const SteerGround& ground, const vec3& pos,
                        const vec3& half, int cx, int cy, int cz, RoomId from,
                        RoomId target, bool climbs, std::uint8_t drop = kDropSafe);

// КАК ДОЙТИ — три способа, и только они (довод о четырёх видах канона — в
// шапке файла). `None` = заявки нет; стоит нулём не для красоты, см. ранг.
enum class TargetKind : std::uint8_t {
    None = 0,
    Hold,  // стоять: владеемый ноль в плоскости ходьбы
    Zone,  // идти в зону: нав по зонам даёт шаг
    Dir,   // идти по пеленгу: заявитель построил вектор сам
    Count
};

// Ноль — «заявки нет», сильнее — больше: занулённый или битый байт не станет бегством
enum class SteerRank : std::uint8_t {
    None = 0,  // заявки нет
    Walk,      // прогулка: слабейший заявитель, за ним никого
    Noise,     // СЛУХ: идти на услышанное — слабее зрения ПО ПОСТРОЕНИЮ
    Chase,     // погоня моба за жертвой (зрение)
    Errand,
    Patrol,    // наряд
    Fight,
    Flee,      // бегство от опасности: сильнейший
    Count
};
constexpr std::size_t kSteerRankCount = static_cast<std::size_t>(SteerRank::Count);

// Имя ранга несёт СВОЙ ЭНУМ КОЛОНКОЙ ([core/table_guard.h]).
struct SteerRankRow {
    SteerRank rank;
    const char* name;
};
inline constexpr SteerRankRow kSteerRankRows[] = {
    {SteerRank::None, "нет"},     {SteerRank::Walk, "прогулка"},
    {SteerRank::Noise, "слух"},   {SteerRank::Chase, "погоня"},
    {SteerRank::Errand, "дело"},  {SteerRank::Patrol, "наряд"},
    {SteerRank::Fight, "бой"},    {SteerRank::Flee, "бегство"}};
GIGA_TABLE_BY_ENUM(kSteerRankRows, &SteerRankRow::rank, kSteerRankCount);

struct Target {
    vec3 dir{0.0f, 0.0f, 0.0f};  // Dir: пеленг (ненормированный)
    float speed = 0.0f;          // м/с, уже со всеми множителями
    RoomId zone = kNoRoom;       // Zone
    TargetKind kind = TargetKind::None;
    std::uint8_t drop = kDropSafe;  // допустимый пролёт, субвокселей; решает мозг заявителя
};

inline Target target_hold() {
    Target t;
    t.kind = TargetKind::Hold;
    return t;
}
inline Target target_zone(RoomId zone, float speed) {
    Target t;
    t.kind = TargetKind::Zone;
    t.zone = zone;
    t.speed = speed;
    return t;
}
inline Target target_dir(const vec3& dir, float speed) {
    Target t;
    t.kind = TargetKind::Dir;
    t.dir = dir;
    t.speed = speed;
    return t;
}

struct Steer {
    Target target;
    std::uint32_t tick = 0;
    SteerRank rank = SteerRank::None;
};
GIGA_ROW(giga::game::Steer);
GIGA_ROW_BYTES(giga::game::Steer, 28);

struct SteerProgress {
    vec3 ref{0.0f, 0.0f, 0.0f};  // где тело было, когда ход засчитан последний раз
    std::uint32_t since = 0;     // тик засчитанного хода
    RoomId zone = kNoRoom;       // цель-зона; kNoRoom — пеленг (ключ — ранг) или не меряется
    bool stalled = false;        // ход не засчитан дольше окна
    SteerRank rank = SteerRank::None;  // ранг пеленга; None при kNoRoom — не меряется
    RoomId quitZone = kNoRoom;   // зона, где тело упёрлось (ключ отказа)
    std::uint8_t quitRanks = 0;  // маска рангов, чью цель дозор бросил в этой зоне
    RoomId exit = kNoRoom;
};
GIGA_ROW(giga::game::SteerProgress);

// Маска отказов — байт: рангов восемь, вместе с «заявки нет».
static_assert(kSteerRankCount <= 8, "маска отказов дозора — один байт");
static_assert(SteerRank::Walk < SteerRank::Noise && SteerRank::Noise < SteerRank::Chase &&
                  SteerRank::Chase < SteerRank::Flee &&
                  SteerRank::Walk < SteerRank::Errand && SteerRank::Errand < SteerRank::Patrol &&
                  SteerRank::Patrol < SteerRank::Fight && SteerRank::Fight < SteerRank::Flee,
              "ранги от слабого к сильному: арбитраж сравнивает их числом");
inline constexpr std::uint8_t steer_rank_bit(SteerRank r) {
    return static_cast<std::uint8_t>(1u << static_cast<unsigned>(r));
}

inline bool steer_quit(const Registry& reg, Entity e, SteerRank rank,
                       RoomId here) {
    const SteerProgress* p = reg.try_get<SteerProgress>(e);
    return p != nullptr && (p->quitRanks & steer_rank_bit(rank)) != 0 &&
           p->quitZone == here;
}

// Мера хода — половина клетки: нав разрешает шаг клеткой, и тело, не прошедшее
// половины своего же разрешения за два времени шага, шагов не исполняет.
inline constexpr float kProgressMetres = 0.5f * kCellSize;

inline bool steer_stalled(const Registry& reg, Entity e, RoomId target) {
    const SteerProgress* p = reg.try_get<SteerProgress>(e);
    return p != nullptr && p->stalled && p->zone == target && target != kNoRoom;
}

// Заявка действительна ⟺ ранг назван И тик этот. Нераспознанный байт ранга
// читается как «заявки нет» — довод у энума.
inline bool steer_claim_live(const Steer& s, std::uint64_t tick) {
    return s.rank != SteerRank::None && s.rank < SteerRank::Count &&
           s.tick == static_cast<std::uint32_t>(tick);
}

inline void steer_pool_warm(Registry& reg) { (void)reg.storage<Steer>(); }

inline bool steer_claimed_by_stronger(const Registry& reg, Entity e,
                                      SteerRank mine, std::uint64_t tick) {
    const Steer* s = reg.try_get<Steer>(e);
    return s != nullptr && steer_claim_live(*s, tick) && s->rank > mine;
}

// Заявлять только исполнимое: проваленная заявка отнимает тело у слабейшего, что мог вести
inline bool steer_claim(Registry& reg, Entity e, std::uint64_t tick,
                        SteerRank rank, const Target& target) {
    const std::uint32_t stamp = static_cast<std::uint32_t>(tick);
    Steer* s = reg.try_get<Steer>(e);
    if (s == nullptr) {
        reg.emplace<Steer>(e, Steer{target, stamp, rank});
        return true;
    }
    if (steer_claim_live(*s, tick) && s->rank > rank) return false;
    s->target = target;
    s->tick = stamp;
    s->rank = rank;
    return true;
}

bool steer_pursue(const Registry& reg, Entity e, const ZoneNav* zones,
                  const GravityFrame& gf, const SteerGround& ground,
                  const vec3& pos, const vec3& toTarget, const vec3& bearing,
                  float speed, SteerRank rank, Target& out);

RoomId steer_exit_toward(Registry& reg, Entity e, const ZoneNav& zones,
                         const GravityFrame& gf, const SteerGround& ground,
                         const vec3& pos, RoomId from, const vec3& want);

}
