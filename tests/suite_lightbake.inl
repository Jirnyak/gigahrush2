#include <cmath>
#include <cstring>

#include "game/light_bake.h"
#include "world/destruct.h"
#include "world/material_props.h"
#include <algorithm>
#include "world/materials.h"
#include "world/world.h"

static void test_light_bake_clusters() {
    World w;
    game::EmitterField field;
    game::EmitterClusters clusters;
    game::rebuild_emitter_field(w, field);
    CHECK(field.cells.empty());
    CHECK(game::bake_material_lights(w, field, clusters).empty());

    // Полоса неона 5 ячеек вдоль x: (10..14, 20, 30). fill_cell, не set_cell:
    // светят АТОМЫ, атом обязан существовать в маске присутствия.
    auto& g = w.grid();
    for (int i = 0; i < 5; ++i) g.fill_cell(10 + i, 20, 30, material_row("neon_tube"));
    game::rebuild_emitter_field(w, field);
    CHECK(field.cells.size() == 5);
    CHECK(std::is_sorted(field.cells.begin(), field.cells.end()));
    CHECK(field.emitMask.size() == field.cells.size());
    for (std::uint32_t c : field.cells) CHECK(field.mat[c] == material_row("neon_tube"));
    auto lights = game::bake_material_lights(w, field, clusters);
    CHECK(lights.size() == 1);
    const std::uint32_t stripId = lights[0].id;
    // Центроид середины полосы: атомы x 80..119, ((80+119)/2 + 0.5) * 0.25 = 25.
    CHECK(std::fabs(lights[0].pos.x - 25.0f) < 1e-3f);
    CHECK(std::fabs(lights[0].pos.y - 41.0f) < 1e-3f);
    CHECK(std::fabs(lights[0].pos.z - 61.0f) < 1e-3f);
    // Радиус = табличный + полудиагональ экстента (40 x 8 x 8 атомов = 5,1,1 м
    // полуразмеры): выведено, не подобрано.
    const float tableR =
        static_cast<float>(kMatLightRadiusMm[material_row("neon_tube")]) * 0.001f;
    CHECK(std::fabs(lights[0].radiusM - (tableR + std::sqrt(27.0f))) < 1e-3f);
    const float tableI =
        static_cast<float>(kMatLightIntensityE3[material_row("neon_tube")]) * 0.001f;
    const float r1 = tableR + std::sqrt(3.0f);
    {
        const float rr = r1 / (tableR + std::sqrt(27.0f));
        CHECK(std::fabs(lights[0].intensity - tableI * 5.0f * rr * rr * rr) <
              1e-4f);
    }
    // Цвет источника = альбедо материала, переведённое в линейный.
    CHECK(std::fabs(lights[0].color.y -
                    display_to_linear(vec3{kMatAlbedoR[material_row("neon_tube")], kMatAlbedoG[material_row("neon_tube")],
                                           kMatAlbedoB[material_row("neon_tube")]}).y) < 1e-4f);

    // Отдельное пятно в другом углу — второй кластер, не слившийся, с НОВЫМ id.
    g.fill_cell(60, 60, 60, material_row("neon_tube"));
    game::rebuild_emitter_field(w, field);
    lights = game::bake_material_lights(w, field, clusters);
    CHECK(lights.size() == 2);
    CHECK(lights[0].id == stripId);
    const std::uint32_t spotId = lights[1].id;
    CHECK(spotId != stripId);

    g.clear_cell(14, 20, 30);
    g.fill_cell(61, 60, 60, material_row("neon_tube")); // пятно подросло
    const std::uint32_t dirty[] = {
        static_cast<std::uint32_t>(macro_index(14, 20, 30)),
        static_cast<std::uint32_t>(macro_index(61, 60, 60)),
        static_cast<std::uint32_t>(macro_index(5, 5, 5)), // непричастная
    };
    CHECK(game::patch_emitter_field(w, field, dirty, 3));
    game::EmitterField fresh;
    game::rebuild_emitter_field(w, fresh);
    CHECK(field.mat == fresh.mat);
    CHECK(field.cells == fresh.cells);
    CHECK(field.emitMask.size() == fresh.emitMask.size());
    for (std::size_t i = 0; i < field.emitMask.size(); ++i)
        CHECK(std::memcmp(field.emitMask[i].words, fresh.emitMask[i].words,
                          sizeof(field.emitMask[i].words)) == 0);
    lights = game::bake_material_lights(w, field, clusters);
    CHECK(lights.size() == 2);
    // ИДЕНТИЧНОСТЬ: полоса похудела — id тот же; пятно выросло — id тот же.
    CHECK(lights[0].id == stripId);
    CHECK(lights[1].id == spotId);
    // Повторный патч тех же ячеек — мир не менялся, поле молчит.
    CHECK(!game::patch_emitter_field(w, field, dirty, 3));

    g.clear_cell(12, 20, 30);
    {
        const std::uint32_t d[] = {
            static_cast<std::uint32_t>(macro_index(12, 20, 30))};
        CHECK(game::patch_emitter_field(w, field, d, 1));
    }
    lights = game::bake_material_lights(w, field, clusters);
    CHECK(lights.size() == 3);
    std::uint32_t leftId = 0, rightId = 0;
    for (const auto& l : lights) {
        if (std::fabs(l.pos.x - 22.0f) < 0.3f) leftId = l.id;  // ячейки 10-11
        if (std::fabs(l.pos.x - 27.0f) < 0.3f) rightId = l.id; // ячейка 13
    }
    CHECK(leftId == stripId);
    CHECK(rightId != stripId && rightId != spotId);

    // СЛИЯНИЕ: вернули середину — части срослись, выжил младший id (stripId).
    g.fill_cell(12, 20, 30, material_row("neon_tube"));
    {
        const std::uint32_t d[] = {
            static_cast<std::uint32_t>(macro_index(12, 20, 30))};
        CHECK(game::patch_emitter_field(w, field, d, 1));
    }
    lights = game::bake_material_lights(w, field, clusters);
    CHECK(lights.size() == 2);
    bool sawStrip = false, sawDead = false;
    for (const auto& l : lights) {
        sawStrip = sawStrip || l.id == stripId;
        sawDead = sawDead || l.id == rightId;
    }
    CHECK(sawStrip);
    CHECK(!sawDead);

    {
        g.fill_cell(70, 70, 70, material_row("neon_tube"));
        const std::uint32_t d[] = {
            static_cast<std::uint32_t>(macro_index(70, 70, 70))};
        CHECK(game::patch_emitter_field(w, field, d, 1));
        lights = game::bake_material_lights(w, field, clusters);
        CHECK(lights.size() == 3);
        std::uint32_t soloId = 0;
        for (const auto& l : lights)
            if (l.id != stripId && l.id != spotId) soloId = l.id;
        // ЯКОРЬ ЯРКОСТИ: одна полная ячейка светит ровно табличной
        // интенсивностью (N = 512, R = R₁ — оба множителя единичные).
        for (const auto& l : lights)
            if (l.id == soloId) CHECK(std::fabs(l.intensity - tableI) < 1e-4f);
        SubMask& m = g.mask(70, 70, 70);
        m.clear_all();
        for (int sy = 0; sy < kSubDim; ++sy)
            for (int sx = 0; sx < kSubDim; ++sx) {
                m.set(sub_bit(sx, sy, 0));
                m.set(sub_bit(sx, sy, kSubDim - 1));
            }
        for (int sz = 1; sz < kSubDim - 1; ++sz) m.set(sub_bit(0, 0, sz));
        CHECK(game::patch_emitter_field(w, field, d, 1));
        lights = game::bake_material_lights(w, field, clusters);
        for (const auto& l : lights)
            if (l.id == soloId)
                CHECK(std::fabs(l.intensity - tableI * (134.0f / 512.0f)) <
                      1e-4f);
        m.clear_all();
        m.set(sub_bit(0, 0, 0));
        CHECK(game::patch_emitter_field(w, field, d, 1));
        lights = game::bake_material_lights(w, field, clusters);
        CHECK(lights.size() == 3);
        bool found = false;
        for (const auto& l : lights)
            if (l.id == soloId) {
                found = true;
                // Атом (0,0,0) ячейки 70: (70*8 + 0.5) * 0.25 = 140.125.
                CHECK(std::fabs(l.pos.x - 140.125f) < 1e-3f);
            }
        CHECK(found);
    }

    {
        g.mask(90, 90, 90).set(sub_bit(7, 0, 0));
        set_sub_material(w, 90, 90, 90, 7, 0, 0, material_row("neon_tube"));
        g.mask(91, 90, 90).set(sub_bit(1, 0, 0));
        set_sub_material(w, 91, 90, 90, 1, 0, 0, material_row("neon_tube"));
        const std::uint32_t d[] = {
            static_cast<std::uint32_t>(macro_index(90, 90, 90)),
            static_cast<std::uint32_t>(macro_index(91, 90, 90))};
        CHECK(game::patch_emitter_field(w, field, d, 2));
        lights = game::bake_material_lights(w, field, clusters);
        CHECK(lights.size() == 5);
    }

    // Шов тора: полоса 126,127,0,1 по x — один кластер, центроид на шве
    // (x = 0 м), а не размазанный на полмира.
    World w2;
    auto& g2 = w2.grid();
    for (int i = -2; i < 2; ++i) g2.fill_cell(i, 5, 5, material_row("neon_tube"));
    game::EmitterField f2;
    game::EmitterClusters c2;
    game::rebuild_emitter_field(w2, f2);
    auto seam = game::bake_material_lights(w2, f2, c2);
    CHECK(seam.size() == 1);
    CHECK(std::fabs(seam[0].pos.x - 0.0f) < 1e-3f);
}
