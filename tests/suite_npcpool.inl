#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#include "ecs/registry.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/floor_stream.h"
#include "game/macro_sim.h"
#include "game/npc_pool.h"
#include "game/population.h"
#include "world/level_stack.h"

static void test_npcpool_all() {
    { // ---- the signed floor column round-trips the whole legal range ----
        static_assert(kMinFloor == -127 && kMaxFloor == 127,
                      "the range the round-trip below has to cover ([floors.md])");

        NpcPool pool;
        pool.init();
        NpcId id = pool.spawn();

        pool.set_floor(id, -50);
        CHECK(pool.floor(id) == -50);
        pool.set_floor(id, 0);
        CHECK(pool.floor(id) == 0);

        // Every label FloorRegistry will accept, not just the demo stack's. Rolled up
        // into one CHECK so a width regression reports once instead of 255 times.
        bool allRoundTrip = true;
        for (int f = kMinFloor; f <= kMaxFloor; ++f) {
            pool.set_floor(id, static_cast<std::int16_t>(f));
            if (pool.floor(id) != f) allRoundTrip = false;
        }
        CHECK(allRoundTrip);
    }

    { // ---- the seeding path stores a descending floor as a negative number ----
        NpcPool pool;
        pool.init();
        const FloorSpec& spec = floor_spec(FloorKind::Padic);
        // -50 is the deepest demo floor and a Derelict, so this is literally the
        // record the shipping stack seeds last.
        const NpcId cand = seed_floor_from_spec(pool, -50, spec, /*seed=*/77u);
        CHECK(cand != kInvalidNpc);
        CHECK(pool.count() == spec.population);

        bool allLabelled = true;
        for (NpcId id = 0; id < pool.count(); ++id)
            if (pool.floor(id) != -50) allLabelled = false;
        CHECK(allLabelled);

        // And the label is not merely non-zero: it must be NEGATIVE, which is the
        // property an unsigned column could never hold.
        CHECK(pool.floor(0) < 0);
    }

    { // ---- FloorStreamer hands the module number through uncast ----
        // The end-to-end path: add_module(-50) -> ensure_loaded -> seed_floor_from_spec
        // -> pool.floor(). This is the call chain that carried the cast.
        Registry ecs;
        NpcPool pool;
        pool.init();
        FloorRegistry reg;
        LevelStack stack;

        FloorStreamer stream;
        stream.init(stack, /*keepRadius=*/0);
        const ModuleId m =
            stream.add_module(reg, /*number=*/-50, FloorKind::Padic, /*seed=*/4242u);
        CHECK(m != kInvalidModule);

        NpcId playerId = kInvalidNpc;
        const LoadResult r = stream.ensure_loaded(stack, reg, ecs, pool, -50, playerId);
        CHECK(r.layer != kInvalidLayer);
        CHECK(pool.count() == floor_spec(FloorKind::Padic).population);
        CHECK(ecs.valid(r.player));
        if (ecs.valid(r.player)) {
            const NpcId pid = ecs.get<NpcRef>(r.player).id;
            const Needs fresh = needs_roll(giga::hash_u32(pid + 1u));
            CHECK(pool.needs(pid).seeded == 1);
            CHECK(pool.needs(pid).water == fresh.water);
        }

        bool allNegative = true;
        for (NpcId id = 0; id < pool.count(); ++id)
            if (pool.floor(id) != -50) allNegative = false;
        CHECK(allNegative);
    }

    { // ---- live-row bookkeeping is untouched by the allocation change ----
        NpcPool pool;
        pool.init();
        CHECK(pool.capacity() == kNpcPoolSize);
        CHECK(pool.count() == 0);
        CHECK(pool.alive() == 0);
        CHECK(pool.reserve_remaining() == kNpcPoolSize);

        NpcId ids[5] = {};
        for (int i = 0; i < 5; ++i) ids[static_cast<std::size_t>(i)] = pool.spawn();
        CHECK(ids[0] == 0 && ids[4] == 4);      // the id IS the slot index
        CHECK(pool.count() == 5u);
        CHECK(pool.alive() == 5u);
        CHECK(pool.reserve_remaining() == kNpcPoolSize - 5u);

        pool.kill(ids[2]);
        CHECK(pool.count() == 5u);              // high-water mark never decreases
        CHECK(pool.alive() == 4u);
        CHECK(pool.valid(ids[2]) && !pool.alive(ids[2]));
        // Recycling is OFF by default, so this is still the never-reclaim pool the rest
        // of the tree is written against ([npc_pool.h] "Slot recycling").
        CHECK(!pool.recycling());
        CHECK(pool.free_slots() == 0u);
        CHECK(pool.spawn() == 5u);              // the dead slot is never handed back
        CHECK(pool.count() == 6u);
        CHECK(pool.alive() == 5u);

        // Now touch every lazily-allocated column. None of them participates in the
        // bookkeeping, so all five totals must be bit-identical afterwards.
        const std::uint32_t c = pool.count();
        const std::uint32_t a = pool.alive();
        pool.relations(ids[0])[0].target = 7u;
        pool.relations(ids[0])[0].affinity = -100;
        pool.set_name(ids[0], "Ivan", "Petrov");
        pool.level(ids[0]) = 7;
        CHECK(pool.count() == c);
        CHECK(pool.alive() == a);
        CHECK(pool.reserve_remaining() == kNpcPoolSize - c);
        CHECK(pool.valid(ids[2]) && !pool.alive(ids[2]));
        CHECK(pool.alive(ids[0]));

        // ...and the values landed on the right rows, with neighbours untouched.
        CHECK(pool.relations(ids[0])[0].target == 7u);
        CHECK(pool.relations(ids[0])[0].affinity == -100);
        CHECK(pool.relations(ids[1])[0].target == kInvalidNpc);
        CHECK(std::strcmp(pool.name(ids[0]).data(), "Ivan") == 0);
        CHECK(std::strcmp(pool.surname(ids[0]).data(), "Petrov") == 0);
        CHECK(pool.name(ids[1])[0] == '\0');
        CHECK(pool.level(ids[0]) == 7 && pool.level(ids[1]) == 1);
    }

    { // ---- an untouched DEMAND column reads blank rather than out of bounds ----
        NpcPool pool;
        pool.init();
        CHECK(pool.name(0)[0] == '\0');
        CHECK(pool.surname(0)[0] == '\0');
        CHECK(pool.name(kNpcPoolSize - 1u)[0] == '\0');
        CHECK(&pool.name(0) == &kBlankName);      // the fallback, not a real row
        CHECK(&pool.surname(0) == &kBlankName);
    }

    { // ---- LIVE columns survive a geometric resize with every row intact ----
        NpcPool pool;
        pool.init();
        constexpr std::uint32_t n = 5000;
        static_assert(n > kNpcLazyChunk, "the run must cross a growth boundary");

        for (std::uint32_t i = 0; i < n; ++i) {
            const NpcId id = pool.spawn();
            pool.age(id) = static_cast<std::uint8_t>(1u + i % 90u);
            pool.sex(id) = (i & 1u) ? SexFemale : SexMale;
            pool.level(id) = static_cast<std::uint8_t>(1u + i % 100u);
        }
        CHECK(pool.count() == n);
        CHECK(pool.alive() == n);

        bool intact = true;
        for (std::uint32_t i = 0; i < n; ++i) {
            const NpcId id = i;
            if (pool.age(id) != static_cast<std::uint8_t>(1u + i % 90u)) intact = false;
            if (pool.sex(id) != ((i & 1u) ? SexFemale : SexMale)) intact = false;
            if (pool.level(id) != static_cast<std::uint8_t>(1u + i % 100u))
                intact = false;
        }
        CHECK(intact);
    }

    { // ---- THE MEASUREMENT: what init() stopped allocating ----
        // The capacity is exactly 2^20, so 1 B of row width == 1.0 MiB of table and
        // every figure here is just a row width.
        constexpr std::size_t kRow = static_cast<std::size_t>(kNpcPoolSize);
        constexpr std::size_t kOldTable = 740u * kRow;   // all 16 columns assign()ed
        // Горячая арена 2^14 — единственный монолит: ряд целиком (inv + needs +
        // rel + имена) преаллокирован при init() и больше никогда не аллокируется
        constexpr std::size_t kHotRowBytes = sizeof(Inventory) + sizeof(Needs) +
                                             sizeof(std::array<Relationship, kRelSlots>) +
                                             2u * kNameLen;
        constexpr std::size_t kHotArenaBytes = kHotRowBytes * kHotSlots;
        // Мелкие eager-колонки (LIVE 5 Б + флаги/координаты/RPG): ≤ 40 Б/строку —
        // всё тяжёлое (inventory 512, needs 16, имена 48, отношения 128) ушло в
        // холодные DEMAND-чанки по 4096 строк
        constexpr std::size_t kEagerPerRow = 40u;

        NpcPool pool;
        pool.init();
        const std::size_t afterInit = pool.resident_bytes();
        std::printf("  npcpool: init() holds %.1f MiB (hot arena %.1f MiB + "
                    "eager ≤ %zu B/row; was %.1f MiB monolith)\n",
                    static_cast<double>(afterInit) / (1024.0 * 1024.0),
                    static_cast<double>(kHotArenaBytes) / (1024.0 * 1024.0),
                    kEagerPerRow,
                    static_cast<double>(kOldTable) / (1024.0 * 1024.0));
        // Нижняя граница — сам монолит: арена обязана лежать целиком сразу
        CHECK(afterInit >= kHotArenaBytes);
        // Верхняя — монолит + мелкие eager-колонки с запасом на корзины этажей
        CHECK(afterInit <= kHotArenaBytes + kEagerPerRow * kRow + 8u * 1024u * 1024u);
        CHECK(kOldTable - afterInit >= 554u * kRow - kEagerPerRow * kRow); // ≥ 514 Б/строку

        const NpcId id = pool.spawn();
        const std::size_t afterSpawn = pool.resident_bytes();
        CHECK(afterSpawn - afterInit >= 16u * 1024u);
        CHECK(afterSpawn - afterInit < (sizeof(RpgStats) + 8u) * kNpcLazyChunk + 32u * 1024u);

        using RelRow = std::array<Relationship, kRelSlots>;
        static_assert(sizeof(RelRow) == 128, "16 x 8 B; the 128 MiB figure needs it");
        pool.relations(id)[0].affinity = 1;
        const std::size_t afterRel = pool.resident_bytes();
        CHECK(afterRel > afterSpawn);
        CHECK(afterRel - afterSpawn >= static_cast<std::size_t>(kNpcLazyChunk) *
                                           sizeof(RelRow)); // 512 KB
        CHECK(afterRel - afterSpawn < 2u * static_cast<std::size_t>(kNpcLazyChunk) *
                                          sizeof(RelRow));
        CHECK(afterRel < kOldTable - 150u * kRow); // still far under the old table
    }

    { // ---- the demo stack's whole population, measured ----
        NpcPool pool;
        pool.init();
        const std::size_t base = pool.resident_bytes();
        for (int i = 0; i < 1930; ++i) (void)pool.spawn();
        CHECK(pool.count() == 1930u);
        CHECK(pool.alive() == 1930u);
        const std::size_t live = pool.resident_bytes() - base;
        std::printf("  npcpool: 1930-record demo stack adds %u B of LIVE columns "
                    "(72 B/row eager would be 72.0 MiB)\n",
                    static_cast<unsigned>(live));
        CHECK(live < (sizeof(RpgStats) + 8u) * kNpcLazyChunk + 32u * 1024u);
        CHECK(pool.resident_bytes() < 576u * static_cast<std::size_t>(kNpcPoolSize));
    }

    { // ---- kill() IS IDEMPOTENT: alive() cannot be double-decremented ----
        NpcPool pool;
        pool.init();
        NpcId ids[8] = {};
        for (int i = 0; i < 8; ++i) ids[static_cast<std::size_t>(i)] = pool.spawn();
        CHECK(pool.alive() == 8u);

        pool.kill(ids[3]);
        CHECK(pool.alive() == 7u);
        pool.kill(ids[3]);                       // <-- the old code said 6
        CHECK(pool.alive() == 7u);
        pool.kill(ids[3]);
        pool.kill(ids[3]);
        CHECK(pool.alive() == 7u);
        CHECK(pool.count() == 8u);               // and nothing else moved
        CHECK(!pool.alive(ids[3]));
        CHECK(pool.valid(ids[3]));

        // Killing a never-allocated id is also a no-op (valid() guards it), including one
        // inside the untouched reserve and the kInvalidNpc sentinel itself.
        pool.kill(ids[7] + 1u);
        pool.kill(kNpcPoolSize - 1u);
        pool.kill(kInvalidNpc);
        CHECK(pool.alive() == 7u);
        CHECK(pool.count() == 8u);

        NpcPool big;
        big.init();
        for (std::uint32_t i = 0; i < 200u; ++i) (void)big.spawn();
        for (std::uint32_t i = 0; i < 100u; ++i) {
            big.kill(i);
            big.kill(i);
        }
        CHECK(big.count() == 200u);
        CHECK(big.alive() == 100u);   // old code: 0
        std::uint32_t counted = 0;
        for (NpcId id = 0; id < big.count(); ++id)
            if (big.alive(id)) ++counted;
        CHECK(counted == big.alive()); // the maintained counter equals the scan
    }

    { // ---- a spawn/kill/spawn cycle REUSES the slot, oldest death first ----
        NpcPool pool;
        pool.init();
        pool.set_recycling(true);
        CHECK(pool.recycling());

        NpcId ids[6] = {};
        for (int i = 0; i < 6; ++i) ids[static_cast<std::size_t>(i)] = pool.spawn();
        CHECK(pool.count() == 6u);
        CHECK(pool.free_slots() == 0u);
        CHECK(pool.recycled() == 0u);

        // One death, one birth: the SAME slot comes back and the high-water mark does not
        // move. This is the whole point — the tail is finite, the free list is not.
        pool.kill(ids[2]);
        CHECK(pool.free_slots() == 1u);
        CHECK(pool.alive() == 5u);
        const NpcId again = pool.spawn();
        CHECK(again == ids[2]);
        CHECK(pool.count() == 6u);          // NOT 7: no tail slot was consumed
        CHECK(pool.alive() == 6u);
        CHECK(pool.free_slots() == 0u);
        CHECK(pool.recycled() == 1u);
        CHECK(pool.alive(again));
        CHECK(pool.floor(again) == kNoFloorLabel);   // a fresh record is on no floor

        pool.kill(ids[4]);
        pool.kill(ids[0]);
        pool.kill(ids[3]);
        CHECK(pool.free_slots() == 3u);
        CHECK(pool.spawn() == ids[4]);
        CHECK(pool.spawn() == ids[0]);
        CHECK(pool.spawn() == ids[3]);
        CHECK(pool.free_slots() == 0u);
        CHECK(pool.count() == 6u);
        CHECK(pool.recycled() == 4u);
        // Queue empty again -> back to bumping the tail.
        CHECK(pool.spawn() == 6u);
        CHECK(pool.count() == 7u);

        CHECK(pool.reserve_remaining() == kNpcPoolSize - 7u);
        pool.kill(1u);
        pool.kill(5u);
        CHECK(pool.free_slots() == 2u);
        CHECK(pool.reserve_remaining() == kNpcPoolSize - 7u + 2u);

        // Disarming forgets the queue rather than leaving one nothing will drain.
        pool.set_recycling(false);
        CHECK(pool.free_slots() == 0u);
        CHECK(pool.reserve_remaining() == kNpcPoolSize - 7u);
        CHECK(pool.spawn() == 7u);          // tail again, exactly as before this lane
    }

    { // ---- a DOUBLE kill cannot queue one slot twice ----
        NpcPool pool;
        pool.init();
        pool.set_recycling(true);
        const NpcId a = pool.spawn();
        const NpcId b = pool.spawn();
        CHECK(b == 1u);
        CHECK(pool.alive() == 2u);

        pool.kill(a);
        pool.kill(a);
        pool.kill(a);
        CHECK(pool.free_slots() == 1u);      // old code: 3
        CHECK(pool.alive() == 1u);

        // The queue holds exactly ONE slot, so the second birth has to reach the tail.
        const NpcId r0 = pool.spawn();
        const NpcId r1 = pool.spawn();
        CHECK(r0 == a);
        CHECK(r1 != r0);                     // old code: r1 == r0 == a
        CHECK(r1 == 2u);                     // ...the tail, because the queue was empty
        CHECK(pool.count() == 3u);
        CHECK(pool.alive() == 3u);
        CHECK(pool.recycled() == 1u);
        // The standing invariant: a queued slot is a dead slot and is queued once, so the
        // queue can never be longer than the corpse count.
        CHECK(pool.free_slots() <= pool.count() - pool.alive());
    }

    { // ---- ARMING rebuilds the queue from the alive bits ----
        NpcPool pool;
        pool.init();
        CHECK(!pool.recycling());
        for (int i = 0; i < 10; ++i) (void)pool.spawn();
        CHECK(pool.count() == 10u);

        // Four deaths in a deliberately NON-ascending order, while recycling is OFF.
        pool.kill(7u);
        pool.kill(2u);
        pool.kill(9u);
        pool.kill(4u);
        CHECK(pool.alive() == 6u);
        CHECK(pool.free_slots() == 0u);                     // nothing queued: still off
        CHECK(pool.reserve_remaining() == kNpcPoolSize - 10u);

        pool.set_recycling(true);
        CHECK(pool.free_slots() == 4u);                     // all four corpses reclaimed
        CHECK(pool.reserve_remaining() == kNpcPoolSize - 10u + 4u);
        CHECK(pool.alive() == 6u);                          // and nobody was revived
        CHECK(pool.count() == 10u);

        CHECK(pool.spawn() == 2u);
        CHECK(pool.spawn() == 4u);
        CHECK(pool.spawn() == 7u);
        CHECK(pool.spawn() == 9u);
        CHECK(pool.free_slots() == 0u);
        CHECK(pool.count() == 10u);                         // the tail never moved
        CHECK(pool.alive() == 10u);
        CHECK(pool.recycled() == 4u);

        pool.kill(3u);
        CHECK(pool.free_slots() == 1u);
        pool.set_recycling(true);
        pool.set_recycling(true);
        CHECK(pool.free_slots() == 1u);
        CHECK(pool.spawn() == 3u);
        CHECK(pool.spawn() == 10u);                         // queue empty -> tail
        CHECK(pool.count() == 11u);

        // Round trip: disarm drops the queue, re-arm gets it back. That is exactly the
        // property a save/load pair needs — the rows are the truth, the queue is derived.
        pool.kill(5u);
        pool.kill(1u);
        CHECK(pool.free_slots() == 2u);
        pool.set_recycling(false);
        CHECK(pool.free_slots() == 0u);
        pool.set_recycling(true);
        CHECK(pool.free_slots() == 2u);
        CHECK(pool.spawn() == 1u);          // ascending on rebuild, not the kill order
        CHECK(pool.spawn() == 5u);
        CHECK(pool.free_slots() == 0u);
        CHECK(pool.count() == 11u);
        CHECK(pool.alive() == 11u);
        CHECK(pool.free_slots() <= pool.count() - pool.alive());
    }

    { // ---- a recycled row carries NO stale data, in ANY column ----
        NpcPool pool;
        pool.init();
        pool.set_recycling(true);
        const NpcId a = pool.spawn();
        const NpcId keep = pool.spawn();      // a neighbour, to prove the blast radius

        pool.faction(a) = 4;
        pool.hp(a) = 77;
        pool.rpg(a).level = 3; // вычисляемый максимум 102 — отличим от чистого листа
        pool.cx(a) = 11;
        pool.cy(a) = 22;
        pool.cz(a) = 33;
        pool.height_mm(a) = 1870;
        pool.age(a) = 61;
        pool.sex(a) = SexFemale;
        pool.level(a) = 12;
        pool.rpg(a).xp = 5000;
        pool.rpg(a).psi = 3;
        pool.rpg(a).attrPoints = 4;
        pool.rpg(a).attr[2] = 9;
        pool.set_name(a, "Ivan", "Petrov");
        pool.set_player(a, true);
        pool.set_embodied(a, true);
        pool.set_floor(a, -50);
        pool.inventory(a).at(0, 0).item = item_of_row(42);
        pool.inventory(a).at(7, 7).count = 3;
        pool.needs(a).food = 12.5f;
        pool.needs(a).poo = 9.0f;
        pool.needs(a).seeded = 1;
        pool.relations(a)[0].target = keep;
        pool.relations(a)[0].affinity = -100;
        pool.relations(a)[static_cast<std::size_t>(kRelSlots - 1)].target = 3u;
        // The neighbour gets data too, so "reset the wrong row" is caught as well.
        pool.set_name(keep, "Anna", "Ivanova");
        pool.level(keep) = 7;
        pool.set_floor(keep, -50);
        pool.needs(keep).food = 50.0f;
        pool.relations(keep)[0].target = a;

        CHECK(pool.floor_bucket(-50).size() == 2u);
        pool.kill(a);
        CHECK(pool.floor_bucket(-50).size() == 1u);   // a corpse leaves the roster

        const NpcId reborn = pool.spawn();
        CHECK(reborn == a);
        CHECK(pool.alive(reborn));

        // EAGER columns.
        CHECK(pool.flags(reborn) == static_cast<std::uint8_t>(NpcAlive));
        CHECK(!pool.embodied(reborn));
        CHECK(!pool.is_player(reborn));            // NpcPlayer must not come back
        CHECK(pool.faction(reborn) == 0);
        // Максимум — вычисляемый ([npcs.md]): у чистого листа это 100, не ноль;
        // ноль остаётся только у hp.
        CHECK(pool.hp(reborn) == 0 && pool.max_hp(reborn) == 100);
        CHECK(pool.cx(reborn) == 0 && pool.cy(reborn) == 0 && pool.cz(reborn) == 0);
        CHECK(pool.height_mm(reborn) == 0);
        CHECK(pool.inventory(reborn).empty());
        CHECK(pool.inventory(reborn).at(7, 7).count == 0);
        // Needs: blank means `seeded == 0` ("clock never rolled"), NOT a starving body.
        CHECK(pool.needs(reborn).seeded == 0);
        CHECK(pool.needs(reborn).food == 0.0f);
        CHECK(pool.needs(reborn).poo == 0.0f);
        // LIVE columns.
        CHECK(pool.age(reborn) == 0);
        CHECK(pool.sex(reborn) == SexUnset);
        // Лист анкеты — чистый целиком (NSDMI): уровень 1, пси 100, ни опыта,
        // ни очков, ни атрибутов покойного.
        CHECK(pool.level(reborn) == 1);
        CHECK(pool.rpg(reborn).xp == 0u && pool.rpg(reborn).psi == 100u);
        CHECK(pool.rpg(reborn).attrPoints == 0u && pool.rpg(reborn).attr[2] == 0u);
        CHECK(pool.name(reborn)[0] == '\0');
        CHECK(pool.surname(reborn)[0] == '\0');
        CHECK(pool.relations(reborn)[0].target == kInvalidNpc);
        CHECK(pool.relations(reborn)[0].affinity == 0);
        CHECK(pool.relations(reborn)[static_cast<std::size_t>(kRelSlots - 1)].target ==
              kInvalidNpc);
        // Floor membership and the bucket index.
        CHECK(pool.floor(reborn) == kNoFloorLabel);
        CHECK(pool.floor_bucket(-50).size() == 1u);
        CHECK(pool.floor_bucket(-50)[0] == keep);
        // ...and the neighbour was not touched by any of it.
        CHECK(std::strcmp(pool.name(keep).data(), "Anna") == 0);
        CHECK(pool.level(keep) == 7);
        CHECK(std::fabs(pool.needs(keep).food - 50.0f) < 0.01f);
        CHECK(pool.relations(keep)[0].target == a);
        CHECK(pool.floor(keep) == -50);

        // The revived record joins a roster cleanly — the index is not left with a stale
        // slot for it, which is the failure mode a direct floor_ write would cause.
        pool.set_floor(reborn, -50);
        CHECK(pool.floor_bucket(-50).size() == 2u);
        pool.set_floor(reborn, 0);
        CHECK(pool.floor_bucket(-50).size() == 1u);
        CHECK(pool.floor_bucket(-50)[0] == keep);
        CHECK(pool.floor_bucket(0).size() == 1u);
    }

    { // ---- Горячая арена ([npcs.md]): связать — изменить — вернуть в холод ----
        NpcPool pool;
        pool.init();
        CHECK(pool.arena_used() == 0);
        const NpcId a = pool.spawn();
        pool.set_name(a, "Вера", "Топор");
        pool.inventory(a).at(2, 3).count = 9;
        pool.needs(a).food = 40.0f;

        CHECK(pool.arena_bind(a));
        CHECK(pool.arena_bound(a) && pool.arena_used() == 1);
        // повторная связка — идемпотентный ноу-оп: горячая копия НЕ перечитывается
        // из холода (иначе правки воплощённого тела затёрлись бы), израсходованных
        // слотов не прибавляется
        CHECK(pool.arena_bind(a));
        CHECK(pool.arena_used() == 1);
        pool.inventory(a).at(2, 3).count = 11; // правки идут в горячую копию
        pool.needs(a).food = 60.0f;
        pool.arena_fold_back(a); // возврат в холодные чанки
        CHECK(!pool.arena_bound(a) && pool.arena_used() == 0);
        CHECK(pool.inventory(a).at(2, 3).count == 11);
        CHECK(std::fabs(pool.needs(a).food - 60.0f) < 0.01f);
        CHECK(std::strcmp(pool.name(a).data(), "Вера") == 0);
    }

    { // ---- Холодные DEMAND-чанки: выделение по касанию, ссылки не умирают ----
        NpcPool pool;
        pool.init();
        const NpcId a = pool.spawn();
        pool.needs(a).water = 5.0f;
        pool.inventory(a).at(1, 1).count = 7;
        const Needs* coldRow = &pool.needs(a);
        const Inventory* coldInv = &pool.inventory(a);
        // Прокатываем все id-строки соседних чанков: ни ссылка, ни данные
        // не должны сдвинуться — чанки никогда не реаллокуются ([npcs.md]).
        for (std::uint32_t i = 0; i < kNpcLazyChunk * 2 + 5; ++i) {
            const NpcId t = pool.spawn();
            pool.needs(t).food = 1.0f;
            (void)t;
        }
        CHECK(coldRow == &pool.needs(a));
        CHECK(coldInv == &pool.inventory(a));
        CHECK(std::fabs(pool.needs(a).water - 5.0f) < 0.01f);
        CHECK(pool.inventory(a).at(1, 1).count == 7);
    }

    { // ---- a reused id is DISTINGUISHABLE: the generation counter ----
        static_assert(kNpcGenBits == 12u, "20 id bits of a 32-bit word leaves 12 spare");
        static_assert(kNpcPoolSize - 1u == kNpcIdMask, "an id fills exactly kNpcPoolBits");

        NpcPool pool;
        pool.init();
        pool.set_recycling(true);
        const NpcId a = pool.spawn();
        const NpcHandle h0 = pool.handle(a);
        CHECK(pool.generation(a) == 0u);
        CHECK(npc_handle_id(h0) == a);
        CHECK(pool.handle_valid(h0));

        // Death alone invalidates the handle, whether or not the slot is ever reused —
        // which is what makes this useful to a quest that never hears about the death.
        pool.kill(a);
        CHECK(!pool.handle_valid(h0));
        CHECK(pool.handle_owns_row(h0));
        CHECK(pool.generation(a) == 1u);

        // Reuse: same id, different handle. A holder of h0 that indexes by id would read
        // the newcomer's row; handle_valid says no.
        const NpcId b = pool.spawn();
        CHECK(b == a);
        const NpcHandle h1 = pool.handle(b);
        CHECK(h1 != h0);
        CHECK(npc_handle_id(h1) == npc_handle_id(h0));   // ...the id really is the same
        CHECK(pool.handle_valid(h1));
        CHECK(!pool.handle_valid(h0));
        CHECK(pool.handle_owns_row(h1));
        CHECK(!pool.handle_owns_row(h0));

        // Sentinels and out-of-range.
        CHECK(!pool.handle_valid(kInvalidHandle));
        CHECK(!pool.handle_valid(npc_handle(pool.count(), 0u)));   // past the high-water
        CHECK(npc_handle_gen(kInvalidHandle) == kInvalidGen);

        // The counter survives many cycles and never mints kInvalidGen, which is what
        // stops a live handle from colliding with kInvalidHandle.
        bool everInvalidGen = false;
        bool allDistinct = true;
        bool alwaysSameSlot = true;
        NpcHandle prev = h1;
        for (std::uint32_t i = 0; i < 4200u; ++i) {   // > 4095, so the counter wraps
            pool.kill(a);
            const NpcId r = pool.spawn();
            if (r != a) alwaysSameSlot = false;       // one slot, over and over
            const NpcHandle h = pool.handle(r);
            if (pool.generation(r) == kInvalidGen) everInvalidGen = true;
            if (h == prev) allDistinct = false;       // consecutive reuses differ
            if (h == kInvalidHandle) allDistinct = false;
            prev = h;
        }
        CHECK(alwaysSameSlot);
        CHECK(!everInvalidGen);
        CHECK(allDistinct);
        CHECK(pool.count() == 1u);           // 4,201 records through ONE slot
        CHECK(pool.recycled() == 4201u);
        std::printf("  npcpool: one slot carried %u records; generation now %u "
                    "(kInvalidGen %u is never minted)\n",
                    pool.recycled() + 1u, static_cast<unsigned>(pool.generation(a)),
                    static_cast<unsigned>(kInvalidGen));
    }

    { // ---- population HOLDS across many kill/spawn rounds instead of draining ----
        // Asserted as WORK COUNTS, never as wall clock; the ms figure is printed so a
        // human gets a real number and nothing is asserted about it.
        constexpr std::uint32_t kLive = 1000;
        constexpr std::uint32_t kRounds = 200;
        constexpr std::uint32_t kChurn = 500;   // deaths+births per round
        constexpr std::uint32_t kSpawns = kLive + kRounds * kChurn;  // 101,000

        std::uint32_t recycleCount = 0;
        std::uint32_t recycleReserve = 0;
        double recycleMs = 0.0;
        {
            NpcPool pool;
            pool.init();
            pool.set_recycling(true);
            std::vector<NpcId> live;
            live.reserve(kLive);
            for (std::uint32_t i = 0; i < kLive; ++i) {
                const NpcId id = pool.spawn();
                pool.set_floor(id, 3);
                live.push_back(id);
            }
            bool everExhausted = false;
            bool countHeld = true;
            const auto t0 = std::chrono::steady_clock::now();
            for (std::uint32_t r = 0; r < kRounds; ++r) {
                for (std::uint32_t k = 0; k < kChurn; ++k) {
                    const std::size_t slot = static_cast<std::size_t>((r * kChurn + k) %
                                                                      kLive);
                    pool.kill(live[slot]);
                    const NpcId fresh = pool.spawn();
                    if (fresh == kInvalidNpc) everExhausted = true;
                    else {
                        pool.set_floor(fresh, 3);
                        live[slot] = fresh;
                    }
                }
                if (pool.count() != kLive) countHeld = false;
            }
            const auto t1 = std::chrono::steady_clock::now();
            recycleMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
            CHECK(!everExhausted);
            CHECK(countHeld);                        // the high-water mark never moved
            CHECK(pool.count() == kLive);
            CHECK(pool.alive() == kLive);
            CHECK(pool.recycled() == kRounds * kChurn);
            // Conservation: every record ever created came from the tail or the queue.
            CHECK(pool.count() + pool.recycled() == kSpawns);
            // The roster is exactly the living, after 100,000 splices through the index.
            CHECK(pool.floor_bucket(3).size() == kLive);
            recycleCount = pool.count();
            recycleReserve = pool.reserve_remaining();
            CHECK(recycleReserve == kNpcPoolSize - kLive);
        }

        { // the same script WITHOUT recycling: 100,000 slots of reserve gone for good
            NpcPool pool;
            pool.init();
            std::vector<NpcId> live;
            live.reserve(kLive);
            for (std::uint32_t i = 0; i < kLive; ++i) {
                const NpcId id = pool.spawn();
                pool.set_floor(id, 3);
                live.push_back(id);
            }
            for (std::uint32_t r = 0; r < kRounds; ++r) {
                for (std::uint32_t k = 0; k < kChurn; ++k) {
                    const std::size_t slot = static_cast<std::size_t>((r * kChurn + k) %
                                                                      kLive);
                    pool.kill(live[slot]);
                    live[slot] = pool.spawn();
                    pool.set_floor(live[slot], 3);
                }
            }
            CHECK(pool.count() == kSpawns);          // every birth ate a virgin slot
            CHECK(pool.recycled() == 0u);
            CHECK(pool.alive() == kLive);
            CHECK(pool.reserve_remaining() == kNpcPoolSize - kSpawns);
            // The contrast, in one number: the same 101,000 births cost 1,000 slots with
            // recycling and 101,000 without.
            CHECK(recycleCount * 100u < pool.count());
            CHECK(recycleReserve > pool.reserve_remaining());
            std::printf("  npcpool: %u births through %u live records -> slots used %u "
                        "(recycling) vs %u (never-reclaim); %.2f ms for the recycling "
                        "run\n",
                        kSpawns, kLive, recycleCount, pool.count(), recycleMs);
        }
    }

    { // ---- recycling is BIT-DETERMINISTIC: identical scripts, identical pools ----
        auto digest = [](NpcPool& p) -> std::uint64_t {
            std::uint64_t h = 1469598103934665603ull;
            auto fold = [&h](std::uint64_t v) {
                h ^= v;
                h *= 1099511628211ull;
            };
            fold(p.count());
            fold(p.alive());
            fold(p.recycled());
            fold(p.free_slots());
            fold(p.reserve_remaining());
            for (NpcId id = 0; id < p.count(); ++id) {
                fold(p.flags(id));
                fold(p.generation(id));
                fold(p.faction(id));
                fold(static_cast<std::uint16_t>(p.hp(id)));
                fold(static_cast<std::uint16_t>(p.max_hp(id)));
                fold(static_cast<std::uint16_t>(p.floor(id)));
                fold(p.cx(id));
                fold(p.cy(id));
                fold(p.cz(id));
                fold(p.height_mm(id));
                fold(p.age(id));
                fold(p.sex(id));
                fold(p.level(id));
                for (int s = 0; s < kInvSlots; ++s) {
                    fold(item_bits(p.inventory(id).slots[static_cast<std::size_t>(s)].item));
                    fold(p.inventory(id).slots[static_cast<std::size_t>(s)].count);
                }
                fold(p.needs(id).seeded);
                for (int s = 0; s < kRelSlots; ++s) {
                    const std::size_t si = static_cast<std::size_t>(s);
                    fold(p.relations(id)[si].target);
                    fold(static_cast<std::uint16_t>(p.relations(id)[si].affinity));
                }
                fold(static_cast<std::uint8_t>(p.name(id)[0]));
            }
            return h;
        };

        // One script, run against a pool. Everything it writes is derived from the id it
        // was handed, so if reuse ever hands out a different id the digest moves.
        auto run = [](NpcPool& p, bool reverseKills, std::vector<NpcId>& handed) {
            p.init();
            p.set_recycling(true);
            for (std::uint32_t i = 0; i < 2000u; ++i) {
                const NpcId id = p.spawn();
                handed.push_back(id);
                p.faction(id) = static_cast<std::uint16_t>(id % 5u);
                p.hp(id) = static_cast<std::int16_t>(id % 100u);
                p.level(id) = static_cast<std::uint8_t>(id % 30u);
                p.age(id) = static_cast<std::uint8_t>(1u + id % 90u);
                p.inventory(id).at(0, 0).item = item_of_row(id % 33u);
                p.relations(id)[0].target = id ^ 1u;
                p.set_floor(id, static_cast<std::int16_t>(id % 7u));
            }
            // Three interleaved waves of deaths and births, so the queue is non-empty
            // across a bump boundary and reuse order actually matters.
            for (int wave = 0; wave < 3; ++wave) {
                for (std::uint32_t k = 0; k < 400u; ++k) {
                    const std::uint32_t step = 3u * k + static_cast<std::uint32_t>(wave);
                    const std::uint32_t victim = reverseKills ? (1999u - step % 2000u)
                                                              : (step % 2000u);
                    p.kill(victim);
                }
                for (std::uint32_t k = 0; k < 300u; ++k) {
                    const NpcId id = p.spawn();
                    handed.push_back(id);
                    p.faction(id) = static_cast<std::uint16_t>(id % 5u);
                    p.hp(id) = static_cast<std::int16_t>(id % 100u);
                    p.level(id) = static_cast<std::uint8_t>(id % 30u);
                    p.set_floor(id, static_cast<std::int16_t>(id % 7u));
                }
            }
        };

        std::uint64_t dA = 0;
        std::uint64_t dB = 0;
        std::vector<NpcId> handedA;
        std::vector<NpcId> handedB;
        std::vector<NpcId> handedRev;
        { NpcPool a; run(a, false, handedA); dA = digest(a); }
        { NpcPool b; run(b, false, handedB); dB = digest(b); }
        CHECK(dA == dB);
        CHECK(handedA.size() == handedB.size());
        CHECK(handedA == handedB);            // the id SEQUENCE reproduced, not just state
        CHECK(!handedA.empty());

        { NpcPool c; run(c, true, handedRev); (void)digest(c); }
        CHECK(handedRev.size() == handedA.size());
        CHECK(handedRev != handedA);
        std::printf("  npcpool: recycling digest 0x%016llx reproduced exactly over %u "
                    "handed-out ids; reversed kill order diverges\n",
                    static_cast<unsigned long long>(dA),
                    static_cast<unsigned>(handedA.size()));
    }

    { // ---- THE WALL, in miniature: MacroSim births stop dead without recycling ----
        constexpr std::uint32_t kSeeded = 3000;
        constexpr std::uint32_t kRoom = 60;     // reserve slots the demographic pass gets
        constexpr int kTicks = 250;             // 4.8 simulated years at 7 days/tick

        struct Run {
            std::uint32_t alive = 0;
            std::uint32_t count = 0;
            std::uint32_t reuses = 0;
            std::uint32_t births = 0;
            std::uint32_t deaths = 0;
            std::uint32_t blocked = 0;
            std::uint32_t minAlive = 0xFFFFFFFFu;
            bool roseAfterWall = false;   // a population that recovered post-wall
            double ms = 0.0;
        };

        auto sweep = [&](bool recycle) -> Run {
            Run out{};
            NpcPool pool;
            pool.init();
            pool.set_recycling(recycle);
            seed_floor_population(pool, 0, kSeeded, 1234u);

            MacroSim sim;
            sim.init();
            MacroParams p{};   // targetPopulation 0 -> latch the seeded size
            p.reserveFloor = pool.reserve_remaining() - kRoom;

            bool wallHit = false;
            std::uint32_t prevLiving = pool.alive();
            const auto t0 = std::chrono::steady_clock::now();
            for (int t = 0; t < kTicks; ++t) {
                const MacroStats st = sim.step(pool, p);
                out.births += st.births;
                out.deaths += st.deaths;
                out.blocked += st.birthsBlocked;
                if (st.living < out.minAlive) out.minAlive = st.living;
                if (wallHit && st.living > prevLiving) out.roseAfterWall = true;
                if (st.birthsBlocked > 0u && st.births == 0u) wallHit = true;
                prevLiving = st.living;
            }
            const auto t1 = std::chrono::steady_clock::now();
            out.ms = std::chrono::duration<double, std::milli>(t1 - t0).count() /
                     static_cast<double>(kTicks);
            out.alive = pool.alive();
            out.count = pool.count();
            out.reuses = pool.recycled();
            // The bookkeeping identities, exactly, in both modes.
            CHECK(pool.alive() == kSeeded + out.births - out.deaths);
            CHECK(pool.count() + pool.recycled() == kSeeded + out.births);
            return out;
        };

        const Run wall = sweep(/*recycle=*/false);
        const Run open = sweep(/*recycle=*/true);

        // WITHOUT recycling: the reserve is a one-way draw, so births stop being granted
        // and the population can only fall.
        CHECK(wall.reuses == 0u);
        CHECK(wall.blocked > 0u);                    // the refusal is real and reported
        CHECK(wall.births <= kRoom);                 // ...and capped by the plast exactly
        CHECK(wall.count == kSeeded + wall.births);  // every birth ate a virgin slot
        CHECK(wall.alive < kSeeded);                 // decay, not a plateau
        CHECK(!wall.roseAfterWall);                  // and it can never come back

        // WITH recycling: deaths refill the queue, so the closed loop keeps replacing and
        // the high-water mark stops growing entirely.
        CHECK(open.blocked == 0u);
        CHECK(open.reuses > 0u);
        CHECK(open.births > wall.births * 3u);       // births kept being granted
        CHECK(open.count <= kSeeded + kRoom);        // the tail barely moved
        // Births past the tail's kRoom slots can only have come from the queue.
        CHECK(open.reuses + kRoom >= open.births);
        CHECK(open.alive > wall.alive);              // strictly more people, same params
        CHECK(open.alive >= kSeeded - kSeeded / 20u);
        CHECK(open.alive <= kSeeded + kSeeded / 20u);
        CHECK(open.minAlive >= kSeeded - kSeeded / 20u);

        std::printf("  npcpool: MacroSim %d ticks, %u seeded, reserve squeezed to %u -> "
                    "never-reclaim: %u alive (%u births, %u blocked, %u slots); "
                    "recycling: %u alive (%u births, 0 blocked, %u slots, %u reuses)\n",
                    kTicks, kSeeded, kRoom, wall.alive, wall.births, wall.blocked,
                    wall.count, open.alive, open.births, open.count, open.reuses);
        std::printf("  npcpool: %.3f ms/macro-step never-reclaim vs %.3f ms/macro-step "
                    "recycling (printed, not asserted)\n", wall.ms, open.ms);
    }

    { // ---- U2.5: seed_floor_from_spec sets deterministic Cyrillic names within budget ----
        NpcPool p1;
        NpcPool p2;
        p1.init();
        p2.init();
        const std::size_t eager = p1.resident_bytes();
        const FloorSpec& spec = floor_spec(FloorKind::Padic);
        CHECK(seed_floor_from_spec(p1, 0, spec, 4242u) != kInvalidNpc);
        CHECK(seed_floor_from_spec(p2, 0, spec, 4242u) != kInvalidNpc);
        CHECK(p1.count() == spec.population);

        bool allNamed = true;
        bool allMatch = true;
        bool allValidUtf8 = true;
        for (NpcId id = 0; id < p1.count(); ++id) {
            const char* fn = p1.name(id).data();
            const char* ln = p1.surname(id).data();
            if (fn[0] == '\0' || ln[0] == '\0') allNamed = false;
            if (std::strcmp(fn, p2.name(id).data()) != 0 ||
                std::strcmp(ln, p2.surname(id).data()) != 0)
                allMatch = false;
            // Every byte sequence is <= 22 bytes (< kNameLen) and valid UTF-8.
            auto valid_utf8 = [](const char* s) {
                const auto* u = reinterpret_cast<const unsigned char*>(s);
                std::size_t i = 0;
                while (u[i] != '\0') {
                    if (u[i] < 0x80u) {
                        ++i;
                    } else if ((u[i] & 0xE0u) == 0xC0u) {
                        if ((u[i + 1] & 0xC0u) != 0x80u) return false;
                        i += 2;
                    } else {
                        return false;
                    }
                }
                return i < static_cast<std::size_t>(kNameLen);
            };
            if (!valid_utf8(fn) || !valid_utf8(ln)) allValidUtf8 = false;
        }
        CHECK(allNamed);
        CHECK(allMatch);
        CHECK(allValidUtf8);

        // Memory budget check: every touched window carries the full cold DEMAND row
        // — inventory 512 B + needs 16 B + name/surname 48 B + relations 128 B =
        // 704 B/row worst case (seeding прописывает и отношения), plus ~48 B of
        // eager row bookkeeping (LIVE 5 + idSlot_/slotId_ + nextFree/slotInBucket);
        // never-free chunks, so the 2^20 projection uses the worst touched row.
        using RelRow = std::array<Relationship, kRelSlots>;
        constexpr std::size_t kColdRowBytes = sizeof(Inventory) + sizeof(Needs) +
                                              2u * kNameLen + sizeof(RelRow); // 704
        const std::size_t after = p1.resident_bytes();
        CHECK(after > eager);
        const std::size_t windows =
            (static_cast<std::size_t>(spec.population) + kNpcLazyChunk - 1u) /
            kNpcLazyChunk;
        CHECK(after - eager <=
              windows * kNpcLazyChunk * kColdRowBytes +
              static_cast<std::size_t>(spec.population) * 48u);
        const double proj2e20 =
            static_cast<double>(eager) +
            static_cast<double>(kColdRowBytes) * static_cast<double>(kNpcPoolSize);
        CHECK(proj2e20 <= 1024.0 * 1024.0 * 1024.0); // 704 Б/строку — 738 МиБ, ≤ 1 ГиБ
    }
}
