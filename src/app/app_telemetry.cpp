#include "app/app_telemetry.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "core/wrap.h"
#include "ecs/components.h"
#include "game/console.h"
#include "render/gpu_medium_pass.h"
#include "world/material_props.h"
#include "world/medium.h"
#include "world/world.h"

namespace giga::app {

void telemetry_pour_probe(const Registry& reg, LevelStack& stack,
                          const gpu::GpuMediumPass& mediumPass,
                          game::ConsoleContext& consoleCtx, Entity player,
                          LayerId activeLayer, std::uint64_t simTick) {
    static const char* kPourEnv = std::getenv("GIGA_POUR");
    if (!kPourEnv || !reg.valid(player) || activeLayer == kInvalidLayer) return;

    if (simTick == 200u) {
        const float pr = static_cast<float>(std::atof(kPourEnv));
        consoleCtx.paintRadius = (std::isfinite(pr) && pr > 0.0f) ? pr : 1.0f;
        consoleCtx.paintMat = material_row("water");
        static const char* kPourMatEnv = std::getenv("GIGA_POUR_MAT");
        if (kPourMatEnv) {
            const CellType pm = material_id_by_name(kPourMatEnv);
            if (pm < kMatCount)
                consoleCtx.paintMat = pm;
            else
                std::fprintf(stderr,
                             "[pour-probe] unknown material '%s', water used\n",
                             kPourMatEnv);
        }
        std::fprintf(stderr, "[pour-probe] pouring at tick 200\n");
    }

    if (simTick != 600u && simTick != 1200u && simTick != 1800u) return;

    const CellType pourMat = consoleCtx.paintMat;
    constexpr float kSubSize = kCellSize / 8.0f;
    constexpr int kSubSpan = kMacroDim * 8;
    const vec3 pp = reg.get<const Transform>(player).pos;
    const int psx = static_cast<int>(std::floor(pp.x / kSubSize));
    const int psy = static_cast<int>(std::floor(pp.y / kSubSize));
    const int pcx = wrap_macro(static_cast<int>(std::floor(pp.x / kCellSize)));
    const int pcy = wrap_macro(static_cast<int>(std::floor(pp.y / kCellSize)));
    const int pcz = wrap_macro(static_cast<int>(std::floor(pp.z / kCellSize)));
    World& pw = stack.layer(activeLayer);
    const SubField<CellType>* pf =
        pw.subfields().find<CellType>(kSubMaterialName);
    auto sdiff = [](int a, int b) {
        int d = (a - b) % kSubSpan;
        if (d > kSubSpan / 2) d -= kSubSpan;
        if (d < -kSubSpan / 2) d += kSubSpan;
        return d;
    };

    long qXp = 0, qXn = 0, qYp = 0, qYn = 0;
    int rXp = 0, rXn = 0, rYp = 0, rYn = 0;
    for (int dz = -3; dz <= 3; ++dz) {
        for (int dy = -8; dy <= 8; ++dy) {
            for (int dx = -8; dx <= 8; ++dx) {
                const int cx = wrap_macro(pcx + dx);
                const int cy = wrap_macro(pcy + dy);
                const std::size_t ci =
                    macro_index(cx, cy, wrap_macro(pcz + dz));
                const CellType* pg = pf ? pf->page(ci) : nullptr;
                if (!pg) continue;
                for (int b = 0; b < kSubVoxels; ++b) {
                    if (pg[b] != pourMat) continue;
                    const int sx = sdiff(cx * 8 + (b & 7), psx);
                    const int sy = sdiff(cy * 8 + ((b >> 3) & 7), psy);
                    if (sx > 0) {
                        ++qXp;
                        rXp = std::max(rXp, sx);
                    }
                    if (sx < 0) {
                        ++qXn;
                        rXn = std::max(rXn, -sx);
                    }
                    if (sy > 0) {
                        ++qYp;
                        rYp = std::max(rYp, sy);
                    }
                    if (sy < 0) {
                        ++qYn;
                        rYn = std::max(rYn, -sy);
                    }
                }
            }
        }
    }
    std::fprintf(stderr,
                 "[pour-probe] tick %llu: quanta +x %ld -x %ld "
                 "+y %ld -y %ld | reach +x %d -x %d +y %d -y %d\n",
                 static_cast<unsigned long long>(simTick), qXp, qXn, qYp, qYn,
                 rXp, rXn, rYp, rYn);

    int zHist[9] = {};
    for (int dz = -5; dz <= 3; ++dz) {
        for (int dy = -8; dy <= 8; ++dy) {
            for (int dx = -8; dx <= 8; ++dx) {
                const std::size_t ci =
                    macro_index(wrap_macro(pcx + dx), wrap_macro(pcy + dy),
                                wrap_macro(pcz + dz));
                const CellType* pg = pf ? pf->page(ci) : nullptr;
                if (!pg) continue;
                for (int b = 0; b < kSubVoxels; ++b)
                    if (pg[b] == pourMat) ++zHist[dz + 5];
            }
        }
    }
    int poolDz = 0;
    for (int z = 0; z < 9; ++z)
        if (zHist[z] > zHist[poolDz + 5]) poolDz = z - 5;
    const int poolCz = wrap_macro(pcz + poolDz);
    std::fprintf(stderr, "[pour-map] pool plane dz %+d (%d quanta)\n", poolDz,
                 zHist[poolDz + 5]);

    int wq[17][17] = {};
    for (int dy = -8; dy <= 8; ++dy) {
        for (int dx = -8; dx <= 8; ++dx) {
            const std::size_t ci =
                macro_index(wrap_macro(pcx + dx), wrap_macro(pcy + dy), poolCz);
            const CellType* pg = pf ? pf->page(ci) : nullptr;
            if (!pg) continue;
            for (int b = 0; b < kSubVoxels; ++b)
                if (pg[b] == pourMat) ++wq[dy + 8][dx + 8];
        }
    }
    for (int dy = 8; dy >= -8; --dy) {
        char row[18];
        for (int dx = -8; dx <= 8; ++dx) {
            const int q = wq[dy + 8][dx + 8];
            row[dx + 8] = q == 0 ? '.'
                        : q < 10 ? static_cast<char>('0' + q)
                        : q < 100 ? 'x'
                                  : 'X';
        }
        row[17] = '\0';
        std::fprintf(stderr, "[pour-map] %s\n", row);
    }

    int printed = 0;
    for (int dy = -8; dy <= 8 && printed < 10; ++dy) {
        for (int dx = -8; dx <= 8 && printed < 10; ++dx) {
            if (wq[dy + 8][dx + 8] != 0) continue;
            bool frontier = false;
            for (int k = 0; k < 4; ++k) {
                const int nx = dx + (k == 0) - (k == 1);
                const int ny = dy + (k == 2) - (k == 3);
                if (nx < -8 || nx > 8 || ny < -8 || ny > 8) continue;
                if (wq[ny + 8][nx + 8] >= 8) frontier = true;
            }
            if (!frontier) continue;
            const int cx = wrap_macro(pcx + dx);
            const int cy = wrap_macro(pcy + dy);
            const std::size_t ci = macro_index(cx, cy, poolCz);
            const CellType base = pw.grid().cell(cx, cy, poolCz);
            const SubMask& mk = pw.grid().masks()[ci];
            int mbits = 0;
            for (int wI = 0; wI < static_cast<int>(kSubMaskWords); ++wI)
                mbits += std::popcount(mk.words[wI]);
            const CellType* pg = pf ? pf->page(ci) : nullptr;
            int hist[4] = {};
            CellType top[4] = {};
            int nAtoms = 0;
            if (pg) {
                for (int b = 0; b < kSubVoxels; ++b) {
                    if (pg[b] == kCellAir) continue;
                    ++nAtoms;
                    for (int h = 0; h < 4; ++h) {
                        if (top[h] == pg[b]) {
                            ++hist[h];
                            break;
                        }
                        if (hist[h] == 0) {
                            top[h] = pg[b];
                            hist[h] = 1;
                            break;
                        }
                    }
                }
            }
            int fw = 0, fs = 0;
            {
                int bdx = 0, bdy = 0;
                for (int k = 0; k < 4; ++k) {
                    const int nx = dx + (k == 0) - (k == 1);
                    const int ny = dy + (k == 2) - (k == 3);
                    if (nx < -8 || nx > 8 || ny < -8 || ny > 8) continue;
                    if (wq[ny + 8][nx + 8] >= 8) {
                        bdx = nx;
                        bdy = ny;
                        break;
                    }
                }
                const int wcx = wrap_macro(pcx + bdx);
                const int wcy = wrap_macro(pcy + bdy);
                const std::size_t wci = macro_index(wcx, wcy, poolCz);
                const CellType* wpg = pf ? pf->page(wci) : nullptr;
                const SubMask& wm = pw.grid().masks()[wci];
                const int ax = bdx != dx ? 0 : 1;
                const int plane = (ax == 0 ? bdx < dx : bdy < dy) ? 7 : 0;
                for (int u = 0; u < 8; ++u) {
                    for (int v = 0; v < 8; ++v) {
                        const int b2 =
                            ax == 0 ? sub_bit(plane, u, v) : sub_bit(u, plane, v);
                        if (wpg && wpg[b2] == material_row("water")) ++fw;
                        if (wm.test(b2)) ++fs;
                    }
                }
            }
            std::fprintf(stderr,
                         "[pour-dry] d(%+d,%+d) base %s mask %d "
                         "page %s atoms %d top %s:%d %s:%d | "
                         "liq %.2f gas %.2f | seam seen %d lazy "
                         "%d | wet-face water %d solid %d\n",
                         dx, dy, kMatNames[static_cast<int>(base)], mbits,
                         pg ? "yes" : "NO", nAtoms,
                         hist[0] ? kMatNames[static_cast<int>(top[0])] : "-",
                         hist[0],
                         hist[1] ? kMatNames[static_cast<int>(top[1])] : "-",
                         hist[1], static_cast<double>(liquid_frac_at(pw, ci)),
                         static_cast<double>(gas_frac_at(pw, ci)),
                         static_cast<int>(mediumPass.seam_seen(
                             static_cast<std::uint32_t>(ci))),
                         static_cast<int>(mediumPass.seam_lazy(
                             static_cast<std::uint32_t>(ci))),
                         fw, fs);
            ++printed;
        }
    }
}

}
