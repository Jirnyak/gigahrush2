#include "game/floor_stream.h"

#include "game/faction.h"
#include "game/needs.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

#include "core/rng.h"
#include "ecs/components.h"
#include "game/embody.h"
#include "game/embody_player.h"
#include "game/floor_gen.h"
#include "game/mob_spawn.h"
#include "world/floor_awaken.h"
#include "game/settle.h"
#include "sim/physics.h"
#include "world/stain.h"

namespace giga::game {

namespace {

void scrub_world_slot(World& w) {
    if (SubField<StainRGB>* st = w.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    w.masks().clear_all();
}

} // namespace

void FloorStreamer::init(LevelStack& stack, FloorColumn& column, int keepRadius) {
    column_ = &column;
    constexpr int kMaxKeepRadius = (kMaxModules - 2) / 2;
    keepRadius_ = std::clamp(keepRadius, 0, kMaxKeepRadius);
    const int slots = 2 * keepRadius_ + 2;
    prebuildBake_.reset();
    prebuildZones_.reset();
    prebuildPoints_.reset();
    prebuildModule_ = kInvalidModule;
    prebuildNumber_ = FloorRegistry::kNoFloor;
    prebuildSlot_ = kInvalidLayer;
    prebuildWorldMs_ = 0.0f;
    diag_ = StreamerDiagnostics{};
    freeSlots_.clear();
    for (int i = 0; i < slots; ++i) freeSlots_.push_back(stack.push_layer());
}

LayerId FloorStreamer::alloc_slot() {
    if (freeSlots_.empty()) return kInvalidLayer;
    LayerId s = freeSlots_.back();
    freeSlots_.pop_back();
    return s;
}

void FloorStreamer::free_slot(LayerId slot) {
    if (slot == kInvalidLayer) return;
    if (std::find(freeSlots_.begin(), freeSlots_.end(), slot) !=
        freeSlots_.end()) {
        ++diag_.duplicateSlotFrees;
        std::fprintf(stderr,
                     "[floor_stream] WARN duplicate free_slot(%u) ignored\n",
                     slot);
        return;
    }
    freeSlots_.push_back(slot);
}

std::unique_ptr<FloorRooms> FloorStreamer::declare_zones(
    const World& world, SpawnPoints& points, int number, FloorKind kind,
    std::uint32_t seed) const {
    auto zones = std::make_unique<FloorRooms>();
    rooms_build(*zones, points, world, number, kind, seed);
    return zones;
}

void FloorStreamer::embody_crowd(Registry& ecs, NpcPool& pool, const World& world,
                                 const FloorRooms& zones,
                                 const SpawnPoints& points, int number,
                                 FloorRow& row, std::vector<Entity>& bodies,
                                 LayerId layer, NpcId& playerId,
                                 Entity& outPlayer, std::uint64_t tick) {
    // копия, не ссылка: set_floor свопом вынимает записи из этого ведра — обход по ссылке поехал бы
    const std::vector<NpcId> crowd =
        pool.floor_bucket(static_cast<std::int16_t>(number));

    NpcId designate = kInvalidNpc;
    if (playerId == kInvalidNpc && row.candidate != kInvalidHandle) {
        const NpcId stale = npc_handle_id(row.candidate);
        if (pool.handle_valid(row.candidate)) {
            designate = stale;
        } else {
            std::uint32_t best = 0xFFFFFFFFu;
            for (NpcId id : crowd) {
                if (id == stale) continue;      // the disqualified slot — see above
                if (pool.embodied(id)) continue;
                const std::uint32_t d = id > stale ? id - stale : stale - id;
                if (d < best || (d == best && id < designate)) {
                    best = d;
                    designate = id;
                }
            }
            if (designate != kInvalidNpc) row.candidate = pool.handle(designate);
        }
    }

    std::vector<NpcId> order;
    order.reserve(crowd.size());
    const bool needPlayer =
        playerId == kInvalidNpc && designate != kInvalidNpc &&
        !pool.embodied(designate) &&
        std::find(crowd.begin(), crowd.end(), designate) != crowd.end();
    if (needPlayer) {
        order.push_back(designate);
        // ГЕРОЙ НОВОЙ ИГРЫ — «СВОИ» (Ш3) ДО места: доселение судит хозяина
        // земли по фракции, и повторный вход обязан поставить героя туда же.
        pool.faction(designate) = kFactionOwn;
        pool.brain(designate) = kBrainOwn; // мозг героя — профиль «Своих»
    }
    for (NpcId id : crowd)
        if (!(needPlayer && id == designate)) order.push_back(id);
    std::sort(order.begin() + (needPlayer ? 1 : 0), order.end());

    std::uint32_t residentPoints = 0;
    for (std::uint32_t i = 0; i < points.count; ++i)
        if (points.at[i].who == SpawnWho::Resident) ++residentPoints;
    if (residentPoints != 0) {
        std::vector<NpcId> take;
        take.reserve(order.size());
        for (NpcId id : order)
            if (!pool.embodied(id) && id != playerId) take.push_back(id);
        EmbodyOrder eo;
        eo.seed = row.seed;
        eo.residents = take.data();
        eo.residentCount = static_cast<std::uint32_t>(take.size());
        if (needPlayer) {
            eo.seated = designate;
            eo.seatedBody = embody_as_player(ecs, pool, designate, layer);
        }
        const std::size_t before = bodies.size();
        const EmbodyCensus c = embody_points(ecs, &pool, &zones, world, layer, points,
                                             0, points.count, eo, tick, bodies);
        if (c.seatedPlaced) {
            playerId = designate;
            outPlayer = eo.seatedBody;
            needs_new_trip(pool, designate);
        }
        std::uint32_t standing = 0, hanging = 0, noSolid = 0;
        float maxM = 0.0f;
        for (std::size_t i = before; i < bodies.size(); ++i) {
            const int gap = support_gap_sub(world, ecs.get<const Transform>(bodies[i]).pos,
                                            ecs.get<const AABB>(bodies[i]).half);
            if (gap == 0) {
                ++standing;
            } else if (gap == kNoSupportSub) {
                ++noSolid;
            } else {
                ++hanging;
                const float m = static_cast<float>(gap) * kVoxelSize;
                if (m > maxM) maxM = m;
            }
        }
        std::fprintf(stderr,
                     "[voploshenie] этаж %d: тел %u, стоят %u, в воздухе %u (макс "
                     "%.2f м), без тверди под ногами %u | точек жителей %u, без "
                     "точки %u | земля: своя %u / ничья %u / чужая %u\n",
                     number, c.residents, standing, hanging,
                     static_cast<double>(maxM), noSolid, c.residentPoints,
                     c.noPoint, c.ownLand, c.neutralLand, c.otherLand);
        return;
    }

    Settlement settle;
    settle_begin(settle, world, zones);

    std::uint32_t censusBodies = 0, censusStanding = 0, censusVoid = 0;
    std::uint32_t censusDrop[4] = {0, 0, 0, 0}; // ≤1 м, ≤3 м, ≤10 м, выше
    float censusMaxM = 0.0f;
    bool cameraGiven = false;

    for (NpcId id : order) {
        if (pool.embodied(id)) continue;
        // игрока пропускаем явно: сейв снимает NpcEmbodied, тест выше его не отсеет — вышел бы клон
        if (id == playerId) continue;

        const bool asPlayer = needPlayer && !cameraGiven;
        const Entity e =
            embody_settled(ecs, pool, id, layer, settle, row.seed, asPlayer);
        if (e == entt::null) continue;
        if (asPlayer) {
            playerId = id;
            outPlayer = e;
            cameraGiven = true;
            if (id != designate) row.candidate = pool.handle(id);
            needs_new_trip(pool, id);
            pool.faction(id) = kFactionOwn;
            pool.brain(id) = kBrainOwn; // мозг «Своих»
        }
        bodies.push_back(e);

        ++censusBodies;
        const int gap = support_gap_sub(world, ecs.get<Transform>(e).pos,
                                        ecs.get<AABB>(e).half);
        if (gap == 0) {
            ++censusStanding;
        } else if (gap == kNoSupportSub) {
            ++censusVoid;
        } else {
            const float m = static_cast<float>(gap) * kVoxelSize;
            ++censusDrop[m <= 1.0f ? 0 : m <= 3.0f ? 1 : m <= 10.0f ? 2 : 3];
            if (m > censusMaxM) censusMaxM = m;
        }
    }
    if (censusBodies != 0 || settle.homeless != 0)
        std::fprintf(stderr,
                     "[voploshenie] этаж %d: тел %u, стоят %u, в воздухе %u "
                     "(до 1 м %u, до 3 м %u, до 10 м %u, выше %u; макс %.2f м), "
                     "без тверди под ногами %u | без места %u (остались на "
                     "числе), зон %zu, клеток перебрано %u | земля: своя %u / "
                     "нейтр %u / чужая %u, floor_standable %u, якорь %u\n",
                     number, censusBodies, censusStanding,
                     censusDrop[0] + censusDrop[1] + censusDrop[2] + censusDrop[3],
                     censusDrop[0], censusDrop[1], censusDrop[2], censusDrop[3],
                     static_cast<double>(censusMaxM), censusVoid,
                     settle.homeless, zones.size(), settle.probes,
                     settle.settledOwnOwner, settle.settledNeutral,
                     settle.settledOtherOwner, settle.settledFloorStandable,
                     settle.settledSubSupport);
}

void FloorStreamer::embody_mobs(Registry& ecs, const World& world, int number,
                                const FloorRow& row, const SpawnPoints& points,
                                std::vector<Entity>& bodies, LayerId layer,
                                std::uint64_t tick) {
    const std::size_t before = bodies.size();
    const EmbodyCensus c =
        embody_points(ecs, nullptr, nullptr, world, layer, points, 0, points.count,
                      EmbodyOrder{row.mobs, row.seed, row.tier}, tick, bodies);
    std::fprintf(stderr,
                 "[voploshenie] этаж %d: мобов в столбе %u, тир этажа %u, точек "
                 "мобов %u, воплощено %u, не влезло в габарит точки %u, без "
                 "точки %u; точек всего %u, отказов ёмкости %u\n",
                 number, row.mobs, static_cast<unsigned>(row.tier), c.mobPoints,
                 c.mobs, c.unfit, row.mobs - c.mobs - c.unfit, points.count,
                 points.refused);
    std::uint32_t byKind[kMobKindCount] = {};
    for (std::size_t i = before; i < bodies.size(); ++i)
        if (const MobRef* m = ecs.try_get<const MobRef>(bodies[i]))
            if (m->kind < kMobKindCount) ++byKind[m->kind];
    for (std::size_t k = 0; k < kMobKindCount; ++k)
        if (byKind[k] != 0)
            std::fprintf(stderr, "[voploshenie] этаж %d: %s тир %u — %u\n", number,
                         mob_token(static_cast<MobKind>(k)),
                         static_cast<unsigned>(kMobTable[k].tier), byKind[k]);
}

std::unique_ptr<AntourageBake> FloorStreamer::build_world_half(
    World& w, int number, FloorKind kind, std::uint32_t seed) const {
    const auto t0 = std::chrono::steady_clock::now();
    scrub_world_slot(w);
    floor_declare_rules(w, number, kind, seed);

    const auto t1 = std::chrono::steady_clock::now();
    const bool restored = restore_ && restore_(w, number);
    const auto t2 = std::chrono::steady_clock::now();
    if (!restored) {
        generate_floor(w, number, kind, seed);
        floor_apply_rules(w, number, kind, seed);
    }
    const auto t3 = std::chrono::steady_clock::now();
    const auto t4 = t3;

    const FloorAwakenStats awake = floor_awaken(w);
    const FloorFrontierStats frontier = floor_open_frontier(w);
    {
        auto ms = [](auto a, auto b) {
            return std::chrono::duration<double, std::milli>(b - a).count();
        };
        std::fprintf(stderr,
                     "[floor] %d: laws %.1f ms | %s %.1f ms | rules %.1f ms\n",
                     number, ms(t0, t1),
                     restored ? "RESTORED" : "generated",
                     restored ? ms(t1, t2) : ms(t2, t3), ms(t3, t4));
        std::fprintf(stderr,
                     "[floor] %d: awaken %.1f ms | %zu страниц, %zu схлопнуто, "
                     "%zu клеток с подвижной материей\n",
                     number, awake.ms, awake.paged, awake.settled, awake.mobile);
        std::fprintf(stderr,
                     "[floor] %d: фронтир рождения %.1f ms | %zu страниц | "
                     "%zu источников\n",
                     number, frontier.ms, frontier.pages, frontier.sources);
    }

    auto ab = std::make_unique<AntourageBake>();
    bake_antourage(w, number, seed, *ab);
    floor_antourage_extra(w, number, kind, seed, *ab);
    antourage_index_anchors(w, *ab);
    return ab;
}

LoadResult FloorStreamer::ensure_loaded(LevelStack& stack, FloorRegistry& reg,
                                        Registry& ecs, NpcPool& pool, int number,
                                        NpcId& playerId, std::uint64_t tick) {
    LoadResult out;
    ModuleId m = reg.module_at(number);
    FloorRow* row = column_ != nullptr ? column_->at(number) : nullptr;
    if (m == kInvalidModule || row == nullptr) return out;

    // Already resident: hand back its layer, touch nothing.
    LayerId existing = reg.layer_of(m);
    if (existing != kInvalidLayer) {
        out.layer = existing;
        return out;
    }

    // Пересменка арены ([npcs.md]): все горячие строки возвращаются в холодные чанки (переписывание,
    // не аллокация); новые резиденты свяжутся при воплощении — в embody(), через шов.
    pool.arena_fold_all();

    LayerId slot = alloc_slot();
    if (slot == kInvalidLayer) {
        ++diag_.slotExhaustions;
        std::fprintf(stderr,
                     "[floor_stream] WARN ensure_loaded(%d): slot pool exhausted\n",
                     number);
        return out;
    }
    antourage_[m] = build_world_half(stack.layer(slot), number, row->kind, row->seed);
    reg.set_resident(m, slot);

    bodies_[m].clear();
    points_[m] = std::make_unique<SpawnPoints>();
    const std::unique_ptr<FloorRooms> zones = declare_zones(
        stack.layer(slot), *points_[m], number, row->kind, row->seed);
    stamp_protection(stack.layer(slot), *zones, number, row->kind,
                     row->seed);
    embody_crowd(ecs, pool, stack.layer(slot), *zones, *points_[m], number, *row,
                 bodies_[m], slot, playerId, out.player, tick);
    embody_mobs(ecs, stack.layer(slot), number, *row, *points_[m], bodies_[m],
                slot, tick);
    out.layer = slot;
    return out;
}

bool FloorStreamer::prebuild_begin(LevelStack& stack, const FloorRegistry& reg,
                                   int number, std::function<void()>& outJob) {
    if (prebuildModule_ != kInvalidModule) return false; // один Prebuild за раз
    const ModuleId m = reg.module_at(number);
    const FloorRow* row = column_ != nullptr ? column_->at(number) : nullptr;
    if (m == kInvalidModule || row == nullptr) return false;
    if (reg.layer_of(m) != kInvalidLayer) return false; // уже резидентен
    const LayerId slot = alloc_slot();
    if (slot == kInvalidLayer) {
        ++diag_.slotExhaustions;
        std::fprintf(stderr,
                     "[floor_stream] WARN prebuild_begin(%d): slot pool exhausted\n",
                     number);
        return false;
    }

    prebuildModule_ = m;
    prebuildNumber_ = number;
    prebuildSlot_ = slot;
    prebuildBake_.reset();
    prebuildZones_.reset();
    prebuildPoints_.reset();
    prebuildWorldMs_ = 0.0f;

    World& w = stack.layer(slot);
    const int num = number;
    const FloorKind kind = row->kind;
    const std::uint32_t seed = row->seed;
    outJob = [this, &w, num, kind, seed]() {
        const auto t0 = std::chrono::steady_clock::now();
        auto bake = build_world_half(w, num, kind, seed);
        auto points = std::make_unique<SpawnPoints>();
        auto zones = declare_zones(w, *points, num, kind, seed);
        stamp_protection(w, *zones, num, kind, seed);
        prebuildWorldMs_ = std::chrono::duration<float, std::milli>(
                               std::chrono::steady_clock::now() - t0)
                               .count();
        prebuildBake_ = std::move(bake);
        prebuildZones_ = std::move(zones);
        prebuildPoints_ = std::move(points);
    };
    return true;
}

LoadResult FloorStreamer::prebuild_finish(LevelStack& stack, FloorRegistry& reg,
                                          Registry& ecs, NpcPool& pool,
                                          NpcId& playerId, std::uint64_t tick) {
    LoadResult out;
    if (prebuildModule_ == kInvalidModule) return out; // нечего завершать
    const auto t0 = std::chrono::steady_clock::now();
    const ModuleId m = prebuildModule_;
    const LayerId slot = prebuildSlot_;
    const int number = prebuildNumber_;
    FloorRow& row = *column_->at(number);

    if (const LayerId existing = reg.layer_of(m); existing != kInvalidLayer) {
        free_slot(slot);
        prebuildBake_.reset();
        prebuildZones_.reset();
        prebuildPoints_.reset();
        prebuildModule_ = kInvalidModule;
        prebuildNumber_ = FloorRegistry::kNoFloor;
        prebuildSlot_ = kInvalidLayer;
        out.layer = existing;
        return out;
    }

    antourage_[m] = std::move(prebuildBake_);
    reg.set_resident(m, slot);
    bodies_[m].clear();
    // Зоны построил воркер вместе с миром; голый стек без воркера строит их
    // здесь же — тем же вызовом, не вторым законом.
    std::unique_ptr<FloorRooms> zones = std::move(prebuildZones_);
    points_[m] = std::move(prebuildPoints_);
    if (!zones || !points_[m]) {
        points_[m] = std::make_unique<SpawnPoints>();
        zones = declare_zones(stack.layer(slot), *points_[m], number, row.kind,
                              row.seed);
        stamp_protection(stack.layer(slot), *zones, number, row.kind,
                         row.seed);
    }
    prebuildZones_.reset();
    embody_crowd(ecs, pool, stack.layer(slot), *zones, *points_[m], number, row,
                 bodies_[m], slot, playerId, out.player, tick);
    embody_mobs(ecs, stack.layer(slot), number, row, *points_[m], bodies_[m],
                slot, tick);
    out.layer = slot;

    const float ecsMs = std::chrono::duration<float, std::milli>(
                            std::chrono::steady_clock::now() - t0)
                            .count();
    // Замер, который нельзя потерять (план): restore-ветка стоит секунды и
    // обязана оставаться видимой каждый прогон.
    std::fprintf(stderr, "[lift] prebuild %d: world %.1f ms | ecs %.1f ms\n",
                 number, prebuildWorldMs_, ecsMs);

    prebuildModule_ = kInvalidModule;
    prebuildNumber_ = FloorRegistry::kNoFloor;
    prebuildSlot_ = kInvalidLayer;
    return out;
}

void FloorStreamer::prebuild_cancel() {
    if (prebuildModule_ == kInvalidModule) return;
    // Слот назад в пул: его World перезапишет следующий generate_floor
    // (clear-to-air первым делом), персистентности у слотов нет по закону.
    free_slot(prebuildSlot_);
    prebuildBake_.reset();
    prebuildZones_.reset();
    prebuildPoints_.reset();
    prebuildModule_ = kInvalidModule;
    prebuildNumber_ = FloorRegistry::kNoFloor;
    prebuildSlot_ = kInvalidLayer;
}

void FloorStreamer::unload(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                           NpcPool& pool, int number) {
    ModuleId m = reg.module_at(number);
    if (m == kInvalidModule) return;
    std::vector<Entity>& bodies = bodies_[m];
    LayerId layer = reg.layer_of(m);
    if (layer == kInvalidLayer) return; // already cold

    for (Entity e : bodies) {
        if (!ecs.valid(e)) continue;
        if (const Transform* t = ecs.try_get<Transform>(e);
            t && t->layer != layer)
            continue;
        if (auto* ref = ecs.try_get<NpcRef>(e)) fold_back(ecs, pool, *ref, e);
        else ecs.destroy(e);
    }
    bodies.clear();

    antourage_[m].reset();
    points_[m].reset();

    // всё прочее на слое тоже снести: слот уйдёт в переработку, сироты с этим layer жили бы вечно
    auto onLayer = ecs.view<const Transform>();
    for (auto e : onLayer) {
        if (onLayer.get<const Transform>(e).layer != layer) continue;
        bodies.push_back(e);
    }
    for (Entity e : bodies) {
        if (!ecs.valid(e)) continue;
        if (auto* ref = ecs.try_get<NpcRef>(e)) fold_back(ecs, pool, *ref, e);
        else ecs.destroy(e);
    }
    bodies.clear();

    if (stack.valid(layer)) scrub_world_slot(stack.layer(layer));
    free_slot(layer);
    reg.evict(m);
}

void FloorStreamer::add_body(const FloorRegistry& reg, int number, Entity e) {
    const ModuleId m = reg.module_at(number);
    if (m != kInvalidModule && e != entt::null) bodies_[m].push_back(e);
}

std::uint32_t FloorStreamer::embody_live(const FloorRegistry& reg, Registry& ecs,
                                         const World& world, int number,
                                         const SpawnPoint* points,
                                         std::uint32_t count,
                                         std::uint64_t tick) {
    const ModuleId m = reg.module_at(number);
    FloorRow* row = column_ != nullptr ? column_->at(number) : nullptr;
    const LayerId layer = reg.layer_at(number);
    if (m == kInvalidModule || row == nullptr || layer == kInvalidLayer ||
        !points_[m])
        return 0;
    SpawnPoints& pts = *points_[m];
    const std::uint32_t first = pts.count;
    for (std::uint32_t i = 0; i < count; ++i)
        spawn_point(pts, points[i].at, points[i].who, points[i].row);
    const std::uint32_t declared = pts.count - first;
    const EmbodyCensus c = embody_points(
        ecs, nullptr, nullptr, world, layer, pts, first, pts.count,
        EmbodyOrder{declared, hash2(row->seed, static_cast<std::uint32_t>(tick)),
                    row->tier},
        tick, bodies_[m]);
    pts.count = first;
    row->mobs += c.mobs;
    std::fprintf(stderr,
                 "[voploshenie] этаж %d, тик %llu: добавлено мобов %u из %u точек, не "
                 "влезло %u; мобов в столбе %u\n",
                 number, static_cast<unsigned long long>(tick), c.mobs, declared,
                 c.unfit, row->mobs);
    return c.mobs;
}

AntourageBake* FloorStreamer::antourage_at_layer(const FloorRegistry& reg,
                                                 LayerId layer) const {
    const ModuleId m = reg.module_on_layer(layer);
    if (m == kInvalidModule) return nullptr;
    return antourage_[m].get();
}


void FloorStreamer::keep_only(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                              NpcPool& pool, int activeNumber) {
    if (column_ == nullptr) return;
    for (std::uint32_t i = 0; i < column_->count; ++i) {
        const int number = column_->numbers[i];
        if (reg.layer_at(number) == kInvalidLayer) continue;
        std::int64_t d = static_cast<std::int64_t>(number) -
                         static_cast<std::int64_t>(activeNumber);
        if (d < 0) d = -d;
        if (d > static_cast<std::int64_t>(keepRadius_))
            unload(stack, reg, ecs, pool, number);
    }
}

RideResult FloorStreamer::travel(LevelStack& stack, FloorRegistry& reg,
                                 Registry& ecs, NpcPool& pool, Entity player,
                                 int fromFloor, int dir, std::uint8_t arrivalCoord,
                                 NpcId& playerId, std::uint64_t tick) {
    RideResult r;
    r.player = player;
    r.floor = fromFloor;
    if (auto* tr = ecs.try_get<Transform>(player)) r.layer = tr->layer;

    const int dstFloor = next_labelled_floor(reg, fromFloor, dir);
    if (dstFloor == fromFloor) return r; // end of the stack
    return teleport(stack, reg, ecs, pool, player, fromFloor, dstFloor, arrivalCoord,
                    playerId, tick);
}

RideResult FloorStreamer::ride_cabin(LevelStack& stack,
                                     const FloorRegistry& reg, Registry& ecs,
                                     NpcPool& pool, Entity rider, int fromFloor,
                                     int toFloor, std::uint8_t arrivalCoord,
                                     int landHub) {
    RideResult r;
    r.player = rider;
    r.floor = fromFloor;
    if (auto* tr = ecs.try_get<Transform>(rider)) r.layer = tr->layer;

    if (toFloor == fromFloor) return r;
    const LayerId fromLayer = reg.layer_at(fromFloor);
    const LayerId dstLayer = reg.layer_at(toFloor);
    if (fromLayer == kInvalidLayer || dstLayer == kInvalidLayer ||
        !stack.valid(fromLayer) || !stack.valid(dstLayer)) {
        ++diag_.rideRejects;
        std::fprintf(stderr,
                     "[floor_stream] WARN ride_cabin(%d->%d): invalid layer (%u->%u)\n",
                     fromFloor, toFloor, fromLayer, dstLayer);
        return r;
    }

    const GravityFrame fromFrame =
        steer_frame_of(&stack.layer(fromLayer).gravity());
    const GravityFrame dstFrame =
        steer_frame_of(&stack.layer(dstLayer).gravity());

    constexpr std::uint32_t kMovedBufCap = 64u;
    Entity movedBodies[kMovedBufCap];
    std::uint32_t movedWritten = 0u;
    RideResult ride = ride_elevator(ecs, pool, reg, rider, fromFloor,
                                    toFloor - fromFloor, arrivalCoord, landHub,
                                    fromFrame, dstFrame, movedBodies,
                                    kMovedBufCap, &movedWritten);
    if (!ride.moved) {
        ++diag_.rideRejects;
        return ride;
    }

    bool riderListed = false;
    for (std::uint32_t i = 0u; i < movedWritten; ++i) {
        add_body(reg, toFloor, movedBodies[i]);
        if (movedBodies[i] == ride.player) riderListed = true;
    }
    if (ride.movedBodies > movedWritten) {
        ++diag_.cabinOverflows;
        std::fprintf(stderr,
                     "[floor_stream] WARN ride_cabin(%d->%d): %u bodies exceeded cap %u\n",
                     fromFloor, toFloor, ride.movedBodies, kMovedBufCap);
        const ModuleId dstMod = reg.module_at(toFloor);
        if (dstMod != kInvalidModule) {
            auto& dstBodies = bodies_[dstMod];
            for (auto e : ecs.view<const NpcRef, const Transform>()) {
                if (ecs.get<const Transform>(e).layer != dstLayer) continue;
                if (std::find(dstBodies.begin(), dstBodies.end(), e) ==
                    dstBodies.end())
                    dstBodies.push_back(e);
                if (e == ride.player) riderListed = true;
            }
        }
    }
    if (!riderListed && ride.player != entt::null)
        add_body(reg, toFloor, ride.player);
    return ride;
}

bool FloorStreamer::cabin_depart(LevelStack& stack, const FloorRegistry& reg,
                                 Registry& ecs, const NpcPool& pool,
                                 Entity rider, int fromFloor, int hub,
                                 std::uint8_t cabinCoord,
                                 CabinCargo& out, NoiseField* noise) const {
    const LayerId fromLayer = reg.layer_at(fromFloor);
    if (fromLayer == kInvalidLayer) return false;
    const GravityFrame frame = steer_frame_of(&stack.layer(fromLayer).gravity());
    const CabinCell from = ride_from_cell(ecs, rider, hub, cabinCoord, frame);
    return game::cabin_depart(ecs, pool, fromLayer, from, frame, hub >= 0,
                              rider, out, noise);
}

RideResult FloorStreamer::cabin_arrive(LevelStack& stack,
                                       const FloorRegistry& reg, Registry& ecs,
                                       NpcPool& pool, const CabinCargo& cargo,
                                       int toFloor, int hub,
                                       std::uint8_t cabinCoord,
                                       NoiseField* noise) {
    const LayerId dstLayer = reg.layer_at(toFloor);
    if (dstLayer == kInvalidLayer) {
        RideResult r;
        r.player = cargo.rider;
        return r;
    }
    const GravityFrame dstFrame =
        steer_frame_of(&stack.layer(dstLayer).gravity());
    constexpr std::uint32_t kMovedBufCap = 64u;
    Entity movedBodies[kMovedBufCap];
    std::uint32_t movedWritten = 0u;
    RideResult ride = game::cabin_arrive(
        ecs, pool, cargo, toFloor, dstLayer,
        ride_to_cell(cargo.from, hub, cabinCoord, dstFrame), dstFrame,
        movedBodies, kMovedBufCap, &movedWritten, noise);
    bool riderListed = false;
    for (std::uint32_t i = 0u; i < movedWritten; ++i) {
        add_body(reg, toFloor, movedBodies[i]);
        if (movedBodies[i] == ride.player) riderListed = true;
    }
    if (!riderListed && ride.player != entt::null)
        add_body(reg, toFloor, ride.player);
    return ride;
}

RideResult FloorStreamer::teleport(LevelStack& stack, FloorRegistry& reg,
                                   Registry& ecs, NpcPool& pool, Entity player,
                                   int fromFloor, int toFloor,
                                   std::uint8_t arrivalCoord, NpcId& playerId,
                                   std::uint64_t tick, int landHub) {
    RideResult r;
    r.player = player;
    r.floor = fromFloor;
    if (auto* tr = ecs.try_get<Transform>(player)) r.layer = tr->layer;

    if (toFloor == fromFloor) return r;
    if (reg.module_at(toFloor) == kInvalidModule) return r;

    const bool wasResident = loaded(reg, toFloor);
    const LoadResult loadRes =
        ensure_loaded(stack, reg, ecs, pool, toFloor, playerId, tick);
    if (loadRes.layer == kInvalidLayer) return r;
    RideResult ride = ride_cabin(stack, reg, ecs, pool, player, fromFloor,
                                 toFloor, arrivalCoord, landHub);
    if (!ride.moved) {
        if (!wasResident) unload(stack, reg, ecs, pool, toFloor);
        return ride;
    }

    keep_only(stack, reg, ecs, pool, toFloor);
    return ride;
}

} // namespace giga::game
