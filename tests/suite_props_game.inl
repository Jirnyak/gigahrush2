// suite_props_game.inl — Unit tests for ECS Prop System ([jirnyak.md] §18).
// Wall-mounted Terminal / ElectricalShield live in ECS Interactable entities
// tagged by Transform.layer. PropPass is render-only; sim+HUD must not read it.

#include "game/container.h"  // spawn_floor_containers — the clear_layer_props seam test
#include "game/craft.h"      // interact_craft_station — станция как параметр навеса
#include "game/floor_gen.h"  // generate_floor — real floor geometry for that seam
#include "game/floors/padic/padic.h"
#include "game/floor_spec.h"
#include "game/focus.h"      // focus_pick — прицел живого пути E
#include "game/prop_light.h" // PropLight, attach_prop_light, light_census — навес света (L5)
#include "game/equip.h"      // item_lights — свет предмета ссылкой (П4а)
#include "game/flicker.h"    // FlickerProfile — мерцание строки света
#include "game/prop_system.h"
#include "game/floor_dress.h"   // общие сеялки постановки (сборщик)
#include "game/prop_verb.h"   // serve_interact_verb — глагол интерактора (таблица)
#include "game/action.h"     // Acting / acting_phase_e3 — поза глаголов И3в
#include "game/body_pose.h"  // form_part_joint, body_parts_step — поза тела
#include "game/appearance.h" // appearance_of — вид тела из записи (И5б-2)
#include "game/body_look.h"   // body_part_mesh/layer — меш и слой части по виду
#include "game/look_table.h"  // правила «кто что носит» (И5в+г)
#include "game/body_mesh_table.h" // kSilhouettes — силуэт × сегмент -> меш
#include "game/look.h"       // Look — перёд живого тела
#include "sim/rigid.h"    // rigid_body_step — гуманоид складывается ядром
#include "game/combat.h"  // kProjHitRadius — выстрел-в-проп тем же радиусом
#include "game/save.h"    // gather_floor_entities, spawn_corpse_records — сейв трупа (И5б-3)
#include "game/embody.h"  // embody_as_player — тело игрока для лут-пути
#include "world/world.h"
#include "world/types.h"
#include "world/materials.h"
#include "ecs/components.h"
#include "game/event_bus.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

// seed_wall_interactables walks AIR cells with a SOLID cell below (floor) AND
// at least one solid W/E/N/S neighbor (wall), then rolls spatial_hash for
// Terminal (wsel 25-34) / ElectricalShield (15-24). Paint a floor slab and
// alternating wall columns at yFloor+1 so every other cell is air with solid
// west+east neighbors (~half the band × 20% device rate). No PropPass.
static void paint_floor_band(World& world, int x0, int x1, int zFloor, int y0, int y1) {
    const int zAir = zFloor + 1;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            world.grid().fill_cell(x, y, zFloor, kMatConcrete); // floor (Z-up)
            // Even offset from x0 -> wall column; odd -> air corridor cell.
            if (((x - x0) & 1) == 0)
                world.grid().fill_cell(x, y, zAir, kMatConcrete);
        }
    }
}

// A bare slab, no wall columns — the standable surface a ceiling lamp needs
// under it. paint_floor_band above also raises walls, which would make every
// corridor cell a lintel niche and suppress lamps for a different reason.
static void paint_slab(World& world, int x0, int x1, int z, int y0, int y1) {
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            world.grid().fill_cell(x, y, z, kMatConcrete);
}

// Легаси-полосы сеялки (щиток wsel<7, терминал <11) — ровно то, что жило
// литералами в prop_system.cpp до переноса политики в строку этажа
// (FloorSpec::wallDevices). Тождество с каталогом проверяется ниже.
constexpr game::DeviceBand kLegacyWallBands[] = {
    {game::PropId::ElectricalShield, 7, game::kNoLight,
     game::InteractId::ElectricalShield},
    {game::PropId::Terminal, 4, game::LightId::Terminal,
     game::InteractId::Terminal},
};
constexpr std::size_t kLegacyWallBandCount = 2;

// Легаси-монетка потолочной сеялки `(score & 1) ? BareBulb : FloodLamp`,
// выраженная СМЕСЬЮ: Σ = 2 ⇒ sel = score % 2 == (score & 1), нулевой остаток
// берёт ПЕРВАЯ полоса — значит порядок {FloodLamp, BareBulb} воспроизводит
// монетку бит-в-бит. Тождество с каталогом проверяется гейтом в
// test_ceiling_lights_seed_and_collect.
constexpr game::DeviceBand kLegacyLampMix[] = {
    {game::PropId::FloodLamp, 1, game::LightId::FloodLamp, game::kNoInteract},
    {game::PropId::BareBulb, 1, game::LightId::BareBulb, game::kNoInteract},
};
constexpr std::size_t kLegacyLampMixCount = 2;

// Лампы — сценография без Interactable (чистка 2026-11-07): считаем их по
// СТРОКЕ ТАБЛИЦЫ (PropOf), не по свету — PropLight носит и светящийся
// терминал (CRT-строка излучает, prop_emits_light), и смешал бы семейства.
static bool is_lamp_row(game::PropId id) {
    return id == game::PropId::BareBulb || id == game::PropId::FloodLamp ||
           id == game::PropId::PadicStairBulb || id == game::PropId::StreetLamp;
}
static int count_lamps(const Registry& reg, LayerId layer) {
    int n = 0;
    auto view = reg.view<const game::PropOf, const Transform>();
    for (auto e : view)
        if (view.get<const Transform>(e).layer == layer &&
            is_lamp_row(view.get<const game::PropOf>(e).id))
            ++n;
    return n;
}

static int count_kind(const Registry& reg, LayerId layer, game::Interactable::Kind k) {
    int n = 0;

    auto view = reg.view<const game::Interactable, const Transform>();
    for (auto e : view) {
        if (view.get<const game::Interactable>(e).kind != k) continue;
        if (view.get<const Transform>(e).layer != layer) continue;
        ++n;
    }
    return n;
}


// seed_ceiling_lights walks AIR cells with a SOLID cell above (ceiling) and
// rolls spatial_hash(kSaltLight) with lightChancePct=25. Paint a ceiling slab
// over an air band so ~25% of cells spawn LightBulb — no PropPass.
static void paint_ceiling_band(World& world, int x0, int x1, int zAir, int y0, int y1) {
    const int zCeil = zAir + 1;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            world.grid().fill_cell(x, y, zCeil, kMatConcrete);
        }
    }
}

} // namespace

static void test_wall_interactables_seed_and_collect() {
    Registry reg;
    World world;
    const LayerId layer = 1;
    const unsigned seed = 0xC0FFEEu;

    // Dense floor band: enough air-above-solid candidates that 2%/1% rolls
    // produce at least one Terminal and one ElectricalShield under this seed.
    paint_floor_band(world, /*x0*/2, /*x1*/80, /*zFloor*/5, /*z0*/2, /*z1*/80);

    // ГЕЙТ ПЕРЕНОСА ПОЛИТИКИ (обе полярности + тождество, 2026-11-07):
    // пустая полоса обязана давать НОЛЬ устройств — сеялка без политики
    // ничего не ставит...
    CHECK(game::seed_wall_interactables(reg, world, layer, seed, nullptr, 0) == 0);
    {
        // ...полоса из одних нулевых весов — тоже ноль (слоты пропускаются)...
        constexpr game::DeviceBand zero[] = {
            {game::PropId::Terminal, 0, game::LightId::Terminal,
             game::InteractId::Terminal}};
        CHECK(game::seed_wall_interactables(reg, world, layer, seed, zero, 1) == 0);
    }
    // ...а строка каталога этажа несёт РОВНО легаси-полосы: перенос принят
    // неизменностью (тот же сид → та же расстановка), не переписыванием.
    {
        const game::FloorSpec& spec = game::floor_spec(game::FloorKind::Padic);
        for (std::size_t b = 0; b < kLegacyWallBandCount; ++b) {
            CHECK(spec.wallDevices[b].prop == kLegacyWallBands[b].prop);
            CHECK(spec.wallDevices[b].per2000 == kLegacyWallBands[b].per2000);
            // Пара полосы (П4а): свет — строка lights.csv, называет полоса.
            CHECK(spec.wallDevices[b].light == kLegacyWallBands[b].light);
            CHECK(spec.wallDevices[b].interact == kLegacyWallBands[b].interact);
        }
        for (std::size_t b = kLegacyWallBandCount; b < game::kMaxDeviceBands; ++b)
            CHECK(spec.wallDevices[b].per2000 == 0);
    }

    const std::uint32_t n = game::seed_wall_interactables(
        reg, world, layer, seed, kLegacyWallBands, kLegacyWallBandCount);
    CHECK(n > 0);

    const int terms = count_kind(reg, layer, game::Interactable::Kind::Terminal);
    const int shields = count_kind(reg, layer, game::Interactable::Kind::ElectricalShield);
    CHECK(terms + shields == static_cast<int>(n));
    CHECK(terms > 0);
    CHECK(shields > 0);
    // ПАРА ПОЛОСЫ (П4а): экран терминала светит строкой terminal, щиток —
    // тёмный (полоса называет kNoLight). Без этих проверок сеялка, забывшая
    // свет полосы, проходила суд (мутация «сеялка без света» была зелёной).
    {
        int litTerms = 0, litShields = 0;
        for (auto e2 : reg.view<const game::Interactable, const Transform>()) {
            if (reg.get<const Transform>(e2).layer != layer) continue;
            const game::PropLight* pl = reg.try_get<const game::PropLight>(e2);
            if (pl == nullptr) continue;
            const auto k = reg.get<const game::Interactable>(e2).kind;
            if (k == game::Interactable::Kind::Terminal &&
                pl->lightId == static_cast<std::uint16_t>(game::LightId::Terminal))
                ++litTerms;
            if (k == game::Interactable::Kind::ElectricalShield) ++litShields;
        }
        CHECK(litTerms == terms);
        CHECK(litShields == 0);
    }

    // collect_interactable_positions is the sim/HUD path — must see the same set.
    std::vector<vec3> termPos, shieldPos;
    game::collect_interactable_positions(reg, layer, game::Interactable::Kind::Terminal, termPos);
    game::collect_interactable_positions(reg, layer, game::Interactable::Kind::ElectricalShield,
                                         shieldPos);
    CHECK(static_cast<int>(termPos.size()) == terms);
    CHECK(static_cast<int>(shieldPos.size()) == shields);

    for (const vec3& p : termPos) {
        CHECK(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
        CHECK(p.x != 0.0f || p.y != 0.0f || p.z != 0.0f);
    }
    for (const vec3& p : shieldPos) {
        CHECK(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
        CHECK(p.x != 0.0f || p.y != 0.0f || p.z != 0.0f);
    }

    // Entities carry Transform.layer so a recycled LayerId slot can be cleared.
    auto view = reg.view<const game::Interactable, const Transform>();
    for (auto e : view) {
        const auto& t = view.get<const Transform>(e);
        const auto& i = view.get<const game::Interactable>(e);
        if (i.kind == game::Interactable::Kind::Terminal ||
            i.kind == game::Interactable::Kind::ElectricalShield) {
            CHECK(t.layer == layer);
        }
    }
}

static void test_wall_interactables_clear_is_layer_scoped() {
    Registry reg;
    World world;
    const LayerId layerA = 3;
    const LayerId layerB = 7;
    const unsigned seed = 0xA11CEDu;

    paint_floor_band(world, 2, 60, 5, 2, 60);

    const std::uint32_t nA = game::seed_wall_interactables(
        reg, world, layerA, seed, kLegacyWallBands, kLegacyWallBandCount);
    const std::uint32_t nB = game::seed_wall_interactables(
        reg, world, layerB, seed ^ 1u, kLegacyWallBands, kLegacyWallBandCount);
    CHECK(nA > 0);
    CHECK(nB > 0);

    // clear_layer_props only destroys entities tagged with the given layer.
    const std::uint32_t cleared = game::clear_layer_props(reg, layerA);
    CHECK(cleared == nA);
    CHECK(count_kind(reg, layerA, game::Interactable::Kind::Terminal) == 0);
    CHECK(count_kind(reg, layerA, game::Interactable::Kind::ElectricalShield) == 0);
    CHECK(count_kind(reg, layerB, game::Interactable::Kind::Terminal) +
              count_kind(reg, layerB, game::Interactable::Kind::ElectricalShield) ==
          static_cast<int>(nB));

    std::vector<vec3> emptyTerms;
    game::collect_interactable_positions(reg, layerA, game::Interactable::Kind::Terminal, emptyTerms);
    CHECK(emptyTerms.empty());
    std::vector<vec3> stillThere;
    game::collect_interactable_positions(reg, layerB, game::Interactable::Kind::Terminal, stillThere);
    game::collect_interactable_positions(reg, layerB, game::Interactable::Kind::ElectricalShield,
                                         stillThere);
    CHECK(static_cast<int>(stillThere.size()) == static_cast<int>(nB));
}


static void test_ceiling_lights_seed_and_collect() {
    // [jirnyak.md] §18 — ceiling lamps are ECS entities; lighting / HUD read
    // PropLight, never propPass.get_prop_positions(BareBulb|FloodLamp).
    // Interactable лампы НЕ несут (чистка 2026-11-07: висячий промпт снят).
    Registry reg;
    World world;
    const LayerId layer = 5;
    const unsigned seed = 0xB11B11u;

    // A ROOM, not a floating slab: a lamp needs a surface within its own reach
    // below it, so the fixture must carry a floor. Painting only the ceiling
    // used to seed lamps, which is the blame-floor defect in miniature — on the
    // torus cell(x,y,z+1) wraps, so the open sky over the town read as a ceiling
    // and came back as a flat sheet of 1538 bulbs at 255 m.
    paint_slab(world, /*x0*/2, /*x1*/80, /*z*/7, /*y0*/2, /*y1*/80);
    paint_ceiling_band(world, /*x0*/2, /*x1*/80, /*zAir*/8, /*z0*/2, /*z1*/80);

    // ГЕЙТ ПЕРЕНОСА (обе полярности): без смеси лампы не ставятся...
    CHECK(game::seed_ceiling_lights(reg, world, layer, seed, nullptr, 0) == 0);
    {
        constexpr game::DeviceBand zero[] = {
            {game::PropId::BareBulb, 0, game::LightId::BareBulb,
             game::kNoInteract}};
        CHECK(game::seed_ceiling_lights(reg, world, layer, seed, zero, 1) ==
              0);
    }
    // ...а строка каталога несёт РОВНО легаси-смесь (перенос = неизменность:
    // тот же сид обязан дать те же плафоны, что монетка).
    {
        const game::FloorSpec& sp =
            game::floor_spec(game::FloorKind::Padic);
        for (std::size_t b = 0; b < kLegacyLampMixCount; ++b) {
            CHECK(sp.ceilingLights[b].prop == kLegacyLampMix[b].prop);
            CHECK(sp.ceilingLights[b].per2000 == kLegacyLampMix[b].per2000);
            CHECK(sp.ceilingLights[b].light == kLegacyLampMix[b].light);
        }
        for (std::size_t b = kLegacyLampMixCount; b < game::kMaxDeviceBands;
             ++b)
            CHECK(sp.ceilingLights[b].per2000 == 0);
    }

    const std::uint32_t n = game::seed_ceiling_lights(
        reg, world, layer, seed, kLegacyLampMix, kLegacyLampMixCount);
    CHECK(n > 0);

    const int bulbs = count_lamps(reg, layer);
    CHECK(bulbs == static_cast<int>(n));

    // Смесь ЖИВАЯ обеими полосами — перетасовку плафонов не ловил ни один
    // тест (считалась только сумма), а это ровно то, что переносится.
    // ПАРА ПОЛОСЫ (П4а): каждый плафон несёт навес СВОЕЙ строки света —
    // модель света не несёт, и сеялка, забывшая свет полосы, дала бы тёмный
    // этаж при той же расстановке.
    {
        int nBulb = 0, nFlood = 0, paired = 0;
        for (auto e2 : reg.view<const game::PropOf, const Transform>()) {
            if (reg.get<const Transform>(e2).layer != layer) continue;
            const game::PropId id = reg.get<const game::PropOf>(e2).id;
            if (id == game::PropId::BareBulb) ++nBulb;
            else if (id == game::PropId::FloodLamp) ++nFlood;
            const game::PropLight* pl = reg.try_get<const game::PropLight>(e2);
            const game::LightId want = id == game::PropId::BareBulb
                                           ? game::LightId::BareBulb
                                           : game::LightId::FloodLamp;
            if (pl != nullptr &&
                pl->lightId == static_cast<std::uint16_t>(want))
                ++paired;
        }
        CHECK(nBulb > 0);
        CHECK(nFlood > 0);
        CHECK(nBulb + nFlood == static_cast<int>(n));
        CHECK(paired == static_cast<int>(n));
    }

    auto view = reg.view<const game::PropLight, const Transform>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        const vec3& p = view.get<const Transform>(e).pos;
        CHECK(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
        // PropPlacer origin y = yAir*kCell + 1.55; yAir=8, kCell=2 → 16+1.55=17.55
        CHECK(p.z > 16.0f && p.z < 19.0f);
        CHECK(reg.all_of<game::SubVoxelAnchor>(e));
        CHECK(reg.all_of<game::StaticPropTag>(e));
        CHECK(reg.all_of<game::PropMeshTag>(e));
        // ВИСЯЧИЙ ПРОМПТ УБИТ: лампа не кандидат фокуса — компонента нет.
        CHECK(!reg.all_of<game::Interactable>(e));
    }

    // Layer-scoped clear drops the lamps.
    CHECK(game::clear_layer_props(reg, layer) == n);
    CHECK(count_lamps(reg, layer) == 0);
}

// An overhang is not a ceiling. Same slab as above with the FLOOR removed: on a
// torus every axis wraps, so any solid mass anywhere in the column reads as
// "solid above" from the air below it. Blame's town shipped with 1538 bulbs in
// one flat plane 200 m over the street for exactly this reason — 17% of the
// floor's lamps at a single z. Delete the headroom test in seed_ceiling_lights
// and this goes red.
static void test_ceiling_lights_need_a_floor_under_them() {
    Registry reg;
    World world;
    const LayerId layer = 7;

    paint_ceiling_band(world, /*x0*/2, /*x1*/80, /*zAir*/8, /*z0*/2, /*z1*/80);
    CHECK(game::seed_ceiling_lights(reg, world, layer, 0xB11B11u,
                                     kLegacyLampMix, kLegacyLampMixCount) == 0);

    // A floor JUST out of the bulb's reach is still no floor: props.csv gives
    // BareBulb 12 m, so a slab 8 cells (16 m) under the lamp cell stays dark.
    paint_slab(world, /*x0*/2, /*x1*/80, /*z*/0, /*y0*/2, /*y1*/80);
    CHECK(game::seed_ceiling_lights(reg, world, layer, 0xB11B11u,
                                     kLegacyLampMix, kLegacyLampMixCount) == 0);

    // Inside the reach it lights up.
    paint_slab(world, /*x0*/2, /*x1*/80, /*z*/4, /*y0*/2, /*y1*/80);
    CHECK(game::seed_ceiling_lights(reg, world, layer, 0xB11B11u,
                                     kLegacyLampMix, kLegacyLampMixCount) > 0);
}

// A lamp hangs from the ceiling's REAL under-face, and its anchor must name the
// sub-layer that face lives in. Padic's storey ceiling is a sandwich: the slab
// occupies sub-layers 6..7 of the cell and 0..5 are hollow. The seeder measured
// that face for the bulb's POSITION but anchored at sub-layer 0 regardless, so
// spawn_prop's solid(cx,cy,cz, 4,4,subZ) gate threw away 123 110 of 123 156
// lamps and the floor shipped with 84 — "очень темно", owner's report.
static void test_ceiling_lights_hang_from_a_sandwich_slab() {
    Registry reg;
    World world;
    const LayerId layer = 8;
    const int zAir = 8, zCeil = 9;

    paint_slab(world, /*x0*/2, /*x1*/80, /*z*/7, /*y0*/2, /*y1*/80);
    // The ceiling cell carries matter ONLY in its top two sub-layers.
    for (int y = 2; y < 80; ++y)
        for (int x = 2; x < 80; ++x) {
            SubMask& m = world.grid().mask(x, y, zCeil);
            m.words[6] = ~std::uint64_t{0};
            m.words[7] = ~std::uint64_t{0};
            world.grid().set_cell(x, y, zCeil, kMatConcrete);
        }

    const std::uint32_t n = game::seed_ceiling_lights(
        reg, world, layer, 0x5A11Bu, kLegacyLampMix, kLegacyLampMixCount);
    CHECK(n > 0);

    for (auto e : reg.view<const game::SubVoxelAnchor, const Transform>()) {
        if (reg.get<const Transform>(e).layer != layer) continue;
        const game::SubVoxelAnchor& a = reg.get<const game::SubVoxelAnchor>(e);
        CHECK(a.cz == zCeil);
        CHECK(a.subZ == 6); // the slab's own lowest layer, not 0
        // The bulb hangs just under that face, not under the cell plane.
        const float faceM = static_cast<float>(zCeil) * kCellSize + 6.0f * (kCellSize / 8.0f);
        CHECK(std::fabs(reg.get<const Transform>(e).pos.z - (faceM - 0.14f)) < 0.01f);
    }
    (void)zAir;
}

static void test_ceiling_lights_do_not_collide_with_wall_devices() {
    // Same seed+grid: wall devices need solidBelow+wall; ceiling lamps need
    // solidAbove. A floor+ceiling sandwich must produce both families without
    // double-counting kinds.
    Registry reg;
    World world;
    const LayerId layer = 6;
    const unsigned seed = 0xCE11u;

    // Floor at y=5, air at y=6, ceiling at y=7. Wall columns on even x at y=6.
    paint_floor_band(world, 2, 70, /*zFloor*/5, 2, 70);
    // paint_floor_band already fills even-x wall columns at yAir=6; add ceiling.
    paint_ceiling_band(world, 2, 70, /*zAir*/6, 2, 70);

    const std::uint32_t nWall = game::seed_wall_interactables(
        reg, world, layer, seed, kLegacyWallBands, kLegacyWallBandCount);
    const std::uint32_t nLamp = game::seed_ceiling_lights(
        reg, world, layer, seed, kLegacyLampMix, kLegacyLampMixCount);
    CHECK(nWall > 0);
    CHECK(nLamp > 0);

    CHECK(count_kind(reg, layer, game::Interactable::Kind::Terminal) +
              count_kind(reg, layer, game::Interactable::Kind::ElectricalShield) ==
          static_cast<int>(nWall));
    CHECK(count_lamps(reg, layer) == static_cast<int>(nLamp));
}

static void test_padic_props_seed_tags_layer() {
    // [jirnyak.md] section 24 -- padic stair lamps on PlanStair lattice after
    // generate_padic_floor; solid SubVoxelAnchor (no floating bulbs).
    //
    // Сеялка модуля стала РАССТАНОВЩИКОМ (`padic_place`, строка
    // kContentPlacers): тот же обход лестничной решётки + мебель. Комнаты
    // здесь ПУСТЫЕ намеренно — проверяются именно лампы, и пустое объявление
    // даёт мебели ноль мест, то есть сцена остаётся той же, что была.
    Registry reg;
    World world;
    const LayerId layer = 4;
    const int number = 4;
    const unsigned seed = 0x0BAD1Cu;

    FloorSpec spec{};
    generate_padic_floor(world, number, spec, seed);

    game::FloorRooms noRooms;
    game::rooms_reset(noRooms);
    const std::uint32_t n = game::padic_place(game::FloorPlaceCtx{
        reg, world, noRooms, spec, layer, number, seed, /*tick=*/0});
    CHECK(n > 0u);

    auto view = reg.view<const game::PropLight, const Transform,
                         const game::SubVoxelAnchor>();
    int tagged = 0;
    int solidAnchors = 0;
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        ++tagged;
        // Лампа падика — сценография: строка таблицы на сущности, промпта нет.
        CHECK(reg.all_of<game::PropOf>(e) &&
              reg.get<game::PropOf>(e).id == game::PropId::PadicStairBulb);
        CHECK(reg.all_of<game::StaticPropTag>(e));
        const auto& a = view.get<const game::SubVoxelAnchor>(e);
        if (world.grid().solid(a.cx, a.cy, a.cz, a.subX, a.subY, a.subZ))
            ++solidAnchors;
        const auto& tr = view.get<const Transform>(e);
        CHECK(std::isfinite(tr.pos.x) && std::isfinite(tr.pos.y) &&
              std::isfinite(tr.pos.z));
    }
    CHECK(tagged == static_cast<int>(n));
    CHECK(solidAnchors == static_cast<int>(n));
    CHECK(game::clear_layer_props(reg, layer) == n);
    CHECK(count_lamps(reg, layer) == 0);
}


static void test_spawn_prop_anchor_and_detach_on_air() {
    Registry reg;
    World world;
    EventBus bus;
    bus.init();
    const LayerId layer = 2;

    // Solid support cell the prop is anchored to.
    world.grid().fill_cell(10, 4, 10, kMatConcrete);

    game::SubVoxelAnchor anchor{};
    anchor.cx = 10;
    anchor.cy = 4;
    anchor.cz = 10;
    anchor.subX = 0;
    anchor.subY = 0;
    anchor.subZ = 0;
    anchor.face = 0;

    const vec3 pos{10.5f, 5.25f, 10.5f};
    const auto e = game::spawn_prop(reg, world, pos, anchor,
                                    game::Interactable::Kind::LightBulb,
                                    game::PropFallMode::RagdollRoll,
                                    vec3{0.9f, 0.85f, 0.4f},
                                    /*meshKind*/0, layer);
    CHECK(reg.valid(e));
    // CHECK is a function-like macro: commas inside all_of<A,B> split args.
    // Probe each type on its own line.
    CHECK(reg.all_of<game::StaticPropTag>(e));
    CHECK(reg.all_of<game::SubVoxelAnchor>(e));
    CHECK(reg.all_of<Transform>(e));
    CHECK(reg.all_of<game::Interactable>(e));
    CHECK(reg.all_of<game::PropMeshTag>(e));
    CHECK(!reg.all_of<Velocity>(e));
    CHECK(!reg.all_of<RigidBody>(e)); // статик — не тело ядра до отрыва
    CHECK(!reg.all_of<game::DynamicBodyTag>(e));

    const auto& a = reg.get<game::SubVoxelAnchor>(e);
    CHECK(a.cx == 10);
    CHECK(a.cy == 4);
    CHECK(a.cz == 10);
    CHECK(reg.get<Transform>(e).layer == layer);
    CHECK(reg.get<game::Interactable>(e).kind ==
          game::Interactable::Kind::LightBulb);

    // Carve the anchor cell -> dirty list -> prop detaches into ragdoll.
    world.grid().clear_cell(10, 4, 10);
    const std::vector<std::uint32_t> dirty{
        static_cast<std::uint32_t>(macro_index(10, 4, 10))};
    bus.clear();
    game::anchor_validate_step(reg, world, layer, bus, dirty);

    CHECK(!reg.all_of<game::StaticPropTag>(e));
    CHECK(!reg.all_of<game::SubVoxelAnchor>(e));
    CHECK(reg.all_of<game::DynamicBodyTag>(e));
    CHECK(reg.all_of<Velocity>(e));
    // Инкремент 6 рагдолл-эпика: детач — тело ЯДРА, не AngularVelocity-косметика.
    CHECK(reg.all_of<RigidBody>(e));
    CHECK(reg.all_of<SelfIntegrating>(e));
    {
        const std::uint32_t n = bus.cycle_count(EventType::PropDetached);
        CHECK(n > 0u);
    }
}

// Рагдолл-эпик §8 (ragdoll.md, решение владельца 2026-08-21): линк с мировым
// якорем живёт по ЕДИНОЙ якорной системе — линк-сущность несёт SubVoxelAnchor,
// и карв опоры рвёт линк в anchor_validate_step: подвешенная цепь падает.
// Обе полярности: чужой dirty-ключ линк не трогает, смерть опоры — рвёт и
// будит стороны.
static void test_world_anchored_link_severed_by_carve() {
    Registry reg;
    World world;
    EventBus bus;
    bus.init();
    const LayerId layer = 2; // слой шара — валидатор фильтрует по нему

    // Потолок и шар на подвесе под ним.
    world.grid().fill_cell(10, 4, 10, kMatConcrete);
    Entity ball = reg.create();
    reg.emplace<Transform>(ball, Transform{vec3{21.0f, 9.0f, 18.5f}, 2});
    reg.emplace<Velocity>(ball);
    RigidBody rb;
    rb.asleep = true; // спит — разруб обязан разбудить
    reg.emplace<RigidBody>(ball, rb);

    Entity link = reg.create();
    JointLink jl;
    jl.a = ball;
    jl.b = entt::null;
    jl.anchorB = vec3{21.0f, 9.0f, 20.0f};
    jl.restLen = 1.5f;
    reg.emplace<JointLink>(link, jl);
    game::SubVoxelAnchor sva{};
    sva.cx = 10; sva.cy = 4; sva.cz = 10;
    sva.subX = 4; sva.subY = 4; sva.subZ = 0;
    sva.face = anchor_face_pack(2, -1); // нижняя грань потолка
    reg.emplace<game::SubVoxelAnchor>(link, sva);

    // Полярность 1: dirty ЧУЖОЙ клетки — линк жив.
    const std::vector<std::uint32_t> dirtyOther{
        static_cast<std::uint32_t>(macro_index(11, 4, 10))};
    game::anchor_validate_step(reg, world, layer, bus, dirtyOther);
    CHECK(reg.valid(link));

    // Полярность 2: опора выкарвлена — линк уничтожен, шар разбужен.
    world.grid().clear_cell(10, 4, 10);
    const std::vector<std::uint32_t> dirty{
        static_cast<std::uint32_t>(macro_index(10, 4, 10))};
    game::anchor_validate_step(reg, world, layer, bus, dirty);
    CHECK(!reg.valid(link));
    CHECK(!reg.get<RigidBody>(ball).asleep);
}

// Инкремент 3 якорного эпика (anchor-unify.md): проба живости — КОЛОНКА
// субвокселей у грани крепления, не один бит. Обе полярности одним тестом
// (закон run-the-mutation): чужой бит клетки НЕ роняет вещь, смерть колонки
// под точкой крепления — роняет.
static void test_anchor_column_probe_both_polarities() {
    Registry reg;
    World world;
    EventBus bus;
    bus.init();
    const LayerId layer = 2;

    // Полная бетонная клетка потолка; лампа висит под нижней гранью, точка
    // крепления — центр (4,4), как её пишет seed_ceiling_lights.
    world.grid().fill_cell(10, 4, 10, kMatConcrete);
    game::SubVoxelAnchor anchor{};
    anchor.cx = 10;
    anchor.cy = 4;
    anchor.cz = 10;
    anchor.subX = 4;
    anchor.subY = 4;
    anchor.subZ = 0;
    anchor.face = anchor_face_pack(2, -1); // нижняя грань потолка

    const auto e = game::spawn_prop(reg, world, vec3{21.0f, 9.0f, 19.8f}, anchor,
                                    game::Interactable::Kind::LightBulb,
                                    game::PropFallMode::RagdollRoll,
                                    vec3{0.9f, 0.85f, 0.4f},
                                    /*meshKind*/0, layer);
    CHECK(reg.valid(e));
    CHECK(reg.all_of<game::StaticPropTag>(e));

    const std::vector<std::uint32_t> dirty{
        static_cast<std::uint32_t>(macro_index(10, 4, 10))};

    // Полярность 1: выкарван ЧУЖОЙ угол клетки — колонка крепления цела,
    // вещь обязана висеть (прежний побитовый тест тут не менялся, но колонка
    // переживает и смерть самого бита (4,4,0), пока над ним есть материя).
    world.grid().mask(10, 4, 10).clear(sub_bit(0, 0, 7));
    world.grid().mask(10, 4, 10).clear(sub_bit(4, 4, 0));
    bus.clear();
    game::anchor_validate_step(reg, world, layer, bus, dirty);
    CHECK(reg.all_of<game::StaticPropTag>(e));
    CHECK(reg.all_of<game::SubVoxelAnchor>(e));

    // Полярность 2: умерла ВСЯ колонка 2×2 у грани крепления (окно {4,5}²
    // сквозь все 8 слоёв) — клетка ещё на 87% полна, но вещь держаться не на
    // чем: обязана отвалиться. Ровно кейс владельца с проводами 2026-08-05.
    for (int sz = 0; sz < kSubDim; ++sz)
        for (int sy = 4; sy <= 5; ++sy)
            for (int sx = 4; sx <= 5; ++sx)
                world.grid().mask(10, 4, 10).clear(sub_bit(sx, sy, sz));
    bus.clear();
    game::anchor_validate_step(reg, world, layer, bus, dirty);
    CHECK(!reg.all_of<game::StaticPropTag>(e));
    CHECK(reg.all_of<game::DynamicBodyTag>(e));
    CHECK(bus.cycle_count(EventType::PropDetached) > 0u);
}

static void test_anchor_validate_skips_solid_support() {
    Registry reg;
    World world;
    EventBus bus;
    bus.init();
    const LayerId layer = 1;

    world.grid().fill_cell(3, 2, 3, kMatConcrete);

    game::SubVoxelAnchor anchor{};
    anchor.cx = 3;
    anchor.cy = 2;
    anchor.cz = 3;

    const auto e = game::spawn_prop(reg, world, vec3{3.5f, 3.25f, 3.5f}, anchor,
                                    game::Interactable::Kind::Terminal,
                                    game::PropFallMode::SimpleFall,
                                    vec3{0.5f, 0.5f, 0.5f},
                                    /*meshKind*/0, layer);
    CHECK(reg.valid(e));
    CHECK(reg.all_of<game::StaticPropTag>(e));
    CHECK(reg.all_of<game::SubVoxelAnchor>(e));

    // Dirty the cell but leave it solid -- prop stays anchored.
    const std::vector<std::uint32_t> dirty{
        static_cast<std::uint32_t>(macro_index(3, 2, 3))};
    bus.clear();
    game::anchor_validate_step(reg, world, layer, bus, dirty);
    CHECK(reg.all_of<game::StaticPropTag>(e));
    CHECK(reg.all_of<game::SubVoxelAnchor>(e));
    CHECK(!reg.all_of<Velocity>(e));
    {
        const std::uint32_t n = bus.cycle_count(EventType::PropDetached);
        CHECK(n == 0u);
    }
}

// КАДР ТЕЛА (CANON S28.3, И1а эпика тел): труп раскладывается в кадре тела —
// верх ПРОТИВ гравитации слоя, перёд по взгляду, — а не по мировым осям. До
// этого сборка клала голову вдоль мировой +Z при любой гравитации. Мерим то,
// что увидит глаз: самая «верхняя» часть лежит над корнем на долю роста
// головы, самая «нижняя» — под ним на долю ног, ВДОЛЬ ОСИ ПРОТИВ ГРАВИТАЦИИ;
// поперёк кадра ничто не вылезает за силуэт; оси корня — оси кадра.
// Мутация «кадр = мировые оси» — красная на пяти гравитациях из шести.
static void test_corpse_lays_out_in_its_frame() {
    const GravityRegime regimes[6] = {
        GravityRegime::NegX, GravityRegime::PosX, GravityRegime::NegY,
        GravityRegime::PosY, GravityRegime::NegZ, GravityRegime::PosZ};
    const game::FormDef& fd = game::form_def(game::FormId::Humanoid);
    float ozMax = -1.0f, ozMin = 1.0f;
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        ozMax = std::max(ozMax, game::kFormSegs[fd.first + i].oz);
        ozMin = std::min(ozMin, game::kFormSegs[fd.first + i].oz);
    }
    for (const GravityRegime r : regimes) {
        LevelStack stack;
        const LayerId g = stack.push_layer();
        World& w = stack.layer(g);
        w.gravity().regime = r;
        const GravityFrame gf = steer_frame_of(&w.gravity());
        const vec3 up = regime_up(r);
        // Силуэт высок вдоль оси гравитации — так его положит воплощение в
        // этом кадре; взгляд — вдоль второй касательной (не та ось, что по
        // умолчанию).
        vec3 half{0.4f, 0.4f, 0.4f};
        if (gf.axis == 0) half.x = 0.9f;
        else if (gf.axis == 1) half.y = 0.9f;
        else half.z = 0.9f;
        vec3 look{0.0f, 0.0f, 0.0f};
        if (gf.tanB == 0) look.x = 1.0f;
        else if (gf.tanB == 1) look.y = 1.0f;
        else look.z = 1.0f;
        const float H = 1.8f, W = 0.8f;

        Registry reg;
        const vec3 c{10.5f * kCellSize, 10.5f * kCellSize, 10.5f * kCellSize};
        Entity root = reg.create();
        reg.emplace<Transform>(root, Transform{c, g});
        reg.emplace<Velocity>(root);
        reg.emplace<AABB>(root, AABB{half});
        game::spawn_form_segments(reg, root, game::FormId::Humanoid, half,
                                  70.0f, game::kFleshRestitution,
                                  game::kFleshFriction, gf, look);
        float upMax = -9.0f, upMin = 9.0f, sideMax = 0.0f;
        auto take = [&](Entity e) {
            const vec3 off = reg.get<Transform>(e).pos - c;
            const float a = dot(off, up);
            upMax = std::max(upMax, a);
            upMin = std::min(upMin, a);
            sideMax = std::max(sideMax, length(off - up * a));
        };
        take(root);
        for (auto e : reg.view<game::BodySegment, Transform, RigidBody>())
            take(e);
        CHECK(std::fabs(upMax - ozMax * H) < 1e-3f); // голова над тазом
        CHECK(std::fabs(upMin - ozMin * H) < 1e-3f); // ноги под ним
        CHECK(sideMax <= 0.5f * W);                  // поперёк — в силуэте
        const vec3 rootUp =
            quat_rotate(reg.get<RigidBody>(root).q, vec3{0.0f, 0.0f, 1.0f});
        const vec3 rootFwd =
            quat_rotate(reg.get<RigidBody>(root).q, vec3{1.0f, 0.0f, 0.0f});
        CHECK(length(rootUp - up) < 1e-4f);   // ось роста корня — верх кадра
        CHECK(length(rootFwd - look) < 1e-4f); // перёд корня — взгляд
    }
}

// ЖИВОЕ ТЕЛО РИСУЕТСЯ ЧАСТЯМИ (CANON S28.3, И2 эпика тел). Проход позы
// `body_parts_step` пишет живому телу с планом позу покоя его формы в кадре
// тела — верх против гравитации слоя, перёд по `Look`, — а рендер её только
// читает. Мерим то, что увидит глаз, и то, что обещает канон:
//   * шесть гравитаций: голова над тазом, ноги под ним на доли роста ВДОЛЬ
//     оси против гравитации, поперёк — в силуэте, оси корня — оси кадра;
//   * ОДНА ПОЗА: труп, собранный из этого тела, рождается РОВНО там, где
//     только что рисовался живой (И4 начнёт отсюда — со скоростями);
//   * смена водителя снимает живую позу, и проход её мёртвому не вернёт;
//   * носитель камеры позы не получает (вид от первого лица — И6).
static void test_living_body_poses_in_parts() {
    const GravityRegime regimes[6] = {
        GravityRegime::NegX, GravityRegime::PosX, GravityRegime::NegY,
        GravityRegime::PosY, GravityRegime::NegZ, GravityRegime::PosZ};
    const game::FormDef& fd = game::form_def(game::FormId::Humanoid);
    float ozMax = -1.0f, ozMin = 1.0f;
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        ozMax = std::max(ozMax, game::kFormSegs[fd.first + i].oz);
        ozMin = std::min(ozMin, game::kFormSegs[fd.first + i].oz);
    }
    for (const GravityRegime r : regimes) {
        LevelStack stack;
        const LayerId g = stack.push_layer();
        World& w = stack.layer(g);
        w.gravity().regime = r;
        const GravityFrame gf = steer_frame_of(&w.gravity());
        const vec3 up = regime_up(r);
        vec3 half{0.4f, 0.4f, 0.4f};
        if (gf.axis == 0) half.x = 0.9f;
        else if (gf.axis == 1) half.y = 0.9f;
        else half.z = 0.9f;
        vec3 look{0.0f, 0.0f, 0.0f};
        if (gf.tanB == 0) look.x = 1.0f;
        else if (gf.tanB == 1) look.y = 1.0f;
        else look.z = 1.0f;
        const float H = 1.8f, W = 0.8f;

        Registry reg;
        const vec3 c{10.5f * kCellSize, 10.5f * kCellSize, 10.5f * kCellSize};
        Entity body = reg.create();
        reg.emplace<Transform>(body, Transform{c, g});
        reg.emplace<Velocity>(body);
        reg.emplace<AABB>(body, AABB{half});
        reg.emplace<game::Look>(body, game::Look{look});
        reg.emplace<game::BodyPlan>(body);
        // Носитель камеры с тем же планом — позы не получает.
        Entity viewer = reg.create();
        reg.emplace<Transform>(viewer, Transform{c, g});
        reg.emplace<AABB>(viewer, AABB{half});
        reg.emplace<game::BodyPlan>(viewer);
        reg.emplace<CameraTag>(viewer);

        const game::BodyPoseTick t = game::body_parts_step(reg, stack, g);
        CHECK(t.posed == 1u);
        CHECK(!reg.all_of<BodyParts>(viewer));
        const BodyParts* bp = reg.try_get<BodyParts>(body);
        CHECK(bp != nullptr && bp->count == fd.count);
        if (bp == nullptr || bp->count != fd.count) continue;

        float upMax = -9.0f, upMin = 9.0f, sideMax = 0.0f;
        for (std::uint8_t i = 0; i < bp->count; ++i) {
            const vec3 off = bp->part[i].pos - c;
            const float a = dot(off, up);
            upMax = std::max(upMax, a);
            upMin = std::min(upMin, a);
            sideMax = std::max(sideMax, length(off - up * a));
        }
        CHECK(std::fabs(upMax - ozMax * H) < 1e-3f); // голова над тазом
        CHECK(std::fabs(upMin - ozMin * H) < 1e-3f); // ноги под ним
        CHECK(sideMax <= 0.5f * W);                  // поперёк — в силуэте
        const quat q0 = bp->part[0].q;
        CHECK(length(quat_rotate(q0, vec3{0.0f, 0.0f, 1.0f}) - up) < 1e-4f);
        CHECK(length(quat_rotate(q0, vec3{1.0f, 0.0f, 0.0f}) - look) < 1e-4f);

        // ОДНА ПОЗА: смерть собирает труп из того же тела — части рождаются
        // там, где живой рисовался. Порядок сущностей сегментов есть порядок
        // строк формы (свежий реестр выдаёт возрастающие id).
        const BodyParts living = *bp;
        game::spawn_form_segments(reg, body, game::FormId::Humanoid, half,
                                  70.0f, game::kFleshRestitution,
                                  game::kFleshFriction, gf, look);
        std::vector<Entity> segs;
        for (auto e : reg.view<game::BodySegment, RigidBody>())
            segs.push_back(e);
        std::sort(segs.begin(), segs.end(), [](Entity x, Entity y) {
            return entt::to_integral(x) < entt::to_integral(y);
        });
        float drift = length(reg.get<Transform>(body).pos - living.part[0].pos);
        for (std::size_t k = 0; k < segs.size() && k + 1 < living.count; ++k)
            drift = std::max(drift, length(reg.get<Transform>(segs[k]).pos -
                                           living.part[k + 1].pos));
        CHECK(segs.size() + 1u == living.count);
        CHECK(drift < 1e-4f);
        // Смена водителя сняла живую позу, и мёртвому проход её не вернёт.
        CHECK(!reg.all_of<BodyParts>(body));
        reg.emplace<game::Corpse>(body);
        game::body_parts_step(reg, stack, g);
        CHECK(!reg.all_of<BodyParts>(body));
    }
}

// МЕШ ЧАСТИ — ИЗ ВИДА ТЕЛА (И5б-2, bodies.md «Одна система мешей»). Вид —
// функция записи (`appearance_of`): силуэт выбирает строка
// data/silhouettes.csv по полу. Проход позы рисует часть мешем силуэта ТОГО
// ЖЕ плана, а без вида — примитивом строки плана (вечный фолбэк S28.5):
//   * мужчина и женщина получают РАЗНЫЕ силуэты, каждый — свой подряд мешей;
//   * незаданный пол — силуэта нет (строки «любой» в таблице нет);
//   * без `Appearance` части — бокс и сфера головы, как до И5.
static void test_body_parts_mesh_from_appearance() {
    const std::uint8_t sm = game::silhouette_for_sex(game::SexMale);
    const std::uint8_t sf = game::silhouette_for_sex(game::SexFemale);
    CHECK(sm < game::kSilhouetteCount && sf < game::kSilhouetteCount);
    CHECK(sm != sf);
    CHECK(game::silhouette_for_sex(game::SexUnset) == kNoSilhouette);
    CHECK(game::appearance_of(game::SexFemale, 30, 0, 7u).silhouette == sf);

    LevelStack stack;
    const LayerId g = stack.push_layer();
    const game::FormDef& fd = game::form_def(game::FormId::Humanoid);
    auto pose_of = [&](const Appearance* ap) {
        Registry reg;
        Entity body = reg.create();
        reg.emplace<Transform>(body, Transform{vec3{21.0f, 21.0f, 21.0f}, g});
        reg.emplace<Velocity>(body);
        reg.emplace<AABB>(body, AABB{vec3{0.4f, 0.4f, 0.9f}});
        reg.emplace<game::BodyPlan>(body);
        if (ap != nullptr) reg.emplace<Appearance>(body, *ap);
        game::body_parts_step(reg, stack, g);
        const BodyParts* bp = reg.try_get<BodyParts>(body);
        return bp != nullptr ? *bp : BodyParts{};
    };

    for (const std::uint8_t s : {sm, sf}) {
        const Appearance ap{s};
        const BodyParts bp = pose_of(&ap);
        CHECK(bp.count == fd.count);
        const game::SilhouetteDef& sd = game::kSilhouettes[s];
        CHECK(sd.planForm == game::FormId::Humanoid);
        bool own = bp.count == fd.count;
        for (std::uint8_t i = 0; i < bp.count; ++i)
            own = own && bp.part[i].mesh == sd.firstMesh + i &&
                  bp.part[i].mesh >= kMeshProceduralCount &&
                  bp.part[i].mesh < kMeshCount;
        CHECK(own);
    }
    // Без вида и с видом «нет силуэта» — примитивы строки плана.
    const Appearance none{};
    for (const Appearance* ap : {static_cast<const Appearance*>(nullptr), &none}) {
        const BodyParts bp = pose_of(ap);
        bool prim = bp.count == fd.count;
        for (std::uint8_t i = 0; i < bp.count; ++i)
            prim = prim && bp.part[i].mesh ==
                               (game::kFormSegs[fd.first + i].prim ==
                                        game::FormPrim::Sphere
                                    ? kMeshSphere
                                    : kMeshBox);
        CHECK(prim);
    }
}

// ВИД — ФУНКЦИЯ ЗАПИСИ, ВЫБОР — СТРОКАМИ (И5в+г, CANON S28.8). Таблица
// data/look_rules.csv обязана повторять look_of генератора моделей: сверка
// вне дерева (20 800 записей: пол × 13 возрастов × 2 фракции × 400 id) — 0
// расхождений; здесь — эталонные записи, снятые с генератора, и хеш
// hash01(a, b, 0, 4242) бит-в-бит. Житель с id k в игре = превью с id k.
static void test_appearance_matches_generator() {
    CHECK(static_cast<int>(game::look_hash01(1u, 1u) * 65535.0 + 0.5) == 48908);
    CHECK(static_cast<int>(game::look_hash01(12345u, 20u) * 65535.0 + 0.5) == 8688);
    CHECK(static_cast<int>(game::look_hash01(999u, 3u) * 65535.0 + 0.5) == 60753);
    CHECK(static_cast<int>(game::look_hash01(4000000000u, 52u) * 65535.0 + 0.5) ==
          10416);
    auto layer_named = [](const char* kind, std::uint8_t sil, const char* layout,
                          const char* name) -> std::uint16_t {
        for (std::uint16_t i = 0; i < game::kBodyAtlasLayers; ++i) {
            const game::LookRowDef& r = game::kLookRows[i];
            if (r.silhouette == sil && std::strcmp(r.kind, kind) == 0 &&
                std::strcmp(r.name, name) == 0 &&
                (layout == nullptr || std::strcmp(r.layout, layout) == 0))
                return r.layer;
        }
        return 0;
    };
    auto head_mesh = [](std::uint8_t sil, const char* layout) -> std::uint16_t {
        for (std::uint16_t v = 0; v < game::kSegVariantCount; ++v)
            if (game::kSegVariants[v].silhouette == sil &&
                std::strcmp(game::kSegVariants[v].layout, layout) == 0)
                return game::kSegVariants[v].mesh;
        return kMeshNone; // раскладка названа именем сегмента — меш сегмента
    };
    struct Golden {
        std::uint8_t sex, age, faction;
        std::uint32_t id;
        const char *outfit, *hair, *head;
    };
    // Сняты с look_of генератора (build_models.py) — Citizens 0, Liquidators 1.
    const Golden golden[] = {
        {game::SexMale, 30, 0, 1u, "m_shirt", "m_long", "head"},
        {game::SexMale, 50, 1, 2u, "m_work", "m_short", "head_round"},
        {game::SexFemale, 20, 0, 3u, "f_cardigan", "f_bob", "head"},
        {game::SexFemale, 60, 1, 4u, "f_cardigan", "f_curls", "head_bun"},
        {game::SexMale, 10, 0, 5u, "m_shirt", "m_long", "head_round"},
        {game::SexFemale, 40, 0, 77u, "f_cardigan", "f_perm", "head"},
        {game::SexMale, 45, 1, 123u, "m_work", "m_short", "head"},
        {game::SexFemale, 30, 1, 999u, "f_work", "f_curls", "head_bun"},
    };
    int same = 0;
    for (const Golden& gd : golden) {
        const Appearance a = game::appearance_of(gd.sex, gd.age, gd.faction, gd.id);
        const std::uint8_t sil = game::silhouette_for_sex(gd.sex);
        if (a.silhouette == sil &&
            a.outfitLayer == layer_named("outfit", sil, "body", gd.outfit) &&
            a.hairLayer == layer_named("hair", sil, gd.head, gd.hair) &&
            a.headMesh == head_mesh(sil, gd.head) && a.outfitLayer != 0 &&
            a.hairLayer != 0)
            ++same;
    }
    CHECK(same == static_cast<int>(sizeof(golden) / sizeof(golden[0])));
    // Закон строк, а не одна запись: кудри у женщины — всегда голова с
    // пучком (`with`), ребёнок-гражданский рабочую форму не носит (возраст),
    // ликвидатор носит её чаще всех (8 из 9.5 по весу).
    const std::uint8_t sf = game::silhouette_for_sex(game::SexFemale);
    const std::uint8_t sm = game::silhouette_for_sex(game::SexMale);
    const std::uint16_t curlsOnBun = layer_named("hair", sf, "head_bun", "f_curls");
    const std::uint16_t curlsOnHead = layer_named("hair", sf, "head", "f_curls");
    const std::uint16_t workM = layer_named("outfit", sm, "body", "m_work");
    int curls = 0, curlsBun = 0, kidWork = 0, liqWork = 0;
    for (std::uint32_t id = 0; id < 1000u; ++id) {
        const Appearance f = game::appearance_of(game::SexFemale, 50, 0, id);
        if (f.hairLayer == curlsOnBun || f.hairLayer == curlsOnHead) ++curls;
        if (f.hairLayer == curlsOnBun) ++curlsBun;
        if (game::appearance_of(game::SexMale, 12, 0, id).outfitLayer == workM)
            ++kidWork;
        if (game::appearance_of(game::SexMale, 30, 1, id).outfitLayer == workM)
            ++liqWork;
    }
    CHECK(curls > 0 && curls == curlsBun);
    CHECK(kidWork == 0);
    CHECK(liqWork > 750); // 8 / 9.5 ≈ 84 %
    printf("[look] кудри %d (все на пучке), детей в рабочем %d, ликвидаторов в "
           "рабочем %d из 1000\n", curls, kidWork, liqWork);
}

// МОСТ МЕША В ЯДРО (И5б-3, владелец 2026-12-01 «полями»): дверь рождения
// тела пишет номер меша в `Renderable::mesh`, сборщик рисует им:
//   * сорванный проп и брошенная граната — формой СТРОКИ пропа (бочка —
//     цилиндр, не куб; граната — цилиндр, не эллипсоид по AABB);
//   * труп — частями той же модели, что ходила (силуэт `Appearance` корня),
//     а без вида — формой физики (kMeshNone), как прежде;
//   * сейв трупа (v13) везёт силуэт: сбор пишет, восстановление возвращает
//     вид корню до сборки частей.
static void test_renderable_mesh_bridge() {
    const std::uint8_t sf = game::silhouette_for_sex(game::SexFemale);
    const game::SilhouetteDef& sd = game::kSilhouettes[sf];
    {
        Registry reg;
        World world;
        world.grid().fill_cell(14, 6, 14, kMatConcrete);
        game::SubVoxelAnchor anchor{};
        anchor.cx = 14; anchor.cy = 6; anchor.cz = 14;
        anchor.subX = 4; anchor.subY = 4; anchor.subZ = 4;
        const vec3 pos{14.5f * kCellSize, 6.5f * kCellSize, 14.5f * kCellSize};
        const Entity barrel = game::spawn_prop_from_id(
            reg, world, pos, anchor, game::PropId::FuelBarrel, 3);
        CHECK(reg.valid(barrel) && reg.all_of<Renderable>(barrel) &&
              reg.get<Renderable>(barrel).mesh ==
                  game::prop_def(game::PropId::FuelBarrel).shape);
        const Entity gr = game::spawn_grenade(
            reg, 3, pos, vec3{1.0f, 0.0f, 0.0f}, game::PropId::Grenade, 10000,
            entt::null, 3000, 0);
        CHECK(reg.valid(gr) && reg.all_of<Renderable>(gr) &&
              reg.get<Renderable>(gr).mesh ==
                  game::prop_def(game::PropId::Grenade).shape);
    }
    LevelStack stack;
    const LayerId g = stack.push_layer();
    const GravityFrame gf = steer_frame_of(&stack.layer(g).gravity());
    const vec3 half{0.4f, 0.4f, 0.9f};
    const vec3 c{21.0f, 21.0f, 21.0f};
    auto segments_of = [](Registry& reg) {
        std::vector<Entity> segs;
        for (auto e : reg.view<game::BodySegment, Renderable>()) segs.push_back(e);
        std::sort(segs.begin(), segs.end(), [](Entity x, Entity y) {
            return entt::to_integral(x) < entt::to_integral(y);
        });
        return segs;
    };
    for (const bool withLook : {true, false}) {
        Registry reg;
        const Entity root = reg.create();
        reg.emplace<Transform>(root, Transform{c, g});
        reg.emplace<Velocity>(root);
        reg.emplace<AABB>(root, AABB{half});
        reg.emplace<Renderable>(root, Renderable{vec3{0.3f, 0.25f, 0.25f}});
        if (withLook) reg.emplace<Appearance>(root, Appearance{sf});
        game::spawn_form_segments(reg, root, game::FormId::Humanoid, half,
                                  70.0f, game::kFleshRestitution,
                                  game::kFleshFriction, gf,
                                  vec3{1.0f, 0.0f, 0.0f});
        const std::vector<Entity> segs = segments_of(reg);
        CHECK(segs.size() + 1u == sd.segCount);
        bool ok = reg.get<Renderable>(root).mesh ==
                  (withLook ? sd.firstMesh : kMeshNone);
        for (std::size_t k = 0; k < segs.size(); ++k)
            ok = ok && reg.get<Renderable>(segs[k]).mesh ==
                           (withLook ? sd.firstMesh + k + 1u : kMeshNone);
        CHECK(ok);
    }
    {
        // Сбор пишет силуэт трупа в запись, восстановление возвращает вид.
        Registry reg;
        const Entity body = reg.create();
        reg.emplace<Transform>(body, Transform{c, g});
        game::Corpse corpse;
        corpse.bodyHalf = half;
        reg.emplace<game::Corpse>(body, corpse);
        const Appearance worn = game::appearance_of(game::SexFemale, 40, 1, 12345u);
        reg.emplace<Appearance>(body, worn);
        game::FloorEntityState ents;
        game::gather_floor_entities(reg, g, 3, ents);
        CHECK(ents.corpses.size() == 1u && ents.corpses[0].lookSex == worn.sex &&
              ents.corpses[0].lookAge == worn.age &&
              ents.corpses[0].lookFaction == worn.faction &&
              ents.corpses[0].lookSeed == worn.seed);
        if (ents.corpses.size() != 1u) return;
        Registry reg2;
        CHECK(game::spawn_corpse_records(reg2, g, 3, ents.corpses.data(), 1u,
                                         gf) == 1u);
        Entity root = entt::null;
        for (auto e : reg2.view<game::Corpse>()) root = e;
        // Вид пересчитан из входов — тот же наряд, причёска и голова.
        CHECK(reg2.valid(root) && reg2.all_of<Appearance>(root) &&
              reg2.get<Appearance>(root).silhouette == sf &&
              reg2.get<Appearance>(root).outfitLayer == worn.outfitLayer &&
              reg2.get<Appearance>(root).hairLayer == worn.hairLayer &&
              reg2.get<Appearance>(root).headMesh == worn.headMesh &&
              reg2.get<Renderable>(root).mesh == sd.firstMesh &&
              reg2.get<Renderable>(root).layer == worn.outfitLayer);
        const std::vector<Entity> segs = segments_of(reg2);
        bool ok = segs.size() + 1u == sd.segCount;
        for (std::size_t k = 0; k < segs.size(); ++k)
            ok = ok && reg2.get<Renderable>(segs[k]).mesh ==
                           game::body_part_mesh(worn, static_cast<std::uint16_t>(k + 1)) &&
                 reg2.get<Renderable>(segs[k]).layer ==
                     game::body_part_layer(worn, static_cast<std::uint16_t>(k + 1)) &&
                 reg2.all_of<Appearance>(segs[k]);
        CHECK(ok);
    }
}

// ПОХОДКА (CANON S28.3, И3а): поза живого — чистая функция состояния.
// Меряем то, что увидит глаз, и то, что обещает вывод угла:
//   * стоящее и летящее тело — РОВНО поза покоя (та же, что у трупа);
//   * на четверти цикла ноги разведены в противофазе на θmax =
//     asin(½·kStepStrideOfHeight / длина ноги) — угол выведен, не назначен;
//     рука машет против ноги своей стороны;
//   * точки сустава у родителя и у части совпадают — прямая кинематика
//     по дереву формы не рвёт тело;
//   * одометр идёт только на опоре и не у трупа.
// Две гравитации (−Z и боковая +X): ось «лево» и «вверх» — из кадра тела.
static void test_gait_swings_limbs() {
    const game::FormDef& fd = game::form_def(game::FormId::Humanoid);
    float legLen = 0.0f;
    for (std::uint16_t i = 0; i < fd.count; ++i)
        if (game::kFormSegs[fd.first + i].partRole == game::FormRole::Leg)
            legLen = 2.0f * game::kFormSegs[fd.first + i].sz;
    const float thetaMax =
        std::asin(0.5f * game::kStepStrideOfHeight / legLen);
    CHECK(std::fabs(game::gait_swing_max(game::FormId::Humanoid) - thetaMax) <
          1e-6f);
    CHECK(thetaMax > 0.2f && thetaMax < 0.4f); // ~17°: шаг, а не мах ногой

    const GravityRegime regimes[2] = {GravityRegime::NegZ, GravityRegime::PosX};
    for (const GravityRegime r : regimes) {
        LevelStack stack;
        const LayerId g = stack.push_layer();
        World& w = stack.layer(g);
        w.gravity().regime = r;
        const GravityFrame gf = steer_frame_of(&w.gravity());
        const vec3 up = regime_up(r);
        vec3 half{0.4f, 0.4f, 0.4f};
        if (gf.axis == 0) half.x = 0.9f;
        else if (gf.axis == 1) half.y = 0.9f;
        else half.z = 0.9f;
        vec3 look{0.0f, 0.0f, 0.0f};
        if (gf.tanA == 0) look.x = 1.0f;
        else if (gf.tanA == 1) look.y = 1.0f;
        else look.z = 1.0f;
        const game::BodyFrame frame = game::body_frame(gf, look);
        const game::BodyScale scale = game::body_scale(gf, half);

        Registry reg;
        const vec3 c{10.5f * kCellSize, 10.5f * kCellSize, 10.5f * kCellSize};
        Entity body = reg.create();
        reg.emplace<Transform>(body, Transform{c, g});
        reg.emplace<Velocity>(body);
        reg.emplace<AABB>(body, AABB{half});
        reg.emplace<game::Look>(body, game::Look{look});
        reg.emplace<game::BodyPlan>(body);
        reg.emplace<GravityAffected>(body, GravityAffected{1.0f, true});
        const float stride = game::kStepStrideOfHeight * scale.H;
        reg.emplace<game::Gait>(body, game::Gait{0.25f * 2.0f * stride});

        game::PartPose rest[game::kMaxFormSegs];
        game::form_rest_pose(game::FormId::Humanoid, scale, frame, c, rest);
        auto off_rest = [&](const BodyParts& bp) {
            float d = 0.0f;
            for (std::uint8_t i = 0; i < bp.count; ++i)
                d = std::max(d, length(bp.part[i].pos - rest[i].pos));
            return d;
        };

        // Стоит: поза покоя ровно.
        game::body_parts_step(reg, stack, g);
        CHECK(off_rest(reg.get<BodyParts>(body)) < 1e-5f);

        // Идёт пешей скоростью, фаза — четверть цикла (sin = 1).
        reg.get<Velocity>(body).v = look * game::kWalkSpeedMps;
        game::body_parts_step(reg, stack, g);
        const BodyParts& bp = reg.get<BodyParts>(body);
        int lLeg = -1, rLeg = -1, lArm = -1;
        for (std::uint16_t i = 0; i < fd.count; ++i) {
            const game::FormSegDef& sd = game::kFormSegs[fd.first + i];
            if (sd.partRole == game::FormRole::Leg) (sd.jy > 0 ? lLeg : rLeg) = i;
            if (sd.partRole == game::FormRole::Arm && sd.jy > 0) lArm = i;
        }
        CHECK(lLeg >= 0 && rLeg >= 0 && lArm >= 0);
        if (lLeg < 0 || rLeg < 0 || lArm < 0) continue;
        auto tilt = [&](int i) { // угол оси части от вертикали кадра
            const vec3 ax = quat_rotate(bp.part[i].q, vec3{0.0f, 0.0f, 1.0f});
            return std::acos(std::min(1.0f, std::fabs(dot(ax, up))));
        };
        auto fore = [&](int i) { // вынос центра части вперёд от покоя
            return dot(bp.part[i].pos - rest[i].pos, frame.fwd);
        };
        CHECK(std::fabs(tilt(lLeg) - thetaMax) < 1e-3f);
        CHECK(std::fabs(tilt(rLeg) - thetaMax) < 1e-3f);
        CHECK(fore(lLeg) * fore(rLeg) < 0.0f);  // ноги в противофазе
        CHECK(fore(lArm) * fore(lLeg) < 0.0f);  // рука против своей ноги
        // Суставы не рвутся: точка сустава у родителя и у части совпадает.
        float gap = 0.0f;
        for (std::uint16_t i = 1; i < fd.count; ++i) {
            const game::PartJoint pj =
                game::form_part_joint(game::FormId::Humanoid, scale, i);
            const std::uint8_t par = game::kFormSegs[fd.first + i].parent;
            const vec3 a = bp.part[i].pos + quat_rotate(bp.part[i].q, pj.inPart);
            const vec3 b =
                bp.part[par].pos + quat_rotate(bp.part[par].q, pj.inParent);
            gap = std::max(gap, length(a - b));
        }
        CHECK(gap < 1e-4f);

        // В воздухе ноги не идут: та же скорость без опоры — поза покоя.
        reg.get<GravityAffected>(body).grounded = false;
        game::body_parts_step(reg, stack, g);
        CHECK(off_rest(reg.get<BodyParts>(body)) < 1e-5f);

        // Одометр: только на опоре, только у живого.
        const float m0 = reg.get<game::Gait>(body).metres;
        game::gait_step(reg, stack, g, kSimDt);
        CHECK(reg.get<game::Gait>(body).metres == m0);
        reg.get<GravityAffected>(body).grounded = true;
        game::gait_step(reg, stack, g, kSimDt);
        CHECK(std::fabs(reg.get<game::Gait>(body).metres - m0 -
                        game::kWalkSpeedMps * kSimDt) < 1e-5f);
        reg.emplace<game::Corpse>(body);
        const float m1 = reg.get<game::Gait>(body).metres;
        game::gait_step(reg, stack, g, kSimDt);
        CHECK(reg.get<game::Gait>(body).metres == m1);
    }
}

// ПОЗЫ ГЛАГОЛОВ И ДЕЙСТВИЙ (CANON S28.4, И3в): `acting_phase_e3` (0..1000)
// ведёт процедурную позу по глаголу/действию без отрыва шарниров, без NaN,
// с гладкой огибающей на краях окна и возвратом в позу покоя после конца.
static void test_acting_verb_poses() {
    const game::FormDef& fd = game::form_def(game::FormId::Humanoid);
    int torsoIdx = -1, headIdx = -1, armL = -1, armR = -1;
    for (std::uint16_t i = 0; i < fd.count; ++i) {
        const game::FormSegDef& sd = game::kFormSegs[fd.first + i];
        if (sd.partRole == game::FormRole::Torso) torsoIdx = i;
        if (sd.partRole == game::FormRole::Head) headIdx = i;
        if (sd.partRole == game::FormRole::Arm) (sd.jy > 0 ? armL : armR) = i;
    }
    CHECK(torsoIdx >= 0 && headIdx >= 0 && armL >= 0 && armR >= 0);
    if (torsoIdx < 0 || headIdx < 0 || armL < 0 || armR < 0) return;

    const GravityRegime regimes[2] = {GravityRegime::NegZ, GravityRegime::PosX};
    for (const GravityRegime r : regimes) {
        LevelStack stack;
        const LayerId g = stack.push_layer();
        World& w = stack.layer(g);
        w.gravity().regime = r;
        const GravityFrame gf = steer_frame_of(&w.gravity());
        const vec3 up = regime_up(r);
        vec3 half{0.4f, 0.4f, 0.4f};
        if (gf.axis == 0) half.x = 0.9f;
        else if (gf.axis == 1) half.y = 0.9f;
        else half.z = 0.9f;
        vec3 look{0.0f, 0.0f, 0.0f};
        if (gf.tanA == 0) look.x = 1.0f;
        else if (gf.tanA == 1) look.y = 1.0f;
        else look.z = 1.0f;
        const game::BodyFrame frame = game::body_frame(gf, look);
        const game::BodyScale scale = game::body_scale(gf, half);
        const vec3 c{10.5f * kCellSize, 10.5f * kCellSize, 10.5f * kCellSize};

        game::PartPose rest[game::kMaxFormSegs];
        const std::uint16_t count =
            game::form_rest_pose(game::FormId::Humanoid, scale, frame, c, rest);
        CHECK(count == fd.count);

        auto check_invariants = [&](const game::PartPose* p) {
            float gap = 0.0f;
            for (std::uint16_t i = 0; i < count; ++i) {
                CHECK(std::isfinite(p[i].pos.x) && std::isfinite(p[i].pos.y) &&
                      std::isfinite(p[i].pos.z));
                CHECK(std::isfinite(p[i].q.x) && std::isfinite(p[i].q.y) &&
                      std::isfinite(p[i].q.z) && std::isfinite(p[i].q.w));
                const float qn = p[i].q.x * p[i].q.x + p[i].q.y * p[i].q.y +
                                 p[i].q.z * p[i].q.z + p[i].q.w * p[i].q.w;
                CHECK(std::fabs(qn - 1.0f) < 1e-4f);
                if (i > 0) {
                    const game::PartJoint pj =
                        game::form_part_joint(game::FormId::Humanoid, scale, i);
                    const std::uint8_t par = game::kFormSegs[fd.first + i].parent;
                    const vec3 a = p[i].pos + quat_rotate(p[i].q, pj.inPart);
                    const vec3 b =
                        p[par].pos + quat_rotate(p[par].q, pj.inParent);
                    gap = std::max(gap, length(a - b));
                }
            }
            CHECK(gap < 1e-4f);
        };

        auto max_delta = [&](const game::PartPose* a, const game::PartPose* b) {
            float d = 0.0f;
            for (std::uint16_t i = 0; i < count; ++i)
                d = std::max(d, length(a[i].pos - b[i].pos));
            return d;
        };

        // 1. Характерные позы глаголов: наклон корпуса (sleep/toilet),
        //    руки к лицу (eat/drink), рабочие позы (work/craft/heal).
        game::PartPose pose[game::kMaxFormSegs];

        game::form_verb_pose(game::FormId::Humanoid, scale, frame, c,
                             game::GaitState{}, game::kVerbSleep, 500u, pose);
        check_invariants(pose);
        const vec3 sleepTorsoFwd =
            quat_rotate(pose[torsoIdx].q, vec3{0.0f, 0.0f, 1.0f});
        CHECK(dot(sleepTorsoFwd, frame.fwd) > 0.25f);

        game::form_verb_pose(game::FormId::Humanoid, scale, frame, c,
                             game::GaitState{}, game::kVerbToilet, 500u, pose);
        check_invariants(pose);
        const vec3 toiletTorsoFwd =
            quat_rotate(pose[torsoIdx].q, vec3{0.0f, 0.0f, 1.0f});
        CHECK(dot(toiletTorsoFwd, frame.fwd) > 0.35f);

        const float restArmSep =
            length(rest[armL].pos - rest[armR].pos);
        game::form_verb_pose(game::FormId::Humanoid, scale, frame, c,
                             game::GaitState{}, game::kVerbEat, 500u, pose);
        check_invariants(pose);
        CHECK(dot(pose[armL].pos - rest[armL].pos, up) > 0.05f);
        CHECK(dot(pose[armR].pos - rest[armR].pos, up) > 0.05f);
        CHECK(length(pose[armL].pos - pose[armR].pos) < restArmSep);

        game::form_verb_pose(game::FormId::Humanoid, scale, frame, c,
                             game::GaitState{}, game::kVerbDrink, 500u, pose);
        check_invariants(pose);
        CHECK(dot(pose[armL].pos - rest[armL].pos, up) > 0.05f);
        CHECK(dot(pose[headIdx].pos - pose[armL].pos, up) <
              dot(rest[headIdx].pos - rest[armL].pos, up));

        for (const game::VerbId v :
             {game::kVerbWork, game::kVerbCraft, game::kVerbHeal}) {
            game::form_verb_pose(game::FormId::Humanoid, scale, frame, c,
                                 game::GaitState{}, v, 350u, pose);
            check_invariants(pose);
            CHECK(max_delta(pose, rest) > 0.03f);
        }

        // 2. Независимость слотов HandL / HandR: выстрел одной рукой поднимает
        //    только её, вторая остаётся в покое.
        {
            game::ActingPoseState oneHand;
            oneHand.handL = {true, game::kActShoot, 500u};
            game::form_action_pose(game::FormId::Humanoid, scale, frame, c,
                                   game::GaitState{}, oneHand, pose);
            check_invariants(pose);
            CHECK(length(pose[armL].pos - rest[armL].pos) > 0.05f);
            CHECK(length(pose[armR].pos - rest[armR].pos) < 0.05f);
        }

        // 3. Непрерывность по acting_phase_e3 (0..1000) для Hold / Cycle / Strike:
        //    края сходятся к покою, шаг между соседними фазами ограничен.
        for (const game::ActionId act :
             {game::kActShoot, game::kActMeal, game::kActSwing,
              game::kActReload, game::kActHurl}) {
            game::PartPose prev[game::kMaxFormSegs];
            float peakDelta = 0.0f;
            float maxStep = 0.0f;
            for (std::uint16_t e3 = 0; e3 <= 1000u; e3 += 25u) {
                game::ActingPoseState aps;
                aps.body = {true, act, e3};
                game::form_action_pose(game::FormId::Humanoid, scale, frame, c,
                                       game::GaitState{}, aps, pose);
                check_invariants(pose);
                peakDelta = std::max(peakDelta, max_delta(pose, rest));
                if (e3 == 0u || e3 == 1000u)
                    CHECK(max_delta(pose, rest) < 1e-5f);
                else
                    maxStep = std::max(maxStep, max_delta(pose, prev));
                for (std::uint16_t i = 0; i < count; ++i) prev[i] = pose[i];
            }
            CHECK(peakDelta > 0.03f);
            CHECK(maxStep < 0.15f);
        }

        // 4. Интеграция через body_parts_step: изотропность по двум телам с
        //    BodyPlan + Acting и возврат к покою после завершения окна.
        {
            Registry reg;
            auto spawn_actor = [&](vec3 pos) {
                const Entity e = reg.create();
                reg.emplace<Transform>(e, Transform{pos, g});
                reg.emplace<AABB>(e, AABB{half});
                reg.emplace<game::Look>(e, game::Look{look});
                reg.emplace<game::BodyPlan>(e);
                reg.emplace<game::Acting>(e);
                return e;
            };
            const Entity eA = spawn_actor(c);
            const Entity eB = spawn_actor(c + frame.left * 3.0f);
            reg.emplace<game::NpcRef>(eB, game::NpcRef{42u, 0u});

            CHECK(game::acting_begin(reg.get<game::Acting>(eA),
                                     game::ActSlot::Body, game::kActRest,
                                     100u, 0u, 10u));
            CHECK(game::acting_begin(reg.get<game::Acting>(eB),
                                     game::ActSlot::Body, game::kActRest,
                                     100u, 0u, 10u));

            // Середина окна (tick=60 -> phaseE3=500): оба тела приняли ту же позу.
            game::body_parts_step(reg, stack, g, 60u);
            const BodyParts& bpA = reg.get<BodyParts>(eA);
            const BodyParts& bpB = reg.get<BodyParts>(eB);
            CHECK(bpA.count == count && bpB.count == count);
            float activeDelta = 0.0f;
            float diffAB = 0.0f;
            for (std::uint16_t i = 0; i < count; ++i) {
                activeDelta = std::max(activeDelta, length(bpA.part[i].pos - rest[i].pos));
                diffAB = std::max(diffAB,
                                  length((bpA.part[i].pos - c) -
                                         (bpB.part[i].pos - (c + frame.left * 3.0f))));
            }
            CHECK(activeDelta > 0.05f);
            CHECK(diffAB < 1e-5f);

            // Конец окна (tick=110 -> !act_busy): возврат в позу покоя.
            game::body_parts_step(reg, stack, g, 110u);
            float restErr = 0.0f;
            for (std::uint16_t i = 0; i < count; ++i)
                restErr = std::max(restErr, length(bpA.part[i].pos - rest[i].pos));
            CHECK(restErr < 1e-5f);
        }
    }
}

// ЗАЗОР СУСТАВА — расстояние между ТОЧКАМИ якорей двух частей в мире
// (CANON S28, И1б). С 2026-11-25 связь трупа — шарнир `restLen 0` в точке
// сустава, и «связность» значит совпадение этих точек, а не длину между
// центрами: центр руки законно отстоит от центра торса на полруки.
static float corpse_joint_gap(const Registry& reg, const JointLink& jl) {
    const vec3 pa = reg.get<Transform>(jl.a).pos +
                    quat_rotate(reg.get<RigidBody>(jl.a).q, jl.anchorA);
    const vec3 pb = reg.get<Transform>(jl.b).pos +
                    quat_rotate(reg.get<RigidBody>(jl.b).q, jl.anchorB);
    return length(wrap_delta3(pa, pb, kWorldExtent)) - jl.restLen;
}

// Инкремент 8 рагдолл-эпика: труп — ГУМАНОИД из тел ядра. Корень = таз
// (лут/сейв на нём), остальные части формы — сегменты на шарнирах в точках
// суставов (CANON S28, И1б: торс, голова, две руки, две ноги); тело
// падает, складывается на пол СВЯЗНЫМ и засыпает; уборка забирает всё.
static void test_humanoid_segments_fall_and_cleanup() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            w.grid().fill_cell(x, y, 4, kMatConcrete);

    Registry reg;
    const float floorTop = 5.0f * kCellSize;
    Entity root = reg.create();
    // Тело умерло стоя: центр на половине роста над полом.
    reg.emplace<Transform>(
        root, Transform{vec3{10.5f * kCellSize, 10.5f * kCellSize,
                             floorTop + 0.9f},
                        g});
    reg.emplace<Velocity>(root, Velocity{vec3{1.0f, 0.0f, 0.0f}});
    reg.emplace<AABB>(root, AABB{vec3{0.4f, 0.4f, 0.9f}});
    reg.emplace<Renderable>(root, Renderable{vec3{0.3f, 0.25f, 0.25f}});

    const std::uint32_t made =
        game::spawn_form_segments(reg, root, game::FormId::Humanoid,
                                  vec3{0.4f, 0.4f, 0.9f}, 70.0f,
                                  game::kFleshRestitution,
                                  game::kFleshFriction,
                                  steer_frame_of(&w.gravity()),
                                  vec3{1.0f, 0.0f, 0.0f});
    // Форма — ДАННЫЕ: сколько тел и связей, решает data/prop_forms.csv, а не
    // это число. Строка формы без корня даёт сегмент И линк.
    const game::FormDef& fd = game::form_def(game::FormId::Humanoid);
    CHECK(made == static_cast<std::uint32_t>((fd.count - 1) * 2));
    // Массы долей обязаны складываться в целое тело — иначе труп весит не
    // столько, сколько весил живой.
    float fracSum = 0.0f;
    for (std::uint16_t i = 0; i < fd.count; ++i)
        fracSum += game::kFormSegs[fd.first + i].massFrac;
    CHECK(std::fabs(fracSum - 1.0f) < 0.01f);
    CHECK(reg.all_of<RigidBody>(root)); // корень пересобран в таз

    // СВЯЗНОСТЬ — ЗАЗОРОМ В ТОЧКАХ СУСТАВОВ НА ВСЁМ ПАДЕНИИ, а не в конце:
    // удар об пол и складывание — то, что рвёт цепь, а уснувший труп
    // показал бы ноль и при резиновом суставе. Граница 1 см — та же, что
    // держит маятник шарнира (`world_test`, «сустав держит: ≤ 1 см на
    // размахе»): здесь тот же сустав, нагруженный цепью.
    //
    // ТОЧКИ СУСТАВА — ИЗ ТАБЛИЦЫ ФОРМЫ (`form_part_joint`), а не из якорей,
    // записанных в саму связь: связь центр-к-центру держала бы свои якоря
    // идеально и прошла бы гейт, а рука висела бы центром, а не плечом.
    // Мерим то, что увидит глаз: конец руки у плеча торса. Части рождаются
    // по строкам формы по порядку, поэтому порядок сущностей и есть номер
    // строки (свежий реестр выдаёт возрастающие id).
    std::vector<Entity> parts{root};
    for (auto e : reg.view<game::BodySegment, RigidBody>()) parts.push_back(e);
    std::sort(parts.begin() + 1, parts.end(),
              [](Entity x, Entity y) {
                  return entt::to_integral(x) < entt::to_integral(y);
              });
    const game::BodyScale scale = game::body_scale(
        steer_frame_of(&w.gravity()), vec3{0.4f, 0.4f, 0.9f});
    float maxGap = 0.0f;
    const std::uint32_t joints = static_cast<std::uint32_t>(parts.size() - 1u);
    for (int i = 0; i < 6 * kSimHz; ++i) {
        rigid_body_step(reg, stack, kSimDt);
        for (std::uint16_t k = 1; k < parts.size() && k < fd.count; ++k) {
            const game::PartJoint pj =
                game::form_part_joint(game::FormId::Humanoid, scale, k);
            const Entity par = parts[game::kFormSegs[fd.first + k].parent];
            const vec3 pa = reg.get<Transform>(parts[k]).pos +
                            quat_rotate(reg.get<RigidBody>(parts[k]).q,
                                        pj.inPart);
            const vec3 pb = reg.get<Transform>(par).pos +
                            quat_rotate(reg.get<RigidBody>(par).q,
                                        pj.inParent);
            maxGap = std::max(maxGap,
                              length(wrap_delta3(pa, pb, kWorldExtent)));
        }
    }
    std::printf("[corpse] %u суставов, макс. зазор на падении %.4f м\n",
                joints, static_cast<double>(maxGap));

    // Все части тела легли к полу (макс. габарит сегмента < 0.6 м).
    bool allDown = true;
    auto segView = reg.view<game::BodySegment, Transform>();
    std::uint32_t segCount = 0;
    for (auto e : segView) {
        if (!reg.all_of<RigidBody>(e)) continue; // линки без Transform не тут
        ++segCount;
        const float z = segView.get<Transform>(e).pos.z;
        if (z > floorTop + 0.6f) allDown = false;
    }
    CHECK(segCount == static_cast<std::uint32_t>(fd.count - 1u));
    CHECK(joints == static_cast<std::uint32_t>(fd.count - 1u));
    CHECK(allDown);
    CHECK(maxGap < 0.01f);

    // Уборка: сегменты и линки умирают с корнем (ребилд этажа при загрузке).
    std::vector<Entity> roots{root};
    game::destroy_body_segments(reg, roots);
    reg.destroy(root);
    std::uint32_t left = 0;
    for (auto e : reg.view<game::BodySegment>()) { (void)e; ++left; }
    CHECK(left == 0u);
}

// ТОЛПА ОБЛОМКОВ В СВОБОДНОМ ПАДЕНИИ — репро жалобы владельца 2026-09-23:
// «твёрдые куски падают долго в пустоте и ВСЕ застывают; коснёшься — падают
// дальше». Гипотеза владельца, которую этот тест и проверяет: когда падает
// МНОГО кусков разом, часть уже сдвинулась, но след о старой позиции живёт
// в широкой фазе, и соседи цепляются за призрак.
//
// Почему именно «много»: замер владельца под профилировщиком дал
// `bodies 1400 awake 1394 | noisy 1292 quiet-no-touch 0`. Расшифровка:
// тела НЕ спят (сон требует контакта и тишины) и при этом У ВСЕХ есть
// контакт — то есть они упираются во что-то в визуально пустом месте.
// Расхождение масок мира исключено отдельно: `mirror.verify()` в
// medium_test после падения плиты 44x44 (live 10121 > окна 8192) дал
// побитовое совпадение CPU и GPU.
//
// КОНТРОЛЬ В ТОЙ ЖЕ СЦЕНЕ: одно тело в тех же условиях. Если одиночка
// долетает, а толпа встаёт — виновата не гравитация и не интегратор, а
// взаимодействие тел (широкая фаза / контакты / линки). Если встают оба —
// корень в падении как таковом, и это другой адрес.
static void test_debris_crowd_free_fall() {
    // Пустой слой: НИ ОДНОЙ твёрдой клетки. Падать некуда и не на что —
    // любое торможение в такой сцене нефизично по построению.
    auto drop_and_measure = [](int count, const char* label) {
        LevelStack stack;
        LayerId g = stack.push_layer();
        Registry reg;

        std::vector<Entity> bodies;
        const float z0 = 100.0f * kCellSize;
        // Кластер, как куски одной стены: плотно, но без пересечений.
        const int side = static_cast<int>(std::ceil(std::sqrt(double(count))));
        for (int i = 0; i < count; ++i) {
            const int ix = i % side, iy = i / side;
            Entity e = reg.create();
            reg.emplace<Transform>(
                e, Transform{vec3{(40.0f + float(ix) * 0.6f) * kCellSize,
                                  (40.0f + float(iy) * 0.6f) * kCellSize, z0},
                             g});
            reg.emplace<Velocity>(e, Velocity{vec3{0.0f, 0.0f, 0.0f}});
            reg.emplace<AABB>(e, AABB{vec3{0.2f, 0.2f, 0.2f}});
            reg.emplace<Renderable>(e, Renderable{vec3{0.4f, 0.4f, 0.4f}});
            rigid_attach_box(reg, e, vec3{0.2f, 0.2f, 0.2f}, 40.0f,
                             game::kFleshRestitution, game::kFleshFriction);
            bodies.push_back(e);
        }

        // Десять секунд свободного падения.
        for (int i = 0; i < 10 * kSimHz; ++i) rigid_body_step(reg, stack, kSimDt);

        // Сколько НЕ уехало вниз заметно (полметра за десять секунд — это
        // стояние: свободное падение даёт сотни метров).
        int stalled = 0, asleep = 0;
        float minDrop = 1e9f, maxDrop = -1e9f;
        for (Entity e : bodies) {
            const float drop = z0 - reg.get<Transform>(e).pos.z;
            if (drop < 0.5f) ++stalled;
            if (reg.get<RigidBody>(e).asleep) ++asleep;
            minDrop = std::min(minDrop, drop);
            maxDrop = std::max(maxDrop, drop);
        }
        std::printf("[props] свободное падение %s: тел %d, застряло %d, "
                    "спит %d, просадка от %.2f до %.2f м\n",
                    label, count, stalled, asleep,
                    static_cast<double>(minDrop), static_cast<double>(maxDrop));
        return stalled;
    };

    const int loneStalled = drop_and_measure(1, "ОДИНОЧКА");
    const int crowdStalled = drop_and_measure(256, "ТОЛПА");

    // Оракул: в пустоте не за что зацепиться ни одному, ни двумстам.
    CHECK(loneStalled == 0);
    CHECK(crowdStalled == 0);
}

// ОДИН труп-гуманоид (боксы-сегменты из prop_forms.csv + жёсткие штанги)
// обязан ДОСТИЧЬ сна на полу.
//
// ЗАЯВЛЕНИЕ О ПОЛЯРНОСТИ ИСПРАВЛЕНО 2026-09-30. Здесь стояло: «мутация
// kStictionRate = 0 обязана ронять ровно CHECK-и сна». Прогон мутации после
// закрытия корня §64 показал ЗЕЛЁНЫЙ — весь game_test, world_test,
// verlet_test и e2e_test проходят при стикции ноль; то же и с люфтом
// сустава. Значит две из трёх «несущих ног» лечения 0cfd315f были несущими
// только потому, что лечили СИМПТОМ вечно растянутого сустава; корень был
// в другом (самоколлизия сегментов одной цепи, §64а). Обе СНЕСЕНЫ в тот же
// день решением владельца, и снос люфта сон УЛУЧШИЛ: ошибка сустава
// 0.0119 → 0.0019 м, спящих в плотной куче 147 → 192 из 256.
//
// Полярность, которая здесь работает ТЕПЕРЬ: снять закон «тела одной
// суставной цепи не сталкиваются» (rigid.cpp, resolve_pair) -> красная,
// спит 1 сегмент из 4. Прогнано.
//
// Этот же тест — красная проверка §69 под MSVC. При провале печатает, ЧЕМ
// тело шумит: цикл отладки через мёртвый CI был 22 минуты за прогон.
static void test_humanoid_reaches_sleep() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            w.grid().fill_cell(x, y, 4, kMatConcrete);

    Registry reg;
    const float floorTop = 5.0f * kCellSize;
    Entity root = reg.create();
    reg.emplace<Transform>(
        root, Transform{vec3{10.5f * kCellSize, 10.5f * kCellSize,
                             floorTop + 0.9f},
                        g});
    reg.emplace<Velocity>(root, Velocity{vec3{1.0f, 0.0f, 0.0f}});
    reg.emplace<AABB>(root, AABB{vec3{0.4f, 0.4f, 0.9f}});
    reg.emplace<Renderable>(root, Renderable{vec3{0.3f, 0.25f, 0.25f}});
    game::spawn_form_segments(reg, root, game::FormId::Humanoid,
                              vec3{0.4f, 0.4f, 0.9f}, 70.0f,
                              game::kFleshRestitution, game::kFleshFriction,
                              steer_frame_of(&w.gravity()),
                              vec3{1.0f, 0.0f, 0.0f});

    // До 20 секунд с ранним выходом: падение + оседание + порог сна (0.26 с).
    // С закрытым корнем §64 труп засыпает за 2.0 с — запас на порядок, и
    // именно поэтому красная проверка §69 под MSVC, скорее всего, тоже
    // закрыта: до правки тест проходил НА ГРАНИ (спит 1 из 4 на 5.5 с и
    // 0 из 4 на 12 с — замер стенда), и разница компиляторов решала исход.
    // Число тел — из таблицы формы: ранний выход по литералу рвал цикл, едва
    // уснёт столько тел, сколько их было у четырёхчастной формы.
    const std::uint32_t parts =
        game::form_def(game::FormId::Humanoid).count;
    for (int i = 0; i < 20 * kSimHz; ++i) {
        rigid_body_step(reg, stack, kSimDt);
        std::uint32_t asleepNow = 0;
        for (auto e : reg.view<RigidBody>()) {
            if (reg.get<RigidBody>(e).asleep) ++asleepNow;
        }
        if (asleepNow == parts) break;
    }

    std::uint32_t segs = 0, asleep = 0;
    for (auto e : reg.view<RigidBody>()) {
        ++segs;
        if (reg.get<RigidBody>(e).asleep) ++asleep;
    }
    // ДИАГНОСТИКА §69: эта проверка красная под MSVC с 2026-09-13, а
    // воспроизведения на маке по построению нет. Цикл отладки через CI был
    // 22 минуты за прогон — и CI с 2026-09-28 мёртв по биллингу и не
    // вернётся, значит первый прогон на виндовой машине владельца обязан
    // сразу сказать, ЧЕМ тело шумит, а не только «asleep != segs». Печать
    // только при провале: зелёный прогон не обязан шуметь в лог.
    if (asleep != segs) {
        const RigidStats& rs = reg.ctx().get<RigidStats>();
        std::printf("[§69] труп НЕ уснул: спит %u из %u | шумных %u "
                    "(лин %u вращ %u maxV %.4f) без-опоры %u | суставы вне "
                    "порога %u/%u maxC %.5f\n",
                    asleep, segs, rs.noisyBodies, rs.noisyLinear,
                    rs.noisySpin, static_cast<double>(rs.noisyMaxV),
                    rs.quietNoTouch, rs.linksBeyondSlop, rs.links,
                    static_cast<double>(rs.linkMaxAbsC));
        for (auto e : reg.view<RigidBody, Velocity>()) {
            const RigidBody& rb = reg.get<RigidBody>(e);
            const vec3& v = reg.get<Velocity>(e).v;
            std::printf("[§69]   тело r=%.3f спит=%d тиков=%u |v|=%.5f "
                        "|w|r=%.5f контакт=%d\n",
                        static_cast<double>(rb.radius), rb.asleep ? 1 : 0,
                        rb.sleepTicks, static_cast<double>(length(v)),
                        static_cast<double>(length(rb.w) * rb.radius),
                        rb.touchedTick ? 1 : 0);
        }
    }
    CHECK(segs == parts);  // таз + сегменты формы — числом таблицы
    CHECK(asleep == segs); // труп ДОСТИГ тишины — §64 закрыт по классу
}

// НАСЕЛЕНИЕ ИГРЫ, А НЕ НАСЕЛЕНИЕ НАДЕЖДЫ (§64, гейт заведён 2026-09-30).
//
// Предыдущий гейт — один труп на СТАТИКЕ — объявил §64 закрытым 2026-08-31 и
// полтора месяца был зелёным при живом дефекте: в игре 1318 шумных тел из
// 1340, `rigid` 93% сим-кадра (§67.1). Разница между стендом и игрой была
// названа числом стендом `tests/rigid_bench.cpp`: труп в игре лежит рядом с
// другими трупами, и ТОГДА не засыпает ни один.
//
// N и T ВЫВЕДЕНЫ прогоном, а не назначены (S11):
//   N = 16 трупов = 112 тел + 96 суставов (семь частей с И1б 2026-11-25;
//       до того 64 + 48). Меньше не годится: дефект живёт на взаимодействии
//       цепей, а этой кучи уже хватает, чтобы он жил в полную силу.
//   Шаг решётки 1.5 м при габарите лежащего трупа ~1.8 м — трупы ЛЕЖАТ ДРУГ
//       НА ДРУГЕ, как в игре, а не стоят рядком.
//   T = 20 с с ранним выходом. Замер четырёхчастной формы (2026-09-30): с
//       законом «цепь не сталкивается сама с собой» все 64 тела спят к
//       10.9 с; без него за 20 с спят 15 из 64 и дальше не сходятся (за 60 с
//       — 29 из 64, ошибка сустава растёт 0.024 → 0.029 м). Семичастная
//       (2026-11-25, стенд той же раскладки `rigid_bench 16 30 1.5`): все 112
//       к 9.9 с.
//
// Оракул АБСОЛЮТНЫЙ — «спят ВСЕ», а не доля: доля была бы назначенным
// порогом. Мутации в обе полярности прогнаны до этой записи (см. §64).
static void test_corpse_pile_reaches_sleep() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    constexpr int kCorpses = 16;
    constexpr int kSide = 4; // 4×4
    constexpr float kStep = 1.5f; // м, меньше габарита лежащего трупа
    // Пол шире решётки: крайний труп, упавший мимо, мерил бы свободное
    // падение вместо сна (поймано прогоном стенда — maxV 38 м/с).
    for (int y = 0; y < 14; ++y)
        for (int x = 0; x < 14; ++x)
            w.grid().fill_cell(x, y, 4, kMatConcrete);

    Registry reg;
    const float floorTop = 5.0f * kCellSize;
    const vec3 half{0.4f, 0.4f, 0.9f};
    for (int i = 0; i < kCorpses; ++i) {
        const int ix = i % kSide, iy = i / kSide;
        Entity root = reg.create();
        reg.emplace<Transform>(
            root, Transform{vec3{6.0f * kCellSize + float(ix) * kStep,
                                 6.0f * kCellSize + float(iy) * kStep,
                                 floorTop + 0.9f + float(i % 3) * 0.05f},
                            g});
        // Мёртвый падает не из стойки: остаток шага. Без него куча
        // складывается идеально симметрично — стенд стал бы удобнее игры.
        reg.emplace<Velocity>(
            root, Velocity{vec3{0.3f * float((i % 5) - 2),
                                0.3f * float((i % 3) - 1), 0.0f}});
        reg.emplace<AABB>(root, AABB{half});
        reg.emplace<Renderable>(root, Renderable{vec3{0.3f, 0.25f, 0.25f}});
        game::spawn_form_segments(reg, root, game::FormId::Humanoid, half,
                                  70.0f, game::kFleshRestitution,
                                  game::kFleshFriction,
                                  steer_frame_of(&w.gravity()),
                                  vec3{1.0f, 0.0f, 0.0f});
    }

    // АГЕНТ ОБЯЗАТЕЛЕН, И ЭТО НЕ ДЕКОРАЦИЯ. Ранний выход «мир спит целиком»
    // (`rigid.cpp`: awakeCount == 0 && agents.empty()) требует, чтобы
    // агентов-возмутителей НЕ БЫЛО. В игре игрок есть всегда и всегда
    // движется — значит выход не срабатывает НИКОГДА. Без агента стенд
    // печатал `solve 0.000 мс` и врал про цену спящих трупов: фаза связей
    // крутилась по ВСЕМ суставам 16 раз за тик независимо от сна. Агент
    // стоит далеко от кучи — он нужен как условие, не как возмущение.
    Entity agent = reg.create();
    reg.emplace<Transform>(
        agent, Transform{vec3{2.0f * kCellSize, 2.0f * kCellSize,
                              floorTop + 0.9f},
                         g});
    reg.emplace<Velocity>(agent, Velocity{vec3{1.0f, 0.0f, 0.0f}});
    reg.emplace<AABB>(agent, AABB{vec3{0.4f, 0.4f, 0.9f}});
    reg.emplace<GravityAffected>(agent);

    const std::uint32_t parts = game::form_def(game::FormId::Humanoid).count;
    const std::uint32_t expectBodies = parts * kCorpses;
    for (int i = 0; i < 20 * kSimHz; ++i) {
        rigid_body_step(reg, stack, kSimDt);
        std::uint32_t asleepNow = 0;
        for (auto e : reg.view<RigidBody>())
            if (reg.get<RigidBody>(e).asleep) ++asleepNow;
        if (asleepNow == expectBodies) break;
    }

    std::uint32_t bodies = 0, asleep = 0;
    for (auto e : reg.view<RigidBody>()) {
        ++bodies;
        if (reg.get<RigidBody>(e).asleep) ++asleep;
    }
    // Остаточная ошибка суставов уснувшей кучи — ПЕЧАТАЕТСЯ, но не
    // утверждается, и вот почему. Замер: 0.0115 м с законом против 0.0291 м
    // без него — разрыв всего 2.5×, любой порог посередине был бы назначен, а
    // не выведен. Сначала прибор показывал здесь 0.00000, и это было ЛОЖЬЮ
    // МОЛЧАНИЯ: свип суставов стоял ниже раннего выхода «мир спит целиком» и
    // при полном сне просто не выполнялся (починено в rigid.cpp тем же
    // заходом). Утверждение остаётся одно и абсолютное — спят ВСЕ; оно и
    // ловит накачку, потому что накачивающий сустав не даёт заснуть.
    float maxAbsC = 0.0f;
    std::uint32_t linkCount = 0;
    for (auto le : reg.view<JointLink>()) {
        const JointLink& jl = reg.get<JointLink>(le);
        ++linkCount;
        if (jl.a == entt::null || jl.b == entt::null) continue;
        maxAbsC = std::max(maxAbsC, std::fabs(corpse_joint_gap(reg, jl)));
    }
    if (asleep != bodies)
        std::printf("[§64] куча НЕ уснула: спит %u из %u, суставов %u, "
                    "максимальная ошибка сустава %.5f м\n",
                    asleep, bodies, linkCount,
                    static_cast<double>(maxAbsC));
    CHECK(bodies == expectBodies);       // 16 трупов × части формы
    CHECK(linkCount == (parts - 1u) * kCorpses); // сустав на каждую не-корневую часть
    CHECK(asleep == bodies);             // спят ВСЕ — §64, корень закрыт

    // СПЯЩАЯ ГОРА ТРУПОВ НЕ ПЛАТИТ ЗА ФАЗУ СВЯЗЕЙ — производный оракул, и он
    // абсолютный: ещё один тик по уснувшей сцене, и решений сустава должно
    // быть РОВНО НОЛЬ. Число, а не миллисекунды: время в проверке ненадёжно.
    // Замер, из которого это выросло (1000 трупов = 4000 тел, 3000 связей,
    // один движущийся агент, ВСЁ спит): solve **1.467 → 0.088 мс**, в 17
    // раз. Мутация «решать по всем связям, как было» → (четыре части) 48
    // связей × 8 итераций × 2 подшага = 768 решений, красный; у семи частей
    // то же правило даёт 96 × 8 × 2 = 1536.
    rigid_body_step(reg, stack, kSimDt);
    const RigidStats& rs = reg.ctx().get<RigidStats>();
    if (rs.linksSolved != 0u)
        std::printf("[§64] спящая куча решает суставы: %u решений при %u "
                    "спящих телах\n", rs.linksSolved, asleep);
    CHECK(rs.linksSolved == 0u);
}

// Инкремент 9 рагдолл-эпика: ПЕРЕНОСКА. Несомое тело не падает, следует за
// носителем и наследует его скорость; бросок возвращает в динамику и добавляет
// скорость поверх. Путь один на всех носителей (S7) — тест гоняет обычную
// сущность-носителя, не «игрока».
static void test_carry_follows_and_throw_inherits() {
    LevelStack stack;
    LayerId g = stack.push_layer();
    World& w = stack.layer(g);
    for (int y = 0; y < 20; ++y)
        for (int x = 0; x < 20; ++x)
            w.grid().fill_cell(x, y, 4, kMatConcrete);

    Registry reg;
    const float floorTop = 5.0f * kCellSize;
    Entity carrier = reg.create();
    reg.emplace<Transform>(
        carrier, Transform{vec3{10.5f * kCellSize, 10.5f * kCellSize,
                                floorTop + 0.9f},
                           g});
    reg.emplace<Velocity>(carrier, Velocity{vec3{2.0f, 0.0f, 0.0f}});
    reg.emplace<AABB>(carrier, AABB{vec3{0.4f, 0.4f, 0.9f}});

    Entity ball = reg.create();
    const float r = 0.25f;
    reg.emplace<Transform>(
        ball, Transform{vec3{10.5f * kCellSize + 1.0f, 10.5f * kCellSize,
                             floorTop + r},
                        g});
    reg.emplace<Velocity>(ball);
    rigid_attach_sphere(reg, ball, r, 20.0f, 0.3f, 0.6f);

    const vec3 fwd{1.0f, 0.0f, 0.0f};
    // ПРОП ЗАНИМАЕТ РУКУ (two-hands.md): обе заняты — взять нечем; занята
    // левая — берёт правой (hand=1); бросок чужой руки не роняет несомое.
    CHECK(game::carry_nearest_body(reg, carrier, fwd, 2.5f, 0x0u) ==
          entt::null);
    CHECK(game::carry_nearest_body(reg, carrier, fwd, 2.5f, 0x2u) == ball);
    CHECK(reg.get<CarriedBy>(ball).hand == 1u); // правая
    CHECK(game::drop_carried(reg, carrier, fwd, 6.0f, /*hand=*/0) == 0u);
    CHECK(reg.all_of<CarriedBy>(ball)); // левая рука пуста — ничего не ушло
    CHECK(game::drop_carried(reg, carrier, fwd, 0.0f, /*hand=*/1) == 1u);
    reg.get<Velocity>(ball).v = vec3{0.0f, 0.0f, 0.0f};
    CHECK(game::carry_nearest_body(reg, carrier, fwd, 2.5f) == ball);
    CHECK(reg.get<CarriedBy>(ball).hand == 0u); // младшая свободная — левая
    CHECK(reg.all_of<CarriedBy>(ball));

    // Носитель идёт вперёд, тело обязано ехать с ним и не падать.
    for (int i = 0; i < kSimHz; ++i) {
        reg.get<Transform>(carrier).pos.x += 2.0f * kSimDt;
        rigid_body_step(reg, stack, kSimDt);
    }
    const vec3 cpos = reg.get<Transform>(carrier).pos;
    const vec3 bpos = reg.get<Transform>(ball).pos;
    CHECK(bpos.x > cpos.x);                 // держится перед носителем
    CHECK(std::fabs(bpos.z - (cpos.z + 0.2f)) < 0.01f); // не упало
    CHECK(length(wrap_delta3(bpos, cpos, kWorldExtent)) < 1.2f);

    // Бросок: скорость носителя (2 м/с) + бросок (6) — тело летит вперёд.
    CHECK(game::drop_carried(reg, carrier, fwd, 6.0f) == 1u);
    CHECK(!reg.all_of<CarriedBy>(ball));
    CHECK(reg.get<Velocity>(ball).v.x > 7.0f);
    const float thrownX = reg.get<Transform>(ball).pos.x;
    for (int i = 0; i < kSimHz; ++i) rigid_body_step(reg, stack, kSimDt);
    CHECK(reg.get<Transform>(ball).pos.x > thrownX + 1.0f); // улетело
    CHECK(reg.get<Transform>(ball).pos.z < floorTop + 1.0f); // и упало на пол
}

// Инкремент 6 рагдолл-эпика: сорванный проп — тело ЯДРА (RigidBody +
// SelfIntegrating, форма и масса выведены из строки пропа), а не косметика
// AngularVelocity; prop_ragdoll_step умер.
static void test_detached_prop_is_rigid_body() {
    Registry reg;
    World world;
    EventBus bus;
    bus.init();
    const LayerId layer = 1;

    world.grid().fill_cell(7, 3, 7, kMatConcrete);
    game::SubVoxelAnchor anchor{};
    anchor.cx = 7;
    anchor.cy = 3;
    anchor.cz = 7;
    anchor.subX = 4;
    anchor.subY = 4;
    anchor.subZ = 0;
    anchor.face = anchor_face_pack(2, -1);

    const auto e = game::spawn_prop(reg, world, vec3{15.0f, 7.0f, 13.8f},
                                    anchor, game::Interactable::Kind::LightBulb,
                                    game::PropFallMode::RagdollRoll,
                                    vec3{0.9f, 0.85f, 0.4f},
                                    /*meshKind*/0, layer);
    CHECK(reg.valid(e));
    // Авторский поворот меша — как у настенного пропа: детач ОБЯЗАН пронести
    // его в тело (до фикса 2026-08-31 q стартовал identity и проп скакал
    // ровно на -yaw в кадр отрыва).
    const float testYaw = 1.5707963f;
    reg.get<game::PropMesh>(e).q = quat_about_z(testYaw);

    world.grid().clear_cell(7, 3, 7);
    const std::vector<std::uint32_t> dirty{
        static_cast<std::uint32_t>(macro_index(7, 3, 7))};
    bus.clear();
    game::anchor_validate_step(reg, world, layer, bus, dirty);

    CHECK(!reg.all_of<game::StaticPropTag>(e));
    CHECK(reg.all_of<game::DynamicBodyTag>(e));
    CHECK(reg.all_of<RigidBody>(e));
    CHECK(reg.all_of<SelfIntegrating>(e)); // physics_step не двигает вторым разом
    CHECK(!reg.all_of<GravityAffected>(e)); // гравитацию интегрирует ядро
    // Масса выведена, не дефолт: invMass конечна и не единица-заглушка.
    const auto& rb = reg.get<RigidBody>(e);
    CHECK(rb.invMass > 0.0f);
    // Ориентация тела = ориентация меша: q — поворот вокруг Z ровно на yaw
    // (та же формула, что применяет prop.vert). Скачок в identity — баг.
    CHECK(std::fabs(rb.q.z - std::sin(testYaw * 0.5f)) < 1e-5f);
    CHECK(std::fabs(rb.q.w - std::cos(testYaw * 0.5f)) < 1e-5f);
    CHECK(std::fabs(rb.q.x) < 1e-6f && std::fabs(rb.q.y) < 1e-6f);
    // Кувырок ВЫВЕДЕН из рычага точки крепления (ω = arm × v / rg²), а не
    // назначен: точка (4,4,0) смещена от центра — кувырок ненулевой, но
    // прежняя константа w.z = 1.0 рад/с мертва (v вдоль Z ⇒ ω.z ≡ 0).
    CHECK(dot(rb.w, rb.w) > 0.0f);
    CHECK(std::fabs(rb.w.z) < 1e-6f);
}


// --- [jirnyak.md] section 18: terminal interact must not fake-hit ---------------

// test_find_nearest_terminal_respects_reach СНЕСЁН 2026-11-07 вместе с парой
// find_nearest_interactable/interaction_step: тест проверял сами символы
// (критерий [purge-2026-09-30]), прод-вызовов у пары не было (wired §52).

// МОГИЛА ДВЕРЕЙ (2026-08-28): терминальный тумблер замков умер с системой.
static void test_collect_static_prop_mesh_instances_shapes() {
    Registry reg;
    World world;
    const LayerId layer = 3;
    const std::uint32_t seed = 0xC0FFEEu;

    // Z-up: floor slab + alternating wall columns + ceiling (same contract as
    // seed_wall_interactables / seed_ceiling_lights). Tiny 8x8 west-wall room
    // under-seeds wall devices for seed 0xC0FFEE.
    paint_floor_band(world, /*x0*/2, /*x1*/70, /*zFloor*/5, /*y0*/2, /*y1*/70);
    paint_ceiling_band(world, /*x0*/2, /*x1*/70, /*zAir*/6, /*y0*/2, /*y1*/70);

    const std::uint32_t nWall = game::seed_wall_interactables(
        reg, world, layer, seed, kLegacyWallBands, kLegacyWallBandCount);
    const std::uint32_t nLamp = game::seed_ceiling_lights(
        reg, world, layer, seed, kLegacyLampMix, kLegacyLampMixCount);
    CHECK(nWall + nLamp > 0u);

    std::vector<game::PropMeshInstance> insts;
    const std::uint32_t n = game::collect_static_prop_mesh_instances(reg, layer, 0, insts);
    CHECK(n == nWall + nLamp);
    CHECK(insts.size() == static_cast<std::size_t>(n));

    // The rebuilt catalog (render/prop_mesh.h) shares shapes between prop
    // kinds (terminal/shield/flood are all Box), so classification goes by the
    // AUTHORED columns instead: material for the wall pair, emissive for lamps.
    constexpr std::uint8_t kBox  = 0;
    constexpr std::uint8_t kCylZ = 3;

    std::uint32_t nTerm = 0, nShield = 0, nBulb = 0, nFlood = 0;
    for (const auto& m : insts) {
        if (m.emissive > 0) {   // lamps: authored emissive (props.csv)
            if (m.shape == kCylZ) ++nBulb;
            else { CHECK(m.shape == kBox); ++nFlood; }
        } else if (m.shape == kBox && m.matId == 3) {
            ++nTerm;
        } else if (m.shape == kBox && m.matId == 4) {
            ++nShield;
        } else {
            CHECK(false); // unexpected instance from wall/ceiling seed
        }
        CHECK(m.origin.x >= 0.0f);
    }
    CHECK(nTerm + nShield == nWall);
    CHECK(nBulb + nFlood == nLamp);

    // Detach drops StaticPropTag -> collect must shrink. Цель — лампа ПО
    // СТРОКЕ ТАБЛИЦЫ (PropOf): интерактива у ламп нет с чистки 2026-11-07,
    // а PropLight носит и светящийся терминал — он не годится.
    auto view = reg.view<game::SubVoxelAnchor, game::PropOf, Transform>();
    Entity target = entt::null;
    for (auto e : view) {
        if (is_lamp_row(view.get<game::PropOf>(e).id)) {
            target = e;
            break;
        }
    }
    if (target != entt::null) {
        const auto& a = reg.get<game::SubVoxelAnchor>(target);
        world.grid().clear_cell(a.cx, a.cy, a.cz);
        game::EventBus bus;
        bus.init();
        const std::vector<std::uint32_t> dirty{
            static_cast<std::uint32_t>(macro_index(a.cx, a.cy, a.cz))};
        game::anchor_validate_step(reg, world, layer, bus, dirty);
        // Лампы — GpuHandoff (data/props.csv, решение 2026-08-18): detach
        // уносит сущность целиком в GPU-burst, а не переводит в
        // DynamicBodyTag, как делал прежний RagdollRoll этих строк.
        CHECK(!reg.valid(target));

        std::vector<game::PropMeshInstance> after;
        const std::uint32_t n2 =
            game::collect_static_prop_mesh_instances(reg, layer, 0, after);
        CHECK(n2 == n - 1u);
    }
}

// [jirnyak.md] §18 — corpses and floor loot carry Interactable; выбор цели —
// закон фокуса ([game/focus.h], прицел + body_reach). An empty searched
// corpse deactivates; pickup_take стоит на атомности в обе полярности.
static void test_corpse_and_loot_are_interactable() {
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();

    NpcId pid = pool.spawn();
    pool.hp(pid) = 500;
    pool.max_hp(pid) = 500;
    Entity player = embody_as_player(reg, pool, pid, /*layer=*/0);
    const vec3 ppos = reg.get<Transform>(player).pos;

    // --- Corpse path: same components finalize_deaths writes ------------------
    Entity corpse = reg.create();
    {
        Transform ct;
        ct.pos = ppos; // adjacent — inside 2.2 m corpse reach
        ct.layer = 0;
        reg.emplace<Transform>(corpse, ct);
        Corpse c{};
        c.searched = false;
        reg.emplace<Corpse>(corpse, c);
        game::Container cbox{};
        cbox.inv.slots[0] = ItemSlot{ItemId{1}, 1, 255};
        reg.emplace<game::Container>(corpse, cbox);

        // Mirrors combat.cpp finalize_deaths: Kind::Corpse, active.
        reg.emplace<game::Interactable>(
            corpse, game::Interactable{game::Interactable::Kind::Corpse, true});
    }
    // CHECK is a function-like macro: commas inside all_of<A,B> split args.
    CHECK(reg.all_of<Corpse>(corpse));
    CHECK(reg.all_of<game::Interactable>(corpse));
    {
        const game::Interactable& ia = reg.get<game::Interactable>(corpse);
        CHECK(ia.kind == game::Interactable::Kind::Corpse);
        CHECK(ia.active);
        // reachM снесён 2026-11-07: досягаемость — вывод из роста смотрящего
        // (body_reach), компонента цели она больше не касается.
    }
    // Блоки find_nearest_interactable (hit/kind-filter) снесены вместе с
    // самим запросом 2026-11-07 — они проверяли мёртвый символ.

    // Drain corpse loot → empty searched corpse deactivates Interactable.
    {
        const CorpseLootResult lr =
            loot_corpse_interact(reg, pool, bus, 0, ppos, /*maxReach=*/3.0f, 2u);
        CHECK(lr.foundCorpse);
        CHECK(lr.itemsTaken == 1);
    }
    CHECK(reg.get<Corpse>(corpse).searched);
    CHECK(reg.get<game::Container>(corpse).inv.empty());
    CHECK(reg.all_of<game::Interactable>(corpse));
    CHECK(!reg.get<game::Interactable>(corpse).active);

    // --- Floor loot: НАВЕС «ДАТЬ ПРЕДМЕТ» (владелец 2026-11-07) -------------
    // Лут — тело с интерактором лута: «[E] PICK UP» исполняется pickup_take
    // по прицелу; досягаемость — из роста смотрящего (body_reach), не из
    // таблицы цели. Авто-пылесос по близости умер тем же решением, что
    // авто-лут трупов. Поиск ближайшего лута ниже — рукой теста: прежний
    // запрос find_nearest_interactable снесён, а предмет теста —
    // pickup_take, не поиск.
    const auto nearest_loot = [&reg](const vec3& from, float maxM) {
        Entity best = entt::null;
        float bestD2 = maxM * maxM;
        auto v = reg.view<const Pickup, const Transform,
                          const game::Interactable>();
        for (auto e : v) {
            const auto& ia = v.get<const game::Interactable>(e);
            if (!ia.active || ia.kind != game::Interactable::Kind::Loot)
                continue;
            const vec3 tp = v.get<const Transform>(e).pos;
            const float dx = tp.x - from.x, dy = tp.y - from.y,
                        dz = tp.z - from.z;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < bestD2) {
                bestD2 = d2;
                best = e;
            }
        }
        return best;
    };
    {
        // Пикапы — единственным писателем `spawn_pickup` (предмет этого теста —
        // навес и pickup_take, а не выдача; бросок моба на пол снесён Л2: трофей
        // лежит в теле, CANON S34 п.7).
        std::uint32_t n = 0;
        for (int k = 0; k < 3; ++k)
            n += spawn_pickup(reg, /*layer=*/0,
                              vec3{ppos.x + 0.3f * static_cast<float>(k), ppos.y, ppos.z},
                              static_cast<ItemId>(1 + k), 1) != entt::null;
        CHECK(n == 3);

    }
    std::uint32_t pickups = 0, hung = 0;
    for (auto e : reg.view<const Pickup>()) {
        ++pickups;
        if (const auto* ia = reg.try_get<game::Interactable>(e))
            if (ia->kind == game::Interactable::Kind::Loot && ia->active)
                ++hung;
    }
    CHECK(pickups > 0);
    CHECK(hung == pickups); // навес на КАЖДОМ пикапе
    {
        // E забирает РОВНО сфокусированный пикап: ближайший активный Loot.
        const Entity hitE = nearest_loot(ppos, 3.0f);
        CHECK(hitE != entt::null);
        CHECK(reg.all_of<Pickup>(hitE));
        const Pickup before = reg.get<Pickup>(hitE);
        Inventory& pinv = pool.inventory(pid);
        const int hadSlots = [&] {
            int c = 0;
            for (const ItemSlot& s : pinv.slots)
                if (s.item != kInvalidItem && s.count > 0) ++c;
            return c;
        }();
        const game::PickupTakeResult pr =
            game::pickup_take(reg, pool, bus, hitE, pid, 7u);
        CHECK(pr.placed == before.count);  // маленький стек влезает целиком
        CHECK(pr.destroyed);               // забран — сущность умерла
        CHECK(!reg.valid(hitE));
        (void)hadSlots;
    }
    {
        // ПОЛЯРНОСТЬ ПОЛНОГО ИНВЕНТАРЯ: некуда класть — пикап ЛЕЖИТ ДАЛЬШЕ,
        // ничего не уничтожено и не списано (атомность как у craft_item).
        const Entity hitE = nearest_loot(ppos, 3.0f);
        std::printf("[props] loot full-inv polarity: hit=%d item=%u\n",
                    hitE != entt::null ? 1 : 0,
                    hitE != entt::null
                        ? static_cast<unsigned>(reg.get<Pickup>(hitE).item)
                        : 0u);
        if (hitE != entt::null) {
            Inventory& pinv = pool.inventory(pid);
            const Inventory saved = pinv;
            const std::uint16_t fillCap = static_cast<std::uint16_t>(
                item_def(static_cast<ItemId>(1)).stackMax
                    ? item_def(static_cast<ItemId>(1)).stackMax
                    : 1);
            for (ItemSlot& s : pinv.slots)
                if (s.item == kInvalidItem || s.count == 0)
                    s = ItemSlot{static_cast<ItemId>(1), fillCap};
            const Pickup before = reg.get<Pickup>(hitE);
            // Чужой предмет гарантирует «не достекуется»: айди пикапа ≠ 1 —
            // иначе тест нем; Boss-лут Mancobus под сидом 99 это держит.
            if (before.item != static_cast<ItemId>(1)) {
                const game::PickupTakeResult pr =
                    game::pickup_take(reg, pool, bus, hitE, pid, 8u);
                CHECK(pr.placed == 0);
                CHECK(!pr.destroyed);
                CHECK(reg.valid(hitE));
                CHECK(reg.get<Pickup>(hitE).count == before.count);
            }
            pinv = saved;
        }
    }
}






// [jirnyak.md] section 18/19 -- GpuHandoff shatter.
// The mode's whole promise: ZERO CPU debris entities. The parent is destroyed and
// the SHOW is a burst pushed into the unified GPU particle pool ([verlet_pass.h]),
// so a chain collapse costs the tick nothing. The queue is optional — headless sim
// and tests may pass nullptr and get silence, which the second half of this test pins.

static void test_gpu_handoff_destroys_parent_without_cpu_debris() {
    Registry reg;
    World world;
    EventBus bus;
    bus.init();
    const LayerId layer = 11;

    world.grid().fill_cell(14, 6, 14, kMatConcrete);

    game::SubVoxelAnchor anchor{};
    anchor.cx = 14;
    anchor.cy = 6;
    anchor.cz = 14;
    anchor.subX = 4;
    anchor.subY = 4;
    anchor.subZ = 4;
    anchor.face = 0;

    const vec3 pos{14.5f * 2.0f, 6.5f * 2.0f, 14.5f * 2.0f};
    const auto e = game::spawn_prop(reg, world, pos, anchor,
                                    game::Interactable::Kind::LightBulb,
                                    game::PropFallMode::GpuHandoff,
                                    vec3{1.0f, 0.78f, 0.45f},
                                    /*meshKind*/28u, layer);
    CHECK(reg.valid(e));
    CHECK(reg.all_of<game::StaticPropTag>(e));

    // Carve support -> anchor_validate detaches GpuHandoff path.
    world.grid().clear_cell(14, 6, 14);
    const std::vector<std::uint32_t> dirty{
        static_cast<std::uint32_t>(macro_index(14, 6, 14))};
    bus.clear();
    // The mode's promise is "the GPU shows it" — so it must actually PUSH a
    // burst into the shared particle queue ([game/particles.h]). Vanishing in
    // silence was the half of the bug that outlived the CPU-debris half.
    game::ParticleBurstQueue bursts;
    const std::uint32_t detached =
        game::anchor_validate_step(reg, world, layer, bus, dirty, &bursts, 77u);
    CHECK(detached == 1u);
    // Инкр. 5: развал = ЧЕРЕПКИ (куски, сохраняющие вид) + пыль сверху.
    CHECK(bursts.count == 2u);
    CHECK(bursts.items[0].count > 0u);
    CHECK(bursts.items[0].kind ==
          static_cast<std::uint8_t>(game::ParticleKind::Shard));
    CHECK(bursts.items[1].kind ==
          static_cast<std::uint8_t>(game::ParticleKind::Dust));
    CHECK(bursts.items[0].pos.x == pos.x && bursts.items[0].pos.z == pos.z);
    // ...and the queue stays untouched when the caller does not offer one
    // (headless sim, tests, a server with no renderer).
    CHECK(game::anchor_validate_step(reg, world, layer, bus, dirty) == 0u);
    CHECK(!reg.valid(e)); // parent destroyed
    {
        const std::uint32_t n = bus.cycle_count(EventType::PropDetached);
        CHECK(n > 0u);
    }

    // Zero CPU debris. GPU owns the effect now — a GpuHandoff shatter must
    // not leave a rigid-core body behind (инкремент 6: CPU-обломок = тело
    // ядра, старой AngularVelocity-косметики не существует).
    std::uint32_t chips = 0;
    auto view = reg.view<const game::DynamicBodyTag, const RigidBody>();
    for (auto d : view) {
        CHECK(reg.get<Transform>(d).layer == layer);
        ++chips;
    }
    CHECK(chips == 0u);
    printf("[props] GpuHandoff detach -> 0 CPU debris, GPU handled\n");
}


// markoaudit-systems.md §1.2 — THE SEAM THE SUITES NEVER RAN. main.cpp calls
// refresh_floor_containers and then refresh_floor_props, whose first line is
// clear_layer_props. When that clear keyed on "has a SubVoxelAnchor" it wiped
// every crate just spawned (38 of 38 measured on floor 0), because a container
// carries an anchor for gravity/destruction and is NOT part of the prop
// roster. Both halves were green in isolation — spawn_floor_containers here,
// clear_layer_props there — and the wipe lived in the ORDER, which no test
// executed. This test runs the seam: containers, then a roster prop, then the
// clear. The crate must survive; the roster prop must die.
static void test_clear_layer_props_spares_containers() {
    World w;
    const int floorZ = -3;
    const game::FloorKind kind = game::FloorKind::Padic;
    // Same seed formula main.cpp refresh_floor_containers uses.
    const std::uint32_t seed =
        0xC0FFEEu ^ static_cast<std::uint32_t>(floorZ) * 0x9e3779b9u;
    game::generate_floor(w, floorZ, game::floor_spec(kind), 1337u);

    Registry reg;
    game::rooms_declare(reg.ctx().emplace<game::FloorRooms>(), floorZ,
                        game::floor_spec(kind), 1337u);
    const LayerId layer = 0;
    const std::uint32_t made =
        game::spawn_floor_containers(reg, w, floorZ, floor_spec(kind), layer, seed, /*cap=*/64u);
    CHECK(made > 4u);

    // One roster prop through the spawn_prop route (StaticPropTag attached).
    w.grid().fill_cell(14, 6, 14, kMatConcrete);
    game::SubVoxelAnchor anchor{};
    anchor.cx = 14; anchor.cy = 6; anchor.cz = 14;
    anchor.subX = 4; anchor.subY = 4; anchor.subZ = 4;
    const vec3 pos{14.5f * kCellSize, 6.5f * kCellSize, 14.5f * kCellSize};
    const auto roster = game::spawn_prop(reg, w, pos, anchor,
                                         game::Interactable::Kind::Terminal,
                                         game::PropFallMode::SimpleFall,
                                         vec3{0.3f, 0.3f, 0.3f},
                                         /*meshKind*/0u, layer);
    CHECK(reg.valid(roster));

    std::uint32_t cratesBefore = 0;
    for (auto e : reg.view<const game::Container>()) { (void)e; ++cratesBefore; }
    CHECK(cratesBefore == made);

    // Ящик — ПРОП (S14.1 B1, решение владельца 2026-08-21): клирится со
    // слоем, как всё со StaticPropTag, и пересеивается генерацией; контент
    // восстанавливает сейв. Прежний контракт «ящики переживают шов» охранял
    // до-проповый дизайн.
    const std::uint32_t cleared = game::clear_layer_props(reg, layer);
    CHECK(cleared >= 1u + made); // roster + все ящики
    CHECK(!reg.valid(roster));

    std::uint32_t cratesAfter = 0;
    for (auto e : reg.view<const game::Container>()) { (void)e; ++cratesAfter; }
    CHECK(cratesAfter == 0u);
    printf("[props] clear_layer_props: roster + %u crates cleared as props\n",
           made);
}


// markoaudit-systems.md §1.3 — furniture rows carried interact=Terminal, so E
// on a toilet toggled the door locks of every room on the floor. Pins BOTH
// halves of the fix: furniture carries no FOREIGN interaction, and the spawn
// path strips the Interactable component for a None row.
//
// С 2026-11-14 МЕБЕЛЬ НЕСЁТ СВОЙ НАВЕС — деяние нужды (`Serve`, CANON S27.1:
// деяние у места — только прицелом на вещь; плейтест владельца). Закон гейта
// тот же: на унитазе ровно ЕГО интеракция (облегчение), не замки этажа и не
// ничего. Мутация «вернуть Terminal на плиту» красит строку плиты.
static void test_furniture_is_not_a_terminal() {
    // П4б/П4в: смысл (интерактор) отвязан от модели пропа (`props.csv`).
    // Строка интерактора в interactables.csv несёт вид поведения; голая
    // модель рождается БЕЗ Interactable, пока сборщик/модуль не повесит навес.
    CHECK(game::interact_def(game::InteractId::KitchenStove).kind ==
          game::InteractKind::Serve);
    CHECK(game::interact_def(game::InteractId::KitchenTable).kind ==
          game::InteractKind::Serve);
    CHECK(game::interact_def(game::InteractId::ToiletPan).kind ==
          game::InteractKind::Serve);
    CHECK(game::interact_def(game::InteractId::BedCot).kind ==
          game::InteractKind::Serve);
    CHECK(game::interact_def(game::InteractId::Crate).kind ==
          game::InteractKind::Crate);

    Registry reg;
    World world;
    world.grid().fill_cell(14, 6, 14, kMatConcrete);
    game::SubVoxelAnchor anchor{};
    anchor.cx = 14; anchor.cy = 6; anchor.cz = 14;
    anchor.subX = 4; anchor.subY = 4; anchor.subZ = 4;
    const vec3 pos{14.5f * kCellSize, 6.5f * kCellSize, 14.5f * kCellSize};
    const auto e = game::spawn_prop_from_id(reg, world, pos, anchor,
                                            game::PropId::ToiletPan, 3);
    CHECK(reg.valid(e));
    // Модель чиста — интерактора нет до явного attach_prop_interact.
    CHECK(!reg.all_of<game::Interactable>(e));
    CHECK(game::attach_prop_interact(reg, e, game::InteractId::ToiletPan) == e);
    CHECK(reg.all_of<game::Interactable>(e) &&
          reg.get<game::Interactable>(e).kind == game::InteractKind::Serve &&
          reg.get<game::Interactable>(e).row == game::InteractId::ToiletPan);
    printf("[props] furniture model spawns bare, deed hook attaches (Serve)\n");

    const auto bare = game::spawn_prop(reg, world, pos, anchor,
                                       game::Interactable::Kind::Count,
                                       game::PropFallMode::SimpleFall,
                                       vec3{0.5f, 0.5f, 0.5f},
                                       /*meshKind*/0, /*layer*/3);
    CHECK(reg.valid(bare));
    CHECK(!reg.all_of<game::Interactable>(bare));
    // Обратная полярность: голый якорный носитель без модели принимает навес.
    const auto nakedCarrier = game::spawn_anchor_carrier(reg, world, pos, anchor, 3);
    CHECK(reg.valid(nakedCarrier));
    CHECK(!reg.all_of<game::PropMeshTag>(nakedCarrier));
    CHECK(!reg.all_of<game::PropOf>(nakedCarrier));
    CHECK(game::attach_prop_interact(reg, nakedCarrier, game::InteractId::Terminal) ==
          nakedCarrier);
    CHECK(reg.all_of<game::Interactable>(nakedCarrier));
}


// Пин данных ([markoaudit/plans/lamp-gpuhandoff.md], решение владельца
// 2026-08-18): все три лампы — GpuHandoff (разбилась → всплеск осколков в
// GPU-пул, свет гаснет вместе с сущностью) и neon_tube (mat_id 20,
// data/materials.csv) — плафон из неон-стекла, осколки тонируются им же.
// До правки лампы были RagdollRoll с mat_id 0 (air, albedo 0/0/0): падали
// целиком и крошились бы ЧЁРНЫМ. Данные честнее фолбэка.
static void test_lamp_rows_are_gpu_handoff_neon() {
    const game::PropId lamps[] = {game::PropId::BareBulb,
                                  game::PropId::FloodLamp,
                                  game::PropId::PadicStairBulb};
    for (const game::PropId id : lamps) {
        const game::PropDef& d = game::prop_def(id);
        CHECK(d.fallMode ==
              static_cast<std::uint8_t>(game::PropFallMode::GpuHandoff));
        CHECK(d.matId == 20u); // neon_tube
    }
    printf("[props] lamp rows pinned: GpuHandoff + neon_tube matId=20\n");
}


// НАВЕС СВЕТА — НЕ МОДЕЛЬ (items-as-props П4а, CANON S32.4–5, 2026-12-01).
// Проп рождается тёмным: свет в props.csv больше не живёт. Светит только то,
// на что постановка положила навес строки lights.csv дверью attach_prop_light;
// числа — строки, подвес — полвысоты МОДЕЛИ носителя, без модели (голый якорь)
// — ноль; мерцание строки ложится в биты поверхности. Предмет светит строкой
// той же таблицы (колонка `light` items.csv).
static void test_light_is_a_hang_not_a_model() {
    Registry reg;
    World world;
    const LayerId layer = 7;
    world.grid().fill_cell(14, 6, 14, kMatConcrete);
    game::SubVoxelAnchor anchor{};
    anchor.cx = 14;
    anchor.cy = 6;
    anchor.cz = 14;
    anchor.subX = 4;
    anchor.subY = 4;
    anchor.subZ = 4;
    anchor.face = 0;
    const vec3 pos{14.5f * 2.0f, 6.5f * 2.0f, 14.5f * 2.0f};

    // Модель без навеса — тёмная: ни компонента, ни мерцания поверхности.
    const auto bulb = game::spawn_prop_from_id(reg, world, pos, anchor,
                                               game::PropId::BareBulb, layer);
    CHECK(reg.valid(bulb));
    CHECK(!reg.all_of<game::PropLight>(bulb));
    CHECK((reg.get<game::PropMesh>(bulb).flags & 0x07u) == 0u);
    CHECK(game::light_census(reg, layer).lights == 0u);

    // «Света нет» — дверь отказывает и ничего не кладёт.
    CHECK(game::attach_prop_light(reg, bulb, game::kNoLight) == entt::null);
    CHECK(!reg.all_of<game::PropLight>(bulb));

    // Пара: числа — строки bare_bulb, подвес — полвысоты модели (0.22 м / 2).
    CHECK(game::attach_prop_light(reg, bulb, game::LightId::BareBulb) == bulb);
    const game::PropLight& pl = reg.get<game::PropLight>(bulb);
    const game::LightDef& d = game::light_def(game::LightId::BareBulb);
    CHECK(pl.lightId == static_cast<std::uint16_t>(game::LightId::BareBulb));
    CHECK(pl.radiusM == static_cast<float>(d.radiusMm) * 0.001f);
    CHECK(pl.intensity == static_cast<float>(d.intensityE3) * 0.001f);
    CHECK(pl.color.y == game::light_color(d).y);
    CHECK(pl.dropM == reg.get<game::PropMesh>(bulb).scale.z * 0.5f);
    CHECK(pl.dropM > 0.10f && pl.dropM < 0.12f);
    CHECK(pl.flicker == static_cast<std::uint8_t>(game::FlickerProfile::Mains));
    CHECK((reg.get<game::PropMesh>(bulb).flags & 0x07u) ==
          static_cast<std::uint8_t>(game::FlickerProfile::Mains));

    // Голый якорь (S32.4 «свет без лампочки»): носитель без модели светит
    // той же строкой, подвеса нет.
    const Entity bare = reg.create();
    reg.emplace<Transform>(bare, vec3{pos.x + 4.0f, pos.y, pos.z}, layer);
    CHECK(game::attach_prop_light(reg, bare, game::LightId::StreetLamp) == bare);
    CHECK(reg.get<game::PropLight>(bare).dropM == 0.0f);

    const game::LightCensus lc = game::light_census(reg, layer);
    CHECK(lc.lights == 2u);
    CHECK(lc.mains == 2u);
    CHECK(lc.print != 0u);
    // Отпечаток видит числа навеса: подмена строки меняет его.
    CHECK(game::attach_prop_light(reg, bare, game::LightId::FloodLamp) == bare);
    CHECK(game::light_census(reg, layer).print != lc.print);

    // Предмет светит строкой той же таблицы: фонарь — конус 30°, белый.
    const game::ItemId torch = game::item_by_string("flashlight");
    CHECK(game::item_lights(torch));
    CHECK(game::item_def(torch).light ==
          static_cast<std::uint16_t>(game::LightId::Flashlight));
    CHECK(game::light_def(game::LightId::Flashlight).coneDeg == 30u);
    CHECK(!game::item_lights(game::item_by_string("acid_bottle")));
    std::printf("[props] навес света: модель тёмная, пара светит строкой "
                "(r=%.1f м, подвес %.2f м), голый якорь подвес 0, фонарь "
                "строкой lights.csv; перепись %u навесов\n",
                pl.radiusM, pl.dropM, lc.lights);
}


// Выстрел в лампу ([markoaudit/plans/lamp-gpuhandoff.md] C): снаряд в радиусе
// kProjHitRadius от якорного пропа рвёт его по fall_mode строки. Для
// GpuHandoff-лампы это burst осколков в общую очередь, тонированный её
// материалом, и гибель сущности — вместе с PropLight, так что «свет погас»
// по построению: коллектор света ходит по view<Transform, PropLight>.
static void test_projectile_shatters_lamp_and_light_dies() {
    Registry reg;
    World world;
    EventBus bus;
    bus.init();
    const LayerId layer = 13;

    // Потолочная лампа: якорная клетка твёрдая, спавн — из строки таблицы,
    // никакого хардкода fall/mat/цвета на месте вызова ([jirnyak.md] §21).
    world.grid().fill_cell(14, 6, 14, kMatConcrete);
    game::SubVoxelAnchor anchor{};
    anchor.cx = 14;
    anchor.cy = 6;
    anchor.cz = 14;
    anchor.subX = 4;
    anchor.subY = 4;
    anchor.subZ = 4;
    anchor.face = 0;
    const vec3 pos{14.5f * 2.0f, 6.5f * 2.0f, 14.5f * 2.0f};
    const auto lamp = game::spawn_prop_from_id(reg, world, pos, anchor,
                                               game::PropId::BareBulb, layer);
    CHECK(reg.valid(lamp));
    CHECK(reg.all_of<game::StaticPropTag>(lamp));
    // Модель props.csv сама по себе без света; навес света (L5) вешает
    // PropLight из data/lights.csv ([game/prop_light.h] attach_prop_light).
    CHECK(!reg.all_of<game::PropLight>(lamp));
    CHECK(game::attach_prop_light(reg, lamp, game::LightId::BareBulb) == lamp);
    // Строка светит (12000 мм / 1800 e3) — свет обязан гореть ДО выстрела,
    // иначе «погас» ниже не проверяет ничего.
    CHECK(reg.all_of<game::PropLight>(lamp));

    game::ParticleBurstQueue bursts;

    // Промах: снаряд в пяти клетках — лампа стоит, очередь пуста.
    CHECK(!game::check_projectile_prop_hits(
        reg, layer, vec3{pos.x + 10.0f, pos.y, pos.z}, vec3{0.0f, 0.0f, -40.0f},
        game::kProjHitRadius, bus, &bursts, 5u));
    CHECK(reg.valid(lamp));
    CHECK(bursts.count == 0u);

    // Попадание: снаряд в 0.3 м, летит в лампу — тот же радиус, каким он
    // трогает тела (kProjHitRadius, combat.h).
    bus.clear();
    CHECK(game::check_projectile_prop_hits(
        reg, layer, vec3{pos.x, pos.y, pos.z + 0.3f}, vec3{0.0f, 0.0f, -40.0f},
        game::kProjHitRadius, bus, &bursts, 5u));

    // Всплеск: ЧЕРЕПКИ (инкр. 5 — куски, сохраняющие вид) + пыль, оба
    // тонированы материалом лампы — neon_tube, не air.
    CHECK(bursts.count > 1u);
    CHECK(bursts.items[0].count > 0u);
    CHECK(bursts.items[0].kind ==
          static_cast<std::uint8_t>(game::ParticleKind::Shard));
    CHECK(bursts.items[0].matId == 20u);
    CHECK(bursts.items[1].kind ==
          static_cast<std::uint8_t>(game::ParticleKind::Dust));

    // Сущность унесена целиком (GpuHandoff: ноль CPU-обломков)...
    CHECK(!reg.valid(lamp));
    CHECK(bus.cycle_count(EventType::PropDetached) > 0u);
    // ...и СВЕТ ПОГАС: во всём реестре не осталось ни одного PropLight.
    std::uint32_t lit = 0;
    for (auto e : reg.view<const game::PropLight>()) {
        (void)e;
        ++lit;
    }
    CHECK(lit == 0u);
    printf("[props] projectile shatters lamp: burst mat=20, light died\n");
}


// [jirnyak.md] section 18/20 -- terminals are sim-owned via seed_wall_interactables.
// PropPass no longer exposes get_terminal_positions; стена сеет НАСТОЯЩИЕ ECS
// Interactable-сущности, not ghost GPU instances from env_detail.
static void test_sim_owned_terminals_seed_and_interact() {
    Registry reg;
    World world;
    EventBus bus;
    bus.init();
    const LayerId layer = 21;
    const std::uint32_t seed = 0xC0FFEEu;

    // Z-up floor band with wall columns -- seed_wall_interactables needs air
    // above solid floor + solid W/E/N/S. Tiny rooms under-seed for this salt.
    paint_floor_band(world, /*x0*/2, /*x1*/70, /*zFloor*/5, /*y0*/2, /*y1*/70);

    const std::uint32_t nWall = game::seed_wall_interactables(
        reg, world, layer, seed, kLegacyWallBands, kLegacyWallBandCount);
    CHECK(nWall > 0u);

    std::vector<vec3> terms;
    game::collect_interactable_positions(reg, layer, game::Interactable::Kind::Terminal, terms);
    std::vector<vec3> shields;
    game::collect_interactable_positions(reg, layer, game::Interactable::Kind::ElectricalShield, shields);
    CHECK(terms.size() + shields.size() > 0u);

    // Блок «подойти и дёрнуть» снесён 2026-11-07 вместе с парой
    // find_nearest_interactable/interaction_step (тест проверял сами
    // символы); интеракция в проде идёт законом фокуса ([game/focus.h]).

    printf("[props] s20 sim-owned terminals: nWall=%u terms=%zu shields=%zu seed=ok\n",
           nWall, terms.size(), shields.size());
}

// S20.4: слой — часть ключа dirty-вопроса. Совпадение macro_index между
// этажами — не совпадение места: карв этажа A не роняет проп этажа B. Обе
// полярности: чужой слой не трогает даже мёртвую опору, свой — рвёт.
static void test_anchor_validate_layer_filter() {
    Registry reg;
    World world;
    EventBus bus;
    bus.init();
    const LayerId layer = 2;
    world.grid().fill_cell(12, 5, 12, kMatConcrete);
    game::SubVoxelAnchor a{};
    a.cx = 12; a.cy = 5; a.cz = 12;
    a.subX = 4; a.subY = 4; a.subZ = 7;
    a.face = anchor_face_pack(2, 1);
    const vec3 pos{12.5f * kCellSize, 5.5f * kCellSize, 13.2f * kCellSize};
    const auto e = game::spawn_prop(reg, world, pos, a,
                                    game::Interactable::Kind::Terminal,
                                    game::PropFallMode::SimpleFall,
                                    vec3{0.3f, 0.3f, 0.3f},
                                    /*meshKind*/0, layer);
    CHECK(reg.valid(e));
    world.grid().clear_cell(12, 5, 12); // опора умерла
    const std::vector<std::uint32_t> dirty{
        static_cast<std::uint32_t>(macro_index(12, 5, 12))};
    // Писатель ЧУЖОГО слоя: проп стоит, хоть опора и мертва.
    game::anchor_validate_step(reg, world, layer + 1, bus, dirty);
    CHECK(reg.all_of<game::StaticPropTag>(e));
    // Писатель СВОЕГО слоя: детач.
    game::anchor_validate_step(reg, world, layer, bus, dirty);
    CHECK(!reg.all_of<game::StaticPropTag>(e));
}

// S20.4: спящее тело будит ПИСАТЕЛЬ, изменивший опору, — иначе труп над
// выкарвленной плитой висит в воздухе до первого толчка (единственный
// прочий путь пробуждения — запись Velocity). Обе полярности: дальняя
// dirty-клетка не будит, клетка-сосед опоры — будит; чужой слой — нет.
static void test_writer_wakes_sleeping_bodies() {
    Registry reg;
    const LayerId layer = 2;
    Entity b = reg.create();
    reg.emplace<Transform>(
        b, Transform{vec3{20.5f * kCellSize, 20.5f * kCellSize,
                          21.2f * kCellSize},
                     layer});
    RigidBody rb;
    rb.asleep = true;
    reg.emplace<RigidBody>(b, rb);
    // Дальняя клетка — спит.
    const std::vector<std::uint32_t> far{
        static_cast<std::uint32_t>(macro_index(50, 50, 50))};
    CHECK(rigid_wake_dirty_cells(reg, layer, far.data(), far.size()) == 0u);
    CHECK(reg.get<RigidBody>(b).asleep);
    // Опора под телом, но ЧУЖОЙ слой — спит (S20.4: слой в ключе).
    const std::vector<std::uint32_t> under{
        static_cast<std::uint32_t>(macro_index(20, 20, 20))};
    CHECK(rigid_wake_dirty_cells(reg, layer + 1, under.data(),
                                 under.size()) == 0u);
    CHECK(reg.get<RigidBody>(b).asleep);
    // Свой слой — проснулся.
    CHECK(rigid_wake_dirty_cells(reg, layer, under.data(), under.size()) ==
          1u);
    CHECK(!reg.get<RigidBody>(b).asleep);
}

// S20.3: ЖНЕЦ СВЯЗЕЙ — одно правило смерти носителя (вместо трёх швов) и
// глагол якорения. Обе полярности: живые стороны — связь стоит; сторона
// умерла — линк уничтожен, живая разбужена; сегмент без корня прибран;
// мировой линк жнец не трогает (его рвёт карв), а его точка солвера —
// производная записи якоря (один писатель — link_attach_world).
static void test_attachment_reaper_and_verbs() {
    Registry reg;
    Entity a = reg.create(), b = reg.create();
    reg.emplace<Transform>(a, Transform{vec3{1.0f, 1.0f, 1.0f}, 0});
    reg.emplace<Transform>(b, Transform{vec3{2.0f, 1.0f, 1.0f}, 0});
    RigidBody rb;
    rb.asleep = true;
    reg.emplace<RigidBody>(a, rb);
    reg.emplace<RigidBody>(b, rb);
    const Entity link =
        game::link_attach(reg, a, b, vec3{}, vec3{}, 1.0f, true);
    CHECK(reg.valid(link));
    CHECK(game::attachment_reaper_step(reg) == 0u); // обе стороны живы
    CHECK(reg.valid(link));
    reg.destroy(b);
    CHECK(game::attachment_reaper_step(reg) == 1u);
    CHECK(!reg.valid(link));
    CHECK(!reg.get<RigidBody>(a).asleep); // живая сторона разбужена

    Entity root = reg.create();
    Entity seg = reg.create();
    reg.emplace<game::BodySegment>(seg, game::BodySegment{root});
    CHECK(game::attachment_reaper_step(reg) == 0u);
    reg.destroy(root);
    CHECK(game::attachment_reaper_step(reg) == 1u);
    CHECK(!reg.valid(seg));

    World w;
    w.grid().fill_cell(5, 5, 5, kMatConcrete);
    game::SubVoxelAnchor sva{};
    sva.cx = 5; sva.cy = 5; sva.cz = 5;
    sva.subX = 3; sva.subY = 3; sva.subZ = 0;
    sva.face = anchor_face_pack(2, -1);
    Entity ball = reg.create();
    reg.emplace<Transform>(ball, Transform{vec3{11.0f, 11.0f, 9.0f}, 0});
    reg.emplace<RigidBody>(ball, rb);
    const Entity wl =
        game::link_attach_world(reg, ball, vec3{}, sva, 1.0f, true);
    CHECK(reg.valid(wl));
    CHECK(game::attachment_reaper_step(reg) == 0u);
    // Производная точка солвера сидит на нижней грани опорного субвокселя.
    const JointLink& jl = reg.get<JointLink>(wl);
    CHECK(std::fabs(jl.anchorB.z -
                    static_cast<float>(5 * kSubDim) * 0.25f) < 1e-4f);
    // Снятие глаголом будит сторону.
    reg.get<RigidBody>(ball).asleep = true;
    game::link_detach(reg, wl);
    CHECK(!reg.valid(wl));
    CHECK(!reg.get<RigidBody>(ball).asleep);
}

// ГЛАГОЛ CRAFT — ИНТЕРАКЦИЯ-НАВЕС (решение владельца 2026-11-07): «верстак —
// НЕ вид пропа, а интеракция, навешенная на проп данными; с терминалом так
// же». Гейт идёт ЖИВЫМ ПУТЁМ ИГРОКА, не мёртвой ветвью: прицел (focus_pick)
// → проба входа E (prop_craft_station — ровно та, что стоит в main.cpp
// вместо снесённого `if (kind == Terminal)`) → рецепт собирается на станции,
// взятой С ПРОПА. Плюс закон женитьбы «глагол ⟺ станция» по ВСЕЙ таблице в
// обе полярности и регресс-свидетель старых глаголов комнаты.
static void test_craft_hang_live_path() {
    Registry reg;
    World world;
    const LayerId layer = 2;

    // Клетка якоря — сплошная: гейт спавна задаёт вопрос колонкой у грани.
    world.grid().fill_cell(10, 4, 10, kMatConcrete);
    game::SubVoxelAnchor anchor{};
    anchor.cx = 10;
    anchor.cy = 4;
    anchor.cz = 10;

    const vec3 pos{10.5f, 5.25f, 10.5f};
    const Entity lathe = game::spawn_prop_from_id(reg, world, pos, anchor,
                                                  game::PropId::Lathe, layer);
    CHECK(reg.valid(lathe));
    CHECK(reg.all_of<game::PropOf>(lathe));
    CHECK(game::attach_prop_interact(reg, lathe, game::InteractId::Lathe) == lathe);

    // 1. ПРИЦЕЛ: глаз в полутора метрах, взгляд на станок — фокус отдаёт
    // СТРОКУ ТАБЛИЦЫ (InteractKind::Lathe из interactables.csv), табличка
    // приходит из системы, не из литерала у действия.
    const game::Doors noDoors;
    const vec3 eye{9.0f, 5.25f, 10.5f};
    const vec3 dir{1.0f, 0.0f, 0.0f};
    const game::Focus f = game::focus_pick(reg, world, layer, eye, dir,
                                           game::body_reach(0), noDoors);
    CHECK(f.what == game::Focus::What::Entity);
    CHECK(f.entity == lathe);
    CHECK(f.kind == game::InteractKind::Lathe);
    CHECK(game::focus_prompt(f, world, noDoors) != nullptr);

    // 1б. НАВЕС ДЕЯНИЯ НУЖДЫ (CANON S27.1, S32 П4б):
    // койка под прицелом — фокус отдаёт строку `Serve`, а табличка называет
    // ДЕЯНИЕ ИНТЕРАКТОРА («сон» — имя строки actions.csv), тем же вызовом
    // `serve_interact_verb`, которым исполнит F.
    {
        world.grid().fill_cell(10, 8, 10, kMatConcrete);
        game::SubVoxelAnchor bedAnchor{};
        bedAnchor.cx = 10;
        bedAnchor.cy = 8;
        bedAnchor.cz = 10;
        const Entity bed = game::spawn_prop_from_id(
            reg, world, vec3{10.5f, 17.25f, 10.5f}, bedAnchor,
            game::PropId::BedCot, layer);
        CHECK(reg.valid(bed));
        CHECK(game::attach_prop_interact(reg, bed, game::InteractId::BedCot) == bed);
        game::Focus fb;
        fb.what = game::Focus::What::Entity;
        fb.entity = bed;
        fb.kind = game::InteractKind::Serve;
        const char* named = game::focus_prompt(fb, world, noDoors, &reg);
        const char* sleepName =
            game::kActionNames[game::kVerbAction[game::kVerbSleep]];
        CHECK(named != nullptr && std::strcmp(named, sleepName) == 0);
        const char* bare = game::focus_prompt(fb, world, noDoors);
        CHECK(bare != nullptr && std::strcmp(bare, sleepName) != 0);
    }

    // 2. ВХОД E: та самая одна проба main.cpp — интерактор под прицелом
    // несёт станцию навеса.
    const auto* ia = reg.try_get<game::Interactable>(f.entity);
    CHECK(ia != nullptr);
    CHECK(ia->row == game::InteractId::Lathe);
    CHECK(game::interact_craft_station(ia->row) == game::CraftStation::Lathe);

    // 3. РЕЦЕПТ: первый Lathe-рецепт нулевого тира (26 штук на 2026-11-07)
    // собирается на станции, взятой С ИНТЕРАКТОРА. Знание кладётся битом, как
    // его кладёт сейв, — учёба здесь не предмет проверки.
    game::ItemId rid = game::kInvalidItem;
    for (std::size_t i = 0; i < game::kCraftRecipeCount; ++i) {
        const game::CraftRecipe& r = game::kCraftTable[i];
        if (r.station == static_cast<std::uint8_t>(game::CraftStation::Lathe) &&
            r.tier == 0) {
            rid = static_cast<game::ItemId>(i + 1);
            break;
        }
    }
    CHECK(rid != game::kInvalidItem);
    game::CraftingState st;
    game::craft_init(st);
    const std::size_t bit = static_cast<std::size_t>(rid) - 1;
    st.known[bit >> 6] |= (1ull << (bit & 63));
    for (std::size_t m = 0; m < game::kCraftMaterials; ++m)
        st.mat[m] = game::craft_recipe(rid).comp[m];
    game::Inventory inv{};
    const game::CraftResult built =
        game::craft_item(st, inv, rid, game::interact_craft_station(ia->row));
    CHECK(built.fail == game::CraftFail::None);
    CHECK(built.item == rid);

    // ОБРАТНАЯ ПОЛЯРНОСТЬ ВХОДА: у стола навеса крафта нет — E окно не откроет...
    CHECK(game::interact_craft_station(game::InteractId::KitchenTable) ==
          game::CraftStation::Count);
    // ...и мимо станции рецепт отказывает СЛОВОМ про станцию.
    st.mat[0] = 65535u; // банк не пуст — отказ обязан быть станцией, не нищетой
    CHECK(game::craft_item(st, inv, rid, game::CraftStation::NetTerminal).fail ==
          game::CraftFail::StationMismatch);

    // ЗАКОН ЖЕНИТЬБЫ по всей таблице интеракторов, обе полярности на каждой
    // строке: глагол craft ⟺ станция задана.
    for (std::size_t i = 0; i < game::kInteractCount; ++i) {
        const bool hasVerb = game::kInteractVerbs[i][game::kVerbCraft] > 0;
        const bool hasStation =
            game::kInteractCraftStations[i] != game::kNoCraftStation;
        CHECK(hasVerb == hasStation);
    }

    // РЕГРЕСС-СВИДЕТЕЛЬ КОМНАТ: навес не тронул старые глаголы — терминал
    // предлагает work:15, как до чистки; craft-вес терминала = 2 (вывод:
    // ceil(рецептов станции / 12) — NetTerminal 18 → 2, как Lathe 90 → 8,
    // Lab 77 → 7, Workbench 235 → 20).
    CHECK(game::kInteractVerbs[static_cast<std::size_t>(game::InteractId::Terminal)]
                              [game::kVerbWork] == 15);
    CHECK(game::kInteractVerbs[static_cast<std::size_t>(game::InteractId::Terminal)]
                              [game::kVerbCraft] == 2);
}

// ЛЕСТНИЦА E — ЗАКОН ФОКУСА ЦЕЛИКОМ (чистка 2026-11-07): последние 4 ветки
// (труп/ящик/NPC/щиток) переведены с find_nearest_interactable на прицел.
// Гейт держит ПРИМИТИВ, на который они встали: focus_pick отдаёт каждую
// цель ПОД прицелом (kind = строка таблицы — ровно то, что лестница
// сверяет) и НЕ отдаёт её же с того же места при взгляде МИМО — обратная
// полярность, без которой тест шёл бы мёртвой веткой (дистанционный поиск
// обе пробы прошёл бы «hit»). Стену/щель держат тесты focus (blocked).
// Фикстуры зеркалят боевые компоненты: труп — finalize_deaths (Kind::Corpse
// 2.2 active), ящик — ящик-проп (Container + Kind::Crate), NPC — embody
// (Kind::Npc), щиток — строка пропа (Kind::ElectricalShield). Цели
// разнесены по миру, чтобы пробы не светили друг в друга.
static void test_e_ladder_targets_by_aim() {
    Registry reg;
    World world;
    const LayerId layer = 3;
    const game::Doors noDoors;

    struct Target {
        game::Interactable::Kind kind;
        float reach;
        vec3 pos;
    };
    const Target targets[] = {
        {game::Interactable::Kind::Corpse, 2.2f, vec3{20.0f, 20.0f, 20.0f}},
        {game::Interactable::Kind::Crate, 2.4f, vec3{60.0f, 60.0f, 20.0f}},
        {game::Interactable::Kind::Npc, 2.2f, vec3{100.0f, 100.0f, 20.0f}},
        {game::Interactable::Kind::ElectricalShield, 2.5f,
         vec3{140.0f, 140.0f, 20.0f}},
    };
    for (const Target& t : targets) {
        Entity e = reg.create();
        Transform tr;
        tr.pos = t.pos;
        tr.layer = layer;
        reg.emplace<Transform>(e, tr);
        reg.emplace<game::Interactable>(
            e, game::Interactable{t.kind, true});
        if (t.kind == game::Interactable::Kind::Corpse) {
            game::Corpse c{};
            reg.emplace<game::Corpse>(e, c);
        }
        if (t.kind == game::Interactable::Kind::Crate)
            reg.emplace<game::Container>(e, game::Container{});
    }
    // Досягаемость — СМОТРЯЩЕГО, вывод из роста ([game/embody.h]
    // body_reach): медианный рост достаёт 1.8 м (2.40), короткий (1200 мм →
    // 1.64) — НЕТ. Вторая полярность доказывает, что вывод живой для
    // каждого вида цели, а не константа, случайно большая 1.8.
    for (const Target& t : targets) {
        const vec3 eye{t.pos.x - 1.8f, t.pos.y, t.pos.z};
        // Под прицелом: фокус отдаёт РОВНО эту цель её строкой таблицы.
        const game::Focus hit = game::focus_pick(reg, world, layer, eye,
                                                 vec3{1.0f, 0.0f, 0.0f},
                                                 game::body_reach(0), noDoors);
        CHECK(hit.what == game::Focus::What::Entity);
        CHECK(hit.kind == t.kind);
        CHECK(hit.dist > 0.0f && hit.dist <= game::body_reach(0));
        // Взгляд МИМО с того же места: цель в досягаемости (1.8 м), но не в
        // конусе — дистанционный поиск отвечал «hit», прицел обязан молчать.
        const game::Focus aside = game::focus_pick(reg, world, layer, eye,
                                                   vec3{0.0f, 1.0f, 0.0f},
                                                   game::body_reach(0),
                                                   noDoors);
        CHECK(aside.what == game::Focus::What::None);
        // Короткие руки: тот же взгляд, рост 1200 мм — цель за пределом.
        const game::Focus shortArm = game::focus_pick(
            reg, world, layer, eye, vec3{1.0f, 0.0f, 0.0f},
            game::body_reach(1200), noDoors);
        CHECK(shortArm.what == game::Focus::What::None);
    }

    // СИЛУЭТ ТЕЛА — ИЗ AABB (решение владельца 2026-11-07: труп под ногами
    // наводим). Геометрия: цель на 1.0 вдоль луча и 0.8 ПОПЕРЁК — труп у
    // ног при почти горизонтальном взгляде. Допуск литерала-страховки:
    // 0.45 + 0.21 = 0.66 < 0.8 — молчит; допуск габарита тела (half.z 0.9):
    // 0.9 + 0.21 = 1.11 >= 0.8 — ловится. Обе полярности на одной
    // геометрии: тело С габаритом против тела БЕЗ.
    {
        Entity underfoot = reg.create();
        Transform tr;
        tr.pos = vec3{200.0f, 40.0f, 19.2f};
        tr.layer = layer;
        reg.emplace<Transform>(underfoot, tr);
        reg.emplace<game::Interactable>(
            underfoot,
            game::Interactable{game::Interactable::Kind::Corpse, true});
        reg.emplace<game::Corpse>(underfoot, game::Corpse{});
        reg.emplace<AABB>(underfoot, AABB{vec3{0.45f, 0.45f, 0.9f}});
        const game::Focus hit = game::focus_pick(
            reg, world, layer, vec3{199.0f, 40.0f, 20.0f},
            vec3{1.0f, 0.0f, 0.0f}, game::body_reach(0), noDoors);
        CHECK(hit.what == game::Focus::What::Entity);
        CHECK(hit.entity == underfoot);

        Entity bare = reg.create();
        Transform tb;
        tb.pos = vec3{220.0f, 60.0f, 19.2f};
        tb.layer = layer;
        reg.emplace<Transform>(bare, tb);
        reg.emplace<game::Interactable>(
            bare, game::Interactable{game::Interactable::Kind::Corpse, true});
        reg.emplace<game::Corpse>(bare, game::Corpse{});
        const game::Focus miss = game::focus_pick(
            reg, world, layer, vec3{219.0f, 60.0f, 20.0f},
            vec3{1.0f, 0.0f, 0.0f}, game::body_reach(0), noDoors);
        CHECK(miss.what == game::Focus::What::None);
    }
}

// НАПОЛЬНЫЕ СТАНЦИИ (владелец 2026-11-07: «станки в мир сейчас»): станок
// СТОИТ на полу спиной к стене — опора обязательна, якорь в ПОЛ, станция
// достижима прицелом в мире, не только строкой таблицы. Обе полярности:
// без полосы — ноль, с полосой — станки. Механизм агностичен: проп — любая
// строка props.csv с интерактором, полосу пишет строка правил модуля
// (владелец 2026-11-29: «токарный станок — проп + интерактор, произвольный»).
static void test_floor_stations_stand_on_floor() {
    Registry reg;
    World world;
    const LayerId layer = 4;
    const unsigned seed = 0x57A710Au; // «станция»; соль у сеялки своя
    paint_floor_band(world, /*x0*/2, /*x1*/80, /*zFloor*/5, /*y0*/2, /*y1*/80);

    // Полярность: без полосы сеялка не ставит ничего.
    CHECK(game::seed_floor_standing_devices(reg, world, layer, seed,
                                            nullptr, 0) == 0);

    constexpr game::DeviceBand fat[] = {
        {game::PropId::Lathe, 200, game::kNoLight, game::InteractId::Lathe}};
    const std::uint32_t n = game::seed_floor_standing_devices(
        reg, world, layer, seed, fat, 1);
    CHECK(n > 0);

    int stations = 0;
    auto view = reg.view<const game::PropOf, const Transform,
                         const game::SubVoxelAnchor>();
    for (auto e : view) {
        if (view.get<const Transform>(e).layer != layer) continue;
        if (view.get<const game::PropOf>(e).id != game::PropId::Lathe) continue;
        ++stations;
        // СТОИТ, не висит: низ корпуса на верхней грани пола (клетка пола
        // z=5 → верх 12 м; станок 1.3 м → центр ~12.66).
        const vec3& p = view.get<const Transform>(e).pos;
        CHECK(p.z > 12.0f && p.z < 13.5f);
        // Якорь — В ПОЛ: вырезали пол — станок падает.
        const auto& a = view.get<const game::SubVoxelAnchor>(e);
        CHECK(a.cz == 5);
        // Станция достижима живым путём: навес интерактора на сущности.
        const auto* ia = reg.try_get<game::Interactable>(e);
        CHECK(ia != nullptr &&
              game::interact_craft_station(ia->row) == game::CraftStation::Lathe);
    }
    CHECK(stations == static_cast<int>(n));
}

void test_props_game_all() {
    test_craft_hang_live_path();
    test_e_ladder_targets_by_aim();
    test_floor_stations_stand_on_floor();
    test_attachment_reaper_and_verbs();
    test_anchor_validate_layer_filter();
    test_writer_wakes_sleeping_bodies();
    test_wall_interactables_seed_and_collect();
    test_wall_interactables_clear_is_layer_scoped();
    test_ceiling_lights_seed_and_collect();
    test_ceiling_lights_need_a_floor_under_them();
    test_ceiling_lights_hang_from_a_sandwich_slab();
    test_ceiling_lights_do_not_collide_with_wall_devices();
    test_padic_props_seed_tags_layer();
    test_spawn_prop_anchor_and_detach_on_air();
    test_world_anchored_link_severed_by_carve();
    test_anchor_column_probe_both_polarities();
    test_anchor_validate_skips_solid_support();
    test_detached_prop_is_rigid_body();
    test_humanoid_segments_fall_and_cleanup();
    test_corpse_lays_out_in_its_frame();
    test_living_body_poses_in_parts();
    test_body_parts_mesh_from_appearance();
    test_renderable_mesh_bridge();
    test_appearance_matches_generator();
    test_gait_swings_limbs();
    test_acting_verb_poses();
    test_debris_crowd_free_fall();
    test_humanoid_reaches_sleep();
    test_corpse_pile_reaches_sleep();
    test_carry_follows_and_throw_inherits();
    test_gpu_handoff_destroys_parent_without_cpu_debris();
    test_clear_layer_props_spares_containers();
    test_furniture_is_not_a_terminal();
    test_lamp_rows_are_gpu_handoff_neon();
    test_projectile_shatters_lamp_and_light_dies();
    test_light_is_a_hang_not_a_model();
    test_sim_owned_terminals_seed_and_interact();
    test_collect_static_prop_mesh_instances_shapes();
    test_corpse_and_loot_are_interactable();
}
