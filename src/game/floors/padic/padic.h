// PADIC floor module — the 4D spectrum fractal floor, as a self-contained folder.
//
// THE FOLDER IS THE MODULE ([floors.md] §Module folders). Everything specific to
// this floor lives under src/game/floors/padic/ and nowhere else:
//
//   padic.h          — this manifest: the module's name, kind, explicit floor
//                      number, and its catalog registration.
//   padic_gen.cpp    — the 128^3 geometry generator (tiered slab fractal).
//   padic_module.cpp — the registration + everything non-geometry the floor
//                      ships (special loot, carvers, story NPCs, quests, events,
//                      interactive objects — added HERE as the module grows).
//                      Его `padic_place` — строка `kContentPlacers` и
//                      ИМЕНОВАННАЯ ДВЕРЬ модуля к вещам (CANON S23):
//                      лампочки лестниц + мебель BSP-листьев.
//
// Modularity beats DRY on purpose: a floor folder spells its content out in
// full even where it repeats another folder's pattern, so modules stay
// independently editable, deletable, and copy-pasteable as templates. The only
// things a module touches outside its folder are (a) one registration call from
// build_default_floor_catalog and (b) ITS ROWS in floor_gen.cpp's per-kind
// dispatch tables — nine of them as of 2026-11-08 (geometry, rules, gravity
// frame, rooms, doorways, CONTENT PLACER, antourage, gen version) — all data
// rows, never branches.
//
// The module CLAIMS floor number 4 explicitly. The default pattern chain would
// make 4 Industrial (4 % 5 == 4), so this claim is the standing proof that an
// explicit number beats a pattern ([floor_catalog.h]); the padic patterns
// (|n| >= 25, |n| % 11 == 10) still hand the kind out elsewhere as defaults.
//
// Pure game-layer + core: no SDL/Vulkan/ImGui, headless-testable in game_test.
#pragma once

// СТЕНА МОДУЛЯ ([floors.md] §Module folders, CANON S10/S11). Этот заголовок
// видят только своя папка (CMake ставит её .cpp определение
// GIGA_FLOOR_SELF_padic) и шов регистрации с тестами (GIGA_FLOOR_SEAM:
// floor_gen.cpp, floor_catalog.cpp, game_test, e2e_test). Чужой модуль или
// общий код, включивший его, НЕ СОБИРАЕТСЯ: код, нужный двум этажам, —
// копия в каждой папке, а не общий слой. Наличие стены в каждом заголовке
// модуля сторожит ctest source_rules.
#if !defined(GIGA_FLOOR_SELF_padic) && !defined(GIGA_FLOOR_SEAM)
#error "padic.h: заголовок модуля этажа включён вне его папки и вне шва регистрации — модули этажей друг друга не видят (floors.md, Module folders)"
#endif

#include <vector>
#include "game/floor_window.h" // язык игры для модуля: двери, словари, глаголы
#include "ecs/registry.h"
#include "world/gravity.h"   // GravityRegime — the module declares its frame
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

// The number this module claims outright. A claim, not a pattern: exactly one
// module may hold it, and a second claimant is a refused registration + a red
// test ([suite_floorcatalog.inl]).
inline constexpr int kPadicFloorNumber = 4;

// This module's declared gravity frame ([world/gravity.h] GravityRegime): the
// dormitory tower stacks its storeys against -Z. The ENGINE is isotropic; the
// asymmetry is the module's emergent choice, never the engine's.
//
// ЭТА КОНСТАНТА — ЕДИНСТВЕННОЕ МЕСТО, ГДЕ ПАДИК НАЗЫВАЕТ СВОЙ ФРЕЙМ, и её
// читают оба канала объявления ([floor_gen.h] §Gravity frame): живой
// `world.gravity().regime` пишет `padic_declare_rules` ниже, заявленный
// отдаёт строка таблицы `kGravityFrames` в floor_gen.cpp. Поменять фрейм
// модуля = поправить ЭТУ строку, и больше ничего.
//
// ЧЕСТНАЯ ОГОВОРКА (здесь стояло «сестринский модуль мог бы строить против -X,
// и каждый потребитель, завязанный на режим, пошёл бы за ним» — это неправда):
// лифтовый столб кладётся общим каркасом по оси Z у ЛЮБОГО модуля
// (`stamp_lift_pillars`), поэтому не-Z фрейм сегодня НЕ СОБЕРЁТСЯ — гейт
// `all_frames_lift_compatible` в floor_gen.cpp. Это и есть разница между
// «изотропно по замыслу» и «изотропно по факту», сказанная утверждением.
inline constexpr GravityRegime kPadicGravity = GravityRegime::NegZ;

// The ground-storey STANDING coordinate along the gravity axis: storeys are
// 3-cell (air at b, b+1; two-slab sandwich at b+2), so the first standing cell
// (air with a solid floor one step toward -g) sits at coordinate 3 — storey 1's
// air over storey 0's ceiling sandwich.
//
// Это ВЫВОД МОДУЛЯ из его собственной геометрии, и он обязан совпасть с общей
// координатой прибытия лифта ([floor_gen.h] kFloorArrivalCoord — контракт на
// весь столб, не свойство падика, хотя исторически его отсюда и списали).
// Равенство утверждает floor_gen.cpp — единственное место, включающее все три
// манифеста. Съедет вывод — не соберётся.
inline constexpr int kPadicGroundCoord = 3;

// ПРАВИЛА ЭТАЖА — строка модуля, а не вида (владелец 2026-11-29: каждый этаж —
// свой модуль). Шов floor_gen.cpp отдаёт её как floor_spec(FloorKind::Padic).
// Числа перенесены из снесённого общего каталога видов бит-в-бит: полосы
// устройств и плафонов — те же, что стояли у всех строк («легаси»-веса), смесь
// ящиков — бывший жилой набор (у трёх модулей выпадал он). Тюнить — здесь.
// Пустой этаж общаги: десять душ, почти все дикие; станков нет.
//   kind / name / население / фракции (гор, ликв, культ, учён, дик) /
//   враждебность / возраст / стена / пол / потолок / ящики
inline constexpr FloorSpec kPadicRules{
    FloorKind::Padic, "Padic", 10, {0, 0, 1, 0, 9}, 1.00f, 20, 80,
    {{PropId::ElectricalShield, 7, kNoLight, InteractId::ElectricalShield},
     {PropId::Terminal, 4, LightId::Terminal, InteractId::Terminal}},
    {},
    {{PropId::FloodLamp, 1, LightId::FloodLamp, kNoInteract},
     {PropId::BareBulb, 1, LightId::BareBulb, kNoInteract}},
    {{ContainerKind::PublicBox, 30}, {ContainerKind::RoomStash, 55},
     {ContainerKind::Safe, 15}},
};

// ВЕРСИЯ ГЕНЕРАЦИИ МОДУЛЯ (CANON S20.6 закон 4) — поднимать РУКОЙ при любом
// изменении выхода generate_floor этого модуля; изменение общего каркаса
// (столбы лифтов, сид-формулы) поднимает версии ВСЕХ модулей. История чисел —
// у таблицы kModuleGenVersions в floor_gen.cpp.
inline constexpr std::uint32_t kPadicGenVersion = 3;

// ЗАЯВКУ номера kPadicFloorNumber делает шов floor_catalog.cpp (2026-11-29):
// модуль каталога этажей не видит — его нет в окне (game/floor_window.h).

// The geometry: the dormitory tower (см. схему владельца, 2026-07-31) — 3-cell
// storeys with a two-slab ceiling/floor sandwich, 2-cell corridors along the
// lattice lines, BSP apartment blocks with room doors, real two-flight stair
// shafts (11 steps + landing = 12 risers per flight), bar grates, ragged floor
// holes, plus the mandatory 4x4x4 elevator lattice ([torus-nav-baking]). The
// plan is a pure function of (number, seed) — safe because the app has ONE
// seed per floor (streamer.floor_seed_of), which door_build now uses too; the
// short-lived separate "door seed" put walls and doors in two different
// buildings. Clears the grid (and stale sub-material pages) first like every
// floor generator ([floor_gen.h] generate_floor contract). Dispatched by kind
// from floor_gen.cpp's generator table.
// The module's LAWS, declared before any geometry: gravity frame + the
// sub-material registry. Runs on every floor entry, generated or restored —
// the frame is a property of the module, not of the saved bytes, so a floor
// rebuilt from a snapshot still gets it. Idempotent.
void padic_declare_rules(World& world, int number, const FloorSpec& spec,
                         unsigned seed);

// The module's rules laid ON TOP of finished geometry: water in the lattice
// pits and stair sumps, buoyant gas in the shafts. Runs after generation OR
// after a snapshot restore, so a revisited floor gets its fluids back even
// though the snapshot carries geometry only. Deterministic in (seed, number).
void padic_apply_rules(World& world, int number, const FloorSpec& spec,
                       unsigned seed);

void generate_padic_floor(World& world, int number, const FloorSpec& spec,
                          unsigned seed);

// Retrieve doorway locations for the Padic geometry (called by floor_doorways).
struct Doorway;
std::uint32_t padic_doorways(int number, unsigned seed, std::vector<Doorway>& out);

// Объявить комнаты модуля (rooms-object C, канон S12.1: комнаты объявляет
// МОДУЛЬ при генерации): все BSP-листья плана — жилые, санузлы, ниши,
// кладовки — на каждом из 42 ярусов, свой RoomId на ярус. Чистая функция
// (number, seed), как padic_doorways; вызывающий делает rooms_reset.
// Возвращает число объявленных комнат.
struct FloorRooms;
std::uint32_t padic_rooms(int number, unsigned seed, FloorRooms& out,
                          const FloorSpec* spec = nullptr);

// РАССТАНОВКА СОДЕРЖИМОГО МОДУЛЯ — строка `kContentPlacers` в floor_gen.cpp,
// хук после объявления комнат ([floor_gen.h] FloorPlaceCtx). Две части, и
// обе — политика ЭТОГО этажа:
//   * лампочки лестничных шахт на каждом ярусе (подвес к сэндвичу или к
//     лепке внутри «воздушной» клетки — вопрос к примитиву поверхностей);
//   * МЕБЕЛЬ BSP-листьев по строкам `kPadicFurniture` — по объявленным
//     глаголам комнат, см. .cpp.
// Общие сеялки (плафоны, панели, станции) работают по полосам строки этажа
// отдельно и этого хука не касаются.
std::uint32_t padic_place(const FloorPlaceCtx& ctx);

} // namespace giga::game
