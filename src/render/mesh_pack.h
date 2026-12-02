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
