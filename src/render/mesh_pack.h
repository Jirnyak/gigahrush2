// mesh_pack.h — части моделей в каталоге мешей (И5 «Одной системы мешей»,
// [markoaudit/plans/bodies.md]; CANON S28.5).
//
// Данные пишет офлайн-конвертер tools/gen_mesh_pack.py в mesh_pack_data.cpp:
// вершины в ЕДИНИЧНОМ пространстве бокса своего сегмента плана тела (тот же
// закон экземпляра, что у процедурного бокса: origin = центр части, scale =
// 2 * полугабарит), индексы и границы меша для отсечения. Номера — в
// ecs/mesh_catalog.h: меш каталога k >= kMeshProceduralCount — это запись
// kMeshPackEntries[k - kMeshProceduralCount].
#pragma once

#include <cstdint>

#include "ecs/mesh_catalog.h"

namespace giga::gpu {

struct MeshPackVertex {
    float pos[3];
    float normal[3];
    float uv[2];
};

struct MeshPackEntry {
    const char*   name;        // «силуэт.сегмент» или «силуэт.раскладка»
    std::uint32_t firstVertex;
    std::uint32_t vertexCount;
    std::uint32_t firstIndex;  // индексы локальны к своему мешу
    std::uint32_t indexCount;
    float         lo[3];       // границы в единичном пространстве
    float         hi[3];
};

inline constexpr std::uint16_t kMeshPackCount =
    kMeshCount - kMeshProceduralCount;

extern const MeshPackVertex kMeshPackVerts[];
extern const std::uint32_t  kMeshPackIndices[];
extern const MeshPackEntry  kMeshPackEntries[kMeshPackCount];

} // namespace giga::gpu
