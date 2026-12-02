#include "game/floor_stream.h"

#include "game/faction.h" // kFactionOwn — герой новой игры «Свои» (Ш3)
#include "game/needs.h" // needs_new_trip — начало поездки, шаг новой игры

#include <algorithm> // std::sort — порядок расселения не зависит от случая
#include <chrono>   // the floor-entry timings printed below
#include <cstdio>

#include "ecs/components.h"   // giga::Transform
#include "game/embody.h"      // embody, embody_as_player, fold_back, NpcRef
#include "game/floor_gen.h"   // generate_floor
#include "world/clearance.h"  // ClearanceField — оракул нав-бейков (occupancy)
#include "world/floor_awaken.h" // floor_awaken — единственный обход рождения
#include "game/population.h"  // seed_floor_from_spec
#include "game/settle.h"      // доселение — место телу на фактической геометрии
#include "sim/physics.h"      // support_gap_sub — прибор шва воплощения

namespace giga::game {

namespace {

// Turn the id `seed_floor_from_spec` designated into the handle FloorModule stores.
//
// The kInvalidNpc branch is LOAD-BEARING, not a defensive nicety. `pool.handle(id)`
// packs `id & kNpcIdMask`, so handing it kInvalidNpc (0xFFFFFFFF) masks down to id
// 0xFFFFF — 1,048,575, a perfectly legal slot (kNpcPoolSize - 1) — and pairs it with
// whatever generation that slot reports. The result is a handle that is not
// kInvalidHandle and names a real, in-range row, so no bounds check anywhere catches it.
// Both answers `handle_valid` can then give are wrong, and the second is the worse one:
//   * On a pool below the high-water mark it reads STALE (0xFFFFF >= count_), which routes
//     into the replacement scan below and designates the floor's HIGHEST-id resident —
//     silently converting "this module has no designate" into "it designates somebody".
//   * Exhausted reserve is the case that actually PRODUCES kInvalidNpc here, and there
//     count_ == kNpcPoolSize, so 0xFFFFF is in range, alive, and at whatever generation
//     it holds. handle_valid can then answer TRUE and designate slot 1,048,575 — a total
//     stranger, no scan involved and nothing anomalous to see.
// The two states have to stay distinguishable, so the only handle meaning "nobody" is
// kInvalidHandle. [tests/suite_saveload.inl] candidate_slot_recycled asserts the packing
// arithmetic directly rather than leaving this paragraph as the only record of it.
//
// seed_floor_from_spec returns kInvalidNpc when it placed nobody — a spec with
// population 0, or a pool whose reserve is exhausted.
NpcHandle mint_candidate(const NpcPool& pool, NpcId id) {
    return id == kInvalidNpc ? kInvalidHandle : pool.handle(id);
}

} // namespace

void FloorStreamer::init(LevelStack& stack, int keepRadius) {
    keepRadius_ = keepRadius < 0 ? 0 : keepRadius;
    // Peak residency during a ride = the kept window (2R+1) plus the destination
    // loaded before the trailing floor is pruned (+1). Reserve exactly that many
    // recyclable physical layers up front; floors cycle through them.
    const int slots = 2 * keepRadius_ + 2;
    freeSlots_.clear();
    for (int i = 0; i < slots; ++i) freeSlots_.push_back(stack.push_layer());
}

ModuleId FloorStreamer::add_module(FloorRegistry& reg, int number, FloorKind kind,
                                   std::uint32_t seed) {
    if (next_ >= kMaxModules) return kInvalidModule;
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
    // fm.number goes through UNCAST. This used to be
    // static_cast<std::uint16_t>(fm.number), which is the exact line that wrote
    // the demo stack's negative labels into the pool as garbage: floor -50 became
    // 65486, -36 became 65500, -8 became 65528. Every floor below the hub was
    // stored wrong and nothing in src/ ever read pool.floor() back, so it was a
    // silent corruption waiting for master_prompt #10's per-floor bucket index —
    // the first reader — to inherit it. The label is signed all the way through
    // now (FloorRegistry kMinFloor -127 .. kMaxFloor +127, NpcPool::floor()
    // std::int16_t), so the cast has nothing left to do.
    //
    // `fm.candidate` is written rather than discarded because the first load
    // reads it to pick the module's player-designate — dropping it would make
    // floor 0's player selection depend on WHICH entry point seeded.
    fm.candidate = mint_candidate(
        pool, seed_floor_from_spec(pool, fm.number, spec, fm.seed ^ kPopSeedSalt));
    fm.seeded = true;
}

std::uint32_t FloorStreamer::seed_all_modules(NpcPool& pool) {
    // Exactly the seeding half of ensure_loaded, hoisted so it can run before anybody
    // has visited anything. No layer, no geometry, no ECS entity: the records are
    // created COLD, which is the state every macro_sim pass requires (migration and the
    // social sweep both skip pool.embodied, so an embodied record is invisible to them).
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
    if (slot != kInvalidLayer) freeSlots_.push_back(slot);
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
    // Snapshot whoever is CURRENTLY labelled with this floor's number — the live
    // per-floor bucket (npc_pool.h), not a frozen seed range, so a macro migration
    // that relabelled a record onto this floor is picked up on the next load.
    // Copied because embody() could in principle re-label a record (it does not
    // today, but a snapshot keeps this loop correct regardless — set_floor would
    // swap-remove from the very bucket we walk). This is floor-load, not tick, work
    // and the copy is free beside the ~130 MiB nav bake next to it.
    // int16_t, not uint16_t: floor labels are SIGNED and this stack really does go
    // negative (-8 .. -50). `floor_bucket` takes std::int16_t, so the old uint16_t
    // cast turned floor -50 into 65486 and only got -50 back out of the implicit
    // narrowing by modular wraparound. Correct by accident is not correct.
    const std::vector<NpcId> crowd =
        pool.floor_bucket(static_cast<std::int16_t>(fm.number));

    // Resolve WHO gets the camera before embodying anybody, because a stale designate
    // has to be replaced from a scan of the whole bucket and the loop below consumes it
    // one record at a time. Only ever runs on a load with no player yet — one load per
    // session — so every later load pays nothing at all for this.
    //
    // `fm.candidate` is a generation-checked handle, so there are four cases and each one
    // is a different answer:
    //
    //   1. VALID handle -> the designate is still the same living person; use its id.
    //      This is the only path that existed, and its behaviour is unchanged.
    //   2. kInvalidHandle -> the module never designated anybody (population 0, or a
    //      reserve-exhausted seed). Nobody gets the camera, exactly as the old
    //      `id == kInvalidNpc` compare could never match. Kept distinguishable from
    //      case 3 by mint_candidate above; conflating them designates a stranger.
    //   3. STALE handle -> the record died (kill() bumps the generation whether or not
    //      the slot is recycled). RE-DESIGNATE from the floor's current live roster:
    //      leaving the player unembodied on the floor they are entering would be a
    //      second bug, and resolving the bare id would hand the camera to whoever
    //      inherited the slot.
    //   4. VALID handle whose record is not in this bucket (migrated off the floor) or
    //      is already embodied (standing on another floor) -> nobody, which is what
    //      happens today: the loop simply never meets that id. Preserved on purpose —
    //      "the designate lives somewhere else" is not this lane's defect, and a
    //      migrated designate genuinely is not a resident to embody here.
    //
    // The replacement picks the live, non-embodied resident whose id is NEAREST the
    // stale one, ties to the lower id. Both properties are deliberate:
    //   * Nearest-id, not first-in-bucket: `floor_bucket`'s order is explicitly
    //     unspecified (swap-remove churns it), so indexing it would make the player's
    //     identity depend on the order deaths and migrations happened to splice the
    //     roster. Nearest-id is a pure function of the SET, and the lower-id tie-break is
    //     what keeps it single-valued — without it the two records either side of the
    //     hole are equidistant and bucket order decides again.
    //   * Nearest, not lowest — ПРОСТРАНСТВЕННОГО довода у этого выбора больше НЕТ:
    //     он ссылался на раздачу id по комнатам по кругу (`room = i % kRoomCount`),
    //     которой в population.cpp давно не существует, а место телу теперь даёт
    //     доселение хешем ключа ([game/settle.h]) — соседи по id не соседи по этажу.
    //     Остался первый довод, и его достаточно: ответ есть функция МНОЖЕСТВА.
    //
    // The stale id's own SLOT is excluded from the scan. That is the assertion the
    // generation check exists to make: the slot whose occupant changed is precisely the
    // one the failed check just disqualified, and re-picking it would reproduce the bare-
    // id outcome byte for byte — the newborn who took a dead resident's slot would get
    // the camera anyway, and the check would be unobservable. Recycling IS armed in the
    // shipping build ([src/app/main.cpp] `pool.set_recycling(true)`), so this exclusion is
    // live policy rather than insurance; with it disarmed it would cost nothing at all,
    // since a corpse is then in no bucket (kill() relabels it kNoFloorLabel) and the
    // skipped id could never come up. The one case it gives up on is a floor whose only
    // live non-embodied resident IS that recycled slot, which then designates nobody —
    // same as case 2, and a floor with one resident is not the scenario this guard is for.
    // Asserted, not assumed: [tests/suite_saveload.inl] candidate_slot_recycled case 5.
    //
    // The replacement is stamped back into fm.candidate so the designation is decided
    // once rather than re-derived against a roster that keeps moving.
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

    // ---- ДОСЕЛЕНИЕ (CANON S26, [game/settle.h]) ---------------------------
    // Место каждому телу выдаёт ОДНА система, по зонам модуля и по ФАКТИЧЕСКОЙ
    // геометрии этого прихода. Здесь стояли слепые хеш-координаты из строки
    // пула плюс `place_body_safely`, принимавший клетку без опоры: на открытой
    // геометрии 366 тел из 378 рождались в небе.
    //
    // ПОРЯДОК — ПО ВОЗРАСТАНИЮ id, а не порядком бакета: бакет перетасовывают
    // смерти и миграции (swap-remove), а спор двух тел за одну клетку решает
    // тот, кто пришёл раньше. Первым идёт назначенный игрок — у него спора
    // нет вовсе.
    //
    // Назначенный получает камеру, только если он ЖИТЕЛЬ ЭТОГО ЭТАЖА и ещё не
    // воплощён: назначенный, уехавший на другой этаж, — «никто», как и было
    // ([tests/suite_saveload.inl] candidate_slot_recycled, случай 4).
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

    // ПЕРЕПИСЬ ШВА ВОПЛОЩЕНИЯ (`[voploshenie]`, печать ниже): сколько тел
    // родилось БЕЗ ОПОРЫ и с какой высоты им падать ([sim/physics.h]
    // support_gap_sub). После доселения обязан быть ноль — и это судит гейт.
    std::uint32_t censusBodies = 0, censusStanding = 0, censusVoid = 0;
    std::uint32_t censusDrop[4] = {0, 0, 0, 0}; // ≤1 м, ≤3 м, ≤10 м, выше
    float censusMaxM = 0.0f;
    bool cameraGiven = false;

    for (NpcId id : order) {
        // Bucket residents are alive by construction (kill/leave drop them). Skip
        // anyone already embodied — e.g. the player, labelled with this floor but
        // currently standing on another.
        if (pool.embodied(id)) continue;
        // ...and skip the record the CALLER is going to embody as the player
        // itself. The `embodied` test above cannot cover it across a save:
        // `NpcPool::save_rows` deliberately strips `NpcEmbodied` ("bodies never
        // survive a save") and `load_rows` strips it again, so on the F9 path the
        // player's row reads NOT embodied. With a valid `playerId` passed in, the
        // designate branch below is skipped, this loop embodied the player's row
        // as an ordinary resident, and main then called `embody_as_player` on the
        // SAME id — `embody()` creates unconditionally, so the run came back with
        // a camera-less clone sharing the player's pool row (damage to it drained
        // the player's HP). Only bites when the saved floor equals the row's own
        // floor label, i.e. F9 on the starting floor. [problems.md] §25.
        //
        // Deliberately NOT also guarding inside `embody()`: making it return null
        // for an already-embodied id would turn this duplicate into a NULL player
        // at main.cpp's unguarded `reg.get<Transform>(player)` (§28.1) — a crash
        // in place of a clone. The skip belongs where the caller's intent is known.
        if (id == playerId) continue;

        // МЕСТО — ДО ТЕЛА ([settle.h] embody_settled). Места нет — тела нет,
        // запись остаётся холодной («на числе» в макросиме), счёт идёт вслух.
        //
        // КАМЕРА — ПЕРВОМУ ВОПЛОЩЁННОМУ, а первым в порядке стоит назначенный:
        // обычно это он и есть. Если ему негде встать, камеру получает
        // следующее тело — особого пути размещения «для игрока» нет (игрок не
        // особенный), а вход без носителя камеры приложению не пережить.
        const bool asPlayer = needPlayer && !cameraGiven;
        const Entity e =
            embody_settled(ecs, pool, id, layer, settle, fm.seed, asPlayer);
        if (e == entt::null) continue;
        if (asPlayer) {
            playerId = id;
            outPlayer = e;
            cameraGiven = true;
            if (id != designate) fm.candidate = pool.handle(id);
            // НАЧАЛО ПОЕЗДКИ — шаг НОВОЙ ИГРЫ (вход без игрока), а не ветка
            // клока: тело, ставшее носителем камеры здесь, начинает сытым
            // (решение владельца 2026-11-14, [game/needs.h] needs_new_trip).
            needs_new_trip(pool, id);
            // ГЕРОЙ НОВОЙ ИГРЫ — «СВОИ» (владелец 2026-12-01, CANON S19: «в
            // начале он один, но смысл в этом»): строка вражды — номер
            // фракции записи. Здесь, а не в двери камеры: вселение фракцию не
            // меняет. Назначенный стал «Своим» ещё до места (выше); сюда
            // доходит и запасной носитель, если назначенному места не нашлось.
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
    // Счёт всегда вслух (S11), каждым входом на этаж: «родилось в воздухе» —
    // число, по которому следующий заход видит регрессию, а не чувствует её.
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
    // A FLOOR ENTRY IS THREE STEPS ([floor_gen.h]), and the middle one is a FORK.
    //
    //   1. LAWS      — always. The module says what kind of place this is:
    //                  gravity frame, registries. Not in the snapshot, because
    //                  it is a property of the MODULE, not of the saved bytes.
    //   2. GEOMETRY  — restored from the floor's snapshot if it was ever
    //                  visited, generated from (seed, number) if it was not.
    //                  One or the other, never both.
    //   3. RULES     — run ONLY on a fresh floor (!restored): since fluid
    //                  became kMatWater sub-voxels in MacroGrid/sub_material,
    //                  the snapshot and delta ALREADY hold its modified state
    //                  (save.cpp includes floor_apply_rules in the delta
    //                  baseline). Re-running rules on restored refilled
    //                  drained sumps.
    const auto t0 = std::chrono::steady_clock::now();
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

    // ОБХОД РОЖДЕНИЯ — здесь, потому что содержимое этажа только что стало
    // окончательным, и ОБЕИМИ ветками: вопрос «что в этой клетке» не зависит
    // от того, пришла она с диска или из генератора ([world/floor_awaken.h]).
    // Один проход отвечает разом за агрегаты сред и за инвариант страницы
    // (CANON S16.9) — до него их было четыре, каждый со своим разрешением
    // страницы.
    const FloorAwakenStats awake = floor_awaken(w);
    // ФРОНТИР РОЖДЕНИЯ — сразу за обходом (тот схлопнул бы раскрытое) и тоже
    // обеими ветками: страницы вокруг подвижной материи раскрывает тот, кто
    // владеет миром этажа до свопа, а не главный поток в кадре входа
    // (лифт-лимб, шаг 2; [world/floor_awaken.h]).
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

    // ЩИТ лифтов — ПОСЛЕ развилки, ОБЕИМИ ветками: маска не в снимке
    // (чистая функция сетки), restore обязан получить её так же, как
    // generate ([world/protect.h], решение владельца 2026-08-27).
    stamp_lift_protection(w);

    // Antourage AFTER the geometry: it READS the finished grid as context and
    // never writes it ([antourage.md] — the dressing is mesh on anchors, so
    // nav has nothing to route around and does not care where in the load this
    // runs). Deterministic in (grid, number, seed) — a recycled slot re-bakes
    // bit-for-bit like the geometry itself, which is why nothing is persisted.
    // Returned, not stored: the member write is the ECS half's job (a worker
    // has no business near antourage_[]).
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

    // Seed the cold crowd exactly once, on the first ever load. The crowd IS
    // pool.floor_bucket(number) once seed_floor_from_spec has labelled every
    // record it spawned — no frozen id range, so a macro migration in/out of
    // this floor is reflected on the next load (master_prompt #9/#10b).
    seed_module_once(pool, fm);

    // Take a recyclable physical layer and rebuild the floor's geometry into it.
    // generate_floor clears to air first, so a recycled slot regenerates the
    // floor bit-for-bit (floor_gen.h) — no layout is ever persisted.
    LayerId slot = alloc_slot();
    if (slot == kInvalidLayer) return out; // slot pool exhausted (should not happen)
    // Everything from here to set_resident that touches the slot's World is the
    // WORLD HALF — see build_world_half below. What remains in THIS function is
    // the ECS half: residency, the (test-only) nav bake, the crowd.
    antourage_[m] = build_world_half(stack.layer(slot), fm.number, fm.kind, fm.seed);
    reg.set_resident(m, slot);

    // Bring up this floor's navigation into a per-module holder that lives only
    // while the floor is resident (performance.md "bake at load, tick in O(1)").
    // The geometry was just rebuilt deterministically above, so this is the
    // freeze -> bake -> resume seam: the coarse next-hop graph plus the 64 flow
    // fields + nearest-node field, ~130 MiB, all freed again in unload.
    //
    // ДИСКОВАЯ МЕМОИЗАЦИЯ (C.2b) СНЕСЕНА 2026-09-30 вместе с [game/nav_cache.*].
    // Она включалась `set_nav_cache_dir`, и ЕДИНСТВЕННЫМ вызывающим был тест:
    // в игре каталог всегда оставался пустым, то есть 2 282 строки кода и сьюта
    // обслуживали ветку, которая в живом прогоне не исполнялась ни разу. Сверх
    // того ключ не нёс `genVersion` (в отличие от ключа сейва), а шапка модуля
    // стояла на ложной посылке «в дереве нет рантайм-мутации вокселей» при
    // живых карве, двери и автомате — то есть подключать пришлось бы ПОЧИНИВ.
    // Решение владельца: убить. problems.md §83.
    //
    // РЕШЁТОЧНЫЙ БЕЙК ЭТАЖА СНЕСЁН 2026-10-12 (§88/F.2 шаг 3) вместе с
    // `FloorNav`/`nav_at`/`set_nav_bake`. Он был выключен по умолчанию и имел
    // РОВНО ОДНОГО вызывающего — свой собственный тест (`test_streamed_nav`), а
    // продукт его не читал никто: приложение ходит по зонам, которые печёт
    // `game::RebakeScheduler`. Это второй случай той же болезни в этом файле
    // (первый — дисковая мемоизация выше): путь, живущий только собственным
    // тестом, есть будущая вторая реализация, и тест умер вместе с предметом.
    // [problems.md] §26 закрыт не выключателем, а сносом.

    fm.bodies.clear();
    const std::unique_ptr<FloorRooms> zones =
        declare_zones(fm.number, fm.kind, fm.seed);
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
    if (slot == kInvalidLayer) return false; // слотов нет (не должно случаться)

    prebuildModule_ = m;
    prebuildSlot_ = slot;
    prebuildBake_.reset();
    prebuildZones_.reset();
    prebuildWorldMs_ = 0.0f;

    // Задание — build_world_half над World слота. Значения, не ссылки в
    // modules_ (контракт build_world_half); слотом до take_prebuilt() владеет
    // только воркер, а prebuildBake_/prebuildWorldMs_ он пишет под тем же
    // release/acquire-порядком (см. комментарий у членов в .h).
    World& w = stack.layer(slot);
    const int num = modules_[m].number;
    const FloorKind kind = modules_[m].kind;
    const std::uint32_t seed = modules_[m].seed;
    outJob = [this, &w, num, kind, seed]() {
        const auto t0 = std::chrono::steady_clock::now();
        auto bake = build_world_half(w, num, kind, seed);
        auto zones = declare_zones(num, kind, seed);
        prebuildWorldMs_ = std::chrono::duration<float, std::milli>(
                               std::chrono::steady_clock::now() - t0)
                               .count();
        prebuildBake_ = std::move(bake);
        prebuildZones_ = std::move(zones);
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

    // Тот же хвост, что у ensure_loaded, в том же порядке — минус тест-онли
    // nav-блок (запекание — собственность RebakeScheduler, закон дверей).
    // Сидинг здесь, а не в begin: pool трогается только на главном потоке; в
    // апе все модули давно засеяны seed_all_modules — ветка для голых стеков.
    seed_module_once(pool, fm);
    antourage_[m] = std::move(prebuildBake_);
    reg.set_resident(m, slot);
    fm.bodies.clear();
    // Зоны построил воркер вместе с миром; голый стек без воркера строит их
    // здесь же — тем же вызовом, не вторым законом.
    const std::unique_ptr<FloorRooms> zones =
        prebuildZones_ ? std::move(prebuildZones_)
                       : declare_zones(fm.number, fm.kind, fm.seed);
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

    // ЗДЕСЬ СТОЯЛ `ai_release` (снят 2026-11-09 вместе с токеном). Контракт
    // выгрузки был нужен ровно потому, что токен был ПЕРСИСТЕНТНЫМ: тело,
    // пережившее переработку слоя без destroy, оставалось бы с чужим токеном и
    // пропускалось прогулкой НАВСЕГДА. Заявка ведения живёт ОДИН ТИК
    // ([game/guide.h]), поэтому класс снят по построению — гасить нечего.

    // Fold every live body back into its cold record (position persists in the
    // row). ТЕЛО ПРИНАДЛЕЖИТ СЛОЮ, НА КОТОРОМ СТОИТ: поездка на лифте переносит
    // живое тело на другой слой ([game/elevator.cpp]), а в списке модуля отбытия
    // оно остаётся записанным — свёртка по списку уничтожила бы уехавшего.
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

    // Sweep whatever ELSE still lives on this layer.
    //
    // Folding fm.bodies only covers the embodied crowd. Entity kinds created outside
    // it — pickups dropped by loot_dead_mobs, in-flight projectiles, containers —
    // kept Transform.layer pointing at a slot about to be recycled, and nothing ever
    // destroyed them. LevelStack never pops, so stack.valid(layer) stayed true and
    // physics_step kept paying a full swept-AABB step per orphan for the rest of the
    // session. Worse: with keepRadius 0 the free list holds two slots, so the second
    // ride handed this slot straight back, generate_floor rewrote the geometry around
    // the orphans, and body_pass drew floor N's gold on floor N+2 where the pickup sweep (now pickup_take)
    // would bank it — an economy bug, not only a tick-budget one. floors.md "nothing
    // is persisted floor-to-floor except the folded-back records themselves" and
    // main.cpp's "exactly one floor's worth is ever simulated" were both false in
    // writing until this swept.
    //
    // Reuses fm.bodies as scratch: it was just cleared and keeps its capacity, so
    // this costs no allocation. Two-phase because destroying inside a view
    // invalidates the iterator. The CameraTag holder is exempt — unload() is public
    // API and must never evict the body the player is looking through.
    auto onLayer = ecs.view<const Transform>();
    for (auto e : onLayer) {
        if (onLayer.get<const Transform>(e).layer != layer) continue;
        if (ecs.all_of<CameraTag>(e)) continue;
        fm.bodies.push_back(e);
    }
    for (Entity e : fm.bodies) {
        if (ecs.valid(e)) ecs.destroy(e);
    }
    fm.bodies.clear();

    // Recycle the physical layer (its World stays allocated in the stack, ready to
    // be regenerated for the next floor — dense over sparse, performance.md) and
    // break the module's residency.
    free_slot(layer);
    reg.evict(m);
    (void)stack;
}

const AntourageBake* FloorStreamer::antourage_at(const FloorRegistry& reg,
                                                 int number) const {
    ModuleId m = reg.module_at(number);
    if (m == kInvalidModule) return nullptr;
    return antourage_[m].get();
}

const AntourageBake* FloorStreamer::antourage_at_layer(const FloorRegistry& reg,
                                                       LayerId layer) const {
    if (layer == kInvalidLayer) return nullptr;
    for (ModuleId m = 0; m < kMaxModules; ++m)
        if (reg.layer_of(m) == layer) return antourage_[m].get();
    return nullptr;
}

void FloorStreamer::keep_only(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                              NpcPool& pool, int activeNumber) {
    for (ModuleId m = 0; m < next_; ++m) {
        FloorModule& fm = modules_[m];
        if (!fm.used) continue;
        if (reg.layer_of(m) == kInvalidLayer) continue; // already cold
        int d = fm.number - activeNumber;
        if (d < 0) d = -d;
        if (d > keepRadius_) unload(stack, reg, ecs, pool, fm.number);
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

    // The nearest labelled floor on that side, NOT fromFloor + dir. A sparse stack
    // is legal (floor numbers are mutable labels, not indices) and `+dir` lands on
    // nothing for most of one. [floor_registry.h next_labelled_floor]
    const int dstFloor = next_labelled_floor(reg, fromFloor, dir);
    if (dstFloor == fromFloor) return r; // end of the stack
    return teleport(stack, reg, ecs, pool, player, fromFloor, dstFloor, arrivalCoord,
                    playerId);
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

    if (toFloor == fromFloor) return r;                     // already there
    if (reg.module_at(toFloor) == kInvalidModule) return r; // no such floor -> no-op

    // Load the destination on demand. playerId is valid here, so its crowd is
    // embodied as plain bodies and the player (embodied on the source) is skipped;
    // then the elevator moves the player across.
    ensure_loaded(stack, reg, ecs, pool, toFloor, playerId);
    // Hand the elevator the resolved delta so it agrees with the module that
    // was just loaded. Passing a raw direction would move the player to a floor
    // whose geometry is not resident. landHub plants the cabin when the call is
    // a fast-travel ride ([elevators.md] §24); -1 keeps mirrored x/y.
    RideResult ride = ride_elevator(ecs, pool, reg, player, fromFloor,
                                    toFloor - fromFloor, arrivalCoord, landHub);
    if (!ride.moved) return ride;


    // The ride moved the SAME body onto the destination layer; adopt it into the
    // destination module so a later unload folds it, then prune to the kept window
    // — which folds the whole departed crowd back into the cold pool (the body
    // that rode away is skipped there: it stands on another layer).
    ModuleId dm = reg.module_at(toFloor);
    if (dm != kInvalidModule) modules_[dm].bodies.push_back(ride.player);
    keep_only(stack, reg, ecs, pool, toFloor);
    return ride;
}

} // namespace giga::game
