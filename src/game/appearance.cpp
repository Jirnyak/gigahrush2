#include "game/appearance.h"

#include <cstring>

#include "core/lot.h"
#include "core/rng.h"
#include "game/body_mesh_table.h"
#include "game/look_table.h"
#include "game/npc_pool.h"

namespace giga::game {

namespace {

constexpr std::uint32_t kSaltOutfit = 0x4f555446u;

std::uint8_t silhouette_for_sex(std::uint8_t sexCode) {
    // Код записи -> буква колонки `sex` таблицы силуэтов; незаданный пол
    // берёт только строку «любой».
    const char want = sexCode == SexMale     ? 'm'
                      : sexCode == SexFemale ? 'f'
                                             : '\0';
    for (std::uint8_t s = 0; s < kSilhouetteCount; ++s) {
        if (kSilhouettes[s].planForm != FormId::Humanoid) continue;
        const char who = kSilhouettes[s].wearerSex;
        if (who == '\0' || who == want) return s;
    }
    return kNoSilhouette;
}

}

Appearance appearance_of(std::uint8_t sexCode, std::uint8_t age,
                         std::uint16_t faction, std::uint32_t seed,
                         std::uint8_t silhouette, std::uint8_t hair) {
    Appearance a;
    a.sex = sexCode;
    a.age = age;
    a.faction = static_cast<std::uint8_t>(faction);
    a.seed = seed;
    if (sexCode == SexUnset && silhouette < kSilhouetteCount) {
        a.silhouette = silhouette;
        for (const LookRowDef& r : kLookRows)
            if (r.silhouette == silhouette && r.layer != 0) {
                a.outfitLayer = a.hairLayer = r.layer;
                break;
            }
        return a;
    }
    a.silhouette = silhouette_for_sex(sexCode);
    if (a.silhouette == kNoSilhouette) return a;
    const std::size_t outfit =
        row_lot(kLookRuleCount, hash_u32(seed ^ kSaltOutfit), [&](std::size_t i) -> std::uint32_t {
            const LookRuleDef& r = kLookRules[i];
            const bool fits =
                r.ruleKind == LookKind::Outfit && r.ruleSilhouette == a.silhouette &&
                (r.ruleFaction == kLookAnyFaction || r.ruleFaction == faction) &&
                age >= r.ruleAgeMin && age <= r.ruleAgeMax;
            return fits ? r.ruleWeight : 0u;
        });
    if (outfit < kLookRuleCount) a.outfitLayer = kLookRules[outfit].ruleLayer;
    if (hair != 0 && kLookRows[hair - 1].silhouette == a.silhouette) {
        a.hairLayer = hair;
        // Раскладки без варианта (head) в таблице нет: головой остаётся меш сегмента
        for (const SegVariantDef& v : kSegVariants)
            if (v.silhouette == a.silhouette &&
                std::strcmp(v.layout, kLookRows[hair - 1].layout) == 0)
                a.headMesh = v.mesh;
    }
    return a;
}

}
