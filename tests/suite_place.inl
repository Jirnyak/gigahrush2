#include "game/action.h"
#include "game/ai.h"
#include "game/embody.h"
#include "game/floor_gen.h"
#include "game/guide.h"
#include "game/place.h"
#include "game/serve.h"
#include "game/serve_step.h"
#include "game/settle.h"
#include "game/interact_table.h"
#include "game/prop_table.h"
#include "game/room.h"
#include "game/room_supply.h"
#include "game/wander.h"
#include "world/anchor.h"
#include "world/surface.h"
#include "world/world.h"

namespace place_suite {

using namespace giga;
using namespace giga::game;

constexpr LayerId kLayer = 0;

constexpr float kSentX = 555.0f;
constexpr float kSentY = -555.0f;

inline const giga::game::Steer* live_claim(const Registry& reg, Entity e,
                                           std::uint64_t tick) {
    const Steer* s = reg.try_get<Steer>(e);
    return (s != nullptr && steer_claim_live(*s, tick)) ? s : nullptr;
}

inline std::uint32_t guide_writes(const GuideTick& g) {
    std::uint32_t n = 0;
    for (std::size_t r = 0; r < kSteerRankCount; ++r) n += g.byRank[r];
    return n;
}
inline std::uint32_t rank_writes(const GuideTick& g, SteerRank rank) {
    return g.byRank[static_cast<std::size_t>(rank)];
}

inline float cell_centre(int c) { return (static_cast<float>(c) + 0.5f) * kCellSize; }

// Воплощённый житель в центре клетки.
inline Entity make_body(Registry& reg, NpcPool& pool, int cx, int cy, int cz,
                        NpcId& outId) {
    const NpcId id = pool.spawn();
    pool.hp(id) = 100;
    pool.rpg(id) = neutral_rpg();
    const Entity e = embody(reg, pool, id, kLayer);
    reg.get<Transform>(e).pos = vec3{cell_centre(cx), cell_centre(cy), cell_centre(cz)};
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    outId = id;
    return e;
}

// Строка нужд с ОДНИМ пустым резервом: спрос выходит сосредоточенным, и тест
// читает его, а не угадывает.
inline void set_needs_sleepy(NpcPool& pool, NpcId id) {
    Needs& n = pool.needs(id);
    n.food = kNeedMax;
    n.water = kNeedMax;
    n.sleep = 0.0f;
    n.pee = 0.0f;
    n.poo = 0.0f;
    n.seeded = 1;
}

inline void set_needs_satisfied(NpcPool& pool, NpcId id) {
    Needs& n = pool.needs(id);
    n.food = kNeedMax;
    n.water = kNeedMax;
    n.sleep = kNeedMax;
    n.pee = 0.0f;
    n.poo = 0.0f;
    n.seeded = 1;
}

inline void arm_zones_errand(giga::game::ZoneNav& zn, int boundaryX,
                             RoomId bodyZone, RoomId homeZone,
                             std::uint8_t flowByte = 1) {
    using namespace giga;
    zn = game::ZoneNav{};
    const std::uint32_t zones = bodyZone > homeZone ? bodyZone : homeZone;
    zn.part.zones = zones;
    zn.part.at.assign(kMacroCells, bodyZone);
    zn.part.cells = static_cast<std::uint32_t>(kMacroCells);
    for (int cz = 0; cz < kMacroDim; ++cz)
        for (int cy = 0; cy < kMacroDim; ++cy)
            for (int cx = boundaryX; cx < kMacroDim; ++cx)
                zn.part.at[macro_index(cx, cy, cz)] = homeZone;
    // Граф: каждая зона знает другую одной соседкой (слот 0).
    zn.graph.zones = zones;
    zn.graph.offset.assign(zones + 1u, 0u);
    zn.graph.nbr.clear();
    for (std::uint32_t z = 0; z < zones; ++z) {
        zn.graph.offset[z] = z;
        zn.graph.nbr.push_back(static_cast<RoomId>(z == 0 ? 2 : 1));
    }
    zn.graph.offset[zones] = zones;
    // Двухуровневая таблица печётся штатным бейком (для 2 связных зон = {0, 1, 1, 0}).
    bake_zone_dist(zn.graph, zn.dist);
    zn.flow.planes = 1;
    zn.flow.dir.assign(kMacroCells, flowByte);
}

// Объявить одну кубическую комнату со спросом по одному глаголу.
inline RoomId declare_cube(FloorRooms& fr, int x, int y, int z, int side,
                           VerbId verb, std::int16_t amount) {
    std::int16_t declared[kVerbCount] = {};
    declared[verb] = amount;
    const RoomBox box{static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y),
                      static_cast<std::uint8_t>(z), static_cast<std::uint8_t>(side),
                      static_cast<std::uint8_t>(side), static_cast<std::uint8_t>(side)};
    return room_declare(fr, &box, 1, /*tags=*/0, /*owner=*/0, declared);
}

} // namespace place_suite

static void test_place_demand_from_needs() {
    using namespace place_suite;

    CHECK(kVerbNeedMask[kVerbSleep] == NeedSleep);
    CHECK(kVerbNeedMask[kVerbEat] == NeedFood);
    CHECK(kVerbNeedMask[kVerbDrink] == NeedWater);
    CHECK(kVerbNeedMask[kVerbToilet] == (NeedPee | NeedPoo));
    CHECK(kVerbDemandFloorE3[kVerbWander] == kDemandWanderFloor);
}

namespace place_suite {
static PlaceTick serve_then_place(Registry& reg, NpcPool& pool, FloorRooms& fr,
                                  std::uint64_t tick, const ZoneNav& zones,
                                  ServeTick& srv) {
    serve_step(ServeCtx{reg, pool, fr, nullptr, tick}, kLayer, srv);
    return place_errand_step(reg, pool, fr, kLayer, 0.0, tick, nullptr, &zones,
                             &srv);
}
} // namespace place_suite

static void test_place_errand_walks() {
    using namespace place_suite;
    Registry reg;
    NpcPool pool;
    pool.init();
    FloorRooms fr;
    rooms_reset(fr);
    ZoneNav zones;

    // Спальня в восьми клетках по +x от тела.
    const int bx = 40, by = 40, bz = 40;
    const RoomId home = declare_cube(fr, bx + 8, by, bz, 1, kVerbSleep, 30);
    CHECK(home != kNoRoom);
    // Зона тела — ВТОРАЯ, зона цели совпадает с номером комнаты (см. довод у
    // фикстуры). Граница между телом (x=40) и спальней (x=48).
    const RoomId bodyZone = static_cast<RoomId>(2);
    const int boundary = 44;

    NpcId id = 0;
    const Entity e = make_body(reg, pool, bx, by, bz, id);
    set_needs_sleepy(pool, id);
    CHECK(ai_init(reg, kLayer) == 1);

    const PlaceTick none =
        place_errand_step(reg, pool, fr, kLayer, 0.0, /*tick=*/0, nullptr, &zones);
    CHECK(none.considered == 0);
    CHECK(none.walking == 0);
    CHECK(live_claim(reg, e, 0) == nullptr);
    const GuideTick noneGuide = guide_step(reg, zones, kLayer, /*tick=*/0, nullptr, nullptr);
    CHECK(guide_writes(noneGuide) == 0);
    CHECK(reg.get<Velocity>(e).v.x == kSentX);
    CHECK(reg.get<Velocity>(e).v.y == kSentY);

    constexpr std::uint64_t kWalkTick = 1;
    arm_zones_errand(zones, boundary, bodyZone, home);
    const PlaceTick walk =
        place_errand_step(reg, pool, fr, kLayer, 0.0, kWalkTick, nullptr, &zones);
    CHECK(walk.considered == 1);
    CHECK(walk.picked == 1);
    CHECK(walk.walking == 1);
    CHECK(walk.arrived == 0);
    CHECK(walk.unreachable == 0);
    CHECK(walk.offnav == 0);
    // Прибор прогресса: расстояние в ЗОНАХ посчитано по ведомому телу.
    CHECK(walk.zoneDistBodies == 1);
    CHECK(walk.zoneDistSum == 1);
    // Цена запроса — ЧИСЛО: суждения были, и их меньше, чем бинов тора.
    CHECK(walk.judged >= 1);
    CHECK(walk.bins >= 1);
    CHECK(walk.bins < kRoomBinCount);
    CHECK(reg.get<ErrandPlan>(e).room == home);
    CHECK(reg.get<ErrandPlan>(e).picks == 1);
    const Steer* claim = live_claim(reg, e, kWalkTick);
    CHECK(claim != nullptr);
    CHECK(claim->rank == SteerRank::Errand);
    CHECK(claim->target.kind == TargetKind::Zone);
    CHECK(claim->target.zone == home);
    CHECK(std::fabs(claim->target.speed - kErrandSpeed) < 1e-4f);
    CHECK(reg.get<Velocity>(e).v.x == kSentX);
    CHECK(reg.get<Velocity>(e).v.y == kSentY);
    CHECK(steer_claimed_by_stronger(reg, e, SteerRank::Walk, kWalkTick));
    CHECK(!steer_claimed_by_stronger(reg, e, SteerRank::Errand, kWalkTick));
    CHECK(!steer_claimed_by_stronger(reg, e, SteerRank::Flee, kWalkTick));
    // ...и живёт заявка ОДИН ТИК: на следующем её уже нет, то есть тело
    // достанется слабейшему заявителю, а не поедет прошлым решением.
    CHECK(!steer_claim_live(*claim, kWalkTick + 1));

    // СКОРОСТЬ ПОЯВЛЯЕТСЯ ТОЛЬКО ПОСЛЕ ЕДИНСТВЕННОГО ПИСАТЕЛЯ, И РОВНО ОДНА.
    const GuideTick walkGuide = guide_step(reg, zones, kLayer, kWalkTick, nullptr, nullptr);
    CHECK(walkGuide.led == 1);
    CHECK(walkGuide.held == 0);
    CHECK(rank_writes(walkGuide, SteerRank::Errand) == 1);
    CHECK(guide_writes(walkGuide) == 1);
    // Самопроверка прохода: заявка этого тика, байты понятны, цель РАЗРЕШИЛАСЬ
    // (заявитель проверял исполнимость той же дверью и на тех же входах).
    CHECK(walkGuide.stale == 0);
    CHECK(walkGuide.bogus == 0);
    CHECK(walkGuide.unresolved == 0);
    CHECK(walkGuide.foreign == 0);
    const Velocity& v = reg.get<Velocity>(e);
    CHECK(v.v.x > 0.0f);                       // идёт К комнате, а не от неё
    CHECK(std::fabs(v.v.x - kErrandSpeed) < 1e-4f); // шагом дела, не бегства
    CHECK(std::fabs(v.v.y) < 1e-6f);
    CHECK(v.v.y != kSentY);

    // ВТОРОЙ ТИК ПО УЖЕ ВЫБРАННОЙ ЦЕЛИ — пере-выбора нет, ведёт тем же шагом.
    constexpr std::uint64_t kStepTick = 2;
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    const PlaceTick step =
        place_errand_step(reg, pool, fr, kLayer, 0.0, kStepTick, nullptr, &zones);
    CHECK(step.walking == 1);
    CHECK(step.picked == 0); // цель уже выбрана — пере-выбора не было
    CHECK(reg.get<Velocity>(e).v.x == kSentX); // и снова: заявитель не пишет
    const GuideTick stepGuide = guide_step(reg, zones, kLayer, kStepTick, nullptr, nullptr);
    CHECK(rank_writes(stepGuide, SteerRank::Errand) == 1);
    CHECK(guide_writes(stepGuide) == 1);
    CHECK(stepGuide.stale == 0); // заявка ЭТОГО тика, а не прошлого
    CHECK(std::fabs(reg.get<Velocity>(e).v.x - kErrandSpeed) < 1e-4f);

    constexpr std::uint64_t kStepUpTick = 3;
    arm_zones_errand(zones, boundary, bodyZone, home, /*flowByte=*/5); // +z
    zones.part.at[macro_index(wrap_macro(bx), wrap_macro(by), wrap_macro(bz + 1))] =
        home;
    CHECK(steer_climbs(reg, e)); // житель лезет с рождения
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    const PlaceTick stepup =
        place_errand_step(reg, pool, fr, kLayer, 0.0, kStepUpTick, nullptr, &zones);
    CHECK(stepup.walking == 1);
    CHECK(stepup.idle == 0);
    CHECK(stepup.unreachable == 0);
    CHECK(reg.get<ErrandPlan>(e).room == home); // цель НЕ потеряна
    const Steer* upClaim = live_claim(reg, e, kStepUpTick);
    CHECK(upClaim != nullptr && upClaim->target.kind == TargetKind::Zone);
    const GuideTick stepupGuide =
        guide_step(reg, zones, kLayer, kStepUpTick, nullptr, nullptr);
    CHECK(stepupGuide.climbUp == 1);
    CHECK(guide_writes(stepupGuide) == 1);
    CHECK(reg.get<Climb>(e).up);                 // «лезь вверх, пока касаешься»
    CHECK(reg.get<Climb>(e).drive == kErrandSpeed); // замысел — своя скорость
    CHECK(reg.get<Velocity>(e).v.x == 0.0f);     // держаться, а не идти
    CHECK(reg.get<Velocity>(e).v.y == 0.0f);

    const ErrandPlan keep = reg.get<ErrandPlan>(e);
    const float grip = reg.get<Climb>(e).grip;
    reg.get<Climb>(e).grip = 0.0f;
    reg.get<Climb>(e).up = false;
    reg.remove<Steer>(e);
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    const PlaceTick noClimb =
        place_errand_step(reg, pool, fr, kLayer, 0.0, kStepUpTick, nullptr, &zones);
    CHECK(noClimb.walking == 0);
    CHECK(noClimb.idle == 1);
    CHECK(noClimb.unreachable == 1);              // шаг этому телу неисполним
    CHECK(reg.get<ErrandPlan>(e).room == kNoRoom); // цель СНЯТА — не стоять вечно
    CHECK(live_claim(reg, e, kStepUpTick) == nullptr);
    CHECK(reg.get<Velocity>(e).v.x == kSentX);    // заявитель не пишет
    reg.get<ErrandPlan>(e) = keep;
    room_occupant_add(fr, home, +1);
    reg.get<Climb>(e).grip = grip;

    constexpr std::uint64_t kOffnavTick = 4;
    arm_zones_errand(zones, boundary, bodyZone, home);
    zones.part.at[macro_index(wrap_macro(bx), wrap_macro(by), wrap_macro(bz))] =
        kNoRoom;
    for (int d = 0; d < 6; ++d)
        zones.part.at[macro_index(wrap_macro(bx + nav::kNavDir[d][0]),
                                  wrap_macro(by + nav::kNavDir[d][1]),
                                  wrap_macro(bz + nav::kNavDir[d][2]))] = kNoRoom;
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    const PlaceTick off =
        place_errand_step(reg, pool, fr, kLayer, 0.0, kOffnavTick, nullptr, &zones);
    CHECK(off.offnav == 1);
    CHECK(off.walking == 0);
    CHECK(reg.get<ErrandPlan>(e).room == home); // цель НЕ потеряна
    CHECK(live_claim(reg, e, kOffnavTick) == nullptr); // заявки нет — ведёт вандер
    CHECK(!steer_claimed_by_stronger(reg, e, SteerRank::Walk, kOffnavTick));
    const GuideTick offGuide = guide_step(reg, zones, kLayer, kOffnavTick, nullptr, nullptr);
    CHECK(guide_writes(offGuide) == 0);
    CHECK(reg.get<Velocity>(e).v.x == kSentX);  // и тело не тронуто
    CHECK(reg.get<Velocity>(e).v.y == kSentY);

    constexpr std::uint64_t kFleeTick = 5;
    arm_zones_errand(zones, boundary, bodyZone, home);
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    CHECK(steer_claim(reg, e, kFleeTick, SteerRank::Flee,
                      target_dir(vec3{-1.0f, 0.0f, 0.0f}, kFleeSpeed)));
    const PlaceTick owned =
        place_errand_step(reg, pool, fr, kLayer, 0.0, kFleeTick, nullptr, &zones);
    CHECK(owned.considered == 0);
    CHECK(reg.get<ErrandPlan>(e).room == home); // цель дела не потеряна
    CHECK(reg.get<Velocity>(e).v.x == kSentX);  // заявитель не пишет и здесь
    const Steer* fleeClaim = live_claim(reg, e, kFleeTick);
    CHECK(fleeClaim != nullptr);
    CHECK(fleeClaim->rank == SteerRank::Flee);
    CHECK(fleeClaim->target.kind == TargetKind::Dir);
    const GuideTick fleeGuide = guide_step(reg, zones, kLayer, kFleeTick, nullptr, nullptr);
    CHECK(rank_writes(fleeGuide, SteerRank::Flee) == 1);
    CHECK(rank_writes(fleeGuide, SteerRank::Errand) == 0);
    CHECK(guide_writes(fleeGuide) == 1);
    CHECK(std::fabs(reg.get<Velocity>(e).v.x + kFleeSpeed) < 1e-4f); // УВЕЛИ
    CHECK(std::fabs(reg.get<Velocity>(e).v.y) < 1e-6f);

    constexpr std::uint64_t kLostTick = 6;
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    zones.flow.dir.assign(kMacroCells, kZoneFlowNone);
    const PlaceTick lost =
        place_errand_step(reg, pool, fr, kLayer, 0.0, kLostTick, nullptr, &zones);
    CHECK(lost.unreachable == 1);
    CHECK(lost.walking == 0);
    CHECK(reg.get<ErrandPlan>(e).room == kNoRoom);
    CHECK(live_claim(reg, e, kLostTick) == nullptr);
    const GuideTick lostGuide = guide_step(reg, zones, kLayer, kLostTick, nullptr, nullptr);
    CHECK(guide_writes(lostGuide) == 0);
    CHECK(lostGuide.unresolved == 0);
    CHECK(lostGuide.stale == 1); // прошлая заявка БЕГСТВА тоже не исполняется
    CHECK(reg.get<Velocity>(e).v.x == kSentX);
    CHECK(reg.get<Velocity>(e).v.y == kSentY);

    constexpr std::uint64_t kArriveTick = 7;
    arm_zones_errand(zones, boundary, bodyZone, home);
    reg.get<ErrandPlan>(e).room = home;
    reg.get<ErrandPlan>(e).nextPickAt = 0.0f;
    reg.get<Transform>(e).pos =
        vec3{cell_centre(bx + 8), cell_centre(by), cell_centre(bz)};
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    ServeTick arriveServe{};
    const PlaceTick arrive =
        serve_then_place(reg, pool, fr, kArriveTick, zones, arriveServe);
    CHECK(arrive.arrived == 1);
    CHECK(arrive.walking == 0);
    CHECK(arrive.serving == 1);
    CHECK(reg.get<ErrandPlan>(e).room == kNoRoom);
    // ДЕРЖАТЬ — ЭТО ЦЕЛЬ `Hold` РАНГОМ ДЕЛА. Прежде это был забор своего токена
    // плюс обнуление скорости своей рукой — то есть ВТОРОЙ писатель.
    const Steer* holdClaim = live_claim(reg, e, kArriveTick);
    CHECK(holdClaim != nullptr);
    CHECK(holdClaim->rank == SteerRank::Errand);
    CHECK(holdClaim->target.kind == TargetKind::Hold);
    CHECK(reg.get<Velocity>(e).v.x == kSentX); // сам проход скорости не трогал
    CHECK(reg.get<Velocity>(e).v.y == kSentY);
    const GuideTick holdGuide = guide_step(reg, zones, kLayer, kArriveTick, nullptr, nullptr);
    CHECK(holdGuide.held == 1);
    CHECK(holdGuide.led == 0);
    CHECK(rank_writes(holdGuide, SteerRank::Errand) == 1);
    CHECK(guide_writes(holdGuide) == 1);
    CHECK(holdGuide.stale == 0 && holdGuide.bogus == 0);
    CHECK(reg.get<Velocity>(e).v.x == 0.0f); // держат, а не отпускают
    CHECK(reg.get<Velocity>(e).v.y == 0.0f);
    // ...и это именно СОН, а не «что-нибудь»: строка действия берётся из
    // обратного индекса таблицы, а не из головы теста.
    CHECK(arriveServe.began == 1);
    CHECK(arriveServe.byVerb[kVerbSleep] == 1);
    CHECK(acting_what(reg.get<Acting>(e), ActSlot::Body, kArriveTick) ==
          kVerbAction[kVerbSleep]);
    CHECK(kActionDurMs[kVerbAction[kVerbSleep]] > 0u); // посылка стенда

    CHECK(!steer_claimed_by_stronger(reg, e, SteerRank::Errand, kArriveTick));
    ServeTick sameTickServe{};
    const PlaceTick sameTick =
        serve_then_place(reg, pool, fr, kArriveTick, zones, sameTickServe);
    CHECK(sameTickServe.broke == 0);
    CHECK(sameTickServe.holding == 1);
    CHECK(sameTickServe.began == 0);
    CHECK(sameTick.serving == 1);
    CHECK(acting_busy(reg.get<Acting>(e), ActSlot::Body, kArriveTick));

    // ...И НИ НА КАКОМ ДАЛЬНЕЙШЕМ ТИКЕ ТОЖЕ: следующий тик, заявка прошлого
    // снята сроком, окно держат заново.
    constexpr std::uint64_t kSecondTick = 8;
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    ServeTick secondServe{};
    const PlaceTick second =
        serve_then_place(reg, pool, fr, kSecondTick, zones, secondServe);
    CHECK(second.serving == 1);
    CHECK(secondServe.holding == 1);
    CHECK(secondServe.broke == 0);
    CHECK(secondServe.began == 0); // окно монотонно: второго начала нет
    CHECK(acting_busy(reg.get<Acting>(e), ActSlot::Body, kSecondTick));
    // Держат КАЖДЫЙ тик, а не один раз на входе: заявка стояния подаётся
    // заново, и ноль пишется заново.
    const Steer* holdAgain = live_claim(reg, e, kSecondTick);
    CHECK(holdAgain != nullptr);
    CHECK(holdAgain->target.kind == TargetKind::Hold);
    const GuideTick secondGuide =
        guide_step(reg, zones, kLayer, kSecondTick, nullptr, nullptr);
    CHECK(secondGuide.held == 1);
    CHECK(rank_writes(secondGuide, SteerRank::Errand) == 1);
    CHECK(reg.get<Velocity>(e).v.x == 0.0f);
    CHECK(reg.get<Velocity>(e).v.y == 0.0f);

    constexpr std::uint64_t kThreatTick = 9;
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    CHECK(steer_claim(reg, e, kThreatTick, SteerRank::Flee,
                      target_dir(vec3{0.0f, 1.0f, 0.0f}, kFleeSpeed)));
    ServeTick threatServe{};
    serve_then_place(reg, pool, fr, kThreatTick, zones, threatServe);
    CHECK(threatServe.broke == 1);
    CHECK(!acting_busy(reg.get<Acting>(e), ActSlot::Body, kThreatTick));
    const float sleptAtThreat = pool.needs(id).sleep;
    CHECK(sleptAtThreat > 0.0f);
    CHECK(sleptAtThreat < 1.0f); // один квант из ~11 тысяч, а не окно
    const GuideTick threatGuide =
        guide_step(reg, zones, kLayer, kThreatTick, nullptr, nullptr);
    CHECK(rank_writes(threatGuide, SteerRank::Flee) == 1);
    CHECK(rank_writes(threatGuide, SteerRank::Errand) == 0);
    CHECK(guide_writes(threatGuide) == 1);
    CHECK(std::fabs(reg.get<Velocity>(e).v.y - kFleeSpeed) < 1e-4f);

    reg.get<ErrandPlan>(e).room = kNoRoom;
    reg.get<ErrandPlan>(e).nextPickAt = 0.0f;
    ServeTick lateBegin{};
    serve_then_place(reg, pool, fr, /*tick=*/10, zones, lateBegin);
    CHECK(lateBegin.began == 1);
    const std::uint16_t dur =
        act_slot(reg.get<Acting>(e), ActSlot::Body).durTicks;
    CHECK(dur > 1);
    const std::uint64_t kLateThreatTick = 10u + static_cast<std::uint64_t>(dur);
    CHECK(steer_claim(reg, e, kLateThreatTick, SteerRank::Flee,
                      target_dir(vec3{0.0f, 1.0f, 0.0f}, kFleeSpeed)));
    ServeTick lateThreat{};
    serve_then_place(reg, pool, fr, kLateThreatTick, zones, lateThreat);
    CHECK(lateThreat.broke == 1);
    // ...и дальше его не кормит НИКОГДА: сколько ни опрашивай, бар не поехал.
    ServeTick afterThreat{};
    serve_then_place(reg, pool, fr,
                     /*tick=*/10u + static_cast<std::uint64_t>(dur) * 2u, zones,
                     afterThreat);
    CHECK(afterThreat.applied == 0);
    // Окно, не отданное к угрозе, после неё не отдаётся: бар стоит там же, где
    // его оставила первая угроза (это окно опросов не видело вовсе).
    CHECK(pool.needs(id).sleep == sleptAtThreat);
    CHECK(afterThreat.began == 1);

    reg.remove<Acting>(e);
    set_needs_satisfied(pool, id);
    reg.get<ErrandPlan>(e).nextPickAt = 0.0f;
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    const std::uint64_t kCalmTick = 10u + static_cast<std::uint64_t>(dur) * 3u;
    ServeTick calmServe{};
    const PlaceTick calm =
        serve_then_place(reg, pool, fr, kCalmTick, zones, calmServe);
    CHECK(calm.considered == 1);
    CHECK(calm.picked == 0);
    CHECK(calm.walking == 0);
    CHECK(calm.serving == 0);
    CHECK(calm.idle == 1);
    CHECK(calmServe.began == 0);
    CHECK(calmServe.nothing == 1);
    CHECK(live_claim(reg, e, kCalmTick) == nullptr);
    const GuideTick calmGuide = guide_step(reg, zones, kLayer, kCalmTick, nullptr, nullptr);
    CHECK(guide_writes(calmGuide) == 0);
    CHECK(reg.get<Velocity>(e).v.x == kSentX);
    CHECK(reg.get<Velocity>(e).v.y == kSentY);

    set_needs_sleepy(pool, id);
    reg.get<Transform>(e).pos = vec3{cell_centre(bx), cell_centre(by), cell_centre(bz)};
    reg.get<ErrandPlan>(e).room = kNoRoom;
    reg.get<ErrandPlan>(e).nextPickAt = 1000.0f;
    const std::uint64_t kEarlyTick = 10u + static_cast<std::uint64_t>(dur) * 4u;
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    ServeTick earlyServe{};
    const PlaceTick early =
        serve_then_place(reg, pool, fr, kEarlyTick, zones, earlyServe);
    CHECK(early.picked == 0);
    CHECK(early.judged == 0); // ни одной комнаты не суждено — запрос не звали
    CHECK(early.idle == 1);
    CHECK(earlyServe.began == 0);
    CHECK(earlyServe.corridor == 1);
    // Тело без цели и без деяния — снова ничьё: ни заявки, ни записи.
    CHECK(live_claim(reg, e, kEarlyTick) == nullptr);
    const GuideTick earlyGuide = guide_step(reg, zones, kLayer, kEarlyTick, nullptr, nullptr);
    CHECK(guide_writes(earlyGuide) == 0);
    CHECK(reg.get<Velocity>(e).v.x == kSentX);

    const std::uint64_t kHumanTick = 10u + static_cast<std::uint64_t>(dur) * 5u;
    reg.get<ErrandPlan>(e).nextPickAt = 0.0f;
    reg.emplace<Controller>(e);
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    const PlaceTick human =
        place_errand_step(reg, pool, fr, kLayer, 0.0, kHumanTick,
                          nullptr, &zones);
    CHECK(human.considered == 0);
    CHECK(live_claim(reg, e, kHumanTick) == nullptr);
    CHECK(reg.get<Velocity>(e).v.x == kSentX);
    reg.remove<Controller>(e);
}

static void test_place_one_velocity_write_per_tick() {
    using namespace place_suite;
    Registry reg;
    NpcPool pool;
    pool.init();
    FloorRooms fr;
    rooms_reset(fr);
    ZoneNav zones;
    MacroGrid grid;

    const int bx = 40, by = 40, bz = 40;
    const RoomId home = declare_cube(fr, bx + 8, by, bz, 1, kVerbSleep, 30);
    CHECK(home != kNoRoom);
    const RoomId bodyZone = static_cast<RoomId>(2);
    const int boundary = 44;

    NpcId id = 0;
    const Entity e = make_body(reg, pool, bx, by, bz, id);
    set_needs_sleepy(pool, id);
    CHECK(ai_init(reg, kLayer) == 1);
    CHECK(wander_init(reg, kLayer) == 1);
    CHECK(reg.all_of<WanderTarget>(e));
    arm_zones_errand(zones, boundary, bodyZone, home);

    constexpr std::uint64_t kTick = 1;
    reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
    const PatrolTick pt = ai_patrol_step(reg, zones, kLayer, nullptr, kTick);
    const PlaceTick et =
        place_errand_step(reg, pool, fr, kLayer, 0.0, kTick, nullptr, &zones);
    const WanderTick wt =
        wander_step(reg, grid, pool, zones, kLayer, kTick, nullptr);
    CHECK(pt.walking == 0);
    CHECK(pt.considered == 0);
    CHECK(et.walking == 1);
    // Прогулка уступила ПО РАНГУ, а не по стаггеру: вопрос о ранге стоит ДО
    // стаггера, поэтому тело не попало даже в знаменатель.
    CHECK(wt.considered == 0);
    CHECK(wt.walking == 0);
    // (а) НИ ОДИН ЗАЯВИТЕЛЬ НЕ НАПИСАЛ НИ БАЙТА.
    CHECK(reg.get<Velocity>(e).v.x == kSentX);
    CHECK(reg.get<Velocity>(e).v.y == kSentY);

    // (б) ПИСАТЕЛЬ ПИШЕТ РОВНО РАЗ, И ПИШЕТ ЗАЯВКУ ДЕЛА.
    const GuideTick g = guide_step(reg, zones, kLayer, kTick, nullptr, nullptr);
    CHECK(guide_writes(g) == 1);
    CHECK(rank_writes(g, SteerRank::Errand) == 1);
    CHECK(rank_writes(g, SteerRank::Walk) == 0);
    CHECK(rank_writes(g, SteerRank::Patrol) == 0);
    CHECK(rank_writes(g, SteerRank::Flee) == 0);
    CHECK(g.led == 1);
    CHECK(g.held == 0); // ВЕДЁТ, а не держит: слабая заявка не легла поверх
    CHECK(g.stale == 0 && g.bogus == 0 && g.unresolved == 0 && g.foreign == 0);
    CHECK(std::fabs(reg.get<Velocity>(e).v.x - kErrandSpeed) < 1e-4f);
    CHECK(std::fabs(reg.get<Velocity>(e).v.y) < 1e-6f);

    set_needs_satisfied(pool, id);
    reg.get<ErrandPlan>(e).room = kNoRoom;
    reg.get<ErrandPlan>(e).nextPickAt = 0.0f;
    std::uint32_t walkWrites = 0;
    std::uint32_t errandWrites = 0;
    std::uint32_t quietTicks = 0;
    for (std::uint64_t k = 0; k < kWanderPeriod; ++k) {
        const std::uint64_t tk = 100u + k;
        reg.get<Velocity>(e).v = vec3{kSentX, kSentY, 0.0f};
        place_errand_step(reg, pool, fr, kLayer, 0.0, tk, nullptr, &zones);
        wander_step(reg, grid, pool, zones, kLayer, tk, nullptr);
        CHECK(reg.get<Velocity>(e).v.x == kSentX);
        CHECK(reg.get<Velocity>(e).v.y == kSentY);
        const GuideTick gk = guide_step(reg, zones, kLayer, tk, nullptr, nullptr);
        CHECK(guide_writes(gk) <= 1); // одна запись на тик, КАЖДЫЙ тик
        walkWrites += rank_writes(gk, SteerRank::Walk);
        errandWrites += rank_writes(gk, SteerRank::Errand);
        if (guide_writes(gk) == 0) {
            ++quietTicks;
            // Тела без заявки проход не касается: прошлая скорость, ноль
            // записей — тот же исход, что при пропуске по стаггеру.
            CHECK(reg.get<Velocity>(e).v.x == kSentX);
            CHECK(reg.get<Velocity>(e).v.y == kSentY);
        } else {
            CHECK(reg.get<Velocity>(e).v.x != kSentX ||
                  reg.get<Velocity>(e).v.y != kSentY);
        }
    }
    CHECK(walkWrites == 1);   // прогулка ведёт это тело — ровно раз за период
    CHECK(errandWrites == 0); // а дело сытому телу заявки не подаёт
    CHECK(quietTicks == kWanderPeriod - 1);
}

static void test_place_room_capacity_and_crowd() {
    using namespace place_suite;
    CHECK(kRoomBodiesPerCell ==
          (kSubDim / kBodyClearanceSub) * (kSubDim / kBodyClearanceSub));

    FloorRooms fr;
    rooms_reset(fr);
    // Комната A (ближе: 2 клетки от тела) и комната B (дальше: 6 клеток),
    // обе 1x1x1 (cells == 1, capacity == kRoomBodiesPerCell == 4) со сном 30.
    const int bx = 40, by = 40, bz = 40;
    const RoomId roomA = declare_cube(fr, bx + 2, by, bz, 1, kVerbSleep, 30);
    const RoomId roomB = declare_cube(fr, bx + 6, by, bz, 1, kVerbSleep, 30);
    CHECK(roomA == 1 && roomB == 2);
    const std::uint32_t capA = fr.room_capacity(roomA);
    CHECK(capA == kRoomBodiesPerCell);

    room_occupant_add(fr, roomA, static_cast<int>(capA - 1));
    room_occupant_add(fr, roomA, 1);
    CHECK(room_occupants(fr, roomA) == capA);

    // 2) Сквозная проверка через `place_errand_step` с реальной толпой тел:
    // три зоны нава (1 = A, 2 = B, 3 = коридор, из которого доступны обе).
    ZoneNav zones;
    constexpr std::uint32_t kZones = 3;
    zones.part.zones = kZones;
    zones.part.at.assign(kMacroCells, static_cast<RoomId>(3));
    zones.part.cells = static_cast<std::uint32_t>(kMacroCells);
    zones.part.at[macro_index(bx + 2, by, bz)] = roomA;
    zones.part.at[macro_index(bx + 6, by, bz)] = roomB;
    zones.graph.zones = kZones;
    // Граф: зона 1 <-> 3, зона 2 <-> 3, зона 3 -> {1, 2}.
    zones.graph.offset = {0u, 1u, 2u, 4u};
    zones.graph.nbr = {static_cast<RoomId>(3), static_cast<RoomId>(3),
                       roomA, roomB};
    bake_zone_dist(zones.graph, zones.dist);
    zones.flow.planes = 2;
    zones.flow.dir.assign(kMacroCells * 2u, static_cast<std::uint8_t>(1)); // +x

    // Сцена А: capA тел уже стоят в комнате A, одно новое тело в коридоре.
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        rooms_occupants_clear(fr);
        for (std::uint32_t i = 0; i < capA; ++i) {
            NpcId nid = 0;
            const Entity e = make_body(reg, pool, bx + 2, by, bz, nid);
            set_needs_sleepy(pool, nid);
            (void)e;
        }
        NpcId walkerId = 0;
        const Entity walker = make_body(reg, pool, bx, by, bz, walkerId);
        set_needs_sleepy(pool, walkerId);
        CHECK(ai_init(reg, kLayer) == static_cast<std::uint32_t>(capA + 1));

        const PlaceTick pt =
            place_errand_step(reg, pool, fr, kLayer, 0.0, /*tick=*/1, nullptr, &zones);
        CHECK(pt.picked == 1);
        CHECK(reg.get<ErrandPlan>(walker).room == roomB);
    }

    // Сцена Б: 2 * capA сонных тел стоят в коридоре при пустых A и B.
    // За один тик ровно capA тел выбирают A и capA тел выбирают B.
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        rooms_occupants_clear(fr);
        std::vector<Entity> walkers;
        for (std::uint32_t i = 0; i < capA * 2u; ++i) {
            NpcId nid = 0;
            const Entity e = make_body(reg, pool, bx, by, bz, nid);
            set_needs_sleepy(pool, nid);
            walkers.push_back(e);
        }
        CHECK(ai_init(reg, kLayer) == static_cast<std::uint32_t>(capA * 2u));

        const PlaceTick pt =
            place_errand_step(reg, pool, fr, kLayer, 0.0, /*tick=*/1, nullptr, &zones);
        CHECK(pt.picked == capA * 2u);
        std::uint32_t pickedA = 0, pickedB = 0;
        for (Entity e : walkers) {
            const RoomId r = reg.get<ErrandPlan>(e).room;
            if (r == roomA) ++pickedA;
            else if (r == roomB) ++pickedB;
        }
        CHECK(pickedA == capA);
        CHECK(pickedB == capA);
        CHECK(room_occupants(fr, roomA) == capA);
        CHECK(room_occupants(fr, roomB) == capA);
    }
}

static void test_place_target_anchor_support_and_isotropy() {
    using namespace place_suite;
    // 1) Центр бокса = дыра в полу, сосед справа = колонна: `rooms_bake_anchors`
    // выбирает живую опору с боковым выходом и SubVoxelAnchor, не центр.
    World w;
    for (int y = 30; y < 35; ++y)
        for (int x = 30; x < 35; ++x)
            w.grid().fill_cell(x, y, 9, material_row("concrete"));
    w.grid().clear_cell(32, 32, 9);                // дыра ровно в центре бокса
    w.grid().fill_cell(33, 32, 10, material_row("concrete"));  // колонна в (33,32,10)

    FloorRooms fr;
    rooms_reset(fr);
    std::int16_t dBed[kVerbCount] = {};
    dBed[kVerbSleep] = 30;
    const RoomBox rbox{30, 30, 10, 5, 5, 3};
    const RoomId home = room_declare(fr, &rbox, 1, 0, 1, dBed);
    CHECK(home != kNoRoom);
    rooms_bake_anchors(fr, w);
    CHECK(fr.boxAnchors.size() == 1u);
    CHECK(fr.boxAnchors[0].valid == 1u);
    CHECK(anchor_alive(w, fr.boxAnchors[0].support));
    CHECK(surface_face_at(w.grid(), fr.boxAnchors[0].support.cx,
                          fr.boxAnchors[0].support.cy,
                          fr.boxAnchors[0].support.cz,
                          fr.boxAnchors[0].support.face)
              .columns >= 16u);
}

static void test_place_all() {
    test_place_demand_from_needs();
    test_place_errand_walks();
    test_place_one_velocity_write_per_tick();
    test_place_room_capacity_and_crowd();
    test_place_target_anchor_support_and_isotropy();
}
