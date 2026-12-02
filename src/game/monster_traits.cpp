#include "game/monster_traits.h"

#include <cmath>

#include "core/wrap.h"
#include "game/combat.h"
#include "world/medium.h"
#include "world/types.h"

namespace giga::game {

static_assert(sizeof(MonsterTraits::resist) / sizeof(std::int8_t) == kDamageChannels,
              "MonsterTraits::resist width must match the damage channel count");

namespace {

const MonsterTraits kDefaultRow = {
    {0, 0, 0, 0, 0, 0},
    static_cast<std::uint8_t>(TerrainPref::Any),
    kNoVulnChannel,
    kTraitUnit, kTraitUnit, kTraitUnit, kTraitUnit, kTraitUnit, // ход и удар, вход
    0u, // реген в воде
    0u, // приманки
    0u, // пол урона
    0u, // вид
    0u, // строка не авторская
    0u, // хвостовой паддинг
};

} // namespace

const MonsterTraits& monster_traits(std::uint8_t kind) {
    const std::size_t i = static_cast<std::size_t>(kind);
    if (i >= kMobKindCount) return kDefaultRow;
    return kMonsterTraits[i];
}

bool cell_wet(const std::uint32_t* medium, int x, int y, int z) {
    if (!medium) return false;
    const std::size_t ci =
        macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z));
    return (medium[ci] & 0xFFFFu) >= kWetQuanta;
}

bool pos_wet(const std::uint32_t* medium, const vec3& pos) {
    if (!medium) return false;
    const float inv = 1.0f / kCellSize;
    const int cx = static_cast<int>(std::floor(pos.x * inv));
    const int cy = static_cast<int>(std::floor(pos.y * inv));
    const int cz = static_cast<int>(std::floor(pos.z * inv));
    return cell_wet(medium, cx, cy, cz);
}

float trait_wet_regen_hps(std::uint8_t kind) {
    return static_cast<float>(monster_traits(kind).wetRegenMilliHps) * 0.001f;
}

std::int16_t trait_counterplay_damage(std::uint8_t kind, std::uint8_t channel,
                                      std::int16_t base, std::int16_t maxHp) {
    const MonsterTraits& t = monster_traits(kind);
    if (t.vulnChannel == kNoVulnChannel || t.vulnFloorPct == 0u) return base;
    if (t.vulnChannel != channel) return base;
    if (maxHp <= 0) return base;   // a mob with no maximum is a spawn bug, not a plant

    // Ceiling on integers, matching the reference's Math.ceil. Computed in int so a
    // level-12 boss's 5,000 HP x 100% cannot overflow the i16 the caller passes.
    const int mx = static_cast<int>(maxHp);
    const int pct = static_cast<int>(t.vulnFloorPct);
    int floorDmg = (mx * pct + 99) / 100;
    // A 100% row is authored as "at least maxHp + 1" — an overkill rather than a hit
    // that leaves the body on exactly zero through some other rounding path.
    if (pct >= 100) floorDmg = mx + 1;
    if (floorDmg > 32767) floorDmg = 32767;
    return base >= static_cast<std::int16_t>(floorDmg)
               ? base
               : static_cast<std::int16_t>(floorDmg);
}

bool sync_monster_armour(Registry& reg, Entity e, std::uint8_t kind) {
    if (!reg.valid(e)) return false;
    const MonsterTraits& t = monster_traits(kind);

    bool any = false;
    for (std::size_t i = 0; i < kDamageChannels; ++i)
        if (t.resist[i] != 0) any = true;

    if (!any) {
        if (reg.all_of<Armour>(e)) reg.remove<Armour>(e);
        return false;
    }

    Armour a;
    for (std::size_t i = 0; i < kDamageChannels; ++i) a.resist[i] = t.resist[i];
    // Idempotent: emplace_or_replace, so a second call cannot stack or assert.
    reg.emplace_or_replace<Armour>(e, a);
    return true;
}

} // namespace giga::game
