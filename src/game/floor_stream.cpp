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
#include "game/save.h"
#include "game/settle.h"
#include "world/floor_awaken.h"
#include "sim/physics.h"
#include "world/stain.h"

namespace giga::game {

namespace {

void scrub_world_slot(World& w) {
    if (SubField<StainRGB>* st = w.subfields().find<StainRGB>(kStainFieldName))
        st->clear();
    w.masks().clear_all();
}

void cap_bodies(std::vector<NpcId>& take, std::uint32_t standing, int number) {
    const std::size_t room = standing < kEmbodiedCap ? kEmbodiedCap - standing : 0u;
    if (take.size() <= room) return;
    std::fprintf(stderr,
                 "[voploshenie] этаж %d: кап тел %u, без тела осталось записей %zu\n",
                 number, kEmbodiedCap, take.size() - room);
    take.resize(room);
}

bool things_by_seed(const World& world, const FloorRooms& zones, int number, FloorKind kind,
                    std::uint32_t seed, LayerId layer,
                    std::shared_ptr<FloorEntityState>& things) {
    if (things != nullptr) return true;
    things = std::make_shared<FloorEntityState>();
    floor_things_by_seed(world, zones, kind, layer, number, seed, *things);
    return false;
}

std::unique_ptr<FloorLightFields> bake_light_fields(const World& world) {
    auto fields = std::make_unique<FloorLightFields>();
    rebuild_emitter_field(world, fields->emitters);
    rebuild_mobile_emitter_field(world, fields->mobile);
    return fields;
}

} // namespace

void FloorStreamer::init(LevelStack& stack, FloorColumn& column, FloorDeltas& deltas,
                         int keepRadius) {
    column_ = &column;
    deltas_ = &deltas;
    constexpr int kMaxKeepRadius = (kMaxModules - 2) / 2;
    keepRadius_ = std::clamp(keepRadius, 0, kMaxKeepRadius);
    const int slots = 2 * keepRadius_ + 2;
    prebuildBake_.reset();
    prebuildZones_.reset();
    prebuildPoints_.reset();
    prebuildThings_.reset();
    prebuildFields_.reset();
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
    rooms_bake_anchors(*zones, world);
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
        // фракция — до постановки: точку выбирают по хозяину земли
        pool.set_faction(designate, kFactionOwn);
    }
    for (NpcId id : crowd)
        if (!(needPlayer && id == designate)) order.push_back(id);
    std::sort(order.begin() + (needPlayer ? 1 : 0), order.end());

    {
        std::vector<NpcId> take;
        take.reserve(order.size());
        std::uint32_t have = 0;
        for (NpcId id : order) {
            if (pool.embodied(id)) ++have;
            else if (id != playerId) take.push_back(id);
        }
        cap_bodies(take, have, number);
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
                     "точки %u | земля: своя %u / ничья %u / чужая %u | по условию %u из %u\n",
                     number, c.residents, standing, hanging,
                     static_cast<double>(maxM), noSolid, c.residentPoints,
                     c.noPoint, c.ownLand, c.neutralLand, c.otherLand, c.condFilled,
                     c.condPoints);
    }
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

bool FloorStreamer::embody_saved(Registry& ecs, NpcPool& pool, const World& world,
                                 ModuleId m, int number, const FloorRow& row,
                                 LayerId layer, NpcId seat, Entity& outPlayer,
                                 std::uint64_t tick) {
    const FloorEntityState* saved = things_[m].get();
    if (saved == nullptr || !saved->bodies) return false;
    // без места ввода тело ввода назначит общее воплощение из кандидата этажа: его запись здесь не ставим
    const NpcId designate = seat == kInvalidNpc && pool.handle_valid(row.candidate)
                                ? npc_handle_id(row.candidate)
                                : kInvalidNpc;
    SpawnPoints& pts = *points_[m];
    std::vector<Entity>& bodies = bodies_[m];
    std::uint32_t residents = 0, mobs = 0, absent = 0;
    for (const ResidentBodyRecord& rec : saved->residents) {
        const NpcId id = npc_handle_id(rec.who);
        if (id == designate) continue;
        if (!pool.handle_valid(rec.who) || pool.embodied(id) ||
            pool.floor(id) != static_cast<std::int16_t>(number)) {
            ++absent;
            continue;
        }
        if (id == seat) {
            const Entity body = embody_as_player(ecs, pool, id, layer);
            if (body == entt::null) continue;
            bodies.push_back(body);
            outPlayer = body;
        } else {
            const std::uint32_t first = pts.count;
            if (!spawn_point(pts, place_at_metres(rec.pos.x, rec.pos.y, rec.pos.z),
                             SpawnWho::Resident))
                continue;
            EmbodyOrder eo;
            eo.seed = row.seed;
            eo.residents = &id;
            eo.residentCount = 1;
            const EmbodyCensus c = embody_points(ecs, &pool, zones_[m].get(), world, layer,
                                                 pts, first, pts.count, eo, tick, bodies);
            pts.count = first;
            if (c.residents != 1) continue;
        }
        const Entity e = bodies.back();
        (void)place_body_at(ecs, world, e, rec.pos);
        if (rec.look.x != 0.0f || rec.look.y != 0.0f || rec.look.z != 0.0f)
            ecs.emplace_or_replace<Look>(e, Look{rec.look});
        ++residents;
    }
    std::uint32_t k = 0;
    for (const MobBodyRecord& rec : saved->mobs) {
        const std::uint32_t first = pts.count;
        if (!spawn_point(pts, place_at_metres(rec.pos.x, rec.pos.y, rec.pos.z),
                         SpawnWho::MobRow, rec.kind))
            continue;
        const EmbodyCensus c =
            embody_points(ecs, nullptr, nullptr, world, layer, pts, first, pts.count,
                          EmbodyOrder{1, hash2(row.seed, k++), row.tier}, tick, bodies);
        pts.count = first;
        if (c.mobs != 1) continue;
        const Entity e = bodies.back();
        (void)place_body_at(ecs, world, e, rec.pos);
        ecs.get<MobRef>(e).hp = rec.hp;
        ++mobs;
    }
    std::fprintf(stderr,
                 "[voploshenie] этаж %d из слепка: жителей %u из %zu (не на этаже или "
                 "мертвы %u), мобов %u из %zu\n",
                 number, residents, saved->residents.size(), absent, mobs,
                 saved->mobs.size());
    return true;
}

std::unique_ptr<AntourageBake> FloorStreamer::build_world_half(
    World& w, int number, FloorKind kind, std::uint32_t seed,
    std::shared_ptr<FloorEntityState>& things) const {
    const auto t0 = std::chrono::steady_clock::now();
    scrub_world_slot(w);
    floor_declare_rules(w, number, kind, seed);

    const auto t1 = std::chrono::steady_clock::now();
    bool restored = false;
    things.reset();
    if (const std::vector<std::uint8_t>* delta =
            deltas_ != nullptr ? deltas_->at(number) : nullptr) {
        const FloorModuleKey key{static_cast<std::uint8_t>(kind), seed,
                                 module_gen_version(kind)};
        SaveError err = SaveError::None;
        auto ents = std::make_shared<FloorEntityState>();
        restored = floor_file_read(delta->data(), delta->size(), w, nullptr, &err, &key,
                                   ents.get());
        if (restored)
            things = std::move(ents);
        else
            std::fprintf(stderr,
                         "[floor] %d: дельта этажа отвергнута (%s) — этаж встаёт как по сиду\n",
                         number, save_error_text(err));
    }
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

    LayerId existing = reg.layer_of(m);
    if (existing != kInvalidLayer) {
        out.layer = existing;
        return out;
    }

    LayerId slot = alloc_slot();
    if (slot == kInvalidLayer) {
        ++diag_.slotExhaustions;
        std::fprintf(stderr,
                     "[floor_stream] WARN ensure_loaded(%d): slot pool exhausted\n",
                     number);
        return out;
    }
    fold_wait();
    antourage_[m] = build_world_half(stack.layer(slot), number, row->kind, row->seed,
                                     things_[m]);
    reg.set_resident(m, slot);

    bodies_[m].clear();
    points_[m] = std::make_unique<SpawnPoints>();
    zones_[m] = declare_zones(stack.layer(slot), *points_[m], number, row->kind,
                              row->seed);
    stamp_protection(stack.layer(slot), *zones_[m], number, row->kind, row->seed);
    fields_[m] = bake_light_fields(stack.layer(slot));
    restored_[m] = things_by_seed(stack.layer(slot), *zones_[m], number, row->kind,
                                  row->seed, slot, things_[m]);
    const bool saved = embody_saved(ecs, pool, stack.layer(slot), m, number, *row, slot,
                                    playerId, out.player, tick);
    embody_crowd(ecs, pool, stack.layer(slot), *zones_[m], *points_[m], number, *row,
                 bodies_[m], slot, playerId, out.player, tick);
    if (!saved)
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
    prebuildThings_.reset();
    prebuildFields_.reset();
    prebuildWorldMs_ = 0.0f;

    World& w = stack.layer(slot);
    const int num = number;
    const FloorKind kind = row->kind;
    const std::uint32_t seed = row->seed;
    outJob = [this, &w, num, kind, seed, slot, folding = fold_]() {
        if (folding.valid()) folding.wait();
        const auto t0 = std::chrono::steady_clock::now();
        std::shared_ptr<FloorEntityState> things;
        auto bake = build_world_half(w, num, kind, seed, things);
        auto points = std::make_unique<SpawnPoints>();
        auto zones = declare_zones(w, *points, num, kind, seed);
        stamp_protection(w, *zones, num, kind, seed);
        auto fields = bake_light_fields(w);
        prebuildRestored_ = things_by_seed(w, *zones, num, kind, seed, slot, things);
        prebuildWorldMs_ = std::chrono::duration<float, std::milli>(
                               std::chrono::steady_clock::now() - t0)
                               .count();
        prebuildBake_ = std::move(bake);
        prebuildZones_ = std::move(zones);
        prebuildPoints_ = std::move(points);
        prebuildThings_ = std::move(things);
        prebuildFields_ = std::move(fields);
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
        prebuildThings_.reset();
        prebuildFields_.reset();
        prebuildModule_ = kInvalidModule;
        prebuildNumber_ = FloorRegistry::kNoFloor;
        prebuildSlot_ = kInvalidLayer;
        out.layer = existing;
        return out;
    }

    antourage_[m] = std::move(prebuildBake_);
    reg.set_resident(m, slot);
    bodies_[m].clear();
    zones_[m] = std::move(prebuildZones_);
    points_[m] = std::move(prebuildPoints_);
    things_[m] = std::move(prebuildThings_);
    fields_[m] = std::move(prebuildFields_);
    restored_[m] = prebuildRestored_;
    if (!zones_[m] || !points_[m]) {
        points_[m] = std::make_unique<SpawnPoints>();
        zones_[m] = declare_zones(stack.layer(slot), *points_[m], number, row.kind,
                                  row.seed);
        stamp_protection(stack.layer(slot), *zones_[m], number, row.kind, row.seed);
    }
    if (!fields_[m]) fields_[m] = bake_light_fields(stack.layer(slot));
    if (!things_[m])
        restored_[m] = things_by_seed(stack.layer(slot), *zones_[m], number, row.kind,
                                      row.seed, slot, things_[m]);
    const bool saved = embody_saved(ecs, pool, stack.layer(slot), m, number, row, slot,
                                    playerId, out.player, tick);
    embody_crowd(ecs, pool, stack.layer(slot), *zones_[m], *points_[m], number, row,
                 bodies_[m], slot, playerId, out.player, tick);
    if (!saved)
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
    prebuildThings_.reset();
    prebuildFields_.reset();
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
    zones_[m].reset();
    things_[m].reset();
    fields_[m].reset();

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

bool FloorStreamer::take_raised(const FloorRegistry& reg, int number, FloorRaised& out) {
    const ModuleId m = reg.module_at(number);
    if (m == kInvalidModule || !zones_[m] || !fields_[m]) return false;
    out.zones = std::move(*zones_[m]);
    out.things = std::move(things_[m]);
    out.fields = std::move(*fields_[m]);
    out.restored = restored_[m];
    zones_[m].reset();
    things_[m].reset();
    fields_[m].reset();
    return true;
}

void FloorStreamer::fold(LevelStack& stack, const FloorRegistry& reg, Registry& ecs,
                         const FloorRooms& rooms, int number, bool leaving) {
    const FloorRow* row = column_ != nullptr ? column_->at(number) : nullptr;
    const LayerId layer = reg.layer_at(number);
    if (row == nullptr || deltas_ == nullptr || layer == kInvalidLayer ||
        !stack.valid(layer))
        return;
    fold_wait();
    const FloorModuleKey key{static_cast<std::uint8_t>(row->kind), row->seed,
                             module_gen_version(row->kind)};
    const auto t0 = std::chrono::steady_clock::now();
    fold_ = floor_fold(ecs, stack.layer(layer), layer, number, rooms, key, *deltas_,
                       leaving);
    if (leaving)
        std::fprintf(stderr, "[lift] leave %d: сбор и увод страниц %.0f ms, свёртка в фоне\n",
                     number,
                     static_cast<double>(std::chrono::duration<float, std::milli>(
                                             std::chrono::steady_clock::now() - t0)
                                             .count()));
}

void FloorStreamer::fold_wait() {
    if (fold_.valid()) fold_.wait();
    fold_ = {};
}

bool FloorStreamer::fold_ready() const {
    return !fold_.valid() ||
           fold_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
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

std::uint32_t FloorStreamer::embody_arrivals(LevelStack& stack,
                                             const FloorRegistry& reg,
                                             Registry& ecs, NpcPool& pool,
                                             const FloorRooms& zones, int number,
                                             std::uint64_t tick) {
    const ModuleId m = reg.module_at(number);
    const FloorRow* row = column_ != nullptr ? column_->at(number) : nullptr;
    const LayerId layer = reg.layer_at(number);
    if (m == kInvalidModule || row == nullptr || layer == kInvalidLayer ||
        !stack.valid(layer) || !points_[m])
        return 0;
    std::vector<NpcId> take;
    std::uint32_t have = 0;
    for (NpcId id : pool.floor_bucket(static_cast<std::int16_t>(number))) {
        if (pool.embodied(id)) ++have;
        else take.push_back(id);
    }
    if (take.empty()) return 0;
    std::sort(take.begin(), take.end());
    cap_bodies(take, have, number);
    EmbodyOrder eo;
    eo.seed = hash2(row->seed, static_cast<std::uint32_t>(tick));
    eo.residents = take.data();
    eo.residentCount = static_cast<std::uint32_t>(take.size());
    const EmbodyCensus c =
        embody_points(ecs, &pool, &zones, stack.layer(layer), layer, *points_[m], 0,
                      points_[m]->count, eo, tick, bodies_[m]);
    if (c.residents != 0)
        std::fprintf(stderr,
                     "[voploshenie] этаж %d, тик %llu: пришло записей %u, встало %u, "
                     "без точки %u | земля: своя %u / ничья %u / чужая %u\n",
                     number, static_cast<unsigned long long>(tick),
                     eo.residentCount, c.residents, c.noPoint, c.ownLand,
                     c.neutralLand, c.otherLand);
    return c.residents;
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
    if (fromLayer == kInvalidLayer || dstLayer == kInvalidLayer || column_ == nullptr ||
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
    RideResult ride = ride_elevator(ecs, pool, *column_, reg, rider, fromFloor,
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
    return game::cabin_depart(ecs, pool, fromFloor, fromLayer, from, frame, hub >= 0,
                              rider, out, noise);
}

RideResult FloorStreamer::cabin_arrive(LevelStack& stack,
                                       const FloorRegistry& reg, Registry& ecs,
                                       NpcPool& pool, const CabinCargo& cargo,
                                       int toFloor, int hub,
                                       std::uint8_t cabinCoord,
                                       NoiseField* noise) {
    const LayerId dstLayer = reg.layer_at(toFloor);
    if (dstLayer == kInvalidLayer || column_ == nullptr) {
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
        ecs, pool, *column_, cargo, toFloor, dstLayer,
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
