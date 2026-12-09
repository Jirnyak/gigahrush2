#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "core/tick.h"
#include "game/action_table.h"
#include "game/body_pose.h"
#include "game/container.h"
#include "game/container_kind.h"
#include "game/embody.h"
#include "game/floor_gen.h"
#include "game/floor_spec.h"
#include "game/floor_stream.h"
#include "game/item_need.h"
#include "game/light_bake.h"
#include "game/light_vis_bake.h"
#include "game/macro_sim.h"
#include "game/npc_pool.h"
#include "game/prop_system.h"
#include "game/rebake.h"
#include "game/run_cycle.h"
#include "game/save.h"
#include "game/craft.h"
#include "game/rpg.h"
#include "game/combat.h"
#include "game/verb_table.h"
#include "sim/physics.h"
#include "world/destruct.h"
#include "world/floor_awaken.h"
#include "world/materials.h"
#include "world/level_stack.h"
#include "world/medium.h"
#include "world/stain.h"
#include "world/world.h"

namespace saveload_test {

void poke_u16(std::vector<std::uint8_t>& buf, std::size_t at, std::uint16_t v) {
    buf[at + 0] = static_cast<std::uint8_t>(v & 0xFFu);
    buf[at + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
}

void poke_u32(std::vector<std::uint8_t>& buf, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i)
        buf[at + static_cast<std::size_t>(i)] =
            static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFu);
}

std::uint32_t crc32_over(const std::uint8_t* p, std::size_t n) {
    std::uint32_t c = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) {
        c ^= static_cast<std::uint32_t>(p[i]);
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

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
constexpr std::size_t kOffRowFp = 52;

SaveState busy_run() {
    SaveState st;

    st.simTick = 5'000'000'123ull;            // past u32, on purpose
    st.ledger.deepestFloor = -50;             // THE reason the field is signed
    st.ledger.deepestBand = economy_band(-50);

    // Eight distinct floats, none of them a round number, so a swapped pair of fields
    // shows up as a mismatch rather than as two equal values.
    Needs& n = st.player.clock;
    n.food = 63.25f;
    n.water = 41.5f;
    n.sleep = 7.125f;
    n.pee = 12.75f;
    n.poo = 33.375f;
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

    craft_init(st.craft);
    st.craft.mat[0] = 111u;
    st.craft.mat[3] = 222u;
    st.craft.mat[7] = 333u;
    for (const ItemId id : item_rows()) {
        if (craft_learn(st.craft, id)) break;
    }

    // Version 8 / SAVMAG: non-default chamber + kills so a dropped combat
    // section cannot hide behind zero defaults.
    st.hasRanged = 1;
    st.ranged.hand[0].weapon = item_of_row(1); // any non-zero ItemId; table drift is separate
    st.ranged.hand[1].weapon = item_of_row(2);
    st.acting.slot[0] = ActWindow{5'000'000'089ull, 57u, 0u, kActReload, 0u, item_of_row(11u)};
    st.acting.slot[1] = ActWindow{5'000'000'118ull, 9u, 0u, kActShoot, 0u, item_of_row(22u)};
    st.acting.slot[2] = ActWindow{5'000'000'091ull, 43u, 7u, kActSwing, 1u, item_of_row(33u)};
    st.ranged.shots = 42u;
    st.ranged.hits = 11u;
    st.kills = 99u;

    for (std::size_t i = 0; i < kEffectCount; ++i)
        st.effects.until[i] = 5'000'000'200ull + i * 7u;

    // (v20: секции контейнеров/трупов/обломков живут в floor_<N>.sav v3 —
    // их round-trip гоняет suite_persist на настоящих сущностях.)

    st.factions.add_mutual(0, 4, +30);

    st.samosbor.phaseMs = 4123u;
    st.samosbor.phaseTotalMs = 15000u;
    st.samosbor.activeMs = 9876u;
    st.samosbor.count = 3u;
    st.samosbor.phase = 2u;    // Active
    st.samosbor.variant = 5u;
    st.samosbor.sealed = true;

    st.facts.push_back(Fact{100u, 7u, kFactNone, 11u, 12u, -50, 1234u,
                            kVerbKill, {}});
    st.facts.push_back(Fact{100u, 8u, kFactNone, 13u, kInvalidNpc, 3, 1u,
                            kVerbRob, {}});
    st.facts.push_back(Fact{9999u, 9u, kFactNone, 14u, 15u, 0, 65534u,
                            kVerbHeal, {}});

    st.fastTravel.unlock(0);
    st.fastTravel.unlock(-1);
    st.fastTravel.unlock(7);
    st.fastTravel.unlock(-50);
    st.fastTravel.unlock(kMinFloor);
    st.fastTravel.unlock(kMaxFloor);
    return st;
}

void same_run(const SaveState& a, const SaveState& b) {
    CHECK(a.simTick == b.simTick);
    CHECK(a.ledger.deepestFloor == b.ledger.deepestFloor);
    CHECK(a.ledger.deepestBand == b.ledger.deepestBand);

    // Padding-free structs, so a raw byte compare is exact rather than optimistic.
    static_assert(sizeof(Needs) == 6 * 4 + 1 + 3, "Needs has no implicit padding");
    static_assert(sizeof(Inventory) == 64 * 8,
                  "Inventory: 8 B cells, u32 ItemId; the pad byte is\n"
                  "explicit ([inventory.h]), so a raw compare is still exact");
    CHECK(std::memcmp(&a.player.clock, &b.player.clock, sizeof(Needs)) == 0);
    CHECK(std::memcmp(&a.player.inv, &b.player.inv, sizeof(Inventory)) == 0);
    CHECK(a.player.hp == b.player.hp);
    CHECK(a.player.maxHp == b.player.maxHp);
    CHECK(a.player.floorNumber == b.player.floorNumber);
    CHECK(a.player.cx == b.player.cx);
    CHECK(a.player.cy == b.player.cy);
    CHECK(a.player.cz == b.player.cz);

    // Version 7: craft bank (лист — строкой пула с v31).
    int badCraftKnown = 0;
    for (std::size_t w = 0; w < kCraftKnownWords; ++w)
        CHECK_LOOP(badCraftKnown, a.craft.known[w] == b.craft.known[w]);
    CHECK(badCraftKnown == 0);
    for (std::size_t i = 0; i < kCraftMaterials; ++i)
        CHECK(a.craft.mat[i] == b.craft.mat[i]);

    // Version 8 / SAVMAG: chambered firearm + kill tally.
    CHECK(a.hasRanged == b.hasRanged);
    for (int h = 0; h < 2; ++h) {
        CHECK(a.ranged.hand[h].weapon == b.ranged.hand[h].weapon);
    }
    for (std::size_t i = 0; i < kActSlotCount; ++i) {
        CHECK(a.acting.slot[i].startTick == b.acting.slot[i].startTick);
        CHECK(a.acting.slot[i].durTicks == b.acting.slot[i].durTicks);
        CHECK(a.acting.slot[i].applyTicks == b.acting.slot[i].applyTicks);
        CHECK(a.acting.slot[i].action == b.acting.slot[i].action);
        CHECK(a.acting.slot[i].applied == b.acting.slot[i].applied);
        CHECK(a.acting.slot[i].item == b.acting.slot[i].item);
    }
    CHECK(a.ranged.shots == b.ranged.shots);
    CHECK(a.ranged.hits == b.ranged.hits);
    CHECK(a.kills == b.kills);

    int badEffects = 0;
    for (std::size_t i = 0; i < kEffectCount; ++i)
        CHECK_LOOP(badEffects, a.effects.until[i] == b.effects.until[i]);
    CHECK(badEffects == 0);

    // (v20: секций контейнеров/трупов/обломков в run.sav нет — floor-файл.)

    // Version 6: the macro-world sections. The blobs travel verbatim; the matrix
    // is 36 POD bytes and must carry its runtime drift, not reset to base.
    CHECK(a.poolBlob == b.poolBlob);
    CHECK(a.macroBlob == b.macroBlob);
    CHECK(std::memcmp(a.factions.v, b.factions.v, sizeof(a.factions.v)) == 0);

    CHECK(a.samosbor.phaseMs == b.samosbor.phaseMs);
    CHECK(a.samosbor.phaseTotalMs == b.samosbor.phaseTotalMs);
    CHECK(a.samosbor.activeMs == b.samosbor.activeMs);
    CHECK(a.samosbor.count == b.samosbor.count);
    CHECK(a.samosbor.phase == b.samosbor.phase);
    CHECK(a.samosbor.variant == b.samosbor.variant);
    CHECK(a.samosbor.sealed == b.samosbor.sealed);
    CHECK(a.fastTravel.unlocked_count() == b.fastTravel.unlocked_count());
    for (int f = kMinFloor; f <= kMaxFloor; ++f)
        if (a.fastTravel.unlocked(f) != b.fastTravel.unlocked(f)) {
            CHECK(a.fastTravel.unlocked(f) == b.fastTravel.unlocked(f));
            break;   // one report, not 255
        }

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
    std::vector<std::uint8_t> bytes;
    SaveState empty;
    save_write(empty, bytes);
    CHECK(bytes.size() == save_bytes_for());

    const SaveState st = busy_run();
    save_write(st, bytes);
    CHECK(bytes.size() == save_bytes_for(0, 0, st.facts.size()));

    // The magic is readable in a hex dump: 'G' 'H' '2' 'S'.
    CHECK(bytes[0] == 'G');
    CHECK(bytes[1] == 'H');
    CHECK(bytes[2] == '2');
    CHECK(bytes[3] == 'S');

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
    CHECK(h.factCount == static_cast<std::uint32_t>(st.facts.size()));
    CHECK(h.payloadBytes ==
          kSaveFixedWire + kFactionWire + st.facts.size() * kFactWire +
              item_dict_wire_bytes());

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

    static_assert(static_cast<int>(static_cast<std::uint16_t>(-50)) == 65486);
    CHECK(dst.player.floorNumber == -50);
    CHECK(dst.ledger.deepestFloor == -50);
    // (v20: записи сущностей — floor-файл; их знаковые этажи и содержимое
    // бит-в-бит гоняет suite_persist.)
}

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
        for (std::size_t w = 0; w < kPerkWords; ++w)
            pool.rpg(id).perks[w] = 0x01000001u * static_cast<std::uint32_t>(w + 1) + i;
        pool.account(id) = 70000 * static_cast<std::int32_t>(i) - 3;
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
        int badPoolPerks = 0;
        for (std::size_t w = 0; w < kPerkWords; ++w)
            CHECK_LOOP(badPoolPerks, back.rpg(id).perks[w] == pool.rpg(id).perks[w]);
        CHECK(badPoolPerks == 0);
        CHECK(back.height_mm(id) == pool.height_mm(id));
        CHECK(back.generation(id) == pool.generation(id));
        CHECK(back.account(id) == pool.account(id));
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

void floor_file_round_trips() {
    auto genesis = [](giga::World& w) {
        for (int x = 8; x < 32; ++x)
            for (int y = 8; y < 32; ++y)
                for (int z = 4; z < 6; ++z)
                    w.grid().fill_cell(x, y, z, giga::kMatConcrete);
        // A painted coat so the sub-material pages have something to prove.
        for (int sz = 0; sz < 8; ++sz)
            for (int sy = 0; sy < 8; ++sy)
                giga::set_sub_material(w, 10, 10, 5, 0, sy, sz,
                                       giga::kMatPlaster);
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
    giga::floor_awaken(twin);
    // Страничная лужа, однородная клетка, сухая клетка.
    CHECK(giga::medium_level_at(twin, giga::macro_index(11, 10, 5)) == 4u);
    CHECK(giga::medium_level_at(twin, giga::macro_index(60, 60, 5)) == 512u);
    CHECK(giga::medium_level_at(twin, giga::macro_index(10, 10, 5)) == 0u);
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
    std::vector<const char*> names(kItemIdStrs.begin(), kItemIdStrs.end());
    CHECK(names.size() == kItemCount);
    CHECK(fnv_names(names.data(), names.size()) == item_table_fingerprint());

    std::vector<const char*> mobs(kMobTokens.begin(), kMobTokens.end());
    CHECK(fnv_names(mobs.data(), mobs.size()) == mob_table_fingerprint());

    std::vector<const char*> rowNames;
    for (std::size_t i = 0; i < kEffectCount; ++i) rowNames.push_back(kEffectIds[i]);
    for (std::size_t i = 0; i < kPerkCount; ++i) rowNames.push_back(kPerkIds[i]);
    for (std::size_t i = 0; i < kQuestCount; ++i) rowNames.push_back(kQuestIds[i]);
    for (std::size_t i = 0; i < kCraftMaterials; ++i) rowNames.push_back(kCraftAxisIds[i]);
    for (std::size_t i = 0; i < kActionCount; ++i) rowNames.push_back(kActionIds[i]);
    for (std::size_t i = 0; i < kVerbCount; ++i) rowNames.push_back(kVerbIds[i]);
    const std::uint32_t rowFp = row_table_fingerprint();
    CHECK(fnv_names(rowNames.data(), rowNames.size()) == rowFp);
    std::vector<const char*> rowVerbShifted = rowNames;
    rowVerbShifted.back() = "renamed_verb";
    CHECK(fnv_names(rowVerbShifted.data(), rowVerbShifted.size()) != rowFp);

    const std::uint32_t real = item_table_fingerprint();
    // Two rows that actually differ, or the "swap" below would be a no-op and the test
    // would fail for a reason that has nothing to do with the format.
    CHECK(std::strcmp(kItemIdStrs[10], kItemIdStrs[11]) != 0);
    const char* held = names[10];
    names[10] = names[11];
    names[11] = held;
    const std::uint32_t reordered = fnv_names(names.data(), names.size());
    CHECK(names.size() == kItemCount);   // <-- the weak check is still satisfied
    CHECK(reordered != real);            // <-- the strong check is not

    // A rename at constant count and constant order: the other case a row count misses.
    std::vector<const char*> renamed(kItemIdStrs.begin(), kItemIdStrs.end());
    renamed[300] = "not the item that used to be here";
    CHECK(renamed.size() == kItemCount);
    CHECK(fnv_names(renamed.data(), renamed.size()) != real);

    // Now prove the format acts on it. A save written before the reorder, loaded after,
    // must be REFUSED — not read with every item id above row 10 silently shifted.
    const SaveState src = busy_run();
    std::vector<std::uint8_t> bytes;
    save_write(src, bytes);

    SaveState untouched;
    untouched.ledger.deepestFloor = 4242;   // a sentinel: a refused load must not write here

    poke_u32(bytes, kOffItemFp, reordered);
    SaveError err = SaveError::None;
    CHECK(!save_read(bytes.data(), bytes.size(), untouched, &err));
    CHECK(err == SaveError::ItemTableChanged);
    CHECK(untouched.ledger.deepestFloor == 4242);   // and it did not

    save_write(src, bytes);
    poke_u32(bytes, kOffMobFp, mob_table_fingerprint() ^ 0x5A5A5A5Au);
    CHECK(!save_read(bytes.data(), bytes.size(), untouched, &err));
    CHECK(err == SaveError::MobTableChanged);

    save_write(src, bytes);
    poke_u32(bytes, kOffRowFp, rowFp ^ 0xA5A5A5A5u);
    CHECK(!save_read(bytes.data(), bytes.size(), untouched, &err));
    CHECK(err == SaveError::RowTableChanged);
    CHECK(untouched.ledger.deepestFloor == 4242);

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

    std::vector<std::uint8_t> grown = good;
    poke_u16(grown, kOffLedgerBytes, static_cast<std::uint16_t>(sizeof(RunLedger) + 8));
    refused(grown, SaveError::LayoutMismatch);

    // The header contradicts its own payload length.
    std::vector<std::uint8_t> lying = good;
    poke_u32(lying, kOffPayloadBytes, static_cast<std::uint32_t>(kSaveFixedWire));
    refused(lying, SaveError::SizeMismatch);

    std::vector<std::uint8_t> absurd = good;
    poke_u32(absurd, kOffOpenedCount, 0xFFFFFFFFu);
    refused(absurd, SaveError::SizeMismatch);

    std::vector<std::uint8_t> trailing = good;
    trailing.push_back(0xAAu);
    refused(trailing, SaveError::SizeMismatch);

    // One flipped payload byte. The checksum covers the payload only, which is why every
    // header case above reports its own reason instead of collapsing to "corrupt".
    std::vector<std::uint8_t> bitrot = good;
    bitrot[kSaveHeaderWire + 3] =
        static_cast<std::uint8_t>(bitrot[kSaveHeaderWire + 3] ^ 0x01u);
    refused(bitrot, SaveError::BadChecksum);

    std::vector<std::uint8_t> forged = good;
    // deepestFloor's least-significant byte: the first field after the clock.
    forged[kSaveHeaderWire + kClockWire] =
        static_cast<std::uint8_t>(forged[kSaveHeaderWire + kClockWire] ^ 0x01u);
    SaveState tampered;
    CHECK(!save_read(forged.data(), forged.size(), tampered, &err));
    CHECK(err == SaveError::BadChecksum);
    poke_u32(forged, kOffPayloadCrc,
             crc32_over(forged.data() + kSaveHeaderWire, forged.size() - kSaveHeaderWire));
    CHECK(save_read(forged.data(), forged.size(), tampered, &err));
    CHECK(err == SaveError::None);
    CHECK(tampered.ledger.deepestFloor == (src.ledger.deepestFloor ^ 0x01));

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
            c.inv.slots[0].item = item_of_row(40);            // a worn bandage stack, deposited
            c.inv.slots[0].count = 3;
            c.inv.slots[0].charge = 77;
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
        cb.inv.slots[0] = ItemSlot{item_of_row(40), 2, 200};
        cb.inv.slots[1] = ItemSlot{money_unit(), 650};
        reg.emplace<Container>(ce, cb);
    }

    // Сбор + floor-файл v3 — то, что реальный выход с этажа и зовёт (v20).
    game::FloorEntityState ents;
    const std::size_t gathered =
        gather_floor_entities(reg, layer, floorZ, ents);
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
                x.charge != y.charge)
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
        if (c.inv.slots[0].item == item_of_row(40) && c.inv.slots[0].count == 3 && c.inv.slots[0].charge == 77) ++deposits;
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
            CHECK(ci.slots[0].item == item_of_row(40) && ci.slots[0].count == 2 &&
                  ci.slots[0].charge == 200);
            CHECK(ci.slots[1].item == money_unit() && ci.slots[1].count == 650);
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
    static_assert(sizeof(RunLedger) == 4 + 1 + 3);
    static_assert(alignof(RunLedger) == 4);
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

const vec3 kBodyHalf{0.4f, 0.4f, body_half_height(static_cast<std::uint16_t>(1750))};

constexpr std::uint8_t kStandZ = 3;
// One above the standing cell: room air with air underneath — legitimate mid-air.
constexpr std::uint8_t kMidAirZ = 4;

// A Residential floor, the densest wall lattice in the table (stride 8).
void gen_residential(World& w, int floorZ) {
    generate_floor(w, floorZ, floor_spec(FloorKind::Padic), 1337u);
}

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
    static_assert(kArrivalCoord == kStandZ);
}

void solid_cell_resolves_to_a_standable_neighbour() {
    World w;
    gen_residential(w, -26);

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

    const PlacedCell air =
        find_standable_cell(w, kBodyHalf, static_cast<std::uint8_t>(roomX),
                            static_cast<std::uint8_t>(roomY), kMidAirZ);
    CHECK(air.ok);
    CHECK(!air.moved);
    CHECK(!air.supported);            // reported, not corrected
    CHECK(air.cz == kMidAirZ);
}

void fully_solid_neighbourhood_fails_loudly() {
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
    CHECK(fail.cx == static_cast<std::uint8_t>(cx));
    CHECK(fail.cy == static_cast<std::uint8_t>(cy));
    CHECK(fail.cz == static_cast<std::uint8_t>(cz));
    CHECK(aabb_overlaps_solid(
        w, macro_cell_centre(fail.cx, fail.cy, fail.cz), kBodyHalf));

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

void a_body_straddling_a_wall_slides_out() {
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
    CHECK(aabb_overlaps_solid(stack.layer(layer), before, kBodyHalf));
    for (int i = 0; i < kSimHz; ++i) physics_step(reg, stack, kSimDt);   // one second
    const vec3 after = reg.get<Transform>(e).pos;
    CHECK(!aabb_overlaps_solid(stack.layer(layer), after, kBodyHalf));
    CHECK(std::hypot(after.x - before.x, after.y - before.y) <=
          2.0f * kBodyHalf.x + kContactSkin);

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

void candidate_slot_recycled() {
    const std::uint32_t pop = floor_spec(FloorKind::Padic).population;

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
        CHECK(r.player != entt::null && ecs.get<NpcRef>(r.player).id == anchor);

        CHECK(pool.handle(kInvalidNpc) != kInvalidHandle);
        CHECK(npc_handle_id(pool.handle(kInvalidNpc)) == kNpcPoolSize - 1u);
        CHECK(npc_handle_id(pool.handle(kInvalidNpc)) < pool.capacity()); // legal subscript
        CHECK(!pool.handle_valid(pool.handle(kInvalidNpc)));
        CHECK(kNpcPoolSize - 1u >= pool.count());   // why it is stale HERE and not there
    }

    { // ---- 2. the designate's slot is RECYCLED into a newborn --------------------
        Registry ecs;
        NpcPool pool;
        pool.init();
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
        const bool havePlayer = playerId != kInvalidNpc;
        CHECK(havePlayer && pool.is_player(playerId));
        CHECK(havePlayer && pool.embodied(playerId));
        CHECK(!pool.embodied(anchor));   // the corpse is embodied by nobody's mistake
    }

    { // ---- 4. a LIVE designate who moved OFF this floor -> nobody, as before -----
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

static void page_invariant_holds_over_the_whole_volume() {
    giga::World w;
    giga::MacroGrid& g = w.grid();

    // Страница-призрак: чистый воздух, содержимое не менялось ни разу.
    const std::size_t ghostCi = giga::macro_index(20, 20, 20);
    CHECK(giga::materialize_sub_page(w, ghostCi) != nullptr);

    const giga::PageAuditStats ghost = giga::audit_sub_pages(w);
    CHECK(ghost.paged_cells >= 1);
    CHECK(ghost.uniform_paged >= 1);
    CHECK(ghost.violations() >= 1);
    // И видит его КАК однородную страницу, а не как потерянный слот: слот
    // честно числится за клеткой.
    CHECK(ghost.orphan_slots == 0);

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

    CHECK(after.paged_cells >= 2);
    CHECK(after.pages_in_use == after.paged_cells);
    CHECK(after.page_slots == after.pages_in_use);

    const std::size_t inUse = after.pages_in_use;
    CHECK(giga::materialize_sub_page(w, giga::macro_index(21, 20, 20)) != nullptr);
    const giga::PageAuditStats reused = giga::audit_sub_pages(w);
    CHECK(reused.pages_in_use == inUse + 1);
    CHECK(reused.orphan_slots == 0);

    const std::size_t settledOut = giga::settle_uniform_pages(w);
    CHECK(settledOut >= 1);
    const giga::PageAuditStats outAudit = giga::audit_sub_pages(w);
    CHECK(outAudit.uniform_paged == 0);
    CHECK(outAudit.orphan_slots == 0);
    CHECK(outAudit.paged_cells >= 2);
    CHECK(outAudit.pages_in_use == inUse); // призрак сложен, материя цела
}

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

    CHECK(giga::audit_sub_pages(w).uniform_paged > 0);
    CHECK(giga::settle_uniform_pages(w) >= born.pages - 1);
    CHECK(giga::audit_sub_pages(w).uniform_paged == 0);
    CHECK(giga::sub_material_at(w, 40, 40, 40, 0, 0, 0) == giga::kMatWater);
    CHECK(giga::sub_material_at(w, 90, 90, 90, 3, 3, 3) == giga::kMatRubble);
}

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

    giga::World tmp;
    tmp.subfields().get_or_create<giga::CellType>(giga::kSubMaterialName) =
        std::move(*stolen);
    CHECK(giga::sub_material_at(tmp, 10, 10, 5, 0, 3, 0) == giga::kMatPlaster);
    CHECK(!stolen->paged(coat));
    CHECK(!stolen->paged(giga::kMacroCells - 1));
    CHECK(stolen->pages_in_use() == 0);

    CHECK(mats.bytes() - table >= onePage); // страница из (3) ещё жива
    mats.clear();
    CHECK(mats.bytes() >= table);
    CHECK(mats.bytes() - table < onePage); // <- упадёт без shrink_to_fit
}

static void corpse_keeps_its_height_across_a_revisit() {
    LevelStack deathStack;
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
                            5 * giga::kSubDim, giga::stain_of(giga::kMatUrine, 140)) !=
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

void hardening_rejects_and_fallbacks() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const ItemId badItem = static_cast<ItemId>(kItemCount + 5u);

    {
        SaveState dirty = busy_run();
        dirty.player.clock.food = nan;
        dirty.player.inv.slots[1] = ItemSlot{badItem, 2u, 100u};
        dirty.player.eq.handL = 1u;
        dirty.player.eq.armor = 200u;
        dirty.player.eq.off = 0xFFu;
        dirty.player.cx = 200u;
        dirty.ranged.hand[0] = GunHand{badItem};
        dirty.acting.slot[0] = ActWindow{
            dirty.simTick, 10u, 0u, static_cast<ActionId>(kActionCount + 2u), 0u,
            item_of_row(1u)};
        dirty.acting.slot[1] = ActWindow{
            dirty.simTick, 10u, 0u, kActReload, 0u, badItem};
        dirty.samosbor.phase = static_cast<std::uint8_t>(SamosborPhase::Count) + 1u;
        dirty.samosbor.phaseMs = 999u;
        dirty.samosbor.phaseTotalMs = 1000u;
        dirty.samosbor.sealed = true;
        dirty.samosbor.variant = static_cast<std::uint8_t>(kSamosborVariantCount + 3u);
        dirty.effects.until[0] = dirty.simTick + 50u;

        std::vector<std::uint8_t> raw;
        save_write(dirty, raw);

        SaveState cleaned;
        SaveError err = SaveError::Count;
        CHECK(save_read(raw.data(), raw.size(), cleaned, &err));
        CHECK(err == SaveError::None);
        CHECK(std::isfinite(cleaned.player.clock.food));
        CHECK(cleaned.player.clock.food == 0.0f);
        CHECK(cleaned.player.inv.slots[1].item == kInvalidItem);
        CHECK(cleaned.player.inv.slots[1].count == 0u);
        CHECK(cleaned.player.eq.handL == kEquipNone);
        CHECK(cleaned.player.eq.armor == kEquipNone);
        CHECK(cleaned.player.eq.off == 0x3u);
        CHECK(cleaned.player.cx < giga::kMacroDim);
        CHECK(cleaned.ranged.hand[0].weapon == kInvalidItem);
        CHECK(cleaned.acting.slot[0].durTicks == 0u);
        CHECK(cleaned.acting.slot[0].action == 0u);
        CHECK(cleaned.acting.slot[1].durTicks == 10u);
        CHECK(cleaned.acting.slot[1].action == kActReload);
        CHECK(cleaned.acting.slot[1].item == kInvalidItem);
        CHECK(cleaned.samosbor.phase == static_cast<std::uint8_t>(SamosborPhase::Idle));
        CHECK(cleaned.samosbor.phaseMs == 0u);
        CHECK(cleaned.samosbor.phaseTotalMs == 0u);
        CHECK(!cleaned.samosbor.sealed);
        CHECK(cleaned.samosbor.variant == 0u);

        Registry reg;
        Entity pe = reg.create();
        CHECK(effects_any(cleaned.effects, cleaned.simTick));
        effect_restore(reg, pe, cleaned.effects, cleaned.simTick);
        CHECK(giga::locked_now<giga::MoveLock>(reg, pe, cleaned.simTick));
        CHECK(!giga::locked_now<giga::MoveLock>(reg, pe, cleaned.effects.until[0]));

        Entity expired = reg.create();
        effect_restore(reg, expired, cleaned.effects, cleaned.effects.until[0] + 10u);
        CHECK(!giga::locked_now<giga::MoveLock>(reg, expired,
                                                cleaned.effects.until[0] + 10u));
    }

    {
        SaveState badFact;
        Fact f{};
        f.kind = static_cast<VerbId>(kVerbCount);
        badFact.facts.push_back(f);
        std::vector<std::uint8_t> raw;
        save_write(badFact, raw);
        SaveState sink;
        sink.player.hp = 88;
        SaveError ferr = SaveError::None;
        CHECK(!save_read(raw.data(), raw.size(), sink, &ferr));
        CHECK(ferr == SaveError::SizeMismatch);
        CHECK(sink.player.hp == 88);
    }

    {
        giga::World live;
        live.grid().fill_cell(4, 4, 4, giga::kMatConcrete);
        std::vector<std::uint8_t> flFile;
        floor_file_write(live, -5, flFile);

        giga::World guard;
        guard.grid().fill_cell(1, 1, 1, giga::kMatConcrete);
        SaveError rerr = SaveError::None;

        std::vector<std::uint8_t> badKind = flFile;
        badKind[kFloorHeaderWire] = static_cast<std::uint8_t>(FloorKind::Count) + 1u;
        poke_u32(badKind, 12u,
                 crc32_over(badKind.data() + kFloorHeaderWire,
                            badKind.size() - kFloorHeaderWire));
        CHECK(!floor_file_read(badKind.data(), badKind.size(), guard, nullptr,
                               &rerr));
        CHECK(rerr == SaveError::ModuleChanged);
        CHECK(guard.grid().cell(1, 1, 1) == giga::kMatConcrete);

        std::vector<std::uint8_t> hugeProps = flFile;
        poke_u32(hugeProps, kFloorHeaderWire + 9u, kMaxFloorRecords);
        poke_u32(hugeProps, 12u,
                 crc32_over(hugeProps.data() + kFloorHeaderWire,
                            hugeProps.size() - kFloorHeaderWire));
        rerr = SaveError::None;
        CHECK(!floor_file_read(hugeProps.data(), hugeProps.size(), guard, nullptr,
                               &rerr));
        CHECK(rerr == SaveError::SizeMismatch);

        const std::size_t geoStart = kFloorHeaderWire + 9u + 20u;
        CHECK(flFile[geoStart + 4u] == 0u);
        std::vector<std::uint8_t> badMat = flFile;
        poke_u16(badMat, geoStart + 9u,
                 static_cast<std::uint16_t>(giga::kMatCount + 3u));
        poke_u32(badMat, 12u,
                 crc32_over(badMat.data() + kFloorHeaderWire,
                            badMat.size() - kFloorHeaderWire));
        rerr = SaveError::None;
        CHECK(!floor_file_read(badMat.data(), badMat.size(), guard, nullptr,
                               &rerr));
        CHECK(rerr == SaveError::SizeMismatch);
        CHECK(guard.grid().cell(1, 1, 1) == giga::kMatConcrete);
    }

    {
        giga::World w;
        w.grid().fill_cell(10, 10, 10, giga::kMatConcrete);
        Registry reg;
        EventBus bus;

        PropRecord recs[3]{};
        recs[0].propId = static_cast<std::uint16_t>(PropId::Terminal);
        recs[0].pos = vec3{nan, 1.0f, 1.0f};
        recs[1].propId = static_cast<std::uint16_t>(kPropCount + 5u);
        recs[1].pos = vec3{5.0f, 5.0f, 5.0f};

        recs[2].propId = static_cast<std::uint16_t>(PropId::SupplyCrate);
        recs[2].pos = vec3{21.0f, 21.0f, 21.0f};
        recs[2].anchor = giga::SubVoxelAnchor{10, 10, 10, 0, 0, 0, 9};
        recs[2].interactId = static_cast<std::uint16_t>(kInteractCount + 5u);
        recs[2].lightId = static_cast<std::uint16_t>(kLightCount + 5u);
        recs[2].needItem = badItem;
        recs[2].flags = kPropRecHasContainer;
        recs[2].box.kind = 200u;
        recs[2].box.inv.slots[0] = ItemSlot{badItem, 1u};
        recs[2].box.inv.slots[1] = ItemSlot{item_of_row(1u), 2u};

        CHECK(spawn_prop_records(reg, w, 0, recs, 3u, bus) == 1u);
        auto pv = reg.view<const PropOf>();
        CHECK(pv.size() == 1u);
        const Entity pe = *pv.begin();
        CHECK(!reg.all_of<StaticPropTag>(pe));
        CHECK(!reg.all_of<NeedItem>(pe));
        CHECK(!reg.all_of<PropLight>(pe));
        CHECK(reg.get<Container>(pe).kind == 0u);
        CHECK(reg.get<Container>(pe).inv.slots[0].item == kInvalidItem);
        CHECK(reg.get<Container>(pe).inv.slots[1].item == item_of_row(1u));

        CorpseRecord crecs[2]{};
        crecs[0].floor = -1;
        crecs[0].pos = vec3{nan, 2.0f, 2.0f};
        crecs[0].half = vec3{0.4f, 0.4f, 0.9f};
        crecs[1].floor = -1;
        crecs[1].pos = vec3{3.0f, 3.0f, 3.0f};
        crecs[1].half = vec3{0.4f, 0.4f, 0.9f};
        crecs[1].mobKind = 200u;
        crecs[1].inv.slots[0] = ItemSlot{badItem, 1u};
        CHECK(spawn_corpse_records(reg, 0, -1, crecs, 2u, giga::GravityFrame{}) == 1u);
        auto cv = reg.view<const Corpse, const Container>();
        CHECK(cv.size_hint() == 1u);
        for (auto ce : cv) {
            CHECK(cv.get<const Corpse>(ce).mobKind == 0xFFu);
            CHECK(cv.get<const Container>(ce).inv.slots[0].item == kInvalidItem);
        }

        PickupRecord precs[3]{};
        precs[0] = PickupRecord{item_of_row(1u), 0u, 255u, vec3{1.0f, 1.0f, 1.0f}};
        precs[1] = PickupRecord{item_of_row(1u), 1u, 255u, vec3{1.0f, nan, 1.0f}};
        precs[2] = PickupRecord{item_of_row(1u), 2u, 255u, vec3{2.0f, 2.0f, 2.0f}};
        CHECK(spawn_pickup_records(reg, 0, precs, 3u) == 1u);

        DebrisRecord drecs[3]{};
        drecs[0].floor = -1;
        drecs[0].massKg = -1.0f;
        drecs[1].floor = -1;
        drecs[1].pos = vec3{1.0f, 1.0f, nan};
        drecs[2].floor = -1;
        drecs[2].pos = vec3{4.0f, 4.0f, 4.0f};
        drecs[2].half = vec3{0.2f, 0.2f, 0.2f};
        drecs[2].massKg = 2.0f;
        drecs[2].restitution = 5.0f;
        drecs[2].friction = -3.0f;
        CHECK(spawn_debris_records(reg, 0, -1, drecs, 3u) == 1u);

        FloorRooms fr;
        fr.records.resize(2u);
        const RoomDelta ds[3] = {{0u, 10, 1u}, {3u, 20, 2u}, {2u, -5, 4u}};
        restore_room_deltas(fr, ds);
        CHECK(fr.records[0].rep == 0);
        CHECK(fr.records[1].rep == -5);
        CHECK(fr.records[1].owner == 4u);
    }
}

void item_table_remap_on_growth_and_reorder() {
    constexpr std::uint32_t kPrefix = 70u;
    const std::uint32_t oldCount =
        kPrefix + static_cast<std::uint32_t>(kItemCount) + 1u;
    std::vector<std::string> oldNames;
    oldNames.reserve(oldCount);
    for (std::uint32_t i = 0; i < kPrefix; ++i)
        oldNames.push_back("legacy_prefix_" + std::to_string(i));
    for (std::size_t i = 0; i < kItemCount; ++i)
        oldNames.emplace_back(kItemIdStrs[i]);
    std::swap(oldNames[kPrefix + 10u], oldNames[kPrefix + 11u]);
    oldNames.emplace_back("legacy_deleted_item");

    std::vector<const char*> oldPtrs;
    oldPtrs.reserve(oldCount);
    for (const std::string& s : oldNames) oldPtrs.push_back(s.c_str());
    const std::uint32_t oldFp = fnv_names(oldPtrs.data(), oldPtrs.size());

    const ItemId curA = item_of_row(1u);
    const ItemId curB = item_of_row(11u);
    const ItemId curC = item_of_row(12u);
    const ItemId curD = item_of_row(static_cast<std::uint32_t>(kItemCount));
    const std::uint32_t oldRowA = kPrefix + 1u;
    const std::uint32_t oldRowB = kPrefix + 12u;
    const std::uint32_t oldRowC = kPrefix + 11u;
    const std::uint32_t oldRowD = kPrefix + static_cast<std::uint32_t>(kItemCount);
    const std::uint32_t oldDeletedRow = oldCount;

    SaveState st;
    st.simTick = 123456ull;
    st.player.inv.slots[0] = ItemSlot{item_of_row(oldRowA), 3u, 42u};
    st.player.inv.slots[1] = ItemSlot{item_of_row(oldRowB), 5u, 77u};
    st.player.inv.slots[2] = ItemSlot{
        static_cast<ItemId>((1u << kItemRowBits) | oldRowC), 1u, 99u};
    st.player.inv.slots[3] = ItemSlot{item_of_row(oldDeletedRow), 2u, 10u};
    st.player.eq.handL = 1u;
    st.player.eq.handR = 3u;
    st.hasRanged = 1u;
    st.ranged.hand[0].weapon = item_of_row(oldRowB);
    st.ranged.hand[1].weapon = item_of_row(oldDeletedRow);
    st.acting.slot[0] = ActWindow{100u, 10u, 0u, kActReload, 0u, item_of_row(oldRowC)};
    st.acting.slot[1] = ActWindow{100u, 10u, 0u, kActReload, 0u, item_of_row(oldDeletedRow)};
    st.instances.push_back(ItemInstance{
        static_cast<std::uint16_t>(oldRowC), 0u,
        ObjectRef{ObjectKind::Room, 0, 0, 1u}});
    st.desires.push_back(Desire{
        50u, 1u, 2u, ObjectRef{ObjectKind::Item, 0, 0, oldRowD}, 4u, 0u, 0u, 10u});
    st.desires.push_back(Desire{
        60u, 1u, 2u, ObjectRef{ObjectKind::Item, 0, 0, oldDeletedRow}, 1u, 0u, 0u, 0u});

    NpcPool p;
    p.init();
    const NpcId n0 = p.spawn();
    const NpcId n1 = p.spawn();
    p.inventory(n0).slots[0] = ItemSlot{item_of_row(oldRowB), 2u, 100u};
    p.inventory(n0).slots[1] = ItemSlot{item_of_row(oldDeletedRow), 1u, 50u};
    p.inventory(n1).slots[2] = ItemSlot{item_of_row(oldRowD), 4u, 200u};
    p.save_rows(st.poolBlob);

    std::vector<std::uint8_t> raw;
    save_write(st, raw);

    const std::size_t craftOff =
        kSaveHeaderWire + kClockWire + kLedgerWire + kPlayerWire;
    const std::size_t dictOff = raw.size() - item_dict_wire_bytes();
    const std::size_t oldKnownWords = (static_cast<std::size_t>(oldCount) + 63u) / 64u;
    std::vector<std::uint64_t> oldKnown(oldKnownWords, 0ull);
    auto set_bit = [&](std::uint32_t row1) {
        const std::size_t b = static_cast<std::size_t>(row1 - 1u);
        oldKnown[b >> 6] |= (1ull << (b & 63u));
    };
    set_bit(oldRowA);
    set_bit(oldRowC);
    set_bit(oldDeletedRow);

    std::vector<std::uint8_t> oldCraft;
    oldCraft.reserve(oldKnownWords * 8u + kCraftMaterials * 4u);
    auto push_u32 = [](std::vector<std::uint8_t>& v, std::uint32_t x) {
        for (int i = 0; i < 4; ++i)
            v.push_back(static_cast<std::uint8_t>((x >> (i * 8)) & 0xFFu));
    };
    for (std::uint64_t w : oldKnown) {
        push_u32(oldCraft, static_cast<std::uint32_t>(w & 0xFFFFFFFFull));
        push_u32(oldCraft, static_cast<std::uint32_t>(w >> 32));
    }
    push_u32(oldCraft, 555u);
    for (std::size_t i = 1; i < kCraftMaterials; ++i) push_u32(oldCraft, 0u);

    std::vector<std::uint8_t> oldDictBytes;
    for (const std::string& s : oldNames) {
        oldDictBytes.push_back(static_cast<std::uint8_t>(s.size()));
        for (char c : s) oldDictBytes.push_back(static_cast<std::uint8_t>(c));
    }

    std::vector<std::uint8_t> migrated;
    migrated.insert(migrated.end(), raw.begin(),
                    raw.begin() + static_cast<std::ptrdiff_t>(craftOff));
    migrated.insert(migrated.end(), oldCraft.begin(), oldCraft.end());
    migrated.insert(
        migrated.end(),
        raw.begin() + static_cast<std::ptrdiff_t>(craftOff + kCraftingWire),
        raw.begin() + static_cast<std::ptrdiff_t>(dictOff));
    migrated.insert(migrated.end(), oldDictBytes.begin(), oldDictBytes.end());

    poke_u32(migrated, kOffItemCount, oldCount);
    poke_u32(migrated, kOffItemFp, oldFp);
    poke_u32(migrated, kOffPayloadBytes,
             static_cast<std::uint32_t>(migrated.size() - kSaveHeaderWire));
    poke_u32(migrated, kOffPayloadCrc,
             crc32_over(migrated.data() + kSaveHeaderWire,
                        migrated.size() - kSaveHeaderWire));

    SaveState loaded;
    SaveError err = SaveError::Count;
    CHECK(save_read(migrated.data(), migrated.size(), loaded, &err));
    CHECK(err == SaveError::None);
    CHECK(loaded.player.inv.slots[0].item == curA &&
          loaded.player.inv.slots[0].count == 3u &&
          loaded.player.inv.slots[0].charge == 42u);
    CHECK(loaded.player.inv.slots[1].item == curB &&
          loaded.player.inv.slots[1].count == 5u &&
          loaded.player.inv.slots[1].charge == 77u);
    CHECK(item_row(loaded.player.inv.slots[2].item) == item_row(curC) &&
          item_inst(loaded.player.inv.slots[2].item) == 1u);
    CHECK(loaded.player.inv.slots[3].item == kInvalidItem &&
          loaded.player.inv.slots[3].count == 0u);
    CHECK(loaded.player.eq.handL == 1u);
    CHECK(loaded.player.eq.handR == kEquipNone);
    CHECK(craft_known(loaded.craft, curA));
    CHECK(craft_known(loaded.craft, curC));
    CHECK(!craft_known(loaded.craft, curB));
    CHECK(loaded.craft.mat[0] == 555u);
    CHECK(loaded.ranged.hand[0].weapon == curB);
    CHECK(loaded.ranged.hand[1].weapon == kInvalidItem);
    CHECK(loaded.acting.slot[0].item == curC);
    CHECK(loaded.acting.slot[1].item == kInvalidItem);
    CHECK(loaded.instances.size() == 1u &&
          loaded.instances[0].row == item_row(curC));
    CHECK(loaded.desires.size() == 1u &&
          loaded.desires[0].target.id == item_row(curD));

    NpcPool backPool;
    backPool.init();
    CHECK(backPool.load_rows(loaded.poolBlob.data(), loaded.poolBlob.size()));
    CHECK(backPool.inventory(n0).slots[0].item == curB);
    CHECK(backPool.inventory(n0).slots[1].item == kInvalidItem &&
          backPool.inventory(n0).slots[1].count == 0u);
    CHECK(backPool.inventory(n1).slots[2].item == curD);

    const SaveState src = busy_run();
    std::vector<std::uint8_t> v46;
    save_write(src, v46);
    v46.resize(v46.size() - item_dict_wire_bytes());
    poke_u32(v46, kOffVersion, kSaveVersionPrev);
    poke_u32(v46, kOffPayloadBytes,
             static_cast<std::uint32_t>(v46.size() - kSaveHeaderWire));
    poke_u32(v46, kOffPayloadCrc,
             crc32_over(v46.data() + kSaveHeaderWire,
                        v46.size() - kSaveHeaderWire));

    SaveState v46Back;
    SaveError v46Err = SaveError::Count;
    CHECK(save_read(v46.data(), v46.size(), v46Back, &v46Err));
    CHECK(v46Err == SaveError::None);
    CHECK(v46Back.simTick == src.simTick &&
          v46Back.player.inv.slots[0].item == src.player.inv.slots[0].item &&
          v46Back.kills == src.kills);

    std::vector<std::uint8_t> v46BadFp = v46;
    poke_u32(v46BadFp, kOffItemFp, item_table_fingerprint() ^ 0x12345678u);
    CHECK(!save_read(v46BadFp.data(), v46BadFp.size(), v46Back, &v46Err));
    CHECK(v46Err == SaveError::ItemTableChanged);

    std::vector<std::uint8_t> v46BadCnt = v46;
    poke_u32(v46BadCnt, kOffItemCount, static_cast<std::uint32_t>(kItemCount) + 1u);
    CHECK(!save_read(v46BadCnt.data(), v46BadCnt.size(), v46Back, &v46Err));
    CHECK(v46Err == SaveError::ItemCountMismatch);
}

void fuzz_corruption_and_truncation_gates() {
    const SaveState src = busy_run();
    std::vector<std::uint8_t> raw;
    save_write(src, raw);

    SaveState sink;
    sink.player.hp = 77;
    SaveError err = SaveError::None;

    const std::size_t runCuts[] = {
        0u, 1u, 4u, 8u, kSaveHeaderWire - 1u, kSaveHeaderWire,
        kSaveHeaderWire + 1u, kSaveHeaderWire + kSaveFixedWire / 2u,
        raw.size() - item_dict_wire_bytes(), raw.size() - 1u};
    int runTruncFails = 0;
    for (std::size_t cutLen : runCuts) {
        err = SaveError::None;
        if (save_read(cutLen == 0u ? nullptr : raw.data(), cutLen, sink, &err) ||
            err == SaveError::None)
            ++runTruncFails;
    }
    CHECK(runTruncFails == 0);
    CHECK(sink.player.hp == 77);

    int runHdrFails = 0;
    {
        std::vector<std::uint8_t> bad = raw;
        poke_u32(bad, 0u, kSaveMagic ^ 0xFFu);
        err = SaveError::None;
        if (save_read(bad.data(), bad.size(), sink, &err) ||
            err != SaveError::BadMagic)
            ++runHdrFails;
    }
    const std::uint32_t badVers[] = {0u, 45u, 48u, 0xFFFFFFFFu};
    for (std::uint32_t v : badVers) {
        std::vector<std::uint8_t> bad = raw;
        poke_u32(bad, kOffVersion, v);
        err = SaveError::None;
        if (save_read(bad.data(), bad.size(), sink, &err) ||
            err != SaveError::BadVersion)
            ++runHdrFails;
    }
    CHECK(runHdrFails == 0);

    struct CapMut {
        std::size_t off;
        std::uint32_t val;
    };
    const CapMut capMuts[] = {
        {12u, 0u},
        {12u, 0x10000u},
        {48u, static_cast<std::uint32_t>(Chronicle::kCapacity) + 1u},
        {56u, kMaxPoolBytes + 1u},
        {60u, kMaxMacroBytes + 1u},
        {64u, kItemInstanceCap + 1u},
        {68u, kDesireCap + 1u},
    };
    int runCapFails = 0;
    for (const CapMut& m : capMuts) {
        std::vector<std::uint8_t> bad = raw;
        poke_u32(bad, m.off, m.val);
        err = SaveError::None;
        if (save_read(bad.data(), bad.size(), sink, &err) ||
            err == SaveError::None)
            ++runCapFails;
    }
    CHECK(runCapFails == 0);

    {
        std::vector<std::uint8_t> nulDict = raw;
        const std::size_t dictOff = nulDict.size() - item_dict_wire_bytes();
        nulDict[dictOff + 1u] = 0u;
        poke_u32(nulDict, kOffPayloadCrc,
                 crc32_over(nulDict.data() + kSaveHeaderWire,
                            nulDict.size() - kSaveHeaderWire));
        err = SaveError::None;
        CHECK(!save_read(nulDict.data(), nulDict.size(), sink, &err));
        CHECK(err == SaveError::ItemTableChanged);
    }

    giga::World live;
    live.grid().fill_cell(4, 4, 4, giga::kMatConcrete);
    std::vector<std::uint8_t> fullFile;
    floor_file_write(live, -5, fullFile);

    giga::World guard;
    guard.grid().fill_cell(2, 3, 4, giga::kMatConcrete);

    const std::size_t floorCuts[] = {
        0u, 1u, 4u, kFloorHeaderWire - 1u, kFloorHeaderWire,
        kFloorHeaderWire + 8u, kFloorHeaderWire + 9u,
        kFloorHeaderWire + 28u, fullFile.size() - 1u};
    int floorTruncFails = 0;
    for (std::size_t cutLen : floorCuts) {
        err = SaveError::None;
        if (floor_file_read(cutLen == 0u ? nullptr : fullFile.data(), cutLen,
                            guard, nullptr, &err) ||
            err == SaveError::None)
            ++floorTruncFails;
    }
    CHECK(floorTruncFails == 0);
    CHECK(guard.grid().cell(2, 3, 4) == giga::kMatConcrete);

    {
        std::vector<std::uint8_t> badFlMagic = fullFile;
        poke_u32(badFlMagic, 0u, kFloorMagic ^ 1u);
        err = SaveError::None;
        CHECK(!floor_file_read(badFlMagic.data(), badFlMagic.size(), guard,
                               nullptr, &err));
        CHECK(err == SaveError::BadMagic);

        std::vector<std::uint8_t> badFlVer = fullFile;
        poke_u32(badFlVer, 4u, kFloorFileVersion + 1u);
        err = SaveError::None;
        CHECK(!floor_file_read(badFlVer.data(), badFlVer.size(), guard,
                               nullptr, &err));
        CHECK(err == SaveError::BadVersion);
    }

    const std::size_t geoStart = kFloorHeaderWire + 9u + 20u;
    {
        std::vector<std::uint8_t> zeroRun = fullFile;
        poke_u32(zeroRun, geoStart + 11u, 0u);
        poke_u32(zeroRun, 12u,
                 crc32_over(zeroRun.data() + kFloorHeaderWire,
                            zeroRun.size() - kFloorHeaderWire));
        err = SaveError::None;
        CHECK(!floor_file_read(zeroRun.data(), zeroRun.size(), guard, nullptr,
                               &err));
        CHECK(err == SaveError::SizeMismatch);

        std::vector<std::uint8_t> hugeRuns = fullFile;
        poke_u32(hugeRuns, geoStart + 5u, 0xFFFFFFFFu);
        poke_u32(hugeRuns, 12u,
                 crc32_over(hugeRuns.data() + kFloorHeaderWire,
                            hugeRuns.size() - kFloorHeaderWire));
        err = SaveError::None;
        CHECK(!floor_file_read(hugeRuns.data(), hugeRuns.size(), guard, nullptr,
                               &err));
        CHECK(err == SaveError::SizeMismatch);
        CHECK(guard.grid().cell(2, 3, 4) == giga::kMatConcrete);
    }

    {
        giga::World baseW;
        FloorModuleKey dk{static_cast<std::uint8_t>(FloorKind::Padic), 1u,
                          module_gen_version(FloorKind::Padic)};
        std::vector<std::uint8_t> oobDelta;
        floor_file_write(live, -5, oobDelta, nullptr, &dk, &baseW);
        poke_u32(oobDelta, geoStart + 9u,
                 static_cast<std::uint32_t>(giga::kMacroCells));
        poke_u32(oobDelta, 12u,
                 crc32_over(oobDelta.data() + kFloorHeaderWire,
                            oobDelta.size() - kFloorHeaderWire));
        err = SaveError::None;
        CHECK(!floor_file_read(oobDelta.data(), oobDelta.size(), guard, nullptr,
                               &err));
        CHECK(err == SaveError::SizeMismatch);
        CHECK(guard.grid().cell(2, 3, 4) == giga::kMatConcrete);
    }

    {
        const float sZero = light_cell_score(vec3{10.0f, 10.0f, 10.0f}, 0.0f, 2, 2, 2);
        const float sNeg = light_cell_score(vec3{10.0f, 10.0f, 10.0f}, -3.0f, 2, 2, 2);
        CHECK(std::isfinite(sZero) && sZero > 1.0f);
        CHECK(std::isfinite(sNeg) && sNeg > 1.0f);
        CHECK(light_ray_passes(guard.grid(), vec3{5.0f, 5.0f, 5.0f},
                               vec3{5.0f, 5.0f, 5.0f}, -1.0f));

        LightVisBake lvOut;
        CHECK(!light_vis_cache_decode(nullptr, 64u, 1u, lvOut));
        constexpr std::uint64_t kKey = 0x123456789ABCDEF0ull;
        LightVisBake badCache{};
        badCache.slots = 4u;
        badCache.cells.assign(kLightVisCells * 5u, 0u);
        badCache.rMaxM = std::numeric_limits<float>::quiet_NaN();
        std::vector<std::uint8_t> nanCache;
        light_vis_cache_encode(badCache, kKey, nanCache);
        CHECK(!light_vis_cache_decode(nanCache.data(), nanCache.size(), kKey,
                                      lvOut));
    }
}

void rebake_cancel_and_light_bake_cancel_gates() {
    giga::World w;
    w.grid().fill_cell(8, 8, 8, giga::kMatConcrete);

    const std::atomic<bool> preCancel{true};
    const LightVisLamp lamps[2] = {
        {vec3{20.0f, 20.0f, 20.0f}, 14.0f, vec3{1.0f, 1.0f, 1.0f}},
        {vec3{80.0f, 80.0f, 20.0f}, 14.0f, vec3{1.0f, 1.0f, 1.0f}},
    };

    LightVisBake lvBake;
    lvBake.cells.assign(16u, 7u);
    bake_light_visibility(w.grid(), lamps, 2u, 16u, lvBake, 2, &preCancel);
    CHECK(!lvBake.valid());

    LightVisPatch lvPatch;
    const std::uint32_t carved[1] = {static_cast<std::uint32_t>(
        giga::macro_index(10, 10, 10))};
    bake_light_visibility_patch(w.grid(), lamps, 2u, carved, 1u, lvPatch, 2,
                                &preCancel);
    CHECK(lvPatch.hits.empty());
    CHECK(lvPatch.affectedLamps == 0u);

    EmitterField ef;
    rebuild_emitter_field(w, ef, &preCancel);
    CHECK(ef.mat.empty() && ef.cells.empty());

    EmitterClusters ec;
    ec.nextId = 42u;
    const std::vector<BakedLight> matLights =
        bake_material_lights(w, ef, ec, &preCancel);
    CHECK(matLights.empty() && ec.nextId == 42u);

    MobileEmitterField mef;
    rebuild_mobile_emitter_field(w, mef, &preCancel);
    CHECK(mef.mat.empty() && mef.cells.empty());

    {
        FloorRooms fr;
        fr.roomAt.assign(giga::kMacroCells, kNoRoom);
        fr.features.resize(1u);
        fr.roomAt[giga::macro_index(10, 10, 10)] = 1u;

        RebakeScheduler sched;
        sched.set_rebake_threads(2);
        sched.set_light_table(lamps, 2u, 16u, 1u);
        sched.start_fresh(w.grid(), FloorKind::Padic, 0, &fr,
                          w.gravity().regime, true);
        sched.cancel();
        std::uint64_t tick = 1u;
        for (int i = 0; i < 2000 && sched.baking(); ++i) {
            (void)sched.step(tick++);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(!sched.baking());
        CHECK(!sched.ready());
        CHECK(!sched.sound_ready());
        CHECK(!sched.network_ready());
        CHECK(!sched.take_light_swap());
        CHECK(!sched.light_vis().valid());
        CHECK(sched.light_full_bakes() == 0u);
    }

    {
        std::atomic<bool> entered{false};
        std::atomic<bool> sawCancel{false};
        RebakeScheduler sched;
        sched.start_prebuild([&sched, &entered, &sawCancel]() {
            entered.store(true, std::memory_order_release);
            for (int i = 0; i < 2000; ++i) {
                if (sched.cancel_flag().load(std::memory_order_relaxed)) {
                    sawCancel.store(true, std::memory_order_release);
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        while (!entered.load(std::memory_order_acquire))
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        sched.cancel();
        std::uint64_t tick = 1u;
        for (int i = 0; i < 2000 && sched.baking(); ++i) {
            (void)sched.step(tick++);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(sawCancel.load(std::memory_order_acquire));
        CHECK(!sched.baking());
        CHECK(!sched.take_prebuilt());
    }

    {
        bool sawDtorCancel = false;
        {
            std::atomic<bool> entered{false};
            RebakeScheduler dtorSched;
            dtorSched.start_prebuild([&dtorSched, &entered, &sawDtorCancel]() {
                entered.store(true, std::memory_order_release);
                for (int i = 0; i < 2000; ++i) {
                    if (dtorSched.cancel_flag().load(std::memory_order_relaxed)) {
                        sawDtorCancel = true;
                        return;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            });
            while (!entered.load(std::memory_order_acquire))
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK(sawDtorCancel);
    }
}

void wave46_schema_and_content_round_trip() {
    CHECK(kItemCount == 449u);
    CHECK(kPropCount == 51u);
    CHECK(kEffectCount == 40u);
    CHECK(giga::kMatCount == 64u);
    CHECK(giga::kMatSkin == 39u);
    CHECK(module_gen_version(FloorKind::Padic) == 4u &&
          module_gen_version(FloorKind::Khrushi) == 4u &&
          module_gen_version(FloorKind::Blame) == 5u);

    const ItemId breachItem = item_by_string("breach_charge");
    CHECK(item_valid(breachItem));

    std::size_t psiCalmIdx = kEffectCount;
    for (std::size_t i = 0; i < kEffectCount; ++i) {
        if (std::strcmp(kEffectIds[i], "psi_calm") == 0) {
            psiCalmIdx = i;
            break;
        }
    }
    CHECK(psiCalmIdx < kEffectCount);
    CHECK(prop_valid(PropId::BreachCharge) && prop_valid(PropId::NoticeBoard));

    SaveState src = busy_run();
    src.player.inv.slots[4] = ItemSlot{breachItem, 3u, 150u};
    src.effects.until[psiCalmIdx] = src.simTick + 777ull;
    src.effects.until[kEffectCount - 1u] = src.simTick + 999ull;
    (void)craft_learn(src.craft, breachItem);

    NpcPool pool;
    pool.init();
    const NpcId n0 = pool.spawn();
    pool.inventory(n0).slots[0] = ItemSlot{breachItem, 2u, 200u};
    pool.save_rows(src.poolBlob);

    MacroSim ms;
    ms.init();
    const std::int16_t labels[2] = {0, 6};
    ms.set_floors(labels, 2);
    ms.step(pool, MacroParams{});
    ms.save_state(src.macroBlob);

    std::vector<std::uint8_t> raw;
    save_write(src, raw);
    SaveState back;
    SaveError err = SaveError::Count;
    CHECK(save_read(raw.data(), raw.size(), back, &err) && err == SaveError::None);
    CHECK(back.player.inv.slots[4].item == breachItem &&
          back.player.inv.slots[4].count == 3u &&
          back.player.inv.slots[4].charge == 150u);
    CHECK(back.effects.until[psiCalmIdx] == src.effects.until[psiCalmIdx] &&
          back.effects.until[kEffectCount - 1u] == src.effects.until[kEffectCount - 1u]);
    CHECK(craft_known(back.craft, breachItem));

    NpcPool backPool;
    backPool.init();
    CHECK(backPool.load_rows(back.poolBlob.data(), back.poolBlob.size()) &&
          backPool.inventory(n0).slots[0].item == breachItem);

    MacroSim backMs;
    backMs.init();
    CHECK(backMs.load_state(back.macroBlob.data(), back.macroBlob.size()) &&
          backMs.tick() == ms.tick());

    const FloorKind dk = FloorKind::Khrushi;
    const unsigned dSeed = 0x51A7BEEFu;
    const FloorModuleKey dKey{static_cast<std::uint8_t>(dk), dSeed,
                              module_gen_version(dk)};
    giga::World wLive;
    floor_declare_rules(wLive, 6, floor_spec(dk), dSeed);
    generate_floor(wLive, 6, floor_spec(dk), dSeed);
    floor_apply_rules(wLive, 6, floor_spec(dk), dSeed);
    giga::settle_uniform_pages(wLive);
    wLive.grid().fill_cell(12, 12, 5, giga::kMatSkin);
    wLive.grid().fill_cell(13, 12, 5, giga::kMatConcrete);
    giga::set_sub_material(wLive, 13, 12, 5, 2, 1, 0, giga::kMatSkin);

    FloorEntityState entsSrc;
    PropRecord pBreach{};
    pBreach.propId = static_cast<std::uint16_t>(PropId::BreachCharge);
    pBreach.pos = vec3{24.5f, 24.5f, 11.0f};
    pBreach.q = giga::quat_about_z(0.75f);
    pBreach.anchor = giga::SubVoxelAnchor{12, 12, 5, 0, 0, 0, 0};
    entsSrc.props.push_back(pBreach);

    PropRecord pBoard{};
    pBoard.propId = static_cast<std::uint16_t>(PropId::NoticeBoard);
    pBoard.flags = kPropRecDetached;
    pBoard.pos = vec3{26.5f, 24.5f, 11.0f};
    pBoard.q = giga::quat_about_z(1.25f);
    entsSrc.props.push_back(pBoard);

    PickupRecord pk{};
    pk.item = breachItem;
    pk.count = 2u;
    pk.charge = 180u;
    pk.pos = vec3{25.0f, 25.0f, 11.0f};
    pk.q = giga::quat_about_z(0.5f);
    entsSrc.pickups.push_back(pk);

    std::vector<std::uint8_t> flFull;
    floor_file_write(wLive, 6, flFull, &entsSrc, nullptr, nullptr);
    giga::World wFullBack;
    FloorEntityState entsFull;
    std::int32_t flOut = 0;
    err = SaveError::Count;
    CHECK(floor_file_read(flFull.data(), flFull.size(), wFullBack, &flOut, &err,
                          nullptr, &entsFull) &&
          err == SaveError::None && flOut == 6);
    CHECK(wFullBack.grid().cell(12, 12, 5) == giga::kMatSkin &&
          giga::sub_material_at(wFullBack, 13, 12, 5, 2, 1, 0) == giga::kMatSkin);

    std::vector<std::uint8_t> flDelta;
    floor_file_write(wLive, 6, flDelta, &entsSrc, &dKey, nullptr);
    giga::World wDeltaBack;
    FloorEntityState entsDelta;
    flOut = 0;
    err = SaveError::Count;
    CHECK(floor_file_read(flDelta.data(), flDelta.size(), wDeltaBack, &flOut, &err,
                          &dKey, &entsDelta) &&
          err == SaveError::None &&
          wDeltaBack.grid().cell(12, 12, 5) == giga::kMatSkin &&
          giga::sub_material_at(wDeltaBack, 13, 12, 5, 2, 1, 0) == giga::kMatSkin);

    Registry reg2;
    EventBus bus;
    bus.init();
    const std::size_t spawnedProps = spawn_prop_records(
        reg2, wDeltaBack, 0, entsDelta.props.data(), entsDelta.props.size(), bus);
    bool sawBreachMat = false;
    bool sawBoardMat = false;
    for (auto e : reg2.view<const PropOf, const PropMesh>()) {
        const PropId pid = reg2.get<const PropOf>(e).id;
        const std::uint8_t mid = reg2.get<const PropMesh>(e).matId;
        if (pid == PropId::BreachCharge && mid == prop_def(PropId::BreachCharge).matId)
            sawBreachMat = true;
        if (pid == PropId::NoticeBoard && mid == prop_def(PropId::NoticeBoard).matId)
            sawBoardMat = true;
    }
    CHECK(spawnedProps == 2u && sawBreachMat && sawBoardMat);

    const std::size_t spawnedPickups = spawn_pickup_records(
        reg2, 0, entsDelta.pickups.data(), entsDelta.pickups.size());
    bool sawBreachPickup = false;
    for (auto e : reg2.view<const Pickup>()) {
        const Pickup& p = reg2.get<const Pickup>(e);
        if (p.item == breachItem && p.count == 2u && p.charge == 180u)
            sawBreachPickup = true;
    }
    CHECK(spawnedPickups == 1u && sawBreachPickup);
}

void systematic_byte_fuzz_and_torture() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    SaveState src = busy_run();
    src.instances.push_back(
        ItemInstance{1u, 0u, ObjectRef{ObjectKind::Room, 0, 0, 1u}});
    src.desires.push_back(
        Desire{10u, 1u, 2u, ObjectRef{ObjectKind::Item, 0, 0, 1u}, 2u, 0u, 0u, 5u});
    std::vector<std::uint8_t> raw;
    save_write(src, raw);

    SaveState sink;
    sink.player.hp = 73;
    SaveError err = SaveError::None;

    int everyTruncFails = 0;
    for (std::size_t cut = 0; cut < raw.size(); ++cut) {
        err = SaveError::None;
        if (save_read(cut == 0u ? nullptr : raw.data(), cut, sink, &err) ||
            err == SaveError::None)
            ++everyTruncFails;
    }
    CHECK(everyTruncFails == 0 && sink.player.hp == 73);

    int hdrFlipFails = 0;
    for (std::size_t i = 0; i < kSaveHeaderWire; ++i) {
        if ((i >= 8u && i < 12u) || (i >= 34u && i < 36u)) continue;
        std::vector<std::uint8_t> bad = raw;
        bad[i] ^= 0x81u;
        err = SaveError::None;
        if (save_read(bad.data(), bad.size(), sink, &err) || err == SaveError::None)
            ++hdrFlipFails;
    }
    int bodyFlipFails = 0;
    for (std::size_t i = kSaveHeaderWire; i < raw.size(); i += 97u) {
        std::vector<std::uint8_t> bad = raw;
        bad[i] ^= 0x42u;
        err = SaveError::None;
        if (save_read(bad.data(), bad.size(), sink, &err) ||
            err != SaveError::BadChecksum)
            ++bodyFlipFails;
    }
    CHECK(hdrFlipFails == 0 && bodyFlipFails == 0 && sink.player.hp == 73);

    const std::size_t u32HdrOffs[] = {12u, 16u, 28u, 40u, 48u, 56u, 60u, 64u, 68u};
    int maxCountFails = 0;
    for (std::size_t off : u32HdrOffs) {
        std::vector<std::uint8_t> bad = raw;
        poke_u32(bad, off, 0xFFFFFFFFu);
        err = SaveError::None;
        if (save_read(bad.data(), bad.size(), sink, &err) || err == SaveError::None)
            ++maxCountFails;
    }
    CHECK(maxCountFails == 0 && sink.player.hp == 73);

    {
        SaveState badPool = busy_run();
        badPool.poolBlob.assign(10u, 0u);
        poke_u32(badPool.poolBlob, 0u, 0xFFFFFFFFu);
        std::vector<std::uint8_t> badPoolCount;
        save_write(badPool, badPoolCount);
        err = SaveError::None;
        CHECK(!save_read(badPoolCount.data(), badPoolCount.size(), sink, &err) &&
              err == SaveError::SizeMismatch);

        badPool.poolBlob.assign(10u, 0u);
        badPool.poolBlob[9] = 7u;
        std::vector<std::uint8_t> badPoolNames;
        save_write(badPool, badPoolNames);
        err = SaveError::None;
        CHECK(!save_read(badPoolNames.data(), badPoolNames.size(), sink, &err) &&
              err == SaveError::SizeMismatch);

        NpcPool p;
        p.init();
        (void)p.spawn();
        p.save_rows(badPool.poolBlob);
        badPool.poolBlob.pop_back();
        std::vector<std::uint8_t> truncPool;
        save_write(badPool, truncPool);
        err = SaveError::None;
        CHECK(!save_read(truncPool.data(), truncPool.size(), sink, &err) &&
              err == SaveError::SizeMismatch);
    }

    {
        SaveState dirtyPool = busy_run();
        NpcPool p;
        p.init();
        const NpcId id = p.spawn();
        p.needs(id).food = nan;
        p.needs(id).water = inf;
        p.inventory(id).slots[0] =
            ItemSlot{static_cast<ItemId>(kItemCount + 99u), 2u, 100u};
        p.inventory(id).slots[1] = ItemSlot{item_of_row(1u), 4u, 200u};
        p.save_rows(dirtyPool.poolBlob);
        std::vector<std::uint8_t> dirtyPoolRaw;
        save_write(dirtyPool, dirtyPoolRaw);

        SaveState cleanPoolSt;
        err = SaveError::Count;
        CHECK(save_read(dirtyPoolRaw.data(), dirtyPoolRaw.size(), cleanPoolSt, &err) &&
              err == SaveError::None);
        NpcPool cleanPool;
        cleanPool.init();
        CHECK(cleanPool.load_rows(cleanPoolSt.poolBlob.data(),
                                  cleanPoolSt.poolBlob.size()) &&
              std::isfinite(cleanPool.needs(0).food) &&
              cleanPool.needs(0).food == 0.0f &&
              cleanPool.inventory(0).slots[0].item == kInvalidItem &&
              cleanPool.inventory(0).slots[1].item == item_of_row(1u));
    }

    {
        SaveState nanSt = busy_run();
        nanSt.player.clock.food = nan;
        nanSt.player.clock.water = inf;
        nanSt.player.clock.sleep = -inf;
        nanSt.player.clock.pee = nan;
        nanSt.player.clock.poo = inf;
        nanSt.player.clock.hpDebt = -nan;
        nanSt.acting.slot[0] = ActWindow{0ull, 0u, 0u, 250u, 0u, kInvalidItem};
        nanSt.acting.slot[1] = ActWindow{10ull, 10u, 20u, kActReload, 0u, item_of_row(1u)};
        std::vector<std::uint8_t> nanNeedsRaw;
        save_write(nanSt, nanNeedsRaw);
        SaveState cleanNeeds;
        err = SaveError::Count;
        CHECK(save_read(nanNeedsRaw.data(), nanNeedsRaw.size(), cleanNeeds, &err) &&
              cleanNeeds.player.clock.food == 0.0f &&
              cleanNeeds.player.clock.water == 0.0f &&
              cleanNeeds.player.clock.sleep == 0.0f &&
              cleanNeeds.player.clock.pee == 0.0f &&
              cleanNeeds.player.clock.poo == 0.0f &&
              cleanNeeds.player.clock.hpDebt == 0.0f);
        CHECK(cleanNeeds.acting.slot[0].action == 0u &&
              cleanNeeds.acting.slot[1].durTicks == 0u);
    }

    {
        giga::World live;
        live.grid().fill_cell(6, 6, 6, giga::kMatConcrete);
        std::vector<std::uint8_t> flFile;
        floor_file_write(live, -7, flFile);

        giga::World guardW;
        guardW.grid().fill_cell(2, 2, 2, giga::kMatConcrete);
        FloorEntityState guardEnts;
        guardEnts.props.push_back(PropRecord{});

        int floorEveryTruncFails = 0;
        const std::size_t maxProbe =
            flFile.size() < 96u ? flFile.size() : 96u;
        for (std::size_t cut = 0; cut < maxProbe; ++cut) {
            err = SaveError::None;
            if (floor_file_read(cut == 0u ? nullptr : flFile.data(), cut, guardW,
                                nullptr, &err, nullptr, &guardEnts) ||
                err == SaveError::None)
                ++floorEveryTruncFails;
        }
        err = SaveError::None;
        if (floor_file_read(flFile.data(), flFile.size() - 1u, guardW, nullptr,
                            &err, nullptr, &guardEnts) ||
            err == SaveError::None)
            ++floorEveryTruncFails;
        CHECK(floorEveryTruncFails == 0 &&
              guardW.grid().cell(2, 2, 2) == giga::kMatConcrete &&
              guardEnts.props.size() == 1u);
    }

    {
        giga::World w;
        w.grid().fill_cell(10, 10, 10, giga::kMatConcrete);
        Registry reg;
        EventBus bus;
        bus.init();

        PickupRecord badPickups[5]{};
        badPickups[0] = PickupRecord{item_of_row(1u), 1u, 255u,
                                     vec3{1e20f, 1.0f, 1.0f}, quat{}};
        badPickups[1] = PickupRecord{item_of_row(1u), 1u, 255u,
                                     vec3{nan, 1.0f, 1.0f}, quat{}};
        badPickups[2] = PickupRecord{static_cast<ItemId>(kItemCount + 50u), 1u, 255u,
                                     vec3{4.0f, 4.0f, 4.0f}, quat{}};
        badPickups[3] = PickupRecord{item_of_row(1u), 1u, 255u,
                                     vec3{5.0f, 5.0f, 5.0f}, quat{nan, 0.0f, 0.0f, 1.0f}};
        badPickups[4] = PickupRecord{item_of_row(2u), 1u, 255u,
                                     vec3{6.0f, 6.0f, 6.0f}, quat{1e20f, 0.0f, 0.0f, 0.0f}};
        CHECK(spawn_pickup_records(reg, 0, badPickups, 5u) == 2u);
        int badPickupQuats = 0;
        for (auto e : reg.view<const Pickup, const RigidBody>()) {
            const quat q = reg.get<const RigidBody>(e).q;
            const float n2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
            if (!std::isfinite(n2) || std::fabs(n2 - 1.0f) > 1e-2f)
                ++badPickupQuats;
        }
        CHECK(badPickupQuats == 0);

        PropRecord badProps[2]{};
        badProps[0].propId = static_cast<std::uint16_t>(PropId::Terminal);
        badProps[0].pos = vec3{1e20f, 1.0f, 1.0f};
        badProps[1].propId = static_cast<std::uint16_t>(PropId::SupplyCrate);
        badProps[1].flags = kPropRecDetached;
        badProps[1].pos = vec3{21.0f, 21.0f, 21.0f};
        badProps[1].q = quat{1e20f, 0.0f, 0.0f, 0.0f};
        CHECK(spawn_prop_records(reg, w, 0, badProps, 2u, bus) == 1u);
        bool propQuatClean = false;
        for (auto e : reg.view<const PropOf, const PropMesh>()) {
            const quat q = reg.get<const PropMesh>(e).q;
            const float n2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
            propQuatClean = std::isfinite(n2) && std::fabs(n2 - 1.0f) < 1e-2f;
        }
        CHECK(propQuatClean);

        DebrisRecord badDebris[3]{};
        badDebris[0].floor = -2;
        badDebris[0].pos = vec3{1e20f, 2.0f, 2.0f};
        badDebris[0].half = vec3{0.2f, 0.2f, 0.2f};
        badDebris[0].massKg = 1.0f;
        badDebris[1].floor = -2;
        badDebris[1].pos = vec3{2.0f, 2.0f, 2.0f};
        badDebris[1].half = vec3{1e20f, 0.2f, 0.2f};
        badDebris[1].massKg = 1.0f;
        badDebris[2].floor = -2;
        badDebris[2].pos = vec3{2.0f, 2.0f, 2.0f};
        badDebris[2].half = vec3{0.2f, 0.2f, 0.2f};
        badDebris[2].massKg = 1e20f;
        CHECK(spawn_debris_records(reg, 0, -2, badDebris, 3u) == 0u);

        CorpseRecord badCorpses[2]{};
        badCorpses[0].floor = -2;
        badCorpses[0].pos = vec3{1e20f, 2.0f, 2.0f};
        badCorpses[0].half = vec3{0.4f, 0.4f, 0.9f};
        badCorpses[1].floor = -2;
        badCorpses[1].pos = vec3{2.0f, 2.0f, 2.0f};
        badCorpses[1].half = vec3{1e20f, 0.4f, 0.9f};
        CHECK(spawn_corpse_records(reg, 0, -2, badCorpses, 2u, giga::GravityFrame{}) == 0u);

        std::uint8_t mx = 255u, my = 255u, mz = 255u;
        macro_cell_of(vec3{nan, inf, 1e30f}, mx, my, mz);
        CHECK(mx < giga::kMacroDim && my < giga::kMacroDim && mz < giga::kMacroDim);
    }
}

void run_cycle_and_bak_recovery_torture() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec) / "gh2_sl_bak_torture";
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    struct Cleanup {
        fs::path p;
        ~Cleanup() {
            std::error_code rmEc;
            fs::remove_all(p, rmEc);
        }
    } cleanup{dir};

    const fs::path pMain = dir / "run.sav";
    const fs::path pBak = dir / "run.sav.bak";
    const fs::path pTmp = dir / "run.sav.tmp";
    const fs::path pBakTmp = dir / "run.sav.bak.tmp";
    const auto u8 = pMain.u8string();
    const std::string slotPath(reinterpret_cast<const char*>(u8.data()), u8.size());

    auto write_raw = [](const fs::path& p, const std::uint8_t* d, std::size_t n) {
#ifdef _WIN32
        std::FILE* f = _wfopen(p.c_str(), L"wb");
#else
        std::FILE* f = std::fopen(p.c_str(), "wb");
#endif
        if (!f) return false;
        const std::size_t wrote = n == 0u ? 0u : std::fwrite(d, 1, n, f);
        const bool ok = (wrote == n) && (std::fflush(f) == 0);
        return (std::fclose(f) == 0) && ok;
    };

    const ItemId breachItem = item_by_string("breach_charge");
    SaveState gen1 = busy_run();
    gen1.simTick = 11111ull;
    gen1.player.floorNumber = 6;
    gen1.player.inv.slots[0] = ItemSlot{breachItem, 4u, 222u};

    SaveState gen2 = busy_run();
    gen2.simTick = 22222ull;
    gen2.player.floorNumber = 4;
    gen2.player.hp = 61;

    CHECK(run_cycle_slot_write(slotPath.c_str(), gen1) &&
          run_cycle_slot_write(slotPath.c_str(), gen2));
    CHECK(fs::is_regular_file(pMain, ec) && fs::is_regular_file(pBak, ec) &&
          !fs::exists(pTmp, ec) && !fs::exists(pBakTmp, ec));

    std::vector<std::uint8_t> gen2Bytes;
    save_write(gen2, gen2Bytes);
    int truncFallbackFails = 0;
    const std::size_t corruptModes[] = {0u, kSaveHeaderWire / 2u,
                                        kSaveHeaderWire + 32u};
    for (std::size_t cut : corruptModes) {
        if (!write_raw(pMain, gen2Bytes.data(), cut)) ++truncFallbackFails;
        SaveState fb{};
        SaveHeader fbHdr{};
        const SlotReadResult r =
            run_cycle_slot_read(slotPath.c_str(), fb, &fbHdr);
        if (!r.ok || r.source != SlotReadSource::Backup ||
            fb.simTick != gen1.simTick ||
            fb.player.inv.slots[0].item != breachItem ||
            fbHdr.version != kSaveVersion)
            ++truncFallbackFails;
    }
    {
        std::vector<std::uint8_t> flipped = gen2Bytes;
        flipped[kSaveHeaderWire + 10u] ^= 0xFFu;
        if (!write_raw(pMain, flipped.data(), flipped.size())) ++truncFallbackFails;
        SaveState fb{};
        SaveHeader fbHdr{};
        const SlotReadResult r =
            run_cycle_slot_read(slotPath.c_str(), fb, &fbHdr);
        if (!r.ok || r.source != SlotReadSource::Backup ||
            r.primaryError != SaveError::BadChecksum ||
            fb.simTick != gen1.simTick || fbHdr.version != kSaveVersion)
            ++truncFallbackFails;
    }
    {
        fs::remove(pMain, ec);
        SaveState fb{};
        SaveHeader fbHdr{};
        const SlotReadResult r =
            run_cycle_slot_read(slotPath.c_str(), fb, &fbHdr);
        if (!r.ok || r.source != SlotReadSource::Backup || !r.primaryMissing ||
            fb.simTick != gen1.simTick || fbHdr.version != kSaveVersion)
            ++truncFallbackFails;
    }
    CHECK(truncFallbackFails == 0);

    CHECK(run_cycle_slot_repair_primary(slotPath.c_str()));
    SaveState repairedSt{};
    SaveHeader repairedHdr{};
    const SlotReadResult repairedRes =
        run_cycle_slot_read(slotPath.c_str(), repairedSt, &repairedHdr);
    CHECK(repairedRes.ok && repairedRes.source == SlotReadSource::Primary &&
          repairedSt.simTick == gen1.simTick &&
          repairedSt.player.inv.slots[0].item == breachItem &&
          repairedHdr.version == kSaveVersion);
    CHECK(run_cycle_slot_repair_primary(slotPath.c_str()));

    const std::uint8_t junk[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    (void)write_raw(pMain, junk, sizeof(junk));
    (void)write_raw(pBak, junk, sizeof(junk));
    SaveState guardState{};
    guardState.simTick = 9999ull;
    SaveHeader guardHdr{};
    guardHdr.magic = 0x11223344u;
    const SlotReadResult bothBrokenRes =
        run_cycle_slot_read(slotPath.c_str(), guardState, &guardHdr);
    CHECK(!bothBrokenRes.ok && bothBrokenRes.source == SlotReadSource::None);
    CHECK(guardState.simTick == 9999ull && guardHdr.magic == 0x11223344u);
    CHECK(!run_cycle_slot_repair_primary(slotPath.c_str()));

    RunCycleState rc{};
    run_cycle_init(rc, false);
    CHECK(run_cycle_start_new(rc, 6, 100ull, slotPath.c_str()) &&
          run_cycle_flush_autosave(rc, gen1, slotPath.c_str()));
    CHECK(run_cycle_request_autosave(rc, AutosaveTrigger::LiftArrival, 4, 200ull) &&
          run_cycle_flush_autosave(rc, gen2, slotPath.c_str()));
    CHECK(run_cycle_on_death(rc, 250ull) && rc.phase == RunPhase::RunOver &&
          run_cycle_can_continue(rc));

    (void)write_raw(pMain, junk, sizeof(junk));
    SaveState contSt{};
    SlotReadResult contRes{};
    SaveHeader contHdr{};
    CHECK(run_cycle_continue(rc, slotPath.c_str(), contSt, &contRes, &contHdr));
    CHECK(contRes.ok && contRes.source == SlotReadSource::Backup &&
          rc.phase == RunPhase::Playing &&
          rc.activeFloor == gen1.player.floorNumber &&
          contSt.simTick == gen1.simTick && contHdr.version == kSaveVersion);
}

} // namespace saveload_test

static void test_saveload_all() {
    saveload_test::awaken_is_the_one_law();
    saveload_test::page_invariant_holds_over_the_whole_volume();
    saveload_test::unlaid_rubble_page_survives_collapse();
    saveload_test::frontier_is_born_with_the_floor();
    saveload_test::mask_law_audit_counts_each_class();
    saveload_test::leaving_a_floor_steals_the_pool();
    saveload_test::wire_layout();
    saveload_test::round_trip();
    saveload_test::macro_world_round_trips();
    saveload_test::floor_file_round_trips();
    saveload_test::floor_delta_persistence_gates();
    saveload_test::weak_check_vs_strong_check();
    saveload_test::item_table_remap_on_growth_and_reorder();
    saveload_test::rejects_the_rest();
    saveload_test::hardening_rejects_and_fallbacks();
    saveload_test::fuzz_corruption_and_truncation_gates();
    saveload_test::wave46_schema_and_content_round_trip();
    saveload_test::systematic_byte_fuzz_and_torture();
    saveload_test::run_cycle_and_bak_recovery_torture();
    saveload_test::rebake_cancel_and_light_bake_cancel_gates();
    saveload_test::floor_records_survive_a_restart();
    saveload_test::corpse_keeps_its_height_across_a_revisit();
    saveload_test::ledger_is_pinned();
    saveload_test::cell_conventions();
    saveload_test::arrival_cell_is_often_a_wall();
    saveload_test::solid_cell_resolves_to_a_standable_neighbour();
    saveload_test::fully_solid_neighbourhood_fails_loudly();
    saveload_test::a_body_straddling_a_wall_slides_out();
    saveload_test::placement_writes_the_body_or_nothing();
    saveload_test::support_gap_follows_the_gravity_frame();
    saveload_test::snapshot_restores_the_row_not_the_body();
    saveload_test::candidate_slot_recycled();
}
