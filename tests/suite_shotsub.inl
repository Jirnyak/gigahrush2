#include <cstdint>
#include <cstdio>
#include <vector>

#include "core/tick.h"
#include "game/combat.h"
#include "game/event_bus.h"
#include "game/npc_pool.h"
#include "world/destruct.h"
#include "world/level_stack.h"
#include "world/materials.h"

static void test_shot_carves_updown() {
    LevelStack stack;
    LayerId layer = stack.push_layer();   // свежий слой — весь воздух
    World& w = stack.layer(layer);
    MacroGrid& g = w.grid();

    // Сэндвич-клетка (20,20,10): мир z в [20,22), материя в [21.5,22).
    const int CX = 20, CY = 20, CZ = 10;
    auto build_sandwich = [&] {
        put_cell(g, w.get_or_create_sub_material(), CX, CY, CZ, material_row("concrete"));
        SubMask& m = g.mask(CX, CY, CZ);
        for (int wz = 0; wz < 6; ++wz) m.words[wz] = 0;   // sz=0..5 — воздух
    };

    NpcPool pool;
    pool.init();
    EventBus bus;

    struct ShotOut {
        std::int32_t removed; // суммарный removed по всем предложениям
        bool alive;           // пережила ли пуля все тики
        float endZ;           // финальная z — «долетела насквозь» меряется ею
    };
    auto fire_and_carve = [&](const vec3& at, const vec3& vel) -> ShotOut {
        Registry reg;
        Entity b = reg.create();
        Transform t;
        t.pos = at;
        t.layer = layer;
        reg.emplace<Transform>(b, t);
        reg.emplace<Velocity>(b, Velocity{vel});
        reg.emplace<AABB>(b, AABB{vec3{0.05f, 0.05f, 0.05f}});
        reg.emplace<Projectile>(
            b, Projectile{entt::null, 100, 5000,
                          static_cast<std::uint8_t>(ProjType::Bullet), 0});

        CarveProposalQueue carves;
        CarveScratch scratch;
        CarveResult res;
        std::vector<std::uint32_t> dirty;
        std::int32_t removed = 0;
        float endZ = at.z;
        for (std::uint64_t tick = 1; tick <= 64 && reg.valid(b); ++tick) {
            projectile_step(reg, pool, bus, stack, layer, kSimDt, tick,
                            &carves);
            for (std::uint8_t i = 0; i < carves.count; ++i)
                removed += apply_carve_proposal(w, carves.items[i], scratch, res,
                                                dirty).removed;
            carves.clear();
            if (reg.valid(b)) endZ = reg.get<Transform>(b).pos.z;
        }
        return ShotOut{removed, reg.valid(b), endZ};
    };

    // Вверх — СНАЧАЛА: мир ещё нетронут, removed меряет только этот выстрел.
    build_sandwich();
    const ShotOut up =
        fire_and_carve(vec3{41.0f, 41.0f, 17.0f}, vec3{0.0f, 0.0f, 40.0f});

    // Пересобрать плиту, затем вниз — выстрелы независимы.
    build_sandwich();
    const ShotOut down =
        fire_and_carve(vec3{41.0f, 41.0f, 25.0f}, vec3{0.0f, 0.0f, -40.0f});

    std::fprintf(stderr,
                 "[shotsub] один и тот же сэндвич: removed вниз=%d, вверх=%d "
                 "(асимметрия = баг плейтеста 2026-08-19)\n",
                 down.removed, up.removed);
    // Плита обязана остановить пулю в обе стороны — сквозняк был бы
    // отдельным дефектом, не этим.
    CHECK(!up.alive);
    CHECK(!down.alive);
    CHECK(down.removed > 0);   // сверху плита в пределах шага от грани — скол есть
    CHECK(up.removed > 0);     // КРАСНЫЙ до фикса: карв у нижней грани, материя в 1.5 м

    build_sandwich();
    {
        SubMask& m = g.mask(CX, CY, CZ);
        std::uint64_t hole = 0;
        for (int sy = 3; sy <= 5; ++sy)
            for (int sx = 3; sx <= 5; ++sx)
                hole |= std::uint64_t{1} << (sx + sy * kSubDim);
        m.words[6] &= ~hole;
        m.words[7] &= ~hole;
    }
    const ShotOut through =
        fire_and_carve(vec3{41.0f, 41.0f, 17.0f}, vec3{0.0f, 0.0f, 40.0f});
    std::fprintf(stderr,
                 "[shotsub] сквозь дыру: alive=%d endZ=%.2f removed=%d "
                 "(аудит §1.1: раньше вязла в воздухе своей же дыры)\n",
                 through.alive ? 1 : 0, through.endZ, through.removed);
    CHECK(through.alive);          // пуля пережила «твёрдую» по макро-типу клетку
    CHECK(through.endZ > 22.5f);   // и честно вышла с той стороны плиты
    CHECK(through.removed == 0);   // не задев краёв дыры
}
