#include "game/floor_dress.h"

#include <cmath>
#include <cstdio>

#include "core/rng.h"
#include "game/light_table.h"
#include "game/prop_light.h"
#include "game/prop_system.h"
#include "game/prop_table.h"
#include "world/anchor.h"
#include "world/macro_grid.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

constexpr std::uint32_t kSaltWall = 0x33333333u;
// Salt for ceiling-light placement rolls (same inheritance as kSaltWall above).
constexpr std::uint32_t kSaltLight = 0x44444444u;
// свой поток бросков: станок не коррелирует с панелью той же клетки
constexpr std::uint32_t kSaltFloorDevice = 0x55555555u;

inline int lamp_light_radius_cells() {
    const int r = static_cast<int>(light_def(LightId::BareBulb).radiusMm /
                                   1000u / static_cast<unsigned>(kCellSize));
    return r > 0 ? r : 1;
}

// шаг — степень двойки, делящая 128: иначе короткий последний блок сгустит лампы на шве тора
inline int lamp_pitch_cells() {
    const int span = 2 * lamp_light_radius_cells(); // pools still overlap
    int pitch = 1;
    while (pitch * 2 <= span && (kMacroDim % (pitch * 2)) == 0) pitch *= 2;
    return pitch;
}

constexpr float kHalfPi = 1.5707963267948966f;

std::uint32_t seed_wall_interactables(Registry& reg, const World& world,
                                      LayerId layer, std::uint32_t seed,
                                      const DeviceBand* bands,
                                      std::size_t bandCount)
{
    if (bands == nullptr) bandCount = 0;
    std::uint32_t count = 0;

    const SeedFaces faces = seed_faces(world.gravity());
    SeedFace walls[2 * 3];
    int nWalls = 0;
    for (int a = 0; a < 3; ++a) {
        if (!faces.tangent[a]) continue;
        walls[nWalls++] = SeedFace{a, -1};
        walls[nWalls++] = SeedFace{a, +1};
    }
    if (nWalls == 0) return 0; // недостижимо: любой фрейм объявляет две оси

    for (int z = 0; z < kMacroDim; ++z) {
        for (int y = 0; y < kMacroDim; ++y) {
            for (int x = 0; x < kMacroDim; ++x) {
                if (cell_full_solid(world, x, y, z)) continue;

                int wi = -1;
                for (int i = 0; i < nWalls && wi < 0; ++i) {
                    const SeedCell nb =
                        seed_step(x, y, z, walls[i].axis, walls[i].sign);
                    const std::uint8_t wf =
                        anchor_face_pack(walls[i].axis, -walls[i].sign);
                    if (surface_face_at(world, nb.x, nb.y, nb.z, wf).columns > 0)
                        wi = i;
                }
                if (wi < 0) continue;
                const SeedFace wall = walls[wi];

                const std::uint32_t rngWall = giga::spatial_hash(x, y, z, seed ^ kSaltWall);
                const std::uint32_t wsel = rngWall % 2000;

                PropId pid{};
                LightId lid = kNoLight;
                InteractId iid = kNoInteract;
                bool picked = false;
                std::uint32_t acc = 0;
                for (std::size_t b = 0; b < bandCount && !picked; ++b) {
                    if (bands[b].per2000 == 0) continue; // пустой слот
                    acc += bands[b].per2000;
                    if (wsel < acc) {
                        pid = bands[b].prop;
                        lid = bands[b].light;
                        iid = bands[b].interact;
                        picked = true;
                    }
                }
                if (!picked) continue;

                // Грань СТЕНЫ: её нормаль смотрит от стены к воздуху, т.е.
                // шаг, обратный шагу от клетки к стене.
                const std::uint8_t wallFace =
                    anchor_face_pack(wall.axis, -wall.sign);

                const SeedCell wc = seed_step(x, y, z, wall.axis, wall.sign);
                const std::uint8_t anim = static_cast<std::uint8_t>(rngWall & 0xFFu);
                Entity e = place_prop_on_wall(reg, world, layer, wc.x, wc.y,
                                              wc.z, wallFace, pid, anim);
                if (e != entt::null) {
                    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
                    if (lid != kNoLight) attach_prop_light(reg, e, lid);
                    ++count;
                }
            }
        }
    }
    return count;
}


std::uint32_t seed_floor_standing_devices(Registry& reg, const World& world,
                                          LayerId layer, std::uint32_t seed,
                                          const DeviceBand* bands,
                                          std::size_t bandCount)
{
    if (bands == nullptr) bandCount = 0;
    std::uint32_t count = 0;

    const SeedFaces faces = seed_faces(world.gravity());

    for (int z = 0; z < kMacroDim; ++z) {
        for (int y = 0; y < kMacroDim; ++y) {
            for (int x = 0; x < kMacroDim; ++x) {
                if (cell_full_solid(world, x, y, z)) continue;

                int upAxis = 0;
                int upSign = 0;
                SeedFace wall{};
                bool foundSupport = false;
                for (int i = 0; i < faces.nDown && !foundSupport; ++i) {
                    const SeedCell s =
                        seed_step(x, y, z, faces.down[i].axis, faces.down[i].sign);
                    const std::uint8_t ff =
                        anchor_face_pack(faces.down[i].axis, -faces.down[i].sign);
                    if (surface_face_at(world, s.x, s.y, s.z, ff).columns == 0)
                        continue;

                    const int ax = faces.down[i].axis;
                    for (int a = 0; a < 3 && !foundSupport; ++a) {
                        if (a == ax || !faces.tangent[a]) continue;
                        for (int sg = -1; sg <= 1 && !foundSupport; sg += 2) {
                            const SeedCell nb = seed_step(x, y, z, a, sg);
                            const std::uint8_t wf = anchor_face_pack(a, -sg);
                            if (surface_face_at(world, nb.x, nb.y, nb.z, wf).columns > 0) {
                                upAxis = ax;
                                upSign = -faces.down[i].sign;
                                wall = SeedFace{a, sg};
                                foundSupport = true;
                            }
                        }
                    }
                }
                if (!foundSupport) continue;

                const std::uint32_t rngF =
                    giga::spatial_hash(x, y, z, seed ^ kSaltFloorDevice);
                const std::uint32_t wsel = rngF % 2000;

                // Полосы — из строки этажа (FloorSpec::floorDevices), та же
                // арифметика накопления, что у стен.
                PropId pid{};
                LightId lid = kNoLight;
                InteractId iid = kNoInteract;
                bool picked = false;
                std::uint32_t acc = 0;
                for (std::size_t b = 0; b < bandCount && !picked; ++b) {
                    if (bands[b].per2000 == 0) continue;
                    acc += bands[b].per2000;
                    if (wsel < acc) {
                        pid = bands[b].prop;
                        lid = bands[b].light;
                        iid = bands[b].interact;
                        picked = true;
                    }
                }
                if (!picked) continue;

                const std::uint8_t floorFace = anchor_face_pack(upAxis, upSign);
                const SeedCell fc = seed_step(x, y, z, upAxis, -upSign);
                const std::uint8_t anim = static_cast<std::uint8_t>(rngF & 0xFFu);
                Entity e = place_prop_standing(
                    reg, world, layer, fc.x, fc.y, fc.z, floorFace,
                    anchor_face_pack(wall.axis, -wall.sign), pid, anim);
                if (e != entt::null) {
                    if (iid != kNoInteract) attach_prop_interact(reg, e, iid);
                    if (lid != kNoLight) attach_prop_light(reg, e, lid);
                    ++count;
                }
            }
        }
    }
    return count;
}

std::uint32_t seed_ceiling_lights(Registry& reg, const World& world,
                                  LayerId layer, std::uint32_t seed,
                                  const DeviceBand* mix, std::size_t mixCount)
{
    if (mix == nullptr) mixCount = 0;
    // знаменатель — Σ весов, а не 2000: плотность ламп задаёт решётка блоков, веса — лишь смесь
    std::uint32_t mixTotal = 0;
    for (std::size_t b = 0; b < mixCount; ++b) mixTotal += mix[b].per2000;
    if (mixTotal == 0) return 0;

    std::uint32_t count = 0;

    const int pitch = lamp_pitch_cells();               // 8 cells = 16 m
    const int headroom = lamp_light_radius_cells();     // 6 cells = the bulb's own reach

    const SeedFaces faces = seed_faces(world.gravity());

    int div[3], dim[3];
    for (int a = 0; a < 3; ++a) {
        div[a] = faces.tangent[a] ? pitch : 1; // pitch делит kMacroDim по построению
        dim[a] = kMacroDim / div[a];
    }
    const auto block_index = [&](int x, int y, int z) {
        return (static_cast<std::size_t>(z / div[2]) * dim[1] + y / div[1]) *
                   dim[0] +
               x / div[0];
    };

    struct Slot {
        std::uint32_t score;
        std::int16_t x, y, z; // клетка-кандидат (воздух под потолком)
        std::uint8_t face;    // ЗАНЯТАЯ грань опоры (anchor_face_pack)
        bool used;            // слот занят победителем блока
    };
    std::vector<Slot> best(
        static_cast<std::size_t>(dim[0]) * dim[1] * dim[2],
        Slot{0xFFFFFFFFu, 0, 0, 0, 0, false});

    for (int z = 0; z < kMacroDim; ++z) {
        for (int y = 0; y < kMacroDim; ++y) {
            for (int x = 0; x < kMacroDim; ++x) {
                if (cell_full_solid(world, x, y, z)) continue;

                // Первая экспонированная грань «вверх» = потолок и локальный фрейм лампы.
                int ui = -1;
                std::uint8_t hangFace = 0;
                for (int i = 0; i < faces.nUp && ui < 0; ++i) {
                    const SeedCell c =
                        seed_step(x, y, z, faces.up[i].axis, faces.up[i].sign);
                    const std::uint8_t hf =
                        anchor_face_pack(faces.up[i].axis, -faces.up[i].sign);
                    if (surface_face_at(world, c.x, c.y, c.z, hf).columns > 0) {
                        ui = i;
                        hangFace = hf;
                    }
                }
                if (ui < 0) continue;
                const int upAxis = faces.up[ui].axis;
                const int upSign = faces.up[ui].sign;

                // стены по обе стороны касательной оси — перемычка проёма: лампа там висела бы в воздухе
                bool niche = false;
                for (int a = 0; a < 3 && !niche; ++a) {
                    if (a == upAxis) continue;
                    const SeedCell lo = seed_step(x, y, z, a, -1);
                    const SeedCell hi = seed_step(x, y, z, a, +1);
                    niche = surface_face_at(world, lo.x, lo.y, lo.z,
                                            anchor_face_pack(a, +1)).columns > 0 &&
                            surface_face_at(world, hi.x, hi.y, hi.z,
                                            anchor_face_pack(a, -1)).columns > 0;
                }
                if (niche) continue;

                bool standable = false;
                for (int dd = 1; dd <= headroom && !standable; ++dd) {
                    const SeedCell s = seed_step(x, y, z, upAxis, -upSign * dd);
                    standable = cell_has_solid(world, s.x, s.y, s.z);
                }
                if (!standable) continue;

                const std::uint32_t score =
                    giga::spatial_hash(x, y, z, seed ^ kSaltLight);
                Slot& slot = best[block_index(x, y, z)];
                if (score >= slot.score) continue;
                slot = Slot{score, static_cast<std::int16_t>(x),
                            static_cast<std::int16_t>(y),
                            static_cast<std::int16_t>(z), hangFace, true};
            }
        }
    }

    for (std::size_t bi = 0; bi < best.size(); ++bi) {
        const Slot& slot = best[bi];
        if (!slot.used) continue;
        // Локальный фрейм плафона — из ЗАНЯТОЙ грани: её нормаль смотрит от
        // потолка к лампе, т.е. «вниз», значит «вверх» — обратный знак.
        const int upAxis = anchor_face_axis(slot.face);
        const int upSign = -anchor_face_dir(slot.face);
        // Клетка потолка. НЕврапнутая — она едет в МЕТРЫ (врап здесь дал бы
        // призрак через шов на четверть мира); байты якоря врапает примитив.
        const SeedCell cc = seed_step(slot.x, slot.y, slot.z, upAxis, upSign);

        const std::uint32_t sel = slot.score % mixTotal;
        PropId pid{};
        LightId lid = kNoLight;
        bool picked = false;
        std::uint32_t acc = 0;
        for (std::size_t b = 0; b < mixCount && !picked; ++b) {
            if (mix[b].per2000 == 0) continue;
            acc += mix[b].per2000;
            if (sel < acc) {
                pid = mix[b].prop;
                lid = mix[b].light;
                picked = true;
            }
        }
        if (!picked) continue; // недостижимо: sel < mixTotal == acc
        const float yaw = static_cast<float>(slot.score % 4u) * kHalfPi;
        const std::uint8_t anim = static_cast<std::uint8_t>(slot.score & 0xFFu);

        Entity e = place_prop_hanging(reg, world, layer, cc.x, cc.y, cc.z,
                                      slot.face, pid, /*dropM=*/0.14f, yaw,
                                      anim);
        if (e != entt::null) {
            if (lid != kNoLight) attach_prop_light(reg, e, lid);
            ++count;
        }
    }
    return count;
}

} // namespace giga::game
