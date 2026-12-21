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
    // «силуэт.сегмент» или «силуэт.раскладка»
    const char*   name;
    std::uint32_t firstVertex;
    std::uint32_t vertexCount;
    // индексы локальны к своему мешу
    std::uint32_t firstIndex;
    std::uint32_t indexCount;
    // границы в единичном пространстве
    float         lo[3];
    float         hi[3];
};

inline constexpr std::uint16_t kMeshPackCount =
    kMeshCount - kMeshProceduralCount;

extern const MeshPackVertex kMeshPackVerts[];
extern const std::uint32_t  kMeshPackIndices[];
extern const MeshPackEntry  kMeshPackEntries[kMeshPackCount];

}
