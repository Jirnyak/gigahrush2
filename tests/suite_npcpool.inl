#include <cmath>
#include <cstring>

#include "game/npc_pool.h"

static void test_npcpool_all() {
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

    { // ---- a recycled row carries NO stale data, in ANY column ----
        NpcPool pool;
        pool.init();
        pool.set_recycling(true);
        const NpcId a = pool.spawn();
        const NpcId keep = pool.spawn();      // a neighbour, to prove the blast radius

        pool.set_faction(a, 4);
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
        // The neighbour gets data too, so "reset the wrong row" is caught as well.
        pool.set_name(keep, "Anna", "Ivanova");
        pool.level(keep) = 7;
        pool.set_floor(keep, -50);
        pool.needs(keep).food = 50.0f;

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
        // Максимум — вычисляемый ([npcs.md]): у чистого листа это максимум листа, не ноль;
        // ноль остаётся только у hp.
        CHECK(pool.hp(reborn) == 0 &&
              pool.max_hp(reborn) == static_cast<std::int16_t>(max_hp(RpgStats{})));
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
        CHECK(pool.rpg(reborn).attrPoints == 0u && pool.rpg(reborn).attr[2] == kAttrBase);
        CHECK(pool.name(reborn)[0] == '\0');
        CHECK(pool.surname(reborn)[0] == '\0');
        // Floor membership and the bucket index.
        CHECK(pool.floor(reborn) == kNoFloorLabel);
        CHECK(pool.floor_bucket(-50).size() == 1u);
        CHECK(pool.floor_bucket(-50)[0] == keep);
        // ...and the neighbour was not touched by any of it.
        CHECK(std::strcmp(pool.name(keep).data(), "Anna") == 0);
        CHECK(pool.level(keep) == 7);
        CHECK(std::fabs(pool.needs(keep).food - 50.0f) < 0.01f);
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
    }
}
