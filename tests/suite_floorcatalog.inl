// Floor catalog — "number -> the module that claimed it" and its collision rule.
//
// The two claims this suite has to earn ([floor_catalog.h]):
//   1. TWO MODULES CANNOT SHARE A NUMBER. A duplicate claim is refused at
//      registration and counted, and the DEFAULT catalog — every module folder's
//      claim — registers clean. The day two folders claim one number,
//      catalog_default_is_collision_free goes red and NAMES the number.
//   2. A FLOOR EXISTS ONLY BY A CLAIM (владелец 2026-11-29: каждый этаж — свой
//      модуль). Паттернов по остаткам и запасного Residential больше нет: ровно
//      три заявки — 4, 5, 6 — и каждый другой номер отвечает nullptr.
//
// Included from game_test.cpp like every suite; uses its CHECK.

#include "game/floor_catalog.h"
#include "game/floors/blame/blame.h"
#include "game/floors/khrushi/khrushi.h"
#include "game/floors/padic/padic.h"

static void test_catalog_duplicate_claim_refused() {
    FloorCatalog cat;
    CHECK(cat.claim(7, {"first", FloorKind::Padic}));
    CHECK(cat.conflicts() == 0);
    // Second claim on the same number: refused, counted, named — first wins.
    CHECK(!cat.claim(7, {"second", FloorKind::Blame}));
    CHECK(cat.conflicts() == 1);
    CHECK(cat.first_conflict() == 7);
    CHECK(cat.claimed(7) != nullptr);
    CHECK(cat.claimed(7)->kind == FloorKind::Padic);
    // Out-of-range numbers are refused the same loud way.
    CHECK(!cat.claim(kMaxFloor + 1, {"oob", FloorKind::Padic}));
    CHECK(cat.conflicts() == 2);
}

static void test_catalog_default_is_collision_free() {
    FloorCatalog cat;
    // THE tripwire: build_default_floor_catalog registers every module folder's
    // claims. If any two ever collide, this is the red line — first_conflict()
    // says which number to go argue about.
    CHECK(build_default_floor_catalog(cat));
    CHECK(cat.conflicts() == 0);
    CHECK(cat.first_conflict() == FloorCatalog::kNoConflict);
}

static void test_catalog_floor_exists_only_by_claim() {
    FloorCatalog cat;
    CHECK(build_default_floor_catalog(cat));
    // Ровно три заявки — по одной на папку модуля.
    CHECK(cat.claim_count() == 3);
    CHECK(cat.claimed(kPadicFloorNumber) != nullptr);
    CHECK(cat.claimed(kPadicFloorNumber)->kind == FloorKind::Padic);
    CHECK(cat.claimed(kBlameFloorNumber) != nullptr);
    CHECK(cat.claimed(kBlameFloorNumber)->kind == FloorKind::Blame);
    CHECK(cat.claimed(kKhrushiFloorNumber) != nullptr);
    CHECK(cat.claimed(kKhrushiFloorNumber)->kind == FloorKind::Khrushi);
    // Стартовый этаж шва — заявленный этаж.
    CHECK(cat.claimed(start_floor_number()) != nullptr);
    // Всякий другой номер — этажа нет. Полярность обратная: здесь стояли
    // паттерны, и 0, 10, −30 давали этаж по формуле.
    int unclaimed = 0;
    int phantom = 0;
    for (int f = kMinFloor; f <= kMaxFloor; ++f) {
        if (f == kPadicFloorNumber || f == kBlameFloorNumber ||
            f == kKhrushiFloorNumber)
            continue;
        ++unclaimed;
        if (cat.claimed(f) != nullptr) ++phantom;
    }
    CHECK(unclaimed == kFloorSlots - 3); // обход действительно прошёл весь ряд
    CHECK(phantom == 0);
    CHECK(cat.claimed(0) == nullptr);
    CHECK(cat.claimed(10) == nullptr);
    CHECK(cat.claimed(-30) == nullptr);
}

static void test_floorcatalog_all() {
    test_catalog_duplicate_claim_refused();
    test_catalog_default_is_collision_free();
    test_catalog_floor_exists_only_by_claim();
}
