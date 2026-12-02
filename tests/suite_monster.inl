#include "game/combat.h"
#include "game/floor_gen.h"
#include "game/floor_spec.h"
#include "game/mob_behaviour.h"
#include "game/mob_spawn.h"
#include "game/mob_table.h"
#include "game/monster_traits.h"
#include "game/npc_pool.h"
#include "world/medium.h"
#include "world/field.h"
#include "world/world.h"

namespace monster_detail {

inline int cell_of(float world1d) {
    return wrap_macro(static_cast<int>(std::floor(world1d / kCellSize)));
}

inline Entity damage_fixture(Registry& reg, MobKind k) {
    const std::uint16_t hp = mob_def(k).hp;
    const Entity e = reg.create();
    reg.emplace<MobRef>(e, MobRef{static_cast<std::uint8_t>(k), 1,
                                  static_cast<std::int16_t>(hp),
                                  static_cast<std::int16_t>(hp)});
    sync_monster_armour(reg, e, static_cast<std::uint8_t>(k));
    return e;
}

inline std::int16_t mob_hp(const Registry& reg, Entity e) {
    return reg.get<const MobRef>(e).hp;
}

inline bool wall_paced(std::size_t k) {
    const MobDef& d = kMobTable[k];
    return wall_query_needed(d.aiFlags, static_cast<MobBehaviour>(d.behaviour));
}

inline bool water_paced(std::size_t k) {
    const MonsterTraits& t = kMonsterTraits[k];
    return t.wetMoveX100 != kTraitUnit || t.dryMoveX100 != kTraitUnit;
}

inline bool has_vuln(std::size_t k) {
    const MonsterTraits& t = kMonsterTraits[k];
    return t.vulnChannel != kNoVulnChannel && t.vulnFloorPct > 0u;
}

inline bool near_eq(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

} // namespace monster_detail

static void test_monster_all() {
    using namespace monster_detail;

    {
        std::size_t misindexed = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k)
            if (kMonsterTraits[k].kind != static_cast<std::uint8_t>(k)) ++misindexed;
        // Ложный ответ значил бы, что `monster_traits(k)` выдаёт черты ЧУЖОГО
        // монстра — проверяется на данных КАК ПОСТАВЛЕНЫ, не как задуманы.
        CHECK(misindexed == 0u);
        static_assert(sizeof(MonsterTraits) == 26u, "row size moved");
        static_assert(sizeof(MonsterTraits::resist) / sizeof(std::int8_t) ==
                          kDamageChannels,
                      "MonsterTraits::resist width must match the damage channels");

        std::size_t inert = 0, authored = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k) {
            const MonsterTraits& t = kMonsterTraits[k];
            if (t.authored == 0u) continue;
            ++authored;
            bool anyRes = false;
            for (std::size_t c = 0; c < kDamageChannels; ++c)
                if (t.resist[c] != 0) anyRes = true;
            const bool changesSomething =
                anyRes ||
                t.terrain != static_cast<std::uint8_t>(TerrainPref::Any) ||
                has_vuln(k) || t.baitMask != 0u ||
                t.wetMoveX100 != kTraitUnit || t.dryMoveX100 != kTraitUnit ||
                t.wetDmgX100 != kTraitUnit || t.dryDmgX100 != kTraitUnit ||
                t.wetIncomingX100 != kTraitUnit || t.wetRegenMilliHps != 0u;
            if (!changesSomething) ++inert;
        }
        std::fprintf(stderr,
                     "[monster] %zu of %zu kinds authored, %zu inert rows, "
                     "table %zu B\n",
                     authored, static_cast<std::size_t>(kMobKindCount), inert,
                     sizeof(MonsterTraits) * kMobKindCount);
        CHECK(inert == 0u);
        CHECK(authored == kMonsterTraitRows);

    }

    {
        const MonsterTraits& def = monster_traits(static_cast<std::uint8_t>(255));
        CHECK(def.authored == 0u);
        CHECK(def.wetMoveX100 == kTraitUnit && def.dryMoveX100 == kTraitUnit);
        CHECK(def.vulnChannel == kNoVulnChannel);
        CHECK(def.baitMask == 0u);
        CHECK(def.terrain == static_cast<std::uint8_t>(TerrainPref::Any));

        for (int bad : {69, 70, 128, 200, 254, 255}) {
            const std::uint8_t k = static_cast<std::uint8_t>(bad);
            // Identity, not equality: an out-of-range kind must get THE default row
            // object, so there is no second copy that could drift from it.
            CHECK(&monster_traits(k) == &def);
            CHECK(near_eq(trait_wet_regen_hps(k), 0.0f));
            // A hit on an unknown kind is passed through untouched, at every channel.
            for (std::uint8_t ch = 0; ch < kDamageChannels; ++ch)
                CHECK(trait_counterplay_damage(k, ch, 7, 100) == 7);
        }
        // And installing armour for an unknown kind attaches nothing rather than
        // reading past the table.
        {
            Registry reg;
            const Entity e = reg.create();
            CHECK(!sync_monster_armour(reg, e, 200u));
            CHECK(!reg.all_of<Armour>(e));
            // An invalid entity is refused rather than emplaced onto.
            CHECK(!sync_monster_armour(reg, entt::null, 57u));
        }
    }

    {
        Registry reg;
        NpcPool pool;

        const Entity armoured = damage_fixture(reg, MobKind::ZakalennayaArmatura);
        const Entity control = damage_fixture(reg, MobKind::Nightmare);
        CHECK(reg.all_of<Armour>(armoured));
        // 68 of 69 kinds carry NO component, which is what keeps the miss a miss.
        CHECK(!reg.all_of<Armour>(control));

        const std::int16_t base = mob_hp(reg, armoured);
        const DamageResult weak =
            apply_damage(reg, pool, armoured, 100, DamageChannel::Kinetic, entt::null);
        const std::int16_t afterWeak = mob_hp(reg, armoured);
        const DamageResult heavy =
            apply_damage(reg, pool, armoured, 100, DamageChannel::Buckshot, entt::null);
        const std::int16_t afterHeavy = mob_hp(reg, armoured);

        const DamageResult ctlWeak =
            apply_damage(reg, pool, control, 100, DamageChannel::Kinetic, entt::null);

        std::fprintf(stderr,
                     "[monster] Zakalennaya %d hp: kinetic 100 -> -%d (x%.2f), "
                     "buckshot 100 -> -%d (x%.2f); unarmoured control -%d\n",
                     static_cast<int>(base), static_cast<int>(weak.applied),
                     static_cast<double>(weak.applied) / 100.0,
                     static_cast<int>(heavy.applied),
                     static_cast<double>(heavy.applied) / 100.0,
                     static_cast<int>(ctlWeak.applied));

        // 0.28 and 0.68 verbatim from monster_armor.ts WEAK/HEAVY_DAMAGE_MULT.
        CHECK(weak.applied == 28);
        CHECK(heavy.applied == 68);
        CHECK(weak.blocked == 72 && heavy.blocked == 32);
        CHECK(afterWeak == static_cast<std::int16_t>(base - 28));
        CHECK(afterHeavy == static_cast<std::int16_t>(base - 28 - 68));
        CHECK(ctlWeak.applied == 100);   // the control takes it all

        const Entity psiTarget = damage_fixture(reg, MobKind::ZakalennayaArmatura);
        const DamageResult psi =
            apply_damage(reg, pool, psiTarget, 100, DamageChannel::Psi, entt::null);
        CHECK(psi.applied == 100);

        CHECK(sync_monster_armour(reg, armoured, static_cast<std::uint8_t>(
                                                    MobKind::ZakalennayaArmatura)));
        CHECK(reg.get<const Armour>(armoured).resist[0] == 72);
        CHECK(!sync_monster_armour(reg, armoured,
                                   static_cast<std::uint8_t>(MobKind::Nightmare)));
        CHECK(!reg.all_of<Armour>(armoured));

        std::size_t armouredKinds = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k) {
            const MonsterTraits& t = kMonsterTraits[k];
            for (std::size_t c = 0; c < kDamageChannels; ++c)
                if (t.resist[c] != 0) { ++armouredKinds; break; }
        }
        CHECK(armouredKinds == 1u);
    }

    {
        Registry reg;
        NpcPool pool;

        const std::uint8_t plant = static_cast<std::uint8_t>(MobKind::Borshchevik);
        const std::int16_t plantHp =
            static_cast<std::int16_t>(mob_def(MobKind::Borshchevik).hp);
        // ceil(62 * 0.44) = 28.
        const std::int16_t torch = trait_counterplay_damage(
            plant, static_cast<std::uint8_t>(DamageChannel::Fire), 5, plantHp);
        const std::int16_t rifle = trait_counterplay_damage(
            plant, static_cast<std::uint8_t>(DamageChannel::Kinetic), 5, plantHp);
        std::fprintf(stderr,
                     "[monster] Borshchevik %d hp: 5-dmg fire -> %d (floor 44%%), "
                     "5-dmg kinetic -> %d\n",
                     static_cast<int>(plantHp), static_cast<int>(torch),
                     static_cast<int>(rifle));
        CHECK(torch == 28);
        CHECK(rifle == 5);          // the wrong channel is passed through untouched
        // A hit already above the floor is NOT scaled up — the floor is a minimum, not
        // a bonus, or a flamethrower would one-shot a boss.
        CHECK(trait_counterplay_damage(
                  plant, static_cast<std::uint8_t>(DamageChannel::Fire), 900,
                  plantHp) == 900);

        // End to end: three 5-damage fire swings kill it, and one 60-damage kinetic
        // round does not.
        const Entity burned = damage_fixture(reg, MobKind::Borshchevik);
        int swings = 0;
        while (mob_hp(reg, burned) > 0 && swings < 16) {
            const std::int16_t maxHp = reg.get<const MobRef>(burned).maxHp;
            const std::int16_t dmg = trait_counterplay_damage(
                plant, static_cast<std::uint8_t>(DamageChannel::Fire), 5, maxHp);
            apply_damage(reg, pool, burned, dmg, DamageChannel::Fire, entt::null);
            ++swings;
        }
        std::fprintf(stderr, "[monster] 5-dmg torch kills Borshchevik in %d swings\n",
                     swings);
        CHECK(swings == 3);
        CHECK(reg.all_of<Dead>(burned));

        const Entity shot = damage_fixture(reg, MobKind::Borshchevik);
        apply_damage(reg, pool, shot, 60, DamageChannel::Kinetic, entt::null);
        CHECK(!reg.all_of<Dead>(shot));   // 62 hp, so 60 leaves 2

        // The two 100% rows are a GUARANTEED kill from full health, which is what
        // `maxHp + 1` means and why the column is not clamped at 100.
        for (MobKind k : {MobKind::FogShark, MobKind::Swarm}) {
            const Entity e = damage_fixture(reg, k);
            const std::int16_t maxHp = reg.get<const MobRef>(e).maxHp;
            const std::int16_t d = trait_counterplay_damage(
                static_cast<std::uint8_t>(k),
                static_cast<std::uint8_t>(DamageChannel::Fire), 1, maxHp);
            CHECK(d == static_cast<std::int16_t>(maxHp + 1));
            const DamageResult r =
                apply_damage(reg, pool, e, d, DamageChannel::Fire, entt::null);
            CHECK(r.lethal);
            std::fprintf(stderr,
                         "[monster] %s: 1-dmg fire -> %d, kills %d hp outright\n",
                         mob_name(k), static_cast<int>(d), static_cast<int>(maxHp));
        }

        // Exactly four kinds are authored vulnerable, all of them on FIRE.
        std::size_t vulnKinds = 0, nonFire = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k) {
            if (!has_vuln(k)) continue;
            ++vulnKinds;
            if (kMonsterTraits[k].vulnChannel !=
                static_cast<std::uint8_t>(DamageChannel::Fire)) ++nonFire;
        }
        CHECK(vulnKinds == 4u);
        CHECK(nonFire == 0u);
        static_assert(static_cast<std::uint8_t>(DamageChannel::Fire) == 3u,
                      "gen_monster_traits.py CHANNEL maps FIRE to 3");
        static_assert(static_cast<std::uint8_t>(DamageChannel::Kinetic) == 0u &&
                          static_cast<std::uint8_t>(DamageChannel::Buckshot) == 1u &&
                          static_cast<std::uint8_t>(DamageChannel::Energy) == 2u &&
                          static_cast<std::uint8_t>(DamageChannel::Psi) == 4u &&
                          static_cast<std::uint8_t>(DamageChannel::Chemistry) == 5u &&
                          kDamageChannels == 6u,
                      "gen_monster_traits.py CHANNEL mirrors DamageChannel order");
    }

    {

        // Лоточник is the only kind whose ARMOUR is conditional on terrain, which is
        // why it cannot ride the Armour component.
        const std::uint8_t lot = static_cast<std::uint8_t>(MobKind::Lotochnik);
        CHECK(monster_traits(lot).wetIncomingX100 == 58u);
        CHECK(near_eq(trait_wet_regen_hps(lot), 1.35f));
        // Nobody else regenerates, and nobody else has wet armour.
        std::size_t wetArmour = 0, regen = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k) {
            if (kMonsterTraits[k].wetIncomingX100 != kTraitUnit) ++wetArmour;
            if (kMonsterTraits[k].wetRegenMilliHps != 0u) ++regen;
        }
        CHECK(wetArmour == 1u && regen == 1u);

        // Exactly the six kinds carrying a wet pace bonus or a dry penalty are the six
        // allowed to spawn in water. Derived, not ported — see TerrainPref.
        std::size_t wetSpawn = 0, wetSpawnWithoutPace = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k) {
            if (kMonsterTraits[k].terrain !=
                static_cast<std::uint8_t>(TerrainPref::Wet)) continue;
            ++wetSpawn;
            if (!water_paced(k)) ++wetSpawnWithoutPace;
        }
        CHECK(wetSpawn == 5);
        CHECK(wetSpawnWithoutPace == 0u);

        // A dry world: no fluid field at all, so every query is false and no memory is
        // touched. This is the common case — most floor kinds seed no sumps.
        CHECK(!cell_wet(nullptr, 4, 5, 6));
        CHECK(!pos_wet(nullptr, vec3{10.0f, 10.0f, 10.0f}));

        World w;
        floor_declare_rules(w, -26, floor_spec(FloorKind::Padic), 4242u);
        generate_floor(w, -26, floor_spec(FloorKind::Padic), 4242u);
        floor_apply_rules(w, -26, floor_spec(FloorKind::Padic), 4242u);
        (void)floor_awaken(w);
        const std::uint32_t* wet = medium_level_data(w);
        CHECK(wet != nullptr);   // Derelict seeds sumps; if this fails the rest is moot

        int wetCells = 0, wetAndAir = 0;
        const MacroGrid& g = w.grid();
        for (int z = 0; z < kMacroDim; ++z)
            for (int y = 0; y < kMacroDim; ++y)
                for (int x = 0; x < kMacroDim; ++x) {
                    if (!cell_wet(wet, x, y, z)) continue;
                    ++wetCells;
                    if (g.cell(x, y, z) == kCellAir) ++wetAndAir;
                }
        std::fprintf(stderr,
                     "[monster] Derelict -26: %d wet cells, %d of them AIR "
                     "(standable). Wet multipliers are unreachable while that is 0.\n",
                     wetCells, wetAndAir);
        CHECK(wetCells > 0);
        CHECK(wetAndAir > 0);

        // pos_wet agrees with cell_wet on a real cell, including through the wrap. The
        // centre of a wet cell is (c + 0.5) * kCellSize.
        int probed = 0;
        for (int z = 0; z < kMacroDim && probed < 4; ++z)
            for (int y = 0; y < kMacroDim && probed < 4; ++y)
                for (int x = 0; x < kMacroDim && probed < 4; ++x) {
                    if (!cell_wet(wet, x, y, z)) continue;
                    const vec3 c{(static_cast<float>(x) + 0.5f) * kCellSize,
                                 (static_cast<float>(y) + 0.5f) * kCellSize,
                                 (static_cast<float>(z) + 0.5f) * kCellSize};
                    CHECK(pos_wet(wet, c));
                    // One full torus lap away is the same cell.
                    CHECK(pos_wet(wet, vec3{c.x + kWorldExtent, c.y, c.z}));
                    ++probed;
                }
        CHECK(probed == 4);

        Registry reg;
        rooms_declare(reg.ctx().emplace<FloorRooms>(), -26,
                      floor_spec(FloorKind::Padic), 4242u);
        const std::uint8_t danger =
            danger_for_hostility(floor_spec(FloorKind::Padic).hostility);
        const std::uint32_t heads = spawn_floor_mobs(
            reg, w, -26, danger, /*layer=*/0,
            /*seed=*/77u, /*tick=*/0, /*cap=*/256);
        CHECK(heads > 0);
        int inWater = 0;
        for (auto e : reg.view<const MobRef, const Transform>()) {
            const vec3& p = reg.get<const Transform>(e).pos;
            if (cell_wet(wet, cell_of(p.x), cell_of(p.y), cell_of(p.z))) ++inWater;
        }
        std::fprintf(stderr, "[monster] %u heads spawned, %d standing in water\n",
                     heads, inWater);
        CHECK(inWater == 0);
    }

    {
        std::size_t bothPaces = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k)
            if (wall_paced(k) && water_paced(k)) ++bothPaces;
        std::fprintf(stderr,
                     "[monster] %zu kinds carry BOTH a wall pace and a water pace\n",
                     bothPaces);
        CHECK(bothPaces == 0u);

        std::size_t doubleArmoured = 0;
        for (std::size_t k = 0; k < kMobKindCount; ++k) {
            const MobBehaviour b = static_cast<MobBehaviour>(kMobTable[k].behaviour);
            const bool behaviourArmour = behaviour_incoming_mult(b, true) != 1.0f;
            if (!behaviourArmour) continue;
            const MonsterTraits& t = kMonsterTraits[k];
            bool traitArmour = t.wetIncomingX100 != kTraitUnit;
            for (std::size_t c = 0; c < kDamageChannels; ++c)
                if (t.resist[c] != 0) traitArmour = true;
            if (traitArmour) ++doubleArmoured;
        }
        CHECK(doubleArmoured == 0u);

        // And Панельник specifically, by name, because it is the one that would have
        // been wrong: mob_behaviour owns its armour, this table owns none of it.
        const MonsterTraits& pan =
            monster_traits(static_cast<std::uint8_t>(MobKind::Panelnik));
        CHECK(pan.authored == 0u);
        CHECK(near_eq(behaviour_incoming_mult(MobBehaviour::WallBrace, true), 0.58f));
    }

}
