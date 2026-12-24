#include "app/console.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "app/console_put.h"
#include "ecs/components.h"
#include "game/combat.h"
#include "game/effect.h"
#include "game/encumbrance.h"
#include "game/needs_step.h"
#include "game/save.h"
#include "game/condition.h"
#include "game/look.h"
#include "game/npc_pool.h"
#include "game/body_frame.h"
#include "game/body_pose.h"
#include "game/body_sheet.h"
#include "game/rpg.h"
#include "game/wear.h"
#include "game/xp.h"
#include "sim/camera.h"
#include "sim/physics.h"
#include "sim/rigid.h"
#include "core/text.h"
#include "core/wrap.h"
#include "world/types.h"

namespace giga::game {

namespace {

void put(char* out, std::size_t cap, const char* msg) {
    if (!out || cap == 0) return;
    std::snprintf(out, cap, "%s", msg);
}

}

bool Console::add(const ConsoleCommand& cmd) {
    if (!cmd.name || !*cmd.name || !cmd.run) return false;
    if (count_ >= kMaxCommands) return false;
    if (find(cmd.name)) return false;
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
    if (!inWord) wordStart = line + std::strlen(line);

    if (wordsBefore == 0) {
        std::uint32_t n = 0;
        for (std::size_t i = 0; i < count_ && n < cap; ++i)
            if (text_starts(commands_[i].name, wordStart)) out[n++] = commands_[i].name;
        return n;
    }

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
    put(out, cap, "commands are listed below — <> required, [] optional");
    return true;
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
    put(out, cap, on ? "noclip ON (fly)" : "noclip OFF (walk)");
    return true;
}

struct RequestRow {
    const char* name;
    const char* help;
    ConsoleRequest req;
};

constexpr RequestRow kRequestRows[] = {
    {"menu", "toggle the pause menu", ConsoleRequest::Menu},
    {"quit", "quit to desktop", ConsoleRequest::Quit},
    {"hud", "toggle the frame rate line", ConsoleRequest::Hud},
    {"console", "toggle this console", ConsoleRequest::Console},
    {"mouselook", "toggle mouse look", ConsoleRequest::Mouselook},
    {"save", "save the run", ConsoleRequest::Save},
    {"load", "load the saved run", ConsoleRequest::Load},
    {"relief", "relieve bladder and bowel here (a deed, takes time)", ConsoleRequest::Relief},
    {"interact", "take the offered job / use what is in front",
     ConsoleRequest::Interact},
    {"grenade", "pull the pin on the best grenade carried", ConsoleRequest::Throw},
    {"elevator", "toggle the elevator menu (stand in a shaft)",
     ConsoleRequest::Elevator},
    {"craft", "toggle the crafting window", ConsoleRequest::Craft},
    {"journal", "toggle the desire journal", ConsoleRequest::Journal},
    {"inventory", "toggle the inventory grid", ConsoleRequest::Inventory},
};

BodySheet seat_sheet(ConsoleContext& ctx) {
    return ctx.ecs != nullptr && ctx.pool != nullptr
               ? body_sheet(*ctx.ecs, *ctx.pool, ctx.player)
               : BodySheet{};
}

bool cmd_attr(ConsoleContext& ctx, int argc, const char* const* argv,
              char* out, std::size_t cap) {
    if (!out || cap == 0) return false;
    const BodySheet sheet = seat_sheet(ctx);
    RpgStats* const rs = sheet.rpg;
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
    const bool ok = spend_attr_point(sheet, static_cast<Attr>(a));
    std::snprintf(out, cap, "attr %s: %s, теперь %u, очков %u, HP %u, пси %u/%u", kAttrTag[a],
                  ok ? "+1" : "отказ: очков нет или потолок", rs->attr[a], rs->attrPoints,
                  body_ceiling(*ctx.ecs, ctx.player, Quantity::Hpmax, ctx.tick), rs->psi,
                  body_ceiling(*ctx.ecs, ctx.player, Quantity::Psimax, ctx.tick));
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
    const BodySheet sheet = seat_sheet(ctx);
    const RpgStats* const rs = sheet.rpg;
    if (rs == nullptr) {
        std::snprintf(out, cap, "perk: у носителя камеры нет листа");
        return false;
    }
    const PerkMask allowed = perks_allowed({.view = ctx.cond, .self = {ctx.player}});
    if (argc < 2 || !argv[1] || !argv[1][0]) {
        int at = std::snprintf(out, cap, "очков %u:", perk_points(*rs, *sheet.row));
        for (PerkId p = 0; p < kPerkCount && at > 0 && static_cast<std::size_t>(at) < cap; ++p) {
            const bool gate =
                !has_perk(*rs, p) && !perk_in(allowed, p) && kPerkTable[p].need != kNoCond;
            at += std::snprintf(out + at, cap - static_cast<std::size_t>(at), " %s%s (%s%s%s)",
                                has_perk(*rs, p) ? "+" : "", kPerkIds[p], kPerkNames[p],
                                gate ? "; нужно " : "",
                                gate ? kCondIds[kPerkTable[p].need] : "");
        }
        return true;
    }
    for (PerkId p = 0; p < kPerkCount; ++p) {
        if (!text_eq(argv[1], kPerkIds[p])) continue;
        const bool gate =
            !has_perk(*rs, p) && !perk_in(allowed, p) && kPerkTable[p].need != kNoCond;
        const bool ok =
            ctx.pool != nullptr && grant_perk(*ctx.ecs, *ctx.pool, ctx.player, p, allowed);
        const char* why = ok     ? "взят"
                          : gate ? "отказ: условие ложно"
                                 : "отказ: очков нет, уже взят или нет ранга";
        std::snprintf(out, cap, "perk %s: %s%s%s, очков %u", kPerkIds[p], why,
                      gate ? " — " : "", gate ? kCondIds[kPerkTable[p].need] : "",
                      perk_points(*rs, *sheet.row));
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
    // unreachable via a registered name
    put(out, cap, "request: unknown row");
    return false;
}

bool cmd_carve(ConsoleContext& ctx, int argc, const char* const* argv,
               char* out, std::size_t cap) {
    if (argc != 2) {
        if (out && cap) std::snprintf(out, cap, "carve <joules>");
        return false;
    }
    char* end = nullptr;
    const float energy = std::strtof(argv[1], &end);
    if (end == argv[1] || (end && *end) || !(energy > 0.0f) || !std::isfinite(energy)) {
        if (out && cap)
            std::snprintf(out, cap, "carve: '%s' is not an energy (joules)", argv[1]);
        return false;
    }
    ctx.carveEnergy = energy;
    if (out && cap)
        std::snprintf(out, cap, "carve: %.0f J — next tick", static_cast<double>(energy));
    return true;
}

bool cmd_carry(ConsoleContext& ctx, int argc, const char* const* argv,
               char* out, std::size_t cap) {
    if (!ctx.ecs || ctx.player == entt::null || !ctx.ecs->valid(ctx.player)) {
        if (out && cap) put(out, cap, "carry: player or ecs missing");
        return false;
    }
    float throwSpeed = kMotorSpeedMps;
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
    for (int hand = 0; hand < 2; ++hand)
        if (anchor_loaded(*ctx.ecs, ctx.player, body_hand_node(*ctx.ecs, ctx.player, hand)))
            freeHands &= static_cast<std::uint8_t>(~(1u << hand));
    if (freeHands == 0) {
        if (out && cap) put(out, cap, "carry: обе руки заняты");
        return false;
    }
    // Дотянуться на 2.5 м — та же дистанция, что у обычной интеракции.
    const Entity taken =
        carry_nearest_body(*ctx.ecs, ctx.player, gf, 2.5f, freeHands,
                           body_carry_force(*ctx.ecs, ctx.player, ctx.tick));
    if (taken == entt::null) {
        if (out && cap) put(out, cap, "carry: nothing within reach");
        return false;
    }
    if (out && cap) put(out, cap, "carry: picked up (carry again to toss it)");
    return true;
}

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

EquipSlot slot_word(const char* w) {
    if (text_eq(w, "lmb")) return hand_slot(false);
    if (text_eq(w, "rmb")) return hand_slot(true);
    for (std::size_t r = 0; r < kPersonSlots; ++r)
        if (text_eq(w, slot_name(slot_of_row(r)))) return slot_of_row(r);
    return EquipSlot::None;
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
    const EquipSlot to = argc >= 3 ? slot_word(argv[2]) : EquipSlot::None;
    if (argc >= 3 && to == EquipSlot::None) {
        if (out && cap)
            std::snprintf(out, cap, "equip: '%s' is not lmb|rmb|<body part of data/prop_forms.csv>",
                          argv[2]);
        return false;
    }
    const auto cell = static_cast<std::uint8_t>(idx);
    const ItemId item = inv.slots[idx].item;
    Deed deed;
    deed.object = bag_ref(cell);
    deed.verb = kVerbWear;
    deed.slot = static_cast<std::uint8_t>(
        to != EquipSlot::None || !item_valid(item) ? to : role_slot(item_def(item).equipRole));
    if (!wear(*ctx.ecs, *ctx.pool, ctx.player, id, deed)) {
        if (out && cap)
            std::snprintf(out, cap, "equip: slot %ld is empty or not wearable there",
                          idx);
        return false;
    }
    const Equipped& eq = ctx.ecs->get<const Equipped>(ctx.player);
    const char* row = "?";
    for (std::size_t r = 0; r < kPersonSlots; ++r)
        if (eq.at[r] == cell) row = slot_name(slot_of_row(r));
    if (out && cap)
        std::snprintf(out, cap, "equipped: %s (slot %ld) -> %s",
                      item_name(inv.slots[idx].item), idx, row);
    return true;
}

bool cmd_unequip(ConsoleContext& ctx, int argc, const char* const* argv,
                 char* out, std::size_t cap) {
    NpcId id{};
    if (!equip_ctx(ctx, "unequip", out, cap, &id)) return false;
    const EquipSlot slot = argc >= 2 ? slot_word(argv[1]) : EquipSlot::None;
    if (slot == EquipSlot::None) {
        put(out, cap, "usage: unequip <lmb|rmb|body part>");
        return false;
    }
    Deed deed;
    deed.verb = kVerbWear;
    deed.slot = static_cast<std::uint8_t>(slot);
    (void)wear(*ctx.ecs, *ctx.pool, ctx.player, id, deed);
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
    int n = 0;
    for (std::size_t r = 0; r < kPersonSlots && n >= 0 && static_cast<std::size_t>(n) < cap;
         ++r) {
        const EquipSlot slot = slot_of_row(r);
        const ItemId it = equipped_item(inv, *eq, slot);
        const char* lamp = !item_lights(it)                          ? ""
                           : (eq->off & slot_bit(slot)) != 0          ? " (погашен)"
                           : equipped_intact_index(inv, *eq, slot) < 0 ? " (разбит)"
                                                                       : " (горит)";
        const char* empty = slot_role(slot) == FormRole::Grasp ? "fists" : "none";
        n += std::snprintf(out + n, cap - static_cast<std::size_t>(n), "%s: %s%s | ",
                           slot_name(slot), it != kInvalidItem ? item_name(it) : empty, lamp);
    }
    for (int i = 0; i < kInvSlots && n > 0 && static_cast<std::size_t>(n) < cap;
         ++i) {
        const ItemSlot& s = inv.slots[i];
        if (s.item == kInvalidItem || s.count == 0 || !item_valid(s.item)) continue;
        if (item_def(s.item).equipRole == kNoEquipRole) continue;
        n += std::snprintf(out + n, cap - static_cast<std::size_t>(n),
                           "[%d]=%s ", i, item_name(s.item));
    }
    return true;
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
    const Motor* motor = reg.try_get<const Motor>(ctx.player);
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
                  static_cast<double>(motor != nullptr ? length(motor->want) : 0.0f),
                  ga != nullptr && ga->grounded ? "на опоре" : "в воздухе");
    const GravityFrame gf = validLayer
                                ? steer_frame_of(&ctx.stack->layer(tr.layer).gravity())
                                : GravityFrame{};
    const BodyFrame f = carrier_frame(reg, ctx.player, gf);
    const std::uint8_t rightNode = body_hand_node(reg, ctx.player, 1);
    for (auto ce : reg.view<const Anchor, const RigidBody, const Transform>()) {
        if (reg.get<const Anchor>(ce).to != ctx.player) continue;
        const Transform& ct = reg.get<const Transform>(ce);
        const vec3 d = wrap_delta3(tr.pos, ct.pos, kWorldExtent);
        int inSolid = 0, atoms = 0;
        const ContactForm* cf = reg.try_get<const ContactForm>(ce);
        if (cf != nullptr && ctx.stack != nullptr &&
            ctx.stack->valid(ct.layer)) {
            atoms = cf->count;
            for (int i = 0; i < cf->count; ++i) {
                // вписанный куб сферы: считается только атом, вошедший в твердь, а не коснувшийся её
                const float h = cf->r[i] * 0.57735f;
                if (aabb_overlaps_solid(ctx.stack->layer(ct.layer),
                                        ct.pos + quat_rotate(ct.q, cf->off[i]),
                                        vec3{h, h, h}))
                    ++inSolid;
            }
        }
        const std::size_t len = std::strlen(out);
        if (len + 1 >= cap) break;
        std::snprintf(out + len, cap - len,
                      " | ноша (%s): перёд %.2f лево %.2f верх %.2f м, в тверди %d из %d атомов",
                      reg.get<const Anchor>(ce).node == rightNode ? "ПКМ" : "ЛКМ",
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
        const BodySides sides = open_sides(w, reg.get<Transform>(target).pos);
        for (std::uint32_t i = 0; i < sides.count; ++i) {
            const std::uint8_t (&c)[3] = sides.cell[i];
            placed = place_body_at_cell(reg, w, ctx.player, c[0], c[1], c[2], 0);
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
    if (!has_player(ctx) || ctx.ecs->any_of<Dead, Corpse>(ctx.player)) {
        put(out, cap, "look: no live body");
        return false;
    }
    Registry& reg = *ctx.ecs;
    const Transform& me = reg.get<Transform>(ctx.player);
    const GravityFrame gf = ctx.stack != nullptr && ctx.stack->valid(me.layer)
                                ? steer_frame_of(&ctx.stack->layer(me.layer).gravity())
                                : GravityFrame{};
    const auto look_to = [&](float yaw, float pitch) {
        const float p = std::clamp(pitch, -kLookPitchLimit, kLookPitchLimit);
        reg.emplace_or_replace<Look>(ctx.player, Look{camera_forward(yaw, p, gf)});
    };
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
        look_to(yaw, pitch);
        if (out && cap)
            std::snprintf(out, cap, "look: yaw %.2f pitch %.2f", static_cast<double>(yaw),
                          static_cast<double>(pitch));
        return true;
    }
    float dist = 0.0f;
    const Entity target = nearest_body(ctx, argv[1], dist);
    if (target == entt::null) {
        if (out && cap)
            std::snprintf(out, cap, "look: на слое нет живого тела '%s'", argv[1]);
        return false;
    }
    const Transform& it = reg.get<Transform>(target);
    const AABB* box = reg.try_get<const AABB>(ctx.player);
    const vec3 eye = box != nullptr ? body_eye(me.pos, box->half, gf) : me.pos;
    const LookAngles a = camera_angles(wrap_delta3(eye, it.pos, kWorldExtent), gf);
    look_to(a.yaw, a.pitch);
    char who[48];
    describe_body(ctx, target, who, sizeof who);
    if (out && cap)
        std::snprintf(out, cap, "look: на %s за %.1f м (yaw %.2f pitch %.2f)", who,
                      static_cast<double>(dist), static_cast<double>(a.yaw),
                      static_cast<double>(a.pitch));
    return true;
}

}

bool console_register_defaults(Console& con) {
    bool ok = true;
    ok &= con.add({"help", "help", "list every command", cmd_help, nullptr});
    ok &= con.add({"put", kPutUsage,
                   "place a row of props|containers|mobs|factions|materials|items",
                   cmd_put, complete_put});
    ok &= con.add({"god", "god", "toggle player invulnerability", cmd_god,
                   nullptr});
    ok &= con.add({"noclip", "noclip", "toggle fly-through-walls", cmd_noclip,
                   nullptr});

    ok &= con.add({"carve", "carve <joules>",
                   "release a strike of this energy ahead of the camera",
                   cmd_carve, nullptr});
    ok &= con.add({"carry", "carry [toss_speed]",
                   "pick up the nearest body; carry again to toss it",
                   cmd_carry, nullptr});
    ok &= con.add({"use", "use <item>",
                   "use an item from the pack (same door as the inventory key)",
                   cmd_use, complete_item});
    ok &= con.add({"answer", "answer <n>",
                   "pick answer n of the open conversation (same request as a click)",
                   cmd_answer, nullptr});
    ok &= con.add({"wait", "wait <ticks>", "pause an --exec script for sim ticks",
                   cmd_wait, nullptr});
    ok &= con.add({"gear", "gear",
                   "show equipped decisions and wearable inventory slots",
                   cmd_gear, nullptr});
    ok &= con.add({"equip", "equip <item id|slot 0..63> [lmb|rmb|<body part>]",
                   "equip an item by id or inventory slot (see `gear`)",
                   cmd_equip, complete_item});
    ok &= con.add({"unequip", "unequip <lmb|rmb|<body part>>",
                   "clear an equip decision back to fists/none",
                   cmd_unequip, nullptr});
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
    ok &= con.add({"look", "look <yaw> <pitch> | look npc|mob|<mob>",
                   "turn the camera body, or aim it at the nearest live body",
                   cmd_look, complete_goto});
    return ok;
}

}
