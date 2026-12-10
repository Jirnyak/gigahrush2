#include "game/console.h"

#include <algorithm>
#include <cinttypes>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ecs/components.h"
#include "game/anomaly_runner.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/elevator.h"
#include "game/macro_sim.h"
#include "game/needs.h"
#include "game/needs_step.h"
#include "game/network.h"
#include "game/faction.h"
#include "game/floor_catalog.h"
#include "game/floor_stream.h"
#include "game/population.h"
#include "game/save.h"
#include "game/embody.h"
#include "game/fast_travel.h"
#include "game/floor_crates.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/growth.h"
#include "game/look.h"
#include "game/loot.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/npc_pool.h"
#include "game/body_pose.h"
#include "game/prop_system.h"
#include "game/prop_table.h"
#include "game/rpg.h"
#include "sim/camera.h"
#include "sim/physics.h"
#include "sim/rigid.h"
#include "core/rng.h"
#include "core/text.h"
#include "core/wrap.h"
#include "world/anchor.h"
#include "world/los.h"
#include "world/material_props.h"
#include "world/surface.h"
#include "world/materials.h"
#include "world/types.h"


namespace giga::game {

namespace {

void put(char* out, std::size_t cap, const char* msg) {
    if (!out || cap == 0) return;
    std::snprintf(out, cap, "%s", msg);
}

bool parse_i32(const char* s, int& out) {
    if (!s || !*s) return false;
    char* end = nullptr;
    const long long v = std::strtoll(s, &end, 10);
    if (end == s || (end && *end) || v < INT_MIN || v > INT_MAX) return false;
    out = static_cast<int>(v);
    return true;
}

bool parse_u64(const char* s, std::uint64_t& out) {
    if (!s || *s < '0' || *s > '9') return false;
    std::uint64_t acc = 0;
    for (const char* p = s; *p; ++p) {
        if (*p < '0' || *p > '9') return false;
        const std::uint64_t d = static_cast<std::uint64_t>(*p - '0');
        if (acc > (UINT64_MAX - d) / 10u) return false;
        acc = acc * 10u + d;
    }
    out = acc;
    return true;
}

bool parse_u32(const char* s, std::uint32_t& out) {
    std::uint64_t v = 0;
    if (!parse_u64(s, v) || v > UINT32_MAX) return false;
    out = static_cast<std::uint32_t>(v);
    return true;
}

} // namespace

// Declared in mob_table.h; here because mob_table.cpp is generated and must
// stay hand-edit-free. Linear over 69 rows, runs on a typed command only.
MobKind mob_kind_from_token(const char* token) {
    if (!token || !*token) return MobKind::Count;
    for (std::size_t i = 0; i < kMobKindCount; ++i)
        if (text_eq(token, kMobTokens[i])) return static_cast<MobKind>(i);
    return MobKind::Count;
}

bool Console::add(const ConsoleCommand& cmd) {
    if (!cmd.name || !*cmd.name || !cmd.run) return false;
    if (count_ >= kMaxCommands) return false;
    if (find(cmd.name)) return false; // first registration wins, duplicate is loud
    commands_[count_++] = cmd;
    return true;
}

const ConsoleCommand* Console::find(const char* name) const {
    if (!name) return nullptr;
    for (std::size_t i = 0; i < count_; ++i)
        if (text_eq(commands_[i].name, name)) return &commands_[i];
    return nullptr;
}

bool Console::exec(ConsoleContext& ctx, const char* line, char* out,
                   std::size_t cap) {
    put(out, cap, "");
    if (!line) return false;

    // Tokenize a bounded copy in place. No quoting: arguments are table tokens
    // and numbers by design, and a fixed buffer keeps exec allocation-free.
    char buf[256];
    std::snprintf(buf, sizeof buf, "%s", line);

    const char* argv[kConsoleMaxArgs];
    int argc = 0;
    for (char* p = buf; *p && argc < static_cast<int>(kConsoleMaxArgs);) {
        while (*p == ' ' || *p == '\t') ++p;
        if (!*p) break;
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') ++p;
        if (*p) *p++ = '\0';
    }
    if (argc == 0) {
        put(out, cap, "(empty)");
        return false;
    }

    const ConsoleCommand* cmd = find(argv[0]);
    bool ok = false;
    if (!cmd) {
        if (out && cap)
            std::snprintf(out, cap, "unknown command '%s' — see `help`", argv[0]);
    } else {
        ok = cmd->run(ctx, argc, argv, out, cap);
    }
    std::fprintf(stderr, "[konsol] t=%" PRIu64 " %s > %s | %s\n",
                 ctx.tick, ok ? "ok" : "ERR", line,
                 out && cap ? out : "");
    return ok;
}

std::uint32_t Console::complete(const ConsoleContext& ctx, const char* line,
                                const char** out, std::uint32_t cap) const {
    if (!line || !out || cap == 0) return 0;

    // Split "everything before the word being typed" from that word. A line
    // ending in a space starts a fresh (empty-prefix) word.
    const char* wordStart = line;
    int wordsBefore = 0;
    bool inWord = false;
    for (const char* p = line; *p; ++p) {
        if (*p == ' ' || *p == '\t') {
            if (inWord) ++wordsBefore;
            inWord = false;
        } else {
            if (!inWord) wordStart = p;
            inWord = true;
        }
    }
    if (!inWord) wordStart = line + std::strlen(line); // fresh word, empty prefix

    if (wordsBefore == 0) { // completing the command name itself
        std::uint32_t n = 0;
        for (std::size_t i = 0; i < count_ && n < cap; ++i)
            if (text_starts(commands_[i].name, wordStart)) out[n++] = commands_[i].name;
        return n;
    }

    // Completing an argument: the command is the first word.
    char name[64];
    std::size_t len = 0;
    for (const char* p = line; *p && *p != ' ' && *p != '\t' && len + 1 < sizeof name; ++p)
        name[len++] = *p;
    name[len] = '\0';
    const ConsoleCommand* cmd = find(name);
    if (!cmd || !cmd->complete) return 0;
    return cmd->complete(ctx, wordsBefore, wordStart, out, cap);
}

namespace {

bool cmd_help(ConsoleContext&, int, const char* const*, char* out,
              std::size_t cap) {
    // The overlay prints per-command usage from the registry itself; this row
    // only has to say so, keeping help output in ONE place (the table).
    put(out, cap, "commands are listed below — <> required, [] optional");
    return true;
}

bool cmd_spawn(ConsoleContext& ctx, int argc, const char* const* argv,
               char* out, std::size_t cap) {
    if (argc < 2) {
        put(out, cap, "usage: spawn <mob> [count] — Tab lists mob tokens");
        return false;
    }
    if (!ctx.ecs || ctx.player == entt::null || !ctx.ecs->valid(ctx.player)) {
        put(out, cap, "spawn: no live player to spawn beside");
        return false;
    }
    const MobKind kind = mob_kind_from_token(argv[1]);
    if (kind == MobKind::Count) {
        if (out && cap)
            std::snprintf(out, cap, "spawn: unknown mob '%s' — Tab lists tokens",
                          argv[1]);
        return false;
    }
    long count = argc >= 3 ? std::strtol(argv[2], nullptr, 10) : 1;
    if (count < 1) count = 1;
    if (count > 64) count = 64; // one command must not detonate the frame
    const auto& tr = ctx.ecs->get<Transform>(ctx.player);
    const int cx = static_cast<int>(tr.pos.x / kCellSize);
    const int cy = static_cast<int>(tr.pos.y / kCellSize);
    const int cz = static_cast<int>(tr.pos.z / kCellSize); // the caller's storey
    const std::uint8_t level =
        static_cast<std::uint8_t>(floor_mob_tier(ctx.currentFloor));
    std::uint32_t spawned = 0;
    for (long i = 0; i < count; ++i) {
        // Ring the player at 2..3 cells so a crowd does not stack in one column.
        const int dx = 2 + static_cast<int>(i % 2);
        const int dy = static_cast<int>(i % 5) - 2;
        const Entity e = spawn_mob_at(
            *ctx.ecs, tr.layer, kind, level, wrap_macro(cx + dx),
            wrap_macro(cy + dy), wrap_macro(cz),
            static_cast<std::uint32_t>(i) * 0x9e3779b9u + 1u, ctx.tick);
        if (e != entt::null) ++spawned;
    }
    if (out && cap)
        std::snprintf(out, cap, "spawned %u x %s (%s) at L%u", spawned,
                      mob_token(kind), mob_name(kind), level);
    return spawned > 0;
}

std::uint32_t complete_spawn(const ConsoleContext&, int argIndex,
                             const char* prefix, const char** out,
                             std::uint32_t cap) {
    if (argIndex != 1) return 0; // count completes to nothing
    std::uint32_t n = 0;
    for (std::size_t i = 0; i < kMobKindCount && n < cap; ++i)
        if (text_starts(kMobTokens[i], prefix)) out[n++] = kMobTokens[i];
    return n;
}

bool cmd_god(ConsoleContext& ctx, int, const char* const*, char* out,
             std::size_t cap) {
    if (!ctx.ecs || ctx.player == entt::null || !ctx.ecs->valid(ctx.player)) {
        put(out, cap, "god: no live player");
        return false;
    }
    const bool on = ctx.godWanted != nullptr
                        ? !*ctx.godWanted
                        : !ctx.ecs->all_of<GodMode>(ctx.player);
    if (ctx.godWanted != nullptr) *ctx.godWanted = on;
    if (on) {
        ctx.ecs->emplace_or_replace<GodMode>(ctx.player);
        put(out, cap, "god ON");
    } else {
        ctx.ecs->remove<GodMode>(ctx.player);
        put(out, cap, "god OFF");
    }
    return true;
}

bool cmd_noclip(ConsoleContext& ctx, int, const char* const*, char* out,
                std::size_t cap) {
    if (!ctx.ecs || ctx.player == entt::null || !ctx.ecs->valid(ctx.player)) {
        put(out, cap, "noclip: no live player");
        return false;
    }
    const bool on = !ctx.ecs->all_of<NoClip>(ctx.player);
    if (on)
        ctx.ecs->emplace<NoClip>(ctx.player);
    else
        ctx.ecs->remove<NoClip>(ctx.player);
    // Fly follows noclip: a wall-phasing walker would fall through the world.
    if (auto* ctl = ctx.ecs->try_get<Controller>(ctx.player)) ctl->fly = on;
    put(out, cap, on ? "noclip ON (fly)" : "noclip OFF (walk)");
    return true;
}

bool cmd_teleport(ConsoleContext& ctx, int argc, const char* const* argv,
                  char* out, std::size_t cap) {
    if (argc < 2) {
        put(out, cap, "usage: teleport <floor> — Tab lists registered floors");
        return false;
    }
    if (!ctx.floors) {
        put(out, cap, "teleport: no floor registry wired");
        return false;
    }
    char* end = nullptr;
    const long f = std::strtol(argv[1], &end, 10);
    if (end == argv[1] || (end && *end)) {
        if (out && cap)
            std::snprintf(out, cap, "teleport: '%s' is not a floor number", argv[1]);
        return false;
    }
    const int floor = static_cast<int>(f);
    if (ctx.floors->module_at(floor) == kInvalidModule) {
        if (out && cap)
            std::snprintf(out, cap,
                          "teleport: floor %d is not registered — Tab lists them",
                          floor);
        return false;
    }
    if (floor == ctx.currentFloor) {
        put(out, cap, "teleport: already there");
        return true;
    }
    // A REQUEST, not a mutation: the app rides the streamer at its safe point
    // in the frame ([console.h] client proposes, server disposes).
    ctx.requestFloor = floor;
    if (out && cap) std::snprintf(out, cap, "teleporting to floor %d...", floor);
    return true;
}

std::uint32_t complete_teleport(const ConsoleContext& ctx, int argIndex,
                                const char* prefix, const char** out,
                                std::uint32_t cap) {
    if (argIndex != 1 || !ctx.floors) return 0;
    static char scratch[kFloorSlots][8];
    std::uint32_t n = 0;
    for (int f = kMinFloor; f <= kMaxFloor && n < cap && n < kFloorSlots; ++f) {
        if (ctx.floors->module_at(f) == kInvalidModule) continue;
        std::snprintf(scratch[n], sizeof scratch[n], "%d", f);
        if (!text_starts(scratch[n], prefix)) continue;
        out[n] = scratch[n];
        ++n;
    }
    return n;
}

struct RequestRow {
    const char* name;
    const char* help;
    ConsoleRequest req;
};

constexpr RequestRow kRequestRows[] = {
    {"menu", "toggle the pause menu", ConsoleRequest::Menu},
    {"quit", "quit to desktop", ConsoleRequest::Quit},
    {"hud", "toggle the debug panel", ConsoleRequest::Hud},
    {"console", "toggle this console", ConsoleRequest::Console},
    {"mouselook", "toggle mouse look", ConsoleRequest::Mouselook},
    {"fly", "toggle fly mode", ConsoleRequest::Fly},
    {"save", "save the run", ConsoleRequest::Save},
    {"load", "load the saved run", ConsoleRequest::Load},
    {"relief", "relieve bladder and bowel here (a deed, takes time)", ConsoleRequest::Relief},
    {"door", "work the nearest door", ConsoleRequest::Door},
    {"interact", "take the offered job / use what is in front",
     ConsoleRequest::Interact},
    {"grenade", "pull the pin on the best grenade carried", ConsoleRequest::Throw},
    {"elevator", "toggle the elevator menu (stand in a shaft)",
     ConsoleRequest::Elevator},
    {"craft", "toggle the crafting window", ConsoleRequest::Craft},
    {"journal", "toggle the desire journal", ConsoleRequest::Journal},
    {"inventory", "toggle the inventory grid", ConsoleRequest::Inventory},
    {"sbs", "toggle Side-by-Side 3D (two images, NO head tracking)",
     ConsoleRequest::Stereo3d},
};

bool cmd_attr(ConsoleContext& ctx, int argc, const char* const* argv,
              char* out, std::size_t cap) {
    if (!out || cap == 0) return false;
    RpgStats* rs = ctx.ecs != nullptr && ctx.ecs->valid(ctx.player)
                       ? ctx.ecs->try_get<RpgStats>(ctx.player)
                       : nullptr;
    if (rs == nullptr) {
        std::snprintf(out, cap, "attr: у носителя камеры нет листа");
        return false;
    }
    std::size_t a = kAttrCount;
    if (argc >= 2 && argv[1] != nullptr)
        for (std::size_t i = 0; i < kAttrCount; ++i)
            if (text_eq(argv[1], kAttrTag[i])) a = i;
    if (a == kAttrCount) {
        int at = std::snprintf(out, cap, "очков %u:", rs->attrPoints);
        for (std::size_t i = 0; i < kAttrCount && at > 0 && static_cast<std::size_t>(at) < cap; ++i)
            at += std::snprintf(out + at, cap - static_cast<std::size_t>(at), " %s %u",
                                kAttrTag[i], rs->attr[i]);
        return argc < 2;
    }
    std::int16_t* hp = nullptr;
    std::int16_t* maxHp = nullptr;
    if (const auto* nr = ctx.ecs->try_get<NpcRef>(ctx.player);
        nr != nullptr && ctx.pool != nullptr && ctx.pool->valid(nr->id)) {
        hp = &ctx.pool->hp(nr->id);
        maxHp = &ctx.pool->max_hp(nr->id);
    }
    const bool ok = spend_attr_point(*rs, static_cast<Attr>(a), hp, maxHp);
    std::snprintf(out, cap, "attr %s: %s, теперь %u, очков %u, HP %u, пси %u/%u", kAttrTag[a],
                  ok ? "+1" : "отказ: очков нет или потолок", rs->attr[a], rs->attrPoints,
                  maxHp != nullptr && *maxHp > 0 ? static_cast<std::uint32_t>(*maxHp) : 0u,
                  rs->psi, max_psi(*rs));
    return ok;
}

std::uint32_t complete_attr(const ConsoleContext&,
                            int argIndex, const char* prefix,
                            const char** out, std::uint32_t cap) {
    if (argIndex != 1 || !out || cap == 0) return 0;
    std::uint32_t n = 0;
    for (const char* o : kAttrTag) {
        if (!text_starts(o, prefix)) continue;
        if (n >= cap) break;
        out[n++] = o;
    }
    return n;
}

bool cmd_perk(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
              std::size_t cap) {
    if (!out || cap == 0) return false;
    RpgStats* rs = ctx.ecs != nullptr && ctx.ecs->valid(ctx.player)
                       ? ctx.ecs->try_get<RpgStats>(ctx.player)
                       : nullptr;
    if (rs == nullptr) {
        std::snprintf(out, cap, "perk: у носителя камеры нет листа");
        return false;
    }
    const PerkMask allowed = perks_allowed({.view = ctx.cond, .self = ctx.player});
    if (argc < 2 || !argv[1] || !argv[1][0]) {
        int at = std::snprintf(out, cap, "очков %u:", perk_points(*rs));
        for (PerkId p = 0; p < kPerkCount && at > 0 && static_cast<std::size_t>(at) < cap; ++p) {
            const bool gate = !has_perk(*rs, p) && !perk_in(allowed, p);
            at += std::snprintf(out + at, cap - static_cast<std::size_t>(at), " %s%s (%s%s%s)",
                                has_perk(*rs, p) ? "+" : "", kPerkIds[p], kPerkNames[p],
                                gate ? "; нужно " : "",
                                gate ? kCondIds[kPerkTable[p].need] : "");
        }
        return true;
    }
    for (PerkId p = 0; p < kPerkCount; ++p) {
        if (!text_eq(argv[1], kPerkIds[p])) continue;
        const bool gate = !has_perk(*rs, p) && !perk_in(allowed, p);
        const bool ok = take_perk(*rs, p, allowed);
        const char* why = ok     ? "взят"
                          : gate ? "отказ: условие ложно"
                                 : "отказ: очков нет, уже взят или нет ранга";
        std::snprintf(out, cap, "perk %s: %s%s%s, очков %u", kPerkIds[p], why,
                      gate ? " — " : "", gate ? kCondIds[kPerkTable[p].need] : "",
                      perk_points(*rs));
        return ok;
    }
    std::snprintf(out, cap, "perk: в perks.csv нет строки %s", argv[1]);
    return false;
}

std::uint32_t complete_perk(const ConsoleContext&, int argIndex, const char* prefix,
                            const char** out, std::uint32_t cap) {
    if (argIndex != 1 || !out || cap == 0) return 0;
    std::uint32_t n = 0;
    for (PerkId p = 0; p < kPerkCount && n < cap; ++p)
        if (text_starts(kPerkIds[p], prefix)) out[n++] = kPerkIds[p];
    return n;
}

bool cmd_request(ConsoleContext& ctx, int, const char* const* argv, char* out,
                 std::size_t cap) {
    for (const RequestRow& row : kRequestRows) {
        if (!text_eq(argv[0], row.name)) continue;
        ctx.requestBits |= request_bit(row.req);
        if (out && cap) std::snprintf(out, cap, "%s: requested", row.name);
        return true;
    }
    put(out, cap, "request: unknown row"); // unreachable via a registered name
    return false;
}

bool cmd_fasttravel(ConsoleContext& ctx, int argc, const char* const* argv,
                    char* out, std::size_t cap) {
    if (argc < 2) {
        put(out, cap,
            "usage: fasttravel <floor> — stand on a lattice hub; Tab lists unlocked");
        return false;
    }
    if (!ctx.fastTravel) {
        put(out, cap, "fasttravel: unlock state not wired");
        return false;
    }
    if (!ctx.floors) {
        put(out, cap, "fasttravel: no floor registry wired");
        return false;
    }
    if (!ctx.pool || !ctx.ecs || ctx.player == entt::null ||
        !ctx.ecs->valid(ctx.player)) {
        put(out, cap, "fasttravel: no live player");
        return false;
    }
    const auto* nr = ctx.ecs->try_get<NpcRef>(ctx.player);
    if (!nr || !ctx.pool->valid(nr->id)) {
        put(out, cap, "fasttravel: player has no pool body");
        return false;
    }
    char* end = nullptr;
    const long f = std::strtol(argv[1], &end, 10);
    if (end == argv[1] || (end && *end)) {
        if (out && cap)
            std::snprintf(out, cap, "fasttravel: '%s' is not a floor number",
                          argv[1]);
        return false;
    }
    const int toFloor = static_cast<int>(f);
    const int cx = static_cast<int>(ctx.pool->cx(nr->id));
    const int cy = static_cast<int>(ctx.pool->cy(nr->id));
    int hub = -1;
    const FastTravelGate gate =
        fast_travel_gate(*ctx.fastTravel, *ctx.floors, ctx.currentFloor, toFloor,
                         cx, cy, &hub);
    switch (gate) {
    case FastTravelGate::Ok:
        break;
    case FastTravelGate::SameFloor:
        put(out, cap, "fasttravel: already there");
        return true;
    case FastTravelGate::NotInCabin:
        put(out, cap,
            "fasttravel: not in a lift cabin (lifts sit on the 2x2 even "
            "lattice nodes)");
        return false;
    case FastTravelGate::Locked:
        if (out && cap)
            std::snprintf(out, cap,
                          "fasttravel: floor %d is locked — board a hub there first",
                          toFloor);
        return false;
    case FastTravelGate::NoFloor:
        if (out && cap)
            std::snprintf(out, cap, "fasttravel: floor %d is not registered",
                          toFloor);
        return false;
    }
    // Boarding a hub discovers THIS floor for the network (elevators.md).
    ctx.fastTravel->unlock(ctx.currentFloor);
    // REQUEST: app drains requestFloor + requestLandHub at frame top.
    ctx.requestFloor = toFloor;
    ctx.requestLandHub = hub;
    if (out && cap)
        std::snprintf(out, cap, "fast-travelling to floor %d via hub %d...",
                      toFloor, hub);
    return true;
}

std::uint32_t complete_fasttravel(const ConsoleContext& ctx, int argIndex,
                                  const char* prefix, const char** out,
                                  std::uint32_t cap) {
    if (argIndex != 1 || !ctx.floors || !ctx.fastTravel) return 0;
    static char scratch[kFloorSlots][8];
    std::uint32_t n = 0;
    for (int f = kMinFloor; f <= kMaxFloor && n < cap && n < kFloorSlots; ++f) {
        if (ctx.floors->module_at(f) == kInvalidModule) continue;
        if (!ctx.fastTravel->unlocked(f)) continue;
        std::snprintf(scratch[n], sizeof scratch[n], "%d", f);
        if (!text_starts(scratch[n], prefix)) continue;
        out[n] = scratch[n];
        ++n;
    }
    return n;
}

bool cmd_carve(ConsoleContext& ctx, int argc, const char* const* argv,
               char* out, std::size_t cap) {
    float radius = 1.0f;
    long power = 256; // one certain concrete voxel per roll at the centre
    if (argc >= 2) {
        char* end = nullptr;
        radius = std::strtof(argv[1], &end);
        if (end == argv[1] || (end && *end) || !(radius > 0.0f)) {
            if (out && cap)
                std::snprintf(out, cap, "carve: '%s' is not a radius (metres)",
                              argv[1]);
            return false;
        }
    }
    if (argc >= 3) {
        char* end = nullptr;
        power = std::strtol(argv[2], &end, 10);
        if (end == argv[2] || (end && *end) || power <= 0 || power > 0xFFFF) {
            if (out && cap)
                std::snprintf(out, cap,
                              "carve: '%s' is not a power (1..65535)", argv[2]);
            return false;
        }
    }
    if (radius > 8.0f) radius = 8.0f; // one carve, not a demolition service
    ctx.carveRadius = radius;
    ctx.carvePower = static_cast<std::uint32_t>(power);
    if (out && cap)
        std::snprintf(out, cap, "carve: r=%.2f m, power=%ld — next tick", radius,
                      power);
    return true;
}

bool cmd_sphere(ConsoleContext& ctx, int argc, const char* const* argv,
                char* out, std::size_t cap) {
    if (argc < 2) {
        if (out && cap)
            std::snprintf(out, cap,
                          "sphere <material> [radius_m] — names are "
                          "data/materials.csv rows (water, air, neon_tube, "
                          "...); air = шар воздуха тем же законом");
        return false;
    }
    const CellType mat = material_id_by_name(argv[1]);
    if (mat >= kMatCount) {
        if (out && cap)
            std::snprintf(out, cap, "sphere: unknown material '%s' "
                          "(names are data/materials.csv rows)", argv[1]);
        return false;
    }
    float radius = 0.6f;
    if (argc >= 3) {
        char* end = nullptr;
        radius = std::strtof(argv[2], &end);
        if (end == argv[2] || (end && *end) || !(radius > 0.0f)) {
            if (out && cap)
                std::snprintf(out, cap, "sphere: '%s' is not a radius (metres)",
                              argv[2]);
            return false;
        }
    }
    if (radius > 2.0f) radius = 2.0f; // кисть, а не заливка этажа
    ctx.paintRadius = radius;
    ctx.paintMat = mat;
    if (out && cap)
        std::snprintf(out, cap, "sphere: %s r=%.2f m — next tick", argv[1],
                      radius);
    return true;
}

bool cmd_spawn_ball(ConsoleContext& ctx, int argc, const char* const* argv,
                    char* out, std::size_t cap) {
    if (!ctx.ecs || ctx.player == entt::null || !ctx.ecs->valid(ctx.player)) {
        if (out && cap) put(out, cap, "spawn_ball: player or ecs missing");
        return false;
    }
    const auto* tr = ctx.ecs->try_get<Transform>(ctx.player);
    if (!tr) {
        if (out && cap) put(out, cap, "spawn_ball: player has no transform");
        return false;
    }
    float radius = 0.35f;
    if (argc >= 2) {
        radius = std::clamp(static_cast<float>(std::atof(argv[1])),
                            kVoxelSize * 0.5f, 1.0f);
    }
    float density = kMatDensity[kMatPipeMetal];
    if (argc >= 3) {
        density = std::clamp(static_cast<float>(std::atof(argv[2])),
                             10.0f, 20000.0f);
    }
    // 2 m ahead of look yaw (Z-up), +0.8 m up so it drops into view clear of
    // the player's own AABB instead of embedding in a wall at the feet.
    vec3 offset{2.0f, 0.0f, 0.8f};
    vec3 fwd{1.0f, 0.0f, 0.0f};
    if (const auto* cam = ctx.ecs->try_get<CameraTag>(ctx.player)) {
        const float c = std::cos(cam->yaw);
        const float s = std::sin(cam->yaw);
        offset = vec3{c * 2.0f, s * 2.0f, 0.8f};
        fwd = vec3{c, s, 0.0f};
    }
    const vec3 spawnPos = tr->pos + offset;

    // Вывод из материала: масса из плотности и объёма; e/μ — общие шкалы
    // от твёрдости ([sim/rigid.h]); сборка — общий rigid_attach_sphere.
    const float mass =
        density * (4.0f / 3.0f) * 3.14159265f * radius * radius * radius;
    const float hardness =
        static_cast<float>(kMatHardness[kMatPipeMetal]);           // 180

    Entity ball = ctx.ecs->create();
    ctx.ecs->emplace<Transform>(ball, Transform{spawnPos, tr->layer});
    // AABB — рендер-габарит (сборщик тел рисует сферу, вписанную в него).
    ctx.ecs->emplace<AABB>(ball, AABB{vec3{radius, radius, radius}});
    ctx.ecs->emplace<Velocity>(ball, Velocity{fwd * 6.0f});
    ctx.ecs->emplace<Renderable>(ball, Renderable{vec3{0.95f, 0.15f, 0.10f}});
    // Body collector / physics free-body filter ([jirnyak.md] section 18).
    ctx.ecs->emplace<DynamicBodyTag>(ball);
    rigid_attach_sphere(*ctx.ecs, ball, radius, mass,
                        restitution_from_hardness(hardness),
                        friction_from_hardness(hardness));

    if (out && cap)
        std::snprintf(out, cap,
                      "spawn_ball: r=%.2f m, %.0f kg at (%.1f, %.1f, %.1f) L%u",
                      static_cast<double>(radius), static_cast<double>(mass),
                      static_cast<double>(spawnPos.x),
                      static_cast<double>(spawnPos.y),
                      static_cast<double>(spawnPos.z),
                      static_cast<std::uint32_t>(tr->layer));
    return true;
}

bool cmd_spawn_box(ConsoleContext& ctx, int argc, const char* const* argv,
                   char* out, std::size_t cap) {
    if (!ctx.ecs || ctx.player == entt::null || !ctx.ecs->valid(ctx.player)) {
        if (out && cap) put(out, cap, "spawn_box: player or ecs missing");
        return false;
    }
    const auto* tr = ctx.ecs->try_get<Transform>(ctx.player);
    if (!tr) {
        if (out && cap) put(out, cap, "spawn_box: player has no transform");
        return false;
    }
    vec3 half{0.55f, 0.55f, 0.45f};
    if (argc >= 4) {
        half.x = std::clamp(static_cast<float>(std::atof(argv[1])),
                            kVoxelSize, 1.5f);
        half.y = std::clamp(static_cast<float>(std::atof(argv[2])),
                            kVoxelSize, 1.5f);
        half.z = std::clamp(static_cast<float>(std::atof(argv[3])),
                            kVoxelSize, 1.5f);
    }
    vec3 offset{2.0f, 0.0f, 0.8f};
    vec3 fwd{1.0f, 0.0f, 0.0f};
    if (const auto* cam = ctx.ecs->try_get<CameraTag>(ctx.player)) {
        const float c = std::cos(cam->yaw);
        const float s = std::sin(cam->yaw);
        offset = vec3{c * 2.0f, s * 2.0f, 0.8f};
        fwd = vec3{c, s, 0.0f};
    }
    const vec3 spawnPos = tr->pos + offset;

    const float density = kMatDensity[kMatParquet]; // 700 кг/м³, дерево
    const float dx = half.x * 2.0f, dy = half.y * 2.0f, dz = half.z * 2.0f;
    const float mass = density * dx * dy * dz;
    const float hardness = static_cast<float>(kMatHardness[kMatParquet]);

    Entity box = ctx.ecs->create();
    ctx.ecs->emplace<Transform>(box, Transform{spawnPos, tr->layer});
    // AABB = авторский бокс: сборщик тел рисует ровно форму (с кватернионом).
    ctx.ecs->emplace<AABB>(box, AABB{half});
    // Бросок с подкруткой: кувырок виден с первого спавна.
    ctx.ecs->emplace<Velocity>(box, Velocity{fwd * 5.0f});
    ctx.ecs->emplace<Renderable>(box, Renderable{vec3{0.75f, 0.55f, 0.20f}});
    ctx.ecs->emplace<DynamicBodyTag>(box);
    rigid_attach_box(*ctx.ecs, box, half, mass,
                     restitution_from_hardness(hardness),
                     friction_from_hardness(hardness));
    ctx.ecs->get<RigidBody>(box).w =
        vec3{fwd.y * 4.0f, -fwd.x * 4.0f, 0.0f}; // кувырок вперёд

    if (out && cap)
        std::snprintf(out, cap,
                      "spawn_box: %.2fx%.2fx%.2f m, %.0f kg, %u spheres L%u",
                      static_cast<double>(dx), static_cast<double>(dy),
                      static_cast<double>(dz), static_cast<double>(mass),
                      static_cast<std::uint32_t>(
                          ctx.ecs->get<ContactForm>(box).count),
                      static_cast<std::uint32_t>(tr->layer));
    return true;
}

bool cmd_spawn_chain(ConsoleContext& ctx, int argc, const char* const* argv,
                     char* out, std::size_t cap) {
    if (!ctx.ecs || ctx.player == entt::null || !ctx.ecs->valid(ctx.player)) {
        if (out && cap) put(out, cap, "spawn_chain: player or ecs missing");
        return false;
    }
    const auto* tr = ctx.ecs->try_get<Transform>(ctx.player);
    if (!tr) {
        if (out && cap) put(out, cap, "spawn_chain: player has no transform");
        return false;
    }
    int n = 5;
    if (argc >= 2) n = std::clamp(std::atoi(argv[1]), 2, 12);
    bool anchored = true;
    bool rope = true;
    if (argc >= 3) {
        if (text_eq(argv[2], "free")) anchored = false;
        else if (text_eq(argv[2], "rod")) rope = false;
    }

    vec3 fwd{1.0f, 0.0f, 0.0f};
    if (const auto* cam = ctx.ecs->try_get<CameraTag>(ctx.player)) {
        fwd = vec3{std::cos(cam->yaw), std::sin(cam->yaw), 0.0f};
    }

    vec3 anchor = tr->pos + fwd * 2.5f + vec3{0.0f, 0.0f, 1.2f};
    anchor.x = wrapf(anchor.x, kWorldExtent);
    anchor.y = wrapf(anchor.y, kWorldExtent);
    anchor.z = wrapf(anchor.z, kWorldExtent);
    SubVoxelAnchor sva{};
    const bool wantAnchor = anchored;
    bool haveSupport = false;
    if (anchored && ctx.stack && ctx.stack->valid(tr->layer)) {
        const World& w = ctx.stack->layer(tr->layer);
        const std::uint8_t face = anchor_face_pack(2, -1); // вещь ПОД опорой
        const int vx = static_cast<int>(anchor.x / kVoxelSize);
        const int vy = static_cast<int>(anchor.y / kVoxelSize);
        const int vz0 = static_cast<int>(anchor.z / kVoxelSize);
        // Скан 3 клетки (6 м) вверх: выше подвес стенда уже не читается.
        for (int vz = vz0; vz < vz0 + 3 * kSubDim; ++vz) {
            const int cx = wrap_macro(vx / kSubDim);
            const int cy = wrap_macro(vy / kSubDim);
            const int cz = wrap_macro(vz / kSubDim);
            const int sx = vx % kSubDim;
            const int sy = vy % kSubDim;
            const int sz = vz % kSubDim;
            const SubMask& mask = w.grid().mask(cx, cy, cz);
            if (!(mask.words[sz] & (1ULL << (sy * kSubDim + sx)))) continue;
            // Гейт = проба живости (один вопрос со спавном пропов): колонка
            // у грани крепления должна жить, иначе якорь умрёт первым карвом.
            const AnchorUV uv = anchor_face_uv(face, sx, sy, sz);
            if (!anchor_alive(w, cx, cy, cz, face, uv.u, uv.v))
                continue;
            anchor = vec3{(static_cast<float>(vx) + 0.5f) * kVoxelSize,
                          (static_cast<float>(vy) + 0.5f) * kVoxelSize,
                          static_cast<float>(vz) * kVoxelSize};
            sva = SubVoxelAnchor{cx, cy, cz,
                                 static_cast<std::uint8_t>(sx),
                                 static_cast<std::uint8_t>(sy),
                                 static_cast<std::uint8_t>(sz), face};
            haveSupport = true;
            break;
        }
    }
    if (anchored && !haveSupport) anchored = false;

    const float radius = 0.15f;
    const float restLen = 3.0f * radius;
    const float density = kMatDensity[kMatPipeMetal];
    const float mass =
        density * (4.0f / 3.0f) * 3.14159265f * radius * radius * radius;
    const float hardness = static_cast<float>(kMatHardness[kMatPipeMetal]);

    Entity prev = entt::null;
    for (int i = 0; i < n; ++i) {
        // Лёгкий сдвиг на звено: идеально вертикальная цепь с шар-шар
        // контактом складывается в устойчивую башню (вырожденная симметрия).
        const vec3 pos = anchor +
            fwd * (0.03f * static_cast<float>(i)) -
            vec3{0.0f, 0.0f, restLen * static_cast<float>(i + 1)};
        Entity ball = ctx.ecs->create();
        ctx.ecs->emplace<Transform>(ball, Transform{pos, tr->layer});
        ctx.ecs->emplace<AABB>(ball, AABB{vec3{radius, radius, radius}});
        ctx.ecs->emplace<Velocity>(ball, Velocity{vec3{0.0f, 0.0f, 0.0f}});
        ctx.ecs->emplace<Renderable>(ball,
                                     Renderable{vec3{0.65f, 0.68f, 0.72f}});
        ctx.ecs->emplace<DynamicBodyTag>(ball);
        rigid_attach_sphere(*ctx.ecs, ball, radius, mass,
                            restitution_from_hardness(hardness),
                            friction_from_hardness(hardness));

        // Линк — отдельная сущность: разрубание = её destroy (cut_link).
        if (i == 0) {
            if (anchored)
                link_attach_world(*ctx.ecs, ball, vec3{}, sva, restLen, rope);
        } else {
            link_attach(*ctx.ecs, ball, prev, vec3{}, vec3{}, restLen, rope);
        }
        prev = ball;
    }

    if (out && cap)
        std::snprintf(out, cap, "spawn_chain: %d balls %s%s, cut with cut_link",
                      n,
                      anchored ? "anchored to ceiling"
                               : (wantAnchor ? "free (no ceiling)" : "free"),
                      rope ? "" : " (rod)");
    return true;
}

bool cmd_carry(ConsoleContext& ctx, int argc, const char* const* argv,
               char* out, std::size_t cap) {
    if (!ctx.ecs || ctx.player == entt::null || !ctx.ecs->valid(ctx.player)) {
        if (out && cap) put(out, cap, "carry: player or ecs missing");
        return false;
    }
    float throwSpeed = 6.0f;
    if (argc >= 2)
        throwSpeed = std::clamp(static_cast<float>(std::atof(argv[1])),
                                0.0f, 30.0f);
    const LayerId pl = ctx.ecs->get<Transform>(ctx.player).layer;
    const GravityFrame gf = ctx.stack != nullptr && ctx.stack->valid(pl)
                                ? steer_frame_of(&ctx.stack->layer(pl).gravity())
                                : GravityFrame{};
    const BodyFrame bf = carrier_frame(*ctx.ecs, ctx.player, gf);
    const Look* lk = ctx.ecs->try_get<const Look>(ctx.player);
    // бросок по взгляду с наклоном, а не по кадру тела: вверх кинуть тоже надо
    const vec3 fwd = lk != nullptr ? normalize(lk->dir) : bf.fwd;
    const std::uint32_t thrown =
        drop_carried(*ctx.ecs, ctx.player, fwd, throwSpeed);
    if (thrown > 0) {
        if (out && cap)
            std::snprintf(out, cap, "carry: threw %u at %.1f m/s, по взгляду: перёд %.2f верх %.2f",
                          thrown, static_cast<double>(throwSpeed),
                          static_cast<double>(dot(fwd, bf.fwd)),
                          static_cast<double>(dot(fwd, bf.up)));
        return true;
    }
    // ПРОП ЗАНИМАЕТ РУКУ (two-hands.md): свободна = ни экипировки, ни уже
    // несомого. Маску выводит каллер — ядро Equipped не знает.
    std::uint8_t freeHands = 0x3u;
    if (const auto* nre = ctx.ecs->try_get<NpcRef>(ctx.player))
        if (const auto* peq = ctx.ecs->try_get<Equipped>(ctx.player);
            peq && ctx.pool != nullptr && ctx.pool->valid(nre->id)) {
            const Inventory& pin = ctx.pool->inventory(nre->id);
            if (equipped_hand(pin, *peq, false) != kInvalidItem)
                freeHands &= ~0x1u;
            if (equipped_hand(pin, *peq, true) != kInvalidItem)
                freeHands &= ~0x2u;
        }
    for (auto ce : ctx.ecs->view<CarriedBy>()) {
        const CarriedBy& cb = ctx.ecs->get<CarriedBy>(ce);
        if (cb.carrier == ctx.player)
            freeHands &= static_cast<std::uint8_t>(~(1u << cb.hand));
    }
    if (freeHands == 0) {
        if (out && cap) put(out, cap, "carry: обе руки заняты");
        return false;
    }
    // Дотянуться на 2.5 м — та же дистанция, что у обычной интеракции.
    const Entity taken =
        carry_nearest_body(*ctx.ecs, ctx.player, gf, 2.5f, freeHands);
    if (taken == entt::null) {
        if (out && cap) put(out, cap, "carry: nothing within reach");
        return false;
    }
    if (out && cap) put(out, cap, "carry: picked up (carry again to toss it)");
    return true;
}

bool cmd_cut_link(ConsoleContext& ctx, int argc, const char* const* argv,
                  char* out, std::size_t cap) {
    (void)argc;
    (void)argv;
    if (!ctx.ecs || ctx.player == entt::null || !ctx.ecs->valid(ctx.player)) {
        if (out && cap) put(out, cap, "cut_link: player or ecs missing");
        return false;
    }
    const auto* tr = ctx.ecs->try_get<Transform>(ctx.player);
    if (!tr) {
        if (out && cap) put(out, cap, "cut_link: player has no transform");
        return false;
    }
    constexpr float kReach = 5.0f; // стенд: дотянуться до подвешенной цепи
    Entity bestLink = entt::null;
    float bestD2 = kReach * kReach;
    auto links = ctx.ecs->view<JointLink>();
    for (auto le : links) {
        const auto& jl = links.get<JointLink>(le);
        vec3 pa{0.0f, 0.0f, 0.0f};
        if (jl.a == entt::null || !ctx.ecs->valid(jl.a) ||
            !ctx.ecs->all_of<Transform>(jl.a))
            continue;
        pa = ctx.ecs->get<Transform>(jl.a).pos;
        vec3 pb = jl.anchorB;
        if (jl.b != entt::null) {
            if (!ctx.ecs->valid(jl.b) || !ctx.ecs->all_of<Transform>(jl.b))
                continue;
            pb = ctx.ecs->get<Transform>(jl.b).pos;
        }
        const vec3 mid = (pa + pb) * 0.5f;
        const vec3 d = mid - tr->pos;
        const float d2 = dot(d, d);
        if (d2 < bestD2) {
            bestD2 = d2;
            bestLink = le;
        }
    }
    if (bestLink == entt::null) {
        if (out && cap) put(out, cap, "cut_link: no link within reach");
        return false;
    }
    // Разбудить обе стороны ДО разруба — обрубок падает, не спит в воздухе.
    const auto jl = ctx.ecs->get<JointLink>(bestLink);
    rigid_wake_body(*ctx.ecs, jl.a);
    rigid_wake_body(*ctx.ecs, jl.b);
    ctx.ecs->destroy(bestLink);
    if (out && cap) put(out, cap, "cut_link: severed");
    return true;
}

// Shared preamble: the player's pool row id, or false with a put() message.
bool equip_ctx(ConsoleContext& ctx, const char* who, char* out, std::size_t cap,
               NpcId* id) {
    if (!ctx.pool || !ctx.ecs || ctx.player == entt::null ||
        !ctx.ecs->valid(ctx.player)) {
        if (out && cap) std::snprintf(out, cap, "%s: no live player", who);
        return false;
    }
    const auto* nr = ctx.ecs->try_get<NpcRef>(ctx.player);
    if (!nr || !ctx.pool->valid(nr->id)) {
        if (out && cap) std::snprintf(out, cap, "%s: player has no pool body", who);
        return false;
    }
    *id = nr->id;
    return true;
}

bool cmd_equip(ConsoleContext& ctx, int argc, const char* const* argv,
               char* out, std::size_t cap) {
    NpcId id{};
    if (!equip_ctx(ctx, "equip", out, cap, &id)) return false;
    if (argc < 2) {
        put(out, cap, "usage: equip <item id|slot 0..63> (see `gear`)");
        return false;
    }
    const Inventory& inv = ctx.pool->inventory(id);
    char* end = nullptr;
    long idx = std::strtol(argv[1], &end, 10);
    if (end == argv[1] || (end && *end)) {
        idx = -1;
        const ItemId item = item_by_string(argv[1]);
        if (item != kInvalidItem)
            for (int i = 0; i < kInvSlots; ++i)
                if (inv.slots[i].item == item && inv.slots[i].count > 0) {
                    idx = i;
                    break;
                }
        if (idx < 0) {
            if (out && cap)
                std::snprintf(out, cap,
                              "equip: '%s' is neither a slot 0..63 nor an item "
                              "in the backpack",
                              argv[1]);
            return false;
        }
    }
    if (idx < 0 || idx >= kInvSlots) {
        if (out && cap)
            std::snprintf(out, cap, "equip: '%s' is not a slot 0..63", argv[1]);
        return false;
    }
    Equipped& eq = ctx.ecs->get_or_emplace<Equipped>(ctx.player);
    // `equip <слот|имя> [rmb]` — рука адресуется словом (two-hands.md);
    // без слова hand-предмет идёт в ЛКМ (маршрут equip_item по def).
    const bool toR = argc >= 3 && text_eq(argv[2], "rmb");
    const bool okEq =
        toR ? equip_hand(inv, eq, static_cast<std::uint8_t>(idx), true)
            : equip_item(inv, eq, static_cast<std::uint8_t>(idx));
    if (!okEq) {
        if (out && cap)
            std::snprintf(out, cap, "equip: slot %ld is empty or not wearable",
                          idx);
        return false;
    }
    // A changed choice of ARMOUR must reach the Armour component now, same
    // contract as every inventory mutation site. [combat.h] sync_armour
    sync_armour(*ctx.ecs, *ctx.pool, ctx.player);
    if (out && cap)
        std::snprintf(out, cap, "equipped: %s (slot %ld)",
                      item_name(inv.slots[idx].item), idx);
    return true;
}

bool cmd_unequip(ConsoleContext& ctx, int argc, const char* const* argv,
                 char* out, std::size_t cap) {
    NpcId id{};
    if (!equip_ctx(ctx, "unequip", out, cap, &id)) return false;
    EquipSlot slot = EquipSlot::None;
    if (argc >= 2) {
        // lmb/rmb — имена рук (two-hands.md); weapon/tool — легаси-алиасы
        // тех же адресов (Tool-СЛОТ убит, байт стал ПКМ-рукой).
        if (text_eq(argv[1], "weapon") || text_eq(argv[1], "lmb"))
            slot = EquipSlot::Weapon;
        else if (text_eq(argv[1], "armor")) slot = EquipSlot::Armor;
        else if (text_eq(argv[1], "tool") || text_eq(argv[1], "rmb"))
            slot = EquipSlot::Tool;
    }
    if (slot == EquipSlot::None) {
        put(out, cap, "usage: unequip <lmb|rmb|armor>");
        return false;
    }
    Equipped& eq = ctx.ecs->get_or_emplace<Equipped>(ctx.player);
    unequip_slot(eq, slot);
    sync_armour(*ctx.ecs, *ctx.pool, ctx.player);
    if (out && cap) std::snprintf(out, cap, "unequipped %s", argv[1]);
    return true;
}

ItemId item_from_arg(const char* arg) {
    const ItemId named = item_by_string(arg);
    if (named != kInvalidItem) return named;
    char* end = nullptr;
    const long v = std::strtol(arg, &end, 10);
    if (end != arg && end && !*end && v >= 1 && v <= static_cast<long>(kItemCount))
        return item_of_row(static_cast<std::uint32_t>(v));
    return kInvalidItem;
}

bool item_args(const char* who, int argc, const char* const* argv, char* out,
               std::size_t cap, ItemId* item, long* count) {
    if (argc < 2) {
        if (out && cap)
            std::snprintf(out, cap, "usage: %s <item id|row#> [count] (data/items.csv)",
                          who);
        return false;
    }
    *item = item_from_arg(argv[1]);
    if (*item == kInvalidItem) {
        if (out && cap)
            std::snprintf(out, cap, "%s: unknown item '%s' — Tab lists ids", who,
                          argv[1]);
        return false;
    }
    *count = 1;
    if (argc >= 3) {
        char* end = nullptr;
        *count = std::strtol(argv[2], &end, 10);
        if (end == argv[2] || (end && *end) || *count < 1 || *count > 65535) {
            if (out && cap) std::snprintf(out, cap, "%s: count must be 1..65535", who);
            return false;
        }
    }
    return true;
}

std::uint32_t complete_item(const ConsoleContext&, int argIndex, const char* prefix,
                            const char** out, std::uint32_t cap) {
    if (argIndex != 1) return 0;
    std::uint32_t n = 0;
    for (std::size_t i = 0; i < kItemCount && n < cap; ++i)
        if (text_starts(kItemIdStrs[i], prefix)) out[n++] = kItemIdStrs[i];
    return n;
}

bool cmd_give(ConsoleContext& ctx, int argc, const char* const* argv,
              char* out, std::size_t cap) {
    NpcId id{};
    if (!equip_ctx(ctx, "give", out, cap, &id)) return false;
    ItemId item = kInvalidItem;
    long count = 1;
    if (!item_args("give", argc, argv, out, cap, &item, &count)) return false;
    Inventory& inv = ctx.pool->inventory(id);
    const std::uint16_t rest =
        inventory_give(inv, item, static_cast<std::uint16_t>(count));
    if (out && cap)
        std::snprintf(out, cap, "given: %s x%ld%s", item_name(item),
                      count - rest, rest ? " (pack full, remainder dropped)" : "");
    return rest < count;
}

vec3 mesh_half(const PropMesh& m) {
    const vec3 ex = quat_rotate(m.q, vec3{1.0f, 0.0f, 0.0f});
    const vec3 ey = quat_rotate(m.q, vec3{0.0f, 1.0f, 0.0f});
    const vec3 ez = quat_rotate(m.q, vec3{0.0f, 0.0f, 1.0f});
    const vec3 h{0.5f * m.scale.x, 0.5f * m.scale.y, 0.5f * m.scale.z};
    return vec3{std::fabs(ex.x) * h.x + std::fabs(ey.x) * h.y + std::fabs(ez.x) * h.z,
                std::fabs(ex.y) * h.x + std::fabs(ey.y) * h.y + std::fabs(ez.y) * h.z,
                std::fabs(ex.z) * h.x + std::fabs(ey.z) * h.y + std::fabs(ez.z) * h.z};
}

bool mesh_overlaps_other(const Registry& reg, Entity e) {
    const Transform& tr = reg.get<const Transform>(e);
    const vec3 half = mesh_half(reg.get<const PropMesh>(e));
    for (const auto [other, om, otr] : reg.view<const PropMesh, const Transform>().each()) {
        if (other == e || otr.layer != tr.layer) continue;
        const vec3 oh = mesh_half(om);
        if (std::fabs(wrap_delta_f(tr.pos.x, otr.pos.x, kWorldExtent)) < half.x + oh.x &&
            std::fabs(wrap_delta_f(tr.pos.y, otr.pos.y, kWorldExtent)) < half.y + oh.y &&
            std::fabs(wrap_delta_f(tr.pos.z, otr.pos.z, kWorldExtent)) < half.z + oh.z)
            return true;
    }
    return false;
}

Entity place_ahead(ConsoleContext& ctx, PropId id, const char* who, char* out,
                   std::size_t cap, vec3* placed) {
    if (!ctx.ecs || !ctx.stack || ctx.player == entt::null ||
        !ctx.ecs->valid(ctx.player) || !ctx.ecs->all_of<Transform>(ctx.player)) {
        if (out && cap) std::snprintf(out, cap, "%s: no embodied player", who);
        return entt::null;
    }
    const Transform& tr = ctx.ecs->get<Transform>(ctx.player);
    if (!ctx.stack->valid(tr.layer)) {
        if (out && cap) std::snprintf(out, cap, "%s: player layer not loaded", who);
        return entt::null;
    }
    const CameraTag* cam = ctx.ecs->try_get<CameraTag>(ctx.player);
    const World& w = ctx.stack->layer(tr.layer);
    const GravityFrame gf = steer_frame_of(&w.gravity());
    const std::uint8_t face = anchor_face_pack(gf.axis, gf.upSign);
    float look[3] = {1.0f, 0.0f, 0.0f};
    if (cam != nullptr) {
        const vec3 f = camera_forward(cam->yaw, 0.0f, gf);
        look[0] = f.x;
        look[1] = f.y;
        look[2] = f.z;
    }
    look[gf.axis] = 0.0f;
    const float len = std::sqrt(look[0] * look[0] + look[1] * look[1] + look[2] * look[2]);
    if (len < 1e-3f) {
        look[gf.tanA] = 1.0f;
        look[gf.tanB] = 0.0f;
    } else {
        for (float& c : look) c /= len;
    }
    const float from[3] = {tr.pos.x, tr.pos.y, tr.pos.z};
    float side[3] = {0.0f, 0.0f, 0.0f};
    side[gf.tanA] = look[gf.tanB];
    side[gf.tanB] = -look[gf.tanA];
    // ближнее к «2 м прямо» первым: вещь должна встать в досягаемости взаимодействия и в кадре
    constexpr float kAheadM[] = {2.0f, 2.5f, 1.5f, 3.0f, 3.5f};
    constexpr int kSideSteps[] = {0, 1, -1, 2, -2, 3, -3, 4, -4, 5, -5};
    constexpr float kSideStepM = 2.0f * kVoxelSize;
    constexpr float kQuarterTurn = 1.5707963267948966f;
    constexpr int kDownCells = 8;
    for (const float d : kAheadM)
    for (const int k : kSideSteps)
    for (const float spin : {0.0f, kQuarterTurn}) {
        float spot[3];
        for (int a = 0; a < 3; ++a)
            spot[a] = from[a] + look[a] * d + side[a] * kSideStepM * static_cast<float>(k);
        SubRayHit wall;
        if (sub_march(w.grid(), tr.pos, vec3{spot[0], spot[1], spot[2]}, wall)) continue;
        int vox[3];
        for (int a = 0; a < 3; ++a)
            vox[a] = static_cast<int>(std::floor(spot[a] / kVoxelSize));
        PropPlace at;
        at.face = face;
        at.su = static_cast<std::uint8_t>(wrapi(vox[gf.tanA], kSubDim));
        at.sv = static_cast<std::uint8_t>(wrapi(vox[gf.tanB], kSubDim));
        at.q = prop_orient_on_face(face, spin);
        int sup[3];
        for (int a = 0; a < 3; ++a)
            sup[a] = static_cast<int>(std::floor(static_cast<float>(vox[a]) /
                                                 static_cast<float>(kSubDim)));
        for (int down = 0; down < kDownCells; ++down) {
            at.cx = sup[0];
            at.cy = sup[1];
            at.cz = sup[2];
            const Entity e = place_prop_at(*ctx.ecs, w, tr.layer, at, id);
            if (e != entt::null) {
                if (mesh_overlaps_other(*ctx.ecs, e)) {
                    ctx.ecs->destroy(e);
                    break;
                }
                ctx.propsChanged = true;
                *placed = ctx.ecs->get<Transform>(e).pos;
                return e;
            }
            sup[gf.axis] -= gf.upSign;
        }
    }
    if (out && cap)
        std::snprintf(out, cap,
                      "%s: нет места перед камерой (1.5–3.5 м: нет открытого пола, "
                      "габарит в стене или место занято) — повернись или отойди",
                      who);
    return entt::null;
}

std::uint32_t complete_prop(const ConsoleContext&, int argIndex, const char* prefix,
                            const char** out, std::uint32_t cap) {
    if (argIndex != 1) return 0;
    std::uint32_t n = 0;
    for (std::size_t i = 0; i < kPropCount && n < cap; ++i)
        if (text_starts(kPropIds[i], prefix)) out[n++] = kPropIds[i];
    return n;
}

bool cmd_prop(ConsoleContext& ctx, int argc, const char* const* argv,
              char* out, std::size_t cap) {
    if (argc < 2) {
        put(out, cap, "usage: prop <prop id|row#> (data/props.csv) — Tab lists ids");
        return false;
    }
    PropId id = prop_id_by_string(argv[1]);
    if (!prop_valid(id)) {
        char* end = nullptr;
        const long v = std::strtol(argv[1], &end, 10);
        if (end != argv[1] && end && !*end && v >= 0 &&
            v < static_cast<long>(kPropCount))
            id = static_cast<PropId>(v);
    }
    if (!prop_valid(id)) {
        if (out && cap)
            std::snprintf(out, cap, "prop: unknown prop '%s' — Tab lists ids", argv[1]);
        return false;
    }
    vec3 at{};
    const Entity e = place_ahead(ctx, id, "prop", out, cap, &at);
    if (e == entt::null) return false;
    const PropDef& d = prop_def(id);
    const InteractId iid = interact_id_by_string(prop_id_str(id));
    if (interact_valid(iid)) attach_prop_interact(*ctx.ecs, e, iid);
    if (static_cast<PropFallMode>(d.fallMode) == PropFallMode::RagdollRoll &&
        ctx.bus != nullptr)
        prop_make_dynamic(*ctx.ecs, e, *ctx.bus);
    if (out && cap)
        std::snprintf(out, cap, "prop: %s at (%.1f, %.1f, %.1f)%s%s",
                      prop_id_str(id), static_cast<double>(at.x),
                      static_cast<double>(at.y), static_cast<double>(at.z),
                      interact_valid(iid) ? " [навес]" : "",
                      prop_blast_eq_g(d) > 0
                          ? " [CHARGE]"
                          : (prop_has_filling(d) ? " [VESSEL]" : ""));
    return true;
}

std::uint32_t complete_crate(const ConsoleContext&, int argIndex, const char* prefix,
                             const char** out, std::uint32_t cap) {
    if (argIndex != 1) return 0;
    std::uint32_t n = 0;
    for (std::size_t i = 0; i < kContainerKindCount && n < cap; ++i)
        if (text_starts(kContainerDefs[i].id, prefix)) out[n++] = kContainerDefs[i].id;
    return n;
}

bool cmd_crate(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
               std::size_t cap) {
    std::size_t kind = kContainerKindCount;
    for (std::size_t i = 0; argc >= 2 && i < kContainerKindCount; ++i)
        if (text_eq(argv[1], kContainerDefs[i].id)) kind = i;
    if (kind == kContainerKindCount) {
        put(out, cap, "usage: crate <kind> (data/containers.csv) — Tab lists kinds");
        return false;
    }
    vec3 at{};
    const Entity e = place_ahead(ctx, PropId::SupplyCrate, "crate", out, cap, &at);
    if (e == entt::null) return false;
    const std::uint32_t seed = giga::hash_u32(
        static_cast<std::uint32_t>(ctx.tick) ^
        (static_cast<std::uint32_t>(entt::to_integral(e)) * 0x9e3779b9u));
    const Container& c = attach_crate(*ctx.ecs, e, static_cast<ContainerKind>(kind),
                                      ctx.currentFloor, seed);
    std::uint32_t items = 0;
    for (const ItemSlot& sl : c.inv.slots)
        if (item_valid(sl.item)) items += sl.count;
    ItemId key = kInvalidItem;
    NpcId holder{};
    if (ctx.instances != nullptr && equip_ctx(ctx, "crate", nullptr, 0, &holder)) {
        key = crate_key(*ctx.ecs, *ctx.instances, e, ctx.currentFloor, 0);
        if (key != kInvalidItem) inventory_give(ctx.pool->inventory(holder), key, 1);
    }
    if (out && cap)
        std::snprintf(out, cap, "crate: %s at (%.1f, %.1f, %.1f): предметов %u, ₽ %d%s",
                      kContainerDefs[kind].title, static_cast<double>(at.x),
                      static_cast<double>(at.y), static_cast<double>(at.z), items,
                      inventory_value(c.inv),
                      key != kInvalidItem ? ", предмет замка — в сумке" : "");
    return true;
}

bool cmd_drop(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
              std::size_t cap) {
    if (!ctx.ecs || ctx.player == entt::null || !ctx.ecs->valid(ctx.player) ||
        !ctx.ecs->all_of<Transform>(ctx.player)) {
        put(out, cap, "drop: no embodied player");
        return false;
    }
    ItemId item = kInvalidItem;
    long count = 1;
    if (!item_args("drop", argc, argv, out, cap, &item, &count)) return false;
    const Transform& tr = ctx.ecs->get<Transform>(ctx.player);
    const CameraTag* cam = ctx.ecs->try_get<CameraTag>(ctx.player);
    const GravityFrame gf = ctx.stack != nullptr && ctx.stack->valid(tr.layer)
                                ? steer_frame_of(&ctx.stack->layer(tr.layer).gravity())
                                : GravityFrame{};
    const vec3 fwd = cam != nullptr ? camera_forward(cam->yaw, 0.0f, gf)
                                    : vec3{1.0f, 0.0f, 0.0f};
    const vec3 at{wrapf(tr.pos.x + fwd.x * 1.5f, kWorldExtent),
                  wrapf(tr.pos.y + fwd.y * 1.5f, kWorldExtent),
                  wrapf(tr.pos.z + fwd.z * 1.5f, kWorldExtent)};
    const Entity e = spawn_pickup(*ctx.ecs, tr.layer, at, item,
                                  static_cast<std::uint16_t>(count));
    if (out && cap)
        std::snprintf(out, cap, "drop: %s x%ld at (%.1f, %.1f, %.1f)", item_name(item),
                      count, static_cast<double>(at.x), static_cast<double>(at.y),
                      static_cast<double>(at.z));
    return e != entt::null;
}

bool cmd_use(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
             std::size_t cap) {
    NpcId id{};
    if (!equip_ctx(ctx, "use", out, cap, &id)) return false;
    ItemId item = kInvalidItem;
    long count = 1;
    if (!item_args("use", argc, argv, out, cap, &item, &count)) return false;
    if (inventory_count(ctx.pool->inventory(id), item) == 0) {
        if (out && cap)
            std::snprintf(out, cap, "use: в сумке нет %s", item_name(item));
        return false;
    }
    ctx.useItem = item;
    if (out && cap) std::snprintf(out, cap, "use: %s — requested", item_name(item));
    return true;
}

bool cmd_deal(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
              std::size_t cap) {
    if (argc >= 2 && text_eq(argv[1], "sign")) {
        ctx.dealVerb = DealVerb::Sign;
        put(out, cap, "deal sign — requested");
        return true;
    }
    const bool give = argc >= 3 && text_eq(argv[1], "give");
    const bool take = argc >= 3 && text_eq(argv[1], "take");
    const ItemId item = give || take ? item_from_arg(argv[2]) : kInvalidItem;
    long n = 1;
    if (argc >= 4) {
        char* end = nullptr;
        n = std::strtol(argv[3], &end, 10);
        if (end == argv[3] || (end && *end)) n = 0;
    }
    if (item == kInvalidItem || n == 0 || n < -65535 || n > 65535) {
        put(out, cap,
            "usage: deal give|take <item id> [n, минус — снять с весов] | deal sign");
        return false;
    }
    ctx.dealVerb = give ? DealVerb::Give : DealVerb::Take;
    ctx.dealItem = item;
    ctx.dealN = static_cast<std::int32_t>(n);
    if (out && cap)
        std::snprintf(out, cap, "deal %s %s %+ld — requested", give ? "give" : "take",
                      item_name(item), n);
    return true;
}

std::uint32_t complete_deal(const ConsoleContext& ctx, int argIndex, const char* prefix,
                            const char** out, std::uint32_t cap) {
    if (argIndex == 2) return complete_item(ctx, 1, prefix, out, cap);
    if (argIndex != 1 || !out) return 0;
    static constexpr const char* kVerbs[] = {"give", "take", "sign"};
    std::uint32_t n = 0;
    for (const char* v : kVerbs)
        if (n < cap && text_starts(v, prefix)) out[n++] = v;
    return n;
}

bool cmd_answer(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
                std::size_t cap) {
    char* end = nullptr;
    const long n = argc >= 2 ? std::strtol(argv[1], &end, 10) : 0;
    if (argc < 2 || end == argv[1] || (end && *end) || n < 1 || n > 64) {
        put(out, cap, "usage: answer <n> — номер ответа открытого разговора, с 1");
        return false;
    }
    ctx.convAnswer = static_cast<int>(n - 1);
    if (out && cap) std::snprintf(out, cap, "answer: %ld — requested", n);
    return true;
}

bool cmd_wait(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
              std::size_t cap) {
    char* end = nullptr;
    const long n = argc >= 2 ? std::strtol(argv[1], &end, 10) : 0;
    if (argc < 2 || end == argv[1] || (end && *end) || n < 1 || n > 1000000) {
        put(out, cap, "usage: wait <ticks 1..1000000> — пауза сценария --exec");
        return false;
    }
    ctx.waitTicks = static_cast<std::uint32_t>(n);
    if (out && cap) std::snprintf(out, cap, "wait: %ld тиков", n);
    return true;
}

bool cmd_gear(ConsoleContext& ctx, int, const char* const*, char* out,
              std::size_t cap) {
    NpcId id{};
    if (!equip_ctx(ctx, "gear", out, cap, &id)) return false;
    const Inventory& inv = ctx.pool->inventory(id);
    const Equipped* eq = ctx.ecs->try_get<Equipped>(ctx.player);
    const Equipped none{};
    if (!eq) eq = &none;
    const ItemId w = equipped_item(inv, *eq, EquipSlot::Weapon);
    const ItemId a = equipped_item(inv, *eq, EquipSlot::Armor);
    // One line of decisions, then every wearable slot — the number printed in
    // brackets is exactly the argument `equip` takes.
    int n = std::snprintf(out, cap, "weapon: %s | armor: %s |",
                          w != kInvalidItem ? item_name(w) : "fists",
                          a != kInvalidItem ? item_name(a) : "none");
    for (int i = 0; i < kInvSlots && n > 0 && static_cast<std::size_t>(n) < cap;
         ++i) {
        const ItemSlot& s = inv.slots[i];
        if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) continue;
        if (item_def(s.item).equipSlot ==
            static_cast<std::uint8_t>(EquipSlot::None)) continue;
        n += std::snprintf(out + n, cap - static_cast<std::size_t>(n),
                           " [%d]=%s", i, item_name(s.item));
    }
    return true;
}

} // namespace

namespace {

bool has_player(const ConsoleContext& ctx) {
    return ctx.ecs != nullptr && ctx.player != entt::null && ctx.ecs->valid(ctx.player) &&
           ctx.ecs->all_of<Transform>(ctx.player);
}

Entity nearest_body(const ConsoleContext& ctx, const char* sel, float& dist) {
    const Registry& reg = *ctx.ecs;
    const Transform& me = reg.get<Transform>(ctx.player);
    const bool anyNpc = text_eq(sel, "npc");
    const bool anyMob = text_eq(sel, "mob");
    const MobKind kind = anyNpc || anyMob ? MobKind::Count : mob_kind_from_token(sel);
    if (!anyNpc && !anyMob && kind == MobKind::Count) return entt::null;
    Entity best = entt::null;
    float bestD2 = 0.0f;
    auto consider = [&](Entity e, const Transform& tr) {
        if (e == ctx.player || tr.layer != me.layer || reg.any_of<Dead, Corpse>(e)) return;
        const vec3 d{wrap_delta_f(me.pos.x, tr.pos.x, kWorldExtent),
                     wrap_delta_f(me.pos.y, tr.pos.y, kWorldExtent),
                     wrap_delta_f(me.pos.z, tr.pos.z, kWorldExtent)};
        const float d2 = dot(d, d);
        if (best == entt::null || d2 < bestD2) {
            best = e;
            bestD2 = d2;
        }
    };
    if (anyNpc) {
        for (auto [e, nr, tr] : reg.view<const NpcRef, const Transform>().each()) consider(e, tr);
    } else {
        for (auto [e, mr, tr] : reg.view<const MobRef, const Transform>().each())
            if (anyMob || mr.kind == static_cast<std::uint8_t>(kind)) consider(e, tr);
    }
    dist = std::sqrt(bestD2);
    return best;
}

void describe_body(const ConsoleContext& ctx, Entity e, char* buf, std::size_t cap) {
    const Registry& reg = *ctx.ecs;
    if (const MobRef* mr = reg.try_get<MobRef>(e)) {
        std::snprintf(buf, cap, "%s", mob_token(static_cast<MobKind>(mr->kind)));
    } else if (const NpcRef* nr = reg.try_get<NpcRef>(e);
               nr != nullptr && ctx.pool != nullptr && ctx.pool->valid(nr->id)) {
        std::snprintf(buf, cap, "житель #%u (%s)", static_cast<std::uint32_t>(nr->id),
                      faction_name(static_cast<Faction>(ctx.pool->faction(nr->id) %
                                                        kFactionCount)));
    } else {
        std::snprintf(buf, cap, "тело");
    }
}

std::uint32_t complete_body(const char* prefix, const char** out,
                            std::uint32_t cap) {
    static const char* const kSel[] = {"self", "npc", "mob"};
    std::uint32_t n = 0;
    for (const char* s : kSel)
        if (n < cap && text_starts(s, prefix)) out[n++] = s;
    for (std::size_t i = 0; i < kMobKindCount && n < cap; ++i)
        if (text_starts(kMobTokens[i], prefix)) out[n++] = kMobTokens[i];
    return n;
}

bool cmd_pos(ConsoleContext& ctx, int, const char* const*, char* out, std::size_t cap) {
    if (!has_player(ctx)) {
        put(out, cap, "pos: no live player");
        return false;
    }
    const Registry& reg = *ctx.ecs;
    const Transform& tr = reg.get<Transform>(ctx.player);
    std::uint8_t cx = 0, cy = 0, cz = 0;
    macro_cell_of(tr.pos, cx, cy, cz);
    const bool validLayer = ctx.stack != nullptr && ctx.stack->valid(tr.layer);
    const vec3 g = validLayer ? ctx.stack->layer(tr.layer).gravity().at(tr.pos)
                              : GravityField{}.global;
    float vt = 0.0f;
    if (const Velocity* v = reg.try_get<Velocity>(ctx.player)) {
        const float gl2 = dot(g, g);
        vt = length(gl2 > 0.0f ? v->v - g * (dot(v->v, g) / gl2) : v->v);
    }
    const Controller* c = reg.try_get<Controller>(ctx.player);
    const GravityAffected* ga = reg.try_get<GravityAffected>(ctx.player);
    if (!out || cap == 0) return true;
    std::snprintf(out, cap,
                  "pos: этаж %d слой %u | %.2f %.2f %.2f м | клетка %u %u %u | v %.2f м/с "
                  "(замысел %.2f) | %s",
                  ctx.currentFloor, static_cast<std::uint32_t>(tr.layer),
                  static_cast<double>(tr.pos.x), static_cast<double>(tr.pos.y),
                  static_cast<double>(tr.pos.z), static_cast<std::uint32_t>(cx),
                  static_cast<std::uint32_t>(cy), static_cast<std::uint32_t>(cz),
                  static_cast<double>(vt),
                  static_cast<double>(c != nullptr ? c->moveSpeed : 0.0f),
                  ga != nullptr && ga->grounded ? "на опоре" : "в воздухе");
    const GravityFrame gf = validLayer
                                ? steer_frame_of(&ctx.stack->layer(tr.layer).gravity())
                                : GravityFrame{};
    const BodyFrame f = carrier_frame(reg, ctx.player, gf);
    for (auto ce : reg.view<const CarriedBy, const Transform>()) {
        if (reg.get<const CarriedBy>(ce).carrier != ctx.player) continue;
        const Transform& ct = reg.get<const Transform>(ce);
        const vec3 d = wrap_delta3(tr.pos, ct.pos, kWorldExtent);
        int inSolid = 0, atoms = 0;
        const ContactForm* cf = reg.try_get<const ContactForm>(ce);
        const RigidBody* crb = reg.try_get<const RigidBody>(ce);
        if (cf != nullptr && crb != nullptr && ctx.stack != nullptr &&
            ctx.stack->valid(ct.layer)) {
            atoms = cf->count;
            for (int i = 0; i < cf->count; ++i) {
                // вписанный куб сферы: считается только атом, вошедший в твердь, а не коснувшийся её
                const float h = cf->r[i] * 0.57735f;
                if (aabb_overlaps_solid(ctx.stack->layer(ct.layer),
                                        ct.pos + quat_rotate(crb->q, cf->off[i]),
                                        vec3{h, h, h}))
                    ++inSolid;
            }
        }
        const std::size_t len = std::strlen(out);
        if (len + 1 >= cap) break;
        std::snprintf(out + len, cap - len,
                      " | ноша (%s): перёд %.2f лево %.2f верх %.2f м, в тверди %d из %d атомов",
                      reg.get<const CarriedBy>(ce).hand != 0 ? "ПКМ" : "ЛКМ",
                      static_cast<double>(dot(d, f.fwd)),
                      static_cast<double>(dot(d, f.left)),
                      static_cast<double>(dot(d, f.up)), inSolid, atoms);
    }
    return true;
}

bool cmd_goto(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
              std::size_t cap) {
    if (argc < 2) {
        put(out, cap, "usage: goto <cx> <cy> <cz> | goto npc|mob|<mob>");
        return false;
    }
    if (!has_player(ctx) || ctx.stack == nullptr) {
        put(out, cap, "goto: no live player");
        return false;
    }
    Registry& reg = *ctx.ecs;
    const LayerId layer = reg.get<Transform>(ctx.player).layer;
    if (!ctx.stack->valid(layer)) {
        put(out, cap, "goto: player layer not loaded");
        return false;
    }
    const World& w = ctx.stack->layer(layer);
    int cell[3] = {0, 0, 0};
    char what[64] = "";
    Entity target = entt::null;
    if (argc >= 4) {
        for (int i = 0; i < 3; ++i) {
            int raw = 0;
            if (!parse_i32(argv[1 + i], raw)) {
                if (out && cap)
                    std::snprintf(out, cap, "goto: '%s' is not a cell coordinate",
                                  argv[1 + i]);
                return false;
            }
            cell[i] = wrap_macro(raw);
        }
    } else {
        float dist = 0.0f;
        target = nearest_body(ctx, argv[1], dist);
        if (target == entt::null) {
            if (out && cap)
                std::snprintf(out, cap, "goto: на слое нет живого тела '%s'", argv[1]);
            return false;
        }
        std::uint8_t tx = 0, ty = 0, tz = 0;
        macro_cell_of(reg.get<Transform>(target).pos, tx, ty, tz);
        cell[0] = tx;
        cell[1] = ty;
        cell[2] = tz;
        char who[48];
        describe_body(ctx, target, who, sizeof who);
        std::snprintf(what, sizeof what, " к %s за %.0f м", who, static_cast<double>(dist));
    }
    PlacedCell placed{};
    if (target != entt::null) {
        const vec3 at = reg.get<Transform>(target).pos;
        const GravityFrame gf = steer_frame_of(&w.gravity());
        struct Side {
            int c[3];
            float d2;
        };
        Side sides[4];
        for (int k = 0; k < 4; ++k) {
            Side& s = sides[k];
            for (int a = 0; a < 3; ++a) s.c[a] = cell[a];
            const int axis = k < 2 ? gf.tanA : gf.tanB;
            s.c[axis] = wrap_macro(s.c[axis] + ((k & 1) ? -1 : 1));
            const vec3 c = macro_cell_centre(static_cast<std::uint8_t>(s.c[0]),
                                             static_cast<std::uint8_t>(s.c[1]),
                                             static_cast<std::uint8_t>(s.c[2]));
            s.d2 = wrap_dist2(c, at, kWorldExtent);
        }
        std::stable_sort(sides, sides + 4,
                         [](const Side& a, const Side& b) { return a.d2 < b.d2; });
        for (const Side& s : sides) {
            const vec3 c = macro_cell_centre(static_cast<std::uint8_t>(s.c[0]),
                                             static_cast<std::uint8_t>(s.c[1]),
                                             static_cast<std::uint8_t>(s.c[2]));
            SubRayHit wall;
            if (sub_march(w.grid(), c, at, wall)) continue;
            placed = place_body_at_cell(reg, w, ctx.player, static_cast<std::uint8_t>(s.c[0]),
                                        static_cast<std::uint8_t>(s.c[1]),
                                        static_cast<std::uint8_t>(s.c[2]), 0);
            if (placed.ok && placed.supported) break;
            placed.ok = false;
        }
    }
    const bool beside = placed.ok;
    if (!beside)
        placed = place_body_at_cell(reg, w, ctx.player, static_cast<std::uint8_t>(cell[0]),
                                    static_cast<std::uint8_t>(cell[1]),
                                    static_cast<std::uint8_t>(cell[2]), 4);
    if (!placed.ok) {
        if (out && cap)
            std::snprintf(out, cap, "goto: в клетке %d %d %d и вокруг негде стоять", cell[0],
                          cell[1], cell[2]);
        return false;
    }
    char gap[64] = "";
    if (target != entt::null)
        std::snprintf(gap, sizeof gap, " | до цели %.1f м%s",
                      static_cast<double>(wrap_dist(reg.get<Transform>(ctx.player).pos,
                                                    reg.get<Transform>(target).pos,
                                                    kWorldExtent)),
                      beside ? ", рядом" : ", рядом нет места на виду — в её клетке");
    if (out && cap)
        std::snprintf(out, cap, "goto%s → клетка %u %u %u%s%s", what,
                      static_cast<std::uint32_t>(placed.cx),
                      static_cast<std::uint32_t>(placed.cy),
                      static_cast<std::uint32_t>(placed.cz),
                      placed.moved ? " (сдвинут к опоре)" : "", gap);
    return true;
}

std::uint32_t complete_goto(const ConsoleContext&, int argIndex, const char* prefix,
                            const char** out, std::uint32_t cap) {
    return argIndex == 1 ? complete_body(prefix, out, cap) : 0;
}

bool cmd_look(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
              std::size_t cap) {
    if (argc < 2) {
        put(out, cap, "usage: look <yaw> <pitch> (радианы) | look npc|mob|<mob>");
        return false;
    }
    if (!has_player(ctx) || !ctx.ecs->all_of<CameraTag>(ctx.player)) {
        put(out, cap, "look: no live camera body");
        return false;
    }
    Registry& reg = *ctx.ecs;
    CameraTag& cam = reg.get<CameraTag>(ctx.player);
    if (argc >= 3) {
        char* end1 = nullptr;
        char* end2 = nullptr;
        const float yaw = std::strtof(argv[1], &end1);
        const float pitch = std::strtof(argv[2], &end2);
        if (end1 == argv[1] || (end1 && *end1) ||
            end2 == argv[2] || (end2 && *end2) ||
            !std::isfinite(yaw) || !std::isfinite(pitch)) {
            put(out, cap, "look: yaw и pitch — конечные числа в радианах");
            return false;
        }
        cam.yaw = yaw;
        cam.pitch = pitch;
        if (out && cap)
            std::snprintf(out, cap, "look: yaw %.2f pitch %.2f", static_cast<double>(cam.yaw),
                          static_cast<double>(cam.pitch));
        return true;
    }
    float dist = 0.0f;
    const Entity target = nearest_body(ctx, argv[1], dist);
    if (target == entt::null) {
        if (out && cap)
            std::snprintf(out, cap, "look: на слое нет живого тела '%s'", argv[1]);
        return false;
    }
    const Transform& me = reg.get<Transform>(ctx.player);
    const Transform& it = reg.get<Transform>(target);
    const vec3 d{wrap_delta_f(me.pos.x + cam.eyeOffset.x, it.pos.x, kWorldExtent),
                 wrap_delta_f(me.pos.y + cam.eyeOffset.y, it.pos.y, kWorldExtent),
                 wrap_delta_f(me.pos.z + cam.eyeOffset.z, it.pos.z, kWorldExtent)};
    cam.yaw = std::atan2(d.y, d.x);
    cam.pitch = std::atan2(d.z, std::sqrt(d.x * d.x + d.y * d.y));
    char who[48];
    describe_body(ctx, target, who, sizeof who);
    if (out && cap)
        std::snprintf(out, cap, "look: на %s за %.1f м (yaw %.2f pitch %.2f)", who,
                      static_cast<double>(dist), static_cast<double>(cam.yaw),
                      static_cast<double>(cam.pitch));
    return true;
}

bool cmd_need(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
              std::size_t cap) {
    struct Band {
        const char* name;
        float Needs::* field;
    };
    static constexpr Band kBands[] = {{"food", &Needs::food},   {"water", &Needs::water},
                                      {"sleep", &Needs::sleep}, {"pee", &Needs::pee},
                                      {"poo", &Needs::poo}};
    const Band* band = nullptr;
    for (const Band& b : kBands)
        if (argc >= 2 && text_eq(argv[1], b.name)) band = &b;
    char* end = nullptr;
    const float value = argc >= 3 ? std::strtof(argv[2], &end) : 0.0f;
    if (band == nullptr || argc < 3 || end == argv[2] || (end && *end) ||
        !(value >= 0.0f && value <= kNeedMax)) {
        put(out, cap, "usage: need <food|water|sleep|pee|poo> <0..100> [self|npc]");
        return false;
    }
    if (!has_player(ctx) || ctx.pool == nullptr) {
        put(out, cap, "need: no live player");
        return false;
    }
    Entity target = ctx.player;
    if (argc >= 4 && !text_eq(argv[3], "self")) {
        float dist = 0.0f;
        target = text_eq(argv[3], "npc") ? nearest_body(ctx, "npc", dist) : entt::null;
    }
    const NpcRef* ref = target != entt::null ? ctx.ecs->try_get<NpcRef>(target) : nullptr;
    if (ref == nullptr || !ctx.pool->valid(ref->id)) {
        put(out, cap, "need: у цели нет записи с нуждами (цель — self или npc)");
        return false;
    }
    float& slot = ctx.pool->needs(ref->id).*(band->field);
    const float was = slot;
    slot = value;
    char who[48];
    describe_body(ctx, target, who, sizeof who);
    if (out && cap)
        std::snprintf(out, cap, "need: %s — %s %.1f → %.1f", who, band->name,
                      static_cast<double>(was), static_cast<double>(value));
    return true;
}

bool cmd_find(ConsoleContext&, int argc, const char* const* argv, char* out,
              std::size_t cap) {
    if (argc < 2) {
        put(out, cap, "usage: find <часть названия или id> — строки data/items.csv");
        return false;
    }
    int at = 0;
    std::uint32_t hits = 0;
    for (std::size_t i = 0; i < kItemCount; ++i) {
        if (!text_contains(kItemNames[i], argv[1]) && !text_contains(kItemIdStrs[i], argv[1]))
            continue;
        ++hits;
        if (out && cap && at >= 0 && static_cast<std::size_t>(at) + 96 < cap)
            at += std::snprintf(out + at, cap - static_cast<std::size_t>(at), "%s%s — %s",
                                at ? "; " : "", kItemIdStrs[i], kItemNames[i]);
    }
    if (hits == 0 && out && cap)
        std::snprintf(out, cap, "find: «%s» нет ни в названиях, ни в id",
                      argv[1]);
    return hits != 0;
}

bool cmd_effect(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
                std::size_t cap) {
    if (argc < 2) {
        put(out, cap, "usage: effect <effects.csv id> [self|npc|mob|<mob>]");
        return false;
    }
    if (!has_player(ctx)) {
        put(out, cap, "effect: no live player");
        return false;
    }
    EffectId id = kNoEffect;
    for (std::size_t i = 0; i < kEffectCount; ++i)
        if (text_eq(argv[1], kEffectIds[i])) id = static_cast<EffectId>(i);
    if (id == kNoEffect) {
        if (out && cap) std::snprintf(out, cap, "effect: нет строки '%s' в effects.csv", argv[1]);
        return false;
    }
    Entity target = ctx.player;
    float dist = 0.0f;
    if (argc >= 3 && !text_eq(argv[2], "self")) {
        target = nearest_body(ctx, argv[2], dist);
        if (target == entt::null) {
            if (out && cap)
                std::snprintf(out, cap, "effect: на слое нет живого тела '%s'", argv[2]);
            return false;
        }
    }
    char who[48] = "себя";
    if (target != ctx.player) describe_body(ctx, target, who, sizeof who);
    const NpcRef* ref = ctx.ecs->try_get<const NpcRef>(target);
    const bool landed =
        ctx.pool != nullptr
            ? effect_land(*ctx.ecs, *ctx.pool, target, ref != nullptr ? ref->id : kInvalidNpc,
                          id, ctx.tick)
            : effect_apply(*ctx.ecs, target, id, ctx.tick);
    if (!landed) {
        if (out && cap) std::snprintf(out, cap, "effect: %s не принял %s", who, kEffectIds[id]);
        return false;
    }
    if (out && cap && kEffectTable[id].op == EffectOp::Bar)
        std::snprintf(out, cap, "effect %s (%s) → %s, %+g в бар", kEffectIds[id], kEffectNames[id],
                      who, static_cast<double>(kEffectTable[id].value));
    else if (out && cap)
        std::snprintf(out, cap, "effect %s (%s) → %s, %u мс", kEffectIds[id], kEffectNames[id],
                      who, static_cast<std::uint32_t>(kEffectTable[id].durTicks * kSimStepMs));
    return true;
}

std::uint32_t complete_effect(const ConsoleContext&, int argIndex, const char* prefix,
                              const char** out, std::uint32_t cap) {
    if (argIndex == 2) return complete_body(prefix, out, cap);
    if (argIndex != 1) return 0;
    std::uint32_t n = 0;
    for (std::size_t i = 0; i < kEffectCount && n < cap; ++i)
        if (text_starts(kEffectIds[i], prefix)) out[n++] = kEffectIds[i];
    return n;
}

bool cmd_npc(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
             std::size_t cap) {
    if (argc < 2) {
        put(out, cap, "usage: npc <faction> — Tab lists factions");
        return false;
    }
    if (!has_player(ctx) || ctx.pool == nullptr || ctx.stack == nullptr ||
        ctx.catalog == nullptr || ctx.floors == nullptr || ctx.streamer == nullptr) {
        put(out, cap, "npc: no live player or floor wiring");
        return false;
    }
    if (!ctx.stack->valid(ctx.ecs->get<Transform>(ctx.player).layer)) {
        put(out, cap, "npc: player layer not loaded");
        return false;
    }
    std::size_t f = kFactionCount;
    for (std::size_t i = 0; i < kFactionCount; ++i)
        if (text_eq(argv[1], faction_token(static_cast<Faction>(i)))) f = i;
    if (f == kFactionCount) {
        if (out && cap) std::snprintf(out, cap, "npc: нет фракции '%s'", argv[1]);
        return false;
    }
    const FloorDef* def = ctx.catalog->claimed(ctx.currentFloor);
    if (def == nullptr || def->kind == FloorKind::Count) {
        put(out, cap, "npc: у этажа нет модуля");
        return false;
    }
    FloorSpec spec = floor_spec(def->kind);
    spec.population = 1;
    for (std::uint8_t& m : spec.factionMix) m = 0;
    spec.factionMix[f < kSocietyCount ? f : 0] = 1;
    NpcPool& pool = *ctx.pool;
    const NpcId id = seed_floor_from_spec(
        pool, ctx.currentFloor, spec,
        static_cast<std::uint32_t>(ctx.tick) * 0x9e3779b9u ^ 0x6e7063u);
    if (id == kInvalidNpc) {
        put(out, cap, "npc: пул записей полон");
        return false;
    }
    if (f == kFactionOwn) pool.faction(id) = kFactionOwn;

    Registry& reg = *ctx.ecs;
    const Transform& me = reg.get<Transform>(ctx.player);
    const LayerId layer = me.layer;
    const CameraTag* cam = reg.try_get<CameraTag>(ctx.player);
    const vec3 fwd =
        cam != nullptr
            ? camera_forward(cam->yaw, 0.0f,
                             steer_frame_of(&ctx.stack->layer(layer).gravity()))
            : vec3{1.0f, 0.0f, 0.0f};
    std::uint8_t cx = 0, cy = 0, cz = 0;
    macro_cell_of(me.pos + fwd * kCellSize, cx, cy, cz);
    pool.cx(id) = cx;
    pool.cy(id) = cy;
    pool.cz(id) = cz;
    const Entity e = embody(reg, pool, id, layer);
    const PlacedCell placed =
        e != entt::null ? place_body_at_cell(reg, ctx.stack->layer(layer), e, cx, cy, cz, 3)
                        : PlacedCell{};
    if (!placed.ok) {
        if (e != entt::null) reg.destroy(e);
        pool.set_embodied(id, false);
        put(out, cap, "npc: перед камерой негде стоять — запись осталась без тела");
        return false;
    }
    pool.cx(id) = placed.cx;
    pool.cy(id) = placed.cy;
    pool.cz(id) = placed.cz;
    ctx.streamer->add_body(*ctx.floors, ctx.currentFloor, e);
    char who[48];
    describe_body(ctx, e, who, sizeof who);
    if (out && cap)
        std::snprintf(out, cap, "npc: %s → клетка %u %u %u", who,
                      static_cast<std::uint32_t>(placed.cx),
                      static_cast<std::uint32_t>(placed.cy),
                      static_cast<std::uint32_t>(placed.cz));
    return true;
}

std::uint32_t complete_npc(const ConsoleContext&, int argIndex, const char* prefix,
                           const char** out, std::uint32_t cap) {
    if (argIndex != 1) return 0;
    std::uint32_t n = 0;
    for (std::size_t i = 0; i < kFactionCount && n < cap; ++i) {
        const char* t = faction_token(static_cast<Faction>(i));
        if (text_starts(t, prefix)) out[n++] = t;
    }
    return n;
}

bool cmd_macro(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
               std::size_t cap) {
    if (argc >= 2) {
        std::uint64_t t = 0;
        if (!parse_u64(argv[1], t)) {
            put(out, cap, "usage: macro [sim_tick]");
            return false;
        }
        const WorldCalendar cal = calendar_at(t);
        if (out && cap)
            std::snprintf(out, cap,
                          "macro: t=%" PRIu64 " yr=%" PRIu32 " shift=%" PRIu64 "(%" PRIu32
                          "/%" PRIu32 ") cyc=%" PRIu64 "(%" PRIu32 "/%" PRIu32
                          ") step=%" PRIu64 " day=%.1f",
                          cal.simTick, cal.year, cal.shift,
                          static_cast<std::uint32_t>(cal.shiftInYear), kShiftsPerYear,
                          cal.cycle, static_cast<std::uint32_t>(cal.cycleInYear), kCyclesPerYear,
                          cal.macroStep,
                          static_cast<double>(calendar_day_tenths(t)) * 0.1);
        return true;
    }
    if (ctx.macro != nullptr && ctx.pool != nullptr) {
        const MacroDemographics d = macro_collect_demographics(*ctx.pool, *ctx.macro);
        (void)macro_format_summary(d, out, cap);
        return true;
    }
    const std::uint64_t t = ctx.macro != nullptr ? ctx.macro->world_clock() : ctx.tick;
    const WorldCalendar cal = calendar_at(t);
    if (out && cap)
        std::snprintf(out, cap,
                      "macro: t=%" PRIu64 " yr=%" PRIu32 " shift=%" PRIu64 "(%" PRIu32
                      "/%" PRIu32 ") cyc=%" PRIu64 "(%" PRIu32 "/%" PRIu32
                      ") step=%" PRIu64 " day=%.1f (sim %s)",
                      cal.simTick, cal.year, cal.shift,
                      static_cast<std::uint32_t>(cal.shiftInYear), kShiftsPerYear,
                      cal.cycle, static_cast<std::uint32_t>(cal.cycleInYear), kCyclesPerYear,
                      cal.macroStep, static_cast<double>(calendar_day_tenths(t)) * 0.1,
                      ctx.macro != nullptr ? "wired" : "unwired");
    return true;
}

bool cmd_anomaly(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
                 std::size_t cap) {
    int floor = ctx.currentFloor;
    std::uint64_t t = ctx.tick;
    if (argc >= 2 && !parse_i32(argv[1], floor)) {
        put(out, cap, "usage: anomaly [floor] [sim_tick] [seed]");
        return false;
    }
    if (argc >= 3 && !parse_u64(argv[2], t)) {
        put(out, cap, "usage: anomaly [floor] [sim_tick] [seed]");
        return false;
    }
    std::uint32_t seed =
        ctx.streamer != nullptr && ctx.floors != nullptr
            ? ctx.streamer->floor_seed_of(*ctx.floors, floor)
            : 0u;
    if (argc >= 4 && !parse_u32(argv[3], seed)) {
        put(out, cap, "usage: anomaly [floor] [sim_tick] [seed]");
        return false;
    }
    GravityFrame gf = regime_frame(GravityRegime::NegZ);
    if (has_player(ctx) && ctx.stack != nullptr) {
        const LayerId layer = ctx.ecs->get<Transform>(ctx.player).layer;
        if (ctx.stack->valid(layer)) gf = steer_frame_of(&ctx.stack->layer(layer).gravity());
    }
    const SlabTrainSample s = slab_train_sample(seed, floor, t, gf);
    int hx = 0, hy = 0, hz = 0;
    slab_train_cell_at(s.route, s.headCell, hx, hy, hz);
    if (out && cap)
        std::snprintf(out, cap,
                      "anomaly slab_train: f=%d t=%" PRIu64 " seed=%" PRIu32
                      " axis=%d dir=%+d head=(%d,%d,%d) slice=%d pos=(%.1f,%.1f,%.1f)"
                      " lap=%" PRIu64 " bell=%u",
                      floor, t, seed, s.route.travelAxis, s.route.dir, hx, hy, hz,
                      s.subSlice, static_cast<double>(s.headPos.x),
                      static_cast<double>(s.headPos.y), static_cast<double>(s.headPos.z),
                      s.route.lapTicks, s.bellDue ? 1u : 0u);
    return true;
}

bool cmd_net(ConsoleContext& ctx, int argc, const char* const* argv, char* out,
             std::size_t cap) {
    if (argc >= 2) {
        const NetworkDomain d = network_id_by_name(argv[1]);
        if (!network_valid(d)) {
            if (out && cap)
                std::snprintf(out, cap,
                              "net: unknown domain '%s' — Tab lists data/networks.csv ids",
                              argv[1]);
            return false;
        }
        const std::size_t idx = static_cast<std::size_t>(d);
        const NetworkDef& def = network_def(d);
        if (!out || cap == 0) return true;
        int at = std::snprintf(out, cap,
                               "net %s: hops=%u nom=%u mode=%u leak=%u/s phases=%u",
                               kNetworkIds[idx], static_cast<std::uint32_t>(def.maxHops),
                               static_cast<std::uint32_t>(def.nominalLevel),
                               static_cast<std::uint32_t>(def.breachMode),
                               static_cast<std::uint32_t>(def.leakAtomsPerSec),
                               static_cast<std::uint32_t>(def.usesPhases));
        if (ctx.network != nullptr && ctx.network->built() && at > 0 &&
            static_cast<std::size_t>(at) < cap) {
            std::uint32_t domSources = 0u;
            std::uint32_t domSwitches = 0u;
            std::uint32_t domSwitchesOn = 0u;
            for (const NetworkNode& nd : ctx.network->nodes) {
                if (nd.domain != static_cast<std::uint8_t>(d)) continue;
                if (nd.kind == static_cast<std::uint8_t>(NetworkNodeKind::Source))
                    ++domSources;
                else if (nd.kind == static_cast<std::uint8_t>(NetworkNodeKind::Switch)) {
                    ++domSwitches;
                    if (nd.enabled != 0u) ++domSwitchesOn;
                }
            }
            at += std::snprintf(out + at, cap - static_cast<std::size_t>(at),
                                " | sources=%u switches=%u/%u energized=%zu epoch=%" PRIu64
                                " breaches=%" PRIu32 " outages=%" PRIu32,
                                domSources, domSwitchesOn, domSwitches,
                                ctx.network->energizedCount[idx], ctx.network->epoch,
                                ctx.network->totalBreaches, ctx.network->totalOutages);
            if (has_player(ctx) && at > 0 && static_cast<std::size_t>(at) < cap) {
                const std::uint8_t lvl = network_pos_level(
                    *ctx.network, d, ctx.ecs->get<Transform>(ctx.player).pos, ctx.tick);
                std::snprintf(out + at, cap - static_cast<std::size_t>(at), " at_player=%u",
                              static_cast<std::uint32_t>(lvl));
            }
        }
        return true;
    }
    if (!out || cap == 0) return true;
    if (ctx.network != nullptr && ctx.network->built()) {
        std::uint32_t switches = 0u;
        std::uint32_t switchesOn = 0u;
        for (const NetworkNode& nd : ctx.network->nodes) {
            if (nd.kind == static_cast<std::uint8_t>(NetworkNodeKind::Switch)) {
                ++switches;
                if (nd.enabled != 0u) ++switchesOn;
            }
        }
        int at = std::snprintf(out, cap,
                               "net: epoch=%" PRIu64 " sources=%u switches=%u/%u nodes=%zu"
                               " routes=%zu breaches=%" PRIu32 " outages=%" PRIu32 " |",
                               ctx.network->epoch,
                               static_cast<std::uint32_t>(ctx.network->sourceCount),
                               switchesOn, switches,
                               ctx.network->nodes.size(),
                               ctx.network->routes.size(),
                               ctx.network->totalBreaches,
                               ctx.network->totalOutages);
        for (std::size_t i = 0;
             i < kNetworkCount && at > 0 && static_cast<std::size_t>(at) < cap; ++i)
            at += std::snprintf(out + at, cap - static_cast<std::size_t>(at), " %s=%zu",
                                kNetworkIds[i], ctx.network->energizedCount[i]);
        return true;
    }
    int at = std::snprintf(out, cap, "net (table):");
    for (std::size_t i = 0;
         i < kNetworkCount && at > 0 && static_cast<std::size_t>(at) < cap; ++i)
        at += std::snprintf(out + at, cap - static_cast<std::size_t>(at),
                            " %s(hops=%u,nom=%u)", kNetworkIds[i],
                            static_cast<std::uint32_t>(kNetworkTable[i].maxHops),
                            static_cast<std::uint32_t>(kNetworkTable[i].nominalLevel));
    return true;
}

std::uint32_t complete_net(const ConsoleContext&, int argIndex, const char* prefix,
                           const char** out, std::uint32_t cap) {
    if (argIndex != 1 || !out || cap == 0) return 0;
    std::uint32_t n = 0;
    for (std::size_t i = 0; i < kNetworkCount && n < cap; ++i)
        if (text_starts(kNetworkIds[i], prefix)) out[n++] = kNetworkIds[i];
    return n;
}

bool cmd_lift_time(ConsoleContext&, int argc, const char* const* argv, char* out,
                   std::size_t cap) {
    int from = 0;
    int to = 0;
    if (argc < 3 || !parse_i32(argv[1], from) || !parse_i32(argv[2], to)) {
        put(out, cap, "usage: lift_time <from> <to>");
        return false;
    }
    const std::uint32_t ms = elevator_ride_ms(from, to);
    const std::uint32_t ticks = elevator_ride_ticks(from, to);
    if (out && cap)
        std::snprintf(out, cap, "lift_time: %d -> %d: %" PRIu32 " ms (%" PRIu32 " ticks, %.2f s)",
                      from, to, ms, ticks, static_cast<double>(ms) * 0.001);
    return true;
}

std::uint32_t complete_lift_time(const ConsoleContext& ctx, int argIndex,
                                 const char* prefix, const char** out,
                                 std::uint32_t cap) {
    if (argIndex != 1 && argIndex != 2) return 0;
    return complete_teleport(ctx, 1, prefix, out, cap);
}

constexpr const char* kMatFilterTokens[] = {
    "solid", "liquid", "gas", "emit", "transp", "hazard", "blast", "unbrk",
};

const char* mat_phase_name(MatPhase p) {
    switch (p) {
    case MatPhase::Solid:  return "solid";
    case MatPhase::Liquid: return "liquid";
    case MatPhase::Gas:    return "gas";
    }
    return "solid";
}

bool mat_matches_filter(CellType i, const char* filter) {
    if (text_eq(filter, "solid"))  return material_phase(i) == MatPhase::Solid;
    if (text_eq(filter, "liquid")) return material_phase(i) == MatPhase::Liquid;
    if (text_eq(filter, "gas"))    return material_phase(i) == MatPhase::Gas;
    if (text_eq(filter, "emit"))   return material_emits_light(i);
    if (text_eq(filter, "transp")) return material_passes_light(i);
    if (text_eq(filter, "hazard")) return kMatDamageHps[i] > 0.0f;
    if (text_eq(filter, "blast"))  return kMatBlastGPerKg[i] > 0.0f;
    if (text_eq(filter, "unbrk"))  return kMatHardness[i] == kHardnessUnbreakable;
    return false;
}

bool is_mat_filter(const char* token) {
    for (const char* f : kMatFilterTokens)
        if (text_eq(token, f)) return true;
    return false;
}

std::uint32_t complete_mat_name(const ConsoleContext&, int argIndex,
                                const char* prefix, const char** out,
                                std::uint32_t cap) {
    if (argIndex != 1 || !out || cap == 0) return 0;
    std::uint32_t n = 0;
    for (CellType i = 0; i < kMatCount && n < cap; ++i)
        if (text_starts(kMatNames[i], prefix)) out[n++] = kMatNames[i];
    return n;
}

std::uint32_t complete_materials(const ConsoleContext& ctx, int argIndex,
                                 const char* prefix, const char** out,
                                 std::uint32_t cap) {
    if (argIndex != 1 || !out || cap == 0) return 0;
    std::uint32_t n = 0;
    for (const char* f : kMatFilterTokens)
        if (n < cap && text_starts(f, prefix)) out[n++] = f;
    n += complete_mat_name(ctx, argIndex, prefix, out + n, cap - n);
    return n;
}

bool cmd_materials(ConsoleContext&, int argc, const char* const* argv,
                   char* out, std::size_t cap) {
    if (argc < 2) {
        std::uint32_t baseN = 0, rubbleN = 0;
        std::uint32_t solidN = 0, liquidN = 0, gasN = 0;
        std::uint32_t mediumN = 0, emitN = 0, transpN = 0;
        std::uint32_t dmgN = 0, blastN = 0, unbrkN = 0;
        for (CellType i = 0; i < kMatCount; ++i) {
            if (text_starts(kMatNames[i], "rubble_")) ++rubbleN;
            else ++baseN;
            const MatPhase ph = material_phase(i);
            if (ph == MatPhase::Solid) ++solidN;
            else if (ph == MatPhase::Liquid) ++liquidN;
            else ++gasN;
            if (material_is_medium(i)) ++mediumN;
            if (material_emits_light(i)) ++emitN;
            if (material_passes_light(i)) ++transpN;
            if (kMatDamageHps[i] > 0.0f) ++dmgN;
            if (kMatBlastGPerKg[i] > 0.0f) ++blastN;
            if (kMatHardness[i] == kHardnessUnbreakable) ++unbrkN;
        }
        if (out && cap)
            std::snprintf(out, cap,
                          "materials: %u total (%u base, %u rubble) | solid=%u liquid=%u gas=%u | "
                          "medium=%u emit=%u transp=%u dmg=%u blast=%u unbrk=%u | Tab: <name|id|filter>",
                          static_cast<std::uint32_t>(kMatCount), baseN, rubbleN,
                          solidN, liquidN, gasN, mediumN, emitN, transpN, dmgN,
                          blastN, unbrkN);
        return true;
    }

    if (is_mat_filter(argv[1])) {
        std::uint32_t hits = 0;
        for (CellType i = 0; i < kMatCount; ++i)
            if (mat_matches_filter(i, argv[1])) ++hits;
        if (!out || cap == 0) return true;
        int at = std::snprintf(out, cap, "materials %s (%u):", argv[1], hits);
        for (CellType i = 0; i < kMatCount && at > 0 && static_cast<std::size_t>(at) < cap; ++i) {
            if (!mat_matches_filter(i, argv[1])) continue;
            at += std::snprintf(out + at, cap - static_cast<std::size_t>(at),
                                " %s", kMatNames[i]);
        }
        return true;
    }

    CellType id = material_id_by_name(argv[1]);
    if (id >= kMatCount) {
        std::uint32_t parsed = 0;
        if (parse_u32(argv[1], parsed) && parsed < kMatCount)
            id = static_cast<CellType>(parsed);
    }
    if (id >= kMatCount) {
        if (out && cap)
            std::snprintf(out, cap,
                          "materials: unknown '%s' — Tab lists names & filters",
                          argv[1]);
        return false;
    }
    if (!out || cap == 0) return true;
    char hardBuf[16];
    if (kMatHardness[id] == kHardnessUnbreakable)
        std::snprintf(hardBuf, sizeof hardBuf, "unbrk");
    else
        std::snprintf(hardBuf, sizeof hardBuf, "%u",
                      static_cast<std::uint32_t>(kMatHardness[id]));
    int at = std::snprintf(
        out, cap,
        "mat #%u %s: %s hard=%s rho=%.1f flow=%.2f diff=%.2f rgb=(%.2f,%.2f,%.2f) snd=%.0fm/s",
        static_cast<std::uint32_t>(id), kMatNames[id],
        mat_phase_name(material_phase(id)), hardBuf,
        static_cast<double>(kMatDensity[id]),
        static_cast<double>(kMatFlow[id]),
        static_cast<double>(kMatDiffusion[id]),
        static_cast<double>(kMatAlbedoR[id]),
        static_cast<double>(kMatAlbedoG[id]),
        static_cast<double>(kMatAlbedoB[id]),
        static_cast<double>(kMatSoundMps[id]));
    if (material_passes_light(id) && at > 0 && static_cast<std::size_t>(at) < cap)
        at += std::snprintf(out + at, cap - static_cast<std::size_t>(at), " transp");
    if (material_emits_light(id) && at > 0 && static_cast<std::size_t>(at) < cap)
        at += std::snprintf(out + at, cap - static_cast<std::size_t>(at),
                            " light=%.1fm/%.2f",
                            static_cast<double>(kMatLightRadiusMm[id]) * 0.001,
                            static_cast<double>(kMatLightIntensityE3[id]) * 0.001);
    if (kMatDamageHps[id] > 0.0f && at > 0 && static_cast<std::size_t>(at) < cap)
        at += std::snprintf(out + at, cap - static_cast<std::size_t>(at),
                            " dmg=%.0f/s(ch%u)",
                            static_cast<double>(kMatDamageHps[id]),
                            static_cast<std::uint32_t>(kMatDamageChannel[id]));
    if (kMatBlastGPerKg[id] > 0.0f && at > 0 && static_cast<std::size_t>(at) < cap)
        at += std::snprintf(out + at, cap - static_cast<std::size_t>(at),
                            " blast=%.1fg/kg->%s",
                            static_cast<double>(kMatBlastGPerKg[id]),
                            kMatNames[material_blast_product(id)]);
    if (kMatRubbleOf[id] != id && at > 0 && static_cast<std::size_t>(at) < cap)
        std::snprintf(out + at, cap - static_cast<std::size_t>(at),
                      " rubble=%s", kMatNames[kMatRubbleOf[id]]);
    return true;
}

} // namespace

bool console_register_defaults(Console& con) {
    bool ok = true;
    ok &= con.add({"help", "help", "list every command", cmd_help, nullptr});
    ok &= con.add({"spawn", "spawn <mob> [count]",
                   "spawn monsters from the mob table beside the player",
                   cmd_spawn, complete_spawn});
    ok &= con.add({"god", "god", "toggle player invulnerability", cmd_god,
                   nullptr});
    ok &= con.add({"noclip", "noclip", "toggle fly-through-walls", cmd_noclip,
                   nullptr});
    ok &= con.add({"teleport", "teleport <floor>",
                   "jump to any registered floor", cmd_teleport,
                   complete_teleport});
    ok &= con.add({"tp", "tp <floor>", "alias of teleport", cmd_teleport,
                   complete_teleport});
    ok &= con.add({"fasttravel", "fasttravel <floor>",
                   "hub jump to an unlocked floor (lattice cabin boarding)",
                   cmd_fasttravel, complete_fasttravel});
    ok &= con.add({"ft", "ft <floor>", "alias of fasttravel", cmd_fasttravel,
                   complete_fasttravel});

    ok &= con.add({"carve", "carve [radius] [power]",
                   "blast a sphere out of the world ahead of the camera",
                   cmd_carve, nullptr});
    ok &= con.add({"sphere", "sphere <material> [radius_m]",
                   "spawn a sphere of any materials.csv row ahead of the camera",
                   cmd_sphere, complete_mat_name});
    ok &= con.add({"spawn_ball", "spawn_ball [radius_m] [density]",
                   "spawn a rigid-core test ball (default steel, 100=hollow)",
                   cmd_spawn_ball, nullptr});
    ok &= con.add({"spawn_box", "spawn_box [hx hy hz]",
                   "spawn a tumbling rigid-core box (contact spheres)",
                   cmd_spawn_box, nullptr});
    ok &= con.add({"spawn_chain", "spawn_chain [n] [free|rod]",
                   "spawn rope-linked balls; anchored overhead by default",
                   cmd_spawn_chain, nullptr});
    ok &= con.add({"cut_link", "cut_link",
                   "sever the nearest joint link within reach",
                   cmd_cut_link, nullptr});
    ok &= con.add({"carry", "carry [toss_speed]",
                   "pick up the nearest body; carry again to toss it",
                   cmd_carry, nullptr});
    ok &= con.add({"prop", "prop <id|row#>",
                   "spawn a props.csv prop on the floor ahead (charge rows too)",
                   cmd_prop, complete_prop});
    ok &= con.add({"crate", "crate <kind>",
                   "place a filled data/containers.csv container on the floor ahead",
                   cmd_crate, complete_crate});
    ok &= con.add({"give", "give <item> [count]",
                   "spawn an item from data/items.csv into the pack",
                   cmd_give, complete_item});
    ok &= con.add({"drop", "drop <item> [count]",
                   "lay an item from data/items.csv on the floor ahead",
                   cmd_drop, complete_item});
    ok &= con.add({"use", "use <item>",
                   "use an item from the pack (same door as the inventory key)",
                   cmd_use, complete_item});
    ok &= con.add({"deal", "deal give|take <item> [n] | deal sign",
                   "move n of an item onto the open deal's scales (minus takes back), "
                   "or sign it (same requests as the deal window)",
                   cmd_deal, complete_deal});
    ok &= con.add({"answer", "answer <n>",
                   "pick answer n of the open conversation (same request as a click)",
                   cmd_answer, nullptr});
    ok &= con.add({"wait", "wait <ticks>", "pause an --exec script for sim ticks",
                   cmd_wait, nullptr});
    ok &= con.add({"gear", "gear",
                   "show equipped decisions and wearable inventory slots",
                   cmd_gear, nullptr});
    ok &= con.add({"equip", "equip <item id|slot 0..63> [rmb]",
                   "equip an item by id or inventory slot (see `gear`)",
                   cmd_equip, complete_item});
    ok &= con.add({"unequip", "unequip <lmb|rmb|armor>",
                   "clear an equip decision back to fists/none",
                   cmd_unequip, nullptr});
    ok &= con.add({"spawn_test_ball", "spawn_test_ball",
                   "alias for spawn_ball",
                   cmd_spawn_ball, nullptr});
    // Every request row shares one handler — argv[0] selects the bit.
    for (const RequestRow& row : kRequestRows)
        ok &= con.add({row.name, row.name, row.help, cmd_request, nullptr});
    ok &= con.add({"attr", "attr [str|agi|int|cha|wil|end|vit|spd]",
                   "list the sheet, or spend one unspent attribute point",
                   cmd_attr, complete_attr});
    ok &= con.add({"perk", "perk [id]",
                   "list perks and points, or take one for the camera holder",
                   cmd_perk, complete_perk});
    ok &= con.add({"pos", "pos",
                   "print the camera body's floor, position, cell and speed",
                   cmd_pos, nullptr});
    ok &= con.add({"goto", "goto <cx> <cy> <cz> | goto npc|mob|<mob>",
                   "move the camera body to a cell, or beside the nearest live body",
                   cmd_goto, complete_goto});
    ok &= con.add({"need", "need <band> <0..100> [self|npc]",
                   "set a need of the camera body or the nearest resident",
                   cmd_need, nullptr});
    ok &= con.add({"find", "find <text>",
                   "list data/items.csv rows whose name or id contains the text",
                   cmd_find, nullptr});
    ok &= con.add({"look", "look <yaw> <pitch> | look npc|mob|<mob>",
                   "turn the camera body, or aim it at the nearest live body",
                   cmd_look, complete_goto});
    ok &= con.add({"effect", "effect <id> [self|npc|mob|<mob>]",
                   "apply an effects.csv row to yourself or the nearest body",
                   cmd_effect, complete_effect});
    ok &= con.add({"npc", "npc <faction>",
                   "seed one resident of a faction on this floor, a cell ahead",
                   cmd_npc, complete_npc});
    ok &= con.add({"macro", "macro [sim_tick]",
                   "print WorldCalendar and MacroSim demographics summary",
                   cmd_macro, nullptr});
    ok &= con.add({"anomaly", "anomaly [floor] [sim_tick] [seed]",
                   "sample deterministic slab_train trajectory for floor and tick",
                   cmd_anomaly, nullptr});
    ok &= con.add({"net", "net [power|water|gas|vent]",
                   "inspect data/networks.csv domains and live NetworkField state",
                   cmd_net, complete_net});
    ok &= con.add({"lift_time", "lift_time <from> <to>",
                   "print elevator ride duration in ms and sim ticks between floors",
                   cmd_lift_time, complete_lift_time});
    ok &= con.add({"materials", "materials [name|id|filter]",
                   "inspect data/materials.csv summary and material properties",
                   cmd_materials, complete_materials});
    ok &= con.add({"textures", "textures [name|id|filter]",
                   "alias of materials (inspect material/texture rows)",
                   cmd_materials, complete_materials});
    return ok;
}

} // namespace giga::game
