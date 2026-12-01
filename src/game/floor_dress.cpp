#include "game/floor_dress.h"

#include <cmath>
#include <cstdio>

#include "core/rng.h"            // spatial_hash — жребий клетки
#include "core/wrap.h"
#include "game/light_table.h"    // light_def — радиус эталонной лампы
#include "game/prop_light.h"     // attach_prop_light — навес света (L5)
#include "game/prop_system.h"    // place_prop_*, фрейм постановки
#include "game/prop_table.h"     // prop_def — эталонная модель шага решётки
#include "world/anchor.h"
#include "world/gravity.h"
#include "world/macro_grid.h"
#include "world/surface.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

// Salt for wall-device placement rolls (inherited from the purged gpu::PropPlacer
// so historical placements stay put) — ECS interactables land on the same
// cells as the GPU cosmetic Terminal / ElectricalShield instances.
constexpr std::uint32_t kSaltWall = 0x33333333u;
// Salt for ceiling-light placement rolls (same inheritance as kSaltWall above).
constexpr std::uint32_t kSaltLight = 0x44444444u;
// Соль напольных станций (чистка 2026-11-07): свой поток бросков — станок
// не коррелирует с панелью, висящей в той же клетке стены.
constexpr std::uint32_t kSaltFloorDevice = 0x55555555u;

// LAMP PITCH AND HEADROOM DERIVE FROM THE FIXTURE'S OWN REACH, not from taste.
// props.csv gives BareBulb light_radius_mm; two numbers fall straight out of it:
//
//   pitch    — neighbouring pools must OVERLAP, so the spacing ceiling is two
//              radii: 24 m = 12 cells. The pitch also has to TILE THE TORUS —
//              128 is not divisible by 12, and a pitch that leaves a short last
//              block puts a triple-density stripe of lamps down x = 126..127 and
//              y = 126..127, running the whole wrap. That is precisely the seam
//              this engine exists to not have. So: the largest power-of-two
//              divisor of kMacroDim that still fits under two radii = 8 cells
//              (16 m), every pool overlapping its neighbour by 8 m.
//
//              The old rule was a flat 25% per-cell coin flip, which is not a
//              density at all — it is a density PER CEILING CELL, so a floor
//              with half a million ceilings (padic: 43 storeys of
//              full-footprint sandwich) asked for 123 000 lamps while a floor
//              that is mostly void (blame: 48 000 ceilings) asked for 12 000.
//              123 000 overflows kStagingLights (16384) seven times over — the
//              exact silent-truncation class already documented in
//              gpu_light_grid.h.
//   headroom — a ceiling lamp lights a place a body STANDS. If no surface lies
//              within the bulb's own reach below it, the "ceiling" is not a
//              room's ceiling. On the torus every axis wraps, so the cell one
//              step along the frame's UP axis at the seam reads the far side
//              (the literal `cell(x,y,z+1)` this line used to name died with
//              the frame rewrite — no row below writes `z + 1`): on blame that
//              step lands on the underside of the
//              town's platform mass, and the whole open sky over the town came
//              back as one flat sheet of 1538 lamps at 255 m — 17% of the
//              floor's lamps in a single plane, hanging over the abyss. The
//              wrap is honest geometry; a light fixture 200 m over a street is
//              not a light fixture.
inline int lamp_light_radius_cells() {
    const int r = static_cast<int>(light_def(LightId::BareBulb).radiusMm /
                                   1000u / static_cast<unsigned>(kCellSize));
    return r > 0 ? r : 1;
}

inline int lamp_pitch_cells() {
    const int span = 2 * lamp_light_radius_cells(); // pools still overlap
    int pitch = 1;
    while (pitch * 2 <= span && (kMacroDim % (pitch * 2)) == 0) pitch *= 2;
    return pitch;
}

// NO LAMP-SPECIFIC COUNT CAP LIVES HERE, deliberately (owner, 2026-08-18). A
// lamp is a prop; the draw budget belongs to ALL props together, and capping one
// prop kind by hand is the road to capping every kind by hand. The two real
// ceilings both sit in render/ and are that layer's to enforce:
//
//   kMaxPropInstances = 4096 per SHAPE per frame (prop_pass.h) — the mesh. It
//     already drops the overflow, but by INSERTION ORDER and silently, so a
//     dense floor keeps the light and loses the fixture: measured on padic,
//     6661 CylinderZ and 6240 Box wanted, ~4700 glows with no bulb anywhere.
//     Same class as the light-staging bug gpu_light_grid.h already documents
//     ("резалось порядком создания (z снизу)"); the cure is the same one that
//     worked there — drop by distance/contribution, and say so out loud.
//
//   kStagingLights = 16384 (gpu_light_grid.h) — the light. Not the binding
//     constraint today: 12 552 emitters fit under it, which is exactly why the
//     glow was present while the bulb was not.
//
// And the frame cost is not the lamp count either: light collection culls at
// kFogRadius = kWorldExtent * 0.5 = 128 m on a torus whose per-axis wrap
// distance is also 128 m, so 66% of the WHOLE WORLD passes, and nothing tests
// occlusion — a bulb five storeys up behind ten slabs is sorted and binned
// every frame like one in your face.

constexpr float kHalfPi = 1.5707963267948966f;

std::uint32_t seed_wall_interactables(Registry& reg, const World& world,
                                      LayerId layer, std::uint32_t seed,
                                      const DeviceBand* bands,
                                      std::size_t bandCount)
{
    if (bands == nullptr) bandCount = 0;
    const MacroGrid& grid = world.grid();
    std::uint32_t count = 0;

    // WALL-MOUNTED devices, isotropically ([isotropy-law]) — и теперь это
    // ПРАВДА, а не обещание: «стена» = сосед по оси КАСАТЕЛЬНОЙ ПЛОСКОСТИ
    // объявленного фрейма, а не фиксированно x/y. Под осевым режимом это две
    // оси (пол и потолок стеной не считаются — так и значит слово «стена»),
    // под Zero — все три, т.е. все шесть граней, по образцу антуража.
    // Кандидат — ЛЮБАЯ воздушная клетка у стены, опора снизу не требуется
    // (старый порт PropPlacer требовал solid-below и запирал каждый щиток в
    // один приземный ряд на этаж). Устройство якорится В клетку стены и сидит
    // ЗАПОДЛИЦО с её реальной поверхностью, по центру клетки, на высоте панели.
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
                if (grid.cell(x, y, z) != kCellAir) continue;

                // Первая твёрдая грань по приоритету забирает устройство. При
                // одном фрейме порядок тот же, что был литералами (X−, X+,
                // Y−, Y+), — расстановка NegZ бит-в-бит.
                int wi = -1;
                for (int i = 0; i < nWalls && wi < 0; ++i) {
                    const SeedCell nb =
                        seed_step(x, y, z, walls[i].axis, walls[i].sign);
                    if (is_solid_cell(grid.cell(nb.x, nb.y, nb.z))) wi = i;
                }
                if (wi < 0) continue;
                const SeedFace wall = walls[wi];

                const std::uint32_t rngWall = giga::spatial_hash(x, y, z, seed ^ kSaltWall);
                const std::uint32_t wsel = rngWall % 2000;

                // Полосы — ИЗ СТРОКИ ЭТАЖА, не литералами здесь (решение
                // владельца 2026-11-07). Первая полоса забирает младшие
                // остатки хеша, дальше по накоплению — та же арифметика,
                // что жила литералом (щиток <7, терминал <11), поэтому
                // легаси-веса дают расстановку бит-в-бит. Разреженность
                // по-прежнему на совести весов: ~дюжина устройств на этаж
                // (легаси-ковёр 10%+10% устилал комнаты тысячами).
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

                // ПОСТАНОВКА — ОБЩИЙ ГЛАГОЛ: запрос поверхностей, якорь,
                // позиция заподлицо и поворот из грани живут в
                // `place_prop_on_wall`. Здесь осталась только полоса весов,
                // то есть УДОБСТВО («кто и с какой плотностью»), а не второй
                // путь рождения. Отказ (грань не экспонирована) приходит
                // значением — `entt::null`.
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
    const MacroGrid& grid = world.grid();
    std::uint32_t count = 0;

    // «ПОЛ» — ГРАНЬ, ПРОТИВОПОЛОЖНАЯ НАПРАВЛЕНИЮ ТЯГИ в этой точке, а не
    // `z - 1`. Осевой режим объявляет её одну; Zero — все шесть (без тяги «пол»
    // и «потолок» одно слово, образец — bake_antourage), и станок встаёт на ту
    // грань, что первой окажется твёрдой.
    const SeedFaces faces = seed_faces(world.gravity());

    for (int z = 0; z < kMacroDim; ++z) {
        for (int y = 0; y < kMacroDim; ++y) {
            for (int x = 0; x < kMacroDim; ++x) {
                if (grid.cell(x, y, z) != kCellAir) continue;

                // СТОИТ НА ПОЛУ: сплошная клетка под ногами — станция не
                // панель, ей нужна ОПОРА, а не грань подвеса.
                int di = -1;
                for (int i = 0; i < faces.nDown && di < 0; ++i) {
                    const SeedCell s =
                        seed_step(x, y, z, faces.down[i].axis, faces.down[i].sign);
                    if (is_solid_cell(grid.cell(s.x, s.y, s.z))) di = i;
                }
                if (di < 0) continue;
                // ЛОКАЛЬНЫЙ ФРЕЙМ СТАНКА задан занятой опорой: её ось —
                // «вертикаль», «вверх» — от опоры в клетку. При осевом режиме
                // это и есть объявленный фрейм (опора одна).
                const int upAxis = faces.down[di].axis;
                const int upSign = -faces.down[di].sign;

                // ...И СПИНОЙ К СТЕНЕ: тот же кандидатный вопрос, что у
                // настенной сеялки, — станок посреди коридора это мебель
                // на проходе, а не мастерская. «Стена» здесь — касательная
                // плоскость ЭТОЙ опоры: ось стены ≠ ось вертикали.
                SeedFace walls[2 * 3];
                int nWalls = 0;
                for (int a = 0; a < 3; ++a) {
                    if (a == upAxis || !faces.tangent[a]) continue;
                    walls[nWalls++] = SeedFace{a, -1};
                    walls[nWalls++] = SeedFace{a, +1};
                }
                int wi = -1;
                for (int i = 0; i < nWalls && wi < 0; ++i) {
                    const SeedCell nb =
                        seed_step(x, y, z, walls[i].axis, walls[i].sign);
                    if (is_solid_cell(grid.cell(nb.x, nb.y, nb.z))) wi = i;
                }
                if (wi < 0) continue;
                const SeedFace wall = walls[wi];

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

                // ПОСТАНОВКА — ОБЩИЙ ГЛАГОЛ `place_prop_standing`: проба пола
                // и стены, высота от реальной поверхности опоры, сдвиг спиной
                // к стене, якорь В ПОЛ и поворот из грани — всё там, одной
                // копией на дерево. Здесь остался кандидатный скан + полоса
                // весов строки этажа.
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
    // Σ ВЕСОВ — знаменатель смеси (не 2000: плотность здесь решётка, см.
    // шапку в заголовке). Пустая смесь = этаж без потолочных ламп, скан не
    // нужен вовсе.
    std::uint32_t mixTotal = 0;
    for (std::size_t b = 0; b < mixCount; ++b) mixTotal += mix[b].per2000;
    if (mixTotal == 0) return 0;

    const MacroGrid& grid = world.grid();
    std::uint32_t count = 0;

    const int pitch = lamp_pitch_cells();               // 8 cells = 16 m
    const int headroom = lamp_light_radius_cells();     // 6 cells = the bulb's own reach

    // «ПОТОЛОК» — ГРАНЬ ПО НАПРАВЛЕНИЮ «ВВЕРХ» ФРЕЙМА, а не `z + 1`: лампа
    // висит там, где гравитация говорит «потолок». Осевой режим объявляет одну
    // такую грань; Zero — все шесть (образец — bake_antourage), и плафон
    // занимает ту, что первой окажется твёрдой.
    const SeedFaces faces = seed_faces(world.gravity());

    // РЕШЁТКА БЛОКОВ — ТОЖЕ ПО ФРЕЙМУ: шаг pitch по осям КАСАТЕЛЬНОЙ
    // ПЛОСКОСТИ (лампы раскладываются вширь именно там), ОДИН слой по
    // ВЕРТИКАЛЬНОЙ (каждый этаж освещается сам). Осевой режим даёт
    // (pitch, pitch, 1) в своих осях — для NegZ это ровно легаси-ключ
    // (x/pitch, y/pitch, z) и ровно тот же размер массива. Zero: касательны
    // ВСЕ ТРИ оси, и решётка становится изотропной pitch³ — «этажей», которые
    // надо освещать по одному, в невесомости нет. Делитель бюджета, которого
    // требует doc-comment gravity_frames, здесь ВЫВЕДЕН из фрейма, а не
    // назначен рукой.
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

    // One lamp per block. The block's winner is the candidate with the lowest
    // hash score, so the pattern is even in DENSITY but jittered in position —
    // a raster "first valid cell wins" would park every bulb on its block's low
    // corner and read as a visible grid.
    // ЗАПИСЬ ПОВЕРХНОСТИ В СЛОТЕ БОЛЬШЕ НЕ ЕДЕТ (2026-11-08): su/sv/layer
    // лежали здесь, чтобы второй проход не спрашивал грань заново, и платили
    // за это фальшивым `columns = 1` в воссозданной записи да сентинелом
    // «layer < 0» вместо честного флага. Грань спрашивает `place_prop_hanging`
    // — сетка между проходами не меняется, ответ тот же.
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
                if (grid.cell(x, y, z) != kCellAir) continue;

                // Первая твёрдая грань «вверх» по приоритету = потолок этой
                // лампы, и она же задаёт плафону ЛОКАЛЬНЫЙ фрейм.
                int ui = -1;
                for (int i = 0; i < faces.nUp && ui < 0; ++i) {
                    const SeedCell c =
                        seed_step(x, y, z, faces.up[i].axis, faces.up[i].sign);
                    if (is_solid_cell(grid.cell(c.x, c.y, c.z))) ui = i;
                }
                if (ui < 0) continue;
                const int upAxis = faces.up[ui].axis;
                const int upSign = faces.up[ui].sign;

                // No lamps in doorway/niche cells: walls on BOTH opposite sides
                // means a lintel slot, and a bulb there floats in the opening.
                // «Обе стороны» — по осям, КАСАТЕЛЬНЫМ к занятому потолку.
                bool niche = false;
                for (int a = 0; a < 3 && !niche; ++a) {
                    if (a == upAxis) continue;
                    const SeedCell lo = seed_step(x, y, z, a, -1);
                    const SeedCell hi = seed_step(x, y, z, a, +1);
                    niche = is_solid_cell(grid.cell(lo.x, lo.y, lo.z)) &&
                            is_solid_cell(grid.cell(hi.x, hi.y, hi.z));
                }
                if (niche) continue;

                // Hang from the REAL ceiling face on the AIR side — ЗАПРОС
                // ПОВЕРХНОСТЕЙ ([world/surface.h], S10): грань экспонирована?
                // Ручной lowest_layer_centre + добор точного бита умерли;
                // дырявый центр больше не отменяет лампу — представительная
                // колонка просто съезжает к ближайшей экспонированной.
                const std::uint8_t hangFace = anchor_face_pack(upAxis, -upSign);
                const SeedCell cc = seed_step(x, y, z, upAxis, upSign);
                const SurfaceFace sfc =
                    surface_face_at(grid, cc.x, cc.y, cc.z, hangFace);
                if (sfc.columns == 0) continue;

                // HEADROOM: some surface within the bulb's own reach below, or
                // this is not a room's ceiling — it is an overhang over a void
                // (or, at the wrap, the torus seam onto the floor's base mass).
                // «Ниже» — ПРОТИВ «вверх» фрейма.
                bool standable = false;
                for (int dd = 1; dd <= headroom && !standable; ++dd) {
                    const SeedCell s = seed_step(x, y, z, upAxis, -upSign * dd);
                    standable = !grid.mask(s.x, s.y, s.z).empty();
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

        // ПЛАФОН — ИЗ СТРОКИ ЭТАЖА, не монеткой здесь. Та же арифметика
        // накопления, что у сеялок стен и пола, но знаменатель — Σ весов:
        // при {FloodLamp,1},{BareBulb,1} sel = score % 2 == (score & 1), и
        // легаси-монетка «чёт — прожектор, нечет — лампочка»
        // воспроизводится бит-в-бит.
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
