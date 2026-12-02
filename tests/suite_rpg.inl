// RPG progression — the port of the reference `systems/rpg.ts`.
//
// The reference pins three XP-curve values in its OWN source comment
// (xpForLevel(2)=100, (5)=295, (10)=1020). Those are the highest-value checks in
// this file: they are the reference author's stated intent, not this port's
// arithmetic restated, so they catch a transcription error the formula itself
// cannot. Everything else is either a shape property (monotonicity, asymptote
// ceilings, inverse-never-zero) or a hand-computed reference value.

static void test_rpg_curve() {
    // The three values the reference comment pins.
    CHECK(xp_for_level(2) == 100);
    CHECK(xp_for_level(5) == 295);
    CHECK(xp_for_level(10) == 1020);

    // Level 1 costs nothing to be, and level 0 is not a level.
    CHECK(xp_for_level(0) == 0);
    CHECK(xp_for_level(1) == 0);

    // 75 + 25*rank + 10*rank*(rank-1) spelled out at rank 2 and 3.
    CHECK(xp_for_level(3) == 75 + 50 + 20);    // 145
    CHECK(xp_for_level(4) == 75 + 75 + 60);    // 210

    // Strictly increasing across the whole range — a non-monotonic curve would let
    // a level-up loop stall or skip.
    std::uint32_t prev = xp_for_level(2);
    for (int lv = 3; lv <= kRpgLevelCap; ++lv) {
        const std::uint32_t cur = xp_for_level(static_cast<std::uint8_t>(lv));
        CHECK(cur > prev);
        prev = cur;
    }

    // At the cap: rank 254 -> 75 + 6350 + 10*254*253 = 649,045. Well inside u32,
    // which is what the header claims.
    CHECK(xp_for_level(kRpgLevelCap) == 75u + 25u * 254u + 10u * 254u * 253u);
    CHECK(xp_for_level(kRpgLevelCap) == 649045u);

    CHECK(clamp_rpg_level(0) == 1);
    CHECK(clamp_rpg_level(-9) == 1);
    CHECK(clamp_rpg_level(1) == 1);
    CHECK(clamp_rpg_level(300) == kRpgLevelCap);
}

static void test_rpg_derived() {
    // Level base growth: +1 per level, from 100.
    CHECK(level_hp(1) == 100);
    CHECK(level_hp(2) == 101);
    CHECK(level_hp(10) == 109);
    CHECK(level_psi(1) == 100);
    CHECK(level_psi(50) == 149);

    RpgStats r = fresh_rpg(1);
    CHECK(r.level == 1);
    CHECK(r.xp == 0);
    CHECK(r.attrPoints == 0);
    CHECK(r.attr[0] == 0 && r.attr[1] == 0 && r.attr[2] == 0);
    // A fresh character starts at full PSI, and with no INT that is exactly base.
    CHECK(r.psi == 100);
    CHECK(max_psi(r) == 100);
    CHECK(max_hp(r) == 100);

    // Every multiplier is x1.000 at zero points. This is the check that a wrong
    // shape (e.g. an asymptotic stat coded as linear) most often survives, so it is
    // worth stating for all nine.
    CHECK(str_melee_dmg_mult_e3(r) == 1000);
    CHECK(agi_move_speed_mult_e3(r) == 1000);
    CHECK(agi_attack_speed_mult_e3(r) == 1000);
    CHECK(agi_ranged_spread_mult_e3(r) == 1000);
    CHECK(int_xp_mult_e3(r) == 1000);
    CHECK(int_psi_cost_mult_e3(r) == 1000);

    // LINEAR: STR at +1%/point. 10 points = x1.10 HP and x1.10 melee.
    r = fresh_rpg(1);
    r.attr[static_cast<std::size_t>(Attr::Str)] = 10;
    CHECK(str_melee_dmg_mult_e3(r) == 1100);
    CHECK(max_hp(r) == 110);              // round(100 * 1.10)
    r.attr[static_cast<std::size_t>(Attr::Str)] = 50;
    CHECK(str_melee_dmg_mult_e3(r) == 1500);
    CHECK(max_hp(r) == 150);

    // LINEAR: AGI move speed, +3%/point (владелец 2026-12-01; эталон — +1%).
    r = fresh_rpg(1);
    r.attr[static_cast<std::size_t>(Attr::Agi)] = 25;
    CHECK(agi_move_speed_mult_e3(r) == 1750);

    // LINEAR: INT feeds max PSI at +1%/point.
    r = fresh_rpg(1);
    r.attr[static_cast<std::size_t>(Attr::Int)] = 20;
    CHECK(max_psi(r) == 120);

    // INVERSE: 1/(1 + p*k). AGI attack cooldown at k=0.02 — 10 points gives
    // 1/1.2 = 0.8333 -> 833, and the value must always be BELOW 1000 (faster) and
    // never reach 0 no matter how many points go in.
    r = fresh_rpg(1);
    r.attr[static_cast<std::size_t>(Attr::Agi)] = 10;
    CHECK(agi_attack_speed_mult_e3(r) == 833);
    // Spread at k=0.12 — 10 points gives 1/2.2 = 0.4545 -> 455.
    CHECK(agi_ranged_spread_mult_e3(r) == 455);
    r.attr[static_cast<std::size_t>(Attr::Agi)] = kRpgAttributeCap;
    CHECK(agi_attack_speed_mult_e3(r) > 0);       // never free
    CHECK(agi_attack_speed_mult_e3(r) < 1000);
    CHECK(agi_ranged_spread_mult_e3(r) > 0);

    // INVERSE: INT psi cost at k=0.035 — 10 points gives 1/1.35 = 0.7407 -> 741.
    r = fresh_rpg(1);
    r.attr[static_cast<std::size_t>(Attr::Int)] = 10;
    CHECK(int_psi_cost_mult_e3(r) == 741);

    // ASYMPTOTIC, and the ceiling is the whole point: INT's xp bonus saturates at
    // +100% (asymptote 1.0), so no number of points reaches x2.000.
    for (int p = 1; p <= kRpgAttributeCap; ++p) {
        r.attr[static_cast<std::size_t>(Attr::Int)] = static_cast<std::uint8_t>(p);
        CHECK(int_xp_mult_e3(r) <= 2000);
    }
    // And it does approach the ceiling: at the cap it is near its limit.
    r.attr[static_cast<std::size_t>(Attr::Int)] = kRpgAttributeCap;
    CHECK(int_xp_mult_e3(r) > 1990);
    // Monotone rising, which distinguishes a saturating curve from a clamped one.
    std::uint16_t prevXp = 1000;
    for (int p = 1; p <= 40; ++p) {
        r.attr[static_cast<std::size_t>(Attr::Int)] = static_cast<std::uint8_t>(p);
        const std::uint16_t cur = int_xp_mult_e3(r);
        CHECK(cur > prevXp);
        prevXp = cur;
    }

    // The heavy-weapon GATE: STR speeds up a >=650 ms weapon and does nothing to a
    // lighter one. That branch is why STR is not a universal attack-speed stat.
    r = fresh_rpg(1);
    r.attr[static_cast<std::size_t>(Attr::Str)] = 10;
    CHECK(str_heavy_weapon_speed_mult_e3(r, 649) == 1000);   // light: untouched
    CHECK(str_heavy_weapon_speed_mult_e3(r, 650) < 1000);    // heavy: faster
    CHECK(str_heavy_weapon_speed_mult_e3(r, 650) == 667);    // 1/(1+10*0.05)=0.6667
    CHECK(str_heavy_weapon_speed_mult_e3(r, 2000) == 667);
}

static void test_rpg_melee_and_psi() {
    // The reference's two-branch melee rule, and the branch is easy to get wrong:
    // WITH a weapon, damage is weaponDamage + (level-1); BARE HANDED the weapon
    // number is ignored entirely and damage is the level itself.
    RpgStats r = fresh_rpg(1);
    CHECK(melee_damage(r, 0, 999) == 1);      // bare hands at level 1: 1, not 999
    CHECK(melee_damage(r, 1, 25) == 25);      // armed at level 1: no level bonus

    r = fresh_rpg(10);
    CHECK(melee_damage(r, 0, 999) == 10);     // bare hands: the level
    CHECK(melee_damage(r, 1, 25) == 34);      // 25 + 9

    // STR then multiplies whichever branch produced the base.
    r.attr[static_cast<std::size_t>(Attr::Str)] = 20;   // x1.20
    CHECK(melee_damage(r, 1, 25) == 41);      // round(34 * 1.20) = 40.8 -> 41
    CHECK(melee_damage(r, 0, 0) == 12);       // round(10 * 1.20)

    // A zero-damage weapon still gets the level bonus, and never goes negative.
    r = fresh_rpg(5);
    CHECK(melee_damage(r, 1, 0) == 4);

    // (Блок «цена пси после ИНТЕЛЛЕКТА» снесён 2026-09-30 вместе с
    // `adjusted_psi_cost`: применителя у неё не было ни одного. Сам множитель
    // `int_psi_cost_mult_e3` жив и проверяется выше.)
}

static void test_rpg_xp_sources() {
    // Per-kind base XP times the monster's own level: base * (1 + 0.22*(L-1)).
    // Sborka is the reference's authored 10, Creator its authored 10,000.
    CHECK(xp_for_monster_kill(MobKind::Sborka, 1) == 10);
    CHECK(xp_for_monster_kill(MobKind::Tvar, 1) == 50);
    CHECK(xp_for_monster_kill(MobKind::Betonnik, 1) == 240);
    CHECK(xp_for_monster_kill(MobKind::Mancobus, 1) == 400);
    CHECK(xp_for_monster_kill(MobKind::Creator, 1) == 10000);

    // Level scaling: 50 * (1 + 0.22*4) = 50 * 1.88 = 94.
    CHECK(xp_for_monster_kill(MobKind::Tvar, 5) == 94);
    // 10 * 1.22 = 12.2 -> 12.
    CHECK(xp_for_monster_kill(MobKind::Sborka, 2) == 12);
    // Level 0 is treated as level 1 rather than shrinking the award.
    CHECK(xp_for_monster_kill(MobKind::Tvar, 0) == 50);

    // Вид, которого эталон не перечислял, несёт умолчание эталона 10 — с О1
    // явной цифрой в своей строке mobs.csv, а не веткой `default`.
    CHECK(xp_for_monster_kill(MobKind::Panelnik, 1) == 10);
    CHECK(xp_for_monster_kill(MobKind::Paupsina, 1) == 10);

    // ЦЕНА — ДАННЫЕ (verbs-xp.md О1). Читатель отвечает строкой таблицы у
    // КАЖДОГО вида, и строка не ноль: убийство без цены — ловушка timaert
    // («опыт = цена» при нулевой колонке даёт ноль). Мутация «читатель вернул
    // литерал 10» краснеет на 34 видах с авторской ценой.
    std::uint32_t authored = 0;
    std::uint64_t sum = 0, fnv = 1469598103934665603ull;
    for (std::size_t k = 0; k < kMobKindCount; ++k) {
        CHECK(kMobTable[k].killXp >= 1);
        CHECK(xp_for_monster_kill(static_cast<MobKind>(k), 1) == kMobTable[k].killXp);
        if (kMobTable[k].killXp != 10) ++authored;
        for (int lv = 0; lv <= 12; ++lv) {
            const std::uint32_t v = xp_for_monster_kill(static_cast<MobKind>(k),
                                                        static_cast<std::uint8_t>(lv));
            sum += v;
            fnv = (fnv ^ v) * 1099511628211ull;
        }
    }

    // Убийство человека — цена глагола `kill` (verbs.csv), та же кривая.
    CHECK(xp_for_npc_kill(1) == kVerbXp[kVerbKill]);
    CHECK(xp_for_npc_kill(1) == 10);
    CHECK(xp_for_npc_kill(5) == 19);      // 10 * 1.88 = 18.8 -> 19
    for (int lv = 0; lv <= 12; ++lv) {
        const std::uint32_t v = xp_for_npc_kill(static_cast<std::uint8_t>(lv));
        sum += v;
        fnv = (fnv ^ v) * 1099511628211ull;
    }

    // Отпечаток всех цен на уровнях 0..12 — НЕ пин (цена — контент, автор
    // правит её свободно), а число в логе: до О1 тот же проход по switch и
    // литералу давал «сумма 403107, отпечаток 08bb6905910a281a».
    std::fprintf(stderr, "[xp] цены данными: видов %zu (своя цена у %u), "
                 "убийство человека %u; сумма %llu, отпечаток %016llx\n",
                 kMobKindCount, authored, static_cast<unsigned>(kVerbXp[kVerbKill]),
                 static_cast<unsigned long long>(sum),
                 static_cast<unsigned long long>(fnv));
}

static void test_rpg_award_and_spend() {
    // One level-up at exactly the threshold, with the remainder carried.
    RpgStats r = fresh_rpg(1);
    std::int16_t hp = 100, maxHp = 100;
    XpAward a = award_xp(r, 100, &hp, &maxHp);
    CHECK(a.granted == 100);
    CHECK(a.levelsGained == 1);
    CHECK(a.newLevel == 2);
    CHECK(!a.atCap);
    CHECK(r.level == 2);
    CHECK(r.xp == 0);
    CHECK(r.attrPoints == 1);             // exactly one point per level

    // One XP short of the next level does nothing but bank it.
    r = fresh_rpg(1);
    a = award_xp(r, 99);
    CHECK(a.levelsGained == 0);
    CHECK(r.level == 1);
    CHECK(r.xp == 99);
    // ... and the hundredth completes it.
    a = award_xp(r, 1);
    CHECK(a.levelsGained == 1);
    CHECK(r.level == 2);

    // MULTIPLE levels from one award, which is the loop the reference uses and the
    // easiest thing to write as a single `if`. 100 + 145 + 210 = 455 = level 4.
    r = fresh_rpg(1);
    a = award_xp(r, 455);
    CHECK(a.levelsGained == 3);
    CHECK(r.level == 4);
    CHECK(r.xp == 0);
    CHECK(r.attrPoints == 3);
    // One XP over, and the surplus is banked toward level 5.
    r = fresh_rpg(1);
    a = award_xp(r, 456);
    CHECK(r.level == 4);
    CHECK(r.xp == 1);

    // A level-up raises max HP and credits the DIFFERENCE to current HP — it is not
    // a full heal. Level 1->2 with 0 STR adds exactly 1 max HP.
    r = fresh_rpg(1);
    hp = 40;
    maxHp = 100;
    award_xp(r, 100, &hp, &maxHp);
    CHECK(maxHp == 101);
    CHECK(hp == 41);                      // +1, NOT refilled to 101

    // PSI, by contrast, IS refilled on level-up — the reference's one exception.
    r = fresh_rpg(1);
    r.psi = 3;
    award_xp(r, 100);
    CHECK(r.psi == max_psi(r));
    CHECK(r.psi == 101);

    // The INT multiplier applies to the awarded amount, once. 10 INT gives
    // x1.0708 (asymptotic), so 1000 XP becomes 1071.
    r = fresh_rpg(1);
    r.attr[static_cast<std::size_t>(Attr::Int)] = 10;
    const std::uint16_t xpMult = int_xp_mult_e3(r);
    a = award_xp(r, 1000);
    CHECK(a.granted == (1000u * xpMult + 500u) / 1000u);
    CHECK(a.granted > 1000);              // INT is a bonus, not a tax

    // A zero award changes nothing at all.
    r = fresh_rpg(3);
    const std::uint32_t xpBefore = r.xp;
    a = award_xp(r, 0);
    CHECK(a.granted == 0);
    CHECK(a.levelsGained == 0);
    CHECK(r.xp == xpBefore);
    CHECK(r.level == 3);

    // AT THE CAP: xp is zeroed, no further levels, and the flag says so. A capped
    // character accumulating xp forever is how the reference's u32 would eventually
    // wrap.
    r = fresh_rpg(kRpgLevelCap);
    a = award_xp(r, 1000000);
    CHECK(a.atCap);
    CHECK(a.levelsGained == 0);
    CHECK(a.newLevel == kRpgLevelCap);
    CHECK(r.xp == 0);
    CHECK(r.level == kRpgLevelCap);

    // A huge award cannot push past the cap, and must terminate rather than spin.
    r = fresh_rpg(1);
    a = award_xp(r, 0xFFFFFFFFu);
    CHECK(r.level == kRpgLevelCap);
    CHECK(r.xp == 0);
    CHECK(a.atCap);

    // ---- spending points ----
    // No points: refused, nothing mutated.
    r = fresh_rpg(1);
    CHECK(!spend_attr_point(r, Attr::Str));
    CHECK(r.attr[static_cast<std::size_t>(Attr::Str)] == 0);

    // STR spend re-derives max HP and credits the gain.
    r = fresh_rpg(1);
    r.attrPoints = 3;
    hp = 50;
    maxHp = 100;
    CHECK(spend_attr_point(r, Attr::Str, &hp, &maxHp));
    CHECK(r.attrPoints == 2);
    CHECK(r.attr[static_cast<std::size_t>(Attr::Str)] == 1);
    CHECK(maxHp == static_cast<std::int16_t>(max_hp(r)));
    CHECK(hp >= 50);                      // credited, never reduced

    // INT spend raises max PSI and credits the gain to current PSI.
    r = fresh_rpg(50);                    // level 50 -> base psi 149
    r.attrPoints = 1;
    r.psi = 10;
    const std::uint16_t psiMaxBefore = max_psi(r);
    CHECK(spend_attr_point(r, Attr::Int));
    CHECK(max_psi(r) > psiMaxBefore);
    CHECK(r.psi == 10 + (max_psi(r) - psiMaxBefore));

    // AGI spend touches neither HP nor PSI.
    r = fresh_rpg(10);
    r.attrPoints = 1;
    r.psi = 7;
    hp = 60;
    maxHp = static_cast<std::int16_t>(max_hp(r));
    const std::int16_t maxHpBefore = maxHp;
    CHECK(spend_attr_point(r, Attr::Agi, &hp, &maxHp));
    CHECK(maxHp == maxHpBefore);
    CHECK(hp == 60);
    CHECK(r.psi == 7);

    // Spending is refused at the attribute cap, and the point is NOT consumed.
    r = fresh_rpg(1);
    r.attrPoints = 5;
    r.attr[static_cast<std::size_t>(Attr::Str)] = kRpgAttributeCap;
    CHECK(!spend_attr_point(r, Attr::Str));
    CHECK(r.attrPoints == 5);

    // Attr::Count is not a spendable attribute.
    r = fresh_rpg(1);
    r.attrPoints = 1;
    CHECK(!spend_attr_point(r, Attr::Count));
    CHECK(r.attrPoints == 1);

    // Every granted point is spendable, and exactly once: level to 4 for 3 points,
    // spend all 3, then be refused.
    r = fresh_rpg(1);
    award_xp(r, 455);
    CHECK(r.attrPoints == 3);
    CHECK(spend_attr_point(r, Attr::Str));
    CHECK(spend_attr_point(r, Attr::Agi));
    CHECK(spend_attr_point(r, Attr::Int));
    CHECK(r.attrPoints == 0);
    CHECK(!spend_attr_point(r, Attr::Str));
}

static void test_rpg_random_build() {
    // random_rpg spends exactly (level-1) points and nothing else.
    for (int lv = 1; lv <= 40; ++lv) {
        const RpgStats r = random_rpg(static_cast<std::uint8_t>(lv), 0xC0FFEEu);
        const int spent = static_cast<int>(r.attr[0]) + r.attr[1] + r.attr[2];
        CHECK(r.level == lv);
        CHECK(spent == lv - 1);
        CHECK(r.attrPoints == 0);         // rolled builds have nothing unspent
        CHECK(r.xp == 0);
        CHECK(r.psi == max_psi(r));
    }

    // Deterministic from (level, seed) — the stateless-hash substitution for the
    // reference's stateful rng(), so an NPC re-embodied later rolls the same build.
    const RpgStats a1 = random_rpg(20, 12345u);
    const RpgStats a2 = random_rpg(20, 12345u);
    CHECK(a1.attr[0] == a2.attr[0]);
    CHECK(a1.attr[1] == a2.attr[1]);
    CHECK(a1.attr[2] == a2.attr[2]);

    // Different seeds give different builds (not a constant function). Over 64
    // seeds at level 30 at least two distinct str values must appear.
    int distinct = 0;
    std::uint8_t firstStr = random_rpg(30, 0u).attr[0];
    for (std::uint32_t s = 1; s < 64; ++s)
        if (random_rpg(30, s).attr[0] != firstStr) { ++distinct; }
    CHECK(distinct > 0);

    // The 34/33/33 split should put every attribute in play over a long roll rather
    // than starving one — a bucketing bug (e.g. `<` vs `<=`) usually zeroes one.
    const RpgStats big = random_rpg(200, 0xABCDEFu);
    CHECK(big.attr[0] > 0);
    CHECK(big.attr[1] > 0);
    CHECK(big.attr[2] > 0);

    // At the level cap the 254 points cannot overflow a single u8 attribute.
    const RpgStats capped = random_rpg(kRpgLevelCap, 7u);
    CHECK(capped.level == kRpgLevelCap);
    CHECK(static_cast<int>(capped.attr[0]) + capped.attr[1] + capped.attr[2] == 254);
}

// ---- Анкета рождается с записью (шаг 2 анкеты, S30 п.7) --------------------
//
// Судится: каждая посеянная запись несёт ПОЛНЫЙ лист — уровень 1..10 и ровно
// (уровень − 1) розданных очков, — а не чистый бланк с одним байтом уровня; и
// тело, воплощённое игроком, держит ровно лист СВОЕЙ строки (с шага 3 его
// кладёт `embody` из строки; до того `embody_as_player` роллил тот же лист сам
// тем же сидом — гейт пережил замену без правки).
static void test_rpg_born_with_the_row() {
    NpcPool pool;
    pool.init();
    const NpcId cand =
        seed_floor_from_spec(pool, 0, floor_spec(FloorKind::Padic), 91u);
    CHECK(cand != kInvalidNpc);
    if (cand == kInvalidNpc) return;
    std::uint32_t rows = 0, full = 0, veterans = 0, hpBySheet = 0;
    int hpMin = 32767, hpMax = 0;
    for (NpcId id = 0; id < pool.count(); ++id) {
        if (!pool.alive(id)) continue;
        ++rows;
        const RpgStats& r = pool.rpg(id);
        const int spent = r.attr[0] + r.attr[1] + r.attr[2];
        if (r.level >= 1 && r.level <= 10 && spent == r.level - 1 &&
            r.attrPoints == 0 && r.xp == 0 && r.psi == max_psi(r))
            ++full;
        if (r.level > 1) ++veterans;
        // Здоровье строки — формула её листа, полное (`give_sheet`).
        if (pool.max_hp(id) == static_cast<std::int16_t>(max_hp(r)) &&
            pool.hp(id) == pool.max_hp(id))
            ++hpBySheet;
        hpMin = std::min(hpMin, static_cast<int>(pool.max_hp(id)));
        hpMax = std::max(hpMax, static_cast<int>(pool.max_hp(id)));
    }
    std::fprintf(stderr, "[rpg] посев: строк %u, с полным листом %u, выше 1-го "
                 "уровня %u; здоровье по листу %u (макс. %d..%d)\n", rows, full,
                 veterans, hpBySheet, hpMin, hpMax);
    CHECK(rows > 0 && full == rows);
    CHECK(veterans > 0);  // посев не выродился в одних новичков
    CHECK(hpBySheet == rows);
    CHECK(hpMax > 100);   // ветеран крепче новичка

    Registry reg;
    const Entity p = embody_as_player(reg, pool, cand, 0);
    CHECK(reg.valid(p) && reg.all_of<RpgStats>(p));
    if (!reg.valid(p) || !reg.all_of<RpgStats>(p)) return;
    CHECK(std::memcmp(&reg.get<RpgStats>(p), &pool.rpg(cand),
                      sizeof(RpgStats)) == 0);
}

// ---- Шаг 3 анкеты: ОДНА ДВЕРЬ ВОПЛОЩЕНИЯ ------------------------------------
//
// Судится: (1) любое тело, воплощённое обычным `embody`, несёт лист СВОЕЙ строки
// бит-в-бит — лист не привилегия носителя камеры; (2) житель-убийца получает
// опыт (компонент — лицензия, и теперь она у каждого тела), а уровень жертвы
// читается с её ЖИВОГО листа, не с устаревшей строки; (3) `fold_back` сливает
// нажитое обратно в строку, и повторное воплощение продолжает с того же места.
static void test_rpg_one_door_of_embodiment() {
    LevelStack deathStack; // труп раскладывается в кадре слоя (CANON S28)
    deathStack.push_layer();
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();
    Registry reg;
    const NpcId cand =
        seed_floor_from_spec(pool, 0, floor_spec(FloorKind::Padic), 91u);
    CHECK(cand != kInvalidNpc);
    if (cand == kInvalidNpc) return;

    std::vector<std::pair<NpcId, Entity>> bodies;
    std::uint32_t same = 0;
    for (NpcId id = 0; id < pool.count(); ++id) {
        if (!pool.alive(id)) continue;
        const Entity e = embody(reg, pool, id, 0);
        if (e == entt::null) continue;
        bodies.emplace_back(id, e);
        if (const RpgStats* rs = reg.try_get<const RpgStats>(e))
            if (std::memcmp(rs, &pool.rpg(id), sizeof(RpgStats)) == 0) ++same;
    }
    CHECK(bodies.size() >= 2u && same == bodies.size());
    if (bodies.size() < 2u) return;

    // Жертва набрала уровни, пока стояла: живой лист выше строки на 7.
    const auto [killerId, killer] = bodies[0];
    const auto [victimId, victim] = bodies[1];
    const std::uint8_t rowLevel = pool.rpg(victimId).level;
    const std::uint8_t liveLevel = static_cast<std::uint8_t>(rowLevel + 7);
    if (RpgStats* vs = reg.try_get<RpgStats>(victim)) vs->level = liveLevel;

    // Ожидание — тот же закон опыта на копии листа убийцы.
    RpgStats expect = pool.rpg(killerId);
    std::int16_t hp = pool.hp(killerId), maxHp = pool.max_hp(killerId);
    award_xp(expect, xp_for_npc_kill(liveLevel), &hp, &maxHp);
    reg.emplace<Dead>(victim, Dead{killer, 0});
    CHECK(finalize_deaths(reg, deathStack, pool, bus, 1) == 1u);
    // Опыт кладёт дверь деяний (verbs-xp О2), а не сама смерть.
    (void)deed_xp_step(reg, pool, bus);
    bus.clear();
    const RpgStats* ks = reg.try_get<const RpgStats>(killer);
    const bool credited =
        ks != nullptr && std::memcmp(ks, &expect, sizeof(RpgStats)) == 0;
    CHECK(credited);
    CHECK(expect.xp != pool.rpg(killerId).xp ||
          expect.level != pool.rpg(killerId).level);  // убийство что-то дало
    // Снять до свёртки: она уничтожит тело, указатель в хранилище умрёт.
    const unsigned killerXp = ks != nullptr ? static_cast<unsigned>(ks->xp) : 0u;
    const unsigned killerLv = ks != nullptr ? static_cast<unsigned>(ks->level) : 0u;

    // Свёртка → строка → новое тело того же жителя.
    fold_back(reg, pool, reg.get<NpcRef>(killer), killer);
    const bool folded =
        std::memcmp(&pool.rpg(killerId), &expect, sizeof(RpgStats)) == 0;
    CHECK(folded);
    const Entity again = embody(reg, pool, killerId, 0);
    const RpgStats* as = reg.try_get<const RpgStats>(again);
    const bool resumed =
        as != nullptr && std::memcmp(as, &expect, sizeof(RpgStats)) == 0;
    CHECK(resumed);
    std::fprintf(stderr,
                 "[rpg] дверь воплощения: тел %zu, лист = строке %u; житель-"
                 "убийца жертвы ур. %u (строка %u) — опыт %u, ур. %u; свёртка %s, "
                 "повторное воплощение %s\n",
                 bodies.size(), same, static_cast<unsigned>(liveLevel),
                 static_cast<unsigned>(rowLevel), killerXp, killerLv,
                 folded ? "в строке" : "ПОТЕРЯНА",
                 resumed ? "продолжает" : "С НУЛЯ");
}

// ---- Шаг 5 анкеты: ЛИСТ ЕДЕТ В СЕЙВ СТРОКОЙ ПУЛА ---------------------------
//
// Судится путём F5/F9 без приложения: тело стоит, лист вырос (опыт, уровень,
// очко); `sheets_to_rows` кладёт живые листы в строки, `save_rows` →
// `load_rows` в новый пул, воплощение из него — лист тот же. Тело при этом
// не свёрнуто (F5 мир не останавливает). Второго пути листа в сейве нет: поле
// `rpg` снимка снесено (v31), поэтому без `sheets_to_rows` нажитое пропало бы.
static void test_rpg_sheet_rides_the_row_save() {
    NpcPool pool;
    pool.init();
    Registry reg;
    const NpcId cand =
        seed_floor_from_spec(pool, 0, floor_spec(FloorKind::Padic), 91u);
    CHECK(cand != kInvalidNpc);
    if (cand == kInvalidNpc) return;
    const Entity p = embody_as_player(reg, pool, cand, 0);
    const Entity npc = embody(reg, pool, cand == 0 ? 1u : 0u, 0);
    CHECK(reg.valid(p) && reg.valid(npc));
    if (!reg.valid(p) || !reg.valid(npc)) return;
    const NpcId npcId = reg.get<NpcRef>(npc).id;

    // Оба тела нажили своё, пока стоят: у игрока — уровни, у жителя — опыт.
    award_xp(reg.get<RpgStats>(p), 5000u);
    award_xp(reg.get<RpgStats>(npc), 40u);
    const RpgStats liveP = reg.get<RpgStats>(p);
    const RpgStats liveN = reg.get<RpgStats>(npc);
    const unsigned rowLvBefore = pool.rpg(cand).level;
    CHECK(liveP.level > rowLvBefore);
    CHECK(liveN.xp != pool.rpg(npcId).xp);

    sheets_to_rows(reg, pool);  // F5, прямо перед save_rows
    std::vector<std::uint8_t> blob;
    pool.save_rows(blob);
    CHECK(reg.valid(p) && reg.valid(npc));  // F5 тел не сворачивает

    NpcPool back;
    back.init();
    CHECK(back.load_rows(blob.data(), blob.size()));
    Registry reg2;
    const Entity p2 = embody_as_player(reg2, back, cand, 0);
    const Entity n2 = embody(reg2, back, npcId, 0);
    const bool okP = reg2.valid(p2) &&
        std::memcmp(&reg2.get<RpgStats>(p2), &liveP, sizeof(RpgStats)) == 0;
    const bool okN = reg2.valid(n2) &&
        std::memcmp(&reg2.get<RpgStats>(n2), &liveN, sizeof(RpgStats)) == 0;
    CHECK(okP);
    CHECK(okN);
    std::fprintf(stderr,
                 "[rpg] сейв строкой: игрок ур. %u (строка была %u) — после F9 %s; "
                 "житель опыт %u — после F9 %s\n",
                 static_cast<unsigned>(liveP.level), rowLvBefore,
                 okP ? "тот же" : "ПОТЕРЯН", static_cast<unsigned>(liveN.xp),
                 okN ? "тот же" : "ПОТЕРЯН");
}

// ---- Integration: XP actually lands on a real kill -------------------------
//
// Everything above tests the formulas in isolation. This tests the WIRING, which
// is the part that can be complete and still dead: `rpg.h` existed, compiled and
// passed its whole suite while nothing in src/ read it. The check is therefore not
// "does award_xp work" but "does killing a monster reach award_xp at all".
static void test_rpg_kill_awards_xp() {
    LevelStack deathStack; // труп раскладывается в кадре слоя (CANON S28)
    deathStack.push_layer();
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();
    // Кадр игры: смерть публикует деяние с ценой, опыт кладёт дверь деяний
    // (verbs-xp О2), шина чистится раз в кадр.
    const auto frame = [&](std::uint64_t t) {
        const std::uint32_t n = finalize_deaths(reg, deathStack, pool, bus, t);
        (void)deed_xp_step(reg, pool, bus);
        bus.clear();
        return n;
    };

    const LayerId layer = 0;

    // The killer, carrying a character sheet. No pool row: this isolates the XP
    // path from the HP-in-the-pool path, which the branch below covers.
    const Entity killer = reg.create();
    reg.emplace<Transform>(killer, Transform{vec3{10.0f, 10.0f, 4.0f}, layer});
    reg.emplace<RpgStats>(killer, fresh_rpg(1));

    // A Tvar, level 1: authored base 50 XP, and 50 < 100 so ONE kill must bank XP
    // without levelling — the level-up branch is exercised separately below.
    const Entity mob = reg.create();
    reg.emplace<Transform>(mob, Transform{vec3{11.0f, 10.0f, 4.0f}, layer});
    reg.emplace<MobRef>(mob, MobRef{static_cast<std::uint8_t>(MobKind::Tvar), 1,
                                    10, 10});
    reg.emplace<Dead>(mob, Dead{killer, 0});

    CHECK(reg.get<RpgStats>(killer).xp == 0);
    const std::uint32_t finalized = frame(1);
    CHECK(finalized == 1);

    // THE assertion: the kill reached award_xp.
    const RpgStats& after = reg.get<RpgStats>(killer);
    CHECK(after.xp == xp_for_monster_kill(MobKind::Tvar, 1));
    CHECK(after.xp == 50);
    CHECK(after.level == 1);              // 50 < the 100 needed for level 2
    CHECK(after.attrPoints == 0);

    // A second Tvar takes the total to 100, which IS the level-2 threshold — so the
    // level-up path fires through the wiring too, not just through award_xp directly.
    const Entity mob2 = reg.create();
    reg.emplace<Transform>(mob2, Transform{vec3{11.0f, 10.0f, 4.0f}, layer});
    reg.emplace<MobRef>(mob2, MobRef{static_cast<std::uint8_t>(MobKind::Tvar), 1,
                                     10, 10});
    reg.emplace<Dead>(mob2, Dead{killer, 0});
    frame(2);

    const RpgStats& after2 = reg.get<RpgStats>(killer);
    CHECK(after2.level == 2);
    CHECK(after2.attrPoints == 1);        // the level granted a spendable point
    CHECK(after2.xp == 0);                // 100 consumed exactly

    // A killer with NO RpgStats must not crash and must not be credited — this is
    // what keeps monster-on-monster kills free. The component is the licence.
    const Entity plainKiller = reg.create();
    reg.emplace<Transform>(plainKiller, Transform{vec3{20.0f, 20.0f, 4.0f}, layer});
    const Entity mob3 = reg.create();
    reg.emplace<Transform>(mob3, Transform{vec3{21.0f, 20.0f, 4.0f}, layer});
    reg.emplace<MobRef>(mob3, MobRef{static_cast<std::uint8_t>(MobKind::Tvar), 1,
                                     10, 10});
    reg.emplace<Dead>(mob3, Dead{plainKiller, 0});
    CHECK(frame(3) == 1);
    CHECK(!reg.any_of<RpgStats>(plainKiller));

    // An unknown/invalid killer (entt::null — the shooter died mid-flight, which
    // [combat.h] documents as possible) must also be a safe no-op.
    const Entity mob4 = reg.create();
    reg.emplace<Transform>(mob4, Transform{vec3{30.0f, 30.0f, 4.0f}, layer});
    reg.emplace<MobRef>(mob4, MobRef{static_cast<std::uint8_t>(MobKind::Sborka), 1,
                                     10, 10});
    reg.emplace<Dead>(mob4, Dead{entt::null, 0});
    CHECK(frame(4) == 1);

    // Level SCALES the award through the wiring: a level-5 Tvar is worth 94, not 50.
    const Entity killer2 = reg.create();
    reg.emplace<Transform>(killer2, Transform{vec3{40.0f, 40.0f, 4.0f}, layer});
    reg.emplace<RpgStats>(killer2, fresh_rpg(1));
    const Entity mob5 = reg.create();
    reg.emplace<Transform>(mob5, Transform{vec3{41.0f, 40.0f, 4.0f}, layer});
    reg.emplace<MobRef>(mob5, MobRef{static_cast<std::uint8_t>(MobKind::Tvar), 5,
                                     10, 10});
    reg.emplace<Dead>(mob5, Dead{killer2, 0});
    frame(5);
    CHECK(reg.get<RpgStats>(killer2).xp == 94);
    CHECK(reg.get<RpgStats>(killer2).xp == xp_for_monster_kill(MobKind::Tvar, 5));
}


// ---------------------------------------------------------------------------
// RPGCMBT — formulas must reach the swing / shot sites in combat.cpp
// ---------------------------------------------------------------------------
// suite_rpg already pins melee_damage / agi_*_mult_e3 arithmetic in isolation.
// Before RPGCMBT those helpers had ZERO callers in combat.cpp: a level-20 STR
// brute swung for the same fist damage as a fresh spawn. This drives the real
// player_melee_step / player_ranged_step entry points and asserts the scaled
// numbers land on MobRef::hp and PlayerMelee/PlayerRanged::cooldownMs.
//
// Identity contract (no RpgStats component): raw table values — the same path
// test_player_shoots exercises, so that pin stays green without edits.
static void test_rpg_combat_wire() {
    const float dt = kSimDt;
    EventBus bus;

    // ---- 1. Melee bare fists, NO RpgStats → table dmg + table CD ------------
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        const LayerId layer = 0;

        const NpcId sid = pool.spawn();
        pool.hp(sid) = 100;
        pool.max_hp(sid) = 100;

        const Entity self = reg.create();
        Transform st;
        st.pos = vec3{40.0f, 40.0f, 40.0f};
        st.layer = layer;
        reg.emplace<Transform>(self, st);
        reg.emplace<NpcRef>(self, NpcRef{sid});
        CameraTag cam{};
        cam.yaw = 0.0f;    // face +X
        cam.pitch = 0.0f;
        reg.emplace<CameraTag>(self, cam);

        // 1 m down the look axis — inside bare reach (0.5 cell * 2 m + slack).
        const Entity mob = reg.create();
        Transform mt;
        mt.pos = vec3{41.0f, 40.0f, 40.0f};
        mt.layer = layer;
        reg.emplace<Transform>(mob, mt);
        reg.emplace<MobRef>(mob, MobRef{0, 1, 500, 500});

        const MeleeDef& fist = unarmed_melee();
        CHECK(fist.dmg >= 1);
        CHECK(fist.cooldownMs >= 1);

        const std::int16_t hp0 = reg.get<MobRef>(mob).hp;
        CHECK(player_melee_step(reg, pool, bus, layer, dt, /*wantsAttack=*/true,
                                /*tick=*/1u) == true);
        CHECK(reg.get<MobRef>(mob).hp ==
              hp0 - static_cast<std::int16_t>(fist.dmg));
        // S22: темп замаха — ДЛИНА ОКНА `swing` на слоте тела, и число то же
        // самое, только в тиках (перевод вверх, [core/tick.h] ms_to_ticks).
        CHECK(acting_what(reg.get<Acting>(self), ActSlot::Body, 1u) == kActSwing);
        CHECK(act_slot(reg.get<Acting>(self), ActSlot::Body).durTicks ==
              ms_to_ticks(fist.cooldownMs));
    }

    // ---- 2. Melee bare fists, high STR/AGI/level → scaled dmg + scaled CD --
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        const LayerId layer = 0;

        const NpcId sid = pool.spawn();
        pool.hp(sid) = 100;
        pool.max_hp(sid) = 100;

        const Entity self = reg.create();
        Transform st;
        st.pos = vec3{40.0f, 40.0f, 40.0f};
        st.layer = layer;
        reg.emplace<Transform>(self, st);
        reg.emplace<NpcRef>(self, NpcRef{sid});
        CameraTag cam{};
        cam.yaw = 0.0f;
        cam.pitch = 0.0f;
        reg.emplace<CameraTag>(self, cam);

        RpgStats rs = fresh_rpg(10);
        rs.attr[static_cast<std::size_t>(Attr::Str)] = 20;
        rs.attr[static_cast<std::size_t>(Attr::Agi)] = 20;
        reg.emplace<RpgStats>(self, rs);

        const Entity mob = reg.create();
        Transform mt;
        mt.pos = vec3{41.0f, 40.0f, 40.0f};
        mt.layer = layer;
        reg.emplace<Transform>(mob, mt);
        reg.emplace<MobRef>(mob, MobRef{0, 1, 500, 500});

        const MeleeDef& fist = unarmed_melee();
        // weaponId 0 = bare hands sentinel — same as combat.cpp heldWeapon default.
        const std::int16_t expectDmg =
            melee_damage(rs, /*weaponId=*/0, static_cast<std::int16_t>(fist.dmg));
        // Fists CD is 340 < kHeavyWeaponCooldownMs (650) → STR heavy mult = 1000.
        // Only AGI shortens the swing.
        const std::uint32_t agiE3 = agi_attack_speed_mult_e3(rs);
        const std::uint32_t strE3 =
            str_heavy_weapon_speed_mult_e3(rs, fist.cooldownMs);
        CHECK(strE3 == 1000u);   // light weapon gate
        const std::uint32_t expectCd =
            (static_cast<std::uint32_t>(fist.cooldownMs) * agiE3 * strE3) /
            1000000u;
        CHECK(expectDmg > static_cast<std::int16_t>(fist.dmg));
        CHECK(expectCd < fist.cooldownMs);
        CHECK(expectCd >= 1u);

        const std::int16_t hp0 = reg.get<MobRef>(mob).hp;
        CHECK(player_melee_step(reg, pool, bus, layer, dt, /*wantsAttack=*/true,
                                /*tick=*/1u) == true);
        CHECK(reg.get<MobRef>(mob).hp == hp0 - expectDmg);
        CHECK(act_slot(reg.get<Acting>(self), ActSlot::Body).durTicks ==
              ms_to_ticks(static_cast<std::uint32_t>(expectCd)));
    }

    // ---- 3. Ranged, NO RpgStats → table cooldown (identity) ----------------
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        const LayerId layer = 0;

        const NpcId sid = pool.spawn();
        pool.hp(sid) = 100;
        pool.max_hp(sid) = 100;

        ItemId gun = kInvalidItem;
        const RangedDef* def = nullptr;
        for (ItemId i = 1; i <= kItemCount; ++i) {
            if (const RangedDef* d = ranged_for_item(i)) {
                if (d->pellets == 1 && d->magazine >= 8 && d->dmg >= 20) {
                    gun = i;
                    def = d;
                    break;
                }
            }
        }
        CHECK(def != nullptr);
        CHECK(gun != kInvalidItem);

        Inventory& inv = pool.inventory(sid);
        inv.slots[0] = ItemSlot{gun, 1};
        inv.slots[1] = ItemSlot{def->ammo, 30};

        const Entity shooter = reg.create();
        Transform st;
        st.pos = vec3{40.0f, 40.0f, 40.0f};
        st.layer = layer;
        reg.emplace<Transform>(shooter, st);
        reg.emplace<NpcRef>(shooter, NpcRef{sid});
        CameraTag cam{};
        cam.yaw = 0.0f;
        cam.pitch = 0.0f;
        reg.emplace<CameraTag>(shooter, cam);
        // Pre-armed: skip the gun-swap + reload branches so tick 0 fires.
        reg.emplace<PlayerRanged>(
            shooter, PlayerRanged{{GunHand{def->magazine, gun}, GunHand{}}, 0, 0});

        CHECK(fire_hands(reg, pool, layer, /*wantFireL=*/true, false, dt,
                                 /*tick=*/1u) == 1u);
        CHECK(act_slot(reg.get<Acting>(shooter), ActSlot::HandL).durTicks ==
              ms_to_ticks(def->cooldownMs));
    }

    // ---- 4. Ranged, high AGI → shortened cooldown --------------------------
    {
        Registry reg;
        NpcPool pool;
        pool.init();
        const LayerId layer = 0;

        const NpcId sid = pool.spawn();
        pool.hp(sid) = 100;
        pool.max_hp(sid) = 100;

        ItemId gun = kInvalidItem;
        const RangedDef* def = nullptr;
        for (ItemId i = 1; i <= kItemCount; ++i) {
            if (const RangedDef* d = ranged_for_item(i)) {
                if (d->pellets == 1 && d->magazine >= 8 && d->dmg >= 20) {
                    gun = i;
                    def = d;
                    break;
                }
            }
        }
        CHECK(def != nullptr);

        Inventory& inv = pool.inventory(sid);
        inv.slots[0] = ItemSlot{gun, 1};
        inv.slots[1] = ItemSlot{def->ammo, 30};

        const Entity shooter = reg.create();
        Transform st;
        st.pos = vec3{40.0f, 40.0f, 40.0f};
        st.layer = layer;
        reg.emplace<Transform>(shooter, st);
        reg.emplace<NpcRef>(shooter, NpcRef{sid});
        CameraTag cam{};
        cam.yaw = 0.0f;
        cam.pitch = 0.0f;
        reg.emplace<CameraTag>(shooter, cam);

        RpgStats rs = fresh_rpg(10);
        rs.attr[static_cast<std::size_t>(Attr::Agi)] = 20;
        reg.emplace<RpgStats>(shooter, rs);

        reg.emplace<PlayerRanged>(
            shooter, PlayerRanged{{GunHand{def->magazine, gun}, GunHand{}}, 0, 0});

        const std::uint32_t agiE3 = agi_attack_speed_mult_e3(rs);
        const std::uint32_t expectCd =
            (static_cast<std::uint32_t>(def->cooldownMs) * agiE3) / 1000u;
        CHECK(agiE3 < 1000u);
        CHECK(expectCd < def->cooldownMs);
        CHECK(expectCd >= 1u);

        CHECK(fire_hands(reg, pool, layer, /*wantFireL=*/true, false, dt,
                                 /*tick=*/1u) == 1u);
        CHECK(act_slot(reg.get<Acting>(shooter), ActSlot::HandL).durTicks ==
              ms_to_ticks(static_cast<std::uint32_t>(expectCd)));
    }
}

// ВСЕЛЕНИЕ СО СВОЕЙ АНКЕТОЙ (шаг 4 анкеты; владелец 2026-11-30 отменил POSRPG
// «лист следует за разумом»): добровольный прыжок камеры переносит только
// СЧЁТЧИКИ носителя (убито, выстрелы/попадания), лист остаётся у своего тела —
// вселился в старика, стал стариком. transfer_player_progression — общий штамп
// (main.cpp possess_nearest_survivor зовёт его после переноса камеры).
static void test_rpg_possess_transfer() {
    Registry reg;
    NpcPool pool;
    pool.init();
    const LayerId layer = 0;

    const NpcId idA = pool.spawn();
    const NpcId idB = pool.spawn();
    CHECK(idA != kInvalidNpc);
    CHECK(idB != kInvalidNpc);
    pool.cx(idA) = 10; pool.cy(idA) = 10; pool.cz(idA) = 1;
    pool.height_mm(idA) = 1750;
    pool.cx(idB) = 12; pool.cy(idB) = 10; pool.cz(idB) = 1;
    pool.height_mm(idB) = 1700;
    // Свой лист у жителя-цели, отличимый от листа игрока ниже.
    pool.rpg(idB) = random_rpg(8, idB);

    // Player body + ordinary resident. Both carry their row's sheet: every
    // embodiment lays it (шаг 3 анкеты), not only the player's.
    Entity from = embody_as_player(reg, pool, idA, layer);
    Entity to = embody(reg, pool, idB, layer);
    CHECK(from != entt::null);
    CHECK(to != entt::null);
    CHECK(reg.all_of<RpgStats>(from));
    CHECK(reg.all_of<RpgStats>(to));
    CHECK(!reg.all_of<PlayerMelee>(from));
    CHECK(!reg.all_of<PlayerRanged>(from));

    {
        RpgStats& rs = reg.get<RpgStats>(from);
        rs.xp = 777u;
        rs.psi = 42;
        rs.level = 5;
        rs.attrPoints = 3;
        rs.attr[static_cast<std::size_t>(Attr::Str)] = 11;
        rs.attr[static_cast<std::size_t>(Attr::Agi)] = 9;
        rs.attr[static_cast<std::size_t>(Attr::Int)] = 7;
    }
    reg.emplace<PlayerMelee>(from, PlayerMelee{/*kills=*/99});
    {
        PlayerRanged pr{};
        pr.hand[0].magCount = 12;
        pr.hand[0].weapon = static_cast<ItemId>(7);
        pr.shots = 7;
        pr.hits = 3;
        reg.emplace<PlayerRanged>(from, pr);
    }

    transfer_player_progression(reg, from, to);

    // Лист остался у своих тел: цель — со своим листом строки, покинутое тело
    // — с нажитым игроком.
    CHECK(reg.all_of<RpgStats>(to));
    const bool ownSheet =
        reg.all_of<RpgStats>(to) &&
        std::memcmp(&reg.get<RpgStats>(to), &pool.rpg(idB), sizeof(RpgStats)) == 0;
    CHECK(ownSheet);
    CHECK(reg.get<RpgStats>(from).xp == 777u);
    CHECK(reg.get<RpgStats>(from).level == 5);
    std::fprintf(stderr,
                 "[rpg] вселение: у цели %s лист (ур. %u, строка ур. %u), у "
                 "покинутого ур. %u; убито %u, выстрелов %u — за разумом\n",
                 ownSheet ? "СВОЙ" : "ЧУЖОЙ",
                 static_cast<unsigned>(reg.get<RpgStats>(to).level),
                 static_cast<unsigned>(pool.rpg(idB).level),
                 static_cast<unsigned>(reg.get<RpgStats>(from).level),
                 reg.all_of<PlayerMelee>(to) ? reg.get<PlayerMelee>(to).kills : 0u,
                 reg.all_of<PlayerRanged>(to) ? reg.get<PlayerRanged>(to).shots : 0u);

    // Kills MOVED.
    CHECK(reg.all_of<PlayerMelee>(to));
    CHECK(reg.get<PlayerMelee>(to).kills == 99);
    CHECK(reg.get<PlayerMelee>(from).kills == 0);

    // Cumulative shots/hits MOVED; chambered mag STAYS on the abandoned body.
    CHECK(reg.all_of<PlayerRanged>(to));
    CHECK(reg.get<PlayerRanged>(to).shots == 7);
    CHECK(reg.get<PlayerRanged>(to).hits == 3);
    CHECK(reg.get<PlayerRanged>(to).hand[0].magCount == 0);
    CHECK(reg.get<PlayerRanged>(to).hand[0].weapon == static_cast<ItemId>(0));
    CHECK(reg.get<PlayerRanged>(from).hand[0].magCount == 12);
    CHECK(reg.get<PlayerRanged>(from).hand[0].weapon == static_cast<ItemId>(7));
    CHECK(reg.get<PlayerRanged>(from).shots == 0);
    CHECK(reg.get<PlayerRanged>(from).hits == 0);

    // Idempotent no-op on same entity; invalid handles do not crash.
    transfer_player_progression(reg, to, to);
    CHECK(reg.get<PlayerMelee>(to).kills == 99);
    transfer_player_progression(reg, entt::null, to);
    transfer_player_progression(reg, to, entt::null);
}

// jirnyak §19: death dumps the NPC 8×8 bag into Corpse (8 slots) then same-cell
// Containers (kCellSize grid on the torus). Staged table loot (CorpseLootPending)
// still fills first; inventory overflow lands in the cell container.
//
// finalize_deaths does not require a tag beyond Dead + optional NpcRef/MobRef —
// MobTag is not a component in this codebase. Container::kind is a raw u8
// holding a ContainerKind value (no Crate enumerator; RoomStash is fine).
// Body Y is lowered by 0.45f when the Corpse is built, so the overflow box must
// share the post-flatten cell, not merely the pre-death one.
static void test_death_spills_inventory_to_corpse_and_cell() {
    LevelStack deathStack; // труп раскладывается в кадре слоя (CANON S28)
    deathStack.push_layer();
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();

    const NpcId id = pool.spawn();
    CHECK(id != kInvalidNpc);
    Inventory& inv = pool.inventory(id);
    // Fill more than kMaxCorpseSlots (8) so overflow must hit the container.
    const ItemId a = static_cast<ItemId>(1);
    const ItemId b = static_cast<ItemId>(2);
    for (int i = 0; i < 10; ++i) {
        inv.slots[static_cast<std::size_t>(i)].item = (i < 8) ? a : b;
        inv.slots[static_cast<std::size_t>(i)].count = 1;
    }

    // Place the body so that after finalize's y -= 0.45f both body and box sit
    // in macro cell (1,1,0): floor((2.5-0.45)/2) == floor(2.8/2) == 1.
    Entity mob = reg.create();
    Transform tr;
    tr.pos = {2.5f, 2.5f, 1.0f};
    tr.layer = 0;
    reg.emplace<Transform>(mob, tr);
    reg.emplace<AABB>(mob, AABB{vec3{0.3f, 0.3f, 0.9f}});
    reg.emplace<Renderable>(mob, Renderable{});
    reg.emplace<NpcRef>(mob, NpcRef{id});
    reg.emplace<Dead>(mob, Dead{/*killer*/entt::null, /*channel*/0});

    Entity box = reg.create();
    Transform bt;
    bt.pos = {2.8f, 2.8f, 1.0f};
    bt.layer = 0;
    reg.emplace<Transform>(box, bt);
    Container c{};
    c.kind = static_cast<std::uint8_t>(ContainerKind::RoomStash);
    reg.emplace<Container>(box, c);

    // No CorpseLootPending — pure inventory path.
    const std::uint32_t n = finalize_deaths(reg, deathStack, pool, bus, /*tick*/2);
    CHECK(n == 1);
    CHECK(reg.all_of<Corpse>(mob));
    // C: труп несёт канонический 64-слотовый контейнер — ВСЯ сумка легла на
    // труп (inventory_give стекует), перелив в ящик клетки не понадобился
    // (путь остался страховкой на действительно полный труп).
    const Inventory& ci = reg.get<Container>(mob).inv;
    int foundA = 0, foundBCorpse = 0;
    for (int i = 0; i < kInvSlots; ++i) {
        if (ci.slots[i].item == a) foundA += static_cast<int>(ci.slots[i].count);
        if (ci.slots[i].item == b)
            foundBCorpse += static_cast<int>(ci.slots[i].count);
    }
    CHECK(foundA == 8);
    CHECK(foundBCorpse == 2);
    const Container& boxC = reg.get<Container>(box);
    int foundB = 0;
    for (std::uint8_t si = 0; si < kInvSlots; ++si)
        if (boxC.inv.slots[si].item == b) foundB += static_cast<int>(boxC.inv.slots[si].count);
    CHECK(foundB == 0);
    // Live bag emptied so a recycled row cannot resurrect loot.
    for (const ItemSlot& s : pool.inventory(id).slots) {
        CHECK(s.item == kInvalidItem);
        CHECK(s.count == 0);
    }
}


static void test_capability_seam() {
    CHECK(capability_e3(nullptr, kVerbStrike) == 1000u);
    CHECK(capability(nullptr, kVerbStrike) == 1.0f);
    CHECK(capability_e3(nullptr, static_cast<std::uint8_t>(kVerbCount)) == 1000u);
    CHECK(capability(nullptr, 255u) == 1.0f);

    const RpgStats low = fresh_rpg(1);
    const RpgStats high = random_rpg(50, 42u);
    CHECK(capability_e3(&high, 255u) == 1000u);
    CHECK(capability(&high, 255u) == 1.0f);
    for (std::uint8_t v = 0; v < kVerbCount; ++v) {
        CHECK(capability_e3(&low, v) == 1000u);
        CHECK(capability(&high, v) == 1.0f);
    }
}


// ДВЕРЬ ОПЫТА — ЧИТАТЕЛЬ ДЕЯНИЙ (verbs-xp О2). Кадр игры — до восьми подшагов
// сима, каждый со своим `finalize_deaths`, и ОДИН проход `deed_xp_step` до
// единственной очистки шины. Опыт кладёт читатель, не смерть: цену деяние
// везёт само (вид и уровень жертвы — в момент акта), и игрок не особенный —
// убийца здесь житель с записью, рост здоровья ложится в его строку.
// Мутации: «смерть начисляет сама» (опыт до читателя ≠ 0, после — двойной),
// «деяние без цены» (вместо 119 — цена глагола 10 на каждое) — красные.
static void test_xp_one_door_of_deeds() {
    LevelStack st;
    st.push_layer();
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();

    const auto person = [&](const vec3& at, std::uint8_t level, NpcId& id) {
        id = pool.spawn();
        pool.hp(id) = 50;
        pool.max_hp(id) = 100;
        const Entity e = reg.create();
        reg.emplace<Transform>(e, Transform{at, 0});
        reg.emplace<NpcRef>(e, NpcRef{id});
        reg.emplace<RpgStats>(e, fresh_rpg(level));
        return e;
    };
    const auto tvar = [&](const vec3& at, Entity killer) {
        const Entity m = reg.create();
        reg.emplace<Transform>(m, Transform{at, 0});
        reg.emplace<MobRef>(m, MobRef{static_cast<std::uint8_t>(MobKind::Tvar), 1,
                                      10, 10});
        reg.emplace<Dead>(m, Dead{killer, 0});
    };

    NpcId kid = kInvalidNpc, vid = kInvalidNpc, sid = kInvalidNpc, fid = kInvalidNpc;
    const Entity killer = person(vec3{10, 10, 4}, 1, kid);

    // Подшаг 1: две Твари 1-го уровня (по 50).
    tvar(vec3{11, 10, 4}, killer);
    tvar(vec3{12, 10, 4}, killer);
    CHECK(finalize_deaths(reg, st, pool, bus, 1) == 2u);
    const std::uint32_t beforeReader = reg.get<RpgStats>(killer).xp;
    CHECK(beforeReader == 0u);   // смерть опыта не кладёт — дверь одна

    // Подшаг 2: житель 5-го уровня по живому листу (19).
    const Entity victim = person(vec3{13, 10, 4}, 5, vid);
    reg.emplace<Dead>(victim, Dead{killer, 0});
    CHECK(finalize_deaths(reg, st, pool, bus, 2) == 1u);

    // Подшаг 3: убил себя своим оружием и убит миром — опыта не стоят.
    const Entity self = person(vec3{20, 10, 4}, 1, sid);
    reg.emplace<Dead>(self, Dead{self, 0});
    const Entity fallen = person(vec3{22, 10, 4}, 1, fid);
    reg.emplace<Dead>(fallen, Dead{kWorldActor, 0});
    CHECK(finalize_deaths(reg, st, pool, bus, 3) == 2u);

    // Деяний «убить» пять — у каждой смерти; мобьи — над не-человеком.
    std::uint32_t kills = 0, beasts = 0;
    for (std::size_t i = 0; i < bus.size(); ++i) {
        const Event& ev = bus.events()[i];
        if (ev.type != EventType::Deed) continue;
        CHECK((ev.c >> 24) == kVerbKill);
        ++kills;
        if (ev.b == kDeedNotPerson) ++beasts;
    }
    CHECK(kills == 5u);
    CHECK(beasts == 2u);

    // ОДИН проход читателя за кадр: 50 + 50 + 19 = 119 -> ур. 2 (порог 100),
    // остаток 19; рост максимума здоровья — в строке убийцы.
    const XpTick t = deed_xp_step(reg, pool, bus);
    CHECK(t.deeds == 5u);
    CHECK(t.awarded == 3u);
    CHECK(t.xp == 119u);
    CHECK(t.levels == 1u);
    const RpgStats& ks = reg.get<RpgStats>(killer);
    CHECK(ks.level == 2u);
    CHECK(ks.xp == 19u);
    CHECK(pool.max_hp(kid) == static_cast<std::int16_t>(max_hp(ks)));
    CHECK(pool.max_hp(kid) > 100);
    CHECK(reg.get<RpgStats>(self).xp == 0u);   // корпус самоубийцы — без опыта
    bus.clear();
    const XpTick again = deed_xp_step(reg, pool, bus);
    CHECK(again.deeds == 0u && again.awarded == 0u);

    std::fprintf(stderr,
                 "[xp] дверь деяний: подшагов 3, деяний «убить» %u (над "
                 "не-человеком %u), начислено %u — опыт убийцы %u до читателя, "
                 "%llu за проход (ур. %u, остаток %u, здоровье макс. %d); сам "
                 "себя и мир — 0\n",
                 kills, beasts, t.awarded, beforeReader,
                 static_cast<unsigned long long>(t.xp),
                 static_cast<unsigned>(ks.level), static_cast<unsigned>(ks.xp),
                 static_cast<int>(pool.max_hp(kid)));
}

// ОДНА ДВЕРЬ МНОЖИТЕЛЕЙ (CANON S30 п.7): нужды × ноша × ловкость — темп, сила
// листа — обе силы хода, и у ЛЮБОГО тела, а не только у носителя камеры. Два
// жителя без камеры: усталый, перегруженный и ловкий против незасеянного
// (часы не пошли — темп 1, а не ×0.24 голода-жажды-изнеможения сразу).
// Ведение исполняет заявку с темпом тела — скорость и замысел подъёма.
// Мутации: «темп только у носителя камеры», «ведение без темпа», «сила не из
// листа» — красные.
// ПОХОДКА — ОДИН ЗАКОН ДЛЯ ЛЮБОГО ТЕЛА (владелец 2026-12-01: «игрок = NPC»; «бег
// через Shift + расход ресурса, как в ГигаХруще 1»). Шаг и бег — две походки
// одного дома ([game/guide.h]); прибавку бега сверх шага режет жажда
// (`gait_speed`, доля `Climb::run` = запас воды); бег на опоре пьёт воду
// (`kRunWaterPerSec`) у жителя и у носителя камеры одной ценой; шаг — бесплатен.
static void test_gait_one_law_for_every_body() {
    // Дверь походки: заявка не выше шага — как есть; бег — шаг + доля прибавки.
    CHECK(gait_speed(kWalkSpeedMps, 0.0f) == kWalkSpeedMps);
    CHECK(gait_speed(0.5f, 0.0f) == 0.5f);
    CHECK(gait_speed(kRunSpeedMps, 1.0f) == kRunSpeedMps);
    CHECK(std::fabs(gait_speed(kRunSpeedMps, 0.25f) -
                    (kWalkSpeedMps + 0.25f * (kRunSpeedMps - kWalkSpeedMps))) < 1e-6f);
    CHECK(gait_speed(kRunSpeedMps, 0.0f) == kWalkSpeedMps);  // без воды — шагом
    CHECK(kFleeSpeed == kRunSpeedMps);                       // бегство — бег

    // ШАГ — СВОЙСТВО ТЕЛА, ЗАКОН ФРУДА (владелец 2026-12-01): шаг тела =
    // √(Fr·|g|·L), L = 0.53 роста. Опорное тело (рост по умолчанию, стандартная
    // тяжесть) — ровно `kWalkSpeedMps`; своё — множитель `body_walk_scale`.
    // Мутации: «множитель без роста», «без тяжести» — красные.
    {
        const float g0 = length(GravityField{}.global);
        CHECK(std::fabs(body_walk_scale(kDefaultHeightMm, g0) - 1.0f) < 1e-6f);
        CHECK(std::fabs(body_walk_scale(0, g0) - 1.0f) < 1e-6f);  // незасеянный рост
        const float tall = kWalkSpeedMps * body_walk_scale(2000, g0);
        const float legTall = kLegOfHeight * 2.0f;
        CHECK(std::fabs(tall - std::sqrt(kWalkFroude * g0 * legTall)) < 1e-4f);
        CHECK(body_walk_scale(1500, g0) < 1.0f);                 // ниже — медленнее
        CHECK(std::fabs(body_walk_scale(kDefaultHeightMm, 0.5f * g0) -
                        std::sqrt(0.5f)) < 1e-5f);                // слабее тяжесть
        CHECK(body_walk_scale(kDefaultHeightMm, 0.0f) == 0.0f);  // невесомость
        std::printf("[gait] шаг опорного тела %.3f м/с, бег %.3f; рост 1.5 м — шаг "
                    "%.3f, 2.0 м — %.3f\n",
                    static_cast<double>(kWalkSpeedMps),
                    static_cast<double>(kRunSpeedMps),
                    static_cast<double>(kWalkSpeedMps * body_walk_scale(1500, g0)),
                    static_cast<double>(tall));
    }

    NpcPool pool;
    pool.init();
    Registry reg;
    seed_floor_population(pool, /*floor=*/0, /*n=*/4, /*seed=*/3u);
    const NpcId ra = 0, rb = 1, rc = 2, rd = 3;
    // Опорный рост у всех четырёх: здесь судится вода и бег, а не рост —
    // шаг своего роста держит проверка закона Фруда выше и `test_pace_…`.
    for (NpcId r = 0; r < 4; ++r) pool.height_mm(r) = kDefaultHeightMm;
    const Entity a = embody(reg, pool, ra, 0);           // житель, бежит, напоен
    const Entity b = embody(reg, pool, rb, 0);           // житель, бежит, жаждет
    const Entity c = embody(reg, pool, rc, 0);           // житель, идёт шагом
    const Entity d = embody_as_player(reg, pool, rd, 0); // носитель камеры, бежит
    CHECK(a != entt::null && b != entt::null && c != entt::null && d != entt::null);
    if (a == entt::null || b == entt::null || c == entt::null || d == entt::null) return;
    CHECK(reg.all_of<CameraTag>(d) && !reg.all_of<CameraTag>(a));
    const NpcId ids[4] = {ra, rb, rc, rd};
    const Entity es[4] = {a, b, c, d};
    const float water0[4] = {kNeedMax, 0.25f * kNeedMax, kNeedMax, kNeedMax};
    for (int i = 0; i < 4; ++i) {
        Needs& n = pool.needs(ids[i]);
        n.seeded = 1;
        n.food = kNeedMax;
        n.water = water0[i];
        n.sleep = kNeedMax;
        reg.get<RpgStats>(es[i]) = RpgStats{};   // ловкость 0 — темп 1
        pool.inventory(ids[i]).clear();
        reg.get<GravityAffected>(es[i]).grounded = true;
    }

    // Один период визитов: толпа — по разу, носитель камеры — каждый тик.
    for (std::uint64_t t = 0; t < kEncumbrancePeriod; ++t)
        (void)encumbrance_step(reg, pool, 0, kSimDt, t);
    CHECK(reg.get<Climb>(a).run == 1.0f);
    CHECK(std::fabs(reg.get<Climb>(b).run - 0.25f) < 1e-6f);
    CHECK(reg.get<Climb>(a).pace == 1.0f && reg.get<Climb>(b).pace == 1.0f);

    // Ведение: та же заявка бегства — напоенный бежит, жаждущий — шаг + четверть.
    const std::uint64_t tick = 100;
    CHECK(steer_claim(reg, a, tick, SteerRank::Flee, target_dir(vec3{1, 0, 0}, kFleeSpeed)));
    CHECK(steer_claim(reg, b, tick, SteerRank::Flee, target_dir(vec3{1, 0, 0}, kFleeSpeed)));
    (void)guide_step(reg, ZoneNav{}, 0, tick, nullptr, nullptr);
    const float va = length(reg.get<Velocity>(a).v);
    const float vb = length(reg.get<Velocity>(b).v);
    CHECK(std::fabs(va - kRunSpeedMps) < 1e-4f);
    // явной формулой, а не той же дверью: сверка двери с собой мутацию не видит
    CHECK(std::fabs(vb - (kWalkSpeedMps + 0.25f * (kRunSpeedMps - kWalkSpeedMps))) < 1e-4f);

    // Цена бега: на опоре, полным бегом — житель A и носитель камеры D; шагом — C.
    for (int i = 0; i < 4; ++i) pool.needs(ids[i]).water = water0[i];
    reg.get<Velocity>(a).v = vec3{kRunSpeedMps, 0, 0};
    reg.get<Velocity>(c).v = vec3{kWalkSpeedMps, 0, 0};
    reg.get<Velocity>(d).v = vec3{kRunSpeedMps, 0, 0};
    reg.get<Velocity>(b).v = vec3{0, 0, 0};
    std::uint32_t running = 0;
    for (std::uint64_t t = 0; t < kEncumbrancePeriod; ++t)
        running += encumbrance_step(reg, pool, 0, kSimDt, t).running;
    const float want = kRunWaterPerSec * kSimDt * static_cast<float>(kEncumbrancePeriod);
    const float lostA = kNeedMax - pool.needs(ra).water;
    const float lostD = kNeedMax - pool.needs(rd).water;
    const float lostC = kNeedMax - pool.needs(rc).water;
    CHECK(std::fabs(lostA - want) < 1e-4f);
    CHECK(std::fabs(lostD - want) < 1e-4f);         // одна цена: игрок = житель
    CHECK(lostC == 0.0f);                           // шаг бесплатен
    CHECK(pool.needs(rb).water == water0[1]);       // стоящий не платит
    CHECK(running == 1u + static_cast<std::uint32_t>(kEncumbrancePeriod));

    std::fprintf(stderr,
                 "[походка] шаг %.2f / бег %.2f м/с; жажда 25%% — бег %.2f; "
                 "за %llu тиков бега вода −%.4f у жителя и −%.4f у носителя "
                 "камеры, шагом −%.4f\n",
                 static_cast<double>(kWalkSpeedMps), static_cast<double>(kRunSpeedMps),
                 static_cast<double>(vb),
                 static_cast<unsigned long long>(kEncumbrancePeriod),
                 static_cast<double>(lostA), static_cast<double>(lostD),
                 static_cast<double>(lostC));
}

static void test_pace_one_door_for_every_body() {
    NpcPool pool;
    pool.init();
    Registry reg;
    seed_floor_population(pool, /*floor=*/0, /*n=*/4, /*seed=*/3u);
    const NpcId ta = 0, tb = 1;
    // A — своего (засеянного) роста: темп обязан нести его шаг; B — опорного,
    // чтобы «незасеянная строка — норма» читалась ровно единицей.
    pool.height_mm(tb) = kDefaultHeightMm;
    CHECK(pool.height_mm(ta) != kDefaultHeightMm);  // иначе рост не судится
    const Entity a = embody(reg, pool, ta, 0);
    const Entity b = embody(reg, pool, tb, 0);
    CHECK(a != entt::null && b != entt::null);
    if (a == entt::null || b == entt::null) return;
    CHECK(!reg.all_of<CameraTag>(a) && !reg.all_of<CameraTag>(b));

    // A: изнеможён (сон 0), сыт и напоен; перегружен; ловкость 10, сила 16.
    Needs& na = pool.needs(ta);
    na.seeded = 1;
    na.food = kNeedMax;
    na.water = kNeedMax;
    na.sleep = 0.0f;
    RpgStats& sa = reg.get<RpgStats>(a);
    sa.attr[static_cast<std::size_t>(Attr::Agi)] = 10;
    sa.attr[static_cast<std::size_t>(Attr::Str)] = 16;
    std::uint32_t heaviest = 0;
    ItemId hid = kInvalidItem;
    for (ItemId i = 1; i <= static_cast<ItemId>(kItemCount); ++i)
        if (item_def(i).massG > heaviest) { heaviest = item_def(i).massG; hid = i; }
    pool.inventory(ta).clear();
    const std::uint32_t cap = carry_capacity_g(sa);
    const std::uint16_t n = static_cast<std::uint16_t>(cap * 3u / 2u / heaviest + 1u);
    pool.inventory(ta).slots[0] = ItemSlot{hid, n};
    // B: часы не пошли, лист пуст, сумка пуста.
    pool.needs(tb).seeded = 0;
    reg.get<RpgStats>(b) = RpgStats{};
    pool.inventory(tb).clear();

    for (std::uint64_t t = 0; t < kEncumbrancePeriod; ++t)  // каждый — один визит
        (void)encumbrance_step(reg, pool, 0, kSimDt, t);

    const float loadScale =
        encumbrance_of(inventory_mass_g(pool.inventory(ta)), cap).speedScale;
    const float wantA = needs_speed_scale(na) * loadScale *
                        (static_cast<float>(agi_move_speed_mult_e3(sa)) / 1000.0f) *
                        body_walk_scale(pool.height_mm(ta),
                                        length(GravityField{}.global));
    const Climb& ca = reg.get<Climb>(a);
    const Climb& cb = reg.get<Climb>(b);
    CHECK(loadScale < 1.0f);                       // перегруз и правда режет
    CHECK(std::fabs(ca.pace - wantA) < 1e-5f);
    CHECK(ca.pace < 0.5f);                         // сон ×0.5 × ноша × 1.10
    CHECK(cb.pace == 1.0f);                        // незасеянная строка — норма
    // Сила 16 = вдвое больше ноши — и вдвое сильнее ноги и хват (на кг тела).
    const float g0 = length(GravityField{}.global);
    const float perKgA = ca.legs / (body_mass_kg(pool.height_mm(ta)) * g0);
    const float perKgB = cb.legs / (body_mass_kg(pool.height_mm(tb)) * g0);
    CHECK(std::fabs(perKgA - 2.0f * kHumanLegsOfWeight) < 1e-4f);
    CHECK(std::fabs(perKgB - kHumanLegsOfWeight) < 1e-4f);
    CHECK(std::fabs(ca.grip / ca.legs - kHumanGripOfWeight / kHumanLegsOfWeight) < 1e-5f);

    // Ведение: одна и та же заявка — скорость исполняется с темпом тела.
    const std::uint64_t tick = 100;
    CHECK(steer_claim(reg, a, tick, SteerRank::Walk,
                      target_dir(vec3{1, 0, 0}, kWalkSpeedMps)));
    CHECK(steer_claim(reg, b, tick, SteerRank::Walk,
                      target_dir(vec3{1, 0, 0}, kWalkSpeedMps)));
    (void)guide_step(reg, ZoneNav{}, 0, tick, nullptr, nullptr);
    const float va = length(reg.get<Velocity>(a).v);
    const float vb = length(reg.get<Velocity>(b).v);
    CHECK(std::fabs(va - kWalkSpeedMps * ca.pace) < 1e-4f);
    CHECK(std::fabs(vb - kWalkSpeedMps) < 1e-4f);
    CHECK(std::fabs(reg.get<Climb>(a).drive - kWalkSpeedMps * ca.pace) < 1e-4f);

    std::fprintf(stderr,
                 "[темп] житель без камеры: сон 0 × ноша %.2f × ловкость 10 = "
                 "темп %.3f, идёт %.2f м/с из %.2f; сила 16 — ноги %.2f веса; "
                 "незасеянный — темп %.2f, %.2f м/с\n",
                 static_cast<double>(loadScale), static_cast<double>(ca.pace),
                 static_cast<double>(va), static_cast<double>(kWalkSpeedMps),
                 static_cast<double>(perKgA), static_cast<double>(cb.pace),
                 static_cast<double>(vb));
}

// РАНГ — ПЕРЕПИСЬ (verbs-xp О5): счёт = нажитый опыт + стоимость сумки, по
// всему пулу; воплощённого судит ЖИВОЙ лист тела (новее строки до свёртки).
// Закрытая формула нажитого опыта сверяется с суммой порогов кривой на всех
// уровнях. Мутации «кумулятив без последнего порога», «воплощённого судит
// строка», «воплощённый посчитан дважды» — красные.
static void test_rank_census_xp_plus_value() {
    // Нажитый опыт = Σ порогов до уровня + опыт сверх (закрытая формула).
    std::uint64_t sum = 0;
    std::uint32_t closedOk = 0;
    for (int lv = 1; lv <= 255; ++lv) {
        if (lv >= 2) sum += xp_for_level(static_cast<std::uint8_t>(lv));
        RpgStats r = fresh_rpg(1);
        r.level = static_cast<std::uint8_t>(lv);
        r.xp = 7;
        if (xp_total(r) == sum + 7u) ++closedOk;
    }
    CHECK(closedOk == 255u);

    NpcPool pool;
    pool.init();
    Registry reg;
    const NpcId vet = pool.spawn();    // ветеран 6-го уровня, пустая сумка
    const NpcId rich = pool.spawn();   // новичок с дорогой вещью
    const NpcId body = pool.spawn();   // воплощён: живой лист выше строки
    const NpcId poor = pool.spawn();   // новичок без ничего
    for (NpcId id : {vet, rich, body, poor}) {
        pool.rpg(id) = fresh_rpg(1);
        pool.inventory(id).clear();
    }
    pool.rpg(vet).level = 6;
    ItemId dear = kInvalidItem;
    std::int32_t dearRub = 0;
    for (ItemId i = 1; i <= static_cast<ItemId>(kItemCount); ++i)
        if (item_def(i).value > dearRub) { dearRub = item_def(i).value; dear = i; }
    pool.inventory(rich).slots[0] = ItemSlot{dear, 1};
    const Entity e = reg.create();
    reg.emplace<NpcRef>(e, NpcRef{body, pool.generation(body)});
    RpgStats live = fresh_rpg(1);
    live.level = 9;                    // строка ещё 1-го — свёртки не было
    reg.emplace<RpgStats>(e, live);
    pool.set_embodied(body, true);

    const RankCensus rc = rank_census(reg, pool, poor);
    CHECK(rc.records == 4u);                      // воплощённый — один раз
    // Ожидание — те же четыре счёта, упорядоченные независимо.
    struct Want { NpcId id; std::uint64_t score; };
    Want want[4] = {{body, xp_total(live)},
                    {vet, xp_total(pool.rpg(vet))},
                    {rich, static_cast<std::uint64_t>(dearRub)},
                    {poor, 0u}};
    std::sort(want, want + 4,
              [](const Want& x, const Want& y) { return x.score > y.score; });
    std::uint32_t inOrder = 0;
    for (std::size_t k = 0; k < 4; ++k)
        if (rc.top[k].id == want[k].id && rc.top[k].score == want[k].score) ++inOrder;
    CHECK(inOrder == 4u);
    // Воплощённого судит ЖИВОЙ лист (ур. 9), а не строка (ур. 1).
    std::uint8_t bodyLevel = 0;
    for (const RankEntry& r : rc.top)
        if (r.id == body) bodyLevel = r.level;
    CHECK(bodyLevel == 9u);
    CHECK(rc.place == 4u);
    CHECK(rc.who.score == 0u);
    std::fprintf(stderr,
                 "[rank] перепись: записей %u | живой лист ур.%u опыт %llu, "
                 "ветеран ур.6 опыт %llu, богач ₽%d — первый #%u | спрошенный "
                 "новичок %u-й\n",
                 rc.records, static_cast<unsigned>(bodyLevel),
                 static_cast<unsigned long long>(xp_total(live)),
                 static_cast<unsigned long long>(xp_total(pool.rpg(vet))), dearRub,
                 static_cast<unsigned>(rc.top[0].id), rc.place);
}

// БОГАТСТВО ЗАПИСИ — ВТОРАЯ ОСЬ ПРОГРЕССА (verbs-xp О4; владелец 2026-12-01:
// «опыт и богатство — две оси», «богатство — своё случайное число записи,
// независимое от уровня»). Функция: равномерно на [0, 2·среднее], среднее —
// профиля, оси независимы. Путь посева: часть ликвидаторов тратит на снаряжение
// БОЛЬШЕ среднего профиля — при общем бюджете профиля это невозможно. Мутации
// «бюджет = среднее профиля» (посев) и «богатство = уровню» — красные.
static void test_record_wealth_own_axis() {
    const std::int32_t mean = 1200;
    std::int64_t sum = 0;
    std::int32_t lo = mean, hi = 0;
    std::uint32_t inRange = 0;
    // Корреляция с броском уровня `1 + r%10` (тот же сид записи).
    double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
    const std::uint32_t n = 8192;
    for (std::uint32_t r = 1; r <= n; ++r) {
        const std::uint32_t seed = r * 2654435761u;
        const std::int32_t w = record_wealth(mean, seed);
        if (w >= 0 && w <= 2 * mean) ++inRange;
        if (w < lo) lo = w;
        if (w > hi) hi = w;
        sum += w;
        const double x = static_cast<double>(1u + seed % 10u), y = static_cast<double>(w);
        sx += x; sy += y; sxx += x * x; syy += y * y; sxy += x * y;
    }
    const double avg = static_cast<double>(sum) / n;
    const double cov = sxy / n - (sx / n) * (sy / n);
    const double rho = cov / std::sqrt((sxx / n - (sx / n) * (sx / n)) *
                                       (syy / n - (sy / n) * (sy / n)) + 1e-12);
    CHECK(inRange == n);
    CHECK(std::fabs(avg - mean) < 0.03 * mean);
    CHECK(lo < mean / 10 && hi > 2 * mean - mean / 10);   // весь отрезок
    CHECK(std::fabs(rho) < 0.05);                         // оси независимы
    CHECK(record_wealth(0, 7u) == 0);

    // Дверь кармана своим сидом: ликвидатор хрущей этажа 6. Снаряжение никогда
    // не дороже богатства ЗАПИСИ — при общем бюджете профиля запись с малым
    // богатством покупала бы на всё среднее (мутация — красная).
    const FloorSpec& spec = floor_spec(FloorKind::Khrushi);
    const std::uint16_t liq = static_cast<std::uint16_t>(Faction::Liquidators);
    const LootProfile* lo6 = loot_profile_pick(kLootProfiles, kLootProfileCount, liq, spec.name);
    CHECK(lo6 != nullptr);
    if (lo6 == nullptr) return;
    const std::int32_t profileMean = loot_query_of(*lo6, 6).budget;
    NpcPool pool;
    pool.init();
    std::uint32_t tried = 0, withinWealth = 0, armed = 0, belowMean = 0;
    for (std::uint32_t k = 1; tried < 512u; ++k) {
        const std::uint32_t r = hash_u32(k * 0x9e3779b9u);
        const std::int32_t wealth = record_wealth(profileMean, r);
        const NpcId id = pool.spawn();
        if (id == kInvalidNpc) break;
        pool.faction(id) = liq;
        pool.age(id) = 30;
        pool.inventory(id).clear();
        seed_pocket(pool, id, 6, spec, r);
        std::int32_t gear = 0;
        bool gun = false;
        for (const ItemSlot& s : pool.inventory(id).slots) {
            if (s.item == kInvalidItem || s.item == kItemRuble || !item_valid(s.item))
                continue;
            gear += item_def(s.item).value * static_cast<std::int32_t>(s.count);
            if (ranged_for_item(s.item) && !ranged_is_thrown(s.item)) gun = true;
        }
        ++tried;
        if (gear <= wealth) ++withinWealth;
        if (gun) ++armed;
        if (wealth < profileMean) ++belowMean;
    }
    CHECK(tried == 512u);
    CHECK(withinWealth == tried);
    CHECK(belowMean > tried / 4u && belowMean < tried * 3u / 4u);  // своё число, не среднее
    std::fprintf(stderr,
                 "[pop] богатство записи: среднее %.0f из %d (отрезок %d..%d), "
                 "корреляция с уровнем %.3f | ликвидатор хрущей (среднее профиля "
                 "%d ₽): посевов %u, беднее среднего %u, снаряжение не дороже "
                 "богатства %u, со стволом %u\n",
                 avg, mean, lo, hi, rho, profileMean, tried, belowMean,
                 withinWealth, armed);
}

static void test_rpg_all() {
    test_rpg_curve();
    test_rpg_derived();
    test_rpg_melee_and_psi();
    test_rpg_xp_sources();
    test_rpg_award_and_spend();
    test_rpg_random_build();
    test_rpg_born_with_the_row();
    test_rpg_one_door_of_embodiment();
    test_rpg_sheet_rides_the_row_save();
    test_rpg_kill_awards_xp();
    test_xp_one_door_of_deeds();
    test_gait_one_law_for_every_body();
    test_pace_one_door_for_every_body();
    test_rank_census_xp_plus_value();
    test_record_wealth_own_axis();
    test_rpg_combat_wire();
    test_rpg_possess_transfer();
    test_death_spills_inventory_to_corpse_and_cell();
    test_capability_seam();
}

