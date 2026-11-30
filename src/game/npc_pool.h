// Macro NPC pool — the whole living population of the world in one flat,
// data-oriented table (SoA). This is the *global* model of who exists where
// across the floor stack; individual NPCs are later *embodied* into ECS
// entities only where they matter ([npcs.md]).
//
// Design decisions (see the design form in project history):
//   * Fixed capacity = 2^20 = 1,048,576 slots. A power of two so an id can be
//     masked/indexed without a divide, and so the table is a fixed rectangle
//     that serializes verbatim with the world.
//   * The id IS the slot index — stable for the NPC's whole life. Lookup by id
//     is O(1), the arrays are dense and cache-friendly.
//   * Slots are bump-allocated. ~950k are populated at world start; the tail is
//     a RESERVE plast of blanks used for runtime spawns / replacements.
//   * The dead are never reclaimed BY DEFAULT — a killed NPC keeps its slot (its
//     ALIVE bit is cleared) and stays in the table, so every id anything ever stored
//     keeps naming the same person forever. New NPCs come from the reserve.
//   * OPT-IN SLOT RECYCLING (`set_recycling(true)`) suspends that policy for one
//     pool: kill() queues the slot and spawn() prefers the queue over bumping the
//     tail. It exists because "never reclaim" is a HARD WALL at design size, not a
//     preference — 950,000 records in a 2^20 pool leave a 98,576-slot reserve, and
//     demographic replacement births drain it in ~2.9 simulated years, after which
//     the population can only decay ([macro_sim.h] banner, which names this pool
//     change as the fix). It is OFF by default because a recycled id is a REUSED id.
//     Все шесть мест, хранивших голый NpcId через время, ЗАКРЫТЫ поколением
//     (последний — NpcRef::id, E-2 skeleton-anchor 2026-08-29: поле gen +
//     npc_ref_current; до того Contract::giver / Journey::id / candidate /
//     social_edge — на NpcHandle, Relationship::target — поколением в pad), и
//     main.cpp взводит set_recycling(true) с честной проверкой, а не с
//     аргументом «по графу вызовов». See "Slot recycling" further down.
//   * Both procedural and authored ("design") NPCs share this one linear store,
//     distinguished only by a flag bit, never by living in different arrays.
//   * Columns are allocated by DEMAND, not uniformly. The ROW LAYOUT below is
//     unchanged — every field is still 1 fixed-width column, still indexed by id —
//     but *when* a column gets its memory now depends on who touches it. See
//     "Column allocation policy" further down; that comment carries the measured
//     numbers and is the justification for the whole scheme.
//
// Mobs are deliberately NOT here: they don't exist in the macro model, they are
// spawned per-floor from the mob table and vanish ([monsters.md]).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/inventory.h"
#include "game/rpg.h"              // RpgStats — анкета записи, LIVE-колонка rpg_
#include "game/floor_registry.h"   // kMinFloor / kFloorSlots for bucket_slot()

namespace giga::game {

inline constexpr std::uint32_t kNpcPoolBits = 20;
inline constexpr std::uint32_t kNpcPoolSize = 1u << kNpcPoolBits; // 1,048,576
inline constexpr std::uint32_t kNpcIdMask = kNpcPoolSize - 1;

// ~950k active at world start; the remaining ~98k slots are the reserve plast.
//
// This is a DESIGN TARGET, not a measurement: the demo floor stack in main.cpp seeds
// 1,930 records across all ten floors (420+260+150+40+150+40+150+40+260+420) and 420
// at startup, because only floor 0 loads. The static_assert is what stops the target
// from being a claim the code never checks — if the target is ever raised past the
// capacity the reserve plast the whole "dead are never reclaimed" policy depends on
// would be empty, and spawn() would start returning kInvalidNpc at world start.
inline constexpr std::uint32_t kNpcActiveTarget = 950000;
static_assert(kNpcActiveTarget < kNpcPoolSize,
              "the reserve plast must be non-empty: the pool never reclaims a dead "
              "slot, so every runtime spawn comes from kNpcPoolSize - "
              "kNpcActiveTarget ([npcs.md])");

// A stable NPC handle == its index into the pool. Never reused once allocated —
// unless the pool is recycling, in which case an id names one record at a time and
// NpcHandle below is what stays unique.
using NpcId = std::uint32_t;
inline constexpr NpcId kInvalidNpc = 0xFFFFFFFFu;

// ---------------------------------------------------------------------------
// Generation-tagged handles — how a reused id stays distinguishable
// ---------------------------------------------------------------------------
// An id is 20 bits (kNpcPoolBits) inside a 32-bit word, so 12 bits are already spare
// and NO save format has to move to make room: [save.h] serializes the player's ROW
// (needs / inventory / hp / floor / cell), never an id, and states in as many words
// that the pool itself is not in the format because it is reproduced by
// `seed_floor_population`. So the generation column is free of the wire.
//
// gen_ is bumped by kill(), NOT by reuse, which is the stronger of the two: a handle
// minted while a record was alive goes stale the instant that record dies, whether or
// not the slot is ever handed out again. `handle_valid` is therefore one test that
// answers "is this still the person I was holding?" for callers that never learn about
// the death — quests, relationship edges, in-flight journeys.
//
// 0xFFF is RESERVED as an impossible generation so that no live handle can collide
// with kInvalidHandle: id 0xFFFFF is a legal id (1,048,575 == kNpcPoolSize-1), and
// packed with gen 0xFFF it would be exactly 0xFFFFFFFF. The counter cycles 0..0xFFE,
// i.e. 4,095 deaths per slot before an ABA collision becomes possible again — which is
// a real limit and is stated rather than hidden: at the modelled design-scale churn
// (~4.9%/yr of 950k, spread over 2^20 slots) a single slot is reused on the order of
// once per 20 simulated years, so the counter wraps after ~80,000 simulated years.
inline constexpr std::uint32_t kNpcGenBits = 32u - kNpcPoolBits;          // 12
inline constexpr std::uint32_t kNpcGenMask = (1u << kNpcGenBits) - 1u;    // 0xFFF
inline constexpr std::uint16_t kInvalidGen = static_cast<std::uint16_t>(kNpcGenMask);

// (generation, id) packed into one word. Distinct type name, same width as NpcId, so a
// caller that stores a handle where an id used to live pays nothing.
using NpcHandle = std::uint32_t;
inline constexpr NpcHandle kInvalidHandle = 0xFFFFFFFFu;

inline constexpr NpcHandle npc_handle(NpcId id, std::uint16_t gen) {
    return (static_cast<NpcHandle>(gen & kNpcGenMask) << kNpcPoolBits) |
           (id & kNpcIdMask);
}
inline constexpr NpcId npc_handle_id(NpcHandle h) { return h & kNpcIdMask; }
inline constexpr std::uint16_t npc_handle_gen(NpcHandle h) {
    return static_cast<std::uint16_t>((h >> kNpcPoolBits) & kNpcGenMask);
}
static_assert(npc_handle(kNpcPoolSize - 1u, kInvalidGen) == kInvalidHandle,
              "kInvalidHandle must be the one packing the live counter never mints, "
              "which is what makes 0xFFF a reserved generation and not a usable one");

// Sentinel floor label meaning "not currently on any floor": a record between
// spawn() and its first set_floor(), or a killed one. Never a real floor number,
// so it indexes no bucket in the per-floor index below.
// "on no floor": a spawned-but-unplaced record, or a corpse. INT16_MIN and not the
// branch 0xFFFF, because labels are SIGNED and 0xFFFF read back as int16 is -1 --
// which is a LEGAL floor (FloorRegistry allows -127..127). A sentinel that collides
// with real data is not a sentinel.
inline constexpr std::int16_t kNoFloorLabel = -32768;

inline constexpr int kNameLen = 24;   // inline fixed-width, no heap strings
inline constexpr int kRelSlots = 16;  // fixed relationship capacity per NPC

// НАДГРОБИЕ: БЛОК ПЕРКОВ/АТРИБУТОВ СНЕСЁН 2026-10-12 (решение владельца)
//
// Жили здесь `kAttrSlots` = 8, колонка `attr_` и аксессор `attrs()` — «fixed
// block of byte-valued slots addressed by index», плейсхолдер под характеристики
// и перки, которые «не finalized». Решение владельца 2026-10-12: «перков пока
// нет и не будет до пострелиза, пока они только планы и никакого кода, вес
// лишний вырезаем».
//
// ЦЕНА, КОТОРУЮ ОН СНЯЛ, В ЧИСЛАХ: 8 Б × 1 048 576 строк = 8 МиБ таблицы при
// проектной ёмкости, и 8 Б из КАЖДОЙ строки сейва ([npc_pool.cpp] kPoolRowWire
// 385 -> 377 Б, 433 -> 425 с именами; save v23 -> v24, [save.h]). Писатель был
// РОВНО ОДИН — посев `seed_floor_from_spec` ([population.cpp]), который катал
// туда 3..15 из хеша; читателей в src/ было НОЛЬ (греп по аксессору давал
// только сам посев и тесты). Восемь байт на голову, которые никто не спрашивал.
//
// НЕ ПУТАТЬ с `RpgStats::attr[3]` ([rpg.h]): это ДРУГОЙ, отдельный стор —
// str/agi/int ИГРОКА, он жив, читается боёвкой и носимым весом и travels в
// сейве. Снос касался только безымянного блока в пуле.
//
// Вернётся пострелизом вместе с перками — и тогда СРАЗУ с читателем в том же
// коммите, иначе это снова 8 МиБ молчания. Против молчаливого воскрешения стоит
// гейт-надгробие: правило «БЛОК ПЕРКОВ В ПУЛЕ МЁРТВ» в
// tools/check_source_rules.cmake.

// One relationship edge: who, and how the NPC feels about them. Fixed-size so
// the whole per-NPC relation set is a flat 16-wide scan, O(1) to walk.
struct Relationship {
    NpcId target = kInvalidNpc;
    std::int16_t affinity = 0;  // signed valence, -32768..32767
    std::uint16_t pad = 0;
};
// 8 B x kRelSlots = 128 B/row is the single widest column in the table — 128 MiB at
// full capacity, more than a quarter of the whole row. Every footprint number in
// "Column allocation policy" below is derived from this width, so pin it.
static_assert(sizeof(Relationship) == 8, "Relationship must stay a tight 8-byte edge");
static_assert(alignof(Relationship) == 4);

// The per-body survival clock — food/water/sleep and the two pressures. Lives in
// the pool row for the same reason hp does: an elevator ride DESTROYS the
// player's body and builds a new one (`fold_back` -> `embody_as_player`,
// [embody.h]), so an ECS component would silently reset the clock on every floor
// change — turning the trip clock into a floor clock, which is the opposite of
// what it is for. Ticking is a separate question from storage and the answer is
// different: only the camera holder's row advances ([needs.h]).
//
// A zeroed reserve slot reads as `seeded == 0`, i.e. "never rolled", NOT as a
// body that is starving and dehydrated — which is what the all-zero default would
// otherwise mean. `needs_step` rolls it lazily on first use.
struct Needs {
    float food = 0.0f;        // 0..100 reserve, drains; 0 = starving
    float water = 0.0f;       // 0..100 reserve, drains; 0 = dehydrated
    float sleep = 0.0f;       // 0..100 reserve, drains; costs speed, never hp
    float pee = 0.0f;         // 0..100 pressure, fills; 100 = overflowing
    float poo = 0.0f;         // 0..100 pressure, fills; 100 = overflowing
    float pendingPee = 0.0f;  // drunk/eaten but not yet digested into `pee`
    float pendingPoo = 0.0f;  // ditto for `poo`
    float hpDebt = 0.0f;      // sub-1-HP attrition carried between ticks
    // Fractional heal bank — the MIRROR of hpDebt: HP is an integer on the crowd
    // body, so a fractional per-second heal cannot land directly. Medical recovery
    // accumulates here (percent-of-max) and `needs_step`
    // spills the whole part into `pool.hp()`. Unpaid healing is still owed across
    // a reload for the same reason unpaid damage is.
    float hpBank = 0.0f;
    std::uint8_t seeded = 0;  // 0 = never rolled (see above)
    std::uint8_t pad_[3] = {};
};
static_assert(sizeof(Needs) == 40, "Needs must stay a tight 40-byte row");
static_assert(alignof(Needs) == 4);

// Semantics of Relationship::affinity — the per-NPC social graph ([macrosim.md]
// #10d-ii), which the macro social pass grows and the embodied utility-AI
// ([ai.md] #12) reads. Ported from the reference's demos social store: a signed
// valence clamped to [-127,127], classified hostile at or below -64 and friendly
// at or above 64. This is a SEPARATE store from the faction matrix (faction.h),
// which has its own narrower ±50 thresholds — do not conflate the two. There is
// no affinity sentinel: an empty edge is `target == kInvalidNpc`, so -128 is free.
inline constexpr std::int16_t kRelAffinityMin = -127;
inline constexpr std::int16_t kRelAffinityMax =  127;
inline constexpr std::int16_t kRelHostile     =  -64;
inline constexpr std::int16_t kRelFriendly    =   64;

// Per-NPC flag bits packed into one byte.
enum NpcFlag : std::uint8_t {
    NpcAlive    = 1u << 0,  // not dead (dead slots stay in the table)
    NpcEmbodied = 1u << 1,  // currently instantiated as an ECS entity
    NpcDesign   = 1u << 2,  // authored NPC (vs procedurally generated)
    NpcPlayer   = 1u << 3,  // the record the camera+controller are attached to.
                            // Just a bit on an ordinary record — there is NO
                            // player singleton; the "player" is whichever alife
                            // record is currently embodied with a CameraTag.
};

// Sex code stored in the sex column. 0 = unset so a zeroed reserve slot reads
// as "not initialized", matching the reference's compact demographic model.
enum NpcSex : std::uint8_t { SexUnset = 0, SexMale = 1, SexFemale = 2 };

// ---------------------------------------------------------------------------
// Column allocation policy
//
// init() used to `assign(kNpcPoolSize, ...)` every SoA column — all 17 of the ones
// that remain (18 до 2026-10-12: колонка перков `attr_` 8 Б снесена, надгробие в
// шапке файла). assign WRITES every
// byte, so the table was not merely *committed*, it was fully RESIDENT — 485 B/row x
// 2^20 = 485.0 MiB touched before the first floor is even generated. (Because the
// capacity is exactly 2^20, 1 B/row == 1.0 MiB of table; every figure below is just
// the row width.)
//
// Measured row widths: inv_ 384 (256 until v14 widened the slot count to u16,
// [inventory.h]), rel_ 128, needs_ 36, name_ 24, surname_ 24,
// faction_/hp_/maxHp_/floor_/heightMm_ 2 each, flags_/cx_/cy_/cz_/age_/sex_/level_ 1
// each = 485 B when this policy was written (было 493 — минус 8 Б блока перков).
// Slot recycling added two more: gen_ 2 B
// (LIVE) and nextFree_ 4 B (DEMAND, and only when recycling is actually on), for 491 B
// at the widest. NEITHER is EAGER, so the 306 B/row resident figure below is unchanged
// and the whole comparison still holds. Of the original 485, 179 B/row = 179.0 MiB
// belonged to columns with NO reader
// anywhere in src/: rel_ 128 (no reader at all — Relationship is written nowhere),
// name_ + surname_ 48 (set_name has no caller in src/), and age_/sex_/level_ 3
// (written by seed_floor_from_spec, read by nothing). 187 -> 179 потому, что
// восьмибайтовый читатель-ноль из этого списка просто УДАЛЁН, а не переведён в
// DEMAND: ноль читателей плюс ноль байт лучше, чем ноль читателей.
//
// Three policies, chosen per column by who actually touches it:
//
//   EAGER  — flags_, faction_, hp_, maxHp_, floor_, cx_/cy_/cz_, heightMm_, inv_,
//            needs_. Read on live paths (combat, loot, needs, embody, wander), so
//            they keep the old "sized once at init(), never resized" contract and a
//            reference into them is stable for the pool's whole life. 434 B/row =
//            434.0 MiB (306 before the v14 slot widening — the +128 is all inv_).
//   LIVE   — age_, sex_, rpg_, gen_. The first three are written for every
//            seeded record by seed_floor_from_spec; gen_ is written by kill(). All
//            track count_ and are grown inside spawn(). 16 B/row: the demo stack's
//            1,930 records need 30.9 KB of rows and allocate 64.0 KiB (16 B x the
//            kNpcLazyChunk floor of 4096) instead of 16.0 MiB. They reach 14.5 MiB
//            at the 950k target.
//            5 -> 16 Б/строка на 2026-11-30: байт колонки level_ стал листом
//            анкеты `rpg_` (12 Б, уровень — его поле) — анкета у КАЖДОЙ записи.
//            ТРИ правки в одном числе, все сверены с grow_live_columns(): было
//            написано 13 Б и перечислено ЧЕТЫРЕ колонки плюс gen_, а колонка
//            role_ (1 Б) в списке не значилась вообще — то есть истинная ширина
//            до сносов была 14 Б, а не 13. Минус 8 Б блока перков (2026-10-12)
//            = 6 Б, минус 1 Б колонки role_ вместе с системой ролей
//            (2026-11-08) = 5 Б, и список теперь совпадает с телом
//            grow_live_columns() строка в строку.
//   DEMAND — rel_, name_, surname_, nextFree_. Zero cost until something actually
//            calls relations() / set_name(), or until a recycling pool takes its first
//            death; the shipping game does none of the three, so it pays 0 B for all
//            four (180 B/row = 180.0 MiB saved outright). On first touch the column
//            materializes and then JOINS the LIVE set, so relations() itself never
//            resizes afterwards.
//
// New resident footprint after init(): 434.0 MiB (was 485.0 before the demand split,
// 306.0 before v14 widened the inventory slot), and the demo stack adds 64.0 KiB of
// LIVE columns rather than 5.0 MiB. resident_bytes() reports the live figure so
// this is checkable at runtime, not only on paper. 384 of the resident 434 B/row is
// inv_, which stays EAGER because loot / containers / vendor / needs all read it —
// it is the obvious next 384.0 MiB, not this lane's.
//
// Reference-lifetime rule, unchanged in spirit but worth stating: a reference handed
// out by relations() / level() / age() is invalidated by a later spawn(), because
// spawn() is the ONLY place a LIVE column resizes. Nothing may hold one across a
// spawn — the existing pattern (`pool.level(id) = ...` at the seeding site, one
// record at a time, reference never named) is safe because it never does. Пример в
// этом правиле раньше показывал аксессор блока перков (`auto& a = ...` с записью по
// индексам); блок снесён 2026-10-12, правило — нет: оно про ЛЮБУЮ LIVE-колонку.
//
// Verbatim serialization ([npcs.md] "the tables serialize verbatim") is still not
// implemented: [save.h] carries the player's ROW and states outright that the pool is
// excluded because `seed_floor_population` reproduces it. When the pool does join the
// format it must either materialize the DEMAND/LIVE columns to kNpcPoolSize first or
// write each column's row count into the header; dumping a short column as if it were
// full is the one way this change can bite. **Two additions for that day:** gen_ has to
// travel (a save that resets generations hands every stored handle a false match), and
// the free list has to travel or be rebuilt from the alive bits — a save that forgets
// which slots were queued silently reverts the pool to never-reclaim.
// ---------------------------------------------------------------------------
//
// ---------------------------------------------------------------------------
// Slot recycling
//
// OFF by default; `set_recycling(true)` arms it for one pool. Three properties, and
// each one is a requirement rather than a nicety:
//
//   * O(1) both ways, no scanning. The free list is INTRUSIVE — a singly-linked FIFO
//     threaded through nextFree_ (one uint32 per row, DEMAND, so a non-recycling pool
//     pays nothing). kill() appends at freeTail_, spawn() pops freeHead_. No compaction
//     pass, no reallocation churn, and no free-slot search over 2^20 flag bytes.
//   * FIFO, not LIFO, and the order is EXACTLY the recorded kill order. Determinism is
//     the constraint that picks this: [suite_macrosim.inl] folds every column of two
//     independently-built pools into one FNV-1a digest and requires them equal, and a
//     free list ordered by anything except the sequence of kill() calls (an address, a
//     hash, a set iteration) would make the ids handed to newborns differ between two
//     identical runs — and since every macro decision is `hash(id, tick, salt)`, a
//     different id is a different society. FIFO over LIFO on top of that because
//     oldest-death-first maximizes the time before an id is reused, which is exactly
//     the window in which a stale reference is detectable.
//     There are exactly TWO orders, and both are pure functions of recorded state:
//     kill order for every death taken while armed, and ASCENDING ID for the one-time
//     rebuild `set_recycling(true)` performs over the alive bits (see set_recycling).
//     Neither reads an address, a hash or a container's iteration order, so two
//     identical runs stay bit-identical under either.
//   * A recycled row is a BLANK row. spawn() resets every column the pool owns before
//     handing the slot back — including the lazily-grown ones, where "reset" is not
//     memset: an empty rel_ row is 16 x `target == kInvalidNpc`, not 16 zeros, and a
//     blank needs_ row is `seeded == 0` rather than a starving body. Missing one column
//     would resurrect a corpse's inventory or its survival clock inside a newborn.
//
// What recycling does NOT fix, stated because a caller has to care: the six bare-NpcId
// stores listed at the top of this file. `handle()` + `handle_valid()` is the tool for
// them and it is not yet used by any of them.
// ---------------------------------------------------------------------------

// Growth floor for a lazily-sized column. 4096 rows costs 512 KB for rel_ (the
// widest) and covers ~10x the demo stack's startup crowd of 420, so a normal session
// resizes exactly once. Growth is geometric above this: a fixed-chunk resize() copies
// the whole column at every boundary, which at the 950k target would be 232 copies of
// rel_ averaging 62 MiB each (~14 GB of memcpy) because vector::resize allocates for
// the size asked for, not a geometric step past it.
inline constexpr std::uint32_t kNpcLazyChunk = 4096;

// Returned by name() / surname() while the identity columns are still unallocated, so
// a caller reads an empty string instead of indexing an empty vector. Const accessors
// cannot materialize a column, and silently returning row 0 would be worse than blank.
inline constexpr std::array<char, kNameLen> kBlankName{};

// SoA population table. One std::vector per field; the EAGER columns are sized to
// kNpcPoolSize at init() and never resized again, the LIVE/DEMAND columns grow as
// described above — dense over sparse either way ([performance.md]).
class NpcPool {
public:
    // Allocate the EAGER backing arrays (one time): 434 B/row x 2^20 = 434.0 MiB.
    // The LIVE and DEMAND columns start empty and are grown by spawn() / first touch
    // ("Column allocation policy" above), which is where the other 179.0 MiB went.
    void init();

    // Take the next blank slot. Returns kInvalidNpc only when there is genuinely
    // nothing left. The new NPC is marked ALIVE, everything else blank.
    //
    // Prefers a RECYCLED slot (the oldest death first) over bumping the tail whenever
    // the free list is non-empty, because the tail is finite and the free list is not:
    // at design size the reserve is 98,576 slots and demographic replacement drains it
    // in ~2.9 simulated years, after which a tail-only allocator can never grant another
    // birth ([macro_sim.h] banner). With recycling off the free list is always empty and
    // this is the same bump allocator it always was.
    NpcId spawn();

    // Mark an NPC dead. IDEMPOTENT: killing an already-dead id does nothing at all.
    // That is load-bearing, not defensive — see the .cpp for the alive_ drift it stops.
    //
    // The slot is not reclaimed unless recycling is armed; the id stays a valid index
    // either way, and its GENERATION is bumped either way, so a handle minted while the
    // record was alive reads as stale from here on.
    void kill(NpcId id);

    // Arm / disarm slot recycling for this pool. Off by default (see "Slot recycling").
    //
    // Disarming DROPS the pending free list: those slots go back to the never-reclaimed
    // policy rather than lingering as a queue nothing will drain, which keeps one
    // invariant true — `free_slots() > 0` implies recycling is on — and keeps
    // reserve_remaining() honest about what spawn() can actually hand out.
    //
    // ARMING REBUILDS the queue from the ALIVE BITS: every dead slot below the
    // high-water mark is enqueued in ascending id order. Without that, arming is
    // asymmetric with disarming and silently loses slots — a pool armed AFTER its first
    // death (or a pool whose rows came back from a load) would report a reserve it can
    // never hand out, which is the never-reclaim wall reappearing under a flag that says
    // it is closed. Ascending id is a pure function of recorded state, so it is as
    // deterministic as kill order; see "Slot recycling" for the two orders side by side.
    // This is also the "rebuilt from the alive bits" half of the save-format note in
    // "Column allocation policy": with it, a load calls set_recycling(true) and the free
    // list does NOT have to travel in the save.
    //
    // Idempotent: set_recycling(true) on an already-armed pool does nothing, so it
    // cannot double-enqueue a slot that is already queued.
    void set_recycling(bool on);
    bool recycling() const { return recycle_; }

    // Slots queued for reuse right now (dead, and spawn() will hand them back).
    std::uint32_t free_slots() const { return freeCount_; }

    // Cumulative slots handed out FROM the free list rather than from the tail. The
    // number that makes recycling checkable from outside: `count() + recycled()` is the
    // total number of records the pool has ever created, which is what
    // `count()` alone meant before recycling existed.
    std::uint32_t recycled() const { return recycled_; }

    bool valid(NpcId id) const { return id < count_; }
    bool alive(NpcId id) const { return flags_[id] & NpcAlive; }
    bool embodied(NpcId id) const { return flags_[id] & NpcEmbodied; }
    bool is_player(NpcId id) const { return flags_[id] & NpcPlayer; }

    void set_embodied(NpcId id, bool on) {
        if (on) flags_[id] |= NpcEmbodied;
        else    flags_[id] &= static_cast<std::uint8_t>(~NpcEmbodied);
    }
    void set_design(NpcId id, bool on) {
        if (on) flags_[id] |= NpcDesign;
        else    flags_[id] &= static_cast<std::uint8_t>(~NpcDesign);
    }
    void set_player(NpcId id, bool on) {
        if (on) flags_[id] |= NpcPlayer;
        else    flags_[id] &= static_cast<std::uint8_t>(~NpcPlayer);
    }

    // How many records this slot has held, mod 4095. 0 until its first death. Exposed
    // for tests and for anything packing its own handle; gameplay code wants
    // handle()/handle_valid() instead of comparing this by hand.
    std::uint16_t generation(NpcId id) const {
        return id < gen_.size() ? gen_[id] : static_cast<std::uint16_t>(0);
    }

    // A handle naming whoever occupies `id` right now. Store this instead of a bare
    // NpcId anywhere the reference can outlive the record: a contract giver, a
    // relationship edge, an in-flight journey, a quest target. With recycling off it is
    // still strictly better than an id, because it also detects a plain DEATH.
    NpcHandle handle(NpcId id) const { return npc_handle(id, generation(id)); }

    // True iff `h` still names the living record it was minted from. False for a handle
    // whose record died (kill() bumped the generation), for one whose slot was recycled
    // into somebody else, for kInvalidHandle, and for an id past the high-water mark.
    bool handle_valid(NpcHandle h) const {
        if (h == kInvalidHandle) return false;
        const NpcId id = npc_handle_id(h);
        if (id >= count_) return false;
        if (npc_handle_gen(h) != generation(id)) return false;
        return (flags_[id] & NpcAlive) != 0;
    }

    // Copy a name/surname into the fixed-width inline field, truncating and
    // null-terminating as needed.
    void set_name(NpcId id, const char* first, const char* last);

    // High-water mark of allocated slots (active + dead, excludes untouched
    // reserve). Also the exclusive upper bound of every valid id.
    // Slots ever handed out. This is a HIGH-WATER MARK and can never decrease —
    // the pool deliberately never reclaims ([npcs.md]) — so it is the wrong number
    // to show a player as a population. Use alive() for that.
    std::uint32_t count() const { return count_; }

    // Records currently alive. Maintained in spawn()/kill() rather than counted,
    // because a scan of 2^20 flag bytes per HUD frame is not free and the answer is
    // exact either way.
    std::uint32_t alive() const { return alive_; }
    std::uint32_t capacity() const { return kNpcPoolSize; }

    // Slots spawn() can still hand out: the untouched tail PLUS the recycling queue.
    // That definition is what closes the birth wall, because it is the number
    // `MacroSim` gates births on (`room = reserve_remaining() - reserveFloor`) — with a
    // tail-only figure a recycling pool would still refuse every birth the moment the
    // plast ran dry, and the recycled slots would sit there unused. Identical to the old
    // `kNpcPoolSize - count_` whenever recycling is off, since the queue is then empty.
    std::uint32_t reserve_remaining() const {
        return (kNpcPoolSize - count_) + freeCount_;
    }

    // Bytes the SoA columns currently hold, summed over vector capacities. Exists so
    // the allocation policy above is a measurement rather than a comment: 306.0 MiB
    // right after init(), and it only moves when a LIVE/DEMAND column grows.
    std::size_t resident_bytes() const;

    // --- wholesale serialization ([save.h] v6) ------------------------------
    // Verbatim little-endian dump of rows [0, count()) — the "tables serialize
    // verbatim" contract [npcs.md] finally cashed in. NpcEmbodied is masked off
    // on write: bodies never survive a save, so the flag must not either.
    // rel_ does not travel — nothing in src/ writes or reads a Relationship
    // yet; the day one does, the blob gains a section and a version bump.
    void save_rows(std::vector<std::uint8_t>& out) const;

    // Restore onto a freshly init()ed pool. Rebuilds the alive count and the
    // floor bucket index from the rows. False on malformed input (re-init the
    // pool before retrying). Call set_recycling(true) afterwards if the run
    // recycles: the free list rebuilds from the alive bits, by design.
    bool load_rows(const std::uint8_t* bytes, std::size_t n);

    // Field accessors (SoA rows). Callers index by NpcId — an id from spawn(), i.e.
    // id < count(). That was already the contract (nothing bounds-checks) and the
    // LIVE columns now depend on it: they are only sized to cover count().
    std::uint8_t&  flags(NpcId id)   { return flags_[id]; }
    std::uint16_t& faction(NpcId id) { return faction_[id]; }
    // Const read side, for passes that take `const NpcPool&` (the panic
    // publisher reads faction traits and must not be handed write access).
    std::uint16_t  faction(NpcId id) const { return faction_[id]; }
    std::int16_t&  hp(NpcId id)      { return hp_[id]; }
    std::int16_t   hp(NpcId id) const { return hp_[id]; }
    std::int16_t&  max_hp(NpcId id)  { return maxHp_[id]; }
    std::int16_t   max_hp(NpcId id) const { return maxHp_[id]; }

    // SIGNED, and that is load-bearing: the building descends, so the demo stack's
    // labels are {0,1,2,-8,-14,-26,-36,-50,14,30} and FloorRegistry's legal range is
    // kMinFloor -127 .. kMaxFloor +127. As std::uint16_t this column stored floor -50
    // as 65486 and floor -127 as 65409; nothing in src/ read it back, which is the
    // only reason it never showed. master_prompt #10 (per-floor bucket index over
    // pool.floor(id), replacing FloorStreamer's fixed [firstId, count) roster) is
    // exactly the reader that would have hit it. int16_t, not int32_t, so the column
    // stays 2 B/row — the fix costs nothing.
    // READ-ONLY on purpose. main originally exposed `std::int16_t& floor(NpcId)` to
    // fix the signedness below, and the branch added the per-floor bucket index that a
    // writable reference silently desyncs. Both halves were right: the column stays
    // SIGNED, and every write goes through set_floor() so the index cannot rot. The
    // read accessor lives just below, next to set_floor.

    std::uint8_t&  cx(NpcId id)      { return cx_[id]; }
    std::uint8_t&  cy(NpcId id)      { return cy_[id]; }
    std::uint8_t&  cz(NpcId id)      { return cz_[id]; }

    // Floor LABEL (logical, not a storage slot — floors.md). READ with floor();
    // WRITE with set_floor(), which also maintains the per-floor bucket index so a
    // migration (a change of label) is visible to whoever enumerates a floor's
    // residents. Direct assignment is intentionally not offered — it would desync
    // the index.
    // SIGNED, and that is load-bearing: the building DESCENDS, so the demo stack
    // labels are {0,1,2,-8,-14,-26,-36,-50,14,30} and FloorRegistry legal range is
    // kMinFloor -127 .. kMaxFloor +127. Returned as std::uint16_t this read floor -50
    // back as 65486 and floor -127 as 65409. Nothing in src/ read it until the
    // per-floor bucket index arrived, which is exactly the consumer that would have
    // hit it. int16_t, not int32_t, so the column stays 2 B/row -- the fix is free.
    std::int16_t floor(NpcId id) const { return floor_[id]; }
    void set_floor(NpcId id, std::int16_t label);

    // Live roster of a floor: the ids CURRENTLY labelled `label`, alive only
    // (spawn/kill/set_floor keep it tight). This is what floor streaming embodies
    // when a floor loads ([floors.md]); a floor nobody is on returns a stable
    // shared empty vector. Order is unspecified — swap-remove churns it — so
    // callers must treat it as a set, not a sequence.
    const std::vector<NpcId>& floor_bucket(std::int16_t label) const;

    // Character-sheet fields (same struct the future creation screen writes to).
    // age/sex/level are LIVE columns: sized by spawn(), so a reference from one
    // of them dies at the next spawn().
    std::uint8_t&  age(NpcId id)     { return age_[id]; }      // years, 1..100
    std::uint8_t&  sex(NpcId id)     { return sex_[id]; }      // NpcSex code
    std::uint16_t& height_mm(NpcId id) { return heightMm_[id]; } // stature, mm
    // АНКЕТА ЗАПИСИ (2026-11-30, NEXT_SESSION «анкета у каждой записи»,
    // онлайн/оффлайн A-Life): лист `RpgStats` — правда СТРОКИ, у каждой
    // записи, не только у игрока; уровень — поле листа, отдельной колонки
    // уровня больше нет. Тело несёт копию (шаг 3 эстафеты), сейв — эта колонка.
    RpgStats&       rpg(NpcId id)       { return rpg_[id]; }
    const RpgStats& rpg(NpcId id) const { return rpg_[id]; }
    std::uint8_t&  level(NpcId id)   { return rpg_[id].level; }
    // Здесь стоял аксессор `role()` поведенческого архетипа. Снесён 2026-11-08
    // вместе с системой ролей (решение владельца: пять архетипов с 60 числами в
    // C++ при законе «вся политика в данных»; мандата в CANON.md не было).
    // Различие тел осталось на ФРАКЦИЯХ и НУЖДАХ — у обеих читатели настоящие.
    // Здесь же стоял аксессор восьмислотового блока перков. Снесён 2026-10-12
    // вместе с колонкой — надгробие с числами в шапке файла.

    Inventory&     inventory(NpcId id) { return inv_[id]; }
    // Const read side, same rule as faction() above: the equip decider scores
    // the bag without earning write access to it.
    const Inventory& inventory(NpcId id) const { return inv_[id]; }
    // The survival clock. Canonical here, not on the entity, so it survives the
    // body swap an elevator ride performs ([needs.h]).
    Needs&         needs(NpcId id)     { return needs_[id]; }
    const Needs&   needs(NpcId id) const { return needs_[id]; }
    // DEMAND column: the first call materializes 128 B x count() and enrols rel_ in
    // spawn()'s growth set. Out of line because that is not header-shaped, and
    // because a call is no longer free — nothing in src/ makes one today.
    std::array<Relationship, kRelSlots>& relations(NpcId id);
    // DEMAND columns, read-only side: blank until set_name() has allocated them. A
    // const accessor cannot materialize a column, so an unallocated row reads as the
    // empty string — which is what a never-named record means anyway.
    const std::array<char, kNameLen>& name(NpcId id) const {
        return id < name_.size() ? name_[id] : kBlankName;
    }
    const std::array<char, kNameLen>& surname(NpcId id) const {
        return id < surname_.size() ? surname_[id] : kBlankName;
    }

private:
    // Size the LIVE columns (and any DEMAND column already materialized) to cover
    // `rows` allocated records. Called from spawn() and nowhere else, which is what
    // makes spawn() the single reference-invalidating operation.
    void grow_live_columns(std::uint32_t rows);

    // Blank every column the pool owns for `id`, so a recycled slot cannot resurrect a
    // corpse's inventory, clock, name, relationships or floor membership.
    void reset_row(NpcId id);

    // Append / pop the intrusive FIFO free list. Append is kill order, which is what
    // makes reuse deterministic; pop takes the oldest death.
    void push_free(NpcId id);
    NpcId pop_free();

    // Re-derive the whole queue from the alive bits: every dead slot below count_, in
    // ascending id order. Called on the OFF->ON transition of set_recycling() and
    // nowhere else today, but it does NOT rely on that: it RESETS the list before
    // scanning, so it is safe to run against a non-empty queue and cannot duplicate a
    // slot. Keep the reset if a second caller ever appears — the call-site restriction
    // is a convention, the reset is the invariant. O(count_) once, off any hot path.
    void rebuild_free_list();

    std::uint32_t count_ = 0;  // bump pointer / high-water mark

    // Parallel SoA arrays. EAGER: kNpcPoolSize long after init(). LIVE/DEMAND: see
    // "Column allocation policy" above — sized to count_, or empty until first touch.
    std::vector<std::uint8_t>  flags_;
    std::vector<std::uint16_t> faction_;
    std::vector<std::int16_t>  hp_;
    std::vector<std::int16_t>  maxHp_;
    std::vector<std::int16_t>  floor_;  // signed logical floor label ([floors.md])
    std::vector<std::uint8_t>  cx_, cy_, cz_;  // macro cell within the floor
    std::vector<std::uint8_t>  age_;    // LIVE — years, 1..100
    std::vector<std::uint8_t>  sex_;    // LIVE — NpcSex code (0 = unset)
    std::vector<std::uint16_t> heightMm_; // stature in mm; drives embodied AABB
    std::vector<RpgStats>      rpg_;    // LIVE — анкета записи, 12 Б (бывший level_ 1 Б)
    // Здесь стояла колонка `role_` (LIVE, 1 Б/строка = 1 МиБ при 2^20) — ролевой
    // архетип. Снесена 2026-11-08 вместе с [role.h]: LIVE 6 -> 5 Б/строка, строка
    // сейва 377 -> 376 Б.
    // Здесь стояла колонка блока перков (LIVE, 8 Б/строка = 8 МиБ при 2^20).
    // Снесена 2026-10-12: один писатель, ноль читателей — надгробие в шапке файла.
    std::vector<std::array<char, kNameLen>> name_;      // DEMAND
    std::vector<std::array<char, kNameLen>> surname_;   // DEMAND
    std::vector<std::array<Relationship, kRelSlots>> rel_; // DEMAND — 128 B/row
    std::vector<Inventory> inv_;

    std::vector<Needs> needs_;   // survival clock ([needs.h]); 36 B/row
    std::uint32_t alive_ = 0;

    // LIVE — reuse counter per slot, bumped by kill(). 2 B/row (2.0 MiB at capacity,
    // 13.0 MiB of LIVE columns at the 950k target). Unconditional rather than gated on
    // recycling, because a handle to a DEAD record is worth detecting in either mode and
    // the column is the cheapest in the table bar the flag byte.
    std::vector<std::uint16_t> gen_;

    // DEMAND — the intrusive free list's link column, materialized by the first
    // recycled kill(). A non-recycling pool never allocates it. Only entries for slots
    // that have actually been pushed are ever read (push writes the link before it is
    // reachable), so the zero-fill a resize leaves behind is never mistaken for a link
    // to record 0.
    std::vector<NpcId> nextFree_;
    NpcId freeHead_ = kInvalidNpc;
    NpcId freeTail_ = kInvalidNpc;
    std::uint32_t freeCount_ = 0;   // queued right now
    std::uint32_t recycled_ = 0;    // cumulative reuses
    bool recycle_ = false;          // off by default; see "Slot recycling"


    // Per-floor inverted index over floor_: the live roster of ids on each floor.
    // slotInBucket_[id] is id's position inside its bucket, so set_floor()/kill() splice
    // in O(1) via swap-remove instead of a linear roster scan on every cold move, which
    // is the hot spot macrosim.md calls out. DERIVED state (rebuildable from floor_ plus
    // the alive bit), so it is not part of the serialized rectangle; init() clears it and
    // spawn/set_floor/kill keep it.
    //
    // INDEXED BY (label - kMinFloor), NOT by the raw label. The branch version indexed
    // floorBuckets_[label] directly, which only worked because its labels were UNSIGNED:
    // floor -50 arrived as 65486, so the top-level index quietly resized to 65487
    // vectors-of-vectors, and a genuinely signed -50 would have been a negative
    // subscript. Normalising makes the whole legal range exactly kFloorSlots = 255
    // buckets and costs one add. [floor_registry.h]
    std::vector<std::vector<NpcId>> floorBuckets_;
    std::vector<std::uint32_t> slotInBucket_;

    // label -> bucket slot, or -1 for the sentinel / out of range.
    static int bucket_slot(std::int16_t label) {
        if (label == kNoFloorLabel) return -1;
        const int i = static_cast<int>(label) - kMinFloor;
        return (i >= 0 && i < kFloorSlots) ? i : -1;
    }

};

} // namespace giga::game

// ---- ЗАКОН СТЕПЕНИ ДВОЙКИ У КАПА НАСЕЛЕНИЯ --------------------------------
// Кап населения — ЕДИНСТВЕННЫЙ в этом файле, где степень двойки не украшение,
// а несущая: `kNpcIdMask = kNpcPoolSize - 1` берёт id маской, и маска верна
// ровно на степени двойки. Утверждения об этом не стояло ни одного — закон
// держался тем, что `kNpcPoolSize` объявлен как `1u << kNpcPoolBits`, то есть
// ФОРМОЙ ЗАПИСИ. Форма записи не гейт: кап, переписанный однажды числом
// (скажем, 1000000 «чтобы ровно миллион»), сломал бы маску молча, и ни один
// тест не покраснел бы — id ниже 2^20 продолжали бы резолвиться.
#include "core/po2.h"

GIGA_PO2(giga::game::kNpcPoolSize);

static_assert(giga::game::kNpcIdMask + 1 == giga::game::kNpcPoolSize,
              "маска id и размер пула — ОДНО число, записанное дважды: маска "
              "обязана покрывать пул ровно, без недобора (часть пула "
              "недостижима) и без перебора (id уезжает за массив)");
static_assert(giga::po2_log2(giga::game::kNpcPoolSize)
                  == int(giga::game::kNpcPoolBits),
              "2^20 = 1048576: число бит и размер пула не разъехались "
              "(CANON S6 — «порядок 2^20 жителей»)");
