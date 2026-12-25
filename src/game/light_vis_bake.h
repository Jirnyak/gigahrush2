#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "world/macro_grid.h"
#include "world/material_props.h"
#include "world/types.h"

namespace giga::game {

inline constexpr int kLightVisDim = kMacroDim / 2;
inline constexpr std::size_t kLightVisCells =
    static_cast<std::size_t>(kLightVisDim) * kLightVisDim * kLightVisDim;
// 4 м
inline constexpr float kLightVisCellM = kCellSize * 2.0f;
// 256 Б клетки светосетки / 4 Б на слот − 1 слот счёта = 63; рендер сверяет своим static_assert
inline constexpr std::uint32_t kLightVisCellSlots = 63u;

inline std::size_t light_vis_index(int x, int y, int z) {
    x &= (kLightVisDim - 1);
    y &= (kLightVisDim - 1);
    z &= (kLightVisDim - 1);
    return static_cast<std::size_t>(x) +
           static_cast<std::size_t>(y) * kLightVisDim +
           static_cast<std::size_t>(z) * kLightVisDim * kLightVisDim;
}

// Всё, что флуду нужно знать о лампе. Индекс в массиве = стабильный id слота
// статик-таблицы света (та же нумерация, что uPointLights[0..staticCount)).
struct LightVisLamp {
    vec3 pos{0.0f, 0.0f, 0.0f};
    float radiusM = 0.0f;
    vec3 color{1.0f, 1.0f, 1.0f};
};

// тот же сентинель «омни», что w = -2 у dirCone шейдера: косинус конуса не бывает меньше -1
inline constexpr float kLampOmni = -2.0f;

struct HandLamp {
    vec3 pos{0.0f, 0.0f, 0.0f};
    vec3 dir{1.0f, 0.0f, 0.0f};
    vec3 color{1.0f, 1.0f, 1.0f};
    float radiusM = 0.0f;
    float level = 0.0f;
    float cosOuter = kLampOmni;
    std::uint8_t flicker = 0;
    std::uint32_t seed = 0;
};

struct LampTable {
    std::vector<LightVisLamp> lamps;
    std::vector<float> base;
    // мерцание сюда не входит: оно функция времени рендера, тело судится без него
    std::vector<float> level;
    std::vector<HandLamp> hands;
};

inline const float* lamp_levels_of(const LampTable& t) {
    return t.level.size() == t.lamps.size() ? t.level.data() : nullptr;
}

// CMake вычитывает эту строку в GIGA_LAMP_DILATED_BIT шейдера — имя и форму не менять
inline constexpr std::uint32_t kLampDilatedBit = 0x80000000u;
inline constexpr std::uint32_t kLampIdMask = kLampDilatedBit - 1u;

// Клетки с прозрачной твердью: свет держит только остальное твёрдое клетки
struct LightHold {
    std::vector<std::uint64_t> marked;
    std::vector<std::uint32_t> cells;
    std::vector<SubMask> holds;

    const SubMask* at(std::size_t ci) const {
        if (marked.empty() || ((marked[ci >> 6] >> (ci & 63u)) & 1u) == 0u) return nullptr;
        const auto it = std::lower_bound(cells.begin(), cells.end(), ci);
        return &holds[static_cast<std::size_t>(it - cells.begin())];
    }
    std::size_t bytes() const {
        return marked.capacity() * sizeof(std::uint64_t) +
               cells.capacity() * sizeof(std::uint32_t) + holds.capacity() * sizeof(SubMask);
    }
};

struct LightVisBake {
    std::vector<std::uint32_t> cells;
    std::uint32_t slots = 0;
    std::uint32_t lampCount = 0;
    // максимальный радиус статика — вход дренажа карва
    float rMaxM = 0.0f;
    std::uint32_t litCells = 0;
    // клеток с достижимыми > slots (вслух!)
    std::uint32_t overflowCells = 0;
    std::uint32_t maxPerCell = 0;
    float meanPerCell = 0.0f;
    // Средняя длина УПАКОВАННОГО списка (после top-K+кластеры) — то, что
    // реально платит пиксель; сравнивать с meanPerCell (достижимых).
    float packedMeanPerCell = 0.0f;
    float bakeMs = 0.0f;
    std::vector<float> lux;
    std::vector<float> luxLevel;
    std::vector<LightVisLamp> luxLamps;
    const LightHold* hold = nullptr;

    bool valid() const { return !cells.empty(); }
    std::size_t resident_bytes() const {
        return cells.capacity() * sizeof(std::uint32_t) +
               (lux.capacity() + luxLevel.capacity()) * sizeof(float) +
               luxLamps.capacity() * sizeof(LightVisLamp);
    }
};

float light_at(const LightVisBake& vis, const LampTable& t, const MacroGrid& grid,
               const vec3& p);

void bake_light_visibility(const MacroGrid& grid, const LightHold& hold,
                           const LightVisLamp* lamps,
                           const float* levels, std::size_t lampCount,
                           std::uint32_t slots, LightVisBake& out, int threads = 0,
                           const std::atomic<bool>* cancel = nullptr);

std::uint64_t light_vis_cache_key(const MacroGrid& grid, const LightHold& hold,
                                  const LightVisLamp* lamps, const float* levels,
                                  std::size_t lampCount, std::uint32_t slots);
void light_vis_cache_encode(const LightVisBake& b, std::uint64_t key,
                            std::vector<std::uint8_t>& out);
bool light_vis_cache_decode(const std::uint8_t* bytes, std::size_t len,
                            std::uint64_t key, LightVisBake& out);

struct LightVisPatch {
    struct Hit {
        std::uint32_t cell;
        std::uint32_t lamp;
        // light_cell_score — та же формула, что в полном бейке
        float score;
    };
    // отсортированы (cell, lamp) — детерминизм слияния
    std::vector<Hit> hits;
    std::uint32_t affectedLamps = 0;
    float bakeMs = 0.0f;
};

void bake_light_visibility_patch(const MacroGrid& grid, const LightHold& hold,
                                 const LightVisLamp* lamps,
                                 std::size_t lampCount,
                                 const std::uint32_t* carvedCells,
                                 std::size_t nCarved, LightVisPatch& out,
                                 int threads = 0,
                                 const std::atomic<bool>* cancel = nullptr);

std::size_t light_vis_apply_patch(LightVisBake& live,
                                  const LightVisPatch& patch,
                                  const LightVisLamp* lamps,
                                  std::size_t lampCount,
                                  std::vector<std::uint32_t>* changedCells);

}
