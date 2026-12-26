#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "app/save_slot.h"
#include "world/level_stack.h"

namespace giga::game {
struct InputDeath;
}

namespace giga::app {

struct AppState;
struct LiftRideState;

void birth_world(AppState& ctx, std::uint32_t worldSeed);

void load_floor_initial(AppState& ctx, int floorNo);

void sync_seam(AppState& ctx, LayerId layer, bool keep);

bool save_run_now(AppState& ctx, LiftRideState& lift,
                  AutosaveReason reason = AutosaveReason::Manual);

void land_armed_autosave(AppState& ctx, LiftRideState& lift);

void leave_current_floor(AppState& ctx, LiftRideState& lift,
                         LayerId leaveLayer);

bool lift_idle(const AppState& ctx);
bool start_lift_ride(AppState& ctx, int dst, int hub);

void reset_to_new_run(AppState& ctx, LiftRideState& lift, bool wipeSlot,
                      bool enterPlaying);

void perform_load_run(AppState& ctx, LiftRideState& lift);

void handle_player_death(AppState& ctx, LiftRideState& lift,
                         const game::InputDeath& info);

bool perform_reincarnate(AppState& ctx, LiftRideState& lift);

void process_save_and_run_requests(AppState& ctx, LiftRideState& lift);

void step_lift_ride_machine(AppState& ctx, LiftRideState& lift);

}
