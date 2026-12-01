// body_look.h — меш и слой атласа части тела по её виду (И5в, CANON S28.8).
//
// Чистые функции над `Appearance` (ядро) и таблицей силуэтов (кодоген
// tools/gen_mesh_pack.py) — ступень ТАБЛИЦ (T): их зовут и проход позы живого
// (тела), и сборка трупа (пропы), поэтому выбор не может жить в
// `appearance` (тела, он читает строку записи).
#pragma once

#include <cstdint>

#include "ecs/components.h" // Appearance
#include "game/body_mesh_table.h"

namespace giga::game {

// Голова (сегмент причёски) — вариант головы вида, прочие — меш сегмента
// силуэта. Без силуэта — kMeshNone (зовущий рисует примитивом плана).
inline std::uint16_t body_part_mesh(const Appearance& a, std::uint16_t seg) {
    if (a.silhouette >= kSilhouetteCount) return kMeshNone;
    const SilhouetteDef& sd = kSilhouettes[a.silhouette];
    if (seg >= sd.segCount) return kMeshNone;
    if (seg == sd.hairSeg && a.headMesh != kMeshNone) return a.headMesh;
    return static_cast<std::uint16_t>(sd.firstMesh + seg);
}

// Слой атласа части: причёска на сегменте причёски, наряд на остальных;
// 0 — атласа нет (часть красится цветом `Renderable`).
inline std::uint16_t body_part_layer(const Appearance& a, std::uint16_t seg) {
    if (a.silhouette >= kSilhouetteCount) return 0;
    const SilhouetteDef& sd = kSilhouettes[a.silhouette];
    if (seg >= sd.segCount) return 0;
    return seg == sd.hairSeg ? a.hairLayer : a.outfitLayer;
}

} // namespace giga::game
