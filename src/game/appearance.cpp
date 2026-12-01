#include "game/appearance.h"

#include "game/body_mesh_table.h"
#include "game/npc_pool.h" // NpcSex

namespace giga::game {

std::uint8_t silhouette_for_sex(std::uint8_t sexCode) {
    // Код записи -> буква колонки `sex` таблицы силуэтов; незаданный пол
    // берёт только строку «любой».
    const char want = sexCode == SexMale     ? 'm'
                      : sexCode == SexFemale ? 'f'
                                             : '\0';
    for (std::uint8_t s = 0; s < kSilhouetteCount; ++s) {
        const char who = kSilhouettes[s].wearerSex;
        if (who == '\0' || who == want) return s;
    }
    return kNoSilhouette;
}

Appearance appearance_of(std::uint8_t sexCode) {
    Appearance a;
    a.silhouette = silhouette_for_sex(sexCode);
    return a;
}

} // namespace giga::game
