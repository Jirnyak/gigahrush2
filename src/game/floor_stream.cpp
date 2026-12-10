#include "game/floor_stream.h"

#include "game/faction.h"
#include "game/needs.h"

#include <algorithm>
#include <chrono>
#include <cstdio>

#include "ecs/components.h"
#include "game/embody.h"
#include "game/embody_player.h"
#include "game/floor_gen.h"
#include "world/floor_awaken.h"
#include "game/population.h"
#include "game/settle.h"
#include "sim/physics.h"
#include "world/stain.h"

namespace giga::game {

namespace {

NpcHandle mint_candidate(const NpcPool& pool, NpcId id) {
    return id == kInvalidNpc ? kInvalidHandle : pool.handle(id);
}

void scrub_world_slot(World& w) {
    if (SubField<StainRGB>* st = w.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    w.masks().clear_all();
}

} // namespace

void FloorStreamer::init(LevelStack& stack, int keepRadius) {
    constexpr int kMaxKeepRadius = (kMaxModules - 2) / 2;
    keepRadius_ = std::clamp(keepRadius, 0, kMaxKeepRadius);
    const int slots = 2 * keepRadius_ + 2;
    prebuildBake_.reset();
    prebuildZones_.reset();
    prebuildNetwork_.reset();
    for (auto& net : network_) net.reset();
    prebuildModule_ = kInvalidModule;
    prebuildSlot_ = kInvalidLayer;
    prebuildWorldMs_ = 0.0f;
    diag_ = StreamerDiagnostics{};
    freeSlots_.clear();
    for (int i = 0; i < slots; ++i) freeSlots_.push_back(stack.push_layer());
}

ModuleId FloorStreamer::add_module(FloorRegistry& reg, int number, FloorKind kind,
                                   std::uint32_t seed) {
    if (!FloorRegistry::valid_number(number) ||
        static_cast<std::size_t>(kind) >= kFloorKindCount ||
        reg.module_at(number) != kInvalidModule ||
        next_ >= kMaxModules) {
        ++diag_.invalidModules;
        std::fprintf(stderr,
                     "[floor_stream] WARN add_module rejected: floor=%d kind=%u next=%u\n",
                     number, static_cast<std::uint32_t>(kind),
                     static_cast<std::uint32_t>(next_));
        return kInvalidModule;
    }
    ModuleId m = next_++;
    FloorModule& fm = modules_[m];
    fm.used = true;
    fm.number = number;
    fm.kind = kind;
    fm.seed = seed;
    reg.assign(number, m);
    return m;
}

std::uint32_t FloorStreamer::floor_seed_of(const FloorRegistry& reg,
                                           int number) const {
    const ModuleId m = reg.module_at(number);
    if (m == kInvalidModule) return 0;
    return modules_[m].seed;
}

void FloorStreamer::seed_module_once(NpcPool& pool, FloorModule& fm) {
    if (!fm.used || fm.seeded) return;
    const FloorSpec& spec = floor_spec(fm.kind);
    fm.candidate = mint_candidate(
        pool, seed_floor_from_spec(pool, fm.number, spec, fm.seed ^ kPopSeedSalt));
    fm.seeded = true;
}

std::uint32_t FloorStreamer::seed_all_modules(NpcPool& pool) {
    const NpcId before = pool.count();
    for (ModuleId m = 0; m < next_; ++m) seed_module_once(pool, modules_[m]);
    return static_cast<std::uint32_t>(pool.count() - before);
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
    int number, FloorKind kind, std::uint32_t seed) const {
    auto zones = std::make_unique<FloorRooms>();
    rooms_build(*zones, number, floor_spec(kind), seed);
    return zones;
}

void FloorStreamer::embody_crowd(Registry& ecs, NpcPool& pool, const World& world,
                                 const FloorRooms& zones, FloorModule& fm,
                                 LayerId layer, NpcId& playerId,
                                 Entity& outPlayer) {
    // копия, не ссылка: set_floor свопом вынимает записи из этого ведра — обход по ссылке поехал бы
    const std::vector<NpcId> crowd =
        pool.floor_bucket(static_cast<std::int16_t>(fm.number));

    NpcId designate = kInvalidNpc;
    if (playerId == kInvalidNpc && fm.candidate != kInvalidHandle) {
        const NpcId stale = npc_handle_id(fm.candidate);
        if (pool.handle_valid(fm.candidate)) {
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
            if (designate != kInvalidNpc) fm.candidate = pool.handle(designate);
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
    }
    for (NpcId id : crowd)
        if (!(needPlayer && id == designate)) order.push_back(id);
    std::sort(order.begin() + (needPlayer ? 1 : 0), order.end());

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
            embody_settled(ecs, pool, id, layer, settle, fm.seed, asPlayer);
        if (e == entt::null) continue;
        if (asPlayer) {
            playerId = id;
            outPlayer = e;
            cameraGiven = true;
            if (id != designate) fm.candidate = pool.handle(id);
            needs_new_trip(pool, id);
            pool.faction(id) = kFactionOwn;
        }
        fm.bodies.push_back(e);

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
                     fm.number, censusBodies, censusStanding,
                     censusDrop[0] + censusDrop[1] + censusDrop[2] + censusDrop[3],
                     censusDrop[0], censusDrop[1], censusDrop[2], censusDrop[3],
                     static_cast<double>(censusMaxM), censusVoid,
                     settle.homeless, zones.size(), settle.probes,
                     settle.settledOwnOwner, settle.settledNeutral,
                     settle.settledOtherOwner, settle.settledFloorStandable,
                     settle.settledSubSupport);
}

std::unique_ptr<AntourageBake> FloorStreamer::build_world_half(
    World& w, int number, FloorKind kind, std::uint32_t seed) const {
    const auto t0 = std::chrono::steady_clock::now();
    scrub_world_slot(w);
    floor_declare_rules(w, number, floor_spec(kind), seed);

    const auto t1 = std::chrono::steady_clock::now();
    const bool restored = restore_ && restore_(w, number);
    const auto t2 = std::chrono::steady_clock::now();
    if (!restored) {
        generate_floor(w, number, floor_spec(kind), seed);
        floor_apply_rules(w, number, floor_spec(kind), seed);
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

    stamp_lift_protection(w);

    auto ab = std::make_unique<AntourageBake>();
    bake_antourage(w, number, seed, *ab);
    floor_antourage_extra(w, number, floor_spec(kind), seed, *ab);
    return ab;
}

LoadResult FloorStreamer::ensure_loaded(LevelStack& stack, FloorRegistry& reg,
                                        Registry& ecs, NpcPool& pool, int number,
                                        NpcId& playerId) {
    LoadResult out;
    ModuleId m = reg.module_at(number);
    if (m == kInvalidModule || !modules_[m].used) return out; // no such module
    FloorModule& fm = modules_[m];

    // Already resident: hand back its layer, touch nothing.
    LayerId existing = reg.layer_of(m);
    if (existing != kInvalidLayer) {
        out.layer = existing;
        return out;
    }

    seed_module_once(pool, fm);

    LayerId slot = alloc_slot();
    if (slot == kInvalidLayer) {
        ++diag_.slotExhaustions;
        std::fprintf(stderr,
                     "[floor_stream] WARN ensure_loaded(%d): slot pool exhausted\n",
                     number);
        return out;
    }
    antourage_[m] = build_world_half(stack.layer(slot), fm.number, fm.kind, fm.seed);
    network_[m] = std::make_unique<NetworkTopology>();
    reg.set_resident(m, slot);

    fm.bodies.clear();
    const std::unique_ptr<FloorRooms> zones =
        declare_zones(fm.number, fm.kind, fm.seed);
    stamp_hermetic_protection(stack.layer(slot), *zones, fm.number,
                              floor_spec(fm.kind), fm.seed);
    embody_crowd(ecs, pool, stack.layer(slot), *zones, fm, slot, playerId,
                 out.player);
    out.layer = slot;
    return out;
}

bool FloorStreamer::prebuild_begin(LevelStack& stack, const FloorRegistry& reg,
                                   int number, std::function<void()>& outJob) {
    if (prebuildModule_ != kInvalidModule) return false; // один Prebuild за раз
    const ModuleId m = reg.module_at(number);
    if (m == kInvalidModule || !modules_[m].used) return false;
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
    prebuildSlot_ = slot;
    prebuildBake_.reset();
    prebuildZones_.reset();
    prebuildNetwork_.reset();
    prebuildWorldMs_ = 0.0f;

    World& w = stack.layer(slot);
    const int num = modules_[m].number;
    const FloorKind kind = modules_[m].kind;
    const std::uint32_t seed = modules_[m].seed;
    outJob = [this, &w, num, kind, seed]() {
        const auto t0 = std::chrono::steady_clock::now();
        auto bake = build_world_half(w, num, kind, seed);
        auto zones = declare_zones(num, kind, seed);
        auto net = std::make_unique<NetworkTopology>();
        stamp_hermetic_protection(w, *zones, num, floor_spec(kind), seed);
        prebuildWorldMs_ = std::chrono::duration<float, std::milli>(
                               std::chrono::steady_clock::now() - t0)
                               .count();
        prebuildBake_ = std::move(bake);
        prebuildZones_ = std::move(zones);
        prebuildNetwork_ = std::move(net);
    };
    return true;
}

LoadResult FloorStreamer::prebuild_finish(LevelStack& stack, FloorRegistry& reg,
                                          Registry& ecs, NpcPool& pool,
                                          NpcId& playerId) {
    LoadResult out;
    if (prebuildModule_ == kInvalidModule) return out; // нечего завершать
    const auto t0 = std::chrono::steady_clock::now();
    const ModuleId m = prebuildModule_;
    const LayerId slot = prebuildSlot_;
    FloorModule& fm = modules_[m];

    if (const LayerId existing = reg.layer_of(m); existing != kInvalidLayer) {
        free_slot(slot);
        prebuildBake_.reset();
        prebuildZones_.reset();
        prebuildNetwork_.reset();
        prebuildModule_ = kInvalidModule;
        prebuildSlot_ = kInvalidLayer;
        out.layer = existing;
        return out;
    }

    seed_module_once(pool, fm);
    antourage_[m] = std::move(prebuildBake_);
    network_[m] = prebuildNetwork_ ? std::move(prebuildNetwork_)
                                   : std::make_unique<NetworkTopology>();
    reg.set_resident(m, slot);
    fm.bodies.clear();
    // Зоны построил воркер вместе с миром; голый стек без воркера строит их
    // здесь же — тем же вызовом, не вторым законом.
    std::unique_ptr<FloorRooms> zones = std::move(prebuildZones_);
    if (!zones) {
        zones = declare_zones(fm.number, fm.kind, fm.seed);
        stamp_hermetic_protection(stack.layer(slot), *zones, fm.number,
                                  floor_spec(fm.kind), fm.seed);
    }
    prebuildZones_.reset();
    embody_crowd(ecs, pool, stack.layer(slot), *zones, fm, slot, playerId,
                 out.player);
    out.layer = slot;

    const float ecsMs = std::chrono::duration<float, std::milli>(
                            std::chrono::steady_clock::now() - t0)
                            .count();
    // Замер, который нельзя потерять (план): restore-ветка стоит секунды и
    // обязана оставаться видимой каждый прогон.
    std::fprintf(stderr, "[lift] prebuild %d: world %.1f ms | ecs %.1f ms\n",
                 fm.number, prebuildWorldMs_, ecsMs);

    prebuildModule_ = kInvalidModule;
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
    prebuildNetwork_.reset();
    prebuildModule_ = kInvalidModule;
    prebuildSlot_ = kInvalidLayer;
}

void FloorStreamer::unload(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                           NpcPool& pool, int number) {
    ModuleId m = reg.module_at(number);
    if (m == kInvalidModule || !modules_[m].used) return;
    FloorModule& fm = modules_[m];
    LayerId layer = reg.layer_of(m);
    if (layer == kInvalidLayer) return; // already cold

    for (Entity e : fm.bodies) {
        if (!ecs.valid(e)) continue;
        if (const Transform* t = ecs.try_get<Transform>(e);
            t && t->layer != layer)
            continue;
        if (auto* ref = ecs.try_get<NpcRef>(e)) fold_back(ecs, pool, *ref, e);
        else ecs.destroy(e);
    }
    fm.bodies.clear();

    antourage_[m].reset();
    network_[m].reset();

    // всё прочее на слое тоже снести: слот уйдёт в переработку, сироты с этим layer жили бы вечно
    auto onLayer = ecs.view<const Transform>();
    for (auto e : onLayer) {
        if (onLayer.get<const Transform>(e).layer != layer) continue;
        fm.bodies.push_back(e);
    }
    for (Entity e : fm.bodies) {
        if (!ecs.valid(e)) continue;
        if (auto* ref = ecs.try_get<NpcRef>(e)) fold_back(ecs, pool, *ref, e);
        else ecs.destroy(e);
    }
    fm.bodies.clear();

    if (stack.valid(layer)) scrub_world_slot(stack.layer(layer));
    free_slot(layer);
    reg.evict(m);
}

void FloorStreamer::add_body(const FloorRegistry& reg, int number, Entity e) {
    const ModuleId m = reg.module_at(number);
    if (m != kInvalidModule && e != entt::null) modules_[m].bodies.push_back(e);
}

const AntourageBake* FloorStreamer::antourage_at(const FloorRegistry& reg,
                                                 int number) const {
    ModuleId m = reg.module_at(number);
    if (m == kInvalidModule) return nullptr;
    return antourage_[m].get();
}

const AntourageBake* FloorStreamer::antourage_at_layer(const FloorRegistry& reg,
                                                       LayerId layer) const {
    const ModuleId m = reg.module_on_layer(layer);
    if (m == kInvalidModule) return nullptr;
    return antourage_[m].get();
}

const NetworkTopology* FloorStreamer::network_at(const FloorRegistry& reg,
                                                 int number) const {
    const ModuleId m = reg.module_at(number);
    if (m == kInvalidModule) return nullptr;
    return network_[m].get();
}

const NetworkTopology* FloorStreamer::network_at_layer(const FloorRegistry& reg,
                                                       LayerId layer) const {
    const ModuleId m = reg.module_on_layer(layer);
    if (m == kInvalidModule) return nullptr;
    return network_[m].get();
}

NetworkTopology* FloorStreamer::network_mut_at(const FloorRegistry& reg,
                                               int number) {
    const ModuleId m = reg.module_at(number);
    if (m == kInvalidModule) return nullptr;
    if (!network_[m]) network_[m] = std::make_unique<NetworkTopology>();
    return network_[m].get();
}

NetworkTopology* FloorStreamer::network_mut_at_layer(const FloorRegistry& reg,
                                                     LayerId layer) {
    const ModuleId m = reg.module_on_layer(layer);
    if (m == kInvalidModule) return nullptr;
    if (!network_[m]) network_[m] = std::make_unique<NetworkTopology>();
    return network_[m].get();
}

void FloorStreamer::keep_only(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                              NpcPool& pool, int activeNumber) {
    for (ModuleId m = 0; m < next_; ++m) {
        FloorModule& fm = modules_[m];
        if (!fm.used) continue;
        if (reg.layer_of(m) == kInvalidLayer) continue;
        std::int64_t d = static_cast<std::int64_t>(fm.number) -
                         static_cast<std::int64_t>(activeNumber);
        if (d < 0) d = -d;
        if (d > static_cast<std::int64_t>(keepRadius_))
            unload(stack, reg, ecs, pool, fm.number);
    }
}

RideResult FloorStreamer::travel(LevelStack& stack, FloorRegistry& reg,
                                 Registry& ecs, NpcPool& pool, Entity player,
                                 int fromFloor, int dir, std::uint8_t arrivalCoord,
                                 NpcId& playerId) {
    RideResult r;
    r.player = player;
    r.floor = fromFloor;
    if (auto* tr = ecs.try_get<Transform>(player)) r.layer = tr->layer;

    const int dstFloor = next_labelled_floor(reg, fromFloor, dir);
    if (dstFloor == fromFloor) return r; // end of the stack
    return teleport(stack, reg, ecs, pool, player, fromFloor, dstFloor, arrivalCoord,
                    playerId);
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
            auto& dstBodies = modules_[dstMod].bodies;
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
                                 CabinCargo& out) const {
    const LayerId fromLayer = reg.layer_at(fromFloor);
    if (fromLayer == kInvalidLayer) return false;
    const GravityFrame frame = steer_frame_of(&stack.layer(fromLayer).gravity());
    const CabinCell from = ride_from_cell(ecs, rider, hub, cabinCoord, frame);
    return game::cabin_depart(ecs, pool, fromLayer, from, frame, hub >= 0,
                              rider, out);
}

RideResult FloorStreamer::cabin_arrive(LevelStack& stack,
                                       const FloorRegistry& reg, Registry& ecs,
                                       NpcPool& pool, const CabinCargo& cargo,
                                       int toFloor, int hub,
                                       std::uint8_t cabinCoord) {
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
        movedBodies, kMovedBufCap, &movedWritten);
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
                                   int landHub) {
    RideResult r;
    r.player = player;
    r.floor = fromFloor;
    if (auto* tr = ecs.try_get<Transform>(player)) r.layer = tr->layer;

    if (toFloor == fromFloor) return r;
    if (reg.module_at(toFloor) == kInvalidModule) return r;

    const bool wasResident = loaded(reg, toFloor);
    const LoadResult loadRes =
        ensure_loaded(stack, reg, ecs, pool, toFloor, playerId);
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
