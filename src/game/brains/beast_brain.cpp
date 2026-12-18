#include "game/brains/beast_brain.h"

#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "core/wrap.h"
#include "game/brains/brain_registry.h"
#include "game/guide.h"
#include "world/types.h"

namespace giga::game {

namespace {

void beast_decide(const BrainWorldView& world,
                  const BrainBodyView& body,
                  Entity self,
                  BrainWordState& state,
                  BrainRequest& out) {
    if (body.hasFoe && world.steerPursue != nullptr) {
        const bool chaseStalled =
            world.steerQuit != nullptr &&
            world.steerQuit(world.driverCtx, self, SteerRank::Chase, body.myZone);
        if (!chaseStalled) {
            const vec3 toFoe = wrap_delta3(body.pos, body.foePos, kWorldExtent);
            Target chase = target_hold();
            if (world.steerPursue(world.driverCtx, self, body.pos, toFoe, toFoe,
                                  body.moveSpeed, SteerRank::Chase, chase)) {
                state.words[0] = static_cast<std::uint32_t>(world.tick);
                out.hasSteer = true;
                out.steerRank = SteerRank::Chase;
                out.steerTarget = chase;
                return;
            }
        }
    }

    if (world.zones == nullptr || !world.zones->built()) return;

    if (body.myZone == kNoRoom) {
        out.offnav = true;
        out.hasSteer = true;
        out.steerRank = SteerRank::Walk;
        out.steerTarget = target_hold();
        return;
    }

    if (body.wanderZone == kNoRoom || body.myZone == body.wanderZone) {
        out.hasSteer = true;
        out.steerRank = SteerRank::Walk;
        out.steerTarget = target_hold();
        return;
    }

    const int cx = wrap_macro(static_cast<int>(std::floor(body.pos.x / kCellSize)));
    const int cy = wrap_macro(static_cast<int>(std::floor(body.pos.y / kCellSize)));
    const int cz = wrap_macro(static_cast<int>(std::floor(body.pos.z / kCellSize)));

    const SteerStep st = steer_to_zone(
        *world.zones, world.gf, world.ground, body.pos, body.half,
        cx, cy, cz, body.myZone, body.wanderZone, body.climbs);

    if (st.fail == SteerFail::Edge) {
        out.edgeFail = true;
        out.dropZone = (body.wanderPack == 0u);
        out.hasSteer = true;
        out.steerRank = SteerRank::Walk;
        out.steerTarget = target_hold();
        return;
    }
    const bool stalled =
        world.steerStalled != nullptr &&
        world.steerStalled(world.driverCtx, self, body.wanderZone);
    if (st.fail == SteerFail::NoRoute || st.fail == SteerFail::StepUp || stalled) {
        out.routeFail = (st.fail == SteerFail::NoRoute);
        out.stepUpFail = !out.routeFail;
        out.dropZone = (body.wanderPack == 0u);
        out.hasSteer = true;
        out.steerRank = SteerRank::Walk;
        out.steerTarget = target_hold();
        return;
    }
    if (st.fail == SteerFail::NoBearing) {
        out.noBearing = true;
        out.hasSteer = true;
        out.steerRank = SteerRank::Walk;
        out.steerTarget = target_hold();
        return;
    }

    state.words[1] = static_cast<std::uint32_t>(body.wanderZone);
    out.hasSteer = true;
    out.steerRank = SteerRank::Walk;
    out.steerTarget = target_zone(body.wanderZone, body.moveSpeed);
}

} // namespace

void register_beast_brain() {
    (void)brain_register(BrainModuleDesc{
        "beast",
        &beast_decide,
        nullptr,
    });
}

} // namespace giga::game
