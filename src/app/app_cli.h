#pragma once

#include <string>

#include "core/math.h"
#include "sim/camera.h"

namespace giga::app {

struct AppPaths;

struct CliOptions {
    const char* shotPath = nullptr;
    int shotFrames = 600;
    int shotStep = 0;
    int shotRide = 0;
    int shotFloor = 0;
    bool shotFloorWanted = false;
    int shotLift = 0;
    bool shotLiftWanted = false;
    bool hasCustomPos = false;
    vec3 customPos{89.0f, 71.0f, 2.9f};
    bool hasCustomAng = false;
    float customYaw = 0.8f;
    float customPitch = -0.5f;
    bool shotOrbit = false;
    const char* execScript = nullptr;
    bool showHud = false;
    bool noCrt = false;
    bool vrMode = false;
    float vrIpd = kDefaultIpd;
    bool cliVrSet = false;
    bool cliIpdSet = false;
    bool mirrorVerify = false;
    bool profWanted = false;
    const char* profPath = nullptr;
    const char* saveDirCli = nullptr;
    bool windowFront = false;
    bool cliSoundSet = false;
    bool cliSound = false;
    bool hasWorldSeed = false;
    std::uint32_t worldSeed = 0;
};

CliOptions parse_cli_args(int argc, char** argv);

void redirect_prof_log(const CliOptions& cli, const AppPaths& paths,
                       bool& profOn, const char* buildDate,
                       const char* buildTime);

int resolve_start_floor(bool& floorWanted, int requestedFloor);

} // namespace giga::app
