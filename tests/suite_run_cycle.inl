#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "game/run_cycle.h"

namespace run_cycle_test {

struct TempSlotDir {
    std::filesystem::path dir;
    std::string runPath;

    explicit TempSlotDir(const char* tag) {
        std::error_code ec;
        dir = std::filesystem::temp_directory_path(ec) / tag;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        const std::filesystem::path p = dir / "run.sav";
        const auto u8 = p.u8string();
        runPath.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
    }

    ~TempSlotDir() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

ItemId find_stackable_item(std::uint16_t minStack) {
    for (const ItemId id : item_rows()) {
        const ItemDef& d = item_def(id);
        if (d.stackMax >= minStack) return id;
    }
    return item_of_row(1u);
}

SaveState make_run_snap(std::uint64_t tick, std::int32_t floor, std::int32_t hp,
                        std::uint32_t kills, ItemId item,
                        std::uint16_t itemCount) {
    SaveState st{};
    st.simTick = tick;
    st.ledger.deepestFloor = floor;
    st.ledger.deepestBand = economy_band(floor);
    st.player.clock.food = 80.0f;
    st.player.clock.water = 75.0f;
    st.player.clock.sleep = 90.0f;
    st.player.clock.pee = 10.0f;
    st.player.clock.poo = 15.0f;
    st.player.clock.seeded = 1;
    st.player.hp = hp;
    st.player.maxHp = 100;
    st.player.floorNumber = floor;
    st.player.cx = 12;
    st.player.cy = 18;
    st.player.cz = 2;
    if (item != kInvalidItem && itemCount != 0u)
        st.player.inv.slots[0] = ItemSlot{item, itemCount};
    craft_init(st.craft);
    st.kills = kills;
    st.fastTravel.unlock(floor);
    return st;
}

bool overwrite_raw_bytes(const std::filesystem::path& p,
                         const std::uint8_t* data, std::size_t n) {
#ifdef _WIN32
    std::FILE* f = _wfopen(p.c_str(), L"wb");
#else
    std::FILE* f = std::fopen(p.c_str(), "wb");
#endif
    if (!f) return false;
    const std::size_t wrote = n == 0u ? 0u : std::fwrite(data, 1, n, f);
    const bool ok = (wrote == n) && (std::fflush(f) == 0);
    return (std::fclose(f) == 0) && ok;
}

bool flip_byte_in_file(const std::filesystem::path& p, std::size_t offset) {
#ifdef _WIN32
    std::FILE* f = _wfopen(p.c_str(), L"rb");
#else
    std::FILE* f = std::fopen(p.c_str(), "rb");
#endif
    if (!f) return false;
    std::vector<std::uint8_t> buf;
    std::uint8_t tmp[4096];
    for (;;) {
        const std::size_t got = std::fread(tmp, 1, sizeof(tmp), f);
        if (got == 0u) break;
        buf.insert(buf.end(), tmp, tmp + got);
    }
    std::fclose(f);
    if (offset >= buf.size()) return false;
    buf[offset] ^= 0x5Au;
    return overwrite_raw_bytes(p, buf.data(), buf.size());
}

}

static void test_run_cycle_four_triggers_and_debounce() {
    run_cycle_test::TempSlotDir slot("gh2_rc_triggers_slot");
    const AutosavePolicy policy{};
    const ItemId sampleItem = run_cycle_test::find_stackable_item(10u);

    RunCycleState rc{};
    run_cycle_init(rc, false);
    CHECK(rc.phase == RunPhase::Menu);
    CHECK(std::strcmp(run_phase_name(RunPhase::Menu), "menu") == 0);
    CHECK(std::strcmp(run_phase_name(RunPhase::Playing), "playing") == 0);
    CHECK(std::strcmp(run_phase_name(RunPhase::RunOver), "run_over") == 0);
    CHECK(std::strcmp(autosave_trigger_name(AutosaveTrigger::FloorEntry), "floor_entry") == 0);
    CHECK(std::strcmp(autosave_trigger_name(AutosaveTrigger::LiftArrival), "lift_arrival") == 0);
    CHECK(std::strcmp(autosave_trigger_name(AutosaveTrigger::ShiftOrSleep), "shift_or_sleep") == 0);
    CHECK(std::strcmp(autosave_trigger_name(AutosaveTrigger::QuitOrConsole), "quit_or_console") == 0);

    CHECK(!run_cycle_request_autosave(rc, AutosaveTrigger::FloorEntry, 6, 0ull, policy));
    CHECK(!run_cycle_can_continue(rc));

    CHECK(run_cycle_start_new(rc, 6, 0ull, slot.runPath.c_str()));
    CHECK(rc.phase == RunPhase::Playing);
    CHECK(rc.pendingAutosave == 1u);
    CHECK(rc.pendingTrigger == AutosaveTrigger::FloorEntry);

    const SaveState sEntry = run_cycle_test::make_run_snap(0ull, 6, 100, 0u, sampleItem, 2u);
    CHECK(run_cycle_flush_autosave(rc, sEntry, slot.runPath.c_str()));
    CHECK(rc.hasValidAutosave == 1u);
    CHECK(rc.autosaveCount == 1u);
    CHECK(rc.triggerCounts[static_cast<std::size_t>(AutosaveTrigger::FloorEntry)] == 1u);
    CHECK(rc.lastTrigger == AutosaveTrigger::FloorEntry);

    CHECK(!run_cycle_request_autosave(rc, AutosaveTrigger::FloorEntry, 6, 10ull, policy));
    CHECK(rc.debouncedCount == 1u);
    CHECK(rc.pendingAutosave == 0u);

    CHECK(run_cycle_request_autosave(rc, AutosaveTrigger::FloorEntry, 6, 250ull, policy));
    const SaveState sEntry2 = run_cycle_test::make_run_snap(250ull, 6, 98, 1u, sampleItem, 2u);
    CHECK(run_cycle_flush_autosave(rc, sEntry2, slot.runPath.c_str()));
    CHECK(rc.autosaveCount == 2u);
    CHECK(rc.triggerCounts[static_cast<std::size_t>(AutosaveTrigger::FloorEntry)] == 2u);

    CHECK(run_cycle_request_autosave(rc, AutosaveTrigger::LiftArrival, 4, 260ull, policy));
    const SaveState sLift = run_cycle_test::make_run_snap(260ull, 4, 92, 3u, sampleItem, 4u);
    CHECK(run_cycle_flush_autosave(rc, sLift, slot.runPath.c_str()));
    CHECK(rc.autosaveCount == 3u);
    CHECK(rc.triggerCounts[static_cast<std::size_t>(AutosaveTrigger::LiftArrival)] == 1u);
    CHECK(rc.lastAutosaveFloor == 4);

    CHECK(!run_cycle_request_autosave(rc, AutosaveTrigger::LiftArrival, 4, 270ull, policy));
    CHECK(rc.debouncedCount == 2u);

    CHECK(run_cycle_request_autosave(rc, AutosaveTrigger::ShiftOrSleep, 4, 280ull, policy));
    const SaveState sShift = run_cycle_test::make_run_snap(280ull, 4, 88, 5u, sampleItem, 5u);
    CHECK(run_cycle_flush_autosave(rc, sShift, slot.runPath.c_str()));
    CHECK(rc.autosaveCount == 4u);
    CHECK(rc.triggerCounts[static_cast<std::size_t>(AutosaveTrigger::ShiftOrSleep)] == 1u);

    CHECK(!run_cycle_request_autosave(rc, AutosaveTrigger::ShiftOrSleep, 4, 300ull, policy));
    CHECK(rc.debouncedCount == 3u);

    CHECK(run_cycle_request_autosave(rc, AutosaveTrigger::QuitOrConsole, 4, 305ull, policy));
    const SaveState sQuit1 = run_cycle_test::make_run_snap(305ull, 4, 85, 6u, sampleItem, 6u);
    CHECK(run_cycle_flush_autosave(rc, sQuit1, slot.runPath.c_str()));
    CHECK(run_cycle_request_autosave(rc, AutosaveTrigger::QuitOrConsole, 4, 306ull, policy));
    const SaveState sQuit2 = run_cycle_test::make_run_snap(306ull, 4, 84, 7u, sampleItem, 7u);
    CHECK(run_cycle_flush_autosave(rc, sQuit2, slot.runPath.c_str()));
    CHECK(rc.autosaveCount == 6u);
    CHECK(rc.triggerCounts[static_cast<std::size_t>(AutosaveTrigger::QuitOrConsole)] == 2u);

    SaveState back{};
    const SlotReadResult rr = run_cycle_slot_read(slot.runPath.c_str(), back);
    CHECK(rr.ok);
    CHECK(rr.source == SlotReadSource::Primary);
    CHECK(back.simTick == 306ull);
    CHECK(back.player.floorNumber == 4);
    CHECK(back.player.hp == 84);
    CHECK(back.kills == 7u);
}

static void test_run_cycle_death_before_first_lift_preserves_run() {
    run_cycle_test::TempSlotDir slot("gh2_rc_death_prelift_slot");
    const ItemId sampleItem = run_cycle_test::find_stackable_item(10u);

    RunCycleState rc{};
    run_cycle_init(rc, false);
    CHECK(run_cycle_start_new(rc, 6, 12ull, slot.runPath.c_str()));

    const SaveState entrySnap = run_cycle_test::make_run_snap(12ull, 6, 100, 2u, sampleItem, 3u);
    CHECK(run_cycle_flush_autosave(rc, entrySnap, slot.runPath.c_str()));
    CHECK(rc.hasValidAutosave == 1u);
    CHECK(rc.triggerCounts[static_cast<std::size_t>(AutosaveTrigger::LiftArrival)] == 0u);

    CHECK(run_cycle_request_autosave(rc, AutosaveTrigger::ShiftOrSleep, 6, 400ull));
    CHECK(rc.pendingAutosave == 1u);

    CHECK(run_cycle_on_death(rc, 405ull));
    CHECK(rc.phase == RunPhase::RunOver);
    CHECK(rc.pendingAutosave == 0u);
    CHECK(rc.deathCount == 1u);
    CHECK(rc.hasValidAutosave == 1u);
    CHECK(run_cycle_can_continue(rc));

    CHECK(!run_cycle_request_autosave(rc, AutosaveTrigger::QuitOrConsole, 6, 410ull));
    const SaveState deadSnap = run_cycle_test::make_run_snap(410ull, 6, 0, 2u, kInvalidItem, 0u);
    CHECK(!run_cycle_flush_autosave(rc, deadSnap, slot.runPath.c_str()));

    CHECK(run_cycle_to_menu(rc));
    CHECK(rc.phase == RunPhase::Menu);
    CHECK(rc.hasValidAutosave == 1u);
    CHECK(run_cycle_can_continue(rc));
    CHECK(!run_cycle_request_autosave(rc, AutosaveTrigger::QuitOrConsole, 6, 415ull));

    SaveState restored{};
    SlotReadResult readRes{};
    CHECK(run_cycle_continue(rc, slot.runPath.c_str(), restored, &readRes));
    CHECK(readRes.ok);
    CHECK(readRes.source == SlotReadSource::Primary);
    CHECK(rc.phase == RunPhase::Playing);
    CHECK(restored.simTick == 12ull);
    CHECK(restored.player.floorNumber == 6);
    CHECK(restored.player.hp == 100);
    CHECK(restored.kills == 2u);
    CHECK(restored.player.inv.slots[0].item == sampleItem);
    CHECK(restored.player.inv.slots[0].count == 3u);

    CHECK(run_cycle_on_death(rc, 900ull));
    CHECK(rc.phase == RunPhase::RunOver);
    CHECK(rc.deathCount == 2u);
    SaveState restored2{};
    SlotReadResult readRes2{};
    CHECK(run_cycle_continue(rc, slot.runPath.c_str(), restored2, &readRes2));
    CHECK(readRes2.ok);
    CHECK(rc.phase == RunPhase::Playing);
    CHECK(restored2.simTick == 12ull);
    CHECK(restored2.player.hp == 100);
}

static void test_run_cycle_corrupt_primary_falls_back_to_bak() {
    run_cycle_test::TempSlotDir slot("gh2_rc_bak_fallback_slot");
    const std::filesystem::path primaryPath = slot.dir / "run.sav";
    const std::filesystem::path bakPath = slot.dir / "run.sav.bak";
    const std::filesystem::path tmpPath = slot.dir / "run.sav.tmp";
    const ItemId sampleItem = run_cycle_test::find_stackable_item(10u);

    const SaveState gen1 = run_cycle_test::make_run_snap(1000ull, 6, 95, 3u, sampleItem, 2u);
    CHECK(run_cycle_slot_write(slot.runPath.c_str(), gen1));
    std::error_code ec;
    CHECK(std::filesystem::is_regular_file(primaryPath, ec));
    CHECK(std::filesystem::is_regular_file(bakPath, ec));
    CHECK(!std::filesystem::exists(tmpPath, ec));

    const SaveState gen2 = run_cycle_test::make_run_snap(2000ull, 4, 80, 7u, sampleItem, 5u);
    CHECK(run_cycle_slot_write(slot.runPath.c_str(), gen2));
    {
        SaveState ok2{};
        const SlotReadResult r2 = run_cycle_slot_read(slot.runPath.c_str(), ok2);
        CHECK(r2.ok);
        CHECK(r2.source == SlotReadSource::Primary);
        CHECK(ok2.simTick == 2000ull);
        CHECK(ok2.player.floorNumber == 4);
    }

    CHECK(run_cycle_test::flip_byte_in_file(primaryPath, kSaveHeaderWire + 16u));
    {
        SaveState fb{};
        const SlotReadResult r = run_cycle_slot_read(slot.runPath.c_str(), fb);
        CHECK(r.ok);
        CHECK(r.source == SlotReadSource::Backup);
        CHECK(r.primaryError == SaveError::BadChecksum);
        CHECK(r.backupError == SaveError::None);
        CHECK(fb.simTick == 1000ull);
        CHECK(fb.player.floorNumber == 6);
        CHECK(fb.player.hp == 95);
        CHECK(fb.kills == 3u);
    }

    const std::uint8_t partial[12] = {0x47, 0x48, 0x32, 0x53, 1, 2, 3, 4, 5, 6, 7, 8};
    CHECK(run_cycle_test::overwrite_raw_bytes(primaryPath, partial, sizeof(partial)));
    {
        RunCycleState rc{};
        run_cycle_init(rc, true);
        SaveState fb{};
        SlotReadResult r{};
        CHECK(run_cycle_continue(rc, slot.runPath.c_str(), fb, &r));
        CHECK(r.ok);
        CHECK(r.source == SlotReadSource::Backup);
        CHECK(r.primaryError == SaveError::TooShort);
        CHECK(rc.phase == RunPhase::Playing);
        CHECK(fb.simTick == 1000ull);
    }

    std::filesystem::remove(primaryPath, ec);
    CHECK(run_cycle_slot_has_valid(slot.runPath.c_str()));
    {
        SaveState fb{};
        const SlotReadResult r = run_cycle_slot_read(slot.runPath.c_str(), fb);
        CHECK(r.ok);
        CHECK(r.source == SlotReadSource::Backup);
        CHECK(r.primaryMissing);
        CHECK(fb.simTick == 1000ull);
    }

    CHECK(run_cycle_test::overwrite_raw_bytes(primaryPath, partial, sizeof(partial)));
    const SaveState gen3 = run_cycle_test::make_run_snap(3000ull, 2, 60, 11u, sampleItem, 9u);
    CHECK(run_cycle_slot_write(slot.runPath.c_str(), gen3));
    {
        SaveState ok3{};
        const SlotReadResult r = run_cycle_slot_read(slot.runPath.c_str(), ok3);
        CHECK(r.ok);
        CHECK(r.source == SlotReadSource::Primary);
        CHECK(ok3.simTick == 3000ull);
    }
    CHECK(run_cycle_test::overwrite_raw_bytes(primaryPath, partial, sizeof(partial)));
    {
        SaveState fb{};
        const SlotReadResult r = run_cycle_slot_read(slot.runPath.c_str(), fb);
        CHECK(r.ok);
        CHECK(r.source == SlotReadSource::Backup);
        CHECK(fb.simTick == 1000ull);
    }

    CHECK(run_cycle_test::overwrite_raw_bytes(bakPath, partial, sizeof(partial)));
    {
        SaveState untouched = run_cycle_test::make_run_snap(777ull, 5, 55, 1u, kInvalidItem, 0u);
        RunCycleState rc{};
        run_cycle_init(rc, true);
        SlotReadResult r{};
        CHECK(!run_cycle_continue(rc, slot.runPath.c_str(), untouched, &r));
        CHECK(!r.ok);
        CHECK(r.source == SlotReadSource::None);
        CHECK(rc.hasValidAutosave == 0u);
        CHECK(rc.phase == RunPhase::Menu);
        CHECK(untouched.simTick == 777ull);
    }
}

static void test_run_cycle_new_run_wipes_slot_cleanly() {
    run_cycle_test::TempSlotDir slot("gh2_rc_wipe_slot");
    const std::filesystem::path primaryPath = slot.dir / "run.sav";
    const std::filesystem::path bakPath = slot.dir / "run.sav.bak";
    const std::filesystem::path tmpPath = slot.dir / "run.sav.tmp";
    const ItemId sampleItem = run_cycle_test::find_stackable_item(10u);

    const SaveState gen1 = run_cycle_test::make_run_snap(500ull, 6, 90, 4u, sampleItem, 2u);
    const SaveState gen2 = run_cycle_test::make_run_snap(900ull, 3, 70, 9u, sampleItem, 6u);
    CHECK(run_cycle_slot_write(slot.runPath.c_str(), gen1));
    CHECK(run_cycle_slot_write(slot.runPath.c_str(), gen2));
    const std::uint8_t stray[4] = {1, 2, 3, 4};
    CHECK(run_cycle_test::overwrite_raw_bytes(tmpPath, stray, sizeof(stray)));
    CHECK(run_cycle_slot_has_valid(slot.runPath.c_str()));

    RunCycleState rc{};
    run_cycle_init(rc, true);
    CHECK(run_cycle_sync_slot(rc, slot.runPath.c_str()));
    CHECK(run_cycle_can_continue(rc));

    CHECK(run_cycle_start_new(rc, 6, 0ull, slot.runPath.c_str()));
    std::error_code ec;
    CHECK(!std::filesystem::exists(primaryPath, ec));
    CHECK(!std::filesystem::exists(bakPath, ec));
    CHECK(!std::filesystem::exists(tmpPath, ec));
    CHECK(!run_cycle_slot_has_valid(slot.runPath.c_str()));
    CHECK(rc.phase == RunPhase::Playing);
    CHECK(rc.hasValidAutosave == 0u);
    CHECK(rc.autosaveCount == 0u);
    CHECK(rc.deathCount == 0u);
    CHECK(rc.debouncedCount == 0u);
    CHECK(rc.pendingAutosave == 1u);
    CHECK(rc.pendingTrigger == AutosaveTrigger::FloorEntry);

    const SaveState fresh = run_cycle_test::make_run_snap(0ull, 6, 100, 0u, kInvalidItem, 0u);
    CHECK(run_cycle_flush_autosave(rc, fresh, slot.runPath.c_str()));
    SaveState loaded{};
    const SlotReadResult r = run_cycle_slot_read(slot.runPath.c_str(), loaded);
    CHECK(r.ok);
    CHECK(r.source == SlotReadSource::Primary);
    CHECK(loaded.simTick == 0ull);
    CHECK(loaded.player.floorNumber == 6);
    CHECK(loaded.kills == 0u);
}

static void test_run_cycle_sync_and_backward_tick() {
    run_cycle_test::TempSlotDir slot("gh2_rc_sync_slot");
    const ItemId sampleItem = run_cycle_test::find_stackable_item(10u);
    const SaveState snap = run_cycle_test::make_run_snap(5000ull, 2, 82, 12u, sampleItem, 1u);
    CHECK(run_cycle_slot_write(slot.runPath.c_str(), snap));

    RunCycleState rc{};
    run_cycle_init(rc, false);
    CHECK(!run_cycle_can_continue(rc));
    CHECK(run_cycle_sync_slot(rc, slot.runPath.c_str()));
    CHECK(run_cycle_can_continue(rc));

    CHECK(run_cycle_mark_continued(rc, 2, 5000ull));
    CHECK(rc.phase == RunPhase::Playing);
    CHECK(rc.activeFloor == 2);
    CHECK(rc.lastAutosaveTick == 5000ull);

    CHECK(run_cycle_request_autosave(rc, AutosaveTrigger::ShiftOrSleep, 2, 5000ull));
    CHECK(run_cycle_flush_autosave(rc, snap, slot.runPath.c_str()));
    CHECK(run_cycle_request_autosave(rc, AutosaveTrigger::ShiftOrSleep, 2, 100ull));
    CHECK(rc.pendingAutosave == 1u);
}

static void test_run_cycle_all() {
    test_run_cycle_four_triggers_and_debounce();
    test_run_cycle_death_before_first_lift_preserves_run();
    test_run_cycle_corrupt_primary_falls_back_to_bak();
    test_run_cycle_new_run_wipes_slot_cleanly();
    test_run_cycle_sync_and_backward_tick();
}
