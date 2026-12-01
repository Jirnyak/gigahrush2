// BLAME floor module — the megastructure void, as a self-contained folder.
//
// THE FOLDER IS THE MODULE ([floors.md] §Module folders), same law as padic:
//
//   blame.h          — this manifest: name, kind, explicit floor number, and
//                      the catalog registration.
//   blame_gen.cpp    — the 128^3 geometry generator (sculpted mass pipeline).
//   blame_module.cpp — registration + everything non-geometry the floor grows.
//
// WHY THIS FLOOR EXISTS: it is the engine's technodemo — the floor whose whole
// job is to answer "why a 256 m isotropic TORUS and not a wide flat pancake".
// Padic proves density (a repeating dormitory warren); blame proves VOID. Step
// out of a two-metre corridor onto a grated catwalk and there are a hundred
// metres of nothing below, a hundred above, cyclopean concrete walls to either
// side — and every one of those axes wraps, so the fall is bottomless, the
// canyon is endless, and no direction ever shows a seam.
//
// THE GEOMETRY IS SCULPTED, NOT PLANNED (owner's direction, 2026-08-17): the
// generator lays big masses first, carves voids out of them like clay, and only
// then dresses the resulting SURFACES with a grammar of elements (bridges,
// serpentine stairs, cornices, a terraced town, labyrinth mouths that open
// straight onto the abyss). Elements respond to local geometry, never to a
// floorplan grid — see blame_gen.cpp's stage comments.
//
// Modularity beats DRY on purpose (padic.h states the law): the sub-voxel
// stamping helpers are spelled out again in blame_gen.cpp rather than shared,
// so either folder stays independently editable and deletable. The only things
// this module touches outside its folder are (a) one registration call in
// build_default_floor_catalog and (b) its data rows in floor_gen.cpp's per-kind
// dispatch — rows, not branches.
//
// Pure game-layer + core: no SDL/Vulkan/ImGui, headless-testable in game_test.
#pragma once

// СТЕНА МОДУЛЯ ([floors.md] §Module folders, CANON S10/S11). Этот заголовок
// видят только своя папка (CMake ставит её .cpp определение
// GIGA_FLOOR_SELF_blame) и шов регистрации с тестами (GIGA_FLOOR_SEAM:
// floor_gen.cpp, floor_catalog.cpp, game_test, e2e_test). Чужой модуль или
// общий код, включивший его, НЕ СОБИРАЕТСЯ: код, нужный двум этажам, —
// копия в каждой папке, а не общий слой. Наличие стены в каждом заголовке
// модуля сторожит ctest source_rules.
#if !defined(GIGA_FLOOR_SELF_blame) && !defined(GIGA_FLOOR_SEAM)
#error "blame.h: заголовок модуля этажа включён вне его папки и вне шва регистрации — модули этажей друг друга не видят (floors.md, Module folders)"
#endif

#include <cstdint>
#include <vector>

#include "game/floor_window.h" // язык игры для модуля: двери, словари, глаголы
#include "world/gravity.h"   // GravityRegime — the module declares its frame

namespace giga {
class World;
}

namespace giga::game {

// The number this module claims outright. The pattern chain would make 5
// Commercial (5 % 3 == 2); the claim beats it, one module per number
// ([floor_catalog.h], red-tested in suite_floorcatalog.inl).
inline constexpr int kBlameFloorNumber = 5;

// The module's declared gravity frame: the megastructure hangs its voids along
// -Z like the padic tower. The ENGINE stays isotropic — the drama of this floor
// is exactly that all three axes wrap identically; gravity is the one emergent
// asymmetry, and it is this module's choice ([world/gravity.h]).
inline constexpr GravityRegime kBlameGravity = GravityRegime::NegZ;

// The arrival/standing coordinate along the gravity axis. Равна она не
// падику, как тут было написано, а ОБЩЕЙ координате прибытия лифта
// ([floor_gen.h] kFloorArrivalCoord): поездка планирует её заранее, одной на
// весь столб, и модуль, чтобы быть достижимым лифтом, обязан держать там
// ходовую клетку. Вывод модуля: генератор гарантирует ходовые лобби на z = 3
// у каждого узла решётки (blame_gen.cpp, lobby bands). Равенство контракту
// утверждает floor_gen.cpp.
inline constexpr int kBlameGroundCoord = 3;

// ПРАВИЛА ЭТАЖА — строка модуля, а не вида (владелец 2026-11-29: каждый этаж —
// свой модуль). Шов floor_gen.cpp отдаёт её как floor_spec(FloorKind::Blame).
// Числа перенесены из снесённого общего каталога видов бит-в-бит: полосы
// устройств и плафонов — те же, что стояли у всех строк («легаси»-веса), смесь
// ящиков — бывший жилой набор (у трёх модулей выпадал он). Тюнить — здесь.
// Мегаструктура: два десятка тел в пустоте; станков нет.
//   kind / name / население / фракции (гор, ликв, культ, учён, дик) /
//   враждебность / возраст / стена / пол / потолок / ящики
inline constexpr FloorSpec kBlameRules{
    FloorKind::Blame, "Blame", 24, {1, 1, 2, 1, 5}, 0.80f, 16, 70,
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
inline constexpr std::uint32_t kBlameGenVersion = 2;

// ЗАЯВКУ номера kBlameFloorNumber делает шов floor_catalog.cpp (2026-11-29):
// модуль каталога этажей не видит — его нет в окне (game/floor_window.h).

// The module's LAWS, before any geometry: gravity frame + sub-material
// registry. Runs on every floor entry, generated or restored. Idempotent.
void blame_declare_rules(World& world, int number, const FloorSpec& spec,
                         unsigned seed);

// The module's rules ON TOP of finished geometry (generated or restored).
// Blame currently only zeroes the fluid fields a recycled World slot may still
// carry from its previous floor. Deterministic in (seed, number).
void blame_apply_rules(World& world, int number, const FloorSpec& spec,
                       unsigned seed);

// The geometry: sculpted megastructure — see blame_gen.cpp's stage pipeline.
// Clears the grid (and stale sub-material pages) first per the generate_floor
// contract ([floor_gen.h]). Pure function of (number, seed).
void generate_blame_floor(World& world, int number, const FloorSpec& spec,
                          unsigned seed);

// ПРОЁМЫ МОДУЛЯ (строка в kDoorwayEnumerators, [floor_gen.h] floor_doorways).
// Их у блейма НОЛЬ, и это ответ модуля, а не отсутствие ответа: лабиринт
// пробивает СЫРЫЕ отверстия, пасти выходят прямо в бездну, наличников под
// полотно у них нет. Жил этот ноль веткой `if (kind == Blame)` в общем коде —
// вместе с причиной, которая является свойством ЭТОГО модуля.
struct Doorway;
std::uint32_t blame_doorways(int number, unsigned seed,
                             std::vector<Doorway>& out);

// Объявить комнаты модуля (rooms-object C, S12.1): лобби решётки — 16 узлов
// x 16 бэндов, гарантированное воздушное ядро 5x5x2, тег hermetic
// ([blame.md]: «лобби — герметичная комната под городом»). Чистая функция;
// вызывающий делает rooms_reset. Возвращает число объявленных комнат.
struct FloorRooms;
std::uint32_t blame_rooms(int number, unsigned seed, FloorRooms& out,
                          const FloorSpec* spec = nullptr);

// РАССТАНОВКА СОДЕРЖИМОГО МОДУЛЯ — строка `kContentPlacers` в floor_gen.cpp.
// У блейма она сегодня НОЛЬ, и это ответ модуля со своей причиной (та же
// форма, что у `blame_doorways` выше) — довод в .cpp.
std::uint32_t blame_place(const FloorPlaceCtx& ctx);

} // namespace giga::game
