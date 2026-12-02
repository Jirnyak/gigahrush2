#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "core/math.h"
#include "world/macro_grid.h"

namespace giga {
class World;
}

namespace giga::game {

struct BakedLight {
    vec3  pos{0.0f, 0.0f, 0.0f};
    float radiusM = 0.0f;
    vec3  color{1.0f, 1.0f, 1.0f}; // = альбедо материала: неон светит как покрашен
    float intensity = 0.0f;
    // Устойчивый id компоненты (см. EmitterClusters): по нему статик-таблица
    // узнаёт «ту же лампу» между пересборками — позиция в матчинге не участвует.
    std::uint32_t id = 0;
};

struct EmitterField {
    std::vector<CellType> mat;
    std::vector<std::uint32_t> cells;
    std::vector<SubMask> emitMask;
};

struct EmitterClusters {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> atomOwner;
    std::uint32_t nextId = 0;
};

// Полный субвоксельный скан этажа. Зовётся при постройке этажа рядом с
// refresh_floor_props ([main.cpp]) — и больше НИГДЕ: в кадре поле латается.
void rebuild_emitter_field(const World& world, EmitterField& f);

bool patch_emitter_field(const World& world, EmitterField& f,
                         const std::uint32_t* dirty, std::size_t n);

std::vector<BakedLight> bake_material_lights(const World& world,
                                             const EmitterField& f,
                                             EmitterClusters& c);

} // namespace giga::game
