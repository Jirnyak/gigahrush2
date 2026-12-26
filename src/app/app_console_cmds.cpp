#include "app/app_console_cmds.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "app/app_floor_setup.h"
#include "app/app_fmt.h"
#include "app/settings_ui.h"
#include "app/ui_shell.h"
#include "ecs/components.h"
#include "game/action_table.h"
#include "game/body_pose.h"
#include "game/combat.h"
#include "game/condition.h"
#include "game/container.h"
#include "game/door.h"
#include "game/economy.h"
#include "game/embody.h"
#include "game/equip.h"
#include "game/faction.h"
#include "game/focus.h"
#include "game/item_need.h"
#include "game/noise.h"
#include "game/perk_table.h"
#include "game/prey.h"
#include "game/prop_light.h"
#include "game/prop_verb.h"
#include "game/serve.h"
#include "input/input.h"
#include "input/keybind.h"
#include "input/text/console.h"
#include "render/imgui_layer.h"

namespace giga::app {

namespace {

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
    {"interact", "use what is in front", ConsoleRequest::Interact},
    {"inventory", "toggle the inventory grid", ConsoleRequest::Inventory},
};

constexpr std::uint32_t request_bit(ConsoleRequest r) {
    return 1u << static_cast<std::uint32_t>(r);
}

bool cmd_request(game::ConsoleContext& ctx, int, const char* const* argv, char* out,
                 std::size_t cap) {
    for (const RequestRow& row : kRequestRows) {
        if (!text_eq(argv[0], row.name)) continue;
        static_cast<WindowConsole&>(ctx).requestBits |= request_bit(row.req);
        std::snprintf(out, cap, "%s: requested", row.name);
        return true;
    }
    return false;
}

}

void deed_say(ConsoleShellCtx& ctx, game::DeedRefusal r) {
    if (r == game::DeedRefusal::None) {
        if (ctx.deedNote && ctx.deedNoteCap > 0) ctx.deedNote[0] = '\0';
        return;
    }
    if (ctx.deedNote && ctx.deedNoteCap > 0) {
        std::snprintf(ctx.deedNote, ctx.deedNoteCap, "%s",
                      game::deed_refusal_text(r));
    }
    ctx.deedNoteAt = ctx.simTick;
}

void register_shell_commands(game::Console& console) {
    bool ok = game::console_register_defaults(console);
    for (const RequestRow& row : kRequestRows)
        ok &= console.add({row.name, row.name, row.help, cmd_request, nullptr});
    if (!ok) std::fprintf(stderr, "[console] duplicate default command REFUSED\n");
}

void step_focus_pick(ConsoleShellCtx& ctx) {
    if (ctx.reg.valid(ctx.player) && ctx.activeLayer != kInvalidLayer) {
        const Frame sight = game::body_sight(ctx.reg, ctx.player);
        ctx.focus = game::focus_pick(ctx.reg, ctx.stack.layer(ctx.activeLayer),
                                     ctx.activeLayer, sight.pos, frame_fwd(sight),
                                     game::body_reach(ctx.reg, ctx.player), ctx.player);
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
                ctx.rebindCapture = -1;
            }
            sync_mouse_capture(ctx.input, ctx.window, false);
        }
        if (ctx.shell.screen == AppScreen::Intro &&
            (e.type == SDL_EVENT_KEY_DOWN ||
             e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
             e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)) {
            ctx.shell.enter_main_menu();
            continue;
        }
        if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && ctx.rebindCapture < 0) {
            const auto btn = static_cast<SDL_GamepadButton>(e.gbutton.button);
            if (btn == SDL_GAMEPAD_BUTTON_START &&
                (ctx.shell.playing() || ctx.shell.screen == AppScreen::Pause)) {
                exec_shell_command(ctx, "menu");
            } else if (ctx.shell.playing()) {
                if (btn == SDL_GAMEPAD_BUTTON_WEST &&
                    ctx.shell.window == UiWindow::None && !ctx.showConsole) {
                    exec_shell_command(ctx, "interact");
                } else if (btn == SDL_GAMEPAD_BUTTON_NORTH &&
                           (ctx.shell.window == UiWindow::None ||
                            ctx.shell.window == UiWindow::Inventory) &&
                           !ctx.showConsole) {
                    exec_shell_command(ctx, "inventory");
                } else if (btn == SDL_GAMEPAD_BUTTON_EAST &&
                           (ctx.shell.window != UiWindow::None || ctx.showConsole)) {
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
                // При активном текстовом поле (поиск, консоль) буквенные бинды
                // включая kBindTyping (I/ш, J/о) блокируются — пропускаем только Esc/консоль.
                const bool typing = ctx.showConsole || wantText ||
                                    ctx.shell.window != UiWindow::None;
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
    char line[256];
    char msg[256];
    if (ctx.shell.playing() && ctx.reg.valid(ctx.player) &&
        game::script_step(ctx.console, ctx.consoleCtx, ctx.script, line, sizeof line, msg,
                          sizeof msg)) {
        ctx.consoleLog.push_back(std::string("> ") + line);
        if (msg[0]) ctx.consoleLog.push_back(msg);
    }

    const std::uint32_t reqs = std::exchange(ctx.consoleCtx.requestBits, 0u);
    const auto has = [&](ConsoleRequest r) { return (reqs & request_bit(r)) != 0; };
    if (has(ConsoleRequest::Quit)) ctx.running = false;
    if (ctx.shotPath && has(ConsoleRequest::Menu)) {
        std::fprintf(stderr,
                     "[shot] пауза ОТКЛОНЕНА — измеряем, а не играем "
                     "(кадр %d)\n",
                     ctx.shotFramesSeen);
    } else if (has(ConsoleRequest::Menu) &&
               (ctx.shell.screen == AppScreen::Playing ||
                ctx.shell.screen == AppScreen::Pause)) {
        if (ctx.showConsole) {
            ctx.showConsole = false;
            sync_mouse_capture(ctx.input, ctx.window,
                               ctx.shell.playing() && ctx.shell.window == UiWindow::None);
        } else if (ctx.shell.playing() && ctx.shell.window != UiWindow::None) {
            ctx.shell.close_window();
            sync_mouse_capture(ctx.input, ctx.window, !ctx.showConsole);
        } else {
            ctx.shell.screen = ctx.shell.screen == AppScreen::Pause
                                   ? AppScreen::Playing
                                   : AppScreen::Pause;
            ctx.shell.menuPage = 0;
            if (ctx.shell.playing()) ctx.rebindCapture = -1;
            sync_mouse_capture(ctx.input, ctx.window,
                               ctx.shell.playing() &&
                                   ctx.shell.window == UiWindow::None &&
                                   !ctx.showConsole);
        }
    }
    if (has(ConsoleRequest::Hud)) ctx.showHud = !ctx.showHud;
    if (has(ConsoleRequest::Console)) {
        ctx.showConsole = !ctx.showConsole;
        ctx.consoleFocus = ctx.showConsole;
        if (ctx.showConsole) {
            sync_mouse_capture(ctx.input, ctx.window, false);
        } else if (ctx.shell.playing() && ctx.shell.window == UiWindow::None) {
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
    if (has(ConsoleRequest::Save)) ctx.saveWanted = true;
    if (has(ConsoleRequest::Load)) ctx.loadWanted = true;
    if (has(ConsoleRequest::Interact)) ctx.interactWanted = true;
}

void step_player_interact_and_ui_requests(ConsoleShellCtx& ctx) {
    if (ctx.interactWanted) {
        ctx.interactWanted = false;
        if (ctx.reg.valid(ctx.player)) {
            bool handled = false;
            const bool aimedEnt =
                ctx.focus.valid() && ctx.reg.valid(ctx.focus.entity);
            const Entity aimed = aimedEnt ? ctx.focus.entity : entt::null;

            if (aimedEnt && ctx.focus.kind == game::InteractKind::Corpse &&
                ctx.reg.all_of<game::Corpse>(aimed)) {
                handled = true;
                ctx.lootEntity = aimed;
                ctx.shell.window = UiWindow::Inventory;
                sync_mouse_capture(ctx.input, ctx.window, false);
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
                         .self = {ctx.player},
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
                        ctx.shell.window = UiWindow::Inventory;
                    sync_mouse_capture(ctx.input, ctx.window, false);
                }
            }

            if (!handled && ctx.activeLayer != kInvalidLayer) {
                if (aimedEnt && ctx.focus.kind == game::InteractKind::Switch) {
                    handled = true;
                    const auto* sw = ctx.reg.try_get<const game::Interactable>(aimed);
                    const bool on =
                        sw != nullptr && game::group_on(ctx.stack.layer(ctx.activeLayer),
                                                        ctx.doors, sw->group);
                    deed_on(ctx.deeds, aimed, game::kVerbSwitch, on ? 0u : 1u);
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
                    deed_on(ctx.deeds, aimed, game::kVerbTake);
                    handled = true;
                }
            }

            if (!handled && aimedEnt &&
                ctx.focus.kind == game::InteractKind::Serve &&
                ctx.activeLayer != kInvalidLayer) {
                handled = true;
                const auto* nrF = ctx.reg.try_get<const game::NpcRef>(ctx.player);
                const auto* ia = ctx.reg.try_get<const game::Interactable>(aimed);
                if (nrF != nullptr && ctx.pool.valid(nrF->id) &&
                    ia != nullptr) {
                    deed_on(ctx.deeds, aimed, game::serve_interact_verb(ia->row));
                }
            }
        }
    }
}

}
