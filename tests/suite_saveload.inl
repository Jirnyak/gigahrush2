// Save / load — the format, and the two ways it is allowed to fail.
//
// Included into game_test.cpp, so it uses that file's CHECK macro and its
// `using namespace giga::game`. Everything except the single entry point
// `test_saveload_all()` lives in `namespace saveload_test`.
//
// Two load-bearing tests, and they are testing opposite things:
//
//   * `round_trip()` proves the format is lossless. It fills EVERY field with a
//     distinct value first, because a round-trip over zeroes passes even when the
//     serializer drops half the struct.
//   * `weak_check_vs_strong_check()` proves the format refuses a save it would
//     otherwise misread. That is the whole reason this file exists: `ItemId` is a row
//     index into an alphabetically-sorted CSV, so a reordered table turns a valid save
//     into a valid save that means something else. It re-derives the fingerprint
//     independently, then shows a REORDER at constant row count — the case
//     `kItemCount` cannot see — is rejected.
//
// A note on "byte-for-byte", because the phrase is easy to get wrong here. The
// assertions compare the SERIALIZED BYTES, not the structs. `RunLedger` carries implicit
// padding at its tail (а `Contract` нёс две байты между `subject` и `target`, пока
// система контрактов была жива — снесена 2026-11-08),
// and the standard says nothing about what aggregate initialization puts in them — so a
// `memcmp` of two of those structs is a test that could fail for a reason that is not a
// bug. The wire has no padding at all (every field is written individually), so a
// byte-for-byte comparison there is exact and means what it says. `Needs` and
// `Inventory` have no implicit padding — 8x4+1+3 and 64x4 — so those two ARE compared
// with memcmp.
#include <algorithm> // std::min/max — размах частей трупа
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <memory>   // make_shared — кража пула на выходе с этажа (§9.4 ход C)
#include <type_traits>
#include <utility>  // std::move — там же
#include <vector>

#include "core/tick.h"        // kSimDt — never a bare 1/120 ([core/tick.h])
#include "game/container.h"
#include "game/embody.h"
#include "game/floor_gen.h"
#include "game/floor_spec.h"
#include "game/floor_stream.h"
#include "game/macro_sim.h"
#include "game/npc_pool.h"
#include "game/save.h"
#include "game/craft.h"   // craft_init, craft_learn (SAVRPG pin)
#include "game/rpg.h"     // fresh_rpg, RpgStats (SAVRPG pin)
#include "game/combat.h"  // PlayerRanged (SAVMAG pin)
#include "sim/physics.h"
#include "world/destruct.h"     // materialize_sub_page, set_sub_material, kSubMaterialName
#include "world/floor_awaken.h" // floor_awaken — обход рождения этажа (S16.9)
#include "world/materials.h"    // kMatRubble, kMatConcrete, kMatWater
#include "world/level_stack.h"
#include "world/medium.h"       // medium_mobile_data — подвижность по СТРОКЕ
#include "world/stain.h"        // stain_paint, stain_splat, kStainFieldName
#include "world/world.h"

namespace saveload_test {

// Patch a little-endian field inside a serialized save, to forge the drift each
// rejection is supposed to catch. Deliberately writes the same byte order `save.cpp`
// does, by hand — a shared helper would hide an endianness bug from both sides.
void poke_u16(std::vector<std::uint8_t>& buf, std::size_t at, std::uint16_t v) {
    buf[at + 0] = static_cast<std::uint8_t>(v & 0xFFu);
    buf[at + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
}

void poke_u32(std::vector<std::uint8_t>& buf, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i)
        buf[at + static_cast<std::size_t>(i)] =
            static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFu);
}

// CRC-32 again, written independently. Two jobs: it lets a test re-checksum a payload it
// edited on purpose, and — pinned below against the standard's own check value — it
// proves the production checksum really is CRC-32 rather than "a hash that agrees with
// itself", which is all a same-implementation comparison could ever show.
std::uint32_t crc32_over(const std::uint8_t* p, std::size_t n) {
    std::uint32_t c = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) {
        c ^= static_cast<std::uint32_t>(p[i]);
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

// Header field offsets, restated here rather than read from `sizeof`. The point of a
// wire format is that these numbers are fixed; if the header is reordered, this list is
// where the test says so.
constexpr std::size_t kOffMagic = 0;
constexpr std::size_t kOffVersion = 4;
constexpr std::size_t kOffTickHz = 8;
constexpr std::size_t kOffItemCount = 12;
constexpr std::size_t kOffMobCount = 16;
constexpr std::size_t kOffItemFp = 20;
constexpr std::size_t kOffMobFp = 24;
constexpr std::size_t kOffOpenedCount = 28;
constexpr std::size_t kOffLedgerBytes = 32;
constexpr std::size_t kOffPayloadBytes = 40;
constexpr std::size_t kOffPayloadCrc = 44;

// A run with every field set to a different number, so a dropped or duplicated field
// cannot survive the round-trip. Nothing here is zero except where zero is the value
// under test.
SaveState busy_run() {
    SaveState st;

    st.ledger.banked = 9'876'543'210LL;       // past int32, on purpose
    st.ledger.deepestFloor = -50;             // THE reason the field is signed
    st.ledger.deepestBand = economy_band(-50);

    // `st.book` (ContractBook: три слота + completed/failed/earned) заполнялся
    // здесь разными числами. СНЕСЁН 2026-11-08 вместе с системой контрактов —
    // поля в `SaveState` нет, секции на проводе нет.

    // Eight distinct floats, none of them a round number, so a swapped pair of fields
    // shows up as a mismatch rather than as two equal values.
    Needs& n = st.player.clock;
    n.food = 63.25f;
    n.water = 41.5f;
    n.sleep = 7.125f;
    n.pee = 12.75f;
    n.poo = 33.375f;
    n.pendingPee = 9.0625f;
    n.pendingPoo = 4.5f;
    n.hpDebt = 0.5f;                          // the sub-1-HP fraction; must not reset
    n.seeded = 1;

    // A bag with something in the first slot, something in the last, and a gap.
    st.player.inv.slots[0] = ItemSlot{static_cast<ItemId>(1), 3};
    st.player.inv.slots[7] = ItemSlot{static_cast<ItemId>(kItemCount), 1};
    st.player.inv.slots[kInvSlots - 1] = ItemSlot{static_cast<ItemId>(200), 255};
    st.player.hp = 73;
    st.player.maxHp = 100;
    st.player.floorNumber = -50;
    st.player.cx = 40;
    st.player.cy = 91;
    st.player.cz = 1;

    // Version 7 / SAVRPG: a non-default sheet and a mutated craft bank so a
    // dropped field cannot hide behind fresh_rpg(1) / craft_init defaults.
    st.rpg = fresh_rpg(10);
    st.rpg.xp = 12345u;
    st.rpg.psi = 77u;
    st.rpg.attrPoints = 3u;
    st.rpg.attr[0] = 20u;  // STR
    st.rpg.attr[1] = 15u;  // AGI
    st.rpg.attr[2] = 8u;   // INT
    craft_init(st.craft);
    st.craft.mat[0] = 111u;
    st.craft.mat[3] = 222u;
    st.craft.mat[7] = 333u;
    st.craft.tier = 2u;
    // Flip one non-default discoverable bit if the table has room past defaults.
    // craft_learn no-ops on already-known / non-discoverable; the mat/tier pins
    // still catch a dropped craft section even if learn is a no-op.
    for (ItemId id = 1; id <= kCraftRecipeCount; ++id) {
        if (craft_learn(st.craft, id)) break;
    }

    // Version 8 / SAVMAG: non-default chamber + kills so a dropped combat
    // section cannot hide behind zero defaults.
    st.hasRanged = 1;
    st.ranged.hand[0].magCount = 7u;   // v21: две руки, обе в раундтрипе
    st.ranged.hand[0].weapon = 1; // any non-zero ItemId; table drift is separate
    st.ranged.hand[1].magCount = 3u;
    st.ranged.hand[1].weapon = 2;
    // v28 / S22: ЗАНЯТОСТЬ — три окна, и у каждого слота РАЗНЫЕ неокруглые
    // числа (правило этого файла): поле, оставленное в нуле, своего кодека не
    // доказывает. Левая рука перезаряжается, правая только что выстрелила,
    // тело в замахе с уже упавшим контактным кадром.
    st.acting.slot[0] = ActWindowSnap{57u, 23u, 0u, kActReload, 0u, 11u};
    st.acting.slot[1] = ActWindowSnap{9u, 4u, 0u, kActShoot, 0u, 22u};
    st.acting.slot[2] = ActWindowSnap{43u, 11u, 7u, kActSwing, 1u, 33u};
    st.ranged.shots = 42u;
    st.ranged.hits = 11u;
    st.kills = 99u;

    // Version 9 / SAVSTAT: non-default status timers so a dropped StatusSet
    // section cannot hide behind zero defaults (F5 mid-haze must round-trip).
    st.status.remainMs[0] = 12345u;
    st.status.intensityE3[3] = 1500u;
    st.status.alt[1] = 1u;

    // (v20: секции контейнеров/трупов/обломков живут в floor_<N>.sav v3 —
    // их round-trip гоняет suite_persist на настоящих сущностях.)

    // Version 6: a matrix that has drifted from base — a grudge the save must
    // remember. (The pool/macro blobs stay empty here so the wire pins stay
    // arithmetic; macro_world_round_trips covers them with real objects.)
    st.factions.add_mutual(0, 4, +30);

    // Блок банка (SAVBANK v16) заполнялся здесь семью различимыми неокруглыми
    // числами и снесён 2026-11-08 вместе с системой. ПРАВИЛО ЭТОГО ФАЙЛА, из-за
    // которого числа были неокруглыми и РАЗНЫМИ, действует для всех блоков ниже:
    // поле, оставленное в нуле, не доказывает свой кодек — memcmp пройдёт и
    // тогда, когда байты не едут вовсе.

    // Version 10 / SAVCLOCK. Every field gets a DISTINCT non-round value, which is
    // this file's own standing rule and the one §6a.1 of Docs/specs/10 accused it of
    // breaking: a field left at zero makes the memcmp below pass whether or not the
    // codec carries it. A samosbor caught mid-Active with three cycles behind it is
    // also the exact state the old code destroyed on F9.
    st.samosbor.phaseMs = 4123u;
    st.samosbor.phaseTotalMs = 15000u;
    st.samosbor.activeMs = 9876u;
    st.samosbor.count = 3u;
    st.samosbor.phase = 2u;    // Active
    st.samosbor.variant = 5u;
    st.samosbor.sealed = true;

    // v27 / ЛЕТОПИСЬ (S21): три факта с РАЗНЫМИ числами во всех полях, включая
    // отрицательный этаж и отсутствующее дополнение (kInvalidNpc), и с seq,
    // который ВОЗРАСТАЕТ — на этом порядке стоит пересборка цепей. Два факта в
    // ОДНОМ тике стоят здесь нарочно: это тот самый случай «взял и сдал в одну
    // единицу времени», который без seq неразличим.
    st.facts.push_back(Fact{100u, 7u, kFactNone, 11u, 12u, -50, 1234u,
                            kVerbKill, {}});
    st.facts.push_back(Fact{100u, 8u, kFactNone, 13u, kInvalidNpc, 3, 1u,
                            kVerbRob, {}});
    st.facts.push_back(Fact{9999u, 9u, kFactNone, 14u, 15u, 0, 65534u,
                            kVerbHeal, {}});

    // A discovery set that is neither empty nor full, spanning both signs and both
    // ends of the label range — the negative floors are the half a naive
    // floor-as-index bitset gets wrong.
    st.fastTravel.unlock(0);
    st.fastTravel.unlock(-1);
    st.fastTravel.unlock(7);
    st.fastTravel.unlock(-50);
    st.fastTravel.unlock(kMinFloor);
    st.fastTravel.unlock(kMaxFloor);
    return st;
}

void same_run(const SaveState& a, const SaveState& b) {
    CHECK(a.ledger.banked == b.ledger.banked);
    CHECK(a.ledger.deepestFloor == b.ledger.deepestFloor);
    CHECK(a.ledger.deepestBand == b.ledger.deepestBand);

    // Сличение `book` (три контракта поле-за-полем + три счётчика) СНЕСЕНО
    // 2026-11-08: системы контрактов нет, поля в `SaveState` нет.

    // Padding-free structs, so a raw byte compare is exact rather than optimistic.
    static_assert(sizeof(Needs) == 9 * 4 + 1 + 3, "Needs has no implicit padding");
    static_assert(sizeof(Inventory) == 64 * 6,
                  "Inventory: 6 B cells since the v14 u16 count; the pad byte is\n"
                  "explicit ([inventory.h]), so a raw compare is still exact");
    CHECK(std::memcmp(&a.player.clock, &b.player.clock, sizeof(Needs)) == 0);
    CHECK(std::memcmp(&a.player.inv, &b.player.inv, sizeof(Inventory)) == 0);
    CHECK(a.player.hp == b.player.hp);
    CHECK(a.player.maxHp == b.player.maxHp);
    CHECK(a.player.floorNumber == b.player.floorNumber);
    CHECK(a.player.cx == b.player.cx);
    CHECK(a.player.cy == b.player.cy);
    CHECK(a.player.cz == b.player.cz);

    // Version 7 / SAVRPG: sheet + craft bank.
    CHECK(a.rpg.xp == b.rpg.xp);
    CHECK(a.rpg.psi == b.rpg.psi);
    CHECK(a.rpg.level == b.rpg.level);
    CHECK(a.rpg.attrPoints == b.rpg.attrPoints);
    CHECK(a.rpg.attr[0] == b.rpg.attr[0]);
    CHECK(a.rpg.attr[1] == b.rpg.attr[1]);
    CHECK(a.rpg.attr[2] == b.rpg.attr[2]);
    CHECK(a.craft.tier == b.craft.tier);
    for (std::size_t w = 0; w < kCraftKnownWords; ++w)
        CHECK(a.craft.known[w] == b.craft.known[w]);
    for (std::size_t i = 0; i < kCraftMaterials; ++i)
        CHECK(a.craft.mat[i] == b.craft.mat[i]);

    // Version 8 / SAVMAG: chambered firearm + kill tally.
    CHECK(a.hasRanged == b.hasRanged);
    for (int h = 0; h < 2; ++h) {
        CHECK(a.ranged.hand[h].magCount == b.ranged.hand[h].magCount);
        CHECK(a.ranged.hand[h].weapon == b.ranged.hand[h].weapon);
    }
    // v28 / S22: занятость — поле-за-полем. ОСТАТОК, а не тик начала: тик
    // начала после перезапуска врёт ([game/action.h] acting_snap).
    for (std::size_t i = 0; i < kActSlotCount; ++i) {
        CHECK(a.acting.slot[i].durTicks == b.acting.slot[i].durTicks);
        CHECK(a.acting.slot[i].remainTicks == b.acting.slot[i].remainTicks);
        CHECK(a.acting.slot[i].applyTicks == b.acting.slot[i].applyTicks);
        CHECK(a.acting.slot[i].action == b.acting.slot[i].action);
        CHECK(a.acting.slot[i].applied == b.acting.slot[i].applied);
        CHECK(a.acting.slot[i].item == b.acting.slot[i].item);
    }
    CHECK(a.ranged.shots == b.ranged.shots);
    CHECK(a.ranged.hits == b.ranged.hits);
    CHECK(a.kills == b.kills);

    // Version 9 / SAVSTAT: live status effects round-trip field-by-field.
    for (std::size_t i = 0; i < kStatusCount; ++i) {
        CHECK(a.status.remainMs[i] == b.status.remainMs[i]);
        CHECK(a.status.intensityE3[i] == b.status.intensityE3[i]);
        CHECK(a.status.alt[i] == b.status.alt[i]);
    }

    // v26: сличение счёта банка поле-за-полем снесено вместе с блоком.
    // Кошелёк (`ledger.banked`) сличается выше и никуда не уходил.

    // (v20: секций контейнеров/трупов/обломков в run.sav нет — floor-файл.)

    // Version 6: the macro-world sections. The blobs travel verbatim; the matrix
    // is 36 POD bytes and must carry its runtime drift, not reset to base.
    CHECK(a.poolBlob == b.poolBlob);
    CHECK(a.macroBlob == b.macroBlob);
    CHECK(std::memcmp(a.factions.v, b.factions.v, sizeof(a.factions.v)) == 0);

    // Version 10 / SAVCLOCK. Field by field rather than a memcmp of the struct: the
    // three tail padding bytes after `sealed` are NOT written to the file, so a
    // struct-wide compare would be asserting something about host padding instead of
    // about the format.
    CHECK(a.samosbor.phaseMs == b.samosbor.phaseMs);
    CHECK(a.samosbor.phaseTotalMs == b.samosbor.phaseTotalMs);
    CHECK(a.samosbor.activeMs == b.samosbor.activeMs);
    CHECK(a.samosbor.count == b.samosbor.count);
    CHECK(a.samosbor.phase == b.samosbor.phase);
    CHECK(a.samosbor.variant == b.samosbor.variant);
    CHECK(a.samosbor.sealed == b.samosbor.sealed);
    // The unlock set is compared over the FLOOR LABELS, not over the raw bytes, so
    // the check fails if the bit-packing and `slot_of` ever disagree — a raw memcmp
    // would agree with itself no matter how wrong the mapping was.
    CHECK(a.fastTravel.unlocked_count() == b.fastTravel.unlocked_count());
    for (int f = kMinFloor; f <= kMaxFloor; ++f)
        if (a.fastTravel.unlocked(f) != b.fastTravel.unlocked(f)) {
            CHECK(a.fastTravel.unlocked(f) == b.fastTravel.unlocked(f));
            break;   // one report, not 255
        }

    // v27 / ЛЕТОПИСЬ (S21). Поле-за-полем, а не memcmp строки: `nextInRoom` на
    // провод НЕ ЕДЕТ (связь — производная кольца), поэтому struct-сравнение
    // утверждало бы ровно обратное тому, что формат обещает. `pad_` тоже не
    // едет, и это вторая причина не сравнивать байтами.
    CHECK(a.facts.size() == b.facts.size());
    for (std::size_t i = 0; i < a.facts.size() && i < b.facts.size(); ++i) {
        CHECK(a.facts[i].tick == b.facts[i].tick);
        CHECK(a.facts[i].seq == b.facts[i].seq);
        CHECK(a.facts[i].subject == b.facts[i].subject);
        CHECK(a.facts[i].object == b.facts[i].object);
        CHECK(a.facts[i].floor == b.facts[i].floor);
        CHECK(a.facts[i].room == b.facts[i].room);
        CHECK(a.facts[i].kind == b.facts[i].kind);
    }
}

void wire_layout() {
    // The format's footprint is arithmetic, not a measurement — a save whose length
    // depends on the compiler is a save that cannot cross hosts.
    // Derived from the serializers, not measured from a run: 13 ledger +
    // 376 player (37 needs + 320 inventory + 19) + 12 rpg + 89 craft +
    // 29 combat (hasRanged+ranged+kills) + 42 status + 17 samosbor +
    // 32 fast-travel = 610, plus the fixed 36-byte faction matrix and the
    // 64-byte header = 710.
    // v26 (2026-11-08): СНЕСЕНЫ ТРИ СЕКЦИИ — книга контрактов (79 = 3×21+16),
    // квест-лог (294 = 19×14+28) и счёт банка (45). Итого -418: 1028 -> 610 на
    // фиксе, 1128 -> 710 на пустом сейве.
    //
    // The three numbers this comment used to carry — "= 892", "308 quest log", and
    // the "992" downstream — were WRONG and had been since v9: the asserts below said
    // 878 and 978, and asserts are what the build checks. Corrected 2026-08-12 rather
    // than carried forward, because a comment that disagrees with the assert beside it
    // teaches the next reader to trust the wrong one.
    static_assert(kSaveHeaderWire == 64);
    static_assert(kRpgWire == 12);
    static_assert(kCraftingWire == 89);
    static_assert(kRangedWire == 16);  // v28: таймеры рук ушли в снимок окон
    static_assert(kActingWire == 30);  // три слота по 10 Б (S22 + item v29)
    static_assert(kCombatSaveWire == 51);
    static_assert(kStatusWire == 42);
    static_assert(kSamosborWire == 17);
    static_assert(kFastTravelWire == 32);
    // 927 repeats v10's total by coincidence, not compatibility: v10 had nine
    // craft axes and no hpBank, v12 has eight and hpBank. See [save.cpp].
    static_assert(kSaveFixedWire == 632);  // v29: +6 item u16 в ActingSnap
    static_assert(kFactionWire == 36);
    // v20: инлайновые счётчики трупов/обломков ушли в floor-файл; v25 ужал
    // леджер на 20 Б (кошелёк+глубина вместо скоровой витрины пада); v26 снял
    // три секции целиком.
    static_assert(save_bytes_for() == 732); // v29
    static_assert(save_bytes_for(100, 50) == 732 + 150);
    // v27: летопись — третье слагаемое. 25 Б на факт, и это НЕ sizeof(Fact)
    // (32): связь и паддинг на провод не едут, то есть ширина строки и ширина
    // записи здесь РАЗНЫЕ числа, и путать их нельзя.
    static_assert(kFactWire == 25);
    static_assert(kFactWire != sizeof(Fact));
    static_assert(save_bytes_for(0, 0, 3) == 732 + 75);

    std::vector<std::uint8_t> bytes;
    SaveState empty;
    save_write(empty, bytes);
    CHECK(bytes.size() == save_bytes_for());

    const SaveState st = busy_run();
    save_write(st, bytes);
    // v8 was 965; the legacy-content purge re-measured this from 1007; v9 was
    // 993; v10 adds the samosbor clock (17) and the fast-travel set (32); v11
    // +hpBank (4); v12 -1 craft axis (4); v13 +Equipped (4); v14 u16 counts
    // (+64); v16 +289 bank; v19 bank ring cut (-244) = 1148; v20 entity
    // sections left for the floor files (-8) = 1140; v26 -418 (книга, квест-лог,
    // банк) = 710; v27 +75 (три факта летописи × 25) = 785; v28 +16
    // (занятость 24 − таймеры рук 8) = 801; v29 +6 (item в ActWindowSnap) = 807.
    CHECK(bytes.size() == save_bytes_for(0, 0, st.facts.size()));
    CHECK(bytes.size() == 807u);

    // The magic is readable in a hex dump: 'G' 'H' '2' 'S'.
    CHECK(bytes[0] == 'G');
    CHECK(bytes[1] == 'H');
    CHECK(bytes[2] == '2');
    CHECK(bytes[3] == 'S');

    // The checksum really is CRC-32, not merely self-consistent. `crc32_over` is pinned
    // against the standard's own check value — CRC-32 of "123456789" is 0xCBF43926 — and
    // then the header must agree with it over the payload. Either half alone would be
    // circular.
    std::uint8_t probe[9] = {};
    const char* digits = "123456789";
    for (std::size_t d = 0; d < 9; ++d)
        probe[d] = static_cast<std::uint8_t>(digits[d]);
    CHECK(crc32_over(probe, 9) == 0xCBF43926u);
    CHECK(crc32_over(nullptr, 0) == 0u);   // the empty message, by definition

    // tickHz is recorded, and it is the LIVE constant rather than a literal — the whole
    // reason core/tick.h exists is that a copy of the number drifts.
    SaveHeader h{};
    SaveState back;
    CHECK(save_read(bytes.data(), bytes.size(), back, nullptr, &h));
    CHECK(h.payloadCrc == crc32_over(bytes.data() + kSaveHeaderWire,
                                     bytes.size() - kSaveHeaderWire));
    CHECK(h.tickHz == static_cast<std::uint32_t>(kSimHz));
    CHECK(h.tickHz == 125u);
    CHECK(h.version == kSaveVersion);
    CHECK(h.itemCount == static_cast<std::uint32_t>(kItemCount));
    CHECK(h.mobKindCount == static_cast<std::uint32_t>(kMobKindCount));
    CHECK(h.containerCount == 0u); // v20: поле живо, секция мертва
    CHECK(h.poolBytes == 0u);
    CHECK(h.macroBytes == 0u);
    // v27: + секция летописи. Счётчик фактов живёт В ШАПКЕ (бывший резерв на
    // 48), поэтому арифметика payload по-прежнему сходится ДО чтения тела.
    CHECK(h.factCount == static_cast<std::uint32_t>(st.facts.size()));
    CHECK(h.payloadBytes ==
          kSaveFixedWire + kFactionWire + st.facts.size() * kFactWire);

    // A save written by the 120 Hz build STILL LOADS, and this is deliberate rather
    // than an oversight. The payload's one tick-derived field is `Fact::tick` (v27),
    // и его абсолютное значение до первого запроса не доживает:
    // `Chronicle::load_facts` перебазирует пачку на живые часы ([save.h] о
    // `tickHz`). Остальное — секундные floats, счётчики и рубли. So
    // refusing would discard a good save over a number that does not affect it. What
    // the format owes the caller is the ability to KNOW: the header reports 120, so a
    // caller that later stores a tick count or a millisecond timer can start rejecting
    // without a format change.
    std::vector<std::uint8_t> old120 = bytes;
    poke_u32(old120, kOffTickHz, 120u);
    SaveHeader oh{};
    SaveState oback;
    SaveError oerr = SaveError::Count;
    CHECK(save_read(old120.data(), old120.size(), oback, &oerr, &oh));
    CHECK(oerr == SaveError::None);
    CHECK(oh.tickHz == 120u);
    CHECK(oh.tickHz != static_cast<std::uint32_t>(kSimHz));
    same_run(st, oback);
}

void round_trip() {
    const SaveState src = busy_run();

    std::vector<std::uint8_t> a;
    save_write(src, a);

    SaveState dst;
    SaveError err = SaveError::Count;
    CHECK(save_read(a.data(), a.size(), dst, &err));
    CHECK(err == SaveError::None);
    same_run(src, dst);

    // Byte-for-byte: re-serializing what was read must reproduce the original file
    // exactly. This is the assertion that catches a field the reader consumed into the
    // wrong place — the values would still be "present", and the second write would put
    // them back in a different order.
    std::vector<std::uint8_t> b;
    save_write(dst, b);
    CHECK(a.size() == b.size());
    CHECK(std::memcmp(a.data(), b.data(), a.size()) == 0);

    // ...and a third pass, because a format that is stable once may still be
    // asymmetric in a way that cancels on the second application.
    SaveState third;
    CHECK(save_read(b.data(), b.size(), third, &err));
    CHECK(err == SaveError::None);
    same_run(src, third);

    // A run that has done nothing round-trips too. Cheap, and it is the state the game
    // is in on the very first autosave.
    const SaveState fresh;
    std::vector<std::uint8_t> z;
    save_write(fresh, z);
    SaveState zback;
    CHECK(save_read(z.data(), z.size(), zback, &err));
    CHECK(err == SaveError::None);
    same_run(fresh, zback);

    // The signed floor survives, which is the point of storing it at all. `NpcPool`'s
    // own floor column reads floor -50 back as 65486 when treated unsigned and
    // cannot recover the label — that truncation is why PlayerSnapshot carries
    // its own signed number instead of borrowing it.
    static_assert(static_cast<int>(static_cast<std::uint16_t>(-50)) == 65486);
    CHECK(dst.player.floorNumber == -50);
    CHECK(dst.ledger.deepestFloor == -50);
    // (v20: записи сущностей — floor-файл; их знаковые этажи и содержимое
    // бит-в-бит гоняет suite_persist.)
}

// Version 6: the macro world is a flat table, so it saves flat. A small society
// with every column exercised round-trips through NpcPool::save_rows/load_rows —
// including a dead row's generation, the player flag, names, and the rebuilt floor
// buckets — and the MacroSim clock/journeys through save_state/load_state.
void macro_world_round_trips() {
    NpcPool pool;
    pool.init();
    for (std::uint32_t i = 0; i < 5; ++i) {
        const NpcId id = pool.spawn();
        CHECK(id == i);
        pool.faction(id) = static_cast<std::uint16_t>(i % kFactionCount);
        pool.hp(id) = static_cast<std::int16_t>(40 + i);
        pool.max_hp(id) = static_cast<std::int16_t>(100 + i);
        pool.set_floor(id, (i % 2) ? -8 : 0);
        pool.cx(id) = static_cast<std::uint8_t>(10 + i);
        pool.cy(id) = static_cast<std::uint8_t>(20 + i);
        pool.cz(id) = static_cast<std::uint8_t>(1 + i);
        pool.height_mm(id) = static_cast<std::uint16_t>(1600 + 10 * i);
        pool.age(id) = static_cast<std::uint8_t>(20 + i);
        pool.sex(id) = static_cast<std::uint8_t>(1 + i % 2);
        pool.level(id) = static_cast<std::uint8_t>(i);
        // Анкета едет строкой пула целиком (v30): каждое поле листа — своё
        // значение на запись, чтобы перепутанный порядок полей провода краснел.
        pool.rpg(id).xp = 1000u * static_cast<std::uint32_t>(i) + 7u;
        pool.rpg(id).psi = static_cast<std::uint16_t>(50 + i);
        pool.rpg(id).attrPoints = static_cast<std::uint8_t>(2 + i);
        for (std::size_t a = 0; a < kAttrCount; ++a)
            pool.rpg(id).attr[a] = static_cast<std::uint8_t>(10 * a + i);
        pool.needs(id).food = 10.0f * static_cast<float>(i) + 0.25f;
        pool.needs(id).seeded = 1;
        pool.inventory(id).slots[0] =
            ItemSlot{static_cast<ItemId>(1 + i), static_cast<std::uint16_t>(2)};
        pool.set_name(id, "Вася", "Пупкин");
    }
    pool.set_player(3, true);
    pool.kill(2); // a dead row whose bumped generation must travel

    std::vector<std::uint8_t> blob;
    pool.save_rows(blob);
    NpcPool back;
    back.init();
    CHECK(back.load_rows(blob.data(), blob.size()));
    CHECK(back.count() == pool.count());
    CHECK(back.alive() == pool.alive());
    for (NpcId id = 0; id < pool.count(); ++id) {
        CHECK(back.alive(id) == pool.alive(id));
        CHECK(back.is_player(id) == pool.is_player(id));
        CHECK(!back.embodied(id)); // bodies never survive a save
        CHECK(back.faction(id) == pool.faction(id));
        CHECK(back.hp(id) == pool.hp(id));
        CHECK(back.max_hp(id) == pool.max_hp(id));
        CHECK(back.floor(id) == pool.floor(id));
        CHECK(back.cx(id) == pool.cx(id));
        CHECK(back.age(id) == pool.age(id));
        CHECK(back.sex(id) == pool.sex(id));
        CHECK(back.level(id) == pool.level(id));
        CHECK(back.rpg(id).xp == pool.rpg(id).xp);
        CHECK(back.rpg(id).psi == pool.rpg(id).psi);
        CHECK(back.rpg(id).attrPoints == pool.rpg(id).attrPoints);
        for (std::size_t a = 0; a < kAttrCount; ++a)
            CHECK(back.rpg(id).attr[a] == pool.rpg(id).attr[a]);
        // Слот 3 блока перков ездил здесь до v24; колонка снесена 2026-10-12
        // ([npc_pool.h]), строка провода сузилась 385 -> 377 Б. Пять исполнений
        // этой проверки (цикл по пяти записям) ушли вместе с предметом.
        CHECK(back.height_mm(id) == pool.height_mm(id));
        CHECK(back.generation(id) == pool.generation(id));
        CHECK(back.needs(id).food == pool.needs(id).food);
        CHECK(back.needs(id).seeded == pool.needs(id).seeded);
        CHECK(std::memcmp(&back.inventory(id), &pool.inventory(id),
                          sizeof(Inventory)) == 0);
        CHECK(std::memcmp(back.name(id).data(), pool.name(id).data(),
                          back.name(id).size()) == 0);
        CHECK(std::memcmp(back.surname(id).data(), pool.surname(id).data(),
                          back.surname(id).size()) == 0);
    }
    // The floor bucket index was REBUILT, not copied: rosters agree as sets.
    CHECK(back.floor_bucket(0).size() == pool.floor_bucket(0).size());
    CHECK(back.floor_bucket(-8).size() == pool.floor_bucket(-8).size());
    // A second load onto a used pool is refused (the contract is a fresh init).
    CHECK(!back.load_rows(blob.data(), blob.size()));
    // Truncation is refused before anything is written.
    NpcPool third;
    third.init();
    CHECK(!third.load_rows(blob.data(), blob.size() - 1));

    // MacroSim: step once so the clock and cursors are non-trivial, then travel.
    MacroSim ms;
    ms.init();
    const std::int16_t labels[2] = {0, -8};
    ms.set_floors(labels, 2);
    ms.step(pool, MacroParams{});
    std::vector<std::uint8_t> mblob;
    ms.save_state(mblob);
    MacroSim ms2;
    ms2.init();
    CHECK(ms2.load_state(mblob.data(), mblob.size()));
    CHECK(ms2.tick() == ms.tick());
    CHECK(ms2.day_tenths() == ms.day_tenths());
    CHECK(ms2.in_transit() == ms.in_transit());
    CHECK(!ms2.load_state(mblob.data(), mblob.size() - 1));
}

// The modular save's whole point: a floor FILE is state, stamped back verbatim, so
// it survives a restart AND un-carves. Carve, write the floor file (the departure /
// F5), carve AGAIN (the post-save hole), then stamp the file onto a freshly
// generated twin: the twin must be bit-identical to the moment the file was
// written, layered sub-materials included. Garbage files are refused whole.
void floor_file_round_trips() {
    auto genesis = [](giga::World& w) {
        // An anchored 24x24x2-cell slab: 1152 клетки — больше узлового
        // бюджета иерархического судьи (kDetachNodeBudget), «сам дом».
        // Прежние 8x8x2 жили атомным лимитом; под новой аксиомой опоры такой
        // остров в пустом торе честно рыхлый.
        for (int x = 8; x < 32; ++x)
            for (int y = 8; y < 32; ++y)
                for (int z = 4; z < 6; ++z)
                    w.grid().fill_cell(x, y, z, giga::kMatConcrete);
        // A painted coat so the sub-material pages have something to prove.
        for (int sz = 0; sz < 8; ++sz)
            for (int sy = 0; sy < 8; ++sy)
                giga::set_sub_material(w, 10, 10, 5, 0, sy, sz,
                                       giga::kMatPlaster);
        // Вода для этапа «оживление сред» (Автомат-2, 2026-09-02):
        // страничная лужа 4 кванта + ОДНОРОДНАЯ клетка воды без маски
        // (закон чтения S16.1: бесстраничная среда = 512 квантов).
        for (int sx = 0; sx < 4; ++sx)
            giga::set_sub_material(w, 11, 10, 5, sx, 0, 0, giga::kMatWater);
        w.grid().set_cell(60, 60, 5, giga::kMatWater); // пустая округа
    };
    giga::World live;
    genesis(live);

    giga::CarveScratch scratch;
    giga::CarveResult res;
    const giga::CarveOp first{24.5f, 24.5f, 11.0f, 1.25f, 400, 0xAB12u, 512};
    CHECK(giga::carve_sphere(live, first, scratch, res) > 0);

    // The departure write. Keep the raw arrays for the bit-identity claim.
    std::vector<std::uint8_t> file;
    floor_file_write(live, -26, file);
    CHECK(file.size() > kFloorHeaderWire);
    const std::vector<giga::CellType> typesAtSave = live.grid().types();
    const std::vector<giga::SubMask> masksAtSave = live.grid().masks();

    // Post-save damage the file must NOT contain.
    const giga::CarveOp second{27.0f, 24.5f, 11.0f, 1.0f, 0xFFFF, 0x9999u, 512};
    CHECK(giga::carve_sphere(live, second, scratch, res) > 0);

    // Arrival: a freshly generated twin (the deterministic generator), stamped.
    giga::World twin;
    genesis(twin);
    std::int32_t floorOut = 0;
    SaveError err = SaveError::Count;
    CHECK(floor_file_read(file.data(), file.size(), twin, &floorOut, &err));
    CHECK(err == SaveError::None);
    CHECK(floorOut == -26);
    CHECK(std::memcmp(typesAtSave.data(), twin.grid().types().data(),
                      typesAtSave.size() * sizeof(giga::CellType)) == 0);
    CHECK(std::memcmp(masksAtSave.data(), twin.grid().masks().data(),
                      masksAtSave.size() * sizeof(giga::SubMask)) == 0);
    // The painted coat survived at sub-voxel resolution.
    CHECK(giga::sub_material_at(twin, 10, 10, 5, 0, 3, 3) == giga::kMatPlaster);
    CHECK(giga::sub_material_at(twin, 10, 10, 5, 1, 3, 3) == giga::kMatConcrete);
    // АГРЕГАТЫ СРЕД — не в снапшоте, они ВЫВОД. Пересчитывает их обход
    // рождения этажа ([world/floor_awaken.h]), а не сам floor_file_read:
    // с 2026-09-23 это ОДИН проход на обе ветки (прежде restore считал сам, а
    // generate — своими писателями, и на этом шве терялся закон). Здесь его
    // зовём руками, потому что тест читает файл в обход build_world_half.
    giga::floor_awaken(twin);
    // Страничная лужа, однородная клетка, сухая клетка.
    CHECK(giga::medium_level_at(twin, giga::macro_index(11, 10, 5)) == 4u);
    CHECK(giga::medium_level_at(twin, giga::macro_index(60, 60, 5)) == 512u);
    CHECK(giga::medium_level_at(twin, giga::macro_index(10, 10, 5)) == 0u);
    // And the twin does NOT contain the post-save hole: it matches the save
    // moment, not the live world's later state. С инкремента 5 карв не
    // испаряет материю: вырезанный атом с опорой тут же принимает
    // rubble-обломок, и МАСКИ могут совпасть бит-в-бит — расхождение живёт в
    // МАТЕРИАЛЕ (rubble против исходного), его и сверяем.
    {
        const giga::CarvedVoxel& hole = res.destroyed.front();
        const int hx = static_cast<int>(hole.cell & 127u);
        const int hy = static_cast<int>((hole.cell >> 7) & 127u);
        const int hz = static_cast<int>((hole.cell >> 14) & 127u);
        const int hsx = hole.bit & 7, hsy = (hole.bit >> 3) & 7,
                  hsz = (hole.bit >> 6) & 7;
        CHECK(giga::sub_material_at(live, hx, hy, hz, hsx, hsy, hsz) !=
              giga::sub_material_at(twin, hx, hy, hz, hsx, hsy, hsz));
    }

    // Rejections, each by its own gate: magic, version, size, checksum, and a
    // header-short stub. A refused file must leave a pristine twin usable.
    auto refuses = [&](std::vector<std::uint8_t> bad, SaveError want) {
        giga::World v;
        genesis(v);
        SaveError e = SaveError::None;
        CHECK(!floor_file_read(bad.data(), bad.size(), v, nullptr, &e));
        CHECK(e == want);
    };
    std::vector<std::uint8_t> bad = file;
    bad[0] ^= 0xFF;
    refuses(bad, SaveError::BadMagic);
    bad = file;
    bad[4] ^= 0x01;
    refuses(bad, SaveError::BadVersion);
    bad = file;
    bad.pop_back();
    refuses(bad, SaveError::SizeMismatch);
    bad = file;
    bad[kFloorHeaderWire + 4] ^= 0xFF; // flip a payload byte under the CRC
    refuses(bad, SaveError::BadChecksum);
    refuses(std::vector<std::uint8_t>(file.begin(), file.begin() + 8),
            SaveError::TooShort);
}

// Independent FNV-1a over a list of names, so the expected fingerprint is derived by
// this file rather than taken on trust from the code under test.
std::uint32_t fnv_names(const char* const* names, std::size_t n) {
    std::uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0; i < n; ++i) {
        for (const char* p = names[i];; ++p) {
            h ^= static_cast<std::uint32_t>(static_cast<std::uint8_t>(*p));
            h *= 0x01000193u;
            if (*p == '\0') break;
        }
    }
    return h;
}

void weak_check_vs_strong_check() {
    // The two checks agree with an independent derivation. Without this the rest of the
    // test would only be proving that a hash equals itself.
    std::vector<const char*> names(kItemNames.begin(), kItemNames.end());
    CHECK(names.size() == kItemCount);
    CHECK(fnv_names(names.data(), names.size()) == item_table_fingerprint());

    std::vector<const char*> mobs(kMobNames.begin(), kMobNames.end());
    CHECK(fnv_names(mobs.data(), mobs.size()) == mob_table_fingerprint());

    // THE failure mode. Two adjacent rows swap places in data/items.csv — say a rename
    // moves one item past its neighbour in the alphabetical sort. The row COUNT is
    // unchanged, so `kItemCount` sees nothing at all, and every saved ItemId that
    // pointed at either row now names the other one.
    const std::uint32_t real = item_table_fingerprint();
    // Two rows that actually differ, or the "swap" below would be a no-op and the test
    // would fail for a reason that has nothing to do with the format.
    CHECK(std::strcmp(kItemNames[10], kItemNames[11]) != 0);
    const char* held = names[10];
    names[10] = names[11];
    names[11] = held;
    const std::uint32_t reordered = fnv_names(names.data(), names.size());
    CHECK(names.size() == kItemCount);   // <-- the weak check is still satisfied
    CHECK(reordered != real);            // <-- the strong check is not

    // A rename at constant count and constant order: the other case a row count misses.
    std::vector<const char*> renamed(kItemNames.begin(), kItemNames.end());
    renamed[300] = "not the item that used to be here";
    CHECK(renamed.size() == kItemCount);
    CHECK(fnv_names(renamed.data(), renamed.size()) != real);

    // Now prove the format acts on it. A save written before the reorder, loaded after,
    // must be REFUSED — not read with every item id above row 10 silently shifted.
    const SaveState src = busy_run();
    std::vector<std::uint8_t> bytes;
    save_write(src, bytes);

    SaveState untouched;
    untouched.ledger.banked = 424242;   // a sentinel: a refused load must not write here

    poke_u32(bytes, kOffItemFp, reordered);
    SaveError err = SaveError::None;
    CHECK(!save_read(bytes.data(), bytes.size(), untouched, &err));
    CHECK(err == SaveError::ItemTableChanged);
    CHECK(untouched.ledger.banked == 424242);   // and it did not

    // Та же экспозиция у таблицы монстров: сейв несёт MobKind в записях этажа и
    // в пуле. (`Contract::subject` — одно u16 под ItemId и под MobKind — был
    // самым острым её примером; снесён 2026-11-08 вместе с контрактами.)
    save_write(src, bytes);
    poke_u32(bytes, kOffMobFp, mob_table_fingerprint() ^ 0x5A5A5A5Au);
    CHECK(!save_read(bytes.data(), bytes.size(), untouched, &err));
    CHECK(err == SaveError::MobTableChanged);

    // The weak checks still earn their place: they name WHICH table moved, which a hash
    // mismatch cannot, and they fire first.
    save_write(src, bytes);
    poke_u32(bytes, kOffItemCount, static_cast<std::uint32_t>(kItemCount) + 1u);
    CHECK(!save_read(bytes.data(), bytes.size(), untouched, &err));
    CHECK(err == SaveError::ItemCountMismatch);

    save_write(src, bytes);
    poke_u32(bytes, kOffMobCount, static_cast<std::uint32_t>(kMobKindCount) - 1u);
    CHECK(!save_read(bytes.data(), bytes.size(), untouched, &err));
    CHECK(err == SaveError::MobCountMismatch);
}

void rejects_the_rest() {
    const SaveState src = busy_run();
    std::vector<std::uint8_t> good;
    save_write(src, good);

    // A refused load must leave the destination exactly as it was. Every case below
    // re-checks the sentinel, because "returns false but half-applied" is the one
    // failure that would be worse than not loading at all.
    SaveState keep;
    keep.ledger.deepestFloor = 777; // сторож вместо умершего счётчика смертей
    keep.player.hp = 55;
    keep.kills = 31337u; // третий сторож взамен умершего списка контейнеров
    SaveError err = SaveError::None;

    auto refused = [&](std::vector<std::uint8_t>& buf, SaveError want) {
        err = SaveError::None;
        CHECK(!save_read(buf.data(), buf.size(), keep, &err));
        CHECK(err == want);
        CHECK(keep.ledger.deepestFloor == 777);
        CHECK(keep.player.hp == 55);
        CHECK(keep.kills == 31337u);
    };

    // Nothing at all.
    CHECK(!save_read(nullptr, 0, keep, &err));
    CHECK(err == SaveError::TooShort);

    // Shorter than the header.
    std::vector<std::uint8_t> stub(good.begin(), good.begin() + 47);
    refused(stub, SaveError::TooShort);

    // Exactly the header and not one payload byte. The header parses, so this is caught
    // by the length check rather than by the reader running off the end.
    std::vector<std::uint8_t> headerOnly(
        good.begin(), good.begin() + static_cast<std::ptrdiff_t>(kSaveHeaderWire));
    refused(headerOnly, SaveError::TooShort);

    // Truncated mid-payload: the declared length is honest, the file is not.
    std::vector<std::uint8_t> cut(good.begin(), good.end() - 4);
    refused(cut, SaveError::TooShort);

    // Not our file.
    std::vector<std::uint8_t> alien = good;
    poke_u32(alien, kOffMagic, 0xDEADBEEFu);
    refused(alien, SaveError::BadMagic);

    // A future build's save. Refused rather than read as v1 — this is the hook a real
    // migration would replace, and until one exists, refusing is the honest answer.
    std::vector<std::uint8_t> future = good;
    poke_u32(future, kOffVersion, kSaveVersion + 1u);
    refused(future, SaveError::BadVersion);
    std::vector<std::uint8_t> ancient = good;
    poke_u32(ancient, kOffVersion, 0u);
    refused(ancient, SaveError::BadVersion);

    // A struct changed size in this build. Not a wire change on its own — the wire has
    // no padding — but it means a field was added or widened, and the *Bytes fields are
    // the alarm that says so before anything is misread.
    std::vector<std::uint8_t> grown = good;
    poke_u16(grown, kOffLedgerBytes, static_cast<std::uint16_t>(sizeof(RunLedger) + 8));
    refused(grown, SaveError::LayoutMismatch);

    // The header contradicts its own payload length.
    std::vector<std::uint8_t> lying = good;
    poke_u32(lying, kOffPayloadBytes, static_cast<std::uint32_t>(kSaveFixedWire));
    refused(lying, SaveError::SizeMismatch);

    // An opened-crate count no honest save could carry. Bounded BEFORE it is used to
    // size anything, so a corrupt header cannot turn into a large allocation.
    std::vector<std::uint8_t> absurd = good;
    poke_u32(absurd, kOffOpenedCount, 0xFFFFFFFFu);
    refused(absurd, SaveError::SizeMismatch);

    // One flipped payload byte. The checksum covers the payload only, which is why every
    // header case above reports its own reason instead of collapsing to "corrupt".
    std::vector<std::uint8_t> bitrot = good;
    bitrot[kSaveHeaderWire + 3] =
        static_cast<std::uint8_t>(bitrot[kSaveHeaderWire + 3] ^ 0x01u);
    refused(bitrot, SaveError::BadChecksum);

    // A CRC is an integrity check, never a signature: edit the payload AND recompute the
    // checksum and the save loads, because it is now a well-formed save that says
    // something else. Asserted so nobody reads the checksum as tamper-proofing.
    std::vector<std::uint8_t> forged = good;
    // banked's least-significant byte: it is the first field the payload writes.
    forged[kSaveHeaderWire] = static_cast<std::uint8_t>(forged[kSaveHeaderWire] ^ 0x01u);
    SaveState tampered;
    CHECK(!save_read(forged.data(), forged.size(), tampered, &err));
    CHECK(err == SaveError::BadChecksum);
    poke_u32(forged, kOffPayloadCrc,
             crc32_over(forged.data() + kSaveHeaderWire, forged.size() - kSaveHeaderWire));
    CHECK(save_read(forged.data(), forged.size(), tampered, &err));
    CHECK(err == SaveError::None);
    CHECK(tampered.ledger.banked == (src.ledger.banked ^ 0x01LL));

    // Every rejection has words for the player, and no two share a string.
    CHECK(std::strcmp(save_error_text(SaveError::None), "ok") == 0);
    for (int i = 0; i < static_cast<int>(SaveError::Count); ++i) {
        const char* a = save_error_text(static_cast<SaveError>(i));
        CHECK(a != nullptr && a[0] != '\0');
        for (int j = i + 1; j < static_cast<int>(SaveError::Count); ++j)
            CHECK(std::strcmp(a, save_error_text(static_cast<SaveError>(j))) != 0);
    }
    // An out-of-range code does not walk off the switch.
    CHECK(save_error_text(static_cast<SaveError>(200)) != nullptr);

    // And the untampered original still loads, so none of the above passed by accident
    // of a broken writer.
    SaveState ok;
    CHECK(save_read(good.data(), good.size(), ok, &err));
    CHECK(err == SaveError::None);
    same_run(src, ok);
}

// (keys_not_entity_ids МЁРТВ с v20: позиционный ключ и его честная коллизия
// не существуют — записи самодостаточны, матчинга нет по построению.)

void floor_records_survive_a_restart() {
    // The end-to-end claim, v20 edition: этаж с настоящими ящиками уходит в
    // floor-файл ЦЕЛИКОМ (материя И сущности), рвётся до основания и
    // возвращается ИЗ ЗАПИСЕЙ — не пересевом: half-taken box stays half-taken,
    // a deposit is still inside, an emptied one is opened and empty, and a
    // corpse lies where it fell with its loot — no entity id anywhere. Это
    // «restore не сеет» (S20.6 закон 2) на настоящем этаже.
    World w;
    const int floorZ = -3;
    const FloorKind kind = FloorKind::Padic;
    const std::uint32_t seed = 0xC0FFEEu;
    generate_floor(w, floorZ, floor_spec(kind), 1337u);

    Registry reg;
    rooms_declare(reg.ctx().emplace<FloorRooms>(), floorZ, floor_spec(kind),
                  1337u);
    const LayerId layer = 0;
    const std::uint32_t made =
        spawn_floor_containers(reg, w, floorZ, floor_spec(kind), layer, seed, /*cap=*/64u);
    CHECK(made > 4u);

    // Mutate the floor the way a play session would: empty every third crate
    // (a full loot), and DEPOSIT into every fifth (the search screen's Give) —
    // the state the old opened-key mechanism could not express at all.
    std::vector<Entity> before;
    int i = 0;
    int emptiedByHand = 0;
    int depositedInto = 0;
    for (auto e : reg.view<Container, const Transform>()) {
        before.push_back(e);
        Container& c = reg.get<Container>(e);
        if ((i % 3) == 0) {
            for (int sl = 0; sl < kInvSlots; ++sl) {
                c.inv.slots[sl].item = kInvalidItem;
                c.inv.slots[sl].count = 0;
            }
            c.opened = true;
            ++emptiedByHand;
        } else if ((i % 5) == 0) {
            c.inv.slots[0].item = 40;            // a worn bandage stack, deposited
            c.inv.slots[0].count = 3;
            c.inv.slots[0].condition = 77;
            ++depositedInto;
        }
        ++i;
    }
    CHECK(before.size() == static_cast<std::size_t>(made));
    CHECK(emptiedByHand > 1);
    CHECK(depositedInto > 0);

    // A corpse with loot, exactly the POD finalize_deaths leaves behind.
    const vec3 corpsePos{40.9f, 41.3f, 2.1f};
    {
        Entity ce = reg.create();
        Transform tr;
        tr.pos = corpsePos;
        tr.layer = layer;
        reg.emplace<Transform>(ce, tr);
        reg.emplace<AABB>(ce, AABB{vec3{0.4f, 0.18f, 0.6f}});
        reg.emplace<Renderable>(ce, Renderable{vec3{0.2f, 0.1f, 0.1f}});
        Corpse c;
        c.mobKind = 7;
        c.bodyHalf = vec3{0.4f, 0.4f, 0.9f}; // силуэт живого — его несёт запись
        reg.emplace<Corpse>(ce, c);
        Container cb{};
        cb.inv.slots[0] = ItemSlot{40, 2, 200};
        cb.inv.slots[1] = ItemSlot{kItemRuble, 650, 255};
        reg.emplace<Container>(ce, cb);
    }

    // Сбор + floor-файл v3 — то, что реальный выход с этажа и зовёт (v20).
    game::FloorEntityState ents;
    const std::size_t gathered =
        gather_floor_entities(reg, layer, floorZ, ents, nullptr);
    // Каждый ящик (все — пропы) + труп; сидер стенных устройств тут не бежал,
    // так что пропы == ящики.
    CHECK(ents.props.size() == static_cast<std::size_t>(made));
    CHECK(ents.corpses.size() == 1u);
    CHECK(gathered >= static_cast<std::size_t>(made) + 1u);
    const FloorModuleKey key{static_cast<std::uint8_t>(kind), 1337u,
                             module_gen_version(kind)};
    std::vector<std::uint8_t> bytes;
    floor_file_write(w, floorZ, bytes, &ents, &key);

    // --- restart: the floor is torn down and rebuilt from the file ---
    std::vector<Entity> dead;
    for (auto e : reg.view<const Transform>())
        if (reg.get<const Transform>(e).layer == layer) dead.push_back(e);
    for (Entity e : dead) reg.destroy(e);
    for (Entity e : before) CHECK(!reg.valid(e));

    World w2;
    game::FloorEntityState loaded;
    SaveError err = SaveError::None;
    CHECK(floor_file_read(bytes.data(), bytes.size(), w2, nullptr, &err, &key,
                          &loaded));
    CHECK(err == SaveError::None);
    CHECK(loaded.props.size() == ents.props.size());
    CHECK(loaded.corpses.size() == 1u);

    EventBus bus;
    bus.init();
    // ВОССТАНОВЛЕНИЕ ИЗ ЗАПИСЕЙ, НЕ ПЕРЕСЕВ (закон 2): счёт сущностей после
    // ревизита равен счёту до — ничего не досеялось и не потерялось.
    const std::size_t remade = spawn_prop_records(
        reg, w2, layer, loaded.props.data(), loaded.props.size(), bus);
    CHECK(remade == static_cast<std::size_t>(made));
    const std::size_t bodies = spawn_corpse_records(
        reg, layer, floorZ, loaded.corpses.data(), loaded.corpses.size(),
        steer_frame_of(&w2.gravity()));
    CHECK(bodies == 1u);

    // The contract, stated exactly: каждый восстановленный ящик несёт ровно
    // то, с чем его оставили — по позиции записи, матчинга по ключу нет.
    std::size_t openNow = 0, shutNow = 0, matched = 0, deposits = 0;
    for (auto e : reg.view<const Container, const Transform>()) {
        if (reg.all_of<Corpse>(e)) continue; // трупный лут едет CorpseRecord (C)
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        const Container& c = reg.get<const Container>(e);
        const PropRecord* rec = nullptr;
        for (std::size_t j = 0; j < loaded.props.size() && !rec; ++j)
            if (loaded.props[j].pos.x == t.pos.x &&
                loaded.props[j].pos.y == t.pos.y &&
                loaded.props[j].pos.z == t.pos.z)
                rec = &loaded.props[j];
        CHECK(rec != nullptr);
        if (!rec) continue;
        CHECK((rec->flags & kPropRecHasContainer) != 0);
        ++matched;
        CHECK(c.kind == rec->box.kind);
        CHECK(c.opened == rec->box.opened);
        bool slotsEqual = true;
        for (int sl = 0; sl < kInvSlots; ++sl) {
            const ItemSlot& x = c.inv.slots[sl];
            const ItemSlot& y = rec->box.inv.slots[sl];
            if (x.item != y.item || x.count != y.count ||
                x.condition != y.condition)
                slotsEqual = false;
        }
        CHECK(slotsEqual);
        if (c.opened) {
            ++openNow;
            for (int sl = 0; sl < kInvSlots; ++sl)
                CHECK(c.inv.slots[sl].item == kInvalidItem);
        } else {
            ++shutNow;
        }
        if (c.inv.slots[0].item == 40 && c.inv.slots[0].count == 3 && c.inv.slots[0].condition == 77) ++deposits;
    }
    CHECK(matched == static_cast<std::size_t>(made));
    CHECK(openNow >= static_cast<std::size_t>(emptiedByHand));
    CHECK(shutNow > 0u);   // untouched crates still worth walking to
    CHECK(deposits >= static_cast<std::size_t>(depositedInto));  // вклад пережил

    // The corpse came back: position, slots, wear, the cash wad — and searched
    // stays false, so it is still lootable.
    {
        std::size_t corpses = 0;
        for (auto e : reg.view<const Corpse, const Transform>()) {
            const Transform& t = reg.get<const Transform>(e);
            if (t.layer != layer) continue;
            ++corpses;
            const Corpse& c = reg.get<const Corpse>(e);
            CHECK(c.mobKind == 7);
            CHECK(!c.searched);
            const Inventory& ci = reg.get<const Container>(e).inv;
            CHECK(ci.slots[0].item == 40 && ci.slots[0].count == 2 &&
                  ci.slots[0].condition == 200);
            CHECK(ci.slots[1].item == kItemRuble && ci.slots[1].count == 650);
            CHECK(t.pos.x == corpsePos.x && t.pos.y == corpsePos.y &&
                  t.pos.z == corpsePos.z);
        }
        CHECK(corpses == 1u);
    }

    // Re-applying is idempotent: destroy-first у обоих спавнеров — автосейв
    // на входе не может ни удвоить ящик, ни удвоить тело.
    CHECK(spawn_prop_records(reg, w2, layer, loaded.props.data(),
                             loaded.props.size(), bus) == remade);
    CHECK(spawn_corpse_records(reg, layer, floorZ, loaded.corpses.data(),
                               loaded.corpses.size(),
                               steer_frame_of(&w2.gravity())) == 1u);
    {
        std::size_t corpses = 0, crates = 0;
        for (auto e : reg.view<const Corpse>()) { (void)e; ++corpses; }
        for (auto e : reg.view<const Container>())
            if (!reg.all_of<Corpse>(e)) ++crates;
        CHECK(corpses == 1u);
        CHECK(crates == static_cast<std::size_t>(made));
    }
    // Пустой набор records = чистый слой: destroy-first подметает, спавна нет.
    CHECK(spawn_prop_records(reg, w2, layer, nullptr, 0, bus) == 0u);
    {
        std::size_t crates = 0;
        for (auto e : reg.view<const Container>())
            if (!reg.all_of<Corpse>(e)) ++crates;
        CHECK(crates == 0u);
    }
}

void ledger_is_pinned() {
    // The size assert lives in economy.h (дом леджера после сноса пада,
    // 2026-11-08), where a field would be added; restated here as the
    // arithmetic, so the 16 is a derivation rather than a magic number.
    static_assert(sizeof(RunLedger) == 8 + 4 + 1 + 3);
    static_assert(sizeof(RunLedger) == 16);
    static_assert(alignof(RunLedger) == 8);
    // Signed and exactly 32 bits wide, which is what makes the wire format unambiguous.
    // A bare `int` would satisfy both of these on every host this game builds on — the
    // point is that it now says so, so a future edit to a different width fails here
    // instead of silently changing what a saved floor number means.
    static_assert(std::is_same_v<decltype(RunLedger::deepestFloor), std::int32_t>,
                  "deepestFloor is serialized; its width is part of the save format");
    static_assert(std::is_signed_v<decltype(RunLedger::deepestFloor)>,
                  "the deepest point of a run is normally BELOW the hub");

    // The whole reason it is signed: the deepest point of a run is normally below the
    // hub, and the existing high-water logic compares |z| ([economy.cpp]).
    RunLedger led;
    record_floor(led, -50);
    CHECK(led.deepestFloor == -50);
    record_floor(led, 20);
    CHECK(led.deepestFloor == -50);   // shallower in |z|, ignored
    record_floor(led, 60);
    CHECK(led.deepestFloor == 60);

    // ...and it survives the file with its sign intact, at both ends of the stack.
    for (int z = -127; z <= 127; z += 127) {
        SaveState st;
        st.ledger.deepestFloor = z;
        st.player.floorNumber = z;
        std::vector<std::uint8_t> bytes;
        save_write(st, bytes);
        SaveState back;
        CHECK(save_read(bytes.data(), bytes.size(), back, nullptr, nullptr));
        CHECK(back.ledger.deepestFloor == z);
        CHECK(back.player.floorNumber == z);
    }
}

// ---------------------------------------------------------------------------
// Placement — the half of "load restores your position" that can soft-lock
// ---------------------------------------------------------------------------

// The standard embodied player box: 0.4 m half-width, half-height from stature
// ([embody.cpp] — a 1.75 m adult gives 0.875). Used by every placement test below so the
// numbers in them are the numbers the game uses.
const vec3 kBodyHalf{0.4f, 0.4f, body_half_height(static_cast<std::uint16_t>(1750))};

// The module's ground standing storey ([floor_gen.h] floor_ground_z): air over
// the storey-0 ceiling sandwich. Wall / room-interior probe cells are FOUND in
// the built grid rather than pinned — the module's BSP walls are seed-derived,
// not a fixed lattice.
constexpr std::uint8_t kStandZ = 3;
// One above the standing cell: room air with air underneath — legitimate mid-air.
constexpr std::uint8_t kMidAirZ = 4;

// A Residential floor, the densest wall lattice in the table (stride 8).
void gen_residential(World& w, int floorZ) {
    generate_floor(w, floorZ, floor_spec(FloorKind::Padic), 1337u);
}

// A wall cell at the standing storey with a standable (air over solid) neighbour
// one ring over — found in the built grid, because the module's BSP walls are
// seed-derived, not a fixed lattice a constant could name.
inline bool find_wall_probe(const World& w, int& wx, int& wy) {
    auto freeAt = [&](int x, int y, std::uint8_t z) {
        return !aabb_overlaps_solid(
            w,
            macro_cell_centre(static_cast<std::uint8_t>(wrap_macro(x)),
                              static_cast<std::uint8_t>(wrap_macro(y)), z),
            kBodyHalf);
    };
    for (int y = 4; y < kMacroDim - 4; ++y)
        for (int x = 4; x < kMacroDim - 4; ++x) {
            if (freeAt(x, y, kStandZ)) continue;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if ((dx || dy) && freeAt(x + dx, y + dy, kStandZ) &&
                        w.grid().cell(wrap_macro(x + dx), wrap_macro(y + dy),
                                      kStandZ - 1) != kCellAir) {
                        wx = x;
                        wy = y;
                        return true;
                    }
        }
    return false;
}

void cell_conventions() {
    // A cell centre round-trips to its own cell. This is the whole contract between the
    // save side (which writes a cell from a Transform) and the load side (which builds a
    // Transform from a cell): break it and a restored body is one cell from where it was
    // saved, forever, silently.
    const std::uint8_t probes[] = {0, 1, 2, 40, 91, 127};
    for (std::uint8_t c : probes) {
        std::uint8_t cx = 0, cy = 0, cz = 0;
        macro_cell_of(macro_cell_centre(c, c, c), cx, cy, cz);
        CHECK(cx == c);
        CHECK(cy == c);
        CHECK(cz == c);
    }
    // ...and it is the same convention `embody` places a body by, derived here rather
    // than restated: (cell + 0.5) * cell size.
    const vec3 c = macro_cell_centre(40, 91, kStandZ);
    CHECK(c.x == (40.0f + 0.5f) * kEmbodyCellSize);
    CHECK(c.y == (91.0f + 0.5f) * kEmbodyCellSize);
    CHECK(c.z == (static_cast<float>(kStandZ) + 0.5f) * kEmbodyCellSize);

    // (v20: позиционного ключа ящика больше не существует — запись несёт
    // позицию сама, truncation-конвенция осталась одна: macro_cell_of.)
}

void arrival_cell_is_often_a_wall() {
    // WHY the placement helper exists at all, as a measurement rather than a worry.
    //
    // An elevator ride keeps x/y from the floor it left and sets z = kArrivalCoord
    // ([elevator.cpp]) — the module's ground standing storey. Two floors' BSP
    // wall plans do not align, so the arrival column is often inside a wall,
    // and this counts how often: the number that justifies find_standable_cell
    // existing at all. A wide band, not a formula — the module's wall budget is
    // its own to tune; what is pinned is "walls are common and not everything".
    World w;
    gen_residential(w, 0);
    int solidAtArrival = 0;
    for (int y = 0; y < kMacroDim; ++y)
        for (int x = 0; x < kMacroDim; ++x) {
            const vec3 c = macro_cell_centre(static_cast<std::uint8_t>(x),
                                             static_cast<std::uint8_t>(y), kArrivalCoord);
            if (aabb_overlaps_solid(w, c, kBodyHalf)) ++solidAtArrival;
        }
    CHECK(solidAtArrival > 500);
    CHECK(solidAtArrival < kMacroDim * kMacroDim / 2);
    // The arrival storey IS the standing storey now (floor_ground_z) — landing
    // inside the ceiling sandwich and leaning on the resolver every ride was
    // the old two-number drift.
    static_assert(kArrivalCoord == kStandZ);
}

void solid_cell_resolves_to_a_standable_neighbour() {
    World w;
    gen_residential(w, -26);

    // Probe cells are FOUND in the built grid (the module's BSP walls are
    // seed-derived, not a fixed lattice). Wanted: a wall cell at the standing
    // storey with a standable neighbour one ring over, and a clear room cell
    // whose cell above is also air (the mid-air probe).
    auto freeAt = [&](int x, int y, std::uint8_t z) {
        return !aabb_overlaps_solid(
            w,
            macro_cell_centre(static_cast<std::uint8_t>(wrap_macro(x)),
                              static_cast<std::uint8_t>(wrap_macro(y)), z),
            kBodyHalf);
    };
    auto standAt = [&](int x, int y) {
        return freeAt(x, y, kStandZ) &&
               w.grid().cell(wrap_macro(x), wrap_macro(y), kStandZ - 1) != kCellAir;
    };
    int wallX = -1, wallY = -1, roomX = -1, roomY = -1;
    if (!find_wall_probe(w, wallX, wallY)) wallX = wallY = -1;
    for (int y = 4; y < kMacroDim - 4 && roomX < 0; ++y)
        for (int x = 4; x < kMacroDim - 4 && roomX < 0; ++x)
            if (standAt(x, y) && freeAt(x, y, kMidAirZ)) {
                roomX = x;
                roomY = y;
            }
    CHECK(wallX >= 0);   // the floor really does put walls next to rooms
    CHECK(roomX >= 0);

    // A body cannot stand in a wall, which is exactly the cell an elevator
    // arrival can land on.
    const PlacedCell res =
        find_standable_cell(w, kBodyHalf, static_cast<std::uint8_t>(wallX),
                            static_cast<std::uint8_t>(wallY), kStandZ);
    CHECK(res.ok);
    CHECK(res.moved);                 // it did not pretend the wall was fine
    CHECK(res.rings >= 1);            // and it did not wander far
    CHECK(res.rings <= 2);
    CHECK(res.supported);             // with a floor under the feet
    // Verified independently against the solver's own predicate, not against the
    // helper's own opinion of itself.
    CHECK(!aabb_overlaps_solid(w, macro_cell_centre(res.cx, res.cy, res.cz), kBodyHalf));

    // A cell that is already fine is returned untouched — no drift, no teleport.
    const PlacedCell keep =
        find_standable_cell(w, kBodyHalf, static_cast<std::uint8_t>(roomX),
                            static_cast<std::uint8_t>(roomY), kStandZ);
    CHECK(keep.ok);
    CHECK(!keep.moved);
    CHECK(keep.rings == 0);
    CHECK(keep.cx == roomX && keep.cy == roomY && keep.cz == kStandZ);
    CHECK(keep.supported);

    // Mid-air is NOT a failure and must not relocate anybody: a player who saved while
    // flying was legitimately in the air, and physics will simply drop them. The cell
    // above a standing cell is air with air underneath it.
    const PlacedCell air =
        find_standable_cell(w, kBodyHalf, static_cast<std::uint8_t>(roomX),
                            static_cast<std::uint8_t>(roomY), kMidAirZ);
    CHECK(air.ok);
    CHECK(!air.moved);
    CHECK(!air.supported);            // reported, not corrected
    CHECK(air.cz == kMidAirZ);
}

void fully_solid_neighbourhood_fails_loudly() {
    // The failure the brief asks for by name: everything within reach is solid. The
    // helper must NOT hand back a plausible-looking cell, because a caller would
    // teleport a body into it and that body would never move again.
    World w;
    const int cx = 60, cy = 60, cz = 60;
    const int radius = 3;
    // Fill a block one cell larger than the search, so nothing inside the neighbourhood
    // is free. A default MacroGrid is all air, so only this block is solid.
    for (int dz = -(radius + 1); dz <= radius + 1; ++dz)
        for (int dy = -(radius + 1); dy <= radius + 1; ++dy)
            for (int dx = -(radius + 1); dx <= radius + 1; ++dx)
                w.grid().fill_cell(cx + dx, cy + dy, cz + dz, kMatConcrete);

    const PlacedCell fail = find_standable_cell(
        w, kBodyHalf, static_cast<std::uint8_t>(cx), static_cast<std::uint8_t>(cy),
        static_cast<std::uint8_t>(cz), radius);
    CHECK(!fail.ok);
    CHECK(!fail.moved);
    CHECK(fail.rings == 0);
    // The cell handed back is the one asked for, UNCHANGED — and it is solid. That is
    // the point: there is no safe answer to invent, so a caller that ignores `ok` gets
    // the wall it asked about rather than a wall dressed up as a floor.
    CHECK(fail.cx == static_cast<std::uint8_t>(cx));
    CHECK(fail.cy == static_cast<std::uint8_t>(cy));
    CHECK(fail.cz == static_cast<std::uint8_t>(cz));
    CHECK(aabb_overlaps_solid(
        w, macro_cell_centre(fail.cx, fail.cy, fail.cz), kBodyHalf));

    // A wider search DOES find somewhere, so the refusal above was the radius talking
    // and not the whole world — and where it lands is worth deriving, because it is the
    // support preference in action. The block spans +-4 cells, so the nearest free cells
    // are at ring 5; of those, the only ones with something solid under their feet sit
    // directly on the block's top face (a cell beside the block has air below it, and one
    // below the block has air below that). So the pick is straight up: same column, ring
    // 5, standing on the roof of the obstruction.
    const PlacedCell wider = find_standable_cell(
        w, kBodyHalf, static_cast<std::uint8_t>(cx), static_cast<std::uint8_t>(cy),
        static_cast<std::uint8_t>(cz), radius + 2);
    CHECK(wider.ok);
    CHECK(wider.moved);
    CHECK(wider.rings == static_cast<std::uint8_t>(radius + 2));
    CHECK(wider.supported);
    CHECK(wider.cx == static_cast<std::uint8_t>(cx));
    CHECK(wider.cy == static_cast<std::uint8_t>(cy));
    CHECK(wider.cz == static_cast<std::uint8_t>(cz + radius + 2));
    CHECK(!aabb_overlaps_solid(
        w, macro_cell_centre(wider.cx, wider.cy, wider.cz), kBodyHalf));

    // radius 0 asks "this cell or nothing" and gets nothing.
    const PlacedCell strict = find_standable_cell(
        w, kBodyHalf, static_cast<std::uint8_t>(cx), static_cast<std::uint8_t>(cy),
        static_cast<std::uint8_t>(cz), 0);
    CHECK(!strict.ok);
}

void a_body_in_solid_never_moves_again() {
    // The claim the whole helper rests on, exercised against the real solver rather than
    // asserted from `door.h`: `physics_step` resolves an overlap by backing out, and a
    // body already inside solid has nowhere to back out to.
    LevelStack stack;
    const LayerId layer = stack.push_layer();
    gen_residential(stack.layer(layer), -26);

    Registry reg;
    Entity e = reg.create();
    Transform tr;
    int wallX = 0, wallY = 0;
    CHECK(find_wall_probe(stack.layer(layer), wallX, wallY));
    tr.pos = macro_cell_centre(static_cast<std::uint8_t>(wallX),
                               static_cast<std::uint8_t>(wallY), kStandZ);
    tr.layer = layer;
    reg.emplace<Transform>(e, tr);
    reg.emplace<Velocity>(e);
    reg.emplace<AABB>(e, AABB{kBodyHalf});
    reg.emplace<GravityAffected>(e, GravityAffected{1.0f, false});

    const vec3 before = reg.get<Transform>(e).pos;
    for (int i = 0; i < kSimHz; ++i) physics_step(reg, stack, kSimDt);   // one second
    const vec3 after = reg.get<Transform>(e).pos;
    // Not "barely moved" — did not move at all. Every axis binary-searches back to zero
    // and every velocity component is zeroed, every tick, forever.
    CHECK(std::fabs(after.x - before.x) < 1e-6f);
    CHECK(std::fabs(after.y - before.y) < 1e-6f);
    CHECK(std::fabs(after.z - before.z) < 1e-6f);
    CHECK(aabb_overlaps_solid(stack.layer(layer), after, kBodyHalf));

    // Now the fix, through the entry point an arrival would call.
    const PlacedCell moved = place_body_safely(reg, stack.layer(layer), e);
    CHECK(moved.ok);
    CHECK(moved.moved);
    CHECK(moved.supported);
    const vec3 placed = reg.get<Transform>(e).pos;
    CHECK(placed.x == macro_cell_centre(moved.cx, moved.cy, moved.cz).x);
    CHECK(placed.z == macro_cell_centre(moved.cx, moved.cy, moved.cz).z);
    CHECK(!aabb_overlaps_solid(stack.layer(layer), placed, kBodyHalf));

    // ...and a second of physics leaves it resting on the slab instead of frozen inside
    // plaster. This is the assertion that says the body is playable again.
    for (int i = 0; i < kSimHz; ++i) physics_step(reg, stack, kSimDt);
    const vec3 rest = reg.get<Transform>(e).pos;
    CHECK(!aabb_overlaps_solid(stack.layer(layer), rest, kBodyHalf));
    CHECK(reg.get<GravityAffected>(e).grounded);
    // It fell at most the 0.1 m gap between its feet and the slab, so it is still in the
    // cell it was placed in — the placement is where you wake up, not a hint.
    CHECK(std::fabs(rest.z - placed.z) < 0.2f);
}

void placement_writes_the_body_or_nothing() {
    World w;
    gen_residential(w, 0);

    // Two room interiors on the stride-8 lattice (x%8 = 4 and 6), so both are air at the
    // standing storey and neither is a lattice lobby (those cover 13..19 around
    // 16/48/80/112) or an elevator post (x, y in {14, 18} around each shaft).
    constexpr std::uint8_t kFromX = 20, kFromY = 20;
    constexpr std::uint8_t kSavedX = 30, kSavedY = 30;

    Registry reg;
    Entity e = reg.create();
    Transform tr;
    tr.pos = macro_cell_centre(kFromX, kFromY, kStandZ);
    tr.layer = 0;
    reg.emplace<Transform>(e, tr);
    // Falling fast, which is the state a load can land in.
    reg.emplace<Velocity>(e, Velocity{vec3{0.0f, 0.0f, -30.0f}});
    reg.emplace<AABB>(e, AABB{kBodyHalf});

    // Restore to a saved cell that is fine: the body lands exactly there, and the fall
    // is cancelled — a carried-over 30 m/s would drive it through the floor on the next
    // step, from a position physics had not yet accepted.
    const vec3 want = macro_cell_centre(kSavedX, kSavedY, kStandZ);
    const PlacedCell ok = place_body_at_cell(reg, w, e, kSavedX, kSavedY, kStandZ);
    CHECK(ok.ok);
    CHECK(!ok.moved);
    CHECK(reg.get<Transform>(e).pos.x == want.x);
    CHECK(reg.get<Transform>(e).pos.y == want.y);
    CHECK(reg.get<Transform>(e).pos.z == want.z);
    CHECK(reg.get<Velocity>(e).v.z == 0.0f);

    // A refusal must leave the body exactly where it was, not half-move it.
    World solid;
    for (int dz = 0; dz < 12; ++dz)
        for (int dy = 0; dy < 12; ++dy)
            for (int dx = 0; dx < 12; ++dx)
                solid.grid().fill_cell(dx, dy, dz, kMatConcrete);
    const vec3 held = reg.get<Transform>(e).pos;
    const PlacedCell refused =
        place_body_at_cell(reg, solid, e, 5, 5, 5, /*radius=*/3);
    CHECK(!refused.ok);
    CHECK(reg.get<Transform>(e).pos.x == held.x);
    CHECK(reg.get<Transform>(e).pos.y == held.y);
    CHECK(reg.get<Transform>(e).pos.z == held.z);

    // An entity with no Transform is not a body: refused, and nothing is created.
    Entity bare = reg.create();
    CHECK(!place_body_safely(reg, w, bare).ok);
    CHECK(!reg.all_of<Transform>(bare));
    // A handle that names nothing at all does not walk off anything either.
    CHECK(!place_body_safely(reg, w, entt::null).ok);
}

// ОДИН ПРЕДИКАТ СТОЯНИЯ ([sim/physics.h] stand_probe / support_gap_sub) — «тело родилось в воздухе»
// числом. Судится в ШЕСТИ направлениях гравитации разом: одна зашитая буква
// оси проходит ровно одно из шести (тот же довод, что у suite_gravity_regimes).
void support_gap_follows_the_gravity_frame() {
    // Куб, а не тело: у куба полуразмер вдоль любой оси один, и проверка
    // судит ОСЬ ФРЕЙМА, а не то, что рост лежит по Z.
    const vec3 cube{0.4f, 0.4f, 0.4f};
    constexpr int kC = 40;
    const GravityRegime regimes[] = {
        GravityRegime::NegX, GravityRegime::PosX, GravityRegime::NegY,
        GravityRegime::PosY, GravityRegime::NegZ, GravityRegime::PosZ};
    for (GravityRegime r : regimes) {
        World w;
        w.gravity().regime = r;
        const CellStep d = regime_down(r);
        // Единственная твердь мира — клетка на шаг «ниже» клетки kC.
        w.grid().fill_cell(kC + d.x, kC + d.y, kC + d.z, kMatConcrete);
        const vec3 down{static_cast<float>(d.x), static_cast<float>(d.y),
                        static_cast<float>(d.z)};
        const vec3 centre = macro_cell_centre(kC, kC, kC);
        // Куб над плитой с зазором в 5 см — как настоящее тело, у которого
        // подошва висит на 6–12 см над полом клетки ([save.h] «6.5 cm to
        // spare»). РОВНО НА ГРАНИЦЕ ставить нельзя: `aabb_overlaps_solid`
        // на точной границе клетки отвечает по-разному для «+» и «−»
        // направлений (интервал полуоткрыт), и тест судил бы эту асимметрию,
        // а не ось фрейма.
        constexpr float kGapM = 0.05f;
        const vec3 resting =
            centre + down * (kCellSize * 0.5f - cube.x - kGapM);
        CHECK(support_gap_sub(w, resting, cube) == 0);
        // Поднят на k субвокселей — просвет ровно k.
        for (int k = 1; k <= 5; ++k) {
            const vec3 lifted =
                resting + down * (-static_cast<float>(k) * kVoxelSize);
            CHECK(support_gap_sub(w, lifted, cube) == k);
        }
        // ТОТ ЖЕ мир под ПРОТИВОПОЛОЖНЫМ низом: плита теперь «над головой», и
        // до неё почти вся ось тора. Зашитая ось дала бы здесь тот же ноль.
        GravityRegime opposite = GravityRegime::Zero;
        for (GravityRegime o : regimes) {
            const CellStep od = regime_down(o);
            if (od.x == -d.x && od.y == -d.y && od.z == -d.z) opposite = o;
        }
        w.gravity().regime = opposite;
        const int far = support_gap_sub(w, resting, cube);
        CHECK(far > (kMacroDim - 3) * kSubDim);
        CHECK(far < kMacroDim * kSubDim);
        // Поперечный низ: под кубом вдоль чужой оси тверди нет вовсе.
        for (GravityRegime o : regimes) {
            const CellStep od = regime_down(o);
            if (od.x * d.x + od.y * d.y + od.z * d.z != 0) continue;
            w.gravity().regime = o;
            CHECK(support_gap_sub(w, resting, cube) == kNoSupportSub);
        }
        // Невесомость: низа нет, падать некуда — «стоит» где угодно, и
        // предикат стояния говорит то же самое.
        w.gravity().regime = GravityRegime::Zero;
        CHECK(support_gap_sub(w, resting, cube) == 0);
        CHECK(stand_probe(w, resting, cube).supported);
        // ОДИН вопрос двумя словами: «опора есть» ⟺ «просвет ноль», под
        // родным низом — стоя и поднятым на атом.
        w.gravity().regime = r;
        CHECK(stand_probe(w, resting, cube).fits);
        CHECK(stand_probe(w, resting, cube).supported);
        const vec3 up1 = resting + down * (-kVoxelSize);
        CHECK(stand_probe(w, up1, cube).fits);
        CHECK(!stand_probe(w, up1, cube).supported);
        // Тело, поставленное подошвой в точку поверхности, СТОИТ: центр из
        // `stand_centre` свободен и опёрт. Точка — верх плиты под клеткой kC.
        const vec3 foot = centre + down * (kCellSize * 0.5f);
        const vec3 stood = stand_centre(w, foot, cube);
        CHECK(stand_probe(w, stood, cube).fits);
        CHECK(stand_probe(w, stood, cube).supported);
        CHECK(support_gap_sub(w, stood, cube) == 0);
    }
    // Пустой мир: падать можно вечно (тор), и прибор говорит это, а не 0.
    World empty;
    CHECK(support_gap_sub(empty, macro_cell_centre(kC, kC, kC), cube) ==
          kNoSupportSub);
    CHECK(stand_probe(empty, macro_cell_centre(kC, kC, kC), cube).fits);
    CHECK(!stand_probe(empty, macro_cell_centre(kC, kC, kC), cube).supported);
}

void snapshot_restores_the_row_not_the_body() {
    NpcPool pool;
    pool.init();
    const NpcId id = pool.spawn();
    pool.height_mm(id) = 1750;
    pool.max_hp(id) = 100;
    pool.hp(id) = 100;
    pool.cx(id) = 11;
    pool.cy(id) = 22;
    pool.cz(id) = 1;
    pool.set_floor(id, 7);

    PlayerSnapshot snap{};
    snap.clock.food = 12.5f;
    snap.clock.hpDebt = 0.25f;
    snap.clock.seeded = 1;
    snap.inv.slots[3] = ItemSlot{static_cast<ItemId>(42), 7};
    snap.hp = 61;
    snap.maxHp = 140;
    snap.floorNumber = -26;
    snap.cx = 90;
    snap.cy = 91;
    snap.cz = 3;

    apply_player_snapshot(pool, id, snap);
    CHECK(pool.needs(id).food == 12.5f);
    CHECK(pool.needs(id).hpDebt == 0.25f);   // sub-1-HP attrition is not forgiven
    CHECK(pool.needs(id).seeded == 1);
    CHECK(pool.inventory(id).slots[3].item == static_cast<ItemId>(42));
    CHECK(pool.inventory(id).slots[3].count == 7);
    CHECK(pool.hp(id) == 61);
    CHECK(pool.max_hp(id) == 140);           // main.cpp's inline restore dropped this
    // The cell is NOT written here: placement moves the BODY, and `fold_back` re-derives
    // the row from that transform. Writing both would give two answers to one question.
    CHECK(pool.cx(id) == 11);
    CHECK(pool.cy(id) == 22);
    CHECK(pool.cz(id) == 1);
    // Nor is the floor column: it is the seeding label ([population.cpp] is its only
    // writer) and the save carries the player's floor separately for exactly that
    // reason.
    CHECK(pool.floor(id) == 7);

    // A save that carries no maximum leaves the row's own alone, rather than pinning the
    // player at 0/0 hp where every heal is a no-op.
    PlayerSnapshot blank{};
    blank.hp = 55;
    apply_player_snapshot(pool, id, blank);
    CHECK(pool.hp(id) == 55);
    CHECK(pool.max_hp(id) == 140);

    // The wire is int32 and the row is int16, so the narrowing is clamped, not wrapped:
    // 65636 must not arrive as 100.
    PlayerSnapshot forged{};
    forged.hp = 65636;
    forged.maxHp = 70000;
    apply_player_snapshot(pool, id, forged);
    CHECK(pool.hp(id) == 32767);
    CHECK(pool.max_hp(id) == 32767);

    // An invalid row is a no-op, not a write past the end of a column.
    apply_player_snapshot(pool, pool.count() + 5u, snap);
    CHECK(pool.hp(id) == 32767);
}

void travel_drives_the_existing_elevator() {
    // The load side of floor travel: N labelled floors in one call, through
    // `FloorStreamer::travel` — the same path `[` and `]` use. Mirrors
    // test_floor_travel's setup in game_test.cpp deliberately; if that one changes shape
    // this should too.
    Registry ecs;
    NpcPool pool;
    pool.init();
    FloorRegistry reg;
    LevelStack stack;

    FloorStreamer stream;
    stream.init(stack, /*keepRadius=*/0);   // two recyclable physical layers
    stream.add_module(reg, /*number=*/0, FloorKind::Padic, /*seed=*/1u);
    stream.add_module(reg, /*number=*/-8, FloorKind::Padic, /*seed=*/2u);
    stream.add_module(reg, /*number=*/-26, FloorKind::Padic, /*seed=*/3u);
    const std::uint32_t pop = floor_spec(FloorKind::Padic).population;

    NpcId playerId = kInvalidNpc;
    LoadResult start = stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
    CHECK(start.player != entt::null);
    CHECK(playerId != kInvalidNpc);
    Entity player = start.player;
    CHECK(pool.count() == pop);   // only floor 0 seeded so far

    // Already there: no hops, no state touched, and `arrived` is true — which is what
    // tells the caller it does NOT need to re-arm the floor.
    const LoadTravel here = travel_to_saved_floor(stack, reg, ecs, pool, stream, player,
                                                  0, 0);
    CHECK(here.arrived);
    CHECK(!here.moved);
    CHECK(here.hops == 0);
    CHECK(here.player == player);
    CHECK(here.floor == 0);
    CHECK(pool.count() == pop);

    // A floor this build's stack does not have. Refused whole: a load that travelled
    // halfway is harder to explain than one that says it could not go.
    const LoadTravel nowhere = travel_to_saved_floor(stack, reg, ecs, pool, stream,
                                                     player, 0, -99);
    CHECK(!nowhere.moved);
    CHECK(!nowhere.arrived);
    CHECK(nowhere.floor == 0);
    CHECK(nowhere.player == player);
    CHECK(stream.loaded(reg, 0));
    CHECK(pool.count() == pop);

    // Two labelled floors down, in one call. The sparse gap is the point: 0 -> -26 is
    // not -26 hops, and `from + dir` lands on nothing for most of this stack.
    const LoadTravel deep = travel_to_saved_floor(stack, reg, ecs, pool, stream, player,
                                                  0, -26);
    CHECK(deep.arrived);
    CHECK(deep.moved);
    CHECK(deep.hops == 2);              // via -8, the nearest label on the way
    CHECK(deep.floor == -26);
    CHECK(deep.player != entt::null);
    CHECK(deep.player == player);       // тело едет, а не пересоздаётся
    CHECK(ecs.valid(player));           // и уборка двух покинутых этажей его не снесла
    player = deep.player;
    // Same record throughout — the run is the record, not the entity.
    CHECK(ecs.get<NpcRef>(player).id == playerId);
    CHECK(pool.is_player(playerId));
    CHECK(pool.embodied(playerId));
    CHECK(ecs.get<Transform>(player).layer == deep.layer);
    CHECK(deep.layer == reg.layer_at(-26));
    // Only the destination is resident: keepRadius 0, so the two floors crossed folded
    // back into the cold pool on the way through.
    CHECK(stream.loaded(reg, -26));
    CHECK(!stream.loaded(reg, 0));
    CHECK(!stream.loaded(reg, -8));
    // Each floor seeded its crowd exactly once, including the one only passed through.
    CHECK(pool.count() == 3u * pop);

    // And back up, to prove the direction is derived and not assumed.
    const LoadTravel back = travel_to_saved_floor(stack, reg, ecs, pool, stream, player,
                                                  -26, 0);
    CHECK(back.arrived);
    CHECK(back.hops == 2);
    CHECK(back.floor == 0);
    CHECK(pool.count() == 3u * pop);    // no per-visit growth on the return trip
    CHECK(stream.loaded(reg, 0));
    player = back.player;
    CHECK(ecs.get<NpcRef>(player).id == playerId);
    CHECK(ecs.get<Transform>(player).layer == back.layer);

    // A body with no NpcRef cannot ride: `travel` would forward kInvalidNpc and
    // `ensure_loaded` would designate a SECOND player on the destination floor.
    Entity impostor = ecs.create();
    ecs.emplace<Transform>(impostor, Transform{vec3{4.0f, 4.0f, 3.0f}, back.layer});
    const LoadTravel refused = travel_to_saved_floor(stack, reg, ecs, pool, stream,
                                                     impostor, 0, -8);
    CHECK(!refused.moved);
    CHECK(!refused.arrived);
    CHECK(refused.floor == 0);
    CHECK(!stream.loaded(reg, -8));
    CHECK(pool.count() == 3u * pop);
}

// ---------------------------------------------------------------------------
// FloorModule::candidate is a generation-checked handle, not a bare id
// ---------------------------------------------------------------------------
// WRONG HOME, STATED OUTRIGHT. This test belongs in game_test.cpp beside
// `test_floor_stream` and `test_stream_migration_reembodies`, which is where the rest of
// the streaming behaviour is pinned. It sits here because suite_saveload.inl is the only
// suite the lane that wrote it owned, and a fresh suite_floorstream.inl would FAIL the
// `source_rules` gate — which rejects any tests/suite_*.inl that no tests/*.cpp includes —
// until game_test.cpp picked it up. Move it when that include lands. It is at least not a
// stranger here: `travel_drives_the_existing_elevator` above already drives FloorStreamer.
//
// THE DEFECT. `FloorModule::candidate` is the record a module designates as the player on
// a first load. It was written once when the crowd was seeded and compared as a BARE
// NpcId on every later load — a reference held across the whole session, and the sixth of
// the six bare-id stores [npc_pool.h] lists as blocking `set_recycling(true)`. Armed, the
// designate can die in a macro sweep, its slot be handed to a newborn, and
// `id == fm.candidate` then match a DIFFERENT person who reads as perfectly alive. The
// camera attaches to the wrong creature and nothing logs it.
//
// It is worse than a wrong name. A recycled row is a BLANK row (`NpcPool::reset_row`), and
// hp is NOT copied onto the entity — combat takes `&pool.hp(n->id)` straight from the
// record (combat.cpp:91) and the HUD reads `pool.hp(...)` (main.cpp:1265) — so the
// stranger the camera lands on has hp 0 and max_hp 0. The run would start dead.
//
// The death that matters here is also the one NOTHING reports: the macro sweep publishes
// no NpcDied event, so there is no `*_on_designate_died` handler that could be wired.
// Re-resolving at load time is the only thing that can see it.
//
// RECYCLING IS ARMED IN THE SHIPPING BUILD. `src/app/main.cpp` calls
// `pool.set_recycling(true)` and names this field in its own DONE list of prerequisites,
// so the ABA below is the live configuration, not a rehearsal for a flag nobody has
// flipped. That is also why case 3 (a plain death, recycling off) is kept: it is the
// behaviour the guard must still have if the flag is ever disarmed again.
//
// FIVE CASES, all five asserted, because a guard that refused everything would pass the
// interesting one on its own and a guard that accepted everything would pass case 1:
//   1. live designate   -> still gets the camera (behaviour unchanged)
//   2. recycled slot    -> the newborn does NOT; the module re-designates from its roster
//   3. plain death      -> the same re-designation with recycling OFF
//   4. migrated away    -> nobody, exactly as before (not this lane's defect to change)
//   5. only the excluded slot is left -> nobody, the one documented give-up
//
// MEASURED ON BOTH SIDES, not reasoned about, and measured by RUNNING THIS FILE rather
// than a paraphrase of it. This whole suite was compiled out of tree twice from one
// translation unit and linked against build-win's giga_game.lib / giga_core.lib read-only:
// once with the real src/game/floor_stream.cpp, once with `git show db26b69` of that same
// file — the pre-change revision VERBATIM, no hand-editing, which the identical NpcId /
// NpcHandle width makes compile unchanged against the new header. Residential pop 420,
// designate id 210, seed 1234:
//
//   handle : 793 checks / 0 failures, exit 0. Case 2 camera -> id 209, hp 100, age 24.
//            Case 3 camera -> id 209. Cases 4 and 5 camera -> none.
//   bare id: 793 checks / 12 failures, exit 1. Case 2 camera -> id 210, THE NEWBORN,
//            hp 0, age 0 — the run starts with a dead body. Case 3 camera -> none at all:
//            the designate died, the compare fell through, and the floor came up with
//            nobody in it. Case 5 camera -> the blank recycled row.
//
// Cases 1 and 4 read IDENTICALLY on both sides, which is the part that matters as much as
// the failures: the guard discriminates, it does not simply refuse. sizeof(FloorModule)
// was 48 B either way (module table 12,288 B) — the handle is the same word as the id.
//
// COUNT PIN. This function contributes 63 executed CHECKs to game_test, measured the same
// way: the suite alone prints 730 at db26b69, 779 with the four original cases, 793 with
// case 5 and the guarded reads. CMakeLists.txt pins game_test to an exact total, so that
// pin has to be re-OBSERVED from a real run — it cannot be derived while other lanes are
// also in flight.
void candidate_slot_recycled() {
    const std::uint32_t pop = floor_spec(FloorKind::Padic).population;

    // `seed_floor_from_spec` designates `first + placed/2` — the middle-ish record, so it
    // lands in an interior room rather than a corner (population.cpp). Seeded into a fresh
    // pool `first` is 0, so the designate's id is pop/2 and every assertion below can name
    // it without reaching into FloorStreamer's private module table.
    const NpcId anchor = pop / 2u;

    std::fprintf(stderr,
                 "[floorstream] sizeof(FloorModule) = %u B holding a handle candidate "
                 "(NpcId %u B, NpcHandle %u B — one word either way, so the struct did "
                 "not move); the %d-entry module table is %u B\n",
                 static_cast<unsigned>(sizeof(FloorModule)),
                 static_cast<unsigned>(sizeof(NpcId)),
                 static_cast<unsigned>(sizeof(NpcHandle)), kMaxModules,
                 static_cast<unsigned>(sizeof(FloorModule) *
                                       static_cast<std::size_t>(kMaxModules)));

    { // ---- 1. a LIVE designate still gets the camera ------------------------------
        Registry ecs;
        NpcPool pool;
        pool.init();
        FloorRegistry reg;
        LevelStack stack;
        FloorStreamer stream;
        stream.init(stack, /*keepRadius=*/0);
        stream.add_module(reg, /*number=*/0, FloorKind::Padic, /*seed=*/1234u);
        CHECK(stream.seed_all_modules(pool) == pop);
        CHECK(pool.generation(anchor) == 0);   // never died, so the handle is current

        NpcId playerId = kInvalidNpc;
        const LoadResult r = stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
        CHECK(r.layer != kInvalidLayer);
        CHECK(r.player != entt::null);
        CHECK(playerId == anchor);             // the exact record the module designated
        CHECK(pool.is_player(anchor));
        // Guarded for the same reason as case 2's `havePlayer`: `ecs.get<NpcRef>` on
        // entt::null is undefined behaviour, so an unguarded read here would crash the
        // whole binary on the one failure it is here to report.
        CHECK(r.player != entt::null && ecs.get<NpcRef>(r.player).id == anchor);

        // WHY mint_candidate cannot simply call pool.handle() — the arithmetic, asserted
        // rather than argued. `handle()` packs `id & kNpcIdMask`, so kInvalidNpc masks down
        // to slot kNpcPoolSize-1 and pairs with that slot's generation: the product is
        // neither kInvalidHandle nor a handle naming anybody the caller meant, and it is
        // IN RANGE, so nothing downstream can bounds-check it. That is the entire reason
        // "no designate" has to stay spelled kInvalidHandle instead of pool.handle() of a
        // sentinel. floor_stream.cpp's mint_candidate lives in an anonymous namespace, so
        // this pins the premise it is built on rather than the function.
        CHECK(pool.handle(kInvalidNpc) != kInvalidHandle);
        CHECK(npc_handle_id(pool.handle(kInvalidNpc)) == kNpcPoolSize - 1u);
        CHECK(npc_handle_id(pool.handle(kInvalidNpc)) < pool.capacity()); // legal subscript
        // Below the high-water mark it reads STALE, which routes into the replacement scan
        // and would designate the floor's highest-id resident. On the pool that actually
        // produces kInvalidNpc — reserve exhausted, count_ == kNpcPoolSize — that slot is
        // in range and alive, so this same expression would read TRUE and designate a
        // stranger with no scan at all. Both answers are wrong; only kInvalidHandle is not.
        CHECK(!pool.handle_valid(pool.handle(kInvalidNpc)));
        CHECK(kNpcPoolSize - 1u >= pool.count());   // why it is stale HERE and not there
    }

    { // ---- 2. the designate's slot is RECYCLED into a newborn --------------------
        Registry ecs;
        NpcPool pool;
        pool.init();
        // Armed HERE and not in src/app/main.cpp, deliberately: a test is exactly where an
        // unshipped policy belongs, and the guard has to be proven against the policy
        // before the shipping pool turns it on.
        pool.set_recycling(true);
        CHECK(pool.recycling());
        FloorRegistry reg;
        LevelStack stack;
        FloorStreamer stream;
        stream.init(stack, /*keepRadius=*/0);
        stream.add_module(reg, /*number=*/0, FloorKind::Padic, /*seed=*/1234u);
        CHECK(stream.seed_all_modules(pool) == pop);
        CHECK(pool.floor(anchor) == 0);

        // The designate dies in the sweep. No event, no handler, no notification.
        pool.kill(anchor);
        CHECK(pool.generation(anchor) == 1);          // every handle minted from it: stale
        CHECK(pool.floor(anchor) == kNoFloorLabel);   // a corpse is in no roster

        // ...and the slot goes to a birth ON THIS FLOOR, which is what makes the ids
        // collide in the first place: `reset_row` leaves a recycled slot on kNoFloorLabel,
        // so a newborn is a resident only once something labels it — and a macro birth
        // labels it with its mother's floor.
        const NpcId newborn = pool.spawn();
        CHECK(newborn == anchor);          // the ABA happened, not hypothetically
        CHECK(pool.recycled() == 1);       // out of the free list, not off the tail
        CHECK(pool.alive(newborn));        // and the stored id reads as LIVING again
        pool.set_floor(newborn, 0);
        CHECK(pool.floor_bucket(0).size() == pop);   // -1 corpse, +1 newborn

        // The blank row a bare id would have handed the camera. hp lives in the record,
        // not on the entity, so these ARE the numbers the player would have played with.
        CHECK(pool.hp(newborn) == 0);
        CHECK(pool.max_hp(newborn) == 0);
        CHECK(pool.age(newborn) == 0);

        NpcId playerId = kInvalidNpc;
        const LoadResult r = stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
        CHECK(r.layer != kInvalidLayer);

        // EVERY read of `playerId` below is short-circuited on `havePlayer`, and that is
        // not defensive noise. On a regression the designation fails and playerId stays
        // kInvalidNpc == 0xFFFFFFFF, which is a 4,294,967,295th subscript into a 2^20
        // column: `pool.hp(playerId)` is then an out-of-bounds read, not a failed check.
        // MEASURED: linking this suite against the pre-change floor_stream.cpp made it
        // SEGV at case 3's first unguarded read, which killed the process and swallowed
        // case 4 and every suite after it — a crash instead of seven clean FAILs. A test
        // that dies on exactly the regression it exists to catch reports less than one
        // that fails. Folding the id-validity test INTO the assertion keeps it strictly
        // stronger, never weaker: `havePlayer &&` can only turn a crash into a FAIL.
        const bool havePlayer = playerId != kInvalidNpc;

        std::fprintf(stderr,
                     "[floorstream] designate id %u died in the macro sweep and its slot "
                     "was recycled into a newborn (gen 0 -> %u); the camera went to id %u "
                     "(hp %d, age %u), not to the newborn in slot %u (hp %d, age %u)\n",
                     static_cast<unsigned>(anchor),
                     static_cast<unsigned>(pool.generation(newborn)),
                     static_cast<unsigned>(playerId),
                     havePlayer ? static_cast<int>(pool.hp(playerId)) : -1,
                     havePlayer ? static_cast<unsigned>(pool.age(playerId)) : 0u,
                     static_cast<unsigned>(newborn),
                     static_cast<int>(pool.hp(newborn)),
                     static_cast<unsigned>(pool.age(newborn)));

        // THE FINDING: the stranger who inherited the slot is not handed the camera.
        CHECK(playerId != newborn);
        CHECK(!pool.is_player(newborn));
        // ...and the player is not left unembodied either — the module re-designated from
        // its live roster. Nearest id to the disqualified slot, ties to the lower id, so
        // this is anchor-1 rather than "whatever the bucket happened to hold first".
        CHECK(r.player != entt::null);
        CHECK(playerId == anchor - 1u);
        CHECK(havePlayer && pool.is_player(playerId));
        CHECK(r.player != entt::null && ecs.get<NpcRef>(r.player).id == playerId);
        // A seeded, living resident of THIS floor, not a blank row.
        CHECK(havePlayer && pool.floor(playerId) == 0);
        CHECK(havePlayer && pool.alive(playerId));
        CHECK(havePlayer && pool.hp(playerId) > 0 &&
              pool.hp(playerId) ==
                  static_cast<std::int16_t>(max_hp(pool.rpg(playerId))));
        CHECK(havePlayer && pool.age(playerId) >= 1);
        // The newborn is still embodied, as an ordinary body: re-designation moves the
        // camera, it does not evict anybody from the floor.
        CHECK(pool.embodied(newborn));
    }

    { // ---- 3. a plain death, with recycling OFF (the shipped configuration) -------
        // kill() bumps the generation whether or not the slot is ever handed out, so the
        // handle also catches a designate who simply DIED. With a bare id the compare fell
        // through and the load produced no player at all: the floor came up with nobody
        // holding the camera.
        //
        // Reachable in src/app/main.cpp only if a macro tick lands between
        // `seed_all_modules` and the first `ensure_loaded`; today those two lines are
        // adjacent, so this half is a guard on the contract rather than a fix for a
        // symptom anyone has seen.
        Registry ecs;
        NpcPool pool;
        pool.init();
        CHECK(!pool.recycling());
        FloorRegistry reg;
        LevelStack stack;
        FloorStreamer stream;
        stream.init(stack, /*keepRadius=*/0);
        stream.add_module(reg, /*number=*/0, FloorKind::Padic, /*seed=*/1234u);
        CHECK(stream.seed_all_modules(pool) == pop);

        pool.kill(anchor);
        CHECK(!pool.alive(anchor));
        CHECK(pool.free_slots() == 0);   // not queued: the slot is retired, not reused
        CHECK(pool.floor_bucket(0).size() == pop - 1u);

        NpcId playerId = kInvalidNpc;
        const LoadResult r = stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
        CHECK(r.player != entt::null);
        CHECK(playerId == anchor - 1u);
        // Guarded: this is the exact pair of lines the pre-change build SEGV'd on, because
        // the bare-id compare left playerId == kInvalidNpc and pool.is_player() then
        // subscripted flags_ at 0xFFFFFFFF. See case 2's `havePlayer` comment.
        const bool havePlayer = playerId != kInvalidNpc;
        CHECK(havePlayer && pool.is_player(playerId));
        CHECK(havePlayer && pool.embodied(playerId));
        CHECK(!pool.embodied(anchor));   // the corpse is embodied by nobody's mistake
    }

    { // ---- 4. a LIVE designate who moved OFF this floor -> nobody, as before -----
        // Deliberately unchanged. The handle is VALID, so the designate resolves fine; it
        // simply is not in this floor's roster to embody, and the loop never meets it. The
        // load returns no player — exactly what the bare-id compare did. "The designate
        // migrated" is a different question from "the designate is gone", and answering it
        // here would be a behaviour change this lane did not measure.
        Registry ecs;
        NpcPool pool;
        pool.init();
        FloorRegistry reg;
        LevelStack stack;
        FloorStreamer stream;
        stream.init(stack, /*keepRadius=*/0);
        stream.add_module(reg, /*number=*/0, FloorKind::Padic, /*seed=*/1234u);
        CHECK(stream.seed_all_modules(pool) == pop);

        pool.set_floor(anchor, 1);   // a cold, unregistered floor: pure relabelling
        CHECK(pool.alive(anchor));
        CHECK(pool.floor_bucket(0).size() == pop - 1u);

        NpcId playerId = kInvalidNpc;
        const LoadResult r = stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
        CHECK(r.layer != kInvalidLayer);
        CHECK(r.player == entt::null);
        CHECK(playerId == kInvalidNpc);
        // ...and the rest of the floor is embodied regardless — no player, full crowd.
        CHECK(pool.embodied(0));
        CHECK(!pool.embodied(anchor));
    }

    { // ---- 5. the ONE case the slot exclusion gives up on ------------------------
        // A floor whose only live, non-embodied resident IS the disqualified slot. The
        // scan skips that slot by construction, finds nothing, and the module designates
        // NOBODY — the same answer as a kInvalidHandle candidate. floor_stream.cpp states
        // this as an accepted trade ("a floor with one resident is not the scenario this
        // guard is for") and it was asserted nowhere, which is how a documented trade
        // quietly becomes an undocumented regression. Now it is pinned.
        //
        // It still DISCRIMINATES — it is not a test that passes either way. The bare-id
        // compare matches the newborn sitting in the recycled slot and hands it the camera
        // with hp 0 / max_hp 0, so all four assertions below fail against the old code.
        // Designating nobody is the correct answer here; handing the camera to a blank row
        // is not, and "the floor came up with no player" is a state ensure_loaded's
        // contract already allows (cases 2 and 4 return it).
        Registry ecs;
        NpcPool pool;
        pool.init();
        pool.set_recycling(true);
        FloorRegistry reg;
        LevelStack stack;
        FloorStreamer stream;
        stream.init(stack, /*keepRadius=*/0);
        stream.add_module(reg, /*number=*/0, FloorKind::Padic, /*seed=*/1234u);
        CHECK(stream.seed_all_modules(pool) == pop);

        pool.kill(anchor);
        const NpcId newborn = pool.spawn();
        CHECK(newborn == anchor);        // the ABA again, so the stale slot IS occupied
        pool.set_floor(newborn, 0);

        // Empty the roster AROUND it: every original except the recycled slot dies, so the
        // bucket collapses to exactly the one id the generation check disqualified.
        for (NpcId id = 0; id < pop; ++id)
            if (id != anchor) pool.kill(id);
        CHECK(pool.floor_bucket(0).size() == 1u);
        CHECK(pool.floor_bucket(0)[0] == newborn);   // size 1, so order is not a question

        NpcId playerId = kInvalidNpc;
        const LoadResult r = stream.ensure_loaded(stack, reg, ecs, pool, 0, playerId);
        CHECK(r.layer != kInvalidLayer);
        CHECK(r.player == entt::null);    // nobody — the documented give-up
        CHECK(playerId == kInvalidNpc);
        CHECK(!pool.is_player(newborn));  // above all: NOT the blank recycled row
        CHECK(pool.embodied(newborn));    // still embodied, just not as the player
    }
}

// ОБХОД РОЖДЕНИЯ ЭТАЖА — закон CANON S16.9 и вопрос будильника.
//
// Пинит ровно то, чего до 2026-09-23 не пинило НИЧТО:
//   1) подвижность спрашивается по СТРОКЕ материала, а не по фазе — монолит
//      рыхлого (flow 1.0, фаза Solid) обязан числиться подвижным. Прежний
//      будильник читал medium_level (фазовый) и такую клетку не видел вовсе:
//      висящая куча из сейва не просыпалась ничем;
//   2) однородная страница схлопывается в тип — инвариант «страница
//      существует ⟺ клетка неоднородна». Страница чистого воздуха, рождённая
//      фронтиром без изменения содержимого, уезжала в файл этажа навсегда
//      (604 099 таких в живом сейве владельца, 39% всех страниц);
//   3) неоднородная страница НЕ трогается, и агрегат уровня считается по фазе
//      как раньше — схлопывание не смеет терять атомы.
static void awaken_is_the_one_law() {
    giga::World w;

    // A: страница ЧИСТОГО ВОЗДУХА без единого изменения содержимого — ровно
    // то, что делает фронтир, раскрывая округу впереди материи.
    const std::size_t air = giga::macro_index(20, 20, 20);
    CHECK(giga::materialize_sub_page(w, air) != nullptr);
    // B: монолит рыхлого — полная маска, тип подвижной строки, страницы нет.
    giga::MacroGrid& g = w.grid();
    g.fill_cell(30, 20, 20, giga::kMatRubble);
    const std::size_t rub = giga::macro_index(30, 20, 20);
    // C: лужа в 4 кванта — страница РАЗНОРОДНАЯ, её трогать нельзя.
    const std::size_t pool = giga::macro_index(40, 20, 20);
    for (int sx = 0; sx < 4; ++sx)
        giga::set_sub_material(w, 40, 20, 20, sx, 0, 0, giga::kMatWater);
    // D: бетон — неподвижен по построению (flow 0, diffusion 0).
    g.fill_cell(50, 20, 20, giga::kMatConcrete);
    const std::size_t rock = giga::macro_index(50, 20, 20);

    giga::SubField<giga::CellType>& mats =
        w.subfields().get_or_create<giga::CellType>(giga::kSubMaterialName);
    CHECK(mats.paged(air));  // до обхода страница-призрак ЖИВА
    CHECK(mats.paged(pool));

    const giga::FloorAwakenStats st = giga::floor_awaken(w);

    // (2) Призрак схлопнут, разнородная лужа — нет.
    CHECK(!mats.paged(air));
    CHECK(mats.paged(pool));
    CHECK(st.settled >= 1);
    // (1) Подвижность — по строке: рыхлое и вода да, бетон и воздух нет.
    const std::uint8_t* mob = giga::medium_mobile_data(w);
    CHECK(mob != nullptr);
    CHECK(mob[rub] != 0u);   // <- упадёт, если спрашивать фазу
    CHECK(mob[pool] != 0u);
    CHECK(mob[rock] == 0u);
    CHECK(mob[air] == 0u);
    // (3) Уровень — по фазе, как и был: рыхлое не жидкость.
    CHECK(giga::medium_level_at(w, pool) == 4u);
    CHECK(giga::medium_level_at(w, rub) == 0u);
    CHECK(giga::medium_level_at(w, air) == 0u);
    // Схлопывание не потеряло материю: клетка-призрак читается воздухом.
    CHECK(giga::sub_material_at(w, 20, 20, 20, 3, 3, 3) == giga::kCellAir);
    // Монолит рыхлого читается рыхлым и БЕЗ страницы (он однороден типом).
    CHECK(giga::sub_material_at(w, 30, 20, 20, 3, 3, 3) == giga::kMatRubble);
}

// ИНВАРИАНТ СТРАНИЦЫ — НА ВСЁМ ОБЪЁМЕ И НА ВСЕХ CPU-ПИСАТЕЛЯХ (S16.9).
//
// Чем отличается от awaken_is_the_one_law выше: тот проверяет закон на ЧЕТЫРЁХ
// клетках, собранных руками, и только через floor_awaken. Этот спрашивает у
// всех kMacroCells = 2 097 152 клеток и у самого пула, после того как по миру
// проехали писатели, которые страницы РОЖДАЮТ: set_sub_material, карв, дверь,
// генераторный fill. Оракул производный, пинов нет — см. вывод в шапке
// [world/floor_awaken.h] audit_sub_pages.
//
// ОБЕ ПОЛЯРНОСТИ ЖИВУТ ВНУТРИ ТЕСТА, подсаживать дефект в исходник не надо:
// страница-призрак (чистый воздух, как её рождает open_frontier) создаётся
// здесь же, и аудит ОБЯЗАН её увидеть ДО обхода рождения и не увидеть после.
// Если audit_sub_pages когда-нибудь начнёт возвращать ноль всегда, красной
// станет строка CHECK(ghost.uniform_paged >= 1) — то есть гейт стережёт сам
// себя от ослепления.
//
// Зачем этот гейт вообще: течь страниц §76.5 (~1000 страниц/с в живой сессии,
// монотонно) посадил CPU-код — open_frontier раскрывал округу радиусом 6
// впереди материи. Значит она ловилась БЕЗ GPU, и этот обход её бы поймал.
// Обхода не было, и именно поэтому течь жила незамеченной: GPU-сюиты в CI не
// гоняются нигде, а этот тест живёт в game_test, который гоняется на обеих
// платформах.
static void page_invariant_holds_over_the_whole_volume() {
    giga::World w;
    giga::MacroGrid& g = w.grid();

    // Страница-призрак: чистый воздух, содержимое не менялось ни разу.
    const std::size_t ghostCi = giga::macro_index(20, 20, 20);
    CHECK(giga::materialize_sub_page(w, ghostCi) != nullptr);

    const giga::PageAuditStats ghost = giga::audit_sub_pages(w);
    // ПОЛОЖИТЕЛЬНАЯ ПОЛЯРНОСТЬ: аудит видит нарушение, которое есть.
    CHECK(ghost.paged_cells >= 1);
    CHECK(ghost.uniform_paged >= 1);
    CHECK(ghost.violations() >= 1);
    // И видит его КАК однородную страницу, а не как потерянный слот: слот
    // честно числится за клеткой.
    CHECK(ghost.orphan_slots == 0);

    // Теперь по миру едут настоящие CPU-писатели, каждый из которых рождает
    // страницы: разнородная лужа (set_sub_material), монолит рыхлого (fill),
    // бетонная плита под карв, и сам карв.
    for (int sx = 0; sx < 4; ++sx)
        giga::set_sub_material(w, 40, 20, 20, sx, 0, 0, giga::kMatWater);
    g.fill_cell(30, 20, 20, giga::kMatRubble);
    for (int x = 60; x < 68; ++x)
        for (int y = 20; y < 28; ++y)
            for (int z = 20; z < 24; ++z)
                g.fill_cell(x, y, z, giga::kMatConcrete);
    giga::CarveOp op;
    op.x = 64.5f * giga::kCellSize;
    op.y = 24.5f * giga::kCellSize;
    op.z = 22.5f * giga::kCellSize;
    op.radius = 1.5f;
    op.power = 0xFFFF;
    op.seed = 12345u;
    giga::CarveScratch scratch;
    giga::CarveResult res;
    CHECK(giga::carve_sphere(w, op, scratch, res) > 0);

    // Обход рождения этажа — единственное место, где призрак обязан умереть.
    giga::floor_awaken(w);

    // ОТРИЦАТЕЛЬНАЯ ПОЛЯРНОСТЬ: нарушений нет НИ ОДНОГО на всём объёме.
    const giga::PageAuditStats after = giga::audit_sub_pages(w);
    CHECK(after.uniform_paged == 0);   // <- упадёт, если settle_sub_page снять
    CHECK(after.orphan_slots == 0);    // <- упадёт на потерянном слоте
    CHECK(after.violations() == 0);

    // Призрак схлопнут, а разнородная лужа и карв — НЕТ: схлопывание не смеет
    // забирать страницы, которые несут материю. Без этой строки гейт был бы
    // зелёным у аллокатора, который просто снёс все страницы подряд.
    CHECK(after.paged_cells >= 2);
    CHECK(after.pages_in_use == after.paged_cells);
    // КОМПАКТ (лифт-лимб 3): после рождения верхней воды НЕТ — пул плотный,
    // page_count == pages_in_use. Обе полярности здесь же: строкой выше
    // призрак ДАЛ дыру (settle отправил его слот во free-список), значит
    // без compact() page_slots был бы СТРОГО больше — мутация «компакт
    // снят» красит ровно эту строку.
    CHECK(after.page_slots == after.pages_in_use);

    // И течь второго рода: слот, отданный в свободный список, обязан быть
    // ПЕРЕИСПОЛЬЗОВАН, а не потерян. Рождаем столько же призраков, сколько
    // схлопнули, и учёт пула не должен вырасти.
    const std::size_t inUse = after.pages_in_use;
    CHECK(giga::materialize_sub_page(w, giga::macro_index(21, 20, 20)) != nullptr);
    const giga::PageAuditStats reused = giga::audit_sub_pages(w);
    CHECK(reused.pages_in_use == inUse + 1);
    CHECK(reused.orphan_slots == 0);

    // НОРМАЛИЗАЦИЯ ВЫХОДА ([world/floor_awaken.h] settle_uniform_pages,
    // течь §76.5): свежий призрак строкой выше — ровно «раскрытое без
    // записи», которым фронтир раздувает файл этажа за минуты жизни.
    // Выходной settle фонового кодека обязан его сложить (положительная
    // полярность — settled >= 1 и нарушений ноль), а страницы с материей
    // (лужа, карв) — НЕ трогать (paged_cells >= 2 после).
    const std::size_t settledOut = giga::settle_uniform_pages(w);
    CHECK(settledOut >= 1);
    const giga::PageAuditStats outAudit = giga::audit_sub_pages(w);
    CHECK(outAudit.uniform_paged == 0);
    CHECK(outAudit.orphan_slots == 0);
    CHECK(outAudit.paged_cells >= 2);
    CHECK(outAudit.pages_in_use == inUse); // призрак сложен, материя цела
}

// ОДНОРОДНА КЛЕТКА ПО ПАРЕ (МАТЕРИАЛ, БИТ) — CANON S16.10 «падающее — не
// геометрия». Бит маски рыхлого ставит зрелая тишина клетки, а не ход атома,
// поэтому страница ЦЕЛИКОМ из рыхлого бывает с частичной маской: низ улёгся и
// несёт бит, верх въехал и ещё нет. Свёртка такой страницы в тип стёрла бы
// безмасочные атомы в воздух (закон чтения бесстраничной клетки) — и стирала
// бы на каждом выходе с этажа и на каждом его рождении, то есть как раз там,
// где обвал застигнут посреди падения.
//
// ПОЛЯРНОСТИ: снять `uniform_mask` в settle_sub_page [world/destruct.cpp] —
// краснеют «страница цела» и счёт атомов (512 -> 256); снять его же в
// audit_sub_pages [world/floor_awaken.cpp] — краснеет «аудит не считает
// нарушением». Пустая и полная маски обязаны сворачиваться по-прежнему —
// иначе гейт был бы зелёным у свёртки, которая просто перестала работать.
static void unlaid_rubble_page_survives_collapse() {
    giga::World w;
    giga::MacroGrid& g = w.grid();
    const int cx = 50, cy = 50, cz = 50;
    const std::size_t ci = giga::macro_index(cx, cy, cz);
    auto rubble_atoms = [&] {
        int n = 0;
        for (int sx = 0; sx < 8; ++sx)
            for (int sy = 0; sy < 8; ++sy)
                for (int sz = 0; sz < 8; ++sz)
                    if (giga::sub_material_at(w, cx, cy, cz, sx, sy, sz) ==
                        giga::kMatRubble)
                        ++n;
        return n;
    };
    auto fill_page = [&] {
        giga::CellType* pg = giga::materialize_sub_page(w, ci);
        for (int b = 0; b < giga::kSubVoxels; ++b) pg[b] = giga::kMatRubble;
    };

    // Частичная маска: нижние четыре слоя улеглись, верхние ещё летят.
    fill_page();
    for (int b = 0; b < giga::kSubVoxels / 2; ++b) g.mask(cx, cy, cz).set(b);
    CHECK(!giga::settle_sub_page(w, ci));            // страница цела
    CHECK(giga::audit_sub_pages(w).uniform_paged == 0); // и это не нарушение
    giga::floor_awaken(w);                           // рождение этажа
    CHECK(giga::settle_uniform_pages(w) == 0);       // и выход с него
    CHECK(rubble_atoms() == giga::kSubVoxels);       // ни один атом не пропал

    // Маска дозрела до полной — клетка однородна и сворачивается в тип.
    for (int b = 0; b < giga::kSubVoxels; ++b) g.mask(cx, cy, cz).set(b);
    CHECK(giga::settle_sub_page(w, ci));
    CHECK(g.types()[ci] == giga::kMatRubble);
    CHECK(rubble_atoms() == giga::kSubVoxels);

    // И пустая: клетка целиком в полёте — однородная материя без геометрии.
    fill_page();
    for (int b = 0; b < giga::kSubVoxels; ++b) g.mask(cx, cy, cz).clear(b);
    CHECK(giga::settle_sub_page(w, ci));
    CHECK(g.types()[ci] == giga::kMatRubble);
    CHECK(rubble_atoms() == giga::kSubVoxels);
}

// АУДИТ ЗАКОНА МАСКИ ([world/floor_awaken.h] audit_mask_law) — прибор, по
// которому судится «в каноне нет стен, которых нет». Каждый класс посеян
// поштучно, счёт обязан сойтись: слепой аудит (всегда нули) краснеет первой же
// строкой, перепутанные классы — соседними.
static void mask_law_audit_counts_each_class() {
    giga::World w;
    giga::MacroGrid& g = w.grid();
    const int cx = 10, cy = 11, cz = 12;
    giga::CellType* pg =
        giga::materialize_sub_page(w, giga::macro_index(cx, cy, cz));
    auto put = [&](int b, giga::CellType m, bool bit) {
        pg[b] = m;
        if (bit) g.mask(cx, cy, cz).set(b);
    };
    put(0, giga::kMatRubble, true);    // улёгшееся
    put(1, giga::kMatRubble, true);
    put(2, giga::kMatRubble, false);   // летит: под ним (слой ниже) пусто
    // Лежит без бита: атом слоем выше улёгшегося (бит 0) — опёрт.
    put(giga::sub_bit(0, 0, 1), giga::kMatRubble, false);
    put(3, giga::kMatConcrete, true);  // обычная статика
    put(4, giga::kMatConcrete, false); // статика без бита
    put(5, giga::kMatWater, false);    // вода — как положено
    put(6, giga::kMatWater, true);     // бит над жидкостью — призрак
    put(7, giga::kCellAir, true);      // бит над воздухом — призрак
    put(8, giga::kCellAir, true);
    // Бесстраничная клетка воздуха с битами — три призрака во второй клетке.
    for (int b = 0; b < 3; ++b) g.mask(40, 41, 42).set(b);
    // Бесстраничная полная стена — чиста.
    g.fill_cell(60, 61, 62, giga::kMatConcrete);

    const giga::MaskAuditStats a = giga::audit_mask_law(w);
    CHECK(a.loose == 4);
    CHECK(a.loose_unlaid == 2);
    CHECK(a.loose_unlaid_supported == 1); // только тот, что лежит на бите
    CHECK(a.static_unmasked == 1);
    CHECK(a.ghost_bits == 3 + 3);
    CHECK(a.ghost_cells == 2);
    // Пустой мир — нули, а не мусор.
    giga::World empty;
    const giga::MaskAuditStats z = giga::audit_mask_law(empty);
    CHECK(z.loose == 0 && z.ghost_bits == 0 && z.static_unmasked == 0);
}

// ФРОНТИР РОЖДЕНИЯ ЭТАЖА (лифт-лимб, шаг 2; [world/floor_awaken.h]).
// Страницы вокруг подвижной материи раскрывал писатель на главном потоке в
// кадре входа (78 893 страницы за 118.5 мс); теперь их раскрывает рождение
// этажа — тем же законом и по тем же источникам. Тест без GPU держит сам
// закон; что рождение его ЗОВЁТ — стережёт suite_prebuild (оба пути).
//
// ПОЛЯРНОСТИ [world/floor_awaken.cpp]: фильтр источников без
// `cell_full_static` — краснеет счёт источников (монолит бетона с меткой
// подвижности); `cell_full_static` без `!material_is_medium` — краснеют
// «рыхлый монолит — источник» и его страница; куб без заворота тора —
// краснеет клетка за швом; радиус на единицу больше — краснеет «за радиусом
// страницы нет».
static void frontier_is_born_with_the_floor() {
    giga::World w;
    giga::MacroGrid& g = w.grid();
    const giga::SubField<giga::CellType>& f =
        w.subfields().get_or_create<giga::CellType>(giga::kSubMaterialName);
    const int R = giga::kFrontierRadius;

    // Лужа посреди пустоты; рядом — бетонная глыба (полная статика).
    for (int sx = 0; sx < 4; ++sx)
        giga::set_sub_material(w, 40, 40, 40, sx, 0, 0, giga::kMatWater);
    for (int x = 42; x < 45; ++x) g.fill_cell(x, 40, 40, giga::kMatConcrete);
    // Лужа в углу тора: куб обязан завернуться через шов по всем осям.
    for (int sx = 0; sx < 4; ++sx)
        giga::set_sub_material(w, 0, 0, 0, sx, 0, 0, giga::kMatWater);
    // Монолит рыхлого: полная маска, но материя подвижна — источник.
    g.fill_cell(90, 90, 90, giga::kMatRubble);

    giga::floor_awaken(w);
    CHECK(giga::audit_sub_pages(w).uniform_paged == 0); // до фронтира — чисто
    // Метка подвижности на полной СТАТИКЕ (такой её оставляет устаревший
    // агрегат): будильник её не будит, и источником она быть не должна.
    giga::medium_mobile_field(w).data()[giga::macro_index(43, 40, 40)] = 1u;

    const std::size_t before = giga::audit_sub_pages(w).paged_cells;
    // Пул после рождения зарезервирован под потолок (страниц не больше, чем
    // клеток) и больше не переезжает: тысячи страниц фронтира ложатся без
    // единой реаллокации. ПОЛЯРНОСТЬ: снять reserve_pages в floor_awaken —
    // вектор растёт удвоением, указатель меняется, строка ниже краснеет.
    const giga::CellType* const poolAt = f.pages_data();
    const giga::FloorFrontierStats born = giga::floor_open_frontier(w);
    CHECK(f.pages_data() == poolAt);
    CHECK(born.sources == 3); // две лужи и рыхлый монолит; бетон — нет
    CHECK(born.pages > 0);
    CHECK(giga::audit_sub_pages(w).paged_cells == before + born.pages);

    // Закон куба: вокруг источника страницу имеет всё, кроме полной статики.
    int holes = 0, pagedStatic = 0;
    for (int dz = -R; dz <= R; ++dz)
        for (int dy = -R; dy <= R; ++dy)
            for (int dx = -R; dx <= R; ++dx) {
                const auto ci = static_cast<std::uint32_t>(giga::macro_index(
                    40 + dx, 40 + dy, 40 + dz));
                const bool stat = giga::cell_full_static(w, ci);
                if (stat && f.paged(ci)) ++pagedStatic;
                if (!stat && !f.paged(ci)) ++holes;
            }
    CHECK(holes == 0);
    CHECK(pagedStatic == 0);
    // За радиусом страницы нет: фронтир — куб, а не весь этаж.
    CHECK(!f.paged(giga::macro_index(40 + R + 1, 40, 40)));
    CHECK(f.paged(giga::macro_index(40 + R, 40, 40)));
    // Шов тора: сосед угловой лужи по ту сторону всех трёх осей.
    CHECK(f.paged(giga::macro_index(giga::kMacroDim - R, giga::kMacroDim - R,
                                    giga::kMacroDim - R)));
    // Рыхлый монолит получил страницу сам: он поедет целиком.
    CHECK(f.paged(giga::macro_index(90, 90, 90)));

    // ГЛАВНОЕ: повторное раскрытие — ноль страниц. Это то, что остаётся
    // главному потоку в кадре входа.
    const giga::FloorFrontierStats again = giga::floor_open_frontier(w);
    CHECK(again.sources == born.sources);
    CHECK(again.pages == 0);

    // Раскрытые страницы воздуха однородны — названная оговорка S16.9, и
    // живут они до выхода с этажа: нормализация складывает их все, а материя
    // цела (лужи остаются страницами, рыхлый монолит — своим типом).
    CHECK(giga::audit_sub_pages(w).uniform_paged > 0);
    CHECK(giga::settle_uniform_pages(w) >= born.pages - 1);
    CHECK(giga::audit_sub_pages(w).uniform_paged == 0);
    CHECK(giga::sub_material_at(w, 40, 40, 40, 0, 0, 0) == giga::kMatWater);
    CHECK(giga::sub_material_at(w, 90, 90, 90, 3, 3, 3) == giga::kMatRubble);
}

// ХОД C ([matwej.md] §9.4, решение владельца): ВЫХОД С ЭТАЖА КРАДЁТ ПУЛ.
//
// Что мерилось. Кадр поездки печатал `[lift] leave 0: copy 634 ms`: выход
// КОПИРОВАЛ пул страниц суб-материалов (1.6 ГиБ) ради фонового кодека, тогда
// как кодеку нужна не копия, а СОБСТВЕННОСТЬ. Лечение — перемещение, и
// `write_floor_file_async` теперь берёт `World&` именно поэтому.
//
// ЗАЧЕМ ГЕЙТ, если «просто std::move». У SubField не было ОБЪЯВЛЕННОГО
// перемещения, а неявное уносит `pageOf_` целиком и оставляет источник с
// ПУСТОЙ таблицей. Крадут у ЖИВОГО World — слот покинутого этажа
// перерабатывается позже, а на пути F5/--shot не перерабатывается вовсе, — и
// paged()/at()/page() индексируют таблицу БЕЗ проверки размера: закон
// структуры в том, что таблица всегда kMacroCells. То есть неявный move давал
// чтение за концом вектора на КАЖДОМ чтении поля, и дефект был бы зелёным во
// всём дереве: санитайзер в CI не бежит ни на одной платформе.
//
// Оракул не производный, пинов нет: спрашивается ВЕСЬ объём таблицы (2 097 152
// клетки, включая последнюю — ту самую, чьё чтение и уходило за конец), и обе
// полярности живут внутри теста — пул ЕСТЬ до кражи и его НЕТ после.
//
// Мутации поштучно: снять `o.revive_empty()` из move-конструктора — падает
// блок (2); снять из move-присваивания — падает блок (4); снять
// `pages_.shrink_to_fit()` из `clear()` — падает последняя строка, потому что
// bytes() продолжает числить снятый пул вместимостью.
static void leaving_a_floor_steals_the_pool() {
    giga::World w;
    giga::MacroGrid& g = w.grid();

    // Материя, которая РОЖДАЕТ страницы: покрашенный слой на бетонной плите
    // (слои материалов) и разнородная лужа (среда).
    g.fill_cell(10, 10, 5, giga::kMatConcrete);
    for (int sy = 0; sy < 8; ++sy)
        giga::set_sub_material(w, 10, 10, 5, 0, sy, 0, giga::kMatPlaster);
    for (int sx = 0; sx < 4; ++sx)
        giga::set_sub_material(w, 40, 20, 20, sx, 0, 0, giga::kMatWater);

    giga::SubField<giga::CellType>& mats =
        w.subfields().get_or_create<giga::CellType>(giga::kSubMaterialName);
    const std::size_t coat = giga::macro_index(10, 10, 5);
    const std::size_t pool = giga::macro_index(40, 20, 20);
    const std::size_t table = giga::kMacroCells * sizeof(std::uint32_t);
    const std::size_t onePage = sizeof(giga::CellType) * giga::kSubVoxels;
    CHECK(mats.paged(coat));
    CHECK(mats.paged(pool));
    CHECK(mats.pages_in_use() == 2);
    CHECK(mats.bytes() >= table + 2 * onePage); // пул ЕСТЬ — иначе гейт пуст

    // (1) КРАЖА — ровно та, что делает write_floor_file_async: пул уезжает в
    // shared_ptr фонового кодека, и уезжает ЦЕЛИКОМ.
    auto stolen =
        std::make_shared<giga::SubField<giga::CellType>>(std::move(mats));
    CHECK(stolen->pages_in_use() == 2);
    CHECK(stolen->paged(coat));
    // Уехали СТРАНИЦЫ, а не одна таблица: красочный атом и базовый атом той
    // же клетки читаются у вора по-разному.
    CHECK(stolen->at(coat, giga::sub_bit(0, 3, 0), giga::kMatConcrete) ==
          giga::kMatPlaster);
    CHECK(stolen->at(coat, giga::sub_bit(7, 7, 7), giga::kMatConcrete) ==
          giga::kMatConcrete);

    // (2) ИСТОЧНИК ВАЛИДЕН, а не «пуст по-вектору»: таблица спрашивается на
    // ВСЕХ клетках и ни одна не числится страничной.
    std::size_t stillPaged = 0;
    for (std::size_t ci = 0; ci < giga::kMacroCells; ++ci)
        if (mats.paged(ci)) ++stillPaged;
    CHECK(stillPaged == 0);
    CHECK(!mats.paged(giga::kMacroCells - 1)); // последняя запись таблицы
    CHECK(mats.pages_in_use() == 0);
    CHECK(mats.page(coat) == nullptr);
    // Закон бесстраничной клетки: читается база вызывающего, слово в слово.
    CHECK(mats.at(pool, 0, giga::kMatConcrete) == giga::kMatConcrete);

    // (3) И ПИШЕТСЯ: живой мир продолжает жить на обокраденном поле — тот же
    // писатель рождает страницу заново в ТОМ ЖЕ поле (реестр не пересоздан).
    giga::set_sub_material(w, 40, 20, 20, 0, 0, 0, giga::kMatWater);
    CHECK(mats.paged(pool));
    CHECK(mats.pages_in_use() == 1);
    CHECK(giga::sub_material_at(w, 40, 20, 20, 0, 0, 0) == giga::kMatWater);
    CHECK(giga::sub_material_at(w, 40, 20, 20, 7, 7, 7) == giga::kCellAir);

    // (4) ВТОРАЯ ПОЛОВИНА ПУТИ — ПРИСВАИВАНИЕ. Фоновая лямбда вселяет пул в
    // свой World ровно так (`get_or_create<CellType>(...) = std::move(*mats)`
    // в [src/app/main.cpp]), и источник обязан остаться валидным и здесь:
    // shared_ptr жив до конца лямбды, то есть ПОСЛЕ присваивания его ещё
    // может прочитать кто угодно.
    giga::World tmp;
    tmp.subfields().get_or_create<giga::CellType>(giga::kSubMaterialName) =
        std::move(*stolen);
    CHECK(giga::sub_material_at(tmp, 10, 10, 5, 0, 3, 0) == giga::kMatPlaster);
    CHECK(!stolen->paged(coat));
    CHECK(!stolen->paged(giga::kMacroCells - 1));
    CHECK(stolen->pages_in_use() == 0);

    // (5) БЮДЖЕТ НЕ ВРЁТ: снятые страницы уходят из bytes(), а не числятся
    // вместимостью вечно (§9.4, мелочь к clear()). Таблица остаётся — она и
    // ЕСТЬ валидное пустое поле, её 8 МиБ законны.
    CHECK(mats.bytes() - table >= onePage); // страница из (3) ещё жива
    mats.clear();
    CHECK(mats.bytes() >= table);
    CHECK(mats.bytes() - table < onePage); // <- упадёт без shrink_to_fit
}

// Б6.1: ВСЕЛЕНИЕ НЕ БЕРЁТ ОСТАНКИ И НЕ ВЕРИТ ГОЛОМУ СЛОТУ.
//
// Репро жалобы владельца «убил себя и навесило на рагдолл». Щуп в живой игре
// напечатал приговор: `вселение в запись 1287 | gen ref=0 pool=1 | corpse=1
// rigid=1` — отбор взял ТРУП, чей слот уже переиспользовали. Оба вселения
// (смерть и добровольное) спрашивали `pool.valid(id) && pool.alive(id)`, то
// есть голый номер слота, при ВЗВЕДЁННОЙ переработке слотов.
//
// Мутации поштучно: убрать проверку поколения — падает последняя строка;
// убрать исключение останков — падают строки про Corpse и RigidBody.
static void possession_refuses_remains_and_stale_slots() {
    giga::Registry reg;
    giga::game::NpcPool pool;
    pool.init();

    const giga::game::NpcId id = pool.spawn();
    pool.hp(id) = 100;
    pool.max_hp(id) = 100;
    const giga::Entity body = giga::game::embody(reg, pool, id, 0);
    CHECK(body != entt::null);
    CHECK(giga::game::possessable(reg, pool, body)); // живой житель годен

    // ОСТАНКИ. Метка трупа снимает годность и возвращает её при снятии —
    // обе полярности, чтобы предикат не оказался всегда-ложным.
    reg.emplace<giga::game::Corpse>(body, giga::game::Corpse{});
    CHECK(!giga::game::possessable(reg, pool, body));
    reg.remove<giga::game::Corpse>(body);
    CHECK(giga::game::possessable(reg, pool, body));

    // ТЕЛО ПОД СОЛВЕРОМ. physics_step такие пропускает, и вселившийся игрок
    // просто не ходил бы — вторая половина симптома владельца.
    reg.emplace<giga::RigidBody>(body, giga::RigidBody{});
    CHECK(!giga::game::possessable(reg, pool, body));
    reg.remove<giga::RigidBody>(body);
    CHECK(giga::game::possessable(reg, pool, body));

    // ПОКОЛЕНИЕ — ровно то, что напечатал щуп: слот жив, но ссылка чужая.
    giga::game::NpcRef& ref = reg.get<giga::game::NpcRef>(body);
    ref.gen = static_cast<std::uint16_t>(pool.generation(id) + 1);
    CHECK(!giga::game::possessable(reg, pool, body));
}

// ТРУП-КАРЛИК (враждебное ревью плана тел, 2026-11-25). Мерим то, на что
// жалуется глаз, — РОСТ пересобранного трупа, а не байты записи: прежний
// гейт бит-в-бит был зелёным, потому что неподвижная точка у пересборки
// была, только точкой карлика. Сборка формы переписывает AABB корня
// габаритом таза, сейв брал AABB — и после первого же перезахода на этаж
// труп 1.8 м пересобирался ростом 0.36 м. Путь — настоящий: смерть идёт
// через `finalize_deaths`, а не через заготовку «как будто труп».
//
// Мутация (прогнана): вернуть в сбор `rec.half = AABB корня` — красная
// по росту и по силуэту записи.
static void corpse_keeps_its_height_across_a_revisit() {
    LevelStack deathStack; // труп раскладывается в кадре слоя (CANON S28)
    deathStack.push_layer();
    giga::Registry reg;
    giga::game::NpcPool pool;
    pool.init();
    giga::game::EventBus bus;
    bus.init();
    const giga::game::NpcId id = pool.spawn();
    pool.hp(id) = 10;
    pool.max_hp(id) = 10;
    const giga::Entity body = giga::game::embody(reg, pool, id, 0);
    const giga::vec3 living = reg.get<giga::AABB>(body).half;
    giga::game::apply_damage(reg, pool, body, 50,
                             giga::game::DamageChannel::Kinetic, entt::null);
    CHECK(giga::game::finalize_deaths(reg, deathStack, pool, bus, 7u) == 1u);

    // Рост трупа — размах его частей по вертикали сразу после сборки (до
    // физики): от низа самой низкой части до верха самой высокой.
    auto corpse_span = [](giga::Registry& r) {
        giga::Entity root = entt::null;
        for (auto e : r.view<const giga::game::Corpse>()) root = e;
        float lo = 1e9f, hi = -1e9f;
        auto take = [&](giga::Entity e) {
            const float z = r.get<const giga::Transform>(e).pos.z;
            const float h = r.get<const giga::AABB>(e).half.z;
            lo = std::min(lo, z - h);
            hi = std::max(hi, z + h);
        };
        take(root);
        for (auto e : r.view<const giga::game::BodySegment,
                             const giga::Transform, const giga::AABB>())
            if (r.get<const giga::game::BodySegment>(e).root == root) take(e);
        return hi - lo;
    };
    const float spanDeath = corpse_span(reg);
    CHECK(spanDeath > 1.5f * living.z); // тело, а не таз
    CHECK(reg.view<const giga::game::Corpse>().size() == 1u);
    for (auto e : reg.view<const giga::game::Corpse>()) {
        const giga::vec3 bh = reg.get<const giga::game::Corpse>(e).bodyHalf;
        CHECK(bh.x == living.x && bh.y == living.y && bh.z == living.z);
    }

    // Уход с этажа и возвращение: запись несёт силуэт ЖИВОГО...
    giga::game::FloorEntityState ents;
    giga::game::gather_floor_entities(reg, 0, 0, ents);
    CHECK(ents.corpses.size() == 1u);
    if (ents.corpses.empty()) return;
    const giga::vec3 rh = ents.corpses[0].half;
    CHECK(rh.x == living.x && rh.y == living.y && rh.z == living.z);

    // ...и пересборка даёт труп того же роста, бит-в-бит (та же сборка из
    // той же записи силуэта, позиция корня та же).
    CHECK(giga::game::spawn_corpse_records(
              reg, 0, 0, ents.corpses.data(), ents.corpses.size(),
              giga::steer_frame_of(&deathStack.layer(0).gravity())) == 1u);
    const float spanRevisit = corpse_span(reg);
    CHECK(spanRevisit == spanDeath);

    // Второй круг — неподвижная точка: запись после пересборки та же.
    giga::game::FloorEntityState again;
    giga::game::gather_floor_entities(reg, 0, 0, again);
    CHECK(again.corpses.size() == 1u);
    if (!again.corpses.empty()) {
        const giga::vec3 ah = again.corpses[0].half;
        CHECK(ah.x == rh.x && ah.y == rh.y && ah.z == rh.z);
    }
}

// ---------------------------------------------------------------------------
// Инкремент E (matwej.md §17.4, §21 E): дельта этажа вместо 158 МиБ слепка
// ---------------------------------------------------------------------------
// Гейт 1: генератор обязан быть бит-в-бит детерминированным по (kind, number,
// seed), иначе дельта относительно повторной генерации лжёт.
// Гейт 2: файл нетронутого этажа <= 100 КиБ (против прежних ~158 МиБ).
// Гейт 3: полный round-trip после карва, среды, покраски и пятен (stain) —
// побитовая идентичность MacroGrid, SubField<CellType> и SubField<StainRGB>,
// плюс атомарный отказ при битой дельте или чужой genVersion.
static void floor_delta_persistence_gates() {
    auto fnv64_mix = [](std::uint64_t h, const void* data, std::size_t bytes) {
        const auto* p = static_cast<const std::uint8_t*>(data);
        for (std::size_t i = 0; i < bytes; ++i) {
            h ^= static_cast<std::uint64_t>(p[i]);
            h *= 0x100000001B3ull;
        }
        return h;
    };
    struct WorldHashes {
        std::uint64_t types = 0;
        std::uint64_t masks = 0;
        std::uint64_t mats = 0;
    };
    auto hash_world = [&](const giga::World& w) -> WorldHashes {
        WorldHashes out;
        out.types = 0xCBF29CE484222325ull;
        out.masks = 0xCBF29CE484222325ull;
        out.mats = 0xCBF29CE484222325ull;
        const auto& types = w.grid().types();
        const auto& masks = w.grid().masks();
        out.types = fnv64_mix(out.types, types.data(),
                              types.size() * sizeof(giga::CellType));
        out.masks = fnv64_mix(out.masks, masks.data(),
                              masks.size() * sizeof(giga::SubMask));
        const auto* mats =
            w.subfields().find<giga::CellType>(giga::kSubMaterialName);
        for (std::size_t ci = 0; ci < giga::kMacroCells; ++ci) {
            const giga::CellType* pg = mats ? mats->page(ci) : nullptr;
            if (!pg) {
                const std::uint8_t tag = 0u;
                out.mats = fnv64_mix(out.mats, &tag, 1);
                out.mats = fnv64_mix(out.mats, &types[ci], sizeof(giga::CellType));
            } else {
                const std::uint8_t tag = 1u;
                out.mats = fnv64_mix(out.mats, &tag, 1);
                out.mats = fnv64_mix(out.mats, pg,
                                     giga::kSubVoxels * sizeof(giga::CellType));
            }
        }
        return out;
    };

    // --- 1. Пин детерминизма генератора (все три геометрии) ---------------
    struct Case {
        FloorKind kind;
        int number;
        unsigned seed;
    };
    const Case cases[] = {
        {FloorKind::Padic, -2, 0x12345678u},
        {FloorKind::Blame, 5, 0x87654321u},
        {FloorKind::Khrushi, 6, 0xCAFEBABEu},
    };
    for (const Case& c : cases) {
        giga::World a;
        floor_declare_rules(a, c.number, floor_spec(c.kind), c.seed);
        generate_floor(a, c.number, floor_spec(c.kind), c.seed);

        // Предварительно загрязняем `b` другим модулем, чтобы доказать чистый
        // перезапуск поверх переработанного слота LevelStack.
        giga::World b;
        generate_floor(b, 13, floor_spec(FloorKind::Blame), 0xDEADBEEFu);
        floor_declare_rules(b, c.number, floor_spec(c.kind), c.seed);
        generate_floor(b, c.number, floor_spec(c.kind), c.seed);

        const WorldHashes ha = hash_world(a);
        const WorldHashes hb = hash_world(b);
        CHECK(ha.types == hb.types);
        CHECK(ha.masks == hb.masks);
        CHECK(ha.mats == hb.mats);
        CHECK(a.grid().types() == b.grid().types());
        CHECK(std::memcmp(a.grid().masks().data(), b.grid().masks().data(),
                          a.grid().masks().size() * sizeof(giga::SubMask)) == 0);

        // Дискриминация: соседний сид обязан давать другой мир.
        giga::World diff;
        generate_floor(diff, c.number, floor_spec(c.kind), c.seed ^ 1u);
        const WorldHashes hd = hash_world(diff);
        CHECK(ha.types != hd.types || ha.masks != hd.masks);
    }

    // --- 2. Гейт размера нетронутого этажа (<= 100 КиБ) -------------------
    for (const Case& c : cases) {
        const FloorModuleKey key{static_cast<std::uint8_t>(c.kind), c.seed,
                                 module_gen_version(c.kind)};
        {
            giga::World pristine;
            floor_declare_rules(pristine, c.number, floor_spec(c.kind), c.seed);
            generate_floor(pristine, c.number, floor_spec(c.kind), c.seed);
            std::vector<std::uint8_t> file;
            floor_file_write(pristine, c.number, file, nullptr, &key);
            std::fprintf(stderr,
                         "[delta] pristine %s floor %d: %zu B\n",
                         floor_spec(c.kind).name, c.number, file.size());
            CHECK(file.size() > kFloorHeaderWire);
            CHECK(file.size() <= 100u * 1024u);
        }
        {
            // Боевой жизненный цикл входа/выхода: rules + awaken + frontier +
            // settle_uniform_pages — файл обязан оставаться <= 100 КиБ.
            giga::World visited;
            floor_declare_rules(visited, c.number, floor_spec(c.kind), c.seed);
            generate_floor(visited, c.number, floor_spec(c.kind), c.seed);
            floor_apply_rules(visited, c.number, floor_spec(c.kind), c.seed);
            giga::floor_awaken(visited);
            giga::floor_open_frontier(visited);
            giga::settle_uniform_pages(visited);
            std::vector<std::uint8_t> file;
            floor_file_write(visited, c.number, file, nullptr, &key);
            std::fprintf(stderr,
                         "[delta] visited-untouched %s floor %d: %zu B\n",
                         floor_spec(c.kind).name, c.number, file.size());
            CHECK(file.size() <= 100u * 1024u);
        }
    }

    // --- 3. Round-trip после карва, среды, покраски и пятен (stain) -------
    const FloorKind rtKind = FloorKind::Padic;
    const int rtFloor = -4;
    const unsigned rtSeed = 0x1337BEEFu;
    const FloorModuleKey rtKey{static_cast<std::uint8_t>(rtKind), rtSeed,
                               module_gen_version(rtKind)};
    giga::World live;
    floor_declare_rules(live, rtFloor, floor_spec(rtKind), rtSeed);
    generate_floor(live, rtFloor, floor_spec(rtKind), rtSeed);
    floor_apply_rules(live, rtFloor, floor_spec(rtKind), rtSeed);
    giga::floor_awaken(live);
    giga::floor_open_frontier(live);
    stamp_lift_protection(live);

    // Находим реальную непустую твёрдую клетку (не под щитом лифта) и карвим её:
    // на Residential стены и перекрытия тонкие (частичная маска), сплошные — под щитом.
    int carveCx = -1, carveCy = -1, carveCz = -1;
    for (int z = 2; z < kMacroDim - 2 && carveCx < 0; ++z) {
        for (int y = 0; y < kMacroDim && carveCx < 0; ++y) {
            for (int x = 0; x < kMacroDim && carveCx < 0; ++x) {
                const std::size_t ci = giga::macro_index(x, y, z);
                if (!live.grid().masks()[ci].empty() &&
                    !giga::material_is_medium(live.grid().types()[ci]) &&
                    !live.masks().shielded_cell(ci)) {
                    carveCx = x;
                    carveCy = y;
                    carveCz = z;
                }
            }
        }
    }
    CHECK(carveCx >= 0);
    giga::CarveScratch scratch;
    giga::CarveResult res;
    const giga::CarveOp carveOp{
        (static_cast<float>(carveCx) + 0.5f) * giga::kCellSize,
        (static_cast<float>(carveCy) + 0.5f) * giga::kCellSize,
        (static_cast<float>(carveCz) + 0.5f) * giga::kCellSize,
        1.5f, 0xFFFF, 0xABCDEu, 512};
    CHECK(giga::carve_sphere(live, carveOp, scratch, res) > 0);
    CHECK(!res.destroyed.empty());

    // Покраска (на реальной бетонной опоре), лужа воды и однородная вода + unlaid рыхлое (S16.10).
    live.grid().fill_cell(22, 22, 10, giga::kMatConcrete);
    for (int sx = 0; sx < 4; ++sx)
        giga::set_sub_material(live, 22, 22, 10, sx, 1, 2, giga::kMatPlaster);
    live.grid().clear_cell(23, 22, 10);
    for (int sx = 0; sx < 6; ++sx)
        giga::set_sub_material(live, 23, 22, 10, sx, 0, 0, giga::kMatWater);
    live.grid().clear_cell(61, 61, 61);
    live.grid().set_cell(61, 61, 61, giga::kMatWater);

    live.grid().clear_cell(62, 61, 61);
    const std::size_t rubbleCi = giga::macro_index(62, 61, 61);
    {
        giga::CellType* pg = giga::materialize_sub_page(live, rubbleCi);
        CHECK(pg != nullptr);
        for (int b = 0; b < giga::kSubVoxels; ++b) pg[b] = giga::kMatRubble;
        for (int b = 0; b < giga::kSubVoxels / 2; ++b)
            live.grid().mask(62, 61, 61).set(b);
    }

    // Пятно крови на твёрдом атоме выкарвленной/соседней плиты.
    const std::uint32_t stainCi = giga::stain_paint(
        live, carveCx * giga::kSubDim, carveCy * giga::kSubDim,
        carveCz * giga::kSubDim, giga::kStainBlood);
    if (stainCi == UINT32_MAX) {
        // Если угол клетки был вырезан, красим соседний гарантированный бетон.
        live.grid().fill_cell(21, 22, 10, giga::kMatConcrete);
        CHECK(giga::stain_paint(live, 21 * giga::kSubDim, 22 * giga::kSubDim,
                                10 * giga::kSubDim, giga::kStainBlood) !=
              UINT32_MAX);
    }
    const auto* liveStains =
        live.subfields().find<giga::StainRGB>(giga::kStainFieldName);
    CHECK(liveStains != nullptr && liveStains->pages_in_use() >= 1u);

    giga::settle_uniform_pages(live);

    std::vector<std::uint8_t> deltaFile;
    floor_file_write(live, rtFloor, deltaFile, nullptr, &rtKey);
    std::fprintf(stderr, "[delta] mutated Residential floor %d: %zu B\n",
                 rtFloor, deltaFile.size());
    CHECK(deltaFile.size() <= 100u * 1024u);

    const std::vector<giga::CellType> typesExpected = live.grid().types();
    const std::vector<giga::SubMask> masksExpected = live.grid().masks();

    // Восстанавливаем в предварительно загрязнённый World (включая чужие пятна!).
    giga::World twin;
    generate_floor(twin, 6, floor_spec(FloorKind::Khrushi), 99u);
    twin.grid().fill_cell(5, 5, 5, giga::kMatConcrete);
    CHECK(giga::stain_paint(twin, 5 * giga::kSubDim, 5 * giga::kSubDim,
                            5 * giga::kSubDim, giga::kStainUrine) !=
          UINT32_MAX);

    std::int32_t floorOut = 0;
    SaveError err = SaveError::Count;
    CHECK(floor_file_read(deltaFile.data(), deltaFile.size(), twin, &floorOut,
                          &err, &rtKey, nullptr));
    CHECK(err == SaveError::None);
    CHECK(floorOut == rtFloor);

    // Побитовое совпадение всего MacroGrid.
    CHECK(std::memcmp(typesExpected.data(), twin.grid().types().data(),
                      typesExpected.size() * sizeof(giga::CellType)) == 0);
    CHECK(std::memcmp(masksExpected.data(), twin.grid().masks().data(),
                      masksExpected.size() * sizeof(giga::SubMask)) == 0);

    // Побитовое совпадение всех эффективных материалов SubField<CellType>.
    const auto* matsA =
        live.subfields().find<giga::CellType>(giga::kSubMaterialName);
    const auto* matsB =
        twin.subfields().find<giga::CellType>(giga::kSubMaterialName);
    std::size_t matMismatches = 0;
    for (std::size_t ci = 0; ci < giga::kMacroCells; ++ci) {
        const giga::CellType* pgA = matsA ? matsA->page(ci) : nullptr;
        const giga::CellType* pgB = matsB ? matsB->page(ci) : nullptr;
        if (!pgA && !pgB) continue;
        if (pgA && pgB) {
            if (std::memcmp(pgA, pgB,
                            giga::kSubVoxels * sizeof(giga::CellType)) != 0)
                ++matMismatches;
            continue;
        }
        const giga::CellType baseT = typesExpected[ci];
        const giga::SubMask& baseM = masksExpected[ci];
        const bool uniformMed =
            baseM.empty() && giga::material_is_medium(baseT);
        for (int b = 0; b < giga::kSubVoxels; ++b) {
            const giga::CellType fallback =
                (uniformMed || baseM.test(b)) ? baseT : giga::kCellAir;
            const giga::CellType va = pgA ? pgA[b] : fallback;
            const giga::CellType vb = pgB ? pgB[b] : fallback;
            if (va != vb) {
                ++matMismatches;
                break;
            }
        }
    }
    CHECK(matMismatches == 0u);

    // Точечные проверки карва, покраски, среды и unlaid-рыхлого.
    {
        const giga::CarvedVoxel& hole = res.destroyed.front();
        const int hx = static_cast<int>(hole.cell & 127u);
        const int hy = static_cast<int>((hole.cell >> 7) & 127u);
        const int hz = static_cast<int>((hole.cell >> 14) & 127u);
        const int hsx = hole.bit & 7, hsy = (hole.bit >> 3) & 7,
                  hsz = (hole.bit >> 6) & 7;
        CHECK(giga::sub_material_at(twin, hx, hy, hz, hsx, hsy, hsz) ==
              giga::sub_material_at(live, hx, hy, hz, hsx, hsy, hsz));
    }
    CHECK(giga::sub_material_at(twin, 22, 22, 10, 2, 1, 2) ==
          giga::kMatPlaster);
    CHECK(giga::sub_material_at(twin, 23, 22, 10, 3, 0, 0) == giga::kMatWater);
    CHECK(giga::sub_material_at(twin, 61, 61, 61, 4, 4, 4) == giga::kMatWater);
    CHECK(giga::sub_material_at(twin, 62, 61, 61, 7, 7, 7) == giga::kMatRubble);

    // Пятна (stain) пережили дельта-раундтрип, а мусорное пятно `twin` стёрлось.
    const auto* twinStains =
        twin.subfields().find<giga::StainRGB>(giga::kStainFieldName);
    CHECK(twinStains != nullptr);
    std::size_t stainMismatches = 0;
    for (std::size_t ci = 0; ci < giga::kMacroCells; ++ci) {
        const giga::StainRGB* sa = liveStains ? liveStains->page(ci) : nullptr;
        const giga::StainRGB* sb = twinStains ? twinStains->page(ci) : nullptr;
        const bool emptyA =
            !sa || (giga::SubField<giga::StainRGB>::is_page_uniform(sa) &&
                    sa[0] == giga::StainRGB{});
        const bool emptyB =
            !sb || (giga::SubField<giga::StainRGB>::is_page_uniform(sb) &&
                    sb[0] == giga::StainRGB{});
        if (emptyA && emptyB) continue;
        if (emptyA != emptyB ||
            std::memcmp(sa, sb, giga::kSubVoxels * sizeof(giga::StainRGB)) != 0)
            ++stainMismatches;
    }
    CHECK(stainMismatches == 0u);

    giga::floor_awaken(twin);
    CHECK(giga::audit_sub_pages(twin).violations() == 0u);
    CHECK(giga::medium_level_at(twin, giga::macro_index(23, 22, 10)) == 6u);
    CHECK(giga::medium_level_at(twin, giga::macro_index(61, 61, 61)) == 512u);

    // Негативные проверки:
    // 1) apply_floor_snapshot на дельте без baseline отказывает и не трогает мир.
    std::vector<std::uint8_t> rawBaseSnap;
    {
        giga::World baseW;
        floor_declare_rules(baseW, rtFloor, floor_spec(rtKind), rtSeed);
        generate_floor(baseW, rtFloor, floor_spec(rtKind), rtSeed);
        snapshot_floor(live, rtFloor, rawBaseSnap, &baseW);
        giga::World guard;
        guard.grid().fill_cell(1, 2, 3, giga::kMatConcrete);
        CHECK(!apply_floor_snapshot(guard, rawBaseSnap.data(),
                                    rawBaseSnap.size(), nullptr, nullptr));
        CHECK(guard.grid().cell(1, 2, 3) == giga::kMatConcrete);
    }
    // 2) Чужая genVersion внутри файла при expect == nullptr даёт ModuleChanged
    //    и не трогает мир.
    {
        std::vector<std::uint8_t> badGen = deltaFile;
        // В blob: kind(1) + seed(4) + genVersion(4) по смещению kFloorHeaderWire + 5
        poke_u32(badGen, kFloorHeaderWire + 5u, rtKey.genVersion + 1u);
        poke_u32(badGen, 12u,
                 crc32_over(badGen.data() + kFloorHeaderWire,
                            badGen.size() - kFloorHeaderWire));
        giga::World guard;
        guard.grid().fill_cell(1, 2, 3, giga::kMatConcrete);
        SaveError berr = SaveError::None;
        CHECK(!floor_file_read(badGen.data(), badGen.size(), guard, nullptr,
                               &berr, nullptr, nullptr));
        CHECK(berr == SaveError::ModuleChanged);
        CHECK(guard.grid().cell(1, 2, 3) == giga::kMatConcrete);
    }
}

} // namespace saveload_test

static void test_saveload_all() {
    saveload_test::awaken_is_the_one_law();
    saveload_test::page_invariant_holds_over_the_whole_volume();
    saveload_test::unlaid_rubble_page_survives_collapse();
    saveload_test::frontier_is_born_with_the_floor();
    saveload_test::mask_law_audit_counts_each_class();
    saveload_test::leaving_a_floor_steals_the_pool();
    saveload_test::possession_refuses_remains_and_stale_slots();
    saveload_test::wire_layout();
    saveload_test::round_trip();
    saveload_test::macro_world_round_trips();
    saveload_test::floor_file_round_trips();
    saveload_test::floor_delta_persistence_gates();
    saveload_test::weak_check_vs_strong_check();
    saveload_test::rejects_the_rest();
    saveload_test::floor_records_survive_a_restart();
    saveload_test::corpse_keeps_its_height_across_a_revisit();
    saveload_test::ledger_is_pinned();
    saveload_test::cell_conventions();
    saveload_test::arrival_cell_is_often_a_wall();
    saveload_test::solid_cell_resolves_to_a_standable_neighbour();
    saveload_test::fully_solid_neighbourhood_fails_loudly();
    saveload_test::a_body_in_solid_never_moves_again();
    saveload_test::placement_writes_the_body_or_nothing();
    saveload_test::support_gap_follows_the_gravity_frame();
    saveload_test::snapshot_restores_the_row_not_the_body();
    saveload_test::travel_drives_the_existing_elevator();
    saveload_test::candidate_slot_recycled();
}
