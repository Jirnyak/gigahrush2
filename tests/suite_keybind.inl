#include "game/anomaly_runner.h"
#include "game/console.h"
#include "game/elevator.h"
#include "game/fast_travel.h"
#include "game/gamepad.h"
#include "game/keybind.h"
#include "game/macro_sim.h"
#include "game/network.h"

static void test_keybind_registry_rules() {
    KeybindTable t;
    CHECK(t.add({"probe", "help", 10, 0}));
    // Duplicate action: refused, first registration wins.
    CHECK(!t.add({"probe", "quit", 11, 0}));
    CHECK(t.count() == 1);
    CHECK(!t.add({"", "help", 12, 0})); // no action name
    CHECK(t.find("probe") != nullptr);
    CHECK(t.find("absent") == nullptr);
    CHECK(t.find("probe")->scancode == 10);

    // The default set registers clean and stays clean when a colliding row is
    // added later — this line goes red instead.
    KeybindTable defaults;
    CHECK(keybind_register_defaults(defaults));
    CHECK(defaults.find("fly") != nullptr);
    CHECK(defaults.find("menu") != nullptr);
    CHECK(defaults.find("jump") != nullptr);
    CHECK(defaults.find("interact") != nullptr);
    CHECK(defaults.find("relief") != nullptr &&
          defaults.find("relief")->scancode == scan::kP);
    CHECK(defaults.find("attr_str") == nullptr);
    CHECK(defaults.find("attr_agi") == nullptr);
    CHECK(defaults.find("attr_int") == nullptr);
    CHECK(defaults.find("floor_up") == nullptr);
    CHECK(defaults.find("floor_down") == nullptr);
    CHECK(defaults.find("elevator") == nullptr);
    CHECK(defaults.find("heal") == nullptr);
    CHECK(defaults.find("eat") == nullptr);
    CHECK(defaults.find("drink") == nullptr);
    CHECK(defaults.find("possess") == nullptr);
    CHECK(defaults.find("grenade") == nullptr);
    CHECK(defaults.find("craft") == nullptr);
    CHECK(defaults.find("scrap") == nullptr);
    // ...и интеракция не делит клавишу ни с чем.
    CHECK(defaults.find("fly_ascend") != nullptr); // ось полёта жива
    CHECK(defaults.conflicts("interact") == 0);
}

static void test_keybind_defaults_resolve_in_console() {
    Console con;
    CHECK(console_register_defaults(con));
    KeybindTable t;
    CHECK(keybind_register_defaults(t));
    for (std::size_t i = 0; i < t.count(); ++i) {
        const KeyBind& b = t.at(i);
        if (!b.command[0]) continue; // held axis row, never dispatched
        char name[64];
        std::size_t n = 0;
        for (const char* p = b.command;
             *p && *p != ' ' && n + 1 < sizeof name; ++p)
            name[n++] = *p;
        name[n] = '\0';
        CHECK(con.find(name) != nullptr);
    }
}

static void test_keybind_scancode_dispatch() {
    KeybindTable t;
    CHECK(keybind_register_defaults(t));
    CHECK(t.find_scancode(scan::kQ) == nullptr);
    CHECK(t.find_scancode(scan::kE) == nullptr);
    const KeyBind* fKey = t.find_scancode(scan::kF);
    CHECK(fKey != nullptr);
    CHECK(std::strcmp(fKey->action, "interact") == 0);
    // W is only an axis row — no command to dispatch.
    CHECK(t.find_scancode(scan::kW) == nullptr);
    // A key nothing is bound to.
    CHECK(t.find_scancode(200) == nullptr);
    // The dual use above is by design, not a conflict; two COMMAND rows on one
    // key would be.
    CHECK(t.conflicts("interact") == 0);
    CHECK(t.rebind("inventory", scan::kF));
    CHECK(t.conflicts("interact") == 1);
    CHECK(t.conflicts("inventory") == 1);
}

static void test_keybind_rebind_bounds() {
    KeybindTable t;
    CHECK(keybind_register_defaults(t));
    CHECK(t.rebind("fly", scan::kV));
    CHECK(t.find("fly")->scancode == scan::kV);
    CHECK(!t.rebind("absent", scan::kV));
    // Out-of-range scancodes are refused — a corrupt file must never index the
    // keyboard-state array out of bounds ([keybind.h] kScancodeCount).
    CHECK(!t.rebind("fly", kScancodeCount));
    CHECK(!t.rebind("fly", 0xFFFFu));
    CHECK(t.find("fly")->scancode == scan::kV); // untouched by the refusals
}

static void test_keybind_serialize_roundtrip() {
    KeybindTable a;
    CHECK(keybind_register_defaults(a));
    CHECK(a.rebind("fly", scan::kV));
    CHECK(a.rebind("jump", scan::kLCtrl));

    char text[4096];
    const std::size_t n = a.serialize(text, sizeof text);
    CHECK(n > 0);
    CHECK(text[n] == '\0');

    // A fresh default table + the serialized text = the mutated table.
    KeybindTable b;
    CHECK(keybind_register_defaults(b));
    const std::uint32_t applied = b.parse(text);
    CHECK(applied == static_cast<std::uint32_t>(b.count()));
    CHECK(b.find("fly")->scancode == scan::kV);
    CHECK(b.find("jump")->scancode == scan::kLCtrl);

    // Unknown actions, comments and garbage are skipped, never invented.
    KeybindTable c;
    CHECK(keybind_register_defaults(c));
    const std::size_t before = c.count();
    CHECK(c.parse("# comment\nbind no_such_action 30\nnot a bind line\n"
                  "bind fly 999999\nbind fly 5\n") == 1);
    CHECK(c.count() == before);
    CHECK(c.find("no_such_action") == nullptr);
    CHECK(c.find("fly")->scancode == 5);
}

static void test_keybind_move_binds() {
    KeybindTable t;
    CHECK(keybind_register_defaults(t));
    MoveBinds m = keybind_move_binds(t);
    CHECK(m.fwd == scan::kW);
    CHECK(m.back == scan::kS);
    CHECK(m.left == scan::kA);
    CHECK(m.right == scan::kD);
    CHECK(m.up == scan::kE);
    CHECK(m.down == scan::kQ);
    CHECK(m.downAlt == scan::kLCtrl);
    CHECK(m.jump == scan::kSpace);
    // A rebound axis row flows through; a missing row falls back to defaults.
    CHECK(t.rebind("move_fwd", scan::kT));
    CHECK(keybind_move_binds(t).fwd == scan::kT);
    KeybindTable empty;
    CHECK(keybind_move_binds(empty).fwd == scan::kW);
}

static void test_keybind_hardening() {
    KeybindTable t;
    CHECK(!t.add({"bad_sc", "help", kScancodeCount, 0}));
    CHECK(t.add({"null_cmd", nullptr, scan::kG, 0}));
    CHECK(t.find("null_cmd")->command != nullptr &&
          t.find("null_cmd")->command[0] == '\0');
    CHECK(t.find_scancode(scan::kG) == nullptr);

    KeybindTable d;
    CHECK(keybind_register_defaults(d));
    CHECK(d.find_scancode(0) == nullptr);
    CHECK(d.rebind("relief", 0));
    CHECK(d.conflicts("fly") == 0);
    CHECK(d.conflicts("relief") == 0);
    CHECK(d.find_scancode(0) == nullptr);

    char small[32];
    const std::size_t sn = d.serialize(small, sizeof small);
    CHECK(sn > 0 && sn < sizeof small);
    CHECK(small[sn] == '\0');
    CHECK(small[sn - 1] == '\n');

    KeybindTable p;
    CHECK(keybind_register_defaults(p));
    CHECK(p.parse("  # lead\r\n  bind fly 25\r\nbind fly -1\r\n"
                  "bind fly 5junk\r\nbind jump 44  \r\n") == 2);
    CHECK(p.find("fly")->scancode == 25);
    CHECK(p.find("jump")->scancode == 44);
}

static void test_console_probes() {
    Console con;
    CHECK(console_register_defaults(con));
    CHECK(con.find("macro") != nullptr);
    CHECK(con.find("anomaly") != nullptr);
    CHECK(con.find("net") != nullptr);
    CHECK(con.find("lift_time") != nullptr);

    ConsoleContext ctx{};
    ctx.currentFloor = 5;
    ctx.tick = 100;
    char out[512] = {};
    char out2[512] = {};

    CHECK(con.exec(ctx, "macro 4194304", out, sizeof out));
    CHECK(std::strstr(out, "yr=1") != nullptr);
    CHECK(!con.exec(ctx, "macro -5", out, sizeof out));

    NpcPool pool;
    MacroSim msim;
    msim.init();
    ctx.pool = &pool;
    ctx.macro = &msim;
    CHECK(con.exec(ctx, "macro", out, sizeof out));
    CHECK(std::strstr(out, "[macro] cal=Y") != nullptr);

    CHECK(con.exec(ctx, "anomaly 5 100 42", out, sizeof out));
    CHECK(con.exec(ctx, "anomaly 5 100 42", out2, sizeof out2));
    CHECK(std::strcmp(out, out2) == 0);
    const SlabTrainSample sample =
        slab_train_sample(42u, 5, 100u, regime_frame(GravityRegime::NegZ));
    int hx = 0, hy = 0, hz = 0;
    slab_train_cell_at(sample.route, sample.headCell, hx, hy, hz);
    char expectedHead[48];
    std::snprintf(expectedHead, sizeof expectedHead, "head=(%d,%d,%d)", hx, hy, hz);
    CHECK(std::strstr(out, expectedHead) != nullptr);
    CHECK(!con.exec(ctx, "anomaly bad", out, sizeof out));

    CHECK(con.exec(ctx, "net", out, sizeof out));
    CHECK(std::strstr(out, "power(") != nullptr && std::strstr(out, "vent(") != nullptr);
    CHECK(con.exec(ctx, "net water", out, sizeof out));
    CHECK(std::strstr(out, "net water:") != nullptr);
    CHECK(!con.exec(ctx, "net bogus", out, sizeof out));
    const char* comps[8] = {};
    CHECK(con.complete(ctx, "net p", comps, 8) == 1 &&
          std::strcmp(comps[0], "power") == 0);

    MacroGrid grid;
    grid.fill_cell(4, 4, 4, network_domain_route_mat(NetworkDomain::Power));
    NetworkTopology topo;
    network_add_route_cell(topo, NetworkDomain::Power, 4, 4, 4);
    (void)network_add_source(topo, NetworkDomain::Power, 4, 4, 4);
    NetworkField nf;
    bake_network_field(topo, grid, nf);
    ctx.network = &nf;
    CHECK(con.exec(ctx, "net", out, sizeof out));
    char expectedEpoch[32];
    std::snprintf(expectedEpoch, sizeof expectedEpoch, "epoch=%llu",
                  static_cast<unsigned long long>(nf.epoch));
    CHECK(nf.epoch >= 1u && std::strstr(out, expectedEpoch) != nullptr &&
          std::strstr(out, "power=1") != nullptr);

    FloorRegistry freg;
    freg.assign(0, 1);
    freg.assign(5, 2);
    ctx.floors = &freg;
    CHECK(con.exec(ctx, "lift_time 0 5", out, sizeof out));
    char expectedLift[64];
    std::snprintf(expectedLift, sizeof expectedLift, "%u ms (%u ticks",
                  elevator_ride_ms(0, 5), elevator_ride_ticks(0, 5));
    CHECK(std::strstr(out, expectedLift) != nullptr);
    CHECK(con.exec(ctx, "lift_time 3 3", out, sizeof out));
    CHECK(std::strstr(out, "0 ms (0 ticks") != nullptr);
    CHECK(!con.exec(ctx, "lift_time 0", out, sizeof out));
    CHECK(!con.exec(ctx, "lift_time 0 nope", out, sizeof out));
    CHECK(con.complete(ctx, "lift_time 0 ", comps, 8) >= 2);
}

static void test_fast_travel_and_gamepad_edges() {
    CHECK(lift_axis_of(-1) == -1);
    CHECK(lift_axis_of(kLatticeDim) == -1);
    CHECK(lift_axis_of(1) == -1 && lift_axis_of(0) == 0);

    std::uint8_t hx = 0, hy = 0;
    fast_hub_cell(0, hx, hy);
    CHECK(fast_hub_at(static_cast<int>(hx) - kMacroDim,
                      static_cast<int>(hy) + kMacroDim) == 0);
    CHECK(fast_hub_near(static_cast<int>(hx) + kFastShaftR,
                        static_cast<int>(hy) - kFastShaftR) == 0);
    CHECK(fast_hub_near(static_cast<int>(hx) + kFastShaftR + 1,
                        static_cast<int>(hy)) == -1);

    std::uint8_t unchangedX = 77, unchangedY = 88;
    fast_hub_cell(-1, unchangedX, unchangedY);
    CHECK(unchangedX == 77 && unchangedY == 88);

    FastTravelState ft;
    ft.unlock(5);
    ft.unlock(kMinFloor - 1);
    ft.unlock(kMaxFloor + 1);
    CHECK(!ft.unlocked(kMinFloor - 1) && !ft.unlocked(kMaxFloor + 1));
    CHECK(ft.unlocked_count() == 1);

    FloorRegistry freg;
    freg.assign(0, 1);
    freg.assign(5, 2);
    CHECK(fast_travel_gate(ft, freg, 0, 5, hx, hy, nullptr) == FastTravelGate::Ok);

    CHECK(gamepad_deadzone(std::nanf(""), kStickDeadzone) == 0.0f);
    CHECK(gamepad_deadzone(0.10f, kStickDeadzone) == 0.0f);
    CHECK(gamepad_deadzone(-1.0f, kStickDeadzone) == -1.0f);
    CHECK(gamepad_deadzone(1.5f, kStickDeadzone) == 1.0f);

    GamepadAxes ax{};
    ax.ascend = true;
    ax.triggerL = kTriggerThreshold;
    ax.triggerR = 0.8f;
    const GamepadIntent walkIntent = gamepad_fold(ax, false, 2.0f, 0.008f);
    const GamepadIntent flyIntent = gamepad_fold(ax, true, 2.0f, 0.008f);
    CHECK(walkIntent.wishDir.z == 0.0f && flyIntent.wishDir.z == 1.0f);
    CHECK(!walkIntent.handL && flyIntent.handR);
}

static void test_keybind_all() {
    test_keybind_registry_rules();
    test_keybind_defaults_resolve_in_console();
    test_keybind_scancode_dispatch();
    test_keybind_rebind_bounds();
    test_keybind_serialize_roundtrip();
    test_keybind_move_binds();
    test_keybind_hardening();
    test_console_probes();
    test_fast_travel_and_gamepad_edges();
}
