#include "app/app_cli.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>

#include "app/app_floor_setup.h"
#include "app/app_paths.h"
#include "game/floor_catalog.h"
#include "game/floor_spec.h"

namespace giga::app {

namespace {

bool parse_int_arg(const char* s, int& out) {
    if (!s || *s == '\0') return false;
    errno = 0;
    char* end = nullptr;
    const long v = std::strtol(s, &end, 10);
    if (end == s || *end != '\0' || errno == ERANGE ||
        v < static_cast<long>(INT_MIN) || v > static_cast<long>(INT_MAX))
        return false;
    out = static_cast<int>(v);
    return true;
}

bool parse_finite_float_arg(const char* s, float& out) {
    if (!s || *s == '\0') return false;
    errno = 0;
    char* end = nullptr;
    const float v = std::strtof(s, &end);
    if (end == s || *end != '\0' || errno == ERANGE || !std::isfinite(v))
        return false;
    out = v;
    return true;
}

} // namespace

CliOptions parse_cli_args(int argc, char** argv) {
    CliOptions o{};
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i] ? std::string_view(argv[i]) : std::string_view{};
        if (a == "--shot" && i + 1 < argc) {
            o.shotPath = argv[++i];
        } else if (a == "--frames" && i + 1 < argc) {
            int v = 0;
            if (parse_int_arg(argv[++i], v))
                o.shotFrames = v > 0 ? v : 1;
            else
                std::fprintf(stderr, "[cli] invalid --frames value ignored\n");
        } else if (a == "--step" && i + 1 < argc) {
            int v = 0;
            if (parse_int_arg(argv[++i], v) && v >= 1 && v <= 8)
                o.shotStep = v;
            else
                std::fprintf(stderr, "[cli] invalid --step value ignored (1..8)\n");
        } else if (a == "--ride" && i + 1 < argc) {
            int v = 0;
            if (parse_int_arg(argv[++i], v))
                o.shotRide = v >= 0 ? v : 0;
            else
                std::fprintf(stderr, "[cli] invalid --ride value ignored\n");
        } else if (a == "--floor" && i + 1 < argc) {
            int v = 0;
            if (parse_int_arg(argv[++i], v)) {
                o.shotFloor = v;
                o.shotFloorWanted = true;
            } else {
                std::fprintf(stderr, "[cli] invalid --floor value ignored\n");
            }
        } else if (a == "--seed" && i + 1 < argc) {
            int v = 0;
            if (parse_int_arg(argv[++i], v)) {
                o.worldSeed = static_cast<std::uint32_t>(v);
                o.hasWorldSeed = true;
            } else {
                std::fprintf(stderr, "[cli] invalid --seed value ignored\n");
            }
        } else if (a == "--lift" && i + 1 < argc) {
            int v = 0;
            if (parse_int_arg(argv[++i], v)) {
                o.shotLift = v;
                o.shotLiftWanted = true;
            } else {
                std::fprintf(stderr, "[cli] invalid --lift value ignored\n");
            }
        } else if (a == "--no-hud" || a == "--nohud") {
            o.showHud = false;
        } else if (a == "--no-crt" || a == "--nocrt") {
            o.noCrt = true;
        } else if (a == "--window-front") {
            o.windowFront = true;
        } else if (a == "--sound") {
            o.cliSound = true;
            o.cliSoundSet = true;
        } else if (a == "--no-sound" || a == "--nosound") {
            o.cliSound = false;
            o.cliSoundSet = true;
        } else if (a == "--vr" || a == "--sbs") {
            o.vrMode = true;
            o.cliVrSet = true;
        } else if (a == "--ipd" && i + 1 < argc) {
            float ipd = 0.0f;
            if (parse_finite_float_arg(argv[++i], ipd)) {
                o.vrIpd = std::clamp(ipd, kMinIpd, kMaxIpd);
                o.cliIpdSet = true;
            }
        } else if (a == "--mirror-verify") {
            o.mirrorVerify = true;
        } else if (a == "--prof") {
            o.profWanted = true;
            if (i + 1 < argc && argv[i + 1] && argv[i + 1][0] != '-')
                o.profPath = argv[++i];
        } else if (a == "--pos" && i + 3 < argc) {
            float px = 0.0f, py = 0.0f, pz = 0.0f;
            const bool okX = parse_finite_float_arg(argv[++i], px);
            const bool okY = parse_finite_float_arg(argv[++i], py);
            const bool okZ = parse_finite_float_arg(argv[++i], pz);
            if (okX && okY && okZ) {
                o.customPos = vec3{px, py, pz};
                o.hasCustomPos = true;
            } else {
                std::fprintf(stderr, "[cli] invalid --pos coordinates ignored\n");
            }
        } else if ((a == "--yaw" || a == "--pitch") && i + 1 < argc) {
            float v = 0.0f;
            if (parse_finite_float_arg(argv[++i], v)) {
                (a == "--yaw" ? o.customYaw : o.customPitch) = v;
                o.hasCustomAng = true;
            }
        } else if (a == "--orbit") {
            o.shotOrbit = true;
        } else if (a == "--exec" && i + 1 < argc) {
            o.execScript = argv[++i];
        } else if ((a == "--save-dir" || a == "--pref-dir") && i + 1 < argc) {
            o.saveDirCli = argv[++i];
        }
    }
    return o;
}

void redirect_prof_log(const CliOptions& cli, const AppPaths& paths,
                       bool& profOn, const char* buildDate,
                       const char* buildTime) {
    if (!cli.profWanted) return;
    const std::string defaultProf = paths.prof_log_file();
    const char* path = cli.profPath ? cli.profPath : defaultProf.c_str();
    std::printf("[prof] профиль пишется в %s\n", path);
    std::fflush(stdout);
    std::FILE* redirected = nullptr;
#ifdef _WIN32
    redirected = _wfreopen(fs_path_from_utf8(path).c_str(), L"w", stderr);
#else
    redirected = std::freopen(path, "w", stderr);
#endif
    if (redirected == nullptr) {
        std::printf("[prof] НЕ УДАЛОСЬ открыть %s — профиль остаётся в stderr\n",
                    path);
        return;
    }
    // _IONBF, не _IOLBF: CRT MSVC считает _IOLBF полной буферизацией, и убитый процесс теряет профиль
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    profOn = true;
    std::fprintf(stderr, "[build] gigahrush2 собран %s %s\n",
                 buildDate ? buildDate : "", buildTime ? buildTime : "");
}

int resolve_start_floor(bool& floorWanted, int requestedFloor) {
    if (floorWanted && !floor_catalog().claimed(requestedFloor)) {
        std::fprintf(stderr,
                     "[floors] --floor %d: этаж не заявлен ни одним модулем; "
                     "старт на этаже %d\n",
                     requestedFloor, game::start_floor_number());
        floorWanted = false;
    }
    const int startFloor =
        floorWanted ? requestedFloor : game::start_floor_number();
    floorWanted = false;
    return startFloor;
}

} // namespace giga::app
