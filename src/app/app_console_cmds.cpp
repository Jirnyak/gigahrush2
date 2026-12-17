#include "app/app_console_cmds.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "app/app_floor_setup.h"
#include "app/app_fmt.h"
#include "app/app_light_bridge.h"
#include "app/app_particle_bridge.h"
#include "app/app_prof_stats.h"
#include "app/settings_ui.h"
#include "app/ui_shell.h"
#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/action_table.h"
#include "game/barter.h"
#include "game/body_frame.h"
#include "game/combat.h"
#include "game/condition.h"
#include "game/console.h"
#include "game/container.h"
#include "game/conversation.h"
#include "game/craft.h"
#include "game/desire.h"
#include "game/door.h"
#include "game/economy.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/faction.h"
#include "game/floor_catalog.h"
#include "game/focus.h"
#include "game/item_need.h"
#include "game/keybind.h"
#include "game/loot.h"
#include "game/network.h"
#include "game/noise.h"
#include "game/prop_light.h"
#include "game/prop_verb.h"
#include "game/rebake.h"
#include "game/serve.h"
#include "game/serve_step.h"
#include "input/input.h"
#include "render/conversation_ui.h"
#include "render/imgui_layer.h"
#include "render/intro_ui.h"
#include "render/verlet_pass.h"
#include "render/voxel_mirror.h"
#include "sim/camera.h"
#include "sim/controller.h"
#include "world/material_props.h"
#include "world/world.h"

namespace giga::app {

namespace {

bool* g_bloknetToggleSlot = nullptr;

bool cmd_bloknet(game::ConsoleContext&, int, const char* const*, char* out,
                 std::size_t cap) {
    if (g_bloknetToggleSlot) *g_bloknetToggleSlot = true;
    std::snprintf(out, cap, "ХРУЩНЕТ: переключение терминала борды");
    return true;
}

game::ConvContext make_conv_ctx(const ConsoleShellCtx& ctx) {
    game::ConvContext c;
    c.cond = &ctx.condView;
    c.reg = &ctx.reg;
    c.pool = &ctx.pool;
    c.player = ctx.player;
    c.npcBody = ctx.convEntity;
    c.npc = ctx.convNpc;
    c.speech = &ctx.speechMem;
    c.seed = hash2(ctx.convNpc, static_cast<std::uint32_t>(ctx.simTick / kSimHz));
    c.desires = &ctx.desires;
    c.bus = &ctx.bus;
    c.tick = ctx.simTick;
    c.line = ctx.convLine;
    c.lineCap = ctx.convLineCap;
    return c;
}

void conv_door_label(const game::ConvStep& step, char* out, std::size_t cap) {
    if (step.door == game::ConvDoor::Program && step.program < game::kProgramCount)
        std::snprintf(out, cap, "%s.%s", game::kProgramIds[step.program],
                      game::program_move_name(step.program, step.move));
    else
        std::snprintf(out, cap, "%s",
                      game::kConvDoorNames[static_cast<std::size_t>(step.door)]);
}

void conv_log(const ConsoleShellCtx& ctx, const char* what) {
    char answers[512] = "";
    std::size_t at = 0;
    game::ConvOption opts[game::kConvMaxOptions];
    const game::ConvContext c = make_conv_ctx(ctx);
    const std::size_t n =
        game::conv_options(c, ctx.convState, opts, game::kConvMaxOptions);
    for (std::size_t i = 0; i < n; ++i) {
        append_fmt(answers, sizeof answers, at, " %zu) %s%s", i + 1,
                   opts[i].label, opts[i].marked ? " !" : "");
    }
    std::fprintf(
        stderr,
        "[разговор] t=%llu %s: собеседник #%u (%s), узел %s | «%s» | ответы:%s\n",
        static_cast<unsigned long long>(ctx.simTick), what,
        static_cast<unsigned>(ctx.convNpc),
        ctx.pool.valid(ctx.convNpc)
            ? game::faction_token(static_cast<game::Faction>(
                  ctx.pool.faction(ctx.convNpc) % game::kFactionCount))
            : "?",
        ctx.convState.node < game::kDialogueCount
            ? game::kDialogueIds[ctx.convState.node]
            : "конец",
        ctx.convLine ? ctx.convLine : "", n != 0 ? answers : " нет");
}

void conv_leave_table(ConsoleShellCtx& ctx) {
    game::ConvContext c = make_conv_ctx(ctx);
    const game::ConvStep step = game::conv_leave(c, ctx.convState);
    if (!step.chosen) return;
    char door[64];
    conv_door_label(step, door, sizeof door);
    std::fprintf(stderr,
                 "[разговор] t=%llu ушёл из-за стола: дверь %s, итог %s\n",
                 static_cast<unsigned long long>(ctx.simTick), door,
                 game::dialogue_said_name(step.door, step.program, step.move,
                                          step.said));
}

void deed_say(ConsoleShellCtx& ctx, game::ServeRefusal r, game::VerbId v) {
    const game::ActionId a =
        v < game::kVerbCount ? game::kVerbAction[v] : game::kActionCount;
    const char* what = a < game::kActionCount ? game::kActionNames[a] : "?";
    if (r == game::ServeRefusal::None) {
        if (ctx.deedNote && ctx.deedNoteCap > 0) ctx.deedNote[0] = '\0';
        ctx.deedBody = ctx.player;
        std::fprintf(stderr, "[deed] начато: %s (%.1f с)\n", what,
                     static_cast<double>(game::kActionDurMs[a]) * 0.001);
        return;
    }
    if (ctx.deedNote && ctx.deedNoteCap > 0) {
        std::snprintf(ctx.deedNote, ctx.deedNoteCap, "%s",
                      game::serve_refusal_text(r));
    }
    ctx.deedNoteAt = ctx.simTick;
    std::fprintf(stderr, "[deed] отказ: %s — %s\n", what,
                 ctx.deedNote ? ctx.deedNote : "");
}

void emit_geom_changed(ConsoleShellCtx& ctx, game::GeomWriter who, LayerId layer,
                       const std::vector<std::uint32_t>& cells,
                       std::uint32_t seed, CarveTiming* t = nullptr) {
    if (ctx.onGeomChanged)
        ctx.onGeomChanged(ctx.cbUser, who, layer, cells, seed, t);
}

}

void register_shell_commands(game::Console& console, ConsoleShellState& st) {
    if (!game::console_register_defaults(console))
        std::fprintf(stderr, "[console] duplicate default command REFUSED\n");
    g_bloknetToggleSlot = &st.bloknetToggle;
    console.add({"bloknet", "bloknet", "открыть/закрыть локальную борду Хрущнет",
                 &cmd_bloknet, nullptr});
}

void refresh_console_ctx(ConsoleShellCtx& ctx) {
    ctx.consoleCtx.cond = &ctx.condView;
    ctx.consoleCtx.ecs = &ctx.reg;
    ctx.consoleCtx.pool = &ctx.pool;
    ctx.consoleCtx.bus = &ctx.bus;
    ctx.consoleCtx.stack = &ctx.stack;
    ctx.consoleCtx.floors = &ctx.registry;
    ctx.consoleCtx.catalog = &floor_catalog();
    ctx.consoleCtx.player = ctx.player;
    ctx.consoleCtx.currentFloor = ctx.currentFloor;
    ctx.consoleCtx.tick = ctx.simTick;
    ctx.consoleCtx.fastTravel = &ctx.fastTravel;
    ctx.consoleCtx.godWanted = &ctx.godWanted;
    ctx.consoleCtx.instances = &ctx.itemInstances;
    ctx.consoleCtx.streamer = &ctx.streamer;
    ctx.consoleCtx.macro = &ctx.macroSim;
    ctx.consoleCtx.network = ctx.nav.network();
}

void exec_shell_command(ConsoleShellCtx& ctx, const char* line) {
    char msg[256];
    ctx.console.exec(ctx.consoleCtx, line, msg, sizeof msg);
    if (ctx.showConsole && msg[0]) ctx.consoleLog.push_back(msg);
}

void step_focus_pick(ConsoleShellState& st, ConsoleShellCtx& ctx) {
    if (ctx.reg.valid(ctx.player) && ctx.activeLayer != kInvalidLayer) {
        const auto& camF = ctx.reg.get<Controller>(ctx.player);
        const auto& trF = ctx.reg.get<Transform>(ctx.player);
        const GravityFrame gf = steer_frame_of(
            &ctx.stack.layer(trF.layer).gravity());
        const vec3 aimF = camera_forward(camF.yaw, camF.pitch, gf);
        vec3 eyeF = trF.pos;
        float reachF = game::body_reach(0);
        const auto* nrF = ctx.reg.try_get<game::NpcRef>(ctx.player);
        const auto* aabbF = ctx.reg.try_get<const AABB>(ctx.player);
        if (aabbF != nullptr) {
            eyeF = game::body_eye(trF.pos, aabbF->half, gf);
        }
        if (nrF != nullptr && ctx.pool.valid(nrF->id)) {
            if (aabbF == nullptr) {
                const float lift = static_cast<float>(gf.upSign) *
                                   game::body_eye_height(ctx.pool.height_mm(nrF->id));
                if (gf.axis == 0) eyeF.x += lift;
                else if (gf.axis == 1) eyeF.y += lift;
                else eyeF.z += lift;
            }
            reachF = game::body_reach(ctx.pool.height_mm(nrF->id));
        }
        const auto profFocusT0 = ctx.prof.now();
        ctx.focus = game::focus_pick(ctx.reg, ctx.stack.layer(ctx.activeLayer),
                                     ctx.activeLayer, eyeF, aimF, reachF,
                                     ctx.doors, ctx.player);
        ctx.prof.add(kProfFocus, profFocusT0);
        static const bool kFocusDbg = std::getenv("GIGA_FOCUS_DBG") != nullptr;
        if (kFocusDbg && ctx.simTick - st.focusSaid > kSimHz) {
            st.focusSaid = ctx.simTick;
            game::FocusDebug fd{};
            game::focus_pick_debug(ctx.reg, ctx.stack.layer(ctx.activeLayer),
                                   ctx.activeLayer, eyeF, aimF, reachF,
                                   ctx.doors, fd, ctx.player);
            std::fprintf(
                stderr,
                "[focus] eye(%.1f,%.1f,%.1f) aim(%.2f,%.2f,%.2f)"
                " | ents %u (в reach %u, в конусе %u, видимых %u)"
                " | portals %u (в reach %u, в конусе %u, видимых"
                " %u) -> what=%d dist=%.2f | ближ ent %.1f м"
                " (%.1f,%.1f,%.1f), ближ door %.1f м"
                " (%.1f,%.1f,%.1f)\n",
                eyeF.x, eyeF.y, eyeF.z, aimF.x, aimF.y, aimF.z, fd.entTotal,
                fd.entReach, fd.entCone, fd.entSeen, fd.portTotal, fd.portReach,
                fd.portCone, fd.portSeen, static_cast<int>(ctx.focus.what),
                ctx.focus.dist, fd.nearEntDist, fd.nearEntPos.x, fd.nearEntPos.y,
                fd.nearEntPos.z, fd.nearPortDist, fd.nearPortPos.x,
                fd.nearPortPos.y, fd.nearPortPos.z);
        }
    } else {
        ctx.focus = game::Focus{};
    }
}

void poll_sdl_events(ConsoleShellCtx& ctx) {
    const UiConfig& ucfg = ui_runtime_config();
    ctx.input.set_sensitivity(ucfg.mouseSensitivity);
    ctx.input.set_invert_y(ucfg.invertY);
    ctx.input.set_gamepad_deadzone(ucfg.gamepadDeadzone);
    ctx.input.set_gamepad_look_speed(game::kGamepadLookSpeed * ucfg.gamepadSensitivity);

    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        ctx.hud.process_event(e);
        if (e.type == SDL_EVENT_QUIT) ctx.running = false;
        if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
            e.type == SDL_EVENT_WINDOW_MINIMIZED ||
            e.type == SDL_EVENT_WINDOW_HIDDEN) {
            ctx.attackHeld = false;
            ctx.rmbHeld = false;
            if (!ctx.shotPath && ctx.shell.playing() && ucfg.pauseOnFocusLost) {
                ctx.shell.screen = AppScreen::Pause;
                ctx.shell.menuPage = 0;
                ctx.shell.settingsTab = nullptr;
                ctx.rebindCapture = -1;
            }
            sync_mouse_capture(ctx.input, ctx.window, false);
        }
        if (ctx.shell.screen == AppScreen::Intro &&
            (e.type == SDL_EVENT_KEY_DOWN ||
             e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
             e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)) {
            ctx.shell.screen = AppScreen::Menu;
            ctx.shell.menuPage = 0;
            ctx.introFx.retarget_title(ImGui::GetIO().DisplaySize.x,
                                       ImGui::GetIO().DisplaySize.y);
            continue;
        }
        if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && ctx.rebindCapture < 0) {
            const auto btn = static_cast<SDL_GamepadButton>(e.gbutton.button);
            if (btn == SDL_GAMEPAD_BUTTON_START &&
                (ctx.shell.playing() || ctx.shell.screen == AppScreen::Pause)) {
                exec_shell_command(ctx, "menu");
            } else if (ctx.shell.playing()) {
                if (btn == SDL_GAMEPAD_BUTTON_WEST &&
                    ctx.shell.window == UiWindow::None && !ctx.showConsole && !ctx.showBloknet) {
                    exec_shell_command(ctx, "interact");
                } else if (btn == SDL_GAMEPAD_BUTTON_NORTH &&
                           (ctx.shell.window == UiWindow::None ||
                            ctx.shell.window == UiWindow::Inventory) &&
                           !ctx.showConsole && !ctx.showBloknet) {
                    exec_shell_command(ctx, "inventory");
                } else if (btn == SDL_GAMEPAD_BUTTON_BACK &&
                           (ctx.shell.window == UiWindow::None ||
                            ctx.shell.window == UiWindow::Journal) &&
                           !ctx.showConsole && !ctx.showBloknet) {
                    exec_shell_command(ctx, "journal");
                } else if (btn == SDL_GAMEPAD_BUTTON_EAST &&
                           (ctx.shell.window != UiWindow::None || ctx.showBloknet || ctx.showConsole)) {
                    exec_shell_command(ctx, "menu");
                }
            }
        }
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
            if (ctx.rebindCapture >= 0) {
                if (e.key.scancode != SDL_SCANCODE_ESCAPE) {
                    ctx.binds.rebind(
                        ctx.binds.at(static_cast<std::size_t>(ctx.rebindCapture))
                            .action,
                        static_cast<std::uint16_t>(e.key.scancode));
                }
                ctx.rebindCapture = -1;
                if (ctx.saveBinds) ctx.saveBinds(ctx.cbUser);
                ctx.input.set_move_binds(game::keybind_move_binds(ctx.binds));
            } else {
                const bool wantText = ImGui::GetIO().WantTextInput;
                // При активном текстовом поле (поиск, пост Хрущнета, консоль) буквенные бинды
                // включая kBindTyping (I/ш, J/о) блокируются — пропускаем только Esc/консоль.
                const bool typing = ctx.showConsole || wantText ||
                                    ctx.shell.window != UiWindow::None ||
                                    ctx.showBloknet;
                const game::KeyBind* kb = ctx.binds.find_scancode(
                    static_cast<std::uint16_t>(e.key.scancode));
                if (kb &&
                    (ctx.shell.playing() ||
                     ((ctx.shell.screen == AppScreen::Pause ||
                       ctx.shell.screen == AppScreen::RunOver) &&
                      (kb->flags & game::kBindAlways)))) {
                    const bool isConsoleAct = std::strcmp(kb->action, "console") == 0;
                    const bool isMenuAct = std::strcmp(kb->action, "menu") == 0;
                    const bool allowWhileTyping =
                        (kb->flags & game::kBindTyping) != 0u &&
                        ((ctx.showConsole || wantText) ? (isConsoleAct || isMenuAct) : true);
                    if (!typing || allowWhileTyping) {
                        exec_shell_command(ctx, kb->command);
                    }
                } else if (ctx.shell.playing() && !typing &&
                           ctx.reg.valid(ctx.player) &&
                           e.key.scancode >= SDL_SCANCODE_1 &&
                           e.key.scancode <= SDL_SCANCODE_5) {
                    const std::size_t hbIdx =
                        static_cast<std::size_t>(e.key.scancode - SDL_SCANCODE_1);
                    const std::int8_t invSlot = shell_hotbar_slots()[hbIdx];
                    if (invSlot >= 0 && invSlot < game::kInvSlots) {
                        const auto* nrH = ctx.reg.try_get<game::NpcRef>(ctx.player);
                        if (nrH != nullptr && ctx.pool.valid(nrH->id)) {
                            game::Inventory& pinv = ctx.pool.inventory(nrH->id);
                            const game::ItemSlot& sl = pinv.slots[invSlot];
                            if (game::item_valid(sl.item) && sl.count > 0u) {
                                const bool canUse =
                                    game::serve_item_verb(sl.item) < game::kVerbCount ||
                                    game::craft_source_for_item(sl.item) != game::kCraftSourceCount;
                                const game::FormRole role = game::item_def(sl.item).equipRole;
                                if (canUse) {
                                    ctx.useItemWanted = sl.item;
                                } else if (role == game::FormRole::Grasp) {
                                    game::Equipped& peq =
                                        ctx.reg.get_or_emplace<game::Equipped>(ctx.player);
                                    const bool inL =
                                        game::equip_cell(peq, game::hand_slot(false)) == invSlot;
                                    if (inL)
                                        game::unequip_slot(peq, game::hand_slot(false));
                                    else
                                        game::equip_hand(pinv, peq,
                                                         static_cast<std::uint8_t>(invSlot), false);
                                    game::sync_armour(ctx.reg, ctx.pool, ctx.player);
                                } else if (role != game::kNoEquipRole) {
                                    game::Equipped& peq =
                                        ctx.reg.get_or_emplace<game::Equipped>(ctx.player);
                                    const game::EquipSlot es = game::role_slot(role);
                                    if (game::equip_slot_valid(es) &&
                                        game::equip_cell(peq, es) == invSlot) {
                                        game::unequip_slot(peq, es);
                                    } else {
                                        game::equip_item(pinv, peq, static_cast<std::uint8_t>(invSlot));
                                    }
                                    game::sync_armour(ctx.reg, ctx.pool, ctx.player);
                                }
                            } else {
                                shell_hotbar_slots()[hbIdx] = -1;
                            }
                        }
                    }
                }
            }
        }
        if (ctx.shell.playing()) {
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                e.button.button == SDL_BUTTON_LEFT &&
                ctx.shell.window == UiWindow::None) {
                ctx.attackHeld = true;
            } else if (e.type == SDL_EVENT_MOUSE_BUTTON_UP &&
                       e.button.button == SDL_BUTTON_LEFT) {
                ctx.attackHeld = false;
            }
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                e.button.button == SDL_BUTTON_RIGHT &&
                ctx.shell.window == UiWindow::None) {
                ctx.rmbHeld = true;
            } else if (e.type == SDL_EVENT_MOUSE_BUTTON_UP &&
                       e.button.button == SDL_BUTTON_RIGHT) {
                ctx.rmbHeld = false;
            }
            if (ctx.input.mouselook() || !ImGui::GetIO().WantCaptureMouse)
                ctx.input.handle_event(e);
        }
    }
}

void step_exec_and_console_requests(ConsoleShellCtx& ctx) {
    if (ctx.execScript != nullptr && *ctx.execScript && ctx.shell.playing() &&
        ctx.reg.valid(ctx.player) && ctx.simTick >= ctx.execResumeTick) {
        char line[256];
        std::size_t n = 0;
        bool blank = true;
        while (*ctx.execScript && *ctx.execScript != ';') {
            if (*ctx.execScript != ' ' && *ctx.execScript != '\t') blank = false;
            if (!blank && n + 1 < sizeof line) line[n++] = *ctx.execScript;
            ++ctx.execScript;
        }
        if (*ctx.execScript == ';') ++ctx.execScript;
        line[n] = '\0';
        if (!blank) {
            char msg[256];
            ctx.console.exec(ctx.consoleCtx, line, msg, sizeof msg);
            ctx.consoleLog.push_back(std::string("> ") + line);
            if (msg[0]) ctx.consoleLog.push_back(msg);
            ctx.execResumeTick = ctx.simTick + ctx.consoleCtx.waitTicks;
        }
    }
    ctx.consoleCtx.waitTicks = 0;
    if (ctx.consoleCtx.useItem != game::kInvalidItem) {
        ctx.useItemWanted = ctx.consoleCtx.useItem;
        ctx.consoleCtx.useItem = game::kInvalidItem;
    }
    if (ctx.consoleCtx.convAnswer >= 0) {
        ctx.convAnswerWanted = ctx.consoleCtx.convAnswer;
        ctx.consoleCtx.convAnswer = -1;
    }

    using game::ConsoleRequest;
    const std::uint32_t reqs = ctx.consoleCtx.take_requests();
    const auto has = [&](ConsoleRequest r) {
        return (reqs & game::request_bit(r)) != 0;
    };
    if (has(ConsoleRequest::Quit)) ctx.running = false;
    if (ctx.shotPath && has(ConsoleRequest::Menu)) {
        std::fprintf(stderr,
                     "[shot] пауза ОТКЛОНЕНА — измеряем, а не играем "
                     "(кадр %d)\n",
                     ctx.shotFramesSeen);
    } else if (has(ConsoleRequest::Menu) &&
               (ctx.shell.screen == AppScreen::Playing ||
                ctx.shell.screen == AppScreen::Pause)) {
        if (ctx.shell.playing() && ctx.showConsole) {
            ctx.showConsole = false;
            sync_mouse_capture(ctx.input, ctx.window,
                               ctx.shell.window == UiWindow::None &&
                                   !ctx.showBloknet);
        } else if (ctx.shell.playing() && ctx.showBloknet) {
            ctx.showBloknet = false;
            sync_mouse_capture(ctx.input, ctx.window,
                               ctx.shell.window == UiWindow::None &&
                                   !ctx.showConsole);
        } else if (ctx.shell.playing() && ctx.shell.window != UiWindow::None) {
            ctx.shell.close_window();
            sync_mouse_capture(ctx.input, ctx.window,
                               !ctx.showConsole && !ctx.showBloknet);
        } else {
            ctx.shell.screen = ctx.shell.screen == AppScreen::Pause
                                   ? AppScreen::Playing
                                   : AppScreen::Pause;
            ctx.shell.menuPage = 0;
            ctx.shell.settingsTab = nullptr;
            if (ctx.shell.playing()) ctx.rebindCapture = -1;
            sync_mouse_capture(ctx.input, ctx.window,
                               ctx.shell.playing() &&
                                   ctx.shell.window == UiWindow::None &&
                                   !ctx.showConsole && !ctx.showBloknet);
        }
    }
    if (has(ConsoleRequest::Hud)) ctx.showHud = !ctx.showHud;
    if (has(ConsoleRequest::Console)) {
        ctx.showConsole = !ctx.showConsole;
        ctx.consoleFocus = ctx.showConsole;
        if (ctx.showConsole) {
            sync_mouse_capture(ctx.input, ctx.window, false);
        } else if (ctx.shell.playing() && ctx.shell.window == UiWindow::None &&
                   !ctx.showBloknet) {
            sync_mouse_capture(ctx.input, ctx.window, true);
        }
    }
    if (has(ConsoleRequest::Mouselook) && ctx.shell.playing())
        sync_mouse_capture(ctx.input, ctx.window, !ctx.input.mouselook());
    if (has(ConsoleRequest::Inventory)) {
        ctx.shell.toggle(UiWindow::Inventory);
        sync_mouse_capture(ctx.input, ctx.window,
                           ctx.shell.playing() &&
                               ctx.shell.window == UiWindow::None &&
                               !ctx.showConsole);
    }
    if (has(ConsoleRequest::Fly) && ctx.shell.playing())
        ctx.input.queue_fly_toggle();
    if (has(ConsoleRequest::Relief)) ctx.reliefWanted = true;
    if (has(ConsoleRequest::Save)) ctx.saveWanted = true;
    if (has(ConsoleRequest::Load)) ctx.loadWanted = true;
    if (has(ConsoleRequest::Elevator)) {
        ctx.shell.toggle(UiWindow::Elevator);
        sync_mouse_capture(ctx.input, ctx.window,
                           ctx.shell.playing() &&
                               ctx.shell.window == UiWindow::None &&
                               !ctx.showConsole);
    }
    if (has(ConsoleRequest::Craft)) {
        ctx.shell.toggle(UiWindow::Craft);
        sync_mouse_capture(ctx.input, ctx.window,
                           ctx.shell.playing() &&
                               ctx.shell.window == UiWindow::None &&
                               !ctx.showConsole);
    }
    if (has(ConsoleRequest::Journal)) {
        ctx.shell.toggle(UiWindow::Journal);
        sync_mouse_capture(ctx.input, ctx.window,
                           ctx.shell.playing() &&
                               ctx.shell.window == UiWindow::None &&
                               !ctx.showConsole);
    }
    if (has(ConsoleRequest::Throw)) ctx.throwWanted = true;
    if (has(ConsoleRequest::Interact)) {
        ctx.interactWanted = true;
        ctx.doorWanted = true;
    }
}

void carve_settle(ConsoleShellCtx& ctx, std::uint32_t seed) {
    ctx.prof.carveT.carved = true;
    ctx.prof.carveT.cells += ctx.carveResult.dirtyCells.size();
    const auto ct0 = std::chrono::steady_clock::now();
    ctx.particleBridge.spawn_carve_particles(ctx.verletPass, ctx.carveResult,
                                             seed);
    ctx.prof.carveT.partMs += carve_ms_since(ct0);
    emit_geom_changed(ctx, game::GeomWriter::Carve, ctx.activeLayer,
                      ctx.carveResult.dirtyCells, seed, &ctx.prof.carveT);
    if (ctx.prof.regrowWatch > 0) {
        constexpr std::size_t kRegrowCap = 8192;
        if (ctx.prof.regrowRing.size() < kRegrowCap)
            ctx.prof.regrowRing.resize(kRegrowCap, RegrowAtom{0, 0});
        for (const CarvedVoxel& v : ctx.carveResult.destroyed) {
            ctx.prof.regrowRing[ctx.prof.regrowHead] =
                RegrowAtom{(v.cell << 9) | v.bit, v.mat};
            ctx.prof.regrowHead = (ctx.prof.regrowHead + 1) % kRegrowCap;
        }
    }
}

void step_console_paint_and_carve(ConsoleShellState& st, ConsoleShellCtx& ctx) {
    if (ctx.consoleCtx.paintRadius > 0.0f && ctx.reg.valid(ctx.player)) {
        const float r = ctx.consoleCtx.paintRadius;
        const CellType paintMat = ctx.consoleCtx.paintMat;
        ctx.consoleCtx.paintRadius = 0.0f;
        const vec3 ppos = ctx.reg.get<Transform>(ctx.player).pos;
        const auto& camTag = ctx.reg.get<Controller>(ctx.player);
        const vec3 fwd = camera_forward(
            camTag.yaw, camTag.pitch,
            steer_frame_of(
                &ctx.stack.layer(ctx.reg.get<Transform>(ctx.player).layer)
                     .gravity()));
        const float reach = 1.0f + r;
        const vec3 c{ppos.x + fwd.x * reach, ppos.y + fwd.y * reach,
                     ppos.z + fwd.z * reach};
        World& w = ctx.stack.layer(ctx.activeLayer);
        const float sv = kCellSize / kSubDim;
        std::vector<std::uint32_t> painted;
        const int bx = static_cast<int>(std::floor(c.x / sv));
        const int by = static_cast<int>(std::floor(c.y / sv));
        const int bz = static_cast<int>(std::floor(c.z / sv));
        (void)write_matter_sphere(w, c, r, paintMat, kMatterBudgetUnlimited,
                                  MatterWriteMode::Replace, painted);
        if (material_phase(paintMat) == MatPhase::Solid && !painted.empty()) {
            const int dcx = wrap_macro(
                static_cast<int>(std::floor(static_cast<float>(bx) / kSubDim)));
            const int dcy = wrap_macro(
                static_cast<int>(std::floor(static_cast<float>(by) / kSubDim)));
            const int dcz = wrap_macro(
                static_cast<int>(std::floor(static_cast<float>(bz) / kSubDim)));
            if (detach_scan(w, dcx, dcy, dcz,
                            ((bx % kSubDim) + kSubDim) % kSubDim,
                            ((by % kSubDim) + kSubDim) % kSubDim,
                            ((bz % kSubDim) + kSubDim) % kSubDim,
                            ctx.carveScratch, st.paintDetach) > 0) {
                painted.insert(painted.end(),
                               st.paintDetach.dirtyCells.begin(),
                               st.paintDetach.dirtyCells.end());
            }
        }
        std::sort(painted.begin(), painted.end());
        painted.erase(std::unique(painted.begin(), painted.end()),
                      painted.end());
        if (!painted.empty()) {
            emit_geom_changed(ctx, game::GeomWriter::Brush, ctx.activeLayer,
                              painted, 0xB7054000u);
            light_log("[paint] mat %u: %zu cells at "
                      "(%.1f %.1f %.1f), table now %zu lamps\n",
                      static_cast<unsigned>(paintMat), painted.size(),
                      static_cast<double>(c.x), static_cast<double>(c.y),
                      static_cast<double>(c.z),
                      ctx.lightBridge.lampTable.lamps.size());
        }
    }

    if (!st.regrowWatchInit) {
        st.regrowWatchInit = true;
        const char* e = std::getenv("GIGA_REGROW_WATCH");
        ctx.prof.regrowWatch = e ? std::atoi(e) : 0;
        if (ctx.prof.regrowWatch < 0) ctx.prof.regrowWatch = 0;
    }
    if (ctx.prof.regrowWatch >= 1 &&
        (ctx.prof.regrowWatch >= 2 || (ctx.simTick % 25u) == 0u) &&
        ctx.activeLayer != kInvalidLayer) {
        regrow_check(ctx.prof.regrowRing, ctx.prof.regrowVerifies,
                     ctx.stack.layer(ctx.activeLayer), ctx.voxelMirror, "сим",
                     ctx.simTick);
    }

    static const char* kCarveProbeEnv = std::getenv("GIGA_CARVE_PROBE");
    if (kCarveProbeEnv && ctx.activeLayer != kInvalidLayer) {
        if (!st.carveProbeInit && ctx.simTick >= 250) {
            st.carveProbeInit = true;
            float px = 0.0f, py = 0.0f, pz = 0.0f;
            if (std::sscanf(kCarveProbeEnv, "%f,%f,%f", &px, &py, &pz) == 3)
                st.carveProbePos = vec3{px, py, pz};
            else if (ctx.reg.valid(ctx.player)) {
                const vec3 pp = ctx.reg.get<Transform>(ctx.player).pos;
                st.carveProbePos = vec3{pp.x, pp.y, pp.z - 1.0f};
            }
        }
        static const float kOff[8][2] = {{0.0f, 0.0f}, {0.9f, 0.8f},
                                         {0.8f, 0.5f}, {1.4f, 0.9f},
                                         {2.2f, 0.8f}, {1.0f, 0.0f},
                                         {0.3f, 0.4f}, {1.8f, 0.4f}};
        const bool hitNow = st.carveProbeInit && ctx.simTick >= 300 &&
                            ctx.simTick < 300 + 8 * 60 &&
                            ((ctx.simTick - 300) % 60u) == 0u;
        if (hitNow) {
            const auto hi = (ctx.simTick - 300) / 60u;
            CarveOp op;
            op.x = st.carveProbePos.x + kOff[hi][0];
            op.y = st.carveProbePos.y + kOff[hi][1];
            op.z = st.carveProbePos.z;
            op.radius = 0.55f;
            op.power = 64;
            op.seed = static_cast<std::uint32_t>(ctx.simTick);
            const std::int32_t rem =
                carve_sphere(ctx.stack.layer(ctx.activeLayer), op,
                             ctx.carveScratch, ctx.carveResult);
            if (rem > 0) carve_settle(ctx, op.seed);
            for (const CarvedVoxel& v : ctx.carveResult.destroyed)
                st.carveProbeAtoms.emplace_back((v.cell << 9) | v.bit, v.mat);
            std::fprintf(stderr,
                         "[carve-probe] hit %llu at "
                         "(%.1f,%.1f,%.1f) removed %d (det %zu, "
                         "tracked %zu)\n",
                         static_cast<unsigned long long>(hi), op.x, op.y, op.z,
                         rem, ctx.carveResult.detached.size(),
                         st.carveProbeAtoms.size());
        }
        const bool checkNow = st.carveProbeInit &&
                              ((ctx.simTick >= 330 && ctx.simTick < 850 &&
                                ((ctx.simTick - 330) % 60u) == 0u) ||
                               ctx.simTick == 1000);
        if (checkNow && !st.carveProbeAtoms.empty()) {
            World& pw = ctx.stack.layer(ctx.activeLayer);
            const SubField<CellType>* pf =
                pw.subfields().find<CellType>(kSubMaterialName);
            int solidAgain = 0, mobileNow = 0;
            CellType firstMat = 0;
            for (auto& [k, was] : st.carveProbeAtoms) {
                (void)was;
                const std::size_t ci = k >> 9;
                const int bit = static_cast<int>(k & 511u);
                const CellType* pg = pf ? pf->page(ci) : nullptr;
                CellType m = kCellAir;
                if (pg)
                    m = pg[bit];
                else {
                    const CellType base = pw.grid().types()[ci];
                    const SubMask& mk = pw.grid().masks()[ci];
                    if (mk.test(bit))
                        m = base;
                    else if (mk.empty() && material_is_medium(base))
                        m = base;
                }
                if (m == kCellAir) continue;
                if (material_is_medium(m))
                    ++mobileNow;
                else {
                    ++solidAgain;
                    if (!firstMat) firstMat = m;
                }
            }
            std::fprintf(
                stderr,
                "[carve-probe] tick %llu: %zu atoms -> "
                "mobile %d, SOLID AGAIN %d%s%s\n",
                static_cast<unsigned long long>(ctx.simTick),
                st.carveProbeAtoms.size(), mobileNow, solidAgain,
                solidAgain ? " мат " : "",
                solidAgain ? kMatNames[static_cast<int>(firstMat)] : "");
            if (ctx.simTick == 1000) {
                if (ctx.syncSeam) ctx.syncSeam(ctx.cbUser, ctx.activeLayer, true);
                const bool ok =
                    ctx.voxelMirror.verify(ctx.stack.layer(ctx.activeLayer));
                std::fprintf(stderr, "[carve-probe] mirror verify: %s\n",
                             ok ? "OK" : "DIVERGED");
            }
        }
    }

    if (ctx.consoleCtx.carveRadius > 0.0f && ctx.reg.valid(ctx.player)) {
        const vec3 ppos = ctx.reg.get<Transform>(ctx.player).pos;
        const auto& camTag = ctx.reg.get<Controller>(ctx.player);
        const vec3 fwd = camera_forward(
            camTag.yaw, camTag.pitch,
            steer_frame_of(
                &ctx.stack.layer(ctx.reg.get<Transform>(ctx.player).layer)
                     .gravity()));
        const float reach = 1.0f + ctx.consoleCtx.carveRadius;
        CarveOp op;
        op.x = ppos.x + fwd.x * reach;
        op.y = ppos.y + fwd.y * reach;
        op.z = ppos.z + fwd.z * reach;
        op.radius = ctx.consoleCtx.carveRadius;
        op.power = static_cast<std::uint16_t>(ctx.consoleCtx.carvePower);
        op.seed = static_cast<std::uint32_t>(ctx.simTick);
        ctx.consoleCtx.carveRadius = 0.0f;
        const auto ctSite = std::chrono::steady_clock::now();
        const auto ct0 = std::chrono::steady_clock::now();
        const std::int32_t removed =
            carve_sphere(ctx.stack.layer(ctx.activeLayer), op, ctx.carveScratch,
                         ctx.carveResult);
        ctx.prof.carveT.sphereMs += carve_ms_since(ct0);
        if (removed > 0) {
            carve_settle(ctx, op.seed);
            ctx.prof.carveT.siteMs += carve_ms_since(ctSite);
        }
    }
}

void step_player_interact_and_ui_requests(ConsoleShellCtx& ctx) {
    if (ctx.doorWanted) {
        ctx.doorWanted = false;
        if (ctx.reg.valid(ctx.player) &&
            ctx.focus.what == game::Focus::What::Portal &&
            ctx.focus.portal < ctx.doors.list.size()) {
            const MaskGroup& fp = ctx.doors.list[ctx.focus.portal];
            const bool toggled = game::door_toggle_at(
                ctx.stack.layer(ctx.activeLayer), ctx.doors, ctx.focus.portal,
                ctx.reg, ctx.activeLayer, ctx.doorDirty, ctx.nav.network(),
                ctx.simTick, &ctx.noiseField,
                game::noise_actor_token(static_cast<std::uint32_t>(
                    entt::to_integral(ctx.player))));
            if (!toggled &&
                game::door_in_hermetic_zone(
                    ctx.stack.layer(ctx.activeLayer), fp) &&
                game::door_closed(ctx.stack.layer(ctx.activeLayer), fp)) {
                if (ctx.deedNote && ctx.deedNoteCap > 0) {
                    std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                                  "Гермодверь обесточена — проверьте щиток");
                }
                ctx.deedNoteAt = ctx.simTick;
            }
        }
    }

    if (ctx.interactWanted) {
        ctx.interactWanted = false;
        if (ctx.reg.valid(ctx.player) &&
            ctx.focus.what != game::Focus::What::Portal) {
            const vec3 ppos = ctx.reg.get<Transform>(ctx.player).pos;
            bool handled = false;
            const bool aimedEnt = ctx.focus.what == game::Focus::What::Entity &&
                                  ctx.reg.valid(ctx.focus.entity);
            const Entity aimed = aimedEnt ? ctx.focus.entity : entt::null;

            if (aimedEnt && ctx.focus.kind == game::InteractKind::Corpse &&
                ctx.reg.all_of<game::Corpse>(aimed)) {
                handled = true;
                ctx.lootEntity = aimed;
                ctx.lootIsCorpse = true;
                ctx.lootIsBarter = false;
                ctx.shell.window = UiWindow::Inventory;
                sync_mouse_capture(ctx.input, ctx.window, false);
                game::noise_publish(
                    ctx.noiseField, ctx.activeLayer, ppos,
                    game::sound_noise(game::SoundRow::CorpseSearch), 0);
            }

            if (!handled) {
                const Entity bestBox =
                    (aimedEnt && ctx.focus.kind == game::InteractKind::Crate &&
                     ctx.reg.all_of<game::Container>(aimed))
                        ? aimed
                        : entt::null;
                const game::CondId lock =
                    bestBox != entt::null
                        ? game::container_lock(ctx.reg, bestBox)
                        : game::kNoCond;
                if (bestBox != entt::null &&
                    !game::cond_eval(
                        {.view = &ctx.condView,
                         .self = ctx.player,
                         .item = game::need_item_of(ctx.reg, bestBox)},
                        lock)) {
                    handled = true;
                    if (ctx.deedNote && ctx.deedNoteCap > 0)
                        std::snprintf(ctx.deedNote, ctx.deedNoteCap, "Заперто.");
                    ctx.deedNoteAt = ctx.simTick;
                    std::fprintf(stderr, "[замок] отказ: условие %s ложно\n",
                                 game::kCondIds[lock]);
                } else if (bestBox != entt::null) {
                    handled = true;
                    if (lock != game::kNoCond)
                        std::fprintf(stderr, "[замок] открыт: условие %s\n",
                                     game::kCondIds[lock]);
                    ctx.lootEntity = bestBox;
                    ctx.lootIsCorpse = false;
                    ctx.lootIsBarter = false;
                    ctx.shell.window = UiWindow::Inventory;
                    sync_mouse_capture(ctx.input, ctx.window, false);
                    game::noise_publish(
                        ctx.noiseField, ctx.activeLayer, ctx.focus.pos,
                        game::sound_noise(game::SoundRow::CrateOpen), 0);
                }
            }

            if (!handled && ctx.activeLayer != kInvalidLayer && aimedEnt &&
                ctx.focus.kind == game::InteractKind::Npc &&
                ctx.reg.all_of<game::NpcRef>(aimed)) {
                const game::NpcId cid = ctx.reg.get<game::NpcRef>(aimed).id;
                if (ctx.pool.valid(cid) && ctx.pool.alive(cid)) {
                    handled = true;
                    conv_leave_table(ctx);
                    ctx.convEntity = aimed;
                    ctx.convNpc = cid;
                    ctx.convUi.sel = 0;
                    ctx.convAnswerWanted = -1;
                    game::ConvContext cc = make_conv_ctx(ctx);
                    if (game::conv_enter(cc, game::kVerbSocial, ctx.convState)) {
                        ctx.shell.window = UiWindow::Conversation;
                        sync_mouse_capture(ctx.input, ctx.window, false);
                    }
                    conv_log(ctx, "вход");
                }
            }

            if (!handled && ctx.activeLayer != kInvalidLayer) {
                if (aimedEnt &&
                    ctx.focus.kind == game::InteractKind::LiftCall) {
                    const auto* dr = ctx.reg.try_get<game::DoorRef>(aimed);
                    if (dr && dr->group < ctx.doors.list.size()) {
                        game::door_open(
                            ctx.stack.layer(ctx.activeLayer),
                            ctx.doors.list[dr->group], ctx.doorDirty,
                            ctx.activeLayer, &ctx.noiseField,
                            game::noise_actor_token(static_cast<std::uint32_t>(
                                entt::to_integral(ctx.player))));
                        handled = true;
                        std::fprintf(stderr,
                                     "[lift] called — door group %u opens\n",
                                     dr->group);
                    } else {
                        std::fprintf(stderr,
                                     "[lift] LiftCall БЕЗ DoorRef — "
                                     "дефект обвеса\n");
                    }
                }
                if (!handled && aimedEnt) {
                    const auto* ia = ctx.reg.try_get<game::Interactable>(aimed);
                    if (ia != nullptr &&
                        game::interact_craft_station(ia->row) !=
                            game::kNoInteract) {
                        if (game::interact_def(ia->row).kind ==
                            game::InteractKind::Terminal) {
                            game::noise_publish(
                                ctx.noiseField, ctx.activeLayer, ctx.focus.pos,
                                game::sound_noise(game::SoundRow::TerminalKey),
                                game::noise_actor_token(
                                    static_cast<std::uint32_t>(
                                        entt::to_integral(ctx.player))));
                        }
                        ctx.shell.window = UiWindow::Craft;
                        sync_mouse_capture(ctx.input, ctx.window, false);
                        handled = true;
                    }
                }
                if (!handled && aimedEnt &&
                    ctx.focus.kind == game::InteractKind::Teller) {
                    ctx.tellerEntity = aimed;
                    ctx.shell.window = UiWindow::Teller;
                    sync_mouse_capture(ctx.input, ctx.window, false);
                    game::noise_publish(
                        ctx.noiseField, ctx.activeLayer, ctx.focus.pos,
                        game::sound_noise(game::SoundRow::TerminalKey),
                        game::noise_actor_token(static_cast<std::uint32_t>(
                            entt::to_integral(ctx.player))));
                    handled = true;
                }
                if (!handled && aimedEnt &&
                    ctx.focus.kind == game::InteractKind::LiftPanel) {
                    ctx.shell.toggle(UiWindow::Elevator);
                    sync_mouse_capture(ctx.input, ctx.window,
                                       ctx.shell.playing() &&
                                           ctx.shell.window == UiWindow::None &&
                                           !ctx.showConsole);
                    game::noise_publish(
                        ctx.noiseField, ctx.activeLayer, ctx.focus.pos,
                        game::sound_noise(game::SoundRow::TerminalKey),
                        game::noise_actor_token(static_cast<std::uint32_t>(
                            entt::to_integral(ctx.player))));
                    handled = true;
                }
                if (!handled && aimedEnt &&
                    ctx.reg.all_of<game::Pickup>(aimed)) {
                    if (const auto* nrk =
                            ctx.reg.try_get<game::NpcRef>(ctx.player)) {
                        if (ctx.pool.valid(nrk->id)) {
                            const game::PickupTakeResult pr = game::pickup_take(
                                ctx.reg, ctx.pool, ctx.bus, aimed, nrk->id,
                                ctx.simTick);
                            if (pr.placed > 0)
                                game::sync_armour(ctx.reg, ctx.pool, ctx.player);
                            handled = true;
                        }
                    }
                }
            }

            if (!handled && aimedEnt &&
                ctx.focus.kind == game::InteractKind::Serve &&
                ctx.activeLayer != kInvalidLayer) {
                handled = true;
                const auto* nrF = ctx.reg.try_get<game::NpcRef>(ctx.player);
                const auto* ia = ctx.reg.try_get<game::Interactable>(aimed);
                if (nrF != nullptr && ctx.pool.valid(nrF->id) &&
                    ia != nullptr) {
                    const game::ServeCtx sc{
                        ctx.reg,          ctx.pool,
                        ctx.floorRooms,   &ctx.bus,
                        ctx.simTick,      &ctx.stack.layer(ctx.activeLayer),
                        &ctx.excretedCells};
                    const game::VerbId v = game::serve_interact_verb(ia->row);
                    deed_say(ctx,
                             game::serve_start(sc, ctx.player, nrF->id, ppos, v,
                                               game::kInvalidItem,
                                               ctx.serveTick,
                                               game::serve_interact_act(ia->row, v)),
                             v);
                }
            }
            if (!handled && ctx.activeLayer != kInvalidLayer) {
                if (const game::NetworkField* nf = ctx.nav.network();
                    nf != nullptr && nf->built()) {
                    const std::uint16_t swId = game::network_find_switch_near(
                        *nf, ppos, 2.5f, game::NetworkDomain::Power);
                    if (swId != game::kNoNetworkNode &&
                        swId < nf->nodes.size()) {
                        const bool wasEnabled = nf->nodes[swId].enabled != 0u;
                        if (ctx.nav.set_network_node_enabled(
                                swId, !wasEnabled, ctx.simTick, &ctx.noiseField,
                                ctx.activeLayer,
                                game::noise_actor_token(
                                    static_cast<std::uint32_t>(
                                        entt::to_integral(ctx.player))))) {
                            handled = true;
                            if (ctx.deedNote && ctx.deedNoteCap > 0) {
                                std::snprintf(
                                    ctx.deedNote, ctx.deedNoteCap, "%s",
                                    wasEnabled ? "Щиток: линия обесточена"
                                               : "Щиток: питание подано");
                            }
                            ctx.deedNoteAt = ctx.simTick;
                            game::lamp_levels_step(ctx.reg, ctx.activeLayer,
                                                   ctx.lightBridge.lampTable,
                                                   ctx.nav.network(),
                                                   ctx.simTick);
                        }
                    }
                }
            }
        }
    }

    if (ctx.shell.window != UiWindow::Conversation &&
        ctx.reg.valid(ctx.convState.session)) {
        conv_leave_table(ctx);
    }

    if (ctx.convAnswerWanted >= 0) {
        const int pick = ctx.convAnswerWanted;
        ctx.convAnswerWanted = -1;
        if (ctx.shell.window == UiWindow::Conversation &&
            ctx.reg.valid(ctx.player) && ctx.reg.valid(ctx.convEntity)) {
            game::ConvContext cc = make_conv_ctx(ctx);
            game::ConvOption opts[game::kConvMaxOptions];
            const std::size_t n = game::conv_options(
                cc, ctx.convState, opts, game::kConvMaxOptions);
            const char* label =
                static_cast<std::size_t>(pick) < n ? opts[pick].label : "?";
            const game::ConvStep step = game::conv_choose(
                cc, ctx.convState, static_cast<std::size_t>(pick));
            const char* said = game::dialogue_said_name(
                step.door, step.program, step.move, step.said);
            char door[64];
            conv_door_label(step, door, sizeof door);
            std::fprintf(
                stderr,
                "[разговор] t=%llu ответ %d «%s»: %s, дверь %s%s%s\n",
                static_cast<unsigned long long>(ctx.simTick), pick + 1, label,
                step.chosen ? "исполнен" : "ОТКАЗ — такого ответа в меню нет",
                door, said[0] ? ", итог " : "", said);
            if (step.chosen) {
                ctx.convUi.sel = 0;
                if (step.shell == game::ConvShell::Barter) {
                    ctx.lootEntity = ctx.convEntity;
                    ctx.lootIsCorpse = false;
                    ctx.lootIsBarter = true;
                    ctx.barterOffer = game::BarterOffer{};
                    ctx.shell.window = UiWindow::Inventory;
                } else if (ctx.convState.node == game::kNoDialogue) {
                    ctx.shell.close_window();
                    sync_mouse_capture(ctx.input, ctx.window,
                                       ctx.shell.playing() && !ctx.showConsole);
                }
                conv_log(ctx, "узел");
            }
        } else {
            std::fprintf(stderr,
                         "[разговор] t=%llu ответ %d: разговор не открыт\n",
                         static_cast<unsigned long long>(ctx.simTick), pick + 1);
        }
    }

    if (ctx.reliefWanted || ctx.useItemWanted != game::kInvalidItem) {
        const bool relief = ctx.reliefWanted;
        const game::ItemId useItem = ctx.useItemWanted;
        ctx.reliefWanted = false;
        ctx.useItemWanted = game::kInvalidItem;
        const auto* nrU = ctx.reg.valid(ctx.player)
                              ? ctx.reg.try_get<game::NpcRef>(ctx.player)
                              : nullptr;
        if (nrU != nullptr && ctx.pool.valid(nrU->id) &&
            ctx.activeLayer != kInvalidLayer) {
            const vec3 up = ctx.reg.get<Transform>(ctx.player).pos;
            const game::ServeCtx sc{ctx.reg,          ctx.pool,
                                    ctx.floorRooms,   &ctx.bus,
                                    ctx.simTick,      &ctx.stack.layer(ctx.activeLayer),
                                    &ctx.excretedCells};
            if (relief) {
                deed_say(ctx,
                         game::serve_start(sc, ctx.player, nrU->id, up,
                                           game::kVerbToilet,
                                           game::kInvalidItem, ctx.serveTick),
                         game::kVerbToilet);
            }
            if (useItem != game::kInvalidItem) {
                const game::VerbId v = game::serve_item_verb(useItem);
                if (v < game::kVerbCount) {
                    deed_say(ctx,
                             game::serve_start(sc, ctx.player, nrU->id, up, v,
                                               useItem, ctx.serveTick),
                             v);
                } else if (game::craft_source_for_item(useItem) !=
                           game::kCraftSourceCount) {
                    const game::LearnResult lr = game::craft_learn_from_item(
                        ctx.crafting, ctx.pool.inventory(nrU->id), useItem);
                    ctx.recipesLearned += lr.learned;
                    std::fprintf(
                        stderr,
                        "[крафт] чертёж %s: источник %s, выучено %u, "
                        "израсходован %d, известно %u\n",
                        game::item_name(useItem),
                        lr.source < game::kCraftSourceCount
                            ? game::kCraftSourceIds[lr.source]
                            : "нет",
                        static_cast<unsigned>(lr.learned),
                        lr.consumed ? 1 : 0,
                        game::craft_known_count(ctx.crafting));
                    if (lr.source < game::kCraftSourceCount) {
                        if (ctx.deedNote && ctx.deedNoteCap > 0) {
                            std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                                          "%s +%u",
                                          game::kCraftSourceText[lr.source],
                                          static_cast<unsigned>(lr.learned));
                        }
                        ctx.deedNoteAt = ctx.simTick;
                    }
                }
            }
        }
    }

    if (ctx.pendingCraftReq.kind != CraftUiRequest::Kind::None) {
        const CraftUiRequest creq = ctx.pendingCraftReq;
        ctx.pendingCraftReq = CraftUiRequest{};
        const auto* nrC = ctx.reg.valid(ctx.player)
                              ? ctx.reg.try_get<game::NpcRef>(ctx.player)
                              : nullptr;
        if (nrC != nullptr && ctx.pool.valid(nrC->id)) {
            const game::InteractId bench =
                craft_station_under_aim(ctx.reg, ctx.focus);
            const vec3 craftPos = ctx.reg.get<Transform>(ctx.player).pos;
            game::NoiseField* craftNoise =
                ctx.activeLayer != kInvalidLayer ? &ctx.noiseField : nullptr;
            const std::uint32_t craftActor = game::noise_actor_token(
                static_cast<std::uint32_t>(entt::to_integral(ctx.player)));
            game::Inventory& cinv = ctx.pool.inventory(nrC->id);
            if (creq.kind == CraftUiRequest::Kind::Craft) {
                const game::ItemId id = game::item_of_row(creq.recipeId);
                if (game::item_valid(id)) {
                    const char* itemName = game::item_name(id);
                    const char* stName = bench == game::kNoInteract
                                             ? "Голыми руками"
                                             : game::interact_def(bench).prompt;
                    bool sounded = false;
                    for (std::uint8_t q = 0; q < creq.count; ++q) {
                        const game::CraftResult res = game::craft_item(
                            ctx.crafting, cinv, id, bench,
                            sounded ? nullptr : craftNoise, ctx.activeLayer,
                            craftPos, craftActor);
                        std::fprintf(
                            stderr,
                            "[крафт] сборка %s у «%s»: %s, списано %u\n",
                            itemName, stName, game::craft_fail_text(res.fail),
                            res.spent);
                        if (res.fail == game::CraftFail::None) {
                            sounded = true;
                            ++ctx.crafted;
                            game::sync_armour(ctx.reg, ctx.pool, ctx.player);
                        } else {
                            break;
                        }
                    }
                }
            } else if (creq.kind == CraftUiRequest::Kind::Disassemble &&
                       creq.slot < game::kInvSlots) {
                const game::Equipped* ceq =
                    ctx.reg.try_get<game::Equipped>(ctx.player);
                const bool isEquipped = ceq && game::equip_holds(*ceq, creq.slot);
                const game::ItemId scrapItem = cinv.slots[creq.slot].item;
                if (!isEquipped && game::item_valid(scrapItem)) {
                    const game::DisassembleResult dres = game::craft_disassemble(
                        ctx.crafting, cinv, static_cast<int>(creq.slot), bench,
                        static_cast<std::uint32_t>(ctx.simTick), craftNoise,
                        ctx.activeLayer, craftPos, craftActor);
                    char axes[160] = "";
                    std::size_t at = 0;
                    for (std::size_t i = 0; i < game::kCraftMaterials; ++i) {
                        if (dres.yield[i] != 0) {
                            append_fmt(axes, sizeof axes, at, " %s+%u",
                                       game::kCraftAxisIds[i], dres.yield[i]);
                        }
                    }
                    const char* stName = bench == game::kNoInteract
                                             ? "Голыми руками"
                                             : game::interact_def(bench).prompt;
                    std::fprintf(
                        stderr,
                        "[крафт] разбор %s (%d ₽) у «%s»: %s, выход %u:%s\n",
                        game::item_name(scrapItem),
                        game::item_def(scrapItem).value, stName,
                        game::craft_fail_text(dres.fail), dres.total, axes);
                    if (dres.fail == game::CraftFail::None) {
                        ++ctx.scrapped;
                        game::sync_armour(ctx.reg, ctx.pool, ctx.player);
                    }
                }
            }
        }
    }

    if (ctx.pendingBarter.armed) {
        const BarterUiPending bq = ctx.pendingBarter;
        ctx.pendingBarter = BarterUiPending{};
        const auto* nrB = ctx.reg.valid(ctx.player)
                              ? ctx.reg.try_get<game::NpcRef>(ctx.player)
                              : nullptr;
        if (nrB != nullptr && ctx.pool.valid(nrB->id) &&
            ctx.pool.valid(bq.theirId) && ctx.pool.alive(bq.theirId)) {
            game::Inventory& pinv = ctx.pool.inventory(nrB->id);
            game::Inventory& tinv = ctx.pool.inventory(bq.theirId);
            const game::Equipped* peq =
                ctx.reg.try_get<game::Equipped>(ctx.player);
            const game::Equipped* teq =
                ctx.reg.valid(bq.partner)
                    ? ctx.reg.try_get<game::Equipped>(bq.partner)
                    : nullptr;
            char lots[2][256] = {};
            for (int sdi = 0; sdi < 2; ++sdi) {
                const game::BarterSide sd = static_cast<game::BarterSide>(sdi);
                const game::Inventory& inv = sdi == 0 ? pinv : tinv;
                const game::Equipped* invEq = sdi == 0 ? peq : teq;
                std::size_t at = 0;
                for (int i = 0; i < game::kInvSlots; ++i) {
                    const std::uint16_t n =
                        game::barter_offered(bq.offer, sd, inv, invEq, i);
                    if (n == 0 || at >= 200) continue;
                    append_fmt(lots[sdi], sizeof lots[sdi], at, "%s%s×%u",
                               at ? ", " : "",
                               game::item_name(inv.slots[i].item), n);
                }
            }
            const game::BarterPreview bpv = game::barter_preview(
                pinv, peq, tinv, teq, bq.offer, bq.terms, bq.credit);
            const game::BarterPreview done = game::barter_commit(
                pinv, peq, tinv, teq, bq.offer, bq.terms, bq.credit);
            char who[128];
            npc_title(ctx.pool, bq.theirId, who, sizeof who);
            std::fprintf(
                stderr,
                "[торг] t=%llu %s | взял: %s | дал: %s | взять %lld дать %lld, "
                "в счёт долга %lld из %lld | %s\n",
                static_cast<unsigned long long>(ctx.simTick), who,
                lots[1][0] ? lots[1] : "—", lots[0][0] ? lots[0] : "—",
                static_cast<long long>(done.takeCost),
                static_cast<long long>(done.givePay),
                static_cast<long long>(done.creditUsed),
                static_cast<long long>(bq.credit),
                done.ok           ? "подписана"
                : !done.anyMarked ? "отказ: весы пусты"
                : bpv.ok          ? "отказ: нет места в сумке"
                                  : "отказ: не хватает");
            if (done.ok) {
                const game::NpcHandle me =
                    game::npc_ref_current(ctx.pool, *nrB)
                        ? game::npc_handle(nrB->id, nrB->gen)
                        : game::kInvalidHandle;
                game::desire_settle(ctx.desires, ctx.pool.handle(bq.theirId), me,
                                    done.creditUsed);
                ctx.barterOffer = game::BarterOffer{};
                game::sync_armour(ctx.reg, ctx.pool, ctx.player);
                if (ctx.reg.valid(bq.partner))
                    game::sync_armour(ctx.reg, ctx.pool, bq.partner);
            } else if (bpv.ok) {
                if (ctx.deedNote && ctx.deedNoteCap > 0) {
                    std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                                  "Сделка не прошла: нет места в сумке");
                }
                ctx.deedNoteAt = ctx.simTick;
            }
        }
    }

    if (ctx.pendingRepairSlot >= 0) {
        const int rslot = ctx.pendingRepairSlot;
        const game::InteractId rstation = ctx.pendingRepairStation;
        ctx.pendingRepairSlot = -1;
        const auto* nrR = ctx.reg.valid(ctx.player)
                              ? ctx.reg.try_get<game::NpcRef>(ctx.player)
                              : nullptr;
        if (nrR != nullptr && ctx.pool.valid(nrR->id) &&
            rslot < game::kInvSlots) {
            game::Inventory& pinv = ctx.pool.inventory(nrR->id);
            const vec3 repPos = ctx.reg.get<Transform>(ctx.player).pos;
            const game::RepairResult rr = game::craft_repair_item(
                ctx.crafting, pinv, rslot, rstation,
                ctx.activeLayer != kInvalidLayer ? &ctx.noiseField : nullptr,
                ctx.activeLayer, repPos,
                game::noise_actor_token(static_cast<std::uint32_t>(
                    entt::to_integral(ctx.player))));
            char line[128];
            if (rr.ok) {
                std::snprintf(line, sizeof line,
                              "repair: %s %u -> %u (cost %u)",
                              game::item_name(pinv.slots[rslot].item),
                              rr.chargeBefore, rr.chargeMax, rr.costTotal);
                if (ctx.deedNote && ctx.deedNoteCap > 0) {
                    std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                                  "Починено: %s (%u -> %u)",
                                  game::item_name(pinv.slots[rslot].item),
                                  rr.chargeBefore, rr.chargeMax);
                }
            } else {
                std::snprintf(line, sizeof line, "repair: %s",
                              game::craft_fail_text(rr.fail));
                if (ctx.deedNote && ctx.deedNoteCap > 0) {
                    std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                                  "Ремонт отклонён: %s",
                                  game::craft_fail_text(rr.fail));
                }
            }
            ctx.deedNoteAt = ctx.simTick;
            ctx.consoleLog.push_back(line);
            std::fprintf(stderr, "[крафт] %s\n", line);
            if (rr.ok) game::sync_armour(ctx.reg, ctx.pool, ctx.player);
        }
    }

    if (ctx.pendingTeller.depositAll || ctx.pendingTeller.withdraw) {
        const TellerUiRequest tq = ctx.pendingTeller;
        ctx.pendingTeller = TellerUiRequest{};
        const auto* nrT = ctx.reg.valid(ctx.player)
                              ? ctx.reg.try_get<game::NpcRef>(ctx.player)
                              : nullptr;
        if (nrT != nullptr && ctx.pool.valid(nrT->id)) {
            game::Inventory& binv = ctx.pool.inventory(nrT->id);
            std::int32_t& account = ctx.pool.account(nrT->id);
            if (tq.depositAll) {
                const std::int32_t in = game::teller_deposit_cash(binv, account);
                if (in > 0 && ctx.deedNote && ctx.deedNoteCap > 0) {
                    std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                                  "Принято на счёт: %d руб.", in);
                }
                ctx.deedNoteAt = ctx.simTick;
            }
            if (tq.withdraw) {
                const std::int32_t out = game::teller_withdraw_cash(
                    binv, account, tq.withdrawAmount);
                if (ctx.deedNote && ctx.deedNoteCap > 0) {
                    if (out > 0) {
                        std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                                      "Выдано наличкой: %d руб.", out);
                    } else {
                        std::snprintf(ctx.deedNote, ctx.deedNoteCap,
                                      "Выдавать нечего либо некуда.");
                    }
                }
                ctx.deedNoteAt = ctx.simTick;
            }
        }
    }
}

}
