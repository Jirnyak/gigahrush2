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

struct MobileEmitterCell {
    std::uint32_t cell = 0;
    CellType mat = 0;
    std::uint16_t atoms = 0;
    std::uint16_t sumX = 0;
    std::uint16_t sumY = 0;
    std::uint16_t sumZ = 0;
    std::uint8_t loX = 0;
    std::uint8_t loY = 0;
    std::uint8_t loZ = 0;
    std::uint8_t hiX = 0;
    std::uint8_t hiY = 0;
    std::uint8_t hiZ = 0;
};

struct MobileEmitterField {
    static constexpr std::uint32_t kNoSlot = 0xFFFFFFFFu;
    static constexpr std::size_t kReserveCells = 4096;

    std::vector<CellType> mat;
    std::vector<std::uint32_t> slotOf;
    std::vector<MobileEmitterCell> cells;
};

inline constexpr std::size_t kMaxMobileLightClusters = 512;

// Полный субвоксельный скан этажа. Зовётся при постройке этажа рядом с
// refresh_floor_props ([main.cpp]) — и больше НИГДЕ: в кадре поле латается.
void rebuild_emitter_field(const World& world, EmitterField& f);

bool patch_emitter_field(const World& world, EmitterField& f,
                         const std::uint32_t* dirty, std::size_t n);

std::vector<BakedLight> bake_material_lights(const World& world,
                                             const EmitterField& f,
                                             EmitterClusters& c);

void rebuild_mobile_emitter_field(const World& world, MobileEmitterField& f);

void patch_mobile_emitter_field(const World& world, MobileEmitterField& f,
                                const std::uint32_t* dirty, std::size_t n);

void collect_mobile_emitter_lights(
    const MobileEmitterField& f, const vec3& cullCenter, float cullRadiusM,
    std::vector<BakedLight>& out,
    std::size_t maxLights = kMaxMobileLightClusters);

} // namespace giga::game
