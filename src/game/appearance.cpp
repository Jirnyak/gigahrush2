#include "game/appearance.h"

#include <cstring>

#include "game/body_mesh_table.h"
#include "game/look_table.h"
#include "game/npc_pool.h" // NpcSex
#include "game/prop_form_table.h"

namespace giga::game {

namespace {

// Соли выбора — те же, что у look_of генератора: наряд 1, причёска 2,
// голова 3 (голова после причёски: правило `with`).
constexpr std::uint32_t kSaltOf[3] = {1u, 2u, 3u};
constexpr std::size_t kMaxCandidates = 16;

bool same(const char* a, const char* b) { return std::strcmp(a, b) == 0; }

// Выбор предмета вида: кандидаты — имена правил (вид, силуэт) в порядке
// первого появления; вес имени — первая строка, чьи условия совпали; затем
// накопленные веса и порог хеша (pick генератора: w = max(w, 0) + 1e-9).
const char* pick(LookKind kind, std::uint8_t sil, std::uint16_t faction,
                 std::uint8_t age, const char* hair, std::uint32_t seed) {
    const char* names[kMaxCandidates];
    double w[kMaxCandidates];
    std::size_t n = 0;
    for (std::uint16_t i = 0; i < kLookRuleCount; ++i) {
        const LookRuleDef& r = kLookRules[i];
        if (r.ruleKind != kind || r.ruleSilhouette != sil) continue;
        std::size_t k = 0;
        while (k < n && !same(names[k], r.ruleName)) ++k;
        if (k == n) {
            if (n == kMaxCandidates) continue;
            names[n] = r.ruleName;
            w[n] = -1.0; // «ни одна строка не совпала»
            ++n;
        }
        if (w[k] >= 0.0) continue; // имя уже взвешено первой подходящей
        const bool facOk =
            r.ruleFaction == kLookAnyFaction || r.ruleFaction == faction;
        const bool ageOk = age >= r.ruleAgeMin && age <= r.ruleAgeMax;
        const bool withOk = r.ruleWithHair[0] == '\0' ||
                            (hair != nullptr && same(r.ruleWithHair, hair));
        if (facOk && ageOk && withOk) w[k] = static_cast<double>(r.ruleWeight);
    }
    if (n == 0) return nullptr;
    double sum = 0.0;
    for (std::size_t k = 0; k < n; ++k) {
        w[k] = (w[k] > 0.0 ? w[k] : 0.0) + 1e-9;
        sum += w[k];
    }
    const double r = look_hash01(seed, kSaltOf[static_cast<int>(kind)]);
    double c = 0.0;
    for (std::size_t k = 0; k < n; ++k) {
        c += w[k] / sum;
        if (c > r) return names[k];
    }
    return names[n - 1];
}

std::uint16_t layer_of(const char* kind, std::uint8_t sil, const char* layout,
                       const char* name) {
    for (std::uint16_t i = 0; i < kBodyAtlasLayers; ++i) {
        const LookRowDef& r = kLookRows[i];
        if (r.silhouette == sil && same(r.kind, kind) && same(r.name, name) &&
            (layout == nullptr || same(r.layout, layout)))
            return r.layer;
    }
    return 0;
}

} // namespace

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

double look_hash01(std::uint32_t seed, std::uint32_t salt) {
    std::uint32_t h = (seed * 73856093u) ^ (salt * 19349663u) ^
                      (4242u * 2654435761u);
    h = (h ^ (h >> 13)) * 1274126177u;
    h = h ^ (h >> 16);
    return static_cast<double>(h & 0xFFFFu) / 65535.0;
}

Appearance appearance_of(std::uint8_t sexCode, std::uint8_t age,
                         std::uint16_t faction, std::uint32_t seed) {
    Appearance a;
    a.sex = sexCode;
    a.age = age;
    a.faction = static_cast<std::uint8_t>(faction);
    a.seed = seed;
    a.silhouette = silhouette_for_sex(sexCode);
    if (a.silhouette == kNoSilhouette) return a;
    const SilhouetteDef& sd = kSilhouettes[a.silhouette];
    const char* outfit = pick(LookKind::Outfit, a.silhouette, faction, age,
                              nullptr, seed);
    const char* hair = pick(LookKind::Hair, a.silhouette, faction, age,
                            nullptr, seed);
    const char* head = pick(LookKind::Head, a.silhouette, faction, age, hair,
                            seed);
    if (outfit != nullptr)
        a.outfitLayer = layer_of("outfit", a.silhouette, nullptr, outfit);
    if (head != nullptr && sd.hairSeg != 0xFFu) {
        // Голова — вариант своей раскладки (head_round, head_bun) или меш
        // сегмента, когда раскладка названа именем сегмента.
        for (std::uint16_t v = 0; v < kSegVariantCount; ++v)
            if (kSegVariants[v].silhouette == a.silhouette &&
                same(kSegVariants[v].layout, head))
                a.headMesh = kSegVariants[v].mesh;
        if (hair != nullptr)
            a.hairLayer = layer_of("hair", a.silhouette, head, hair);
    }
    return a;
}

} // namespace giga::game
