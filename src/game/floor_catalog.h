// Floor catalog — "number -> the module that claimed it", and nothing else.
//
// [floors.md] separates three identities (number / ModuleId / LayerId); this is
// the layer ABOVE them: it answers "which module is floor N". A floor EXISTS only
// by an EXPLICIT CLAIM of a module folder ("number 4 is the padic floor"). At
// most one claim per number: a second claim on the same number is REFUSED at
// registration and recorded, so a duplicate is a red test, never a silent
// shadowing ([tests/suite_floorcatalog.inl] pins this on the default catalog).
//
// РЕШЕНИЕ ВЛАДЕЛЬЦА 2026-11-29: каждый этаж — свой модуль. Здесь жили ПАТТЕРНЫ
// («каждый |n| % 3 == 2 — торговый», «|n| >= 25 — падик») и запасной Residential:
// любой номер давал этаж, и незаявленные номера получали облик чужого модуля по
// формуле — та же «тема», только каталогом. Паттерны снесены вместе со своим
// типом: незаявленный номер — этажа НЕТ (`claimed` == nullptr), и вызывающий
// обязан это принять, а не получить запасной этаж.
//
// A FloorDef row carries a NAME + KIND, not code: the kind keys the module's rows
// in floor_gen.cpp's dispatch tables, so a new floor is a folder under
// src/game/floors/<name>/ plus its claim here — never an engine `if`.
//
// Pure game-layer data: no SDL/Vulkan/ImGui, headless-testable in game_test.
#pragma once

#include "game/floor_registry.h" // kMinFloor / kMaxFloor / kFloorSlots
#include "game/floor_spec.h"     // FloorKind

namespace giga::game {

// One floor definition: what a resolved number builds. POD row, static strings.
struct FloorDef {
    const char* name = "";                   // module label (HUD / console / debug)
    FloorKind kind = FloorKind::Residential; // rule-set + generator family
};

class FloorCatalog {
public:
    static constexpr int kMaxClaims = kFloorSlots; // one per number, by invariant

    // Claim exactly `number` for `def`. Returns false — and records the conflict
    // — if the number is out of range or ALREADY claimed. Refusing rather than
    // overwriting is the whole point: the first registration wins, the duplicate
    // is loud, and conflicts() lets a test assert the catalog is collision-free.
    bool claim(int number, const FloorDef& def);

    // The claim on `number`, or nullptr: an unclaimed number has NO floor.
    const FloorDef* claimed(int number) const;

    // How many claim() calls were refused for a number already taken. A healthy
    // catalog has 0; the test suite pins that on the default game catalog.
    int conflicts() const { return conflicts_; }
    // The first refused number (kNoConflict when conflicts() == 0), so the red
    // test names the collision instead of just counting it.
    static constexpr int kNoConflict = 0x7fffffff;
    int first_conflict() const { return firstConflict_; }

    int claim_count() const { return claimCount_; }

private:
    // Dense over the label range, like FloorRegistry: number -> claim slot.
    static int slot_of(int number) {
        return FloorRegistry::valid_number(number) ? number - kMinFloor : -1;
    }

    FloorDef claims_[kFloorSlots] = {};
    bool hasClaim_[kFloorSlots] = {};
    int claimCount_ = 0;
    int conflicts_ = 0;
    int firstConflict_ = kNoConflict;
};

// Build the game's catalog into `cat`: every floor-module folder's explicit
// claim (src/game/floors/*/ — padic 4, blame 5, khrushi 6) and nothing else.
// Returns false if any registration was refused — i.e. two modules claimed one
// number — which the test suite turns into a failure.
bool build_default_floor_catalog(FloorCatalog& cat);

// Номер стартового этажа — заявка модуля, на котором начинается игра (хрущи).
// Живёт в шве, а не в приложении: шов — единственное место вне папок модулей,
// которому манифесты этажей видны (стена модулей, [floors.md] §Module folders),
// и приложение спрашивает номер здесь, а не включает манифест модуля.
int start_floor_number();

} // namespace giga::game
