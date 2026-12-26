#pragma once

#include <string>

#include "core/math.h"

namespace giga::app {

struct AppPaths;

struct CliOptions {
    const char* shotPath = nullptr;
    int shotFrames = 600;
    int shotStep = 0;
    int shotFloor = 0;
    bool shotFloorWanted = false;
    const char* execScript = nullptr;
    bool noCrt = false;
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
                       const char* buildDate, const char* buildTime);

int resolve_start_floor(bool& floorWanted, int requestedFloor);

}
