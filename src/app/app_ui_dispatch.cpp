#include "app/app_ui_dispatch.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>

#include "app/app_debug_overlay.h"
#include "app/app_floor_io.h"
#include "app/app_floor_setup.h"
#include "app/app_paths.h"
#include "app/bloknet_ui.h"
#include "app/console_ui.h"
#include "app/hud_ui.h"
#include "app/save_slot.h"
#include "app/settings_ui.h"
#include "app/ui_shell.h"
#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/body_pose.h"
#include "game/chronicle.h"
#include "game/console.h"
#include "game/container.h"
#include "game/conversation.h"
#include "game/craft.h"
#include "game/deed.h"
#include "game/desire.h"
#include "game/effect.h"
#include "game/elevator.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/faction.h"
#include "game/fast_travel.h"
#include "game/floor_gen.h"
#include "game/floor_registry.h"
#include "game/floor_spec.h"
#include "game/floor_stream.h"
#include "game/focus.h"
#include "game/growth.h"
#include "game/interactor.h"
#include "game/item_instance.h"
#include "game/item_need.h"
#include "game/keybind.h"
#include "game/loot.h"
#include "game/network.h"
#include "game/npc_ref.h"
#include "game/programs/dice.h"
#include "game/programs/relay_logic.h"
#include "game/programs/signal_tuner.h"
#include "game/programs/tape_decrypt.h"
#include "game/programs/valve_balance.h"
#include "game/prop_system.h"
#include "game/rebake.h"
#include "game/room.h"
#include "game/rpg.h"
#include "game/samosbor.h"
#include "game/session.h"
#include "game/trigger.h"
#include "input/input.h"
#include "render/crt_style.h"
#include "render/gpu_timer.h"
#include "render/imgui_layer.h"
#include "render/intro_ui.h"
#include "render/inventory_ui.h"
#include "render/journal_ui.h"
#include "render/vk_renderer.h"
#include "sim/controller.h"
#include "world/medium.h"
#include "world/world.h"

namespace giga::app {

void sync_mouse_capture(InputState& input, SDL_Window* window, bool on) {
    input.set_mouselook(on);
    if (window) SDL_SetWindowRelativeMouseMode(window, on);
}

std::int32_t camera_account(const Registry& reg, const game::NpcPool& pool,
                            Entity player) {
    const auto* nr =
        reg.valid(player) ? reg.try_get<const game::NpcRef>(player) : nullptr;
    return nr != nullptr && pool.valid(nr->id) ? pool.account(nr->id) : 0;
}

game::InteractId craft_station_under_aim(const Registry& reg,
                                         const game::Focus& focus) {
    if (focus.what == game::Focus::What::Entity && reg.valid(focus.entity)) {
        if (const auto* ia = reg.try_get<const game::Interactable>(focus.entity))
            return game::interact_craft_station(ia->row);
    }
    return game::kNoInteract;
}

std::uint8_t lift_cabin_coord(const game::FloorStreamer& streamer,
                              const game::FloorRegistry& registry, int floorNo,
                              int hub) {
    const game::FloorSpec* sp = spec_for_floor(floorNo);
    if (hub < 0 || sp == nullptr) return game::kArrivalCoord;
    return static_cast<std::uint8_t>(
        game::lift_entrance(sp->kind, floorNo, hub,
                            streamer.floor_seed_of(registry, floorNo))
            .h);
}

std::array<std::int8_t, kHotbarCount>& shell_hotbar_slots() noexcept {
    static std::array<std::int8_t, kHotbarCount> s_hotbar{-1, -1, -1, -1, -1};
    return s_hotbar;
}

namespace {

bool g_seenInventory = false;
bool g_seenJournal = false;
int g_lastLiftFloor = -9999;
int g_lastLiftHub = -1;

float vec3_axis(const vec3& v, int axis) noexcept {
    return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
}

int gravity_parity(const GravityFrame& f) noexcept {
    return (f.axis == 1 ? -1 : 1) * f.upSign;
}

std::size_t utf8_trim_incomplete(char* s, std::size_t len) noexcept {
    if (!s || len == 0u) return 0u;
    const unsigned char last = static_cast<unsigned char>(s[len - 1u]);
    if (last < 0x80u) return len;
    std::size_t i = len - 1u;
    while (i > 0u && (static_cast<unsigned char>(s[i]) & 0xC0u) == 0x80u) --i;
    const unsigned char lead = static_cast<unsigned char>(s[i]);
    std::size_t need = 0u;
    if ((lead & 0xE0u) == 0xC0u) need = 2u;
    else if ((lead & 0xF0u) == 0xE0u) need = 3u;
    else if ((lead & 0xF8u) == 0xF0u) need = 4u;
    if (need > 0u && len - i == need) return len;
    s[i] = '\0';
    return i;
}

void remap_slot_index(std::uint8_t& ref, const int (&oldToNew)[game::kInvSlots]) noexcept {
    if (ref < game::kInvSlots) {
        const int mapped = oldToNew[ref];
        ref = (mapped >= 0 && mapped < game::kInvSlots)
                  ? static_cast<std::uint8_t>(mapped)
                  : game::kEquipNone;
    }
}

void remap_hotbar_indices(std::array<std::int8_t, kHotbarCount>& hb,
                          const int (&oldToNew)[game::kInvSlots]) noexcept {
    for (std::int8_t& s : hb) {
        if (s >= 0 && s < game::kInvSlots) {
            const int mapped = oldToNew[s];
            s = (mapped >= 0 && mapped < game::kInvSlots)
                    ? static_cast<std::int8_t>(mapped)
                    : -1;
        }
    }
}

void move_or_merge_inv_slot(game::Inventory& inv, game::Equipped& eq,
                            std::array<std::int8_t, kHotbarCount>& hb,
                            int src, int dst) {
    if (src < 0 || src >= game::kInvSlots || dst < 0 || dst >= game::kInvSlots || src == dst)
        return;
    game::ItemSlot& a = inv.slots[src];
    game::ItemSlot& b = inv.slots[dst];
    if (!game::item_valid(a.item) || a.count == 0u) return;

    int oldToNew[game::kInvSlots];
    for (int i = 0; i < game::kInvSlots; ++i) oldToNew[i] = i;

    if (game::item_valid(b.item) && b.count > 0u &&
        a.item == b.item && a.charge == b.charge) {
        const std::uint16_t maxStack = game::item_def(b.item).stackMax;
        if (maxStack > 1u && b.count < maxStack) {
            const std::uint16_t room = static_cast<std::uint16_t>(maxStack - b.count);
            const std::uint16_t take = std::min(a.count, room);
            b.count = static_cast<std::uint16_t>(b.count + take);
            a.count = static_cast<std::uint16_t>(a.count - take);
            if (a.count == 0u) {
                a = game::ItemSlot{};
                oldToNew[src] = dst;
                for (std::uint8_t& c : eq.at) remap_slot_index(c, oldToNew);
                remap_hotbar_indices(hb, oldToNew);
            }
            return;
        }
    }

    std::swap(a, b);
    oldToNew[src] = dst;
    oldToNew[dst] = src;
    for (std::uint8_t& c : eq.at) remap_slot_index(c, oldToNew);
    remap_hotbar_indices(hb, oldToNew);
}

void sort_and_merge_inventory(game::Inventory& inv, game::Equipped& eq,
                              std::array<std::int8_t, kHotbarCount>& hb,
                              int& selSlot, std::uint8_t sortMode) {
    int oldToNew[game::kInvSlots];
    for (int i = 0; i < game::kInvSlots; ++i) oldToNew[i] = i;

    // 1) Слияние неполных одинаковых стеков (не трогая экипированные, чтобы не потерять индекс)
    for (int i = 0; i < game::kInvSlots; ++i) {
        game::ItemSlot& dst = inv.slots[i];
        if (!game::item_valid(dst.item) || dst.count == 0u) continue;
        const std::uint16_t maxStack = game::item_def(dst.item).stackMax;
        if (maxStack <= 1u || dst.count >= maxStack) continue;
        for (int j = i + 1; j < game::kInvSlots && dst.count < maxStack; ++j) {
            game::ItemSlot& src = inv.slots[j];
            if (!game::item_valid(src.item) || src.count == 0u) continue;
            if (src.item != dst.item || src.charge != dst.charge) continue;
            const std::uint16_t room = static_cast<std::uint16_t>(maxStack - dst.count);
            const std::uint16_t take = std::min(src.count, room);
            dst.count = static_cast<std::uint16_t>(dst.count + take);
            src.count = static_cast<std::uint16_t>(src.count - take);
            if (src.count == 0u) {
                src = game::ItemSlot{};
                oldToNew[j] = i;
            }
        }
    }
    for (std::uint8_t& c : eq.at) remap_slot_index(c, oldToNew);
    remap_hotbar_indices(hb, oldToNew);

    // 2) Сортировка непустых слотов с сохранением соответствия Equipped и Hotbar
    int order[game::kInvSlots];
    for (int i = 0; i < game::kInvSlots; ++i) order[i] = i;
    std::stable_sort(order, order + game::kInvSlots, [&](int ia, int ib) {
        const game::ItemSlot& sa = inv.slots[ia];
        const game::ItemSlot& sb = inv.slots[ib];
        const bool fa = game::item_valid(sa.item) && sa.count > 0u;
        const bool fb = game::item_valid(sb.item) && sb.count > 0u;
        if (fa != fb) return fa;
        if (!fa) return ia < ib;

        const bool eqa = game::equip_holds(eq, static_cast<std::size_t>(ia));
        const bool eqb = game::equip_holds(eq, static_cast<std::size_t>(ib));
        if (eqa != eqb) return eqa;

        const game::ItemDef& da = game::item_def(sa.item);
        const game::ItemDef& db = game::item_def(sb.item);
        if (sortMode == 1u) {
            const std::uint64_t wa = static_cast<std::uint64_t>(da.massG) * sa.count;
            const std::uint64_t wb = static_cast<std::uint64_t>(db.massG) * sb.count;
            if (wa != wb) return wa > wb;
        } else if (sortMode == 2u) {
            const std::int64_t va = static_cast<std::int64_t>(da.value) * sa.count;
            const std::int64_t vb = static_cast<std::int64_t>(db.value) * sb.count;
            if (va != vb) return va > vb;
        } else {
            if (da.category != db.category) return da.category < db.category;
            if (da.value != db.value) return da.value > db.value;
        }
        return std::strcmp(game::item_name(sa.item), game::item_name(sb.item)) < 0;
    });

    game::Inventory sorted{};
    int finalMap[game::kInvSlots];
    for (int i = 0; i < game::kInvSlots; ++i) finalMap[i] = -1;
    for (int newIdx = 0; newIdx < game::kInvSlots; ++newIdx) {
        const int oldIdx = order[newIdx];
        sorted.slots[newIdx] = inv.slots[oldIdx];
        finalMap[oldIdx] = newIdx;
    }
    inv = sorted;
    for (std::uint8_t& c : eq.at) remap_slot_index(c, finalMap);
    remap_hotbar_indices(hb, finalMap);
    if (selSlot >= 0 && selSlot < game::kInvSlots && finalMap[selSlot] >= 0) {
        selSlot = finalMap[selSlot];
    }
}

void format_slot_meta(int slot, char* out, std::size_t cap) {
    if (!out || cap == 0u) return;
    out[0] = '\0';
    SlotMetaInfo meta{};
    if (slot_read_meta(slot, meta) && meta.valid) {
        const std::uint64_t totalMin =
            (meta.simTick * static_cast<std::uint64_t>(kSimStepMs)) / 60000ull;
        const std::uint64_t hours = totalMin / 60ull;
        const std::uint64_t mins = totalMin % 60ull;
        char timePart[32] = {};
        if (hours > 0ull) {
            std::snprintf(timePart, sizeof timePart, " · %llu ч %02llu м",
                          static_cast<unsigned long long>(hours),
                          static_cast<unsigned long long>(mins));
        } else if (mins > 0ull) {
            std::snprintf(timePart, sizeof timePart, " · %llu мин",
                          static_cast<unsigned long long>(mins));
        }
        const char* watchTag = meta.watchMode ? "Вахта" : "Свободная";
        const char* deathTag = "";
        if (meta.runDead) deathTag = " [ПОГИБ · ОДНА ЖИЗНЬ]";
        else if (meta.deathMode == static_cast<std::uint8_t>(game::DeathMode::Reincarnate))
            deathTag = " [ПЕРЕСЕЛЕНИЕ]";
        else if (meta.deathMode == static_cast<std::uint8_t>(game::DeathMode::IronMan))
            deathTag = " [ОДНА ЖИЗНЬ]";
        if (meta.samosborCycles > 0u) {
            std::snprintf(out, cap, " · Эт.%d · %d/%d ЗДР · %d ₽%s · %s · СБ:%u%s",
                          meta.floor, meta.hp, meta.maxHp,
                          static_cast<int>(meta.accountRub),
                          timePart, watchTag,
                          static_cast<unsigned>(meta.samosborCycles),
                          deathTag);
        } else {
            std::snprintf(out, cap, " · Эт.%d · %d/%d ЗДР · %d ₽%s · %s%s",
                          meta.floor, meta.hp, meta.maxHp,
                          static_cast<int>(meta.accountRub),
                          timePart, watchTag,
                          deathTag);
        }
        utf8_trim_incomplete(out, std::strlen(out));
        return;
    }
    if (slot_occupied(slot)) {
        std::snprintf(out, cap, " (занят)");
    }
}

const char* save_reason_label_ru(const char* tag) {
    if (std::strcmp(tag, "manual") == 0) return "F5";
    if (std::strcmp(tag, "run_start") == 0) return "начало вахты";
    if (std::strcmp(tag, "samosbor_end") == 0) return "после Самосбора";
    if (std::strcmp(tag, "clean_exit") == 0) return "выход из игры";
    if (std::strcmp(tag, "lift_arrival") == 0) return "прибытие лифта";
    return tag;
}

const char* floor_title_ru(game::FloorKind kind) {
    switch (kind) {
        case game::FloorKind::Padic:          return "Общага (Падик)";
        case game::FloorKind::Blame:          return "Блейм";
        case game::FloorKind::Khrushi:        return "Хрущи";
        case game::FloorKind::Boiler:         return "Котельная";
        case game::FloorKind::Collector:      return "Коллектор";
        case game::FloorKind::Archive:        return "Спецархив ЭВМ";
        case game::FloorKind::Depot:          return "Подземное депо";
        case game::FloorKind::Hydroponics:    return "Гидропоника";
        case game::FloorKind::Conduit:        return "Глубинный ствол";
        case game::FloorKind::Infirmary:      return "Санчасть";
        case game::FloorKind::Substation:     return "Подстанция";
        case game::FloorKind::Bazaar:         return "Рынок секторов";
        case game::FloorKind::Slaughterhouse: return "Скотобойня";
        case game::FloorKind::Metro:          return "Станция метро";
        case game::FloorKind::Reactor:        return "Реакторный блок";
        case game::FloorKind::Vent_tower:     return "Вентбашня";
        case game::FloorKind::Laundry:        return "Прачечная";
        case game::FloorKind::Cantina:        return "Столовая";
        case game::FloorKind::Clinic_lab:     return "Закрытый корпус";
        case game::FloorKind::Cryo_vault:     return "Криосвод";
        case game::FloorKind::Count:          break;
    }
    return "Сектор";
}

const char* floor_title_for_no(int floorNo) {
    const game::FloorSpec* sp = spec_for_floor(floorNo);
    return sp ? floor_title_ru(sp->kind) : "Сектор";
}

const char* bind_key_name(const game::KeybindTable& binds, const char* action) {
    const game::KeyBind* kb = binds.find(action);
    const char* name =
        kb ? SDL_GetScancodeName(static_cast<SDL_Scancode>(kb->scancode)) : "";
    return (name && *name) ? name : "?";
}

void sync_mouse_capture(GameUiDispatchCtx& ctx, bool on) {
    giga::app::sync_mouse_capture(ctx.input, ctx.window, on);
}

BloknetProcEventKind map_chron_verb_to_proc(game::VerbId v) noexcept {
    if (v == game::kVerbKill) return BloknetProcEventKind::ChronicleKill;
    if (v == game::kVerbStrike) return BloknetProcEventKind::ChronicleStrike;
    if (v == game::kVerbRob) return BloknetProcEventKind::ChronicleRob;
    if (v == game::kVerbHeal) return BloknetProcEventKind::ChronicleHeal;
    if (v == game::kVerbToilet) return BloknetProcEventKind::ChronicleToilet;
    return BloknetProcEventKind::None;
}

BloknetProcEventKind map_macro_kind_to_proc(game::MacroEventKind k) noexcept {
    switch (k) {
        case game::MacroEventKind::DeathAccident:
            return BloknetProcEventKind::MacroAccident;
        case game::MacroEventKind::Migration:
            return BloknetProcEventKind::MacroMigration;
        case game::MacroEventKind::Birth:
            return BloknetProcEventKind::MacroBirth;
        case game::MacroEventKind::Marriage:
            return BloknetProcEventKind::MacroMarriage;
        case game::MacroEventKind::YearTurned:
            return BloknetProcEventKind::MacroYearTurn;
        case game::MacroEventKind::DeathOldAge:
        case game::MacroEventKind::LevelMilestone:
        case game::MacroEventKind::None:
            break;
    }
    return BloknetProcEventKind::None;
}

BloknetLiveSnap make_bloknet_snap(const GameUiDispatchCtx& ctx) {
    BloknetLiveSnap sn{};
    sn.floor = ctx.currentFloor;
    sn.simTick = ctx.simTick;
    const std::uint32_t startSeed =
        ctx.streamer.floor_seed_of(ctx.registry, game::kStartFloorNumber);
    sn.runSeed =
        startSeed != 0u
            ? startSeed
            : ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor);
    if (sn.runSeed == 0u) sn.runSeed = 0x51ed270bu;
    const auto ph = static_cast<game::SamosborPhase>(ctx.samosbor.phase);
    sn.samosborWarning = (ph == game::SamosborPhase::Warning);
    sn.samosborActive = (ph == game::SamosborPhase::Active);
    sn.samosborAftermath = (ph == game::SamosborPhase::Aftermath);
    sn.samosborCount = ctx.samosbor.count;
    const game::SamosborAlarm al = game::samosbor_alarm(ctx.samosbor);
    if (al.on && al.text[0] != '\0') sn.samosborAlarmText = al.text;
    char forecastLine[192] = {};
    if (ctx.programWorld.forecast.valid &&
        game::program_format_forecast_ru(ctx.programWorld.forecast, ctx.simTick,
                                         forecastLine, sizeof forecastLine) > 0u) {
        if (sn.samosborAlarmText.empty()) sn.samosborAlarmText = forecastLine;
        if (sn.chronicleCount < BloknetLiveSnap::kMaxChronicleLines)
            sn.chronicleLines[sn.chronicleCount++] = forecastLine;
    }
    if (const game::NetworkField* nf = ctx.nav.network();
        nf != nullptr && nf->built()) {
        for (std::uint16_t i = 0; i < nf->outageCount; ++i) {
            if (nf->outages[i].domain ==
                static_cast<std::uint8_t>(game::NetworkDomain::Power))
                ++sn.powerOutages;
        }
        for (std::uint16_t i = 0; i < nf->breachCount; ++i) {
            if (nf->breaches[i].domain ==
                static_cast<std::uint8_t>(game::NetworkDomain::Water))
                ++sn.waterBreaches;
        }
    }
    const std::uint32_t live = ctx.chron.live();
    const std::size_t remSlots =
        BloknetLiveSnap::kMaxChronicleLines - sn.chronicleCount;
    const std::uint32_t take =
        live < remSlots ? live : static_cast<std::uint32_t>(remSlots);
    for (std::uint32_t i = 0; i < take; ++i) {
        if (const game::Fact* f = ctx.chron.nth(live - 1u - i)) {
            char line[192] = {};
            if (game::fact_line(*f, ctx.pool, ctx.simTick, line, sizeof line) >
                0) {
                sn.chronicleLines[sn.chronicleCount++] = line;
                if (sn.procEventCount < BloknetProcInput::kMaxEvents) {
                    const BloknetProcEventKind ek =
                        map_chron_verb_to_proc(f->kind);
                    if (ek != BloknetProcEventKind::None) {
                        BloknetProcEvent& pe =
                            sn.procEvents[sn.procEventCount++];
                        pe.kind = ek;
                        pe.floor = static_cast<int>(f->floor);
                        pe.tick = f->tick;
                        pe.seq = f->seq;
                        pe.factSummary = line;
                    }
                }
            }
        }
    }
    const std::uint32_t mLive = ctx.chron.macro_live();
    for (std::uint32_t i = 0;
         i < mLive && sn.procEventCount < BloknetProcInput::kMaxEvents; ++i) {
        if (const game::MacroEvent* me = ctx.chron.macro_nth(mLive - 1u - i)) {
            const BloknetProcEventKind ek = map_macro_kind_to_proc(me->kind);
            if (ek == BloknetProcEventKind::None) continue;
            char mline[192] = {};
            if (game::macro_event_line(*me, ctx.pool, mline, sizeof mline) >
                0u) {
                BloknetProcEvent& pe = sn.procEvents[sn.procEventCount++];
                pe.kind = ek;
                pe.floor = static_cast<int>(me->floor);
                pe.auxFloor = static_cast<int>(me->auxFloor);
                pe.tick = me->simTick;
                pe.seq = mLive - i;
                pe.param = static_cast<std::uint32_t>(me->param);
                pe.factSummary = mline;
            }
        }
    }
    sn.safeNoFlicker = ui_runtime_config().safeNoFlicker;
    if (ctx.reg.valid(ctx.player)) {
        if (const auto* rs = ctx.reg.try_get<const game::RpgStats>(ctx.player)) {
            const std::uint16_t maxPsi =
                game::body_max_psi(ctx.reg, ctx.player, ctx.simTick);
            if (maxPsi > 0u) {
                sn.psi01 = std::clamp(
                    static_cast<float>(rs->psi) / static_cast<float>(maxPsi),
                    0.0f, 1.0f);
            }
        }
    }
    return sn;
}

game::ConvContext build_conv_ctx(GameUiDispatchCtx& ctx) {
    game::ConvContext c;
    c.cond = &ctx.condView;
    c.reg = &ctx.reg;
    c.pool = &ctx.pool;
    c.player = ctx.player;
    c.npcBody = ctx.convEntity;
    c.npc = ctx.convNpc;
    c.speech = &ctx.speechMem;
    c.seed = giga::hash2(ctx.convNpc, static_cast<std::uint32_t>(ctx.simTick / kSimHz));
    c.desires = &ctx.desires;
    c.bus = &ctx.bus;
    c.tick = ctx.simTick;
    c.line = ctx.convLine;
    c.lineCap = ctx.convLineCap;
    return c;
}

void exec_console_cmd(GameUiDispatchCtx& ctx, const char* line) {
    char msg[512] = {};
    ctx.console.exec(ctx.consoleCtx, line, msg, sizeof msg);
    const std::size_t len = utf8_trim_incomplete(msg, std::strlen(msg));
    if (ctx.showConsole && len > 0u) ctx.consoleLog.emplace_back(msg, len);
}

void draw_playing_hud(const GameUiDispatchCtx& ctx) {
    if (ctx.simTick < 5u) {
        g_seenInventory = false;
        g_seenJournal = false;
    }
    char interactBuf[256] = {};
    char objBuf[256] = {};
    HudContext hctx;
    hctx.reg = &ctx.reg;
    hctx.pool = &ctx.pool;
    hctx.player = ctx.player;
    hctx.samosbor = &ctx.samosbor;
    hctx.needsTick = &ctx.needs;
    hctx.stereo3d = ctx.stereoFrame;
    hctx.hideCrosshair = ctx.showBloknet || ctx.showConsole ||
                         ctx.shell.window != UiWindow::None ||
                         !ctx.shell.playing();
    hctx.tick = ctx.simTick;
    hctx.keyInteract = bind_key_name(ctx.binds, "interact");
    hctx.keyInventory = bind_key_name(ctx.binds, "inventory");
    hctx.keyJournal = bind_key_name(ctx.binds, "journal");
    hctx.keyRelief = bind_key_name(ctx.binds, "relief");
    hctx.keyMenu = bind_key_name(ctx.binds, "menu");
    hctx.keyMouselook = bind_key_name(ctx.binds, "mouselook");
    hctx.floorNumber = ctx.currentFloor;
    hctx.floorName = floor_title_for_no(ctx.currentFloor);
    hctx.hasSeenInventory = g_seenInventory;
    hctx.hasSeenJournal = g_seenJournal;
    hctx.safeNoFlicker = ui_runtime_config().safeNoFlicker;
    hctx.freeCursorHint = ctx.shell.playing() &&
                          ctx.shell.window == UiWindow::None &&
                          !ctx.showConsole && !ctx.showBloknet &&
                          !ctx.input.mouselook();
    hctx.hotbarSlots = shell_hotbar_slots();

    if (ctx.reg.valid(ctx.player)) {
        if (const auto* nrCarry = ctx.reg.try_get<const game::NpcRef>(ctx.player);
            nrCarry != nullptr && ctx.pool.valid(nrCarry->id)) {
            const std::uint32_t carriedG =
                game::inventory_mass_g(ctx.pool.inventory(nrCarry->id));
            const std::uint32_t capG = game::carry_capacity_g(game::body_quantity(
                ctx.reg, ctx.player, game::Quantity::Carry, ctx.simTick));
            if (capG > 0u) {
                hctx.carryFrac = static_cast<float>(carriedG) / static_cast<float>(capG);
            }
        }
        if (const auto* ctl = ctx.reg.try_get<const Controller>(ctx.player)) {
            hctx.yawRad = ctl->yaw;
            hctx.compassValid = true;
            if (ctx.activeLayer != kInvalidLayer &&
                ctx.reg.all_of<Transform>(ctx.player)) {
                const vec3 pp = ctx.reg.get<const Transform>(ctx.player).pos;
                const GravityFrame gf = steer_frame_of(
                    &ctx.stack.layer(ctx.activeLayer).gravity());
                const int ecx = wrap_macro(static_cast<int>(std::floor(vec3_axis(pp, gf.tanA) / kCellSize)));
                const int ecy = wrap_macro(static_cast<int>(std::floor(vec3_axis(pp, gf.tanB) / kCellSize)));
                if (g_lastLiftFloor != ctx.currentFloor) {
                    g_lastLiftFloor = ctx.currentFloor;
                    g_lastLiftHub = -1;
                }
                const int nearHub = game::fast_hub_near(ecx, ecy);
                if (nearHub >= 0) g_lastLiftHub = nearHub;

                int targetHub = g_lastLiftHub;
                float bestDist2 = FLT_MAX;
                float bestDx = 0.0f;
                float bestDy = 0.0f;
                auto eval_hub = [&](int h) {
                    std::uint8_t hx = 0u, hy = 0u;
                    game::fast_hub_cell(h, hx, hy);
                    const float lx = (static_cast<float>(hx) + 0.5f) * kCellSize;
                    const float ly = (static_cast<float>(hy) + 0.5f) * kCellSize;
                    const float dx = wrap_delta_f(vec3_axis(pp, gf.tanA), lx, kWorldExtent);
                    const float dy = wrap_delta_f(vec3_axis(pp, gf.tanB), ly, kWorldExtent);
                    const float d2 = dx * dx + dy * dy;
                    if (d2 < bestDist2) {
                        bestDist2 = d2;
                        bestDx = dx;
                        bestDy = dy;
                        targetHub = h;
                    }
                };
                if (g_lastLiftHub >= 0 && g_lastLiftHub < game::kFastHubsPerFloor) {
                    eval_hub(g_lastLiftHub);
                } else {
                    for (int h = 0; h < game::kFastHubsPerFloor; ++h) eval_hub(h);
                }
                if (targetHub >= 0 && bestDist2 < FLT_MAX) {
                    const float p = static_cast<float>(gravity_parity(gf));
                    hctx.liftBeaconValid = true;
                    hctx.liftBearingRad = std::atan2(bestDy * p, bestDx);
                    hctx.liftDistM = std::sqrt(bestDist2);
                    hctx.liftHubId = targetHub;
                }
            }
        }
    }

    if (const auto* nro = ctx.reg.valid(ctx.player)
                              ? ctx.reg.try_get<const game::NpcRef>(ctx.player)
                              : nullptr;
        nro != nullptr && game::npc_ref_current(ctx.pool, *nro)) {
        const game::NpcHandle me = game::npc_handle(nro->id, nro->gen);
        for (const game::Desire& d : ctx.desires.rows) {
            if (d.executor != me || (d.amount == 0 && d.debt == 0) ||
                !ctx.pool.handle_valid(d.customer))
                continue;
            if (d.amount > 0) {
                const game::ItemId want = game::item_of_row(d.target.id);
                const std::int64_t have =
                    game::inventory_count(ctx.pool.inventory(nro->id), want);
                std::snprintf(objBuf, sizeof objBuf, "Цель: %s (%lld/%u)",
                              game::item_name(want), static_cast<long long>(have),
                              static_cast<unsigned>(d.amount));
            } else {
                std::snprintf(objBuf, sizeof objBuf,
                              "Сдать задание: заберите %u ₽ у заказчика",
                              static_cast<unsigned>(d.debt));
            }
            break;
        }
    }
    if (!objBuf[0] && !(g_seenInventory && g_seenJournal)) {
        std::snprintf(objBuf, sizeof objBuf,
                      "Осмотрите ящики [%s], терминал Хрущнета и жильцов",
                      bind_key_name(ctx.binds, "interact"));
    }
    utf8_trim_incomplete(objBuf, std::strlen(objBuf));
    hctx.activeObjective = objBuf[0] ? objBuf : nullptr;

    if (ctx.shell.playing() && ctx.reg.valid(ctx.player) &&
        ctx.activeLayer != kInvalidLayer) {
        if (const char* what = game::focus_prompt(
                ctx.focus, ctx.stack.layer(ctx.activeLayer), ctx.doors,
                &ctx.reg)) {
            const game::ItemId need =
                ctx.focus.what == game::Focus::What::Entity
                    ? game::need_item_of(ctx.reg, ctx.focus.entity)
                    : game::kInvalidItem;
            if (need != game::kInvalidItem && game::item_valid(need))
                std::snprintf(interactBuf, sizeof interactBuf, "[%s]  %s (нужен: %s)",
                              bind_key_name(ctx.binds, "interact"), what,
                              game::item_name(need));
            else
                std::snprintf(interactBuf, sizeof interactBuf, "[%s]  %s",
                              bind_key_name(ctx.binds, "interact"), what);
            utf8_trim_incomplete(interactBuf, std::strlen(interactBuf));
            hctx.interactPrompt = interactBuf;
        } else if (const game::NetworkField* nf = ctx.nav.network();
                   nf != nullptr && nf->built()) {
            const std::uint16_t swId = game::network_find_switch_near(
                *nf, ctx.reg.get<const Transform>(ctx.player).pos, 2.5f,
                game::NetworkDomain::Power);
            if (swId != game::kNoNetworkNode && swId < nf->nodes.size()) {
                std::snprintf(interactBuf, sizeof interactBuf, "[%s]  %s",
                              bind_key_name(ctx.binds, "interact"),
                              nf->nodes[swId].enabled != 0u
                                  ? "Щиток: обесточить линию"
                                  : "Щиток: подать питание");
                utf8_trim_incomplete(interactBuf, std::strlen(interactBuf));
                hctx.interactPrompt = interactBuf;
            }
        }
    }
    if (ctx.deedNote && ctx.deedNote[0] != '\0' &&
        ctx.simTick - ctx.deedNoteAt < static_cast<std::uint64_t>(2 * kSimHz))
        hctx.deedNote = ctx.deedNote;
    if (ctx.speechLine != nullptr && ctx.speechLine[0] != '\0') {
        hctx.speechLine = ctx.speechLine;
    }
    if (ctx.reg.valid(ctx.player) && ctx.activeLayer != kInvalidLayer) {
        const vec3& gp = ctx.reg.get<const Transform>(ctx.player).pos;
        hctx.shelterValid = true;
        hctx.sheltered = game::body_is_sheltered(
            ctx.stack.layer(ctx.activeLayer), ctx.floorRooms, ctx.doors.list,
            ctx.doors.lift, game::door_closed, gp);
        const std::uint32_t lvl = medium_level_at(
            ctx.stack.layer(ctx.activeLayer),
            macro_index(
                wrap_macro(static_cast<int>(std::floor(gp.x / kCellSize))),
                wrap_macro(static_cast<int>(std::floor(gp.y / kCellSize))),
                wrap_macro(static_cast<int>(std::floor(gp.z / kCellSize)))));
        hctx.gas.water = static_cast<std::uint16_t>(lvl & 0xFFFFu);
        hctx.gas.gas = static_cast<std::uint16_t>(lvl >> 16);
        hctx.gas.valid = true;
    }
    if (!ctx.showBloknet) hud_ui_draw(hctx);
}

void draw_inventory_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Inventory ||
        !ctx.reg.valid(ctx.lootEntity)) {
        ctx.lootEntity = entt::null;
        ctx.lootIsBarter = false;
    }
    if (ctx.lootIsBarter &&
        (!ctx.pool.valid(ctx.convNpc) || !ctx.pool.alive(ctx.convNpc))) {
        ctx.lootEntity = entt::null;
        ctx.lootIsBarter = false;
    }
    if (ctx.shell.window != UiWindow::Inventory || !ctx.reg.valid(ctx.player))
        return;
    g_seenInventory = true;

    const auto* nrInv = ctx.reg.try_get<const game::NpcRef>(ctx.player);
    if (!nrInv || !ctx.pool.valid(nrInv->id)) return;

    game::Inventory& pinv = ctx.pool.inventory(nrInv->id);
    game::Equipped& peq = ctx.reg.get_or_emplace<game::Equipped>(ctx.player);
    InvUiPolicy policy{};
    policy.instances = &ctx.itemInstances;
    policy.allowUse = true;
    policy.rpg = ctx.reg.try_get<const game::RpgStats>(ctx.player);
    const game::PerkMask allowedPerks =
        game::perks_allowed({.view = &ctx.condView, .self = ctx.player});
    policy.perksAllowed = &allowedPerks;
    policy.maxHp = static_cast<std::uint16_t>(
        std::max<int>(0, ctx.pool.max_hp(nrInv->id)));
    policy.maxPsi = game::body_max_psi(ctx.reg, ctx.player, ctx.simTick);
    policy.keyInventory = bind_key_name(ctx.binds, "inventory");
    policy.keyMenu = bind_key_name(ctx.binds, "menu");

    game::Container* boxC = nullptr;
    game::Corpse* corpseC = nullptr;
    game::Inventory* npcInv = nullptr;
    InvUiSide side{};
    game::BarterPreview bpv{};
    std::uint16_t ownQty[game::kInvSlots]{};
    std::uint16_t otherQty[game::kInvSlots]{};
    std::uint16_t ownCap[game::kInvSlots]{};
    std::uint16_t otherCap[game::kInvSlots]{};
    game::BarterTerms bterms{};
    std::int64_t barterCredit = 0;
    game::NpcHandle barterMe = game::kInvalidHandle;
    const game::Equipped* npcEq = nullptr;

    char barterTitleBuf[64] = {};
    char dealRateBuf[160] = {};
    if (ctx.lootEntity != entt::null && ctx.lootIsBarter) {
        npcInv = &ctx.pool.inventory(ctx.convNpc);
        npcEq = ctx.reg.try_get<const game::Equipped>(ctx.lootEntity);
        bterms = game::barter_terms_for(
            static_cast<game::Faction>(ctx.pool.faction(ctx.convNpc)));
        std::snprintf(barterTitleBuf, sizeof barterTitleBuf, "БАРТЕР (%u%%)",
                      static_cast<unsigned>(bterms.payMultE3 / 10u));
        side.title = barterTitleBuf;
        side.slots = npcInv->slots;
        side.count = game::kInvSlots;
        std::snprintf(dealRateBuf, sizeof dealRateBuf,
                      "Курс скупщика: приём %u%%  |  продажа %u%%",
                      static_cast<unsigned>(bterms.payMultE3 / 10u),
                      static_cast<unsigned>(bterms.chargeMultE3 / 10u));
        if (game::npc_ref_current(ctx.pool, *nrInv))
            barterMe = game::npc_handle(nrInv->id, nrInv->gen);
        barterCredit = game::desire_debt(
            ctx.desires, ctx.pool.handle(ctx.convNpc), barterMe);
        bpv = game::barter_preview(pinv, &peq, *npcInv, npcEq, ctx.barterOffer,
                                   bterms, barterCredit);
        for (int i = 0; i < game::kInvSlots; ++i) {
            ownQty[i] = game::barter_offered(
                ctx.barterOffer, game::BarterSide::Own, pinv, &peq, i);
            otherQty[i] = game::barter_offered(
                ctx.barterOffer, game::BarterSide::Their, *npcInv, npcEq, i);
            ownCap[i] = game::barter_cap(pinv, &peq, i);
            otherCap[i] = game::barter_cap(*npcInv, npcEq, i);
        }
        if (!bpv.anyMarked && barterCredit > 0) {
            std::snprintf(ctx.dealLine, ctx.dealLineCap,
                          "должен тебе %lld руб — отметь, что берёшь в счёт долга",
                          static_cast<long long>(barterCredit));
        } else if (!bpv.anyMarked) {
            std::snprintf(ctx.dealLine, ctx.dealLineCap,
                          "отметь, что берёшь и что даёшь");
        } else if (!bpv.covered) {
            std::snprintf(
                ctx.dealLine, ctx.dealLineCap,
                "ВЗЯТЬ %lld | ДАТЬ %lld | не хватает %lld руб — добавь на весы",
                static_cast<long long>(bpv.takeCost),
                static_cast<long long>(bpv.givePay),
                static_cast<long long>(bpv.cash));
        } else if (bpv.creditUsed > 0) {
            std::snprintf(
                ctx.dealLine, ctx.dealLineCap,
                "ВЗЯТЬ %lld | ДАТЬ %lld | в счёт долга %lld из %lld — T подписать",
                static_cast<long long>(bpv.takeCost),
                static_cast<long long>(bpv.givePay),
                static_cast<long long>(bpv.creditUsed),
                static_cast<long long>(barterCredit));
        } else if (bpv.cash < 0) {
            std::snprintf(
                ctx.dealLine, ctx.dealLineCap,
                "ВЗЯТЬ %lld | ДАТЬ %lld | переплата %lld руб, сдачи нет — T подписать",
                static_cast<long long>(bpv.takeCost),
                static_cast<long long>(bpv.givePay),
                static_cast<long long>(-bpv.cash));
        } else {
            std::snprintf(ctx.dealLine, ctx.dealLineCap,
                          "ВЗЯТЬ %lld | ДАТЬ %lld — T подписать",
                          static_cast<long long>(bpv.takeCost),
                          static_cast<long long>(bpv.givePay));
        }
        policy.deal = true;
        policy.ownQty = ownQty;
        policy.otherQty = otherQty;
        policy.ownCap = ownCap;
        policy.otherCap = otherCap;
        policy.dealLine = ctx.dealLine;
        policy.dealRateLine = dealRateBuf;
        bool hasRublesToAdd = false;
        bool hasRublesOnScales = false;
        for (int i = 0; i < game::kInvSlots; ++i) {
            const game::ItemSlot& s = pinv.slots[i];
            if (!game::item_valid(s.item) || s.count == 0u) continue;
            const game::ItemDef& d = game::item_def(s.item);
            if (d.parPct != 100u || d.value <= 0) continue;
            if (ownQty[i] < ownCap[i]) hasRublesToAdd = true;
            if (ownQty[i] > 0u) hasRublesOnScales = true;
        }
        policy.dealCanBalance = bpv.anyMarked &&
                                ((bpv.cash > 0 && hasRublesToAdd) ||
                                 (bpv.cash < 0 && hasRublesOnScales));
        policy.dealOk = bpv.ok;
    } else if (ctx.lootEntity != entt::null) {
        if (ctx.lootIsCorpse) {
            corpseC = ctx.reg.try_get<game::Corpse>(ctx.lootEntity);
            boxC = ctx.reg.try_get<game::Container>(ctx.lootEntity);
            if (boxC) {
                side.title = "ТРУП";
                side.slots = boxC->inv.slots;
                side.count = game::kInvSlots;
            }
        } else {
            boxC = ctx.reg.try_get<game::Container>(ctx.lootEntity);
            if (boxC) {
                side.title = game::container_def(
                                 static_cast<game::ContainerKind>(boxC->kind))
                                 .title;
                side.slots = boxC->inv.slots;
                side.count = game::kInvSlots;
            }
        }
    }
    const bool twoSided = side.slots != nullptr;
    if (twoSided) policy.title = ctx.lootIsBarter ? "СДЕЛКА" : "ОБЫСК";

    auto take_box_slot = [&](int i, std::int32_t want) {
        if (!boxC || want <= 0 || i < 0 || i >= game::kInvSlots) return;
        const game::ItemId it = boxC->inv.slots[i].item;
        if (!game::item_valid(it)) return;
        const std::uint16_t moved = game::container_take_slot(
            ctx.reg, ctx.lootEntity, pinv, i,
            static_cast<std::uint16_t>(want < kWholeStack ? want : kWholeStack),
            &ctx.bus, &ctx.noiseField);
        ctx.containerTake += game::item_def(it).value * moved;
    };
    auto publish_rob_if_owned = [&](std::int32_t takenBefore) {
        if (ctx.containerTake == takenBefore || !ctx.reg.valid(ctx.player))
            return;
        const vec3 pp = ctx.reg.get<const Transform>(ctx.player).pos;
        const game::RoomId rid = game::room_at(
            ctx.floorRooms, static_cast<int>(pp.x / kCellSize),
            static_cast<int>(pp.y / kCellSize),
            static_cast<int>(pp.z / kCellSize));
        const std::uint16_t roomOwner = ctx.floorRooms.room_owner(rid);
        if (roomOwner == 0u) return;
        if (const auto* pref = ctx.reg.try_get<const game::NpcRef>(ctx.player);
            pref != nullptr && ctx.pool.valid(pref->id) &&
            roomOwner <= game::kSocietyCount &&
            ctx.pool.faction(pref->id) + 1u == roomOwner)
            return;
        game::deed_publish(ctx.bus, game::kVerbRob, ctx.player,
                           game::kInvalidHandle, pp, ctx.simTick);
    };
    auto mark_if_empty = [&]() {
        if (boxC && boxC->inv.empty()) {
            if (corpseC)
                corpseC->searched = true;
            else
                boxC->opened = true;
        }
    };

    InvUiRequest r = inventory_ui_draw(
        ctx.invUi, policy, pinv, &peq, game::inventory_mass_g(pinv),
        game::carry_capacity_g(game::body_quantity(
            ctx.reg, ctx.player, game::Quantity::Carry, ctx.simTick)),
        twoSided ? &side : nullptr);
    shell_hotbar_slots() = ctx.invUi.hotbar;

    if (ctx.lootIsBarter && npcInv &&
        ctx.consoleCtx.dealVerb != game::DealVerb::None) {
        const game::DealVerb dv = ctx.consoleCtx.dealVerb;
        ctx.consoleCtx.dealVerb = game::DealVerb::None;
        if (dv == game::DealVerb::Sign) {
            r = {InvUiRequest::Kind::Commit};
        } else {
            const bool their = dv == game::DealVerb::Take;
            const game::BarterSide sd =
                their ? game::BarterSide::Their : game::BarterSide::Own;
            const game::Inventory& from = their ? *npcInv : pinv;
            const game::Equipped* fromEq = their ? npcEq : &peq;
            std::int32_t left = ctx.consoleCtx.dealN;
            for (int k = 0; k < game::kInvSlots && left != 0; ++k) {
                const int i = left > 0 ? k : game::kInvSlots - 1 - k;
                if (!game::item_valid(from.slots[i].item) ||
                    game::item_row(from.slots[i].item) !=
                        game::item_row(ctx.consoleCtx.dealItem))
                    continue;
                const std::int32_t was =
                    game::barter_offered(ctx.barterOffer, sd, from, fromEq, i);
                left -= game::barter_offer_step(ctx.barterOffer, sd, from,
                                                fromEq, i, left) -
                        was;
            }
            std::fprintf(stderr,
                         "[торг] t=%llu весы консолью: %s %s %+d, сдвинуто %+d\n",
                         static_cast<unsigned long long>(ctx.simTick),
                         their ? "его" : "своё",
                         game::item_name(ctx.consoleCtx.dealItem),
                         ctx.consoleCtx.dealN, ctx.consoleCtx.dealN - left);
        }
    }

    switch (r.kind) {
    case InvUiRequest::Kind::Offer: {
        if (!ctx.lootIsBarter || !npcInv || r.slot >= game::kInvSlots) break;
        const game::BarterSide sd =
            r.other ? game::BarterSide::Their : game::BarterSide::Own;
        const game::Inventory& from = r.other ? *npcInv : pinv;
        const game::Equipped* fromEq = r.other ? npcEq : &peq;
        const std::uint16_t n =
            game::barter_offer_step(ctx.barterOffer, sd, from, fromEq, r.slot, r.n);
        const std::uint16_t cap = game::barter_cap(from, fromEq, r.slot);
        std::fprintf(stderr, "[торг] t=%llu весы: %s %s %u/%u%s\n",
                     static_cast<unsigned long long>(ctx.simTick),
                     r.other ? "его" : "своё",
                     game::item_valid(from.slots[r.slot].item)
                         ? game::item_name(from.slots[r.slot].item)
                         : "пусто",
                     n, cap,
                     cap < from.slots[r.slot].count ? ", надетое не идёт" : "");
        break;
    }
    case InvUiRequest::Kind::Commit: {
        if (!ctx.lootIsBarter || !npcInv) break;
        ctx.pendingBarter.offer = ctx.barterOffer;
        ctx.pendingBarter.terms = bterms;
        ctx.pendingBarter.credit = barterCredit;
        ctx.pendingBarter.partner = ctx.lootEntity;
        ctx.pendingBarter.theirId = ctx.convNpc;
        ctx.pendingBarter.armed = true;
        break;
    }
    case InvUiRequest::Kind::Take: {
        const std::int32_t before = ctx.containerTake;
        if (boxC && r.slot < game::kInvSlots) take_box_slot(r.slot, r.n);
        publish_rob_if_owned(before);
        mark_if_empty();
        game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        break;
    }
    case InvUiRequest::Kind::TakeAll: {
        const std::int32_t before = ctx.containerTake;
        for (int i = 0; i < game::kInvSlots; ++i) take_box_slot(i, kWholeStack);
        publish_rob_if_owned(before);
        mark_if_empty();
        game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        break;
    }
    case InvUiRequest::Kind::Give: {
        if (r.slot >= game::kInvSlots) break;
        game::ItemSlot& s = pinv.slots[r.slot];
        if (!game::item_valid(s.item) || s.count == 0u) break;
        if (boxC && r.n > 0 &&
            game::container_put(
                ctx.reg, ctx.lootEntity, s,
                static_cast<std::uint16_t>(r.n < kWholeStack ? r.n : kWholeStack),
                &ctx.bus, &ctx.noiseField) > 0u)
            game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        break;
    }
    case InvUiRequest::Kind::Equip: {
        if (r.slot >= game::kInvSlots) break;
        const auto slotIdx = static_cast<std::uint8_t>(r.slot);
        bool handBusy = false;
        if (game::hand_accepts(r.eqSlot)) {
            handBusy = anchor_loaded(
                ctx.reg, ctx.player,
                game::body_hand_node(ctx.reg, ctx.player,
                                     r.eqSlot == game::hand_slot(true) ? 1 : 0));
        }
        const bool ok =
            !handBusy &&
            (game::hand_accepts(r.eqSlot)
                 ? game::equip_hand(pinv, peq, slotIdx,
                                    r.eqSlot == game::hand_slot(true))
                 : (r.eqSlot != game::EquipSlot::None
                        ? game::equip_to(pinv, peq, slotIdx, r.eqSlot)
                        : game::equip_item(pinv, peq, slotIdx)));
        if (ok)
            game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        break;
    }
    case InvUiRequest::Kind::Unequip:
        game::unequip_slot(peq, r.eqSlot);
        game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        break;
    case InvUiRequest::Kind::Drop: {
        if (r.slot >= game::kInvSlots) break;
        game::ItemSlot& s = pinv.slots[r.slot];
        if (s.item != game::kInvalidItem && s.count > 0u) {
            const vec3 at = ctx.reg.get<const Transform>(ctx.player).pos;
            game::spawn_pickup(ctx.reg, ctx.activeLayer, at, s.item, 1,
                               s.charge);
            if (--s.count == 0u) {
                s = game::ItemSlot{};
                for (std::int8_t& hb : ctx.invUi.hotbar)
                    if (hb == static_cast<std::int8_t>(r.slot)) hb = -1;
                shell_hotbar_slots() = ctx.invUi.hotbar;
            }
            game::equip_forget_stale(pinv, peq);
            game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        }
        break;
    }
    case InvUiRequest::Kind::DropStack: {
        if (r.slot >= game::kInvSlots) break;
        game::ItemSlot& s = pinv.slots[r.slot];
        if (s.item != game::kInvalidItem && s.count > 0u) {
            const vec3 at = ctx.reg.get<const Transform>(ctx.player).pos;
            game::spawn_pickup(ctx.reg, ctx.activeLayer, at, s.item, s.count,
                               s.charge);
            s = game::ItemSlot{};
            for (std::int8_t& hb : ctx.invUi.hotbar)
                if (hb == static_cast<std::int8_t>(r.slot)) hb = -1;
            shell_hotbar_slots() = ctx.invUi.hotbar;
            game::equip_forget_stale(pinv, peq);
            game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        }
        break;
    }
    case InvUiRequest::Kind::MoveSlot: {
        move_or_merge_inv_slot(pinv, peq, ctx.invUi.hotbar, r.slot, r.dstSlot);
        shell_hotbar_slots() = ctx.invUi.hotbar;
        game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        break;
    }
    case InvUiRequest::Kind::Sort: {
        sort_and_merge_inventory(pinv, peq, ctx.invUi.hotbar, ctx.invUi.sel, r.sortMode);
        shell_hotbar_slots() = ctx.invUi.hotbar;
        game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        break;
    }
    case InvUiRequest::Kind::Repair:
        ctx.pendingRepairSlot = r.slot;
        ctx.pendingRepairStation = craft_station_under_aim(ctx.reg, ctx.focus);
        break;
    case InvUiRequest::Kind::Use:
        if (r.slot < game::kInvSlots &&
            pinv.slots[r.slot].item != game::kInvalidItem)
            ctx.useItemWanted = pinv.slots[r.slot].item;
        break;
    case InvUiRequest::Kind::AddAttr:
        if (r.slot < game::kAttrCount) {
            if (ctx.refreshConsoleCtx) ctx.refreshConsoleCtx(ctx.cbUser);
            char cmd[32];
            std::snprintf(cmd, sizeof cmd, "attr %s", game::kAttrTag[r.slot]);
            exec_console_cmd(ctx, cmd);
        }
        break;
    case InvUiRequest::Kind::TakePerk:
        if (r.slot < game::kPerkCount) {
            if (ctx.refreshConsoleCtx) ctx.refreshConsoleCtx(ctx.cbUser);
            char cmd[96];
            std::snprintf(cmd, sizeof cmd, "perk %s", game::kPerkIds[r.slot]);
            exec_console_cmd(ctx, cmd);
        }
        break;
    case InvUiRequest::Kind::BalanceRubles: {
        if (!ctx.lootIsBarter || !npcInv) break;
        const game::BarterPreview cur = game::barter_preview(
            pinv, &peq, *npcInv, npcEq, ctx.barterOffer, bterms, barterCredit);
        if (cur.cash > 0) {
            std::int64_t need = cur.cash;
            for (int i = 0; i < game::kInvSlots && need > 0; ++i) {
                const game::ItemSlot& s = pinv.slots[i];
                if (!game::item_valid(s.item) || s.count == 0u) continue;
                const game::ItemDef& d = game::item_def(s.item);
                if (d.parPct != 100u || d.value <= 0) continue;
                const std::uint16_t curOff = game::barter_offered(
                    ctx.barterOffer, game::BarterSide::Own, pinv, &peq, i);
                const std::uint16_t cap = game::barter_cap(pinv, &peq, i);
                if (curOff >= cap) continue;
                const std::int64_t unit = d.value;
                const std::int64_t wantUnits = (need + unit - 1) / unit;
                const std::int64_t room = static_cast<std::int64_t>(cap - curOff);
                const std::int32_t add =
                    static_cast<std::int32_t>(std::min(wantUnits, room));
                if (add > 0) {
                    game::barter_offer_step(ctx.barterOffer,
                                            game::BarterSide::Own, pinv, &peq,
                                            i, add);
                    need -= static_cast<std::int64_t>(add) * unit;
                }
            }
        } else if (cur.cash < 0) {
            std::int64_t excess = -cur.cash;
            for (int i = game::kInvSlots - 1; i >= 0 && excess > 0; --i) {
                const game::ItemSlot& s = pinv.slots[i];
                if (!game::item_valid(s.item) || s.count == 0u) continue;
                const game::ItemDef& d = game::item_def(s.item);
                if (d.parPct != 100u || d.value <= 0) continue;
                const std::uint16_t curOff = game::barter_offered(
                    ctx.barterOffer, game::BarterSide::Own, pinv, &peq, i);
                if (curOff == 0u) continue;
                const std::int64_t unit = d.value;
                const std::int64_t dropUnits = excess / unit;
                if (dropUnits <= 0) continue;
                const std::int32_t sub = static_cast<std::int32_t>(
                    std::min<std::int64_t>(dropUnits, curOff));
                if (sub > 0) {
                    game::barter_offer_step(ctx.barterOffer,
                                            game::BarterSide::Own, pinv, &peq,
                                            i, -sub);
                    excess -= static_cast<std::int64_t>(sub) * unit;
                }
            }
        }
        break;
    }
    default:
        break;
    }
}

void draw_craft_modal(GameUiDispatchCtx& ctx) {
    static bool wasCraftOpen = false;
    if (ctx.shell.window != UiWindow::Craft || !ctx.reg.valid(ctx.player)) {
        wasCraftOpen = false;
        return;
    }
    const game::InteractId bench = craft_station_under_aim(ctx.reg, ctx.focus);
    const bool isTerminal = (bench == game::interact_row("terminal"));
    if (!wasCraftOpen) {
        wasCraftOpen = true;
        ctx.terminalTab = isTerminal ? 1 : 0;
    }
    if (!isTerminal) ctx.terminalTab = 0;

    if (const auto* nrk = ctx.reg.try_get<const game::NpcRef>(ctx.player)) {
        if (ctx.pool.valid(nrk->id)) {
            bool craftOpen = true;
            if (isTerminal) {
                const ImGuiViewport* vp = ImGui::GetMainViewport();
                const float maxW = std::max(280.0f, vp->WorkSize.x - 16.0f);
                const float maxH = std::max(240.0f, vp->WorkSize.y - 16.0f);
                const float winW = std::clamp(
                    vp->WorkSize.x * 0.88f, std::min(560.0f, maxW),
                    std::min(1240.0f, maxW));
                const float winH = std::clamp(
                    vp->WorkSize.y * 0.88f, std::min(400.0f, maxH),
                    std::min(840.0f, maxH));
                static float s_termVpW = 0.0f;
                static float s_termVpH = 0.0f;
                const bool termVpChanged =
                    std::abs(vp->WorkSize.x - s_termVpW) > 1.0f ||
                    std::abs(vp->WorkSize.y - s_termVpH) > 1.0f;
                s_termVpW = vp->WorkSize.x;
                s_termVpH = vp->WorkSize.y;
                const ImGuiCond termCond = termVpChanged ? ImGuiCond_Always : ImGuiCond_Appearing;
                ImGui::SetNextWindowPos(
                    ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
                           vp->WorkPos.y + vp->WorkSize.y * 0.5f),
                    termCond, ImVec2(0.5f, 0.5f));
                ImGui::SetNextWindowSize(ImVec2(winW, winH), termCond);
                ImGui::SetNextWindowSizeConstraints(
                    ImVec2(std::min(280.0f, maxW), std::min(240.0f, maxH)),
                    ImVec2(maxW, maxH));
                const ImGuiWindowFlags tflags =
                    ImGuiWindowFlags_NoCollapse |
                    (ctx.terminalTab == 1
                         ? (ImGuiWindowFlags_NoScrollbar |
                            ImGuiWindowFlags_NoScrollWithMouse)
                         : ImGuiWindowFlags_None);
                if (ImGui::Begin("ТЕРМИНАЛ · ЭВМ-86###terminal_win", &craftOpen,
                                 tflags)) {
                    if (!ImGui::IsAnyItemActive()) {
                        if (ImGui::IsKeyPressed(ImGuiKey_1, false)) ctx.terminalTab = 2;
                        else if (ImGui::IsKeyPressed(ImGuiKey_2, false)) ctx.terminalTab = 1;
                        else if (ImGui::IsKeyPressed(ImGuiKey_3, false)) ctx.terminalTab = 0;
                    }
                    if (ImGui::Button(ctx.terminalTab == 2 ? "[1 · ПРОГРАММЫ]"
                                                           : " 1 · ПРОГРАММЫ "))
                        ctx.terminalTab = 2;
                    ImGui::SameLine();
                    if (ImGui::Button(ctx.terminalTab == 1 ? "[2 · ХРУЩНЕТ]"
                                                           : " 2 · ХРУЩНЕТ "))
                        ctx.terminalTab = 1;
                    ImGui::SameLine();
                    if (ImGui::Button(ctx.terminalTab == 0 ? "[3 · СБОРКА]"
                                                           : " 3 · СБОРКА "))
                        ctx.terminalTab = 0;
                    ImGui::Separator();
                    if (ctx.terminalTab == 1) {
                        const BloknetLiveSnap bsnap = make_bloknet_snap(ctx);
                        draw_bloknet_panel(ctx.bloknetUi, bsnap);
                    } else if (ctx.terminalTab == 2) {
                        if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
                        ImGui::TextColored(crt::kPhosphor, "ПРОГРАММЫ ЭВМ");
                        if (gpu::imgui_font_heading()) ImGui::PopFont();
                        ImGui::Separator();
                        ImGui::BulletText(
                            "КОСТИ (2d6 до 21 / до 31) — игровой стол на двоих: ставка и честный бросок");
                        ImGui::BulletText(
                            "ДЕШИФРАТОР ЛЕНТ ЕС-1045 — побитовый сдвиг и инверсия перфоленты");
                        ImGui::BulletText(
                            "РЕЛЕЙНЫЙ КОММУТАТОР 6 кВ — замыкание и размыкание силовых шин");
                        ImGui::BulletText(
                            "КВ-ПЕЛЕНГАТОР — настройка трёх частотных каналов по осциллографу");
                        ImGui::BulletText(
                            "БАЛАНСИР ДАВЛЕНИЯ — выравнивание четырёх контуров в зелёную зону");
                        ImGui::Spacing();
                        ImGui::PushTextWrapPos(0.0f);
                        ImGui::TextDisabled(
                            "Сеанс запускается в разговоре с жильцом [%s] — спросите о программе или ставке.",
                            bind_key_name(ctx.binds, "interact"));
                        ImGui::PopTextWrapPos();
                    } else {
                        const game::Equipped* ceq =
                            ctx.reg.try_get<const game::Equipped>(ctx.player);
                        const CraftUiRequest crq = draw_crafting_panel_ui(
                            ctx.crafting, ctx.pool.inventory(nrk->id), ceq, bench);
                        if (crq.kind != CraftUiRequest::Kind::None &&
                            ctx.pendingCraftReq.kind == CraftUiRequest::Kind::None)
                            ctx.pendingCraftReq = crq;
                    }
                    if (!ImGui::IsAnyItemActive() &&
                        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                         ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
                        craftOpen = false;
                    }
                }
                ImGui::End();
            } else {
                const game::Equipped* ceq =
                    ctx.reg.try_get<const game::Equipped>(ctx.player);
                const CraftUiRequest crq = draw_crafting_window_ui(
                    &craftOpen, ctx.crafting, ctx.pool.inventory(nrk->id), ceq,
                    bench);
                if (crq.kind != CraftUiRequest::Kind::None &&
                    ctx.pendingCraftReq.kind == CraftUiRequest::Kind::None)
                    ctx.pendingCraftReq = crq;
            }
            if (!craftOpen) {
                wasCraftOpen = false;
                ctx.shell.close_window();
                if (ctx.shell.playing() && !ctx.showConsole && !ctx.showBloknet)
                    sync_mouse_capture(ctx, true);
            }
        }
    }
}

struct FloorRaidDossier {
    const char* hazard;
    const char* loadout;
    const char* reward;
    const char* stations;
    bool needsMask;
};

FloorRaidDossier floor_raid_dossier(game::FloorKind kind) {
    switch (kind) {
        case game::FloorKind::Padic:
            return {"Тесные пролёты, бытовые стычки и засады в тамбурах.",
                    "Ближний бой или дробовик, фонарь, мел.",
                    "Жилые кладовки, подпольный тайник за щитком (пробки, спирт, наличные) и поручения.",
                    "Терминал Хрущнета, Лаборатория, Верстак, Касса, Койки, Кухня.", false};
        case game::FloorKind::Blame:
            return {"Бездна и открытые обрывы (падение смертельно); стрелки на мостах.",
                    "Дальний бой, лёгкий груз (без перегруза).",
                    "Релейные капсулы («Глазница Веретара», заряды пролома, рации), арсеналы и сейфы.",
                    "Терминал Хрущнета, Лаборатория, Токарка, Верстак, Касса.", false};
        case game::FloorKind::Khrushi:
            return {"Плотное население, уличный криминал, обесточки и протечки.",
                    "Базовый комплект, наличные рубли, лом для штукатурки.",
                    "Опорный жилой сектор: дворовый и подвальный схроны (лом, кислота), задания и торговля.",
                    "Терминал Хрущнета, Токарка, Верстак, Касса, Койки, Кухня.", false};
        case game::FloorKind::Boiler:
            return {"Метан под сводами (взрывается от огня), открытые топки и угар.",
                    "Противогаз ИП-4, огнестойкость; не стрелять в газе.",
                    "Турбинный и топливный шкафы (горючее, инструмент) и кладовка ЗИП за битым кирпичом.",
                    "Терминал Хрущнета, Токарка, Верстак.", true};
        case game::FloorKind::Collector:
            return {"Кислотные каналы, едкий пар и затопленные коллекторные шлюзы.",
                    "Противогаз ИП-4, химброня ликвидатора, запас бинтов.",
                    "Тайник водолаза («Медный Якорь», ФОС, гарпун), химшкаф шлюза и редкая химзащита.",
                    "Терминал Хрущнета, Лаборатория, Токарка, Верстак, Касса.", true};
        case game::FloorKind::Archive:
            return {"Тьма, горючие стеллажи с перфолентой, ПСИ-шум и криоутечки.",
                    "Фонарь ФОС, ПСИ-стабилизатор, аккуратность с огнём.",
                    "Сейфы спецархива и машзал ЕС-1045: редкие чертежи, ПСИ-стабилизаторы, «Глазница Веретара» и дорогие бумаги.",
                    "Терминал Хрущнета, Лаборатория, Токарка, Верстак.", false};
        case game::FloorKind::Depot:
            return {"Глубокие смотровые канавы с соляркой на воде, стаи в темноте.",
                    "Фонарь, дробовик или автомат, лом для вскрытия.",
                    "Ремдок (болторезы, электроды), склад ГСМ с топливом, грузовые контейнеры и броня 6Б2.",
                    "Терминал Хрущнета, Токарка, Верстак, Касса.", false};
        case game::FloorKind::Hydroponics:
            return {"Споры плесени (режут шаг и сбивают прицел) и ядовитая влага.",
                    "Противогаз ИП-4, ингалятор от спор, уголь, лом.",
                    "Семенные ящики, саншлюз (ингаляторы, фильтры ИП-4) и лабшкафы НИИ с реагентами.",
                    "Терминал Хрущнета, Лаборатория, Верстак.", true};
        case game::FloorKind::Conduit:
            return {"Стеклянные газовые камеры (хлор и метан) и вертикальные шахты.",
                    "Противогаз ИП-4, химзащита, плотный боекомплект.",
                    "Закладка ГУСЛ (химброня, ИП-4, боевой ствол) и сейф гермоствола за ржавым шлюзом.",
                    "Терминал Хрущнета, Лаборатория, Токарка, Верстак, Койки.", true};
        case game::FloorKind::Infirmary:
            return {"Заражённые палаты, разлит спирт у боксов, утечки дезгаза и ПСИ-эхо.",
                    "Противогаз ИП-4, аптечки АИ-2, ПСИ-препараты; без искр.",
                    "Аптечный сейф строгого учёта (морфин, АИ-2, ПСИ-стабилизаторы) и стерильные медшкафы.",
                    "Терминал Хрущнета, Лаборатория, Верстак, Койки.", true};
        case game::FloorKind::Substation:
            return {"Высоковольтные шины, горящие масляные приямки и ржавые стыки.",
                    "Фонарь ФОС, диэлектрика или химкостюм, кислота и лом.",
                    "Релейные стойки (пускатели ПМЕ-211, микросхемы) и высоковольтные шкафы (энергоячейки, ФОС).",
                    "Терминал Хрущнета, Токарка, Верстак.", false};
        case game::FloorKind::Bazaar:
            return {"Вооружённые торговцы — кража поднимет на уши весь сектор.",
                    "Наличные рубли, бумажные схемы и улики, свободный вес.",
                    "Центр бартера стояка: лучший курс на схемы и документы, фильтры ИП-4, патроны и редкие узлы.",
                    "Терминал Хрущнета, Лаборатория, Токарка, Верстак, Касса, Койки, Кухня.", false};
        case game::FloorKind::Slaughterhouse:
            return {"Кровь с кислотой даёт хлор; тяжёлые твари, скользкие желоба и ледяные камеры.",
                    "Противогаз ИП-4, тяжёлая броня, мощный ствол, бинты.",
                    "Сейф убойного цеха и замурованная стенка нефа: «Сердечный Зажим Шва», броня и мясные пробы.",
                    "Терминал Хрущнета, Лаборатория, Токарка, Верстак.", true};
        case game::FloorKind::Metro:
            return {"Длинные тёмные тоннели, обвалы и плотные засады на путях.",
                    "Фонарь, дальнобойное оружие, лом, кислота для переборки ремцеха.",
                    "Шкаф дежурного метро, оружейный запас, ремцех за ржавой переборкой и ниша у вагонов.",
                    "Терминал Хрущнета, Токарка, Верстак, Касса.", false};
        case game::FloorKind::Reactor:
            return {"Черенковская зона РБМК: смертельный фон, ПСИ-резонанс и баки кислоты.",
                    "Полная химзащита и ИП-4, ПСИ-стабилизаторы, Дары Шва.",
                    "Сейф БЩУ: редкие чертежи, энергоячейки, Дары Шва и шкафы ОВБ за кольцевым рвом.",
                    "Терминал Хрущнета, Лаборатория, Токарка, Верстак.", true};
        case game::FloorKind::Vent_tower:
            return {"Многоярусная вентшахта с газовыми карманами и подвесными баллонами; сквозняки и обрывы.",
                    "Противогаз ИП-4, фонарь, лом для штукатурки; не пробивать баллоны.",
                    "Шкафы ликвидации и дежурки ГО на верхних галереях, узлы щитовых и замурованные ниши.",
                    "Терминал Хрущнета, Токарка, Верстак.", true};
        case game::FloorKind::Laundry:
            return {"Паровые котлы на антресоли, дезкамеры с едким паром и обрушенный зал.",
                    "Противогаз ИП-4 от пара дезкамер, водостойкая одежда, лом.",
                    "Саншлюзы (фильтры ИП-4, уголь), запасы ГО, ящики котельной и схрон за свежей штукатуркой.",
                    "Терминал Хрущнета (станков сборки нет — берите запас заранее).", true};
        case game::FloorKind::Cantina:
            return {"Ледяные холодильные камеры, кипящие котлы пищеблока, засады в подвальных складах.",
                    "Свободный вес под припасы, лом для замурованных складов и дверей камер.",
                    "Богатые продуктовые склады (консервы, сгущёнка, вода), запас ГО и сейф за тонкой штукатуркой.",
                    "Терминал Хрущнета, Касса, Кухонные плиты.", false};
        case game::FloorKind::Clinic_lab:
            return {"Закрытый корпус НИИ: стеклянные камеры вивария, коллектор биоотходов и шлюзы дезинфекции.",
                    "Противогаз ИП-4, химзащита, лом и кислота; не разбивать камеры без нужды.",
                    "Аптечный сейф за штукатуркой, лабшкафы НИИ ОВС, шкафы ликвидации и закрытый отсек за ржавой дверью.",
                    "Терминал Хрущнета, Лаборатория (верстака и токарки нет).", true};
        case game::FloorKind::Cryo_vault:
            return {"Герметичные крио-баки с ядовитым газом и кислотой, кислотные желоба и три яруса атриума.",
                    "Противогаз ИП-4, химзащита, лом для штукатурки; не пробивать стекло баков.",
                    "Техблок с сейфом БЩУ, фармсейфом, арсеналом, шкафом ликвидации, кислотным проходом и нишей второго яруса.",
                    "Терминал Хрущнета, Лаборатория, Токарка, Верстак, Койки.", true};
        case game::FloorKind::Count:
            break;
    }
    return {"Неизвестный сектор стояка.", "Базовое снаряжение и фонарь.",
            "Неразведанные припасы сектора.", "Нет данных ЭВМ-86.", false};
}

void draw_journal_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Journal || !ctx.reg.valid(ctx.player))
        return;
    g_seenJournal = true;
    ctx.journalRows.clear();
    const auto* nrj = ctx.reg.try_get<const game::NpcRef>(ctx.player);
    if (nrj != nullptr && game::npc_ref_current(ctx.pool, *nrj)) {
        const game::NpcHandle me = game::npc_handle(nrj->id, nrj->gen);
        for (const game::Desire& d : ctx.desires.rows) {
            if (d.executor != me || (d.amount == 0 && d.debt == 0) ||
                !ctx.pool.handle_valid(d.customer))
                continue;
            const game::NpcId cid = game::npc_handle_id(d.customer);
            const game::ItemId want = game::item_of_row(d.target.id);
            JournalRow r{};
            npc_title(ctx.pool, cid, r.who, sizeof r.who);
            r.want = game::item_name(want);
            r.floor = ctx.pool.floor(cid);
            r.floorTitle = floor_title_for_no(r.floor);
            r.ageMin = static_cast<std::uint32_t>(
                (ctx.simTick - d.since) /
                (static_cast<std::uint64_t>(kSimHz) * 60u));
            r.have = game::inventory_count(ctx.pool.inventory(nrj->id), want);
            r.amount = d.amount;
            r.debt = d.debt;
            ctx.journalRows.push_back(r);
        }
    }

    constexpr std::size_t kMaxChron = 12;
    char chronBufs[kMaxChron][192] = {};
    const char* chronPtrs[kMaxChron] = {};
    std::size_t chronN = 0;
    if (ctx.programWorld.forecast.valid &&
        game::program_format_forecast_ru(ctx.programWorld.forecast, ctx.simTick,
                                         chronBufs[chronN],
                                         sizeof chronBufs[chronN]) > 0u) {
        chronPtrs[chronN] = chronBufs[chronN];
        ++chronN;
    }
    const std::uint32_t liveChron = ctx.chron.live();
    const std::size_t remChron = kMaxChron - chronN;
    const std::uint32_t takeChron =
        liveChron < remChron ? liveChron : static_cast<std::uint32_t>(remChron);
    for (std::uint32_t i = 0; i < takeChron; ++i) {
        if (const game::Fact* f = ctx.chron.nth(liveChron - 1u - i)) {
            if (game::fact_line(*f, ctx.pool, ctx.simTick, chronBufs[chronN],
                                sizeof chronBufs[chronN]) > 0) {
                chronPtrs[chronN] = chronBufs[chronN];
                ++chronN;
            }
        }
    }

    std::array<int, game::kFloorClaimCount> sortedFloors{};
    for (std::size_t i = 0; i < game::kFloorClaimCount; ++i)
        sortedFloors[i] = game::kFloorClaims[i].number;
    std::sort(sortedFloors.begin(), sortedFloors.end(), std::greater<int>());

    std::array<JournalFloorEntry, game::kFloorClaimCount> floorEntries{};
    std::size_t floorEntryN = 0;
    for (int f : sortedFloors) {
        if (ctx.registry.module_at(f) == game::kInvalidModule) continue;
        const game::FloorSpec* fsp = spec_for_floor(f);
        const game::FloorKind fk = fsp ? fsp->kind : game::FloorKind::Khrushi;
        const FloorRaidDossier dos = floor_raid_dossier(fk);
        JournalFloorEntry& fe = floorEntries[floorEntryN++];
        fe.number = f;
        fe.title = floor_title_ru(fk);
        fe.hazard = dos.hazard;
        fe.reward = dos.reward;
        fe.stations = dos.stations;
        fe.current = (f == ctx.currentFloor);
        fe.visited = fe.current || ctx.fastTravel.unlocked(f);
        fe.needsMask = dos.needsMask;
        fe.highRisk =
            (fsp && fsp->hostility >= 0.65f) || fk == game::FloorKind::Blame ||
            fk == game::FloorKind::Reactor || fk == game::FloorKind::Slaughterhouse ||
            fk == game::FloorKind::Cryo_vault || f <= 1;
    }

    JournalContext jctx{};
    jctx.currentFloor = ctx.currentFloor;
    jctx.currentFloorTitle = floor_title_for_no(ctx.currentFloor);
    jctx.chronicleLines = chronPtrs;
    jctx.chronicleCount = chronN;
    jctx.floors = floorEntries.data();
    jctx.floorCount = floorEntryN;
    jctx.samosborCount = ctx.samosbor.count;

    if (!journal_ui_draw(ctx.journalRows.data(), ctx.journalRows.size(), &jctx)) {
        ctx.shell.close_window();
        if (ctx.shell.playing() && !ctx.showConsole)
            sync_mouse_capture(ctx, true);
    }
}

void draw_elevator_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Elevator || !ctx.reg.valid(ctx.player))
        return;
    const Transform& et = ctx.reg.get<const Transform>(ctx.player);
    const int ecx = wrap_macro(static_cast<int>(et.pos.x / kCellSize));
    const int ecy = wrap_macro(static_cast<int>(et.pos.y / kCellSize));
    const int shaft = game::fast_hub_near(ecx, ecy);
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImGuiStyle& elevSt = ImGui::GetStyle();
    const float maxElevW = std::max(300.0f, vp->WorkSize.x - 16.0f);
    const float maxElevH = std::max(260.0f, vp->WorkSize.y - 16.0f);
    const float minRouteColW =
        ImGui::CalcTextSize("[ВЫЗОВ] Эт. 16 · Закрытый корпус").x +
        elevSt.FramePadding.x * 2.0f + elevSt.WindowPadding.x * 2.0f +
        elevSt.ScrollbarSize + 18.0f;
    const float winW = std::min(std::max(820.0f, minRouteColW * 2.15f), maxElevW);
    const float winH = std::min(580.0f, maxElevH);
    ImGui::SetNextWindowPos(
        ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
               vp->WorkPos.y + vp->WorkSize.y * 0.5f),
        ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(std::min(320.0f, maxElevW), std::min(260.0f, maxElevH)),
        ImVec2(maxElevW, maxElevH));

    static int s_previewFloor = game::kStartFloorNumber;
    static int s_lastOpenedFloor = -9999;
    if (s_lastOpenedFloor != ctx.currentFloor) {
        s_lastOpenedFloor = ctx.currentFloor;
        s_previewFloor = ctx.currentFloor;
    }

    bool elevOpen = true;
    if (ImGui::Begin("ЭВМ-86 · ЛИФТ И ВЫБОР ЭТАЖА###elev_win", &elevOpen,
                     ImGuiWindowFlags_NoCollapse)) {
        if (!ImGui::IsAnyItemActive() &&
            (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
             ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
            elevOpen = false;
        }
        if (shaft < 0) {
            ImGui::TextColored(crt::kDanger, "[ВНЕ КАБИНЫ ЛИФТА]");
            ImGui::TextWrapped(
                "Встаньте внутрь кабины лифта — на каждом этаже работают "
                "четыре шахты вертикальной связи.");
        } else {
            if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
            ImGui::TextColored(crt::kPhosphor, "ЛИФТ %d  |  ЭТАЖ %d: %s",
                               shaft, ctx.currentFloor,
                               floor_title_for_no(ctx.currentFloor));
            if (gpu::imgui_font_heading()) ImGui::PopFont();

            const int cabin = game::fast_hub_at(ecx, ecy);
            if (cabin < 0)
                ImGui::TextColored(
                    crt::kAmber,
                    "[ПРОЁМ ЗАНЯТ] войдите в кабину — двери не закроются");
            if (cabin >= 0) ctx.fastTravel.unlock(ctx.currentFloor);
            bool cabinPower = true;
            if (cabin >= 0 && ctx.activeLayer != kInvalidLayer) {
                const game::CabinCell curCabin = game::ride_from_cell(
                    ctx.reg, ctx.player, cabin,
                    lift_cabin_coord(ctx.streamer, ctx.registry,
                                     ctx.currentFloor, cabin),
                    steer_frame_of(
                        &ctx.stack.layer(ctx.activeLayer).gravity()));
                cabinPower = game::elevator_cabin_powered(
                    ctx.nav.network(), curCabin, ctx.simTick);
                if (!cabinPower)
                    ImGui::TextColored(crt::kDanger,
                                       "Лифт обесточен — проверьте щиток");
            }
            ImGui::Separator();
            if (ctx.refreshConsoleCtx) ctx.refreshConsoleCtx(ctx.cbUser);

            const ImVec2 avail = ImGui::GetContentRegionAvail();
            const bool split = avail.x >= std::max(560.0f, minRouteColW + 240.0f);
            const float leftW = split ? std::clamp(std::max(avail.x * 0.45f, minRouteColW),
                                                   250.0f, avail.x * 0.52f)
                                      : 0.0f;
            const float leftH = split ? 0.0f : std::clamp(avail.y * 0.48f, 150.0f, 260.0f);

            std::array<int, game::kFloorClaimCount> sortedFloors{};
            std::size_t listedCount = 0u;
            for (std::size_t i = 0; i < game::kFloorClaimCount; ++i) {
                const int fno = game::kFloorClaims[i].number;
                if (ctx.registry.module_at(fno) != game::kInvalidModule)
                    sortedFloors[listedCount++] = fno;
            }
            std::sort(sortedFloors.begin(),
                      sortedFloors.begin() + static_cast<std::ptrdiff_t>(listedCount),
                      std::greater<int>());

            const int dstDown =
                game::next_labelled_floor(ctx.registry, ctx.currentFloor, -1);
            const int dstUp =
                game::next_labelled_floor(ctx.registry, ctx.currentFloor, +1);

            if (!ImGui::IsAnyItemActive() && listedCount > 0u) {
                std::size_t curIdx = 0u;
                bool foundIdx = false;
                for (std::size_t i = 0; i < listedCount; ++i) {
                    if (sortedFloors[i] == s_previewFloor) {
                        curIdx = i;
                        foundIdx = true;
                        break;
                    }
                }
                if (!foundIdx) s_previewFloor = sortedFloors[0];
                if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true) ||
                    ImGui::IsKeyPressed(ImGuiKey_W, true) ||
                    ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp, true)) {
                    curIdx = (curIdx == 0u) ? (listedCount - 1u) : (curIdx - 1u);
                    s_previewFloor = sortedFloors[curIdx];
                } else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true) ||
                           ImGui::IsKeyPressed(ImGuiKey_S, true) ||
                           ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, true)) {
                    curIdx = (curIdx + 1u) % listedCount;
                    s_previewFloor = sortedFloors[curIdx];
                } else if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                           ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
                           ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false)) {
                    const int targetF = s_previewFloor;
                    if (cabin >= 0 && cabinPower && targetF != ctx.currentFloor) {
                        if (targetF == dstDown || targetF == dstUp) {
                            if (ctx.startLiftRide &&
                                ctx.startLiftRide(ctx.cbUser, targetF, cabin, true)) {
                                ctx.shell.close_window();
                                if (ctx.shell.playing() && !ctx.showConsole)
                                    sync_mouse_capture(ctx, true);
                            }
                        } else if (ctx.fastTravel.unlocked(targetF)) {
                            int hub = -1;
                            if (game::fast_travel_gate(ctx.fastTravel, ctx.registry,
                                                       ctx.currentFloor, targetF,
                                                       ecx, ecy, &hub) ==
                                game::FastTravelGate::Ok) {
                                ctx.fastTravel.unlock(ctx.currentFloor);
                                if (ctx.startLiftRide &&
                                    ctx.startLiftRide(ctx.cbUser, targetF, hub, true)) {
                                    ctx.shell.close_window();
                                    if (ctx.shell.playing() && !ctx.showConsole)
                                        sync_mouse_capture(ctx, true);
                                }
                            }
                        }
                    }
                }
            }

            const bool keyNavMoved =
                !ImGui::IsAnyItemActive() &&
                (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true) ||
                 ImGui::IsKeyPressed(ImGuiKey_W, true) ||
                 ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp, true) ||
                 ImGui::IsKeyPressed(ImGuiKey_DownArrow, true) ||
                 ImGui::IsKeyPressed(ImGuiKey_S, true) ||
                 ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, true));

            if (ImGui::BeginChild("##elev_routes", ImVec2(leftW, leftH), true)) {
                char downLabel[192];
                if (dstDown != ctx.currentFloor)
                    std::snprintf(downLabel, sizeof downLabel,
                                  "▼ ВНИЗ · этаж %d (%s)##dn", dstDown,
                                  floor_title_for_no(dstDown));
                else
                    std::snprintf(downLabel, sizeof downLabel,
                                  "▼ ВНИЗ (конечная)##dn");
                utf8_trim_incomplete(downLabel, std::strlen(downLabel));
                char upLabel[192];
                if (dstUp != ctx.currentFloor)
                    std::snprintf(upLabel, sizeof upLabel,
                                  "▲ ВВЕРХ · этаж %d (%s)##up", dstUp,
                                  floor_title_for_no(dstUp));
                else
                    std::snprintf(upLabel, sizeof upLabel,
                                  "▲ ВВЕРХ (конечная)##up");
                utf8_trim_incomplete(upLabel, std::strlen(upLabel));

                ImGui::BeginDisabled(cabin < 0 || !cabinPower ||
                                     dstDown == ctx.currentFloor);
                if (ImGui::Button(downLabel, ImVec2(-FLT_MIN, 0))) {
                    if (cabin >= 0 && dstDown != ctx.currentFloor &&
                        ctx.startLiftRide &&
                        ctx.startLiftRide(ctx.cbUser, dstDown, cabin, true)) {
                        ctx.shell.close_window();
                        if (ctx.shell.playing() && !ctx.showConsole)
                            sync_mouse_capture(ctx, true);
                    }
                }
                if (dstDown != ctx.currentFloor && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    s_previewFloor = dstDown;
                ImGui::EndDisabled();

                ImGui::BeginDisabled(cabin < 0 || !cabinPower ||
                                     dstUp == ctx.currentFloor);
                if (ImGui::Button(upLabel, ImVec2(-FLT_MIN, 0))) {
                    if (cabin >= 0 && dstUp != ctx.currentFloor &&
                        ctx.startLiftRide &&
                        ctx.startLiftRide(ctx.cbUser, dstUp, cabin, true)) {
                        ctx.shell.close_window();
                        if (ctx.shell.playing() && !ctx.showConsole)
                            sync_mouse_capture(ctx, true);
                    }
                }
                if (dstUp != ctx.currentFloor && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    s_previewFloor = dstUp;
                ImGui::EndDisabled();

                ImGui::Separator();
                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextColored(crt::kAmber, "ЭТАЖИ СТОЯКА (W/S — выбор, Enter — ехать)");
                ImGui::PopTextWrapPos();

                for (std::size_t i = 0; i < listedCount; ++i) {
                    const int f = sortedFloors[i];
                    const bool isHere = (f == ctx.currentFloor);
                    const bool isAdj = (f == dstDown || f == dstUp);
                    const bool unlocked = isHere || ctx.fastTravel.unlocked(f);
                    const bool isSelected = (f == s_previewFloor);
                    const game::FloorSpec* fsp = spec_for_floor(f);
                    const bool deepFloor = f <= 1 || f == 15 || f == 20;
                    const bool highRisk =
                        fsp && (fsp->hostility >= 0.65f ||
                                fsp->kind == game::FloorKind::Blame || deepFloor);
                    const char* badge = isHere     ? "[ЗДЕСЬ]"
                                      : unlocked   ? "[ВЫЗОВ]"
                                      : isAdj      ? "[СОСЕД]"
                                                   : "[ЗАКРЫТ]";
                    char row[224];
                    std::snprintf(row, sizeof row, "%s%s%s Эт. %d · %s##ft%d",
                                  isSelected ? "> " : "  ",
                                  f == game::kStartFloorNumber ? "[СТАРТ] " : "",
                                  badge,
                                  f, floor_title_for_no(f), f);
                    utf8_trim_incomplete(row, std::strlen(row));
                    const bool canJump = !isHere && (unlocked || isAdj) && cabin >= 0 && cabinPower;
                    ImGui::PushStyleColor(
                        ImGuiCol_Text,
                        isHere     ? crt::kAmber
                        : unlocked ? (highRisk ? crt::kDanger : crt::kPhosphor)
                        : isAdj    ? crt::kAmber
                                   : crt::kMuted);
                    if (isSelected)
                        ImGui::PushStyleColor(ImGuiCol_Button, crt::kFrameActive);
                    ImGui::BeginDisabled(!canJump);
                    if (ImGui::Button(row, ImVec2(-FLT_MIN, 0))) {
                        if (isAdj && !unlocked) {
                            if (ctx.startLiftRide &&
                                ctx.startLiftRide(ctx.cbUser, f, cabin, true)) {
                                ctx.shell.close_window();
                                if (ctx.shell.playing() && !ctx.showConsole)
                                    sync_mouse_capture(ctx, true);
                            }
                        } else {
                            int hub = -1;
                            if (game::fast_travel_gate(ctx.fastTravel, ctx.registry,
                                                       ctx.currentFloor, f, ecx, ecy,
                                                       &hub) ==
                                game::FastTravelGate::Ok) {
                                ctx.fastTravel.unlock(ctx.currentFloor);
                                if (ctx.startLiftRide &&
                                    ctx.startLiftRide(ctx.cbUser, f, hub, true)) {
                                    ctx.shell.close_window();
                                    if (ctx.shell.playing() && !ctx.showConsole)
                                        sync_mouse_capture(ctx, true);
                                }
                            }
                        }
                    }
                    if (isSelected && keyNavMoved)
                        ImGui::SetScrollHereY(0.5f);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                        s_previewFloor = f;
                    ImGui::EndDisabled();
                    if (isSelected) ImGui::PopStyleColor();
                    ImGui::PopStyleColor();
                }
            }
            ImGui::EndChild();

            if (split) ImGui::SameLine();

            if (ImGui::BeginChild("##elev_dossier", ImVec2(0.0f, 0.0f), true)) {
                const game::FloorSpec* dsp = spec_for_floor(s_previewFloor);
                const game::FloorKind dk = dsp ? dsp->kind : game::FloorKind::Khrushi;
                const FloorRaidDossier dos = floor_raid_dossier(dk);
                const bool isHere = (s_previewFloor == ctx.currentFloor);
                const bool isAdjPreview =
                    (s_previewFloor == dstDown || s_previewFloor == dstUp);
                const bool unlocked = isHere || ctx.fastTravel.unlocked(s_previewFloor);

                ImGui::PushTextWrapPos(0.0f);
                if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
                ImGui::TextColored(crt::kAmber, "СВОДКА ЭВМ-86 · ЭТАЖ %d: %s",
                                   s_previewFloor, floor_title_for_no(s_previewFloor));
                if (gpu::imgui_font_heading()) ImGui::PopFont();

                const float host = dsp ? dsp->hostility : 0.2f;
                const char* threatLvl =
                    (dk == game::FloorKind::Reactor || dk == game::FloorKind::Slaughterhouse || host >= 0.75f)
                        ? "СМЕРТЕЛЬНЫЙ"
                        : (dk == game::FloorKind::Blame || dk == game::FloorKind::Cryo_vault ||
                           dk == game::FloorKind::Clinic_lab || host >= 0.55f)
                              ? "ВЫСОКИЙ"
                              : (host >= 0.32f ? "СРЕДНИЙ" : "УМЕРЕННЫЙ");
                const ImVec4 threatCol =
                    (host >= 0.65f || dk == game::FloorKind::Blame ||
                     dk == game::FloorKind::Reactor || dk == game::FloorKind::Cryo_vault)
                        ? crt::kDanger
                        : (host >= 0.32f || dos.needsMask ? crt::kAmber : crt::kPhosphor);

                ImGui::TextColored(threatCol, "УГРОЗА: %s", threatLvl);
                if (dos.needsMask) {
                    ImGui::SameLine();
                    ImGui::TextColored(crt::kDanger, " [НУЖЕН ИП-4]");
                }
                ImGui::TextColored(
                    isHere         ? crt::kAmber
                    : unlocked     ? crt::kPhosphor
                    : isAdjPreview ? crt::kAmber
                                   : crt::kMuted,
                    "ДОСТУП: %s",
                    isHere         ? "ВЫ ЗДЕСЬ"
                    : unlocked     ? "ОТКРЫТ (прямой вызов)"
                    : isAdjPreview ? "СОСЕДНИЙ (ехать по шахте сейчас)"
                                   : "НЕ ОТКРЫТ (дойдите по соседним этажам)");
                ImGui::Separator();

                ImGui::TextColored(crt::kDanger, "ЧТО ОПАСНО:");
                ImGui::TextColored(crt::kText, "  %s", dos.hazard);
                ImGui::Spacing();

                ImGui::TextColored(crt::kPhosphor, "ЗАЧЕМ ЕХАТЬ:");
                ImGui::TextColored(crt::kText, "  %s", dos.reward);
                ImGui::Spacing();

                ImGui::TextColored(crt::kAmber, "ЧТО ВЗЯТЬ С СОБОЙ:");
                ImGui::TextColored(crt::kText, "  %s", dos.loadout);
                ImGui::Spacing();

                ImGui::TextColored(crt::kPhosphorDim, "СТАНКИ И УЗЛЫ:");
                ImGui::TextColored(crt::kText, "  %s", dos.stations);
                ImGui::Spacing();
                ImGui::Separator();

                ImGui::TextColored(crt::kPhosphorDim, "ВАША ЭКИПИРОВКА:");
                const auto* nrE = ctx.reg.try_get<const game::NpcRef>(ctx.player);
                const auto* eqE = ctx.reg.try_get<const game::Equipped>(ctx.player);
                if (nrE && ctx.pool.valid(nrE->id) && eqE) {
                    const game::Inventory& einv = ctx.pool.inventory(nrE->id);
                    const game::ItemId headIt = game::equipped_item(
                        einv, *eqE, game::role_slot(game::FormRole::Sense));
                    const game::ItemId torsoIt = game::equipped_item(
                        einv, *eqE, game::kTorsoSlot);
                    const game::ItemId rootIt = game::equipped_item(
                        einv, *eqE, game::role_slot(game::FormRole::Core));
                    if (game::item_valid(headIt)) {
                        ImGui::TextColored(crt::kPhosphor, "  + Голова: %s",
                                           game::item_name(headIt));
                    } else if (dos.needsMask) {
                        ImGui::TextColored(crt::kDanger,
                                           "  ! Голова открыта — высок риск газа/спор!");
                    } else {
                        ImGui::TextColored(crt::kPhosphorDim, "  - Голова: без защиты");
                    }
                    if (game::item_valid(torsoIt)) {
                        ImGui::TextColored(crt::kPhosphor, "  + Броня: %s",
                                           game::item_name(torsoIt));
                    } else {
                        ImGui::TextColored(host >= 0.45f ? crt::kAmber : crt::kPhosphorDim,
                                           "  - Броня: гражданская одежда");
                    }
                    if (game::item_valid(rootIt)) {
                        ImGui::TextColored(ImVec4(0.84f, 0.56f, 1.0f, 1.0f),
                                           "  + Пояс (Дар Шва): %s",
                                           game::item_name(rootIt));
                    }
                }
                const bool canLaunchPreview =
                    !isHere && (unlocked || isAdjPreview) && cabin >= 0 && cabinPower;
                if (!isHere) {
                    ImGui::Spacing();
                    ImGui::Separator();
                    char goLbl[128];
                    std::snprintf(goLbl, sizeof goLbl,
                                  canLaunchPreview
                                      ? "ПОЕХАТЬ НА ЭТАЖ %d [Enter]##elev_go"
                                      : "ЭТАЖ %d НЕДОСТУПЕН##elev_go",
                                  s_previewFloor);
                    ImGui::BeginDisabled(!canLaunchPreview);
                    if (ImGui::Button(goLbl, ImVec2(-FLT_MIN, 0.0f))) {
                        if (isAdjPreview && !unlocked) {
                            if (ctx.startLiftRide &&
                                ctx.startLiftRide(ctx.cbUser, s_previewFloor, cabin, true)) {
                                ctx.shell.close_window();
                                if (ctx.shell.playing() && !ctx.showConsole)
                                    sync_mouse_capture(ctx, true);
                            }
                        } else {
                            int hub = -1;
                            if (game::fast_travel_gate(ctx.fastTravel, ctx.registry,
                                                       ctx.currentFloor, s_previewFloor,
                                                       ecx, ecy, &hub) ==
                                game::FastTravelGate::Ok) {
                                ctx.fastTravel.unlock(ctx.currentFloor);
                                if (ctx.startLiftRide &&
                                    ctx.startLiftRide(ctx.cbUser, s_previewFloor, hub, true)) {
                                    ctx.shell.close_window();
                                    if (ctx.shell.playing() && !ctx.showConsole)
                                        sync_mouse_capture(ctx, true);
                                }
                            }
                        }
                    }
                    ImGui::EndDisabled();
                }
                ImGui::PopTextWrapPos();
            }
            ImGui::EndChild();
        }
    }
    ImGui::End();
    if (!elevOpen) {
        ctx.shell.close_window();
        if (ctx.shell.playing() && !ctx.showConsole)
            sync_mouse_capture(ctx, true);
    }
}

void draw_teller_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Teller) return;
    const auto* nrb = ctx.reg.valid(ctx.player)
                          ? ctx.reg.try_get<const game::NpcRef>(ctx.player)
                          : nullptr;
    bool tellerValid = ctx.reg.valid(ctx.tellerEntity) && nrb != nullptr &&
                       ctx.pool.valid(nrb->id) &&
                       ctx.reg.all_of<Transform>(ctx.tellerEntity);
    if (tellerValid) {
        const vec3 pp = ctx.reg.get<const Transform>(ctx.player).pos;
        const vec3 tp = ctx.reg.get<const Transform>(ctx.tellerEntity).pos;
        const float dx = wrap_delta_f(pp.x, tp.x, kWorldExtent);
        const float dy = wrap_delta_f(pp.y, tp.y, kWorldExtent);
        const float dz = wrap_delta_f(pp.z, tp.z, kWorldExtent);
        const float reach = game::body_reach(ctx.pool.height_mm(nrb->id)) + 1.0f;
        tellerValid = dx * dx + dy * dy + dz * dz <= reach * reach;
    }
    if (!tellerValid) {
        ctx.tellerEntity = entt::null;
        ctx.shell.close_window();
        sync_mouse_capture(ctx, ctx.shell.playing() && !ctx.showConsole);
        return;
    }
    game::Inventory& binv = ctx.pool.inventory(nrb->id);
    std::int32_t& account = ctx.pool.account(nrb->id);
    const std::int64_t cash = game::inventory_money(binv);
    const auto* ia = ctx.reg.try_get<const game::Interactable>(ctx.tellerEntity);
    const TellerUiRequest br = teller_ui_draw(
        account, cash,
        ia != nullptr ? game::interact_def(ia->row).prompt : "");
    if (br.depositAll || br.withdraw) ctx.pendingTeller = br;
    if (br.close) {
        ctx.tellerEntity = entt::null;
        ctx.shell.close_window();
        sync_mouse_capture(ctx, ctx.shell.playing() && !ctx.showConsole);
    }
}

Entity program_board_session(const GameUiDispatchCtx& ctx, std::uint8_t module) {
    if (!ctx.reg.valid(ctx.convState.session)) return entt::null;
    const game::Session* s =
        ctx.reg.try_get<const game::Session>(ctx.convState.session);
    if (s == nullptr || s->program >= game::kProgramCount) return entt::null;
    return game::kProgramModule[s->program] == module ? ctx.convState.session
                                                      : entt::null;
}

std::uint8_t program_board_seat(const GameUiDispatchCtx& ctx, Entity session) {
    const std::uint8_t seat = game::session_seat_of(ctx.reg, session, ctx.player);
    return seat < game::kProgramSeats ? seat : game::kNoSeat;
}

bool program_board_turn(const GameUiDispatchCtx& ctx, Entity session,
                        std::uint8_t seat) {
    return seat < game::kProgramSeats && game::session_live(ctx.reg, session) &&
           game::session_active_seat(ctx.reg, session) == seat;
}

bool begin_program_window(const char* title, float w, float h) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float winW = std::clamp(w, 240.0f, std::max(240.0f, vp->WorkSize.x - 16.0f));
    const float winH = std::clamp(h, 180.0f, std::max(180.0f, vp->WorkSize.y - 16.0f));
    ImGui::SetNextWindowPos(
        ImVec2(vp->WorkPos.x + vp->WorkSize.x - winW - 8.0f, vp->WorkPos.y + 8.0f),
        ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Always);
    return ImGui::Begin(title, nullptr,
                        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                            ImGuiWindowFlags_NoScrollWithMouse);
}

void draw_tape_bits(const char* label, std::int32_t mask, std::int32_t ref,
                    std::int32_t bits, float cell, bool isRef) {
    const ImU32 on = ImGui::GetColorU32(crt::kPhosphor);
    const ImU32 dim = crt::kPhosphorDimU32;
    const ImU32 off = ImGui::GetColorU32(crt::kMuted);
    const ImU32 bad = ImGui::GetColorU32(crt::kDanger);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushID(label);
    ImGui::TextUnformatted(label);
    const float gap = 2.0f;
    const float totalW = static_cast<float>(bits) * cell +
                         static_cast<float>(std::max(0, bits - 1)) * gap;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    for (std::int32_t b = bits - 1; b >= 0; --b) {
        const float x = origin.x + static_cast<float>(bits - 1 - b) * (cell + gap);
        const ImVec2 p0(x, origin.y);
        const ImVec2 p1(x + cell, origin.y + cell);
        const bool bit = ((mask >> b) & 1) != 0;
        const bool same = (((mask ^ ref) >> b) & 1) == 0;
        const ImU32 borderCol = isRef ? (bit ? dim : crt::kCellEdgeU32)
                                      : (same ? on : bad);
        const ImU32 glyphCol = isRef ? (bit ? on : off)
                                     : (same ? (bit ? on : dim) : bad);
        dl->AddRectFilled(p0, p1, crt::kCellBgU32);
        dl->AddRect(p0, p1, borderCol, 0.0f, 0, isRef ? 1.0f : (same ? 1.5f : 2.0f));
        const char* txt = bit ? "1" : "0";
        const ImVec2 ts = ImGui::CalcTextSize(txt);
        dl->AddText(ImVec2(p0.x + (cell - ts.x) * 0.5f, p0.y + (cell - ts.y) * 0.5f),
                    glyphCol, txt);
    }
    ImGui::Dummy(ImVec2(totalW, cell));
    ImGui::PopID();
}

Entity g_lastProgramConsequenceSession = entt::null;
char g_lastProgramConsequenceLine[192] = {};

void settle_program_board_consequence(GameUiDispatchCtx& ctx, Entity session,
                                      std::uint8_t seat) {
    if (!ctx.reg.valid(session) || game::session_live(ctx.reg, session)) return;
    vec3 origin{0.0f, 0.0f, 0.0f};
    if (ctx.reg.valid(ctx.convEntity)) {
        if (const auto* t = ctx.reg.try_get<const Transform>(ctx.convEntity))
            origin = t->pos;
    } else if (ctx.reg.valid(ctx.player)) {
        if (const auto* t = ctx.reg.try_get<const Transform>(ctx.player))
            origin = t->pos;
    }
    game::ProgramWorldCtx pctx;
    pctx.reg = &ctx.reg;
    pctx.pool = &ctx.pool;
    pctx.world = ctx.activeLayer != kInvalidLayer
                     ? &ctx.stack.layer(ctx.activeLayer)
                     : nullptr;
    pctx.network = ctx.nav.network_mut();
    pctx.doors = &ctx.doors;
    pctx.rooms = &ctx.floorRooms;
    pctx.bus = &ctx.bus;
    pctx.chron = &ctx.chron;
    pctx.noise = &ctx.noiseField;
    pctx.triggers = &ctx.triggers;
    pctx.state = &ctx.programWorld;
    pctx.dirtyCells = &ctx.doorDirty;
    pctx.actor = ctx.player;
    pctx.carrier = ctx.convEntity;
    pctx.pos = origin;
    pctx.layer = ctx.activeLayer;
    pctx.floor = static_cast<std::int16_t>(ctx.currentFloor);
    pctx.floorSeed = ctx.streamer.floor_seed_of(ctx.registry, ctx.currentFloor);
    pctx.simTick = ctx.simTick;
    const game::ProgramConsequenceReport rep =
        game::program_apply_session_consequence(pctx, session, seat);
    if (rep.applied || rep.alreadySolved) {
        g_lastProgramConsequenceSession = session;
        (void)game::program_format_report_ru(rep, g_lastProgramConsequenceLine,
                                             sizeof g_lastProgramConsequenceLine);
    }
}

void draw_program_verdict(GameUiDispatchCtx& ctx, Entity session,
                          std::uint8_t seat, std::int32_t paid) {
    if (game::session_live(ctx.reg, session)) return;
    settle_program_board_consequence(ctx, session, seat);
    const std::uint8_t winner = game::session_winner(ctx.reg, session);
    const game::SessionEndReason reason = game::session_end_reason(ctx.reg, session);
    if (winner == seat) {
        ImGui::TextColored(crt::kPhosphor, "ПОБЕДА: +%d ₽", paid);
    } else if (winner < game::kProgramSeats) {
        if (reason == game::SessionEndReason::Leave) {
            ImGui::TextColored(crt::kDanger, "СДАЧА: -%d ₽", paid);
        } else if (reason == game::SessionEndReason::Timeout) {
            ImGui::TextColored(crt::kDanger, "ВРЕМЯ ВЫШЛО: -%d ₽", paid);
        } else {
            ImGui::TextColored(crt::kDanger, "ПРОИГРЫШ: -%d ₽", paid);
        }
    } else if (reason == game::SessionEndReason::Normal) {
        ImGui::TextColored(crt::kAmber, "НИЧЬЯ · СТАВКА ПРИ СВОИХ");
    } else {
        ImGui::TextDisabled("СЕАНС ПРЕРВАН");
    }
    if (g_lastProgramConsequenceSession == session &&
        g_lastProgramConsequenceLine[0] != '\0') {
        ImGui::TextColored(winner == seat ? crt::kAmber : crt::kDanger, "%s",
                           g_lastProgramConsequenceLine);
    }
}

void draw_program_status_row(GameUiDispatchCtx& ctx, Entity session,
                             std::uint8_t seat, std::int32_t paid) {
    if (!game::session_live(ctx.reg, session)) {
        draw_program_verdict(ctx, session, seat, paid);
        return;
    }
    const bool myTurn = program_board_turn(ctx, session, seat);
    if (myTurn) {
        ImGui::TextColored(crt::kPhosphor, "ВАШ ХОД");
    } else {
        ImGui::TextColored(crt::kAmber, "ХОД СОПЕРНИКА");
    }
    const float btnW = 92.0f;
    const float avail = ImGui::GetContentRegionAvail().x;
    if (avail > btnW + 8.0f) {
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - btnW);
    } else {
        ImGui::SameLine();
    }
    if (ImGui::SmallButton("СДАТЬСЯ")) {
        game::session_leave(ctx.reg, ctx.pool, session, seat);
    }
}

void draw_dice_board(GameUiDispatchCtx& ctx) {
    const Entity session = program_board_session(ctx, 0u);
    if (session == entt::null) return;
    const std::uint8_t seat = program_board_seat(ctx, session);
    if (seat == game::kNoSeat) return;
    const game::Session* s = ctx.reg.try_get<const game::Session>(session);
    if (s == nullptr || s->program >= game::kProgramCount) return;
    const game::ProgramDiceRow& row = game::kProgramDiceRows[game::kProgramRow[s->program]];
    const game::DiceState* ds = ctx.reg.try_get<const game::DiceState>(session);
    const auto slotv = [&](game::DiceSlot sl) {
        return game::dice_slot(ctx.reg, session, seat, static_cast<std::uint8_t>(sl));
    };
    const std::int32_t stake = slotv(game::DiceSlot::Stake);
    const std::int32_t my = slotv(game::DiceSlot::My);
    const std::int32_t their = slotv(game::DiceSlot::Their);
    const std::int32_t dieA = slotv(game::DiceSlot::A);
    const std::int32_t dieB = slotv(game::DiceSlot::B);
    const std::int32_t paid = slotv(game::DiceSlot::Paid);
    const std::uint8_t other = seat == 0u ? 1u : 0u;
    const std::uint8_t myRolls = ds != nullptr ? ds->rolls[seat] : 0u;
    const bool myHeld = ds != nullptr && ds->held[seat] != 0u;
    const bool theirHeld = ds != nullptr && ds->held[other] != 0u;
    const bool myTurn = program_board_turn(ctx, session, seat);
    char title[96] = {};
    std::snprintf(title, sizeof title, "КОСТИ ДО %d · СТОЛ###dice_board", row.target);
    if (begin_program_window(title, 430.0f, 300.0f)) {
        ImGui::Text("ЦЕЛЬ: <= %d (%dd%d)   СТАВКА: %d ₽",
                    row.target, row.dice, row.faces, stake);
        draw_program_status_row(ctx, session, seat, paid);
        ImGui::Separator();
        if (ImGui::BeginTable("##dice_scores", 2, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            const std::int32_t margin = row.target - my;
            ImGui::TextColored(margin >= 0 ? crt::kPhosphor : crt::kDanger,
                               "ВЫ: %d / %d", my, row.target);
            if (margin >= 0) {
                ImGui::TextDisabled("До перебора: %d · Бросков: %u/%d",
                                    margin, static_cast<unsigned>(myRolls), row.guard);
            } else {
                ImGui::TextColored(crt::kDanger, "ПЕРЕБОР (+%d)", -margin);
            }
            ImGui::TableSetColumnIndex(1);
            ImGui::Text("СОПЕРНИК: %d", their);
            ImGui::TextDisabled(theirHeld ? "Статус: вскрылся" : "Статус: в игре");
            ImGui::EndTable();
        }
        ImGui::Spacing();
        if (dieA > 0 || dieB > 0) {
            ImGui::TextColored(crt::kAmber, "БРОСОК: [%d] + [%d] = %d",
                               dieA, dieB, dieA + dieB);
        } else {
            ImGui::TextDisabled("БРОСОК: ещё не бросали");
        }
        ImGui::Spacing();
        const bool canRoll = myTurn && !myHeld;
        const bool canHold = myTurn && !myHeld && myRolls > 0u;
        ImGui::BeginDisabled(!canRoll);
        if (ImGui::Button("БРОСИТЬ", ImVec2(140.0f, 44.0f)) ||
            (canRoll && !ImGui::IsAnyItemActive() &&
             (ImGui::IsKeyPressed(ImGuiKey_Space, false) ||
              ImGui::IsKeyPressed(ImGuiKey_R, false)))) {
            game::session_move(ctx.reg, ctx.pool, session, seat,
                               static_cast<std::uint8_t>(game::DiceMove::Roll));
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!canHold);
        if (ImGui::Button("ВСКРЫТЬ", ImVec2(140.0f, 44.0f)) ||
            (canHold && !ImGui::IsAnyItemActive() &&
             (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
              ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
              ImGui::IsKeyPressed(ImGuiKey_H, false)))) {
            game::session_move(ctx.reg, ctx.pool, session, seat,
                               static_cast<std::uint8_t>(game::DiceMove::Hold));
        }
        ImGui::EndDisabled();
        ImGui::Spacing();
        ImGui::TextDisabled("Space/R — бросить  Enter/H — вскрыть  Выше %d — проигрыш",
                            row.target);
    }
    ImGui::End();
}

void draw_tape_board(GameUiDispatchCtx& ctx) {
    const Entity session = program_board_session(ctx, 1u);
    if (session == entt::null) return;
    const std::uint8_t seat = program_board_seat(ctx, session);
    if (seat == game::kNoSeat) return;
    const auto slotv = [&](game::TapeDecryptSlot s) {
        return game::tape_decrypt_slot(ctx.reg, session, seat,
                                       static_cast<std::uint8_t>(s));
    };
    const std::int32_t bits = slotv(game::TapeDecryptSlot::TapeBits);
    const std::int32_t target = slotv(game::TapeDecryptSlot::TapeTarget);
    const std::int32_t cur = slotv(game::TapeDecryptSlot::TapeCurrent);
    const std::int32_t moves = slotv(game::TapeDecryptSlot::TapeMoves);
    const std::int32_t matched = slotv(game::TapeDecryptSlot::TapeMatched);
    const std::int32_t stake = slotv(game::TapeDecryptSlot::TapeWager);
    const std::int32_t paid = slotv(game::TapeDecryptSlot::TapePayout);
    const bool myTurn = program_board_turn(ctx, session, seat);
    if (begin_program_window("ЕС-1045 · ДЕШИФРАТОР ЛЕНТ###tape_board", 440.0f,
                             360.0f)) {
        const int nBits = bits > 0 ? bits : 1;
        const float availW = std::max(120.0f, ImGui::GetContentRegionAvail().x);
        const float cell = std::clamp(
            (availW - static_cast<float>(nBits - 1) * 2.0f) / static_cast<float>(nBits),
            20.0f, 40.0f);
        draw_tape_bits("ЭТАЛОН", target, target, bits, cell, true);
        draw_tape_bits("ЛЕНТА", cur, target, bits, cell, false);
        ImGui::Text("СОВПАЛО: %d/%d   ХОДЫ: %d   СТАВКА: %d ₽",
                    matched, nBits, moves, stake);
        draw_program_status_row(ctx, session, seat, paid);
        ImGui::Spacing();
        const bool matchedAll = (cur == target);
        const bool canShift = myTurn && moves > 0 && !matchedAll;
        const bool canCommit = myTurn && matchedAll;
        ImGui::BeginDisabled(!canShift);
        if (ImGui::Button("<<", ImVec2(72.0f, 46.0f)) ||
            (canShift && !ImGui::IsAnyItemActive() &&
             (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true) ||
              ImGui::IsKeyPressed(ImGuiKey_A, true))))
            game::session_move(ctx.reg, ctx.pool, session, seat,
                               static_cast<std::uint8_t>(game::TapeDecryptMove::ShiftL));
        ImGui::SameLine();
        if (ImGui::Button(">>", ImVec2(72.0f, 46.0f)) ||
            (canShift && !ImGui::IsAnyItemActive() &&
             (ImGui::IsKeyPressed(ImGuiKey_RightArrow, true) ||
              ImGui::IsKeyPressed(ImGuiKey_D, true))))
            game::session_move(ctx.reg, ctx.pool, session, seat,
                               static_cast<std::uint8_t>(game::TapeDecryptMove::ShiftR));
        ImGui::SameLine();
        if (ImGui::Button("ИНВ", ImVec2(72.0f, 46.0f)) ||
            (canShift && !ImGui::IsAnyItemActive() &&
             (ImGui::IsKeyPressed(ImGuiKey_W, false) ||
              ImGui::IsKeyPressed(ImGuiKey_I, false))))
            game::session_move(ctx.reg, ctx.pool, session, seat,
                               static_cast<std::uint8_t>(game::TapeDecryptMove::Invert));
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!canCommit);
        if (canCommit) {
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  ImGui::ColorConvertU32ToFloat4(crt::kPhosphorU32));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.02f, 0.04f, 0.02f, 1.0f));
        }
        if (ImGui::Button(canCommit ? "ВВОД · ОК" : "ВВОД", ImVec2(110.0f, 46.0f)) ||
            (canCommit && !ImGui::IsAnyItemActive() &&
             (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
              ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
              ImGui::IsKeyPressed(ImGuiKey_Space, false))))
            game::session_move(ctx.reg, ctx.pool, session, seat,
                               static_cast<std::uint8_t>(game::TapeDecryptMove::Commit));
        if (canCommit) ImGui::PopStyleColor(2);
        ImGui::EndDisabled();
        ImGui::TextDisabled("A/D — сдвиг  W — инверсия  ВВОД откроется при %d/%d",
                            nBits, nBits);
    }
    ImGui::End();
}

void draw_relay_board(GameUiDispatchCtx& ctx) {
    const Entity session = program_board_session(ctx, 2u);
    if (session == entt::null) return;
    const std::uint8_t seat = program_board_seat(ctx, session);
    if (seat == game::kNoSeat) return;
    const auto slotv = [&](game::RelayLogicSlot s) {
        return game::relay_logic_slot(ctx.reg, session, seat,
                                      static_cast<std::uint8_t>(s));
    };
    const std::int32_t side = slotv(game::RelayLogicSlot::RelaySide);
    const std::int32_t grid = slotv(game::RelayLogicSlot::RelayGrid);
    const std::int32_t goal = slotv(game::RelayLogicSlot::RelayGoal);
    const std::int32_t moves = slotv(game::RelayLogicSlot::RelayMoves);
    const std::int32_t closed = slotv(game::RelayLogicSlot::RelayClosed);
    const std::int32_t stake = slotv(game::RelayLogicSlot::RelayWager);
    const std::int32_t paid = slotv(game::RelayLogicSlot::RelayPayout);
    const bool myTurn = program_board_turn(ctx, session, seat);
    if (begin_program_window("ЩИТОК 6 кВ · РЕЛЕЙНЫЙ КОММУТАТОР###relay_board",
                             440.0f, 440.0f)) {
        static std::int32_t sel = 0;
        const std::int32_t safeSide = side > 0 ? side : 1;
        const std::int32_t n = safeSide * safeSide;
        if (sel >= n || sel < 0) sel = 0;
        ImGui::TextColored(crt::kPhosphor, "ЦЕЛЬ (%dx%d): %s", safeSide, safeSide,
                           goal == 0 ? "РАЗОМКНУТЬ ВСЕ ШИНЫ" : "ЗАМКНУТЬ ВСЕ ШИНЫ");
        ImGui::Text("ЗАМКНУТО: %d/%d   ХОДЫ: %d   СТАВКА: %d ₽",
                    closed, n, moves, stake);
        draw_program_status_row(ctx, session, seat, paid);
        ImGui::Spacing();
        const float cell = std::min(62.0f, ImGui::GetContentRegionAvail().x /
                                               static_cast<float>(safeSide) - 6.0f);
        const bool canToggle = myTurn && moves > 0;
        const std::uint16_t crossMask =
            game::relay_cross(static_cast<std::uint8_t>(sel),
                              static_cast<std::uint8_t>(safeSide));
        ImGui::BeginDisabled(!canToggle);
        for (std::int32_t i = 0; i < n; ++i) {
            const std::int32_t col = i % safeSide;
            if (col != 0) ImGui::SameLine();
            const bool on = ((grid >> i) & 1) != 0;
            ImGui::PushStyleColor(
                ImGuiCol_Button,
                on ? ImGui::ColorConvertU32ToFloat4(crt::kPhosphorU32)
                   : ImGui::ColorConvertU32ToFloat4(crt::kCellBgU32));
            ImGui::PushStyleColor(
                ImGuiCol_Text,
                on ? ImVec4(0.02f, 0.04f, 0.02f, 1.0f)
                   : ImGui::ColorConvertU32ToFloat4(ImGui::GetColorU32(crt::kMuted)));
            ImGui::PushID(i);
            if (ImGui::Button(on ? "\xE2\x96\x88" : "\xE2\x96\x91",
                              ImVec2(cell, cell)) &&
                canToggle) {
                sel = i;
                game::session_move(
                    ctx.reg, ctx.pool, session, seat,
                    static_cast<std::uint8_t>(game::relay_toggle_base + i));
            }
            if (ImGui::IsItemHovered()) sel = i;
            ImGui::PopID();
            ImGui::PopStyleColor(2);
            const bool inCross = ((crossMask >> i) & 1u) != 0u;
            if (sel == i) {
                ImGui::GetWindowDrawList()->AddRect(
                    ImVec2(ImGui::GetItemRectMin().x - 3.0f,
                           ImGui::GetItemRectMin().y - 3.0f),
                    ImVec2(ImGui::GetItemRectMax().x + 3.0f,
                           ImGui::GetItemRectMax().y + 3.0f),
                    crt::kAmberU32, 0.0f, 0, 2.5f);
            } else if (inCross && canToggle) {
                ImGui::GetWindowDrawList()->AddRect(
                    ImVec2(ImGui::GetItemRectMin().x - 1.5f,
                           ImGui::GetItemRectMin().y - 1.5f),
                    ImVec2(ImGui::GetItemRectMax().x + 1.5f,
                           ImGui::GetItemRectMax().y + 1.5f),
                    crt::kAmberU32, 0.0f, 0, 1.0f);
            }
        }
        ImGui::EndDisabled();
        if (side > 0 && !ImGui::IsAnyItemActive()) {
            std::int32_t col = sel % safeSide;
            std::int32_t row = sel / safeSide;
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true) ||
                ImGui::IsKeyPressed(ImGuiKey_A, true))
                col = (col + safeSide - 1) % safeSide;
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, true) ||
                ImGui::IsKeyPressed(ImGuiKey_D, true))
                col = (col + 1) % safeSide;
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true) ||
                ImGui::IsKeyPressed(ImGuiKey_W, true))
                row = (row + safeSide - 1) % safeSide;
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true) ||
                ImGui::IsKeyPressed(ImGuiKey_S, true))
                row = (row + 1) % safeSide;
            sel = row * safeSide + col;
            if ((ImGui::IsKeyPressed(ImGuiKey_Space, false) ||
                 ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                 ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) &&
                canToggle)
                game::session_move(
                    ctx.reg, ctx.pool, session, seat,
                    static_cast<std::uint8_t>(game::relay_toggle_base + sel));
        }
        ImGui::Spacing();
        ImGui::TextDisabled("Клик / WASD+Space — тумблер и 4 соседа (крест)");
    }
    ImGui::End();
}

void draw_tuner_board(GameUiDispatchCtx& ctx) {
    const Entity session = program_board_session(ctx, 3u);
    if (session == entt::null) return;
    const std::uint8_t seat = program_board_seat(ctx, session);
    if (seat == game::kNoSeat) return;
    const game::Session* s = ctx.reg.try_get<const game::Session>(session);
    if (s == nullptr || s->program >= game::kProgramCount) return;
    const game::ProgramSignalTunerRow& row =
        game::kProgramSignalTunerRows[game::kProgramRow[s->program]];
    const auto slotv = [&](game::SignalTunerSlot sl) {
        return game::signal_tuner_slot(ctx.reg, session, seat,
                                       static_cast<std::uint8_t>(sl));
    };
    const std::int32_t freq[3] = {slotv(game::SignalTunerSlot::TunerFreq0),
                                  slotv(game::SignalTunerSlot::TunerFreq1),
                                  slotv(game::SignalTunerSlot::TunerFreq2)};
    const std::int32_t snr = slotv(game::SignalTunerSlot::TunerSnr);
    const std::int32_t moves = slotv(game::SignalTunerSlot::TunerMoves);
    const std::int32_t range = slotv(game::SignalTunerSlot::TunerRange);
    const std::int32_t stake = slotv(game::SignalTunerSlot::TunerWager);
    const std::int32_t paid = slotv(game::SignalTunerSlot::TunerPayout);
    const std::int32_t lockPct = row.lock_pct;
    const std::int32_t coarseStep = std::max(1, range / 4);
    const std::int32_t maxFreq = range > 0 ? range - 1 : 0;
    const bool myTurn = program_board_turn(ctx, session, seat);
    const bool locked = snr >= lockPct;
    if (begin_program_window("КВ-ПЕЛЕНГАТОР · ОСЦИЛЛОГРАФ###tuner_board",
                             470.0f, 455.0f)) {
        ImGui::Text("ХОДЫ: %d   СТАВКА: %d ₽", moves, stake);
        draw_program_status_row(ctx, session, seat, paid);
        if (ImGui::BeginChild("##tuner_scope", ImVec2(0.0f, 140.0f), true)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 p0 = ImGui::GetWindowPos();
            const ImVec2 sz = ImGui::GetWindowSize();
            dl->AddRectFilled(p0, ImVec2(p0.x + sz.x, p0.y + sz.y),
                              crt::kCellBgU32);
            const float db = snr > 0 ? 20.0f * std::log10f(
                                            std::clamp(static_cast<float>(snr) / 100.0f,
                                                       0.001f, 1.0f))
                                     : -60.0f;
            const float dbLevel = std::clamp((db + 40.0f) / 40.0f, 0.0f, 1.0f);
            const float lockDb = 20.0f * std::log10f(
                                             std::clamp(static_cast<float>(lockPct) / 100.0f,
                                                        0.001f, 1.0f));
            const float lockLevel = std::clamp((lockDb + 40.0f) / 40.0f, 0.0f, 1.0f);
            const char* dbMarks[5] = {"0 дБ", "-10 дБ", "-20 дБ", "-30 дБ", "-40 дБ"};
            for (int i = 0; i < 5; ++i) {
                const float ly = p0.y + sz.y * static_cast<float>(i) / 4.0f;
                dl->AddLine(ImVec2(p0.x + 44.0f, ly), ImVec2(p0.x + sz.x, ly),
                            crt::kCellEdgeU32, 1.0f);
                dl->AddText(ImVec2(p0.x + 4.0f, ly - 8.0f), crt::kPhosphorDimU32,
                            dbMarks[i]);
            }
            const float lockY = p0.y + sz.y * (1.0f - lockLevel);
            dl->AddLine(ImVec2(p0.x + 44.0f, lockY), ImVec2(p0.x + sz.x, lockY),
                        crt::kPhosphorDimU32, 1.0f);
            const float levelY = p0.y + sz.y * (1.0f - dbLevel);
            dl->AddLine(ImVec2(p0.x + 44.0f, levelY), ImVec2(p0.x + sz.x, levelY),
                        locked ? crt::kPhosphorU32 : crt::kAmberU32, 2.0f);
            constexpr int kScopePts = 128;
            ImVec2 pts[kScopePts];
            const float amp = sz.y * 0.32f * (static_cast<float>(snr) / 100.0f);
            const float fsum = static_cast<float>(freq[0] + freq[1] + freq[2] + 1);
            for (int i = 0; i < kScopePts; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(kScopePts - 1);
                const float phase =
                    static_cast<float>(ctx.simTick) * 0.35f + t * fsum * 3.0f;
                pts[i] = ImVec2(p0.x + 44.0f + (sz.x - 48.0f) * t,
                                p0.y + sz.y * 0.5f - amp * std::sinf(phase));
            }
            dl->AddPolyline(pts, kScopePts, crt::kPhosphorU32, 0, 2.0f);
        }
        ImGui::EndChild();
        ImGui::TextColored(locked ? crt::kPhosphor : crt::kAmber,
                           "УРОВЕНЬ: %d %% (порог %d %%)   ШКАЛА: 0..%d",
                           snr, lockPct, maxFreq);
        const bool canTune = myTurn && moves > 0 && !locked;
        if (ImGui::BeginTable("##tuner_ch", 3, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            const float sp = ImGui::GetStyle().ItemSpacing.x;
            char coarseLbl[16];
            std::snprintf(coarseLbl, sizeof coarseLbl, "+%d", coarseStep);
            for (int ch = 0; ch < 3; ++ch) {
                ImGui::TableSetColumnIndex(ch);
                ImGui::PushID(ch);
                ImGui::Text("КАН-%d: %d/%d", ch + 1, freq[ch], maxFreq);
                const float colW = std::max(84.0f, ImGui::GetContentRegionAvail().x);
                const float bw = std::max(26.0f, std::floor((colW - sp * 2.0f) / 3.0f));
                ImGui::BeginDisabled(!canTune || freq[ch] <= 0);
                if (ImGui::Button("-", ImVec2(bw, 38.0f)))
                    game::session_move(
                        ctx.reg, ctx.pool, session, seat,
                        static_cast<std::uint8_t>(game::tuner_down_base + ch * 2u));
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled(!canTune || freq[ch] >= maxFreq);
                if (ImGui::Button("+", ImVec2(bw, 38.0f)))
                    game::session_move(
                        ctx.reg, ctx.pool, session, seat,
                        static_cast<std::uint8_t>(game::tuner_up_base + ch * 2u));
                ImGui::SameLine();
                if (ImGui::Button(coarseLbl, ImVec2(bw, 38.0f)))
                    game::session_move(
                        ctx.reg, ctx.pool, session, seat,
                        static_cast<std::uint8_t>(game::tuner_coarse_base + ch));
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::Spacing();
        const bool canCommit = myTurn && locked;
        ImGui::BeginDisabled(!canCommit);
        if (canCommit) {
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  ImGui::ColorConvertU32ToFloat4(crt::kPhosphorU32));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.02f, 0.04f, 0.02f, 1.0f));
        }
        const char* capTxt = canCommit ? "ЗАХВАТ · ГОТОВО" : "ЗАХВАТ";
        const float capW = std::max(
            130.0f, ImGui::CalcTextSize(capTxt).x + ImGui::GetStyle().FramePadding.x * 2.0f + 24.0f);
        if (ImGui::Button(capTxt, ImVec2(capW, 40.0f)) ||
            (canCommit && !ImGui::IsAnyItemActive() &&
             (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
              ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))))
            game::session_move(ctx.reg, ctx.pool, session, seat,
                               static_cast<std::uint8_t>(game::SignalTunerMove::Commit));
        if (canCommit) ImGui::PopStyleColor(2);
        ImGui::EndDisabled();
        ImGui::TextDisabled("Подними уровень до %d %% и жми ЗАХВАТ (Enter)  Грубо: +%d",
                            lockPct, coarseStep);
    }
    ImGui::End();
}

void draw_valve_gauge(const char* label, std::int32_t value, std::int32_t lo,
                      std::int32_t hi, float w, float h) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float lblW = ImGui::CalcTextSize(label).x;
    const float valW = ImGui::CalcTextSize("100").x + 6.0f;
    const float barX = p0.x + lblW + 6.0f;
    const float barW = std::max(18.0f, w - (barX - p0.x) - valW - 6.0f);
    const float barH = h;
    dl->AddText(ImVec2(p0.x, p0.y + (barH - ImGui::GetTextLineHeight()) * 0.5f),
                crt::kPhosphorDimU32, label);
    dl->AddRectFilled(ImVec2(barX, p0.y), ImVec2(barX + barW, p0.y + barH),
                      crt::kCellBgU32);
    const float loF = std::clamp(static_cast<float>(lo), 0.0f, 100.0f);
    const float hiF = std::clamp(static_cast<float>(hi), 0.0f, 100.0f);
    const float zy0 = p0.y + barH * (1.0f - hiF / 100.0f);
    const float zy1 = p0.y + barH * (1.0f - loF / 100.0f);
    for (float zx = barX; zx < barX + barW; zx += 6.0f) {
        dl->AddLine(ImVec2(zx, zy1), ImVec2(std::min(zx + 3.0f, barX + barW), zy0),
                    crt::kPhosphorDimU32, 2.0f);
    }
    for (int m = 0; m <= 100; m += 25) {
        const float my = p0.y + barH * (1.0f - static_cast<float>(m) / 100.0f);
        dl->AddLine(ImVec2(barX + barW, my), ImVec2(barX + barW + 4.0f, my),
                    crt::kCellEdgeU32, 1.0f);
    }
    const float vy = p0.y + barH * (1.0f - std::clamp(static_cast<float>(value), 0.0f,
                                                      100.0f) / 100.0f);
    const bool inNorm = value >= lo && value <= hi;
    dl->AddLine(ImVec2(barX, vy), ImVec2(barX + barW, vy),
                inNorm ? crt::kPhosphorU32 : crt::kDangerU32, 3.0f);
    char txt[16] = {};
    std::snprintf(txt, sizeof txt, "%d", value);
    dl->AddText(ImVec2(barX + barW + 6.0f, p0.y + (barH - ImGui::GetTextLineHeight()) * 0.5f),
                inNorm ? crt::kPhosphorU32 : crt::kDangerU32, txt);
    ImGui::Dummy(ImVec2(w, h));
}

void draw_valve_board(GameUiDispatchCtx& ctx) {
    const Entity session = program_board_session(ctx, 4u);
    if (session == entt::null) return;
    const std::uint8_t seat = program_board_seat(ctx, session);
    if (seat == game::kNoSeat) return;
    const game::Session* s = ctx.reg.try_get<const game::Session>(session);
    if (s == nullptr || s->program >= game::kProgramCount) return;
    const game::ProgramValveBalanceRow& row =
        game::kProgramValveBalanceRows[game::kProgramRow[s->program]];
    const auto slotv = [&](game::ValveBalanceSlot sl) {
        return game::valve_balance_slot(ctx.reg, session, seat,
                                        static_cast<std::uint8_t>(sl));
    };
    const std::int32_t lo = slotv(game::ValveBalanceSlot::ValveNormLo);
    const std::int32_t hi = slotv(game::ValveBalanceSlot::ValveNormHi);
    const std::int32_t moves = slotv(game::ValveBalanceSlot::ValveMoves);
    const std::int32_t stake = slotv(game::ValveBalanceSlot::ValveWager);
    const std::int32_t paid = slotv(game::ValveBalanceSlot::ValvePayout);
    const std::int32_t pumpStep = std::clamp(row.pump_step, 1, 50);
    const std::int32_t linkShare = std::clamp(row.link_share, 2, 16);
    std::int32_t bars[4] = {};
    int inNormCount = 0;
    for (std::uint8_t i = 0; i < 4; ++i) {
        bars[i] = slotv(static_cast<game::ValveBalanceSlot>(
            static_cast<std::uint8_t>(game::ValveBalanceSlot::ValveBar0) + i));
        if (bars[i] >= lo && bars[i] <= hi) ++inNormCount;
    }
    const bool myTurn = program_board_turn(ctx, session, seat);
    const bool canMove = myTurn && moves > 0;
    if (begin_program_window("КОНТУР ДАВЛЕНИЯ · БАЛАНСИР###valve_board",
                             500.0f, 455.0f)) {
        ImGui::Text("НОРМА: %d..%d (%d/4)   ХОДЫ: %d   СТАВКА: %d ₽",
                    lo, hi, inNormCount, moves, stake);
        draw_program_status_row(ctx, session, seat, paid);
        ImGui::Spacing();
        if (ImGui::BeginTable("##valve_cols", 4, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            for (std::uint8_t i = 0; i < 4; ++i) {
                ImGui::TableSetColumnIndex(static_cast<int>(i));
                char lbl[16] = {};
                std::snprintf(lbl, sizeof lbl, "М-%d", i + 1);
                draw_valve_gauge(lbl, bars[i], lo, hi,
                                 std::max(84.0f, ImGui::GetContentRegionAvail().x), 175.0f);
            }
            ImGui::TableNextRow();
            const float sp = ImGui::GetStyle().ItemSpacing.x;
            char plusLbl[16] = {};
            char minusLbl[16] = {};
            std::snprintf(plusLbl, sizeof plusLbl, "+%d", pumpStep);
            std::snprintf(minusLbl, sizeof minusLbl, "-%d", pumpStep);
            for (std::uint8_t i = 0; i < 4; ++i) {
                ImGui::TableSetColumnIndex(static_cast<int>(i));
                ImGui::PushID(static_cast<int>(i));
                const float colW = std::max(78.0f, ImGui::GetContentRegionAvail().x);
                const float bw = std::max(24.0f, std::floor((colW - sp * 2.0f) / 3.0f));
                const std::uint8_t next = static_cast<std::uint8_t>((i + 1u) & 3u);
                const std::int32_t diff = bars[i] - bars[next];
                const std::int32_t flow = diff / linkShare;
                ImGui::BeginDisabled(!canMove || bars[i] >= 100);
                if (ImGui::Button(plusLbl, ImVec2(bw, 36.0f)))
                    game::session_move(
                        ctx.reg, ctx.pool, session, seat,
                        static_cast<std::uint8_t>(game::valve_pump_base + i));
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled(!canMove || bars[i] <= 0);
                if (ImGui::Button(minusLbl, ImVec2(bw, 36.0f)))
                    game::session_move(
                        ctx.reg, ctx.pool, session, seat,
                        static_cast<std::uint8_t>(game::valve_drain_base + i));
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled(!canMove || flow == 0);
                if (ImGui::Button("=", ImVec2(bw, 36.0f)))
                    game::session_move(
                        ctx.reg, ctx.pool, session, seat,
                        static_cast<std::uint8_t>(game::valve_link_base + i));
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("Перепуск М-%d <-> М-%d (%+d)",
                                      static_cast<int>(i + 1u), static_cast<int>(next + 1u),
                                      -flow);
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::Spacing();
        ImGui::TextDisabled("+%d накачать  -%d сброс  = перепуск 1/%d к соседу (М4->М1)",
                            pumpStep, pumpStep, linkShare);
    }
    ImGui::End();
}

void draw_program_boards(GameUiDispatchCtx& ctx) {
    draw_dice_board(ctx);
    draw_tape_board(ctx);
    draw_relay_board(ctx);
    draw_tuner_board(ctx);
    draw_valve_board(ctx);
    if (ctx.reg.valid(ctx.convState.session) &&
        !game::session_live(ctx.reg, ctx.convState.session)) {
        const std::uint8_t seat = program_board_seat(ctx, ctx.convState.session);
        if (seat < game::kProgramSeats)
            settle_program_board_consequence(ctx, ctx.convState.session, seat);
    }
}

void draw_conversation_modal(GameUiDispatchCtx& ctx) {
    if (ctx.shell.window != UiWindow::Conversation) return;
    bool convValid = ctx.reg.valid(ctx.convEntity) &&
                     ctx.pool.valid(ctx.convNpc) &&
                     ctx.pool.alive(ctx.convNpc) && ctx.reg.valid(ctx.player);
    if (convValid) {
        const vec3 pp = ctx.reg.get<const Transform>(ctx.player).pos;
        const vec3 np = ctx.reg.get<const Transform>(ctx.convEntity).pos;
        const float dx = wrap_delta_f(pp.x, np.x, kWorldExtent);
        const float dy = wrap_delta_f(pp.y, np.y, kWorldExtent);
        const float dz = wrap_delta_f(pp.z, np.z, kWorldExtent);
        const auto* convNr = ctx.reg.try_get<const game::NpcRef>(ctx.player);
        const float reach =
            game::body_reach(convNr ? ctx.pool.height_mm(convNr->id) : 0) + 1.0f;
        convValid = dx * dx + dy * dy + dz * dz <= reach * reach;
    }
    if (!convValid) {
        ctx.shell.close_window();
        sync_mouse_capture(ctx, ctx.shell.playing() && !ctx.showConsole);
        return;
    }
    const game::ConvContext cctx = build_conv_ctx(ctx);
    game::ConvOption opts[game::kConvMaxOptions];
    const std::size_t nOpts =
        game::conv_options(cctx, ctx.convState, opts, game::kConvMaxOptions);
    char header[128] = {};
    npc_title(ctx.pool, ctx.convNpc, header, sizeof header);
    const ConvUiRequest cr = conversation_ui_draw(
        ctx.convUi, header,
        (ctx.convLine && ctx.convLine[0]) ? ctx.convLine : nullptr, opts, nOpts);
    draw_program_boards(ctx);
    if (cr.option >= 0) ctx.convAnswerWanted = cr.option;
    if (cr.wantClose) {
        ctx.shell.close_window();
        sync_mouse_capture(ctx, ctx.shell.playing() && !ctx.showConsole);
    }
}

void draw_screens(GameUiDispatchCtx& ctx) {
    if (ctx.shell.screen == AppScreen::Intro) {
        ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
        ImGui::Begin("##intro", nullptr,
                     ImGuiWindowFlags_NoDecoration |
                         ImGuiWindowFlags_NoBackground |
                         ImGuiWindowFlags_NoInputs);
        ImDrawList* idl = ImGui::GetWindowDrawList();
        idl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, crt::kBackdropU32);
        const bool assembled = ctx.introFx.step_draw(
            idl, io.DisplaySize.x, io.DisplaySize.y, io.DeltaTime);
        const float cx = io.DisplaySize.x * 0.5f;
        if (assembled) {
            const char* sub = "экспериментальные независимые игры";
            const ImVec2 ss = ImGui::CalcTextSize(sub);
            idl->AddText(ImVec2(cx - ss.x * 0.5f, io.DisplaySize.y * 0.68f),
                         crt::kPhosphorDimU32, sub);
            if (((ctx.introBlink++) / 45u) % 2u == 0u) {
                const char* hint = "[ нажмите любую клавишу ]";
                const ImVec2 hs = ImGui::CalcTextSize(hint);
                idl->AddText(
                    ImVec2(cx - hs.x * 0.5f, io.DisplaySize.y * 0.74f),
                    crt::kPhosphorHintU32, hint);
            }
        }
        ImGui::End();
    }

    static int pendingOverwriteSlot = 0;
    static int pendingDeleteSlot = 0;
    static bool pendingPauseLoad = false;
    if (ctx.shell.screen != AppScreen::Menu || ctx.shell.menuPage != 2)
        pendingOverwriteSlot = 0;
    if (ctx.shell.screen != AppScreen::Menu || ctx.shell.menuPage != 1)
        pendingDeleteSlot = 0;
    if (ctx.shell.screen != AppScreen::Pause || ctx.shell.menuPage != 0)
        pendingPauseLoad = false;

    if (ctx.shell.screen == AppScreen::Menu) {
        ImGuiIO& io = ImGui::GetIO();
        ImDrawList* mdl = ImGui::GetBackgroundDrawList();
        mdl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, crt::kBackdropU32);
        ctx.introFx.step_draw(mdl, io.DisplaySize.x, io.DisplaySize.y,
                              io.DeltaTime);
        const ImGuiStyle& st = ImGui::GetStyle();
        const float maxWinW = std::max(260.0f, io.DisplaySize.x - 16.0f);
        const float maxWinH = std::max(220.0f, io.DisplaySize.y - 16.0f);
        const float minBtnLabelW =
            ImGui::CalcTextSize("Продолжить (Слот 8)").x + st.FramePadding.x * 2.0f + 20.0f;
        const ImVec2 btn(
            std::min(maxWinW - st.WindowPadding.x * 2.0f,
                     std::max(240.0f, minBtnLabelW)),
            0.0f);
        const bool wantMenuHints =
            ctx.shell.menuPage == 0 && io.DisplaySize.y >= 640.0f &&
            io.DisplaySize.x >= 500.0f;
        float minWinW = std::min(maxWinW, btn.x + st.WindowPadding.x * 2.0f);
        float minWinH = 0.0f;
        if (ctx.shell.menuPage == 3) {
            minWinW = std::min(maxWinW, settings_min_content_width());
            minWinH = std::min(maxWinH, ImGui::GetFrameHeightWithSpacing() * 11.0f);
        } else if (ctx.shell.menuPage == 1 || ctx.shell.menuPage == 2) {
            minWinW = std::min(maxWinW, std::max(minWinW, 440.0f));
        } else {
            minWinH = std::min(maxWinH, ImGui::GetFrameHeightWithSpacing() * 7.5f + st.WindowPadding.y * 2.0f);
        }
        const float menuAnchorY = wantMenuHints
            ? std::clamp(io.DisplaySize.y * 0.34f,
                         16.0f + minWinH * 0.5f,
                         io.DisplaySize.y * 0.45f)
            : (io.DisplaySize.y * 0.5f);
        ImGui::SetNextWindowPos(
            ImVec2(io.DisplaySize.x * 0.5f, menuAnchorY),
            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(minWinW, minWinH),
            ImVec2(maxWinW, maxWinH));
        ImGui::Begin("##mainmenu", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoSavedSettings);
        if (ctx.shell.menuPage == 0) {
            if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
            ImGui::TextColored(crt::kPhosphor, "ЭВМ-86 · ДОПУСК");
            if (gpu::imgui_font_heading()) ImGui::PopFont();
            ImGui::TextColored(crt::kPhosphorDim, "ТЕРМИНАЛ ГИГАХРУЩА");
            ImGui::Separator();
            auto slot_playable = [](int s) {
                if (!slot_occupied(s)) return false;
                SlotMetaInfo sm{};
                return !(slot_read_meta(s, sm) && sm.valid && sm.runDead);
            };
            int continueSlot = slot_playable(ctx.saveSlot) ? ctx.saveSlot : 0;
            if (continueSlot == 0) {
                for (int s = 1; s <= kMaxSaveSlots; ++s) {
                    if (slot_playable(s)) {
                        continueSlot = s;
                        break;
                    }
                }
            }
            if (continueSlot > 0) {
                char contLabel[96];
                std::snprintf(contLabel, sizeof contLabel,
                              "Продолжить (Слот %d)", continueSlot);
                utf8_trim_incomplete(contLabel, std::strlen(contLabel));
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kPhosphor);
                if (ImGui::Button(contLabel, btn)) {
                    ctx.saveSlot = continueSlot;
                    ctx.loadWanted = true;
                }
                ImGui::PopStyleColor();
                char contMeta[160] = {};
                format_slot_meta(continueSlot, contMeta, sizeof contMeta);
                if (contMeta[0] != '\0') {
                    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + btn.x);
                    ImGui::TextDisabled("%s", contMeta + (contMeta[0] == ' ' ? 1 : 0));
                    ImGui::PopTextWrapPos();
                }
            }
            ImGui::PushStyleColor(ImGuiCol_Text, crt::kPhosphor);
            if (ImGui::Button("Новая игра", btn)) ctx.shell.menuPage = 2;
            ImGui::PopStyleColor();
            ImGui::PushStyleColor(ImGuiCol_Text, crt::kPhosphorDim);
            if (ImGui::Button("Загрузить", btn)) ctx.shell.menuPage = 1;
            if (ImGui::Button("Управление", btn)) {
                ctx.shell.menuPage = 3;
                ctx.shell.settingsTab = "controls";
            }
            if (ImGui::Button("Настройки", btn)) {
                ctx.shell.menuPage = 3;
                ctx.shell.settingsTab = nullptr;
            }
            ImGui::Spacing();
            if (ImGui::Button("Выход", btn)) ctx.running = false;
            ImGui::PopStyleColor();
        } else if (ctx.shell.menuPage == 1) {
            if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
            ImGui::TextColored(crt::kPhosphor, "ЗАГРУЗИТЬ");
            if (gpu::imgui_font_heading()) ImGui::PopFont();
            ImGui::Separator();
            if (pendingDeleteSlot > 0) {
                if (!ImGui::IsAnyItemActive() &&
                    (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                     ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))
                    pendingDeleteSlot = 0;
                static int sLastDelFocusSlot = 0;
                const bool focusDelCancel = (sLastDelFocusSlot != pendingDeleteSlot);
                sLastDelFocusSlot = pendingDeleteSlot;
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(320.0f, btn.x));
                ImGui::TextColored(
                    crt::kDanger,
                    "Удалить Слот %d навсегда? Это действие нельзя отменить.",
                    pendingDeleteSlot);
                char delMeta[160] = {};
                format_slot_meta(pendingDeleteSlot, delMeta, sizeof delMeta);
                if (delMeta[0] != '\0')
                    ImGui::TextDisabled("Слот %d%s", pendingDeleteSlot, delMeta);
                ImGui::PopTextWrapPos();
                ImGui::Spacing();
                if (focusDelCancel) ImGui::SetKeyboardFocusHere();
                if (ImGui::Button("Отмена [Esc]", btn)) {
                    pendingDeleteSlot = 0;
                    sLastDelFocusSlot = 0;
                }
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kDanger);
                if (ImGui::Button("Да, удалить слот", btn)) {
                    std::error_code ec;
                    std::filesystem::remove_all(
                        fs_path_from_utf8(app_paths().slot_dir(pendingDeleteSlot)), ec);
                    pendingDeleteSlot = 0;
                    sLastDelFocusSlot = 0;
                }
                ImGui::PopStyleColor();
            } else {
                if (!ImGui::IsAnyItemActive() &&
                    (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                     ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
                    ctx.shell.menuPage = 0;
                }
                bool any = false;
                const float delBtnW = std::max(
                    44.0f,
                    ImGui::CalcTextSize("×").x + st.FramePadding.x * 2.0f + 12.0f);
                const float slotBtnW = std::clamp(
                    maxWinW - st.WindowPadding.x * 2.0f - delBtnW - st.ItemSpacing.x,
                    220.0f, 520.0f);
                for (int s = 1; s <= kMaxSaveSlots; ++s) {
                    if (!slot_occupied(s)) continue;
                    any = true;
                    SlotMetaInfo sm{};
                    const bool deadRun = slot_read_meta(s, sm) && sm.valid && sm.runDead;
                    char meta[160] = {};
                    format_slot_meta(s, meta, sizeof meta);
                    char label[224];
                    std::snprintf(label, sizeof label, "Слот %d%s##load_%d", s, meta, s);
                    utf8_trim_incomplete(label, std::strlen(label));
                    ImGui::BeginDisabled(deadRun);
                    if (ImGui::Button(label, ImVec2(slotBtnW, 0.0f))) {
                        ctx.saveSlot = s;
                        ctx.loadWanted = true;
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    char delLbl[24];
                    std::snprintf(delLbl, sizeof delLbl, "×##del_%d", s);
                    ImGui::PushStyleColor(ImGuiCol_Text, crt::kDanger);
                    if (ImGui::Button(delLbl, ImVec2(delBtnW, 0.0f))) {
                        pendingDeleteSlot = s;
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                        ImGui::SetTooltip("Удалить Слот %d", s);
                    }
                    ImGui::PopStyleColor();
                }
                if (!any) ImGui::TextUnformatted("(сохранений пока нет)");
                if (ctx.saveLine && ctx.saveLine[0]) {
                    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + slotBtnW);
                    ImGui::TextColored(crt::kDanger, "%s", ctx.saveLine);
                    ImGui::PopTextWrapPos();
                }
                ImGui::Spacing();
                if (ImGui::Button("Назад [Esc]", btn)) ctx.shell.menuPage = 0;
            }
        } else if (ctx.shell.menuPage == 2) {
            if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
            ImGui::TextColored(crt::kPhosphor, "НОВАЯ ВАХТА · СЛОТ");
            if (gpu::imgui_font_heading()) ImGui::PopFont();
            ImGui::Separator();
            {
                const bool wm = ui_runtime_config().watchMode;
                ImGui::TextColored(crt::kPhosphorDim, "РЕЖИМ ЗАПИСИ:");
                ImGui::SameLine();
                if (wm) ImGui::PushStyleColor(ImGuiCol_Button, crt::kFrameActive);
                if (ImGui::Button(wm ? "[ ВАХТА ]" : "  ВАХТА  ")) {
                    if (!wm) {
                        ui_runtime_config_mut().watchMode = true;
                        (void)ui_cfg_save(app_paths().ui_config_file().c_str(),
                                          ui_runtime_config());
                    }
                }
                if (wm) ImGui::PopStyleColor();
                ImGui::SameLine();
                if (!wm) ImGui::PushStyleColor(ImGuiCol_Button, crt::kFrameActive);
                if (ImGui::Button(!wm ? "[ СВОБОДНАЯ ]" : "  СВОБОДНАЯ  ")) {
                    if (wm) {
                        ui_runtime_config_mut().watchMode = false;
                        (void)ui_cfg_save(app_paths().ui_config_file().c_str(),
                                          ui_runtime_config());
                    }
                }
                if (!wm) ImGui::PopStyleColor();
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(520.0f, maxWinW - 32.0f));
                if (wm)
                    ImGui::TextDisabled(
                        "Запись работает за гермодверью, в лифте и в опорных блоках (Хрущи, Рынок, Метро).");
                else
                    ImGui::TextDisabled(
                        "Свободная запись: F5 срабатывает в любом месте этажа.");
                ImGui::PopTextWrapPos();
                ImGui::Spacing();

                const int dm = std::clamp(ui_runtime_config().deathMode, 0, 2);
                ImGui::TextColored(crt::kPhosphorDim, "ПОСЛЕ СМЕРТИ:");
                if (ImGui::Button(dm == 1 ? "[ ПЕРЕСЕЛЕНИЕ ]" : "  ПЕРЕСЕЛЕНИЕ  ")) {
                    if (dm != 1) {
                        ui_runtime_config_mut().deathMode = 1;
                        (void)ui_cfg_save(app_paths().ui_config_file().c_str(),
                                          ui_runtime_config());
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button(dm == 0 ? "[ ОТКАТ ]" : "  ОТКАТ  ")) {
                    if (dm != 0) {
                        ui_runtime_config_mut().deathMode = 0;
                        (void)ui_cfg_save(app_paths().ui_config_file().c_str(),
                                          ui_runtime_config());
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button(dm == 2 ? "[ ОДНА ЖИЗНЬ ]" : "  ОДНА ЖИЗНЬ  ")) {
                    if (dm != 2) {
                        ui_runtime_config_mut().deathMode = 2;
                        (void)ui_cfg_save(app_paths().ui_config_file().c_str(),
                                          ui_runtime_config());
                    }
                }
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 380.0f);
                if (dm == 1)
                    ImGui::TextDisabled(
                        "Переселение: после гибели продолжаете за живого соседа. Старое тело и вещи остаются в мире.");
                else if (dm == 2)
                    ImGui::TextDisabled(
                        "Одна жизнь: без быстрого отката; гибель закрывает забег навсегда.");
                else
                    ImGui::TextDisabled(
                        "Откат: после гибели можно загрузить последнее сохранение.");
                ImGui::PopTextWrapPos();
                ImGui::Spacing();
            }
            if (pendingOverwriteSlot > 0) {
                if (!ImGui::IsAnyItemActive() &&
                    (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                     ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))
                    pendingOverwriteSlot = 0;
                static int sLastOvFocusSlot = 0;
                const bool focusOvCancel = (sLastOvFocusSlot != pendingOverwriteSlot);
                sLastOvFocusSlot = pendingOverwriteSlot;
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(320.0f, btn.x));
                ImGui::TextColored(
                    crt::kAmber,
                    "Слот %d уже занят. Перезаписать сохранение и начать заново?",
                    pendingOverwriteSlot);
                char ovMeta[160] = {};
                format_slot_meta(pendingOverwriteSlot, ovMeta, sizeof ovMeta);
                if (ovMeta[0] != '\0')
                    ImGui::TextDisabled("Слот %d%s", pendingOverwriteSlot, ovMeta);
                ImGui::PopTextWrapPos();
                ImGui::Spacing();
                if (focusOvCancel) ImGui::SetKeyboardFocusHere();
                if (ImGui::Button("Отмена [Esc]", btn)) {
                    pendingOverwriteSlot = 0;
                    sLastOvFocusSlot = 0;
                }
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kDanger);
                if (ImGui::Button("Да, перезаписать", btn)) {
                    ctx.saveSlot = pendingOverwriteSlot;
                    ctx.newRunWanted = true;
                    ctx.newRunWipeSlot = true;
                    ctx.newRunEnterPlaying = true;
                    ctx.newRunRetargetIntro = false;
                    pendingOverwriteSlot = 0;
                    sLastOvFocusSlot = 0;
                }
                ImGui::PopStyleColor();
            } else {
                if (!ImGui::IsAnyItemActive() &&
                    (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                     ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
                    ctx.shell.menuPage = 0;
                }
                const float newBtnW = std::clamp(
                    maxWinW - st.WindowPadding.x * 2.0f, 260.0f, 520.0f);
                for (int s = 1; s <= kMaxSaveSlots; ++s) {
                    char meta[160] = {};
                    const bool occ = slot_occupied(s);
                    if (occ) format_slot_meta(s, meta, sizeof meta);
                    char label[224];
                    std::snprintf(label, sizeof label, "Слот %d%s##new_%d", s,
                                  occ ? meta : " (свободен)", s);
                    utf8_trim_incomplete(label, std::strlen(label));
                    if (ImGui::Button(label, ImVec2(newBtnW, 0.0f))) {
                        if (occ) {
                            pendingOverwriteSlot = s;
                        } else {
                            ctx.saveSlot = s;
                            ctx.newRunWanted = true;
                            ctx.newRunWipeSlot = true;
                            ctx.newRunEnterPlaying = true;
                            ctx.newRunRetargetIntro = false;
                        }
                    }
                }
                ImGui::Spacing();
                if (ImGui::Button("Назад [Esc]", btn)) ctx.shell.menuPage = 0;
            }
        } else {
            if (ctx.rebindCapture < 0 && !ImGui::IsAnyItemActive() &&
                (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                 ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
                ctx.shell.menuPage = 0;
                ctx.shell.settingsTab = nullptr;
                ctx.rebindCapture = -1;
            }
            if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
            ImGui::TextColored(crt::kPhosphor, "ЭВМ-86 · НАСТРОЙКИ");
            if (gpu::imgui_font_heading()) ImGui::PopFont();
            ImGui::Separator();
            if (ctx.drawSettingsPage) ctx.drawSettingsPage(ctx.cbUser);
            ImGui::Spacing();
            if (ImGui::Button("Назад", btn)) {
                ctx.shell.menuPage = 0;
                ctx.shell.settingsTab = nullptr;
                ctx.rebindCapture = -1;
            }
        }
        const float mainMenuBottomY = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y;
        ImGui::End();

        const float availHintH = (io.DisplaySize.y - 16.0f) - (mainMenuBottomY + 14.0f);
        if (wantMenuHints && availHintH >= 150.0f) {
            const float hintW = std::min(700.0f, std::max(380.0f, io.DisplaySize.x - 32.0f));
            ImGui::SetNextWindowPos(
                ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y - 16.0f),
                ImGuiCond_Always, ImVec2(0.5f, 1.0f));
            ImGui::SetNextWindowSizeConstraints(
                ImVec2(hintW, 0.0f), ImVec2(hintW, availHintH));
            ImGui::Begin("##menu_hints", nullptr,
                         ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoTitleBar |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoInputs);
            ImGui::TextColored(crt::kPhosphor,
                               "ПАМЯТКА ЖИЛЬЦА · ПЕРВЫЕ ШАГИ");
            ImGui::Separator();
            char moveBuf[64], lookBuf[48], actBuf[48], invBuf[48], saveBuf[48];
            std::snprintf(moveBuf, sizeof moveBuf, "[%s/%s/%s/%s] + [%s]",
                          bind_key_name(ctx.binds, "move_fwd"),
                          bind_key_name(ctx.binds, "move_left"),
                          bind_key_name(ctx.binds, "move_back"),
                          bind_key_name(ctx.binds, "move_right"),
                          bind_key_name(ctx.binds, "jump"));
            std::snprintf(lookBuf, sizeof lookBuf, "Мышь / [%s]",
                          bind_key_name(ctx.binds, "mouselook"));
            std::snprintf(actBuf, sizeof actBuf, "[%s]",
                          bind_key_name(ctx.binds, "interact"));
            std::snprintf(invBuf, sizeof invBuf, "[%s] / [%s] / [%s]",
                          bind_key_name(ctx.binds, "inventory"),
                          bind_key_name(ctx.binds, "journal"),
                          bind_key_name(ctx.binds, "relief"));
            std::snprintf(saveBuf, sizeof saveBuf, "[%s] / [%s] / [%s]",
                          bind_key_name(ctx.binds, "save"),
                          bind_key_name(ctx.binds, "load"),
                          bind_key_name(ctx.binds, "menu"));
            const float maxKeyW = std::max({
                ImGui::CalcTextSize(moveBuf).x,
                ImGui::CalcTextSize(lookBuf).x,
                ImGui::CalcTextSize(actBuf).x,
                ImGui::CalcTextSize(invBuf).x,
                ImGui::CalcTextSize(saveBuf).x,
                ImGui::CalcTextSize("Самосбор").x,
            });
            const float keyColW = std::clamp(maxKeyW + 18.0f, 120.0f, hintW * 0.38f);
            if (ImGui::BeginTable("##hint_rows", 2,
                                  ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("##k", ImGuiTableColumnFlags_WidthFixed, keyColW);
                ImGui::TableSetupColumn("##d", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                auto hint_row = [](const char* keys, const char* desc) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextColored(crt::kAmber, "%s", keys);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextWrapped("%s", desc);
                };
                hint_row(moveBuf, "Движение и прыжок");
                hint_row(lookBuf, "Обзор и свободный курсор");
                hint_row(actBuf,
                         "Действие: двери, ящики, жильцы, станки, терминал Хрущнета, лифт");
                hint_row("Хрущнет",
                         "Блокнет и доски стояка — на терминалах; программы ЭВМ — в разговоре с жильцом");
                hint_row(invBuf, "Рюкзак (клик — надеть) / книжка и навыки / нужда");
                hint_row("Самосбор",
                         "При сирене укройтесь в кабине лифта (закройте створку) или в гермоотсеке");
                hint_row(saveBuf, "Быстрая запись / загрузка / пауза");
                ImGui::EndTable();
            }
            ImGui::End();
        }
    }

    if (ctx.shell.screen == AppScreen::Pause) {
        ImGuiIO& io = ImGui::GetIO();
        const ImGuiStyle& st = ImGui::GetStyle();
        const float maxWinW = std::max(260.0f, io.DisplaySize.x - 16.0f);
        const float maxWinH = std::max(220.0f, io.DisplaySize.y - 16.0f);
        const float minBtnLabelW =
            ImGui::CalcTextSize("В главное меню").x + st.FramePadding.x * 2.0f + 24.0f;
        const ImVec2 btn(
            std::min(maxWinW - st.WindowPadding.x * 2.0f,
                     std::max(220.0f, minBtnLabelW)),
            0.0f);
        float minWinW = std::min(maxWinW, btn.x + st.WindowPadding.x * 2.0f);
        float minWinH = 0.0f;
        if (ctx.shell.menuPage != 0) {
            minWinW = std::min(maxWinW, settings_min_content_width());
            minWinH = std::min(maxWinH, ImGui::GetFrameHeightWithSpacing() * 11.0f);
        } else if (!pendingPauseLoad) {
            minWinH = std::min(maxWinH,
                               ImGui::GetFrameHeightWithSpacing() * 9.5f + st.WindowPadding.y * 2.0f);
        }
        ImGui::SetNextWindowPos(
            ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(minWinW, minWinH),
            ImVec2(maxWinW, maxWinH));
        ImGui::Begin("Menu", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoSavedSettings);
        if (ctx.shell.menuPage == 0) {
            if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
            ImGui::TextColored(crt::kPhosphor, "ЭВМ-86 · ПАУЗА");
            if (gpu::imgui_font_heading()) ImGui::PopFont();
            ImGui::TextColored(crt::kPhosphorDim, "ЭТАЖ %d: %s",
                               ctx.currentFloor, floor_title_for_no(ctx.currentFloor));
            ImGui::Separator();
            if (ctx.refreshConsoleCtx) ctx.refreshConsoleCtx(ctx.cbUser);
            if (pendingPauseLoad) {
                if (!ImGui::IsAnyItemActive() &&
                    (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                     ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)))
                    pendingPauseLoad = false;
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(280.0f, btn.x));
                ImGui::TextColored(
                    crt::kAmber,
                    "Загрузить последнее сохранение (Слот %d)? Несохранённый прогресс пропадёт.",
                    ctx.saveSlot);
                char pauseMeta[160] = {};
                format_slot_meta(ctx.saveSlot, pauseMeta, sizeof pauseMeta);
                if (pauseMeta[0] != '\0')
                    ImGui::TextDisabled("Слот %d%s", ctx.saveSlot, pauseMeta);
                ImGui::PopTextWrapPos();
                ImGui::Spacing();
                if (ImGui::Button("Отмена [Esc]", btn)) pendingPauseLoad = false;
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kAmber);
                if (ImGui::Button("Да, загрузить", btn)) {
                    pendingPauseLoad = false;
                    exec_console_cmd(ctx, "load");
                }
                ImGui::PopStyleColor();
            } else {
                const bool hasCurSlot = slot_occupied(ctx.saveSlot);
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kPhosphor);
                if (ImGui::Button("Продолжить", btn))
                    exec_console_cmd(ctx, "menu");
                ImGui::PopStyleColor();
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kPhosphorDim);
                if (ImGui::Button("Сохранить", btn))
                    exec_console_cmd(ctx, "save");
                const bool ironMan =
                    game::death_mode(ctx.ledger) == game::DeathMode::IronMan;
                ImGui::BeginDisabled(ironMan || !hasCurSlot);
                if (ImGui::Button(ironMan ? "Загрузить (Одна жизнь)"
                                          : (hasCurSlot ? "Загрузить" : "Загрузить (нет записи)"),
                                  btn))
                    pendingPauseLoad = true;
                ImGui::EndDisabled();
                if (ImGui::Button("Управление", btn)) {
                    ctx.shell.menuPage = 3;
                    ctx.shell.settingsTab = "controls";
                }
                if (ImGui::Button("Настройки", btn)) {
                    ctx.shell.menuPage = 3;
                    ctx.shell.settingsTab = nullptr;
                }
                ImGui::Spacing();
                if (ImGui::Button("В главное меню", btn))
                    ctx.pauseMenuReturnWanted = true;
                if (ImGui::Button("Выйти", btn)) exec_console_cmd(ctx, "quit");
                ImGui::PopStyleColor();
                if (ctx.saveLine && ctx.saveLine[0]) {
                    ImGui::Spacing();
                    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + btn.x);
                    ImGui::TextColored(crt::kAmber, "%s", ctx.saveLine);
                    ImGui::PopTextWrapPos();
                }
            }
        } else {
            if (ctx.rebindCapture < 0 && !ImGui::IsAnyItemActive() &&
                (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                 ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
                ctx.shell.menuPage = 0;
                ctx.shell.settingsTab = nullptr;
                ctx.rebindCapture = -1;
            }
            if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
            ImGui::TextColored(crt::kPhosphor, "ЭВМ-86 · НАСТРОЙКИ");
            if (gpu::imgui_font_heading()) ImGui::PopFont();
            ImGui::Separator();
            if (ctx.drawSettingsPage) ctx.drawSettingsPage(ctx.cbUser);
            ImGui::Spacing();
            if (ImGui::Button("Назад", btn)) {
                ctx.shell.menuPage = 0;
                ctx.shell.settingsTab = nullptr;
                ctx.rebindCapture = -1;
            }
        }
        ImGui::End();
    }

    if (ctx.shell.screen == AppScreen::RunOver) {
        const bool reloadMode =
            ctx.shell.death.mode == game::DeathMode::Reload &&
            !ctx.shell.death.runDead;
        ctx.shell.death.hasSavedRun = reloadMode && slot_occupied(ctx.saveSlot);
        if (ctx.shell.death.hasSavedRun) {
            SlotMetaInfo sm{};
            if (slot_read_meta(ctx.saveSlot, sm) && sm.valid) {
                if (sm.runDead) {
                    ctx.shell.death.hasSavedRun = false;
                    ctx.shell.death.savedRunHint[0] = '\0';
                } else {
                    std::snprintf(
                        ctx.shell.death.savedRunHint,
                        sizeof ctx.shell.death.savedRunHint,
                        "Эт.%d · %d/%d ЗДР · %d ₽ · запись: %s",
                        sm.floor, sm.hp, sm.maxHp,
                        static_cast<int>(sm.accountRub),
                        save_reason_label_ru(sm.reason));
                }
            } else {
                ctx.shell.death.savedRunHint[0] = '\0';
            }
        } else {
            ctx.shell.death.savedRunHint[0] = '\0';
        }
        const DeathScreenAction da =
            draw_death_screen_ui(ctx.shell, ctx.saveLine);
        if (da == DeathScreenAction::Reincarnate) {
            ctx.reincarnateWanted = true;
        } else if (da == DeathScreenAction::ContinueFromSave) {
            ctx.loadWanted = true;
        } else if (da == DeathScreenAction::NewRun) {
            ctx.newRunWanted = true;
            ctx.newRunWipeSlot = true;
            ctx.newRunEnterPlaying = true;
            ctx.newRunRetargetIntro = false;
        } else if (da == DeathScreenAction::MainMenu) {
            ctx.newRunWanted = true;
            ctx.newRunWipeSlot = false;
            ctx.newRunEnterPlaying = false;
            ctx.newRunRetargetIntro = true;
        }
    }
}

}

void draw_loading_frame(gpu::VulkanRenderer& renderer, gpu::ImGuiLayer& hud,
                        SDL_Window* window, bool autoStand,
                        const char* statusText, float progress) {
    if (autoStand) return;
    SDL_PumpEvents();
    if (!renderer.begin_frame(window, 0.0f, 0.0f, 0.0f)) return;
    VkCommandBuffer lcmd = renderer.current_cmd();
    for (std::uint32_t p = 0; p < gpu::kGpuPassCount; ++p) {
        const auto gp = static_cast<gpu::GpuPass>(p);
        if (gp == gpu::GpuPass::Hud) continue;
        renderer.timer.pass_begin(lcmd, gp);
        renderer.timer.pass_end(lcmd, gp);
    }
    renderer.begin_post_pass();
    hud.begin_frame();
    {
        const ImGuiIO& io = ImGui::GetIO();
        ImDrawList* bdl = ImGui::GetBackgroundDrawList();
        bdl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, crt::kBackdropU32);
        const float maxLoadW = std::max(260.0f, io.DisplaySize.x - 32.0f);
        const float barW = std::min(380.0f, maxLoadW - 24.0f);
        ImGui::SetNextWindowPos(
            ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f),
                                            ImVec2(maxLoadW, std::max(180.0f, io.DisplaySize.y - 32.0f)));
        ImGui::Begin("##loading", nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoTitleBar |
                         ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoInputs);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + barW);
        if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
        ImGui::TextColored(crt::kPhosphor,
                           "ГИГАХРУЩ 2 · ПОГРУЖЕНИЕ В СЕКТОР");
        if (gpu::imgui_font_heading()) ImGui::PopFont();
        ImGui::Separator();
        const char* shownStatus =
            (statusText && std::strstr(statusText, "СБРОС СЕКТОРА") != nullptr)
                ? "ПОГРУЖЕНИЕ В СЕКТОР · ЭТАЖ 6: ХРУЩИ"
                : (statusText ? statusText : "ЗАГРУЗКА...");
        ImGui::TextColored(crt::kAmber, "%s", shownStatus);
        ImGui::Spacing();
        const float p =
            progress < 0.0f ? 0.0f : (progress > 1.0f ? 1.0f : progress);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, crt::kPhosphor);
        ImGui::ProgressBar(p, ImVec2(barW, 14.0f), "");
        ImGui::PopStyleColor();
        ImGui::Spacing();
        ImGui::TextColored(
            crt::kPhosphorDim,
            "Совет: услышав сирену Самосбора, закройтесь в кабине лифта или гермоотсеке.");
        ImGui::PopTextWrapPos();
        ImGui::End();
    }
    renderer.timer.pass_begin(lcmd, gpu::GpuPass::Hud);
    hud.render(lcmd);
    renderer.timer.pass_end(lcmd, gpu::GpuPass::Hud);
    renderer.end_frame(window);
}

void draw_game_ui_dispatch(GameUiDispatchCtx& ctx) {
    if (ctx.shell.screen == AppScreen::Playing) draw_playing_hud(ctx);
    if (ctx.showHud && (ctx.shell.screen == AppScreen::Playing ||
                        ctx.shell.screen == AppScreen::Pause)) {
        const DebugOverlayCtx dbg{
            .reg = ctx.reg,
            .pool = ctx.pool,
            .stack = ctx.stack,
            .player = ctx.player,
            .activeLayer = ctx.activeLayer,
            .currentFloor = ctx.currentFloor,
            .currentSpec = ctx.currentSpec,
            .simTick = ctx.simTick,
            .frameDt = ctx.frameDt,
            .fbw = ctx.fbw,
            .fbh = ctx.fbh,
            .cubeMs = ctx.cubeMs,
            .bodyMs = ctx.bodyMs,
            .buildKind = ctx.buildKind,
            .account = camera_account(ctx.reg, ctx.pool, ctx.player),
            .renderer = ctx.renderer,
            .voxelMirror = ctx.voxelMirror,
            .propPass = ctx.propPass,
            .cullPass = ctx.cullPass,
            .verletPass = ctx.verletPass,
            .dripEmitters = ctx.dripEmitters,
            .streamer = ctx.streamer,
            .registry = ctx.registry,
            .nav = ctx.nav,
            .floorRooms = ctx.floorRooms,
            .samosbor = ctx.samosbor,
            .samosborCycles = ctx.samosborCycles,
            .samosborDamage = ctx.samosborDamage,
            .needs = ctx.needs,
            .needsHpLost = ctx.needsHpLost,
            .meleeHits = ctx.meleeHits,
            .deaths = ctx.deaths,
            .kills = ctx.kills,
            .heardMobs = ctx.heardMobs,
            .ledger = ctx.ledger,
            .containerTake = ctx.containerTake,
            .crafting = ctx.crafting,
            .crafted = ctx.crafted,
            .scrapped = ctx.scrapped,
            .recipesLearned = ctx.recipesLearned,
            .macroSim = ctx.macroSim,
            .macroStats = ctx.macroStats,
            .relTick = ctx.relTick,
            .chron = ctx.chron,
            .aiTick = ctx.aiTick,
            .placeTick = ctx.placeTick,
            .noiseField = ctx.noiseField,
            .speechLine = ctx.speechLine,
            .speechSit = ctx.speechSit,
            .saveLine = ctx.saveLine,
            .saveLineAt = ctx.saveLineAt,
            .elevDiagLine = ctx.elevDiagLine,
            .elevDiagAt = ctx.elevDiagAt,
        };
        draw_debug_overlay(dbg);
    }

    if (ctx.showConsole) {
        const bool wasOpen = ctx.showConsole;
        if (ctx.refreshConsoleCtx) ctx.refreshConsoleCtx(ctx.cbUser);
        draw_console_ui(&ctx.showConsole, &ctx.consoleFocus, ctx.consoleInput,
                        ctx.consoleInputCap, ctx.console, ctx.consoleCtx,
                        ctx.consoleLog, ctx.consoleHistory, ctx.consoleHistPos);
        if (wasOpen && !ctx.showConsole && ctx.shell.playing() &&
            ctx.shell.window == UiWindow::None && !ctx.showBloknet)
            sync_mouse_capture(ctx, true);
    }

    if (ctx.bloknetToggle) {
        ctx.bloknetToggle = false;
        ctx.showBloknet = !ctx.showBloknet;
        if (ctx.showBloknet) {
            ctx.showConsole = false;
            sync_mouse_capture(ctx, false);
        } else if (ctx.shell.playing() && ctx.shell.window == UiWindow::None) {
            sync_mouse_capture(ctx, true);
        }
    }
    if (ctx.showBloknet) {
        const bool wasOpen = ctx.showBloknet;
        const BloknetLiveSnap bsnap = make_bloknet_snap(ctx);
        draw_bloknet_ui(&ctx.showBloknet, ctx.bloknetUi, bsnap);
        if (wasOpen && !ctx.showBloknet && ctx.shell.playing() &&
            ctx.shell.window == UiWindow::None && !ctx.showConsole)
            sync_mouse_capture(ctx, true);
    }

    draw_inventory_modal(ctx);

    if (ctx.consoleCtx.dealVerb != game::DealVerb::None) {
        ctx.consoleCtx.dealVerb = game::DealVerb::None;
        std::fprintf(stderr,
                     "[торг] t=%llu deal: окно сделки не открыто — заявка снята\n",
                     static_cast<unsigned long long>(ctx.simTick));
    }
    if (ctx.consoleCtx.requestFloor != game::ConsoleContext::kNoRequest) {
        ctx.pendingTeleport = ctx.consoleCtx.requestFloor;
        ctx.pendingLandHub = ctx.consoleCtx.requestLandHub;
        ctx.consoleCtx.requestFloor = game::ConsoleContext::kNoRequest;
        ctx.consoleCtx.requestLandHub = -1;
    }

    draw_craft_modal(ctx);
    draw_journal_modal(ctx);
    draw_elevator_modal(ctx);
    draw_teller_modal(ctx);
    draw_conversation_modal(ctx);
    draw_screens(ctx);
}

}
