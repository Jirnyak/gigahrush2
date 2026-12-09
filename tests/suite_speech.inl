#include "game/speech.h"

#include "game/ai.h"
#include "game/condition.h"
#include "game/conversation.h"
#include "game/craft.h"
#include "game/deed.h"
#include "game/desire.h"
#include "game/embody.h"
#include "game/faction_relations.h"
#include "game/item_need.h"
#include "game/needs.h"
#include "game/rumour.h"
#include "game/samosbor.h"

namespace speech_t {

const char* const kPinned =
    "\xd0\x98\xd0\xb7\xd1\x8b\xd0\xb4\xd0\xb8, "
    "\xd0\xbd\xd0\xb5\xd0\xb2\xd0\xb5\xd1\x80\xd0\xbd\xd0\xb0\xd1\x8f "
    "\xd0\xbf\xd0\xbb\xd0\xbe\xd1\x82\xd1\x8c!";
constexpr std::size_t kPinnedBytes = 40;

const SpeechSituation kAllSituations[kSpeechSituationCount] = {
    SpeechSituation::Ambient, SpeechSituation::Hunger, SpeechSituation::Thirst,
    SpeechSituation::Sleep,   SpeechSituation::Relief, SpeechSituation::Wounded,
    SpeechSituation::Fear,    SpeechSituation::Combat, SpeechSituation::Hide,
    SpeechSituation::Fog,     SpeechSituation::After,  SpeechSituation::Social,
    SpeechSituation::Work,
};

int utf8_lead_bytes(const char* s) {
    int cyr = 0;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
    while (*p != 0) {
        const unsigned char b = *p;
        int extra = 0;
        if (b < 0x80u) {
            extra = 0;
        } else if ((b & 0xE0u) == 0xC0u) {
            extra = 1;
            if (b == 0xD0u || b == 0xD1u) ++cyr;
        } else if ((b & 0xF0u) == 0xE0u) {
            extra = 2;
        } else if ((b & 0xF8u) == 0xF0u) {
            extra = 3;
        } else {
            return -1;  // continuation byte or 0xF8+ where a lead byte belongs
        }
        ++p;
        for (int i = 0; i < extra; ++i) {
            if ((*p & 0xC0u) != 0x80u) return -1;  // truncated sequence
            ++p;
        }
    }
    return cyr;
}

void test_bytes() {
    int malformed = 0;
    int withDigit = 0;
    int tooLong = 0;
    int empty = 0;
    int control = 0;
    int pinnedHits = 0;

    for (std::size_t i = 0; i < kSpeechLineCount; ++i) {
        const char* s = kSpeechText[i];
        if (s == nullptr) {
            ++empty;
            continue;
        }
        const std::size_t n = std::strlen(s);
        if (n == 0) ++empty;
        if (n > 140) ++tooLong;

        if (utf8_lead_bytes(s) < 0) ++malformed;

        for (std::size_t k = 0; k < n; ++k) {
            const unsigned char c = static_cast<unsigned char>(s[k]);
            if (c >= '0' && c <= '9') ++withDigit;
            if (c < 0x20u) ++control;  // no stray newline / tab from the CSV
        }

        if (n == kPinnedBytes && std::memcmp(s, kPinned, kPinnedBytes) == 0)
            ++pinnedHits;
    }

    CHECK(malformed == 0);   // every multi-byte sequence is complete
    CHECK(empty == 0);
    CHECK(tooLong == 0);
    CHECK(control == 0);
    CHECK(withDigit == 0);   // the rumour/speech firewall
    CHECK(pinnedHits == 1);  // one exact byte match, no duplicate

    bool reachable = false;
    for (std::uint32_t seed = 0; seed < 512u && !reachable; ++seed) {
        const std::uint16_t idx = speech_line_index(
            7u, SpeechSituation::Combat,
            static_cast<std::uint16_t>(Faction::Cultists), seed);
        if (idx < kSpeechLineCount && std::strlen(kSpeechText[idx]) == kPinnedBytes &&
            std::memcmp(kSpeechText[idx], kPinned, kPinnedBytes) == 0)
            reachable = true;
    }
    CHECK(reachable);
}

void test_coverage() {
    int cells = 0;
    int thin = 0;
    int mute = 0;

    for (std::size_t si = 0; si < kSpeechSituationCount; ++si) {
        // The wildcard register is what makes coverage a property of the data: a
        // faction with no authored line for a situation falls back to it.
        CHECK(speech_bucket(kAllSituations[si], kSpeechAnySlot).count > 0);

        for (std::uint16_t f = 0; f < static_cast<std::uint16_t>(kFactionCount); ++f) {
            ++cells;
            const std::uint16_t n = speech_line_count(kAllSituations[si], f);
            // Two is the floor, not one: below two `speech_say` cannot honour
            // "never the same line twice in a row".
            if (n < 2) ++thin;

            SpeechMemory mem;
            const char* line = speech_say(mem, 11u, kAllSituations[si], f, 0xC0FFEEu);
            if (line == nullptr || line[0] == 0) ++mute;
        }
    }
    CHECK(cells == static_cast<int>(kSpeechSituationCount * kFactionCount));
    CHECK(cells == 78); // 13 ситуаций × 6 фракций (пять обществ и «Свои», Ш3)
    CHECK(thin == 0);
    CHECK(mute == 0);

    // An out-of-range index answers a real line rather than nullptr — a generic line
    // beats a mute body, and both beat a crash in the HUD's format string.
    CHECK(speech_text(0xFFFFu) != nullptr);
    CHECK(speech_text(0xFFFFu)[0] != 0);
    CHECK(speech_text(static_cast<std::uint16_t>(kSpeechLineCount))[0] != 0);
    // «Свои» (5, Ш3) и номера за перечнем говорят ОБЩИМ регистром — ровно
    // джокером, без маски `& 3`, сложившей бы Диких в Жильцов.
    CHECK(speech_line_count(SpeechSituation::Ambient, 5u) ==
          speech_line_count(SpeechSituation::Ambient, 0xFFu));
    CHECK(speech_line_count(SpeechSituation::Ambient, 5u) <
          speech_line_count(SpeechSituation::Ambient, 0u));
    CHECK(speech_line_count(SpeechSituation::Ambient, 4u) !=
          speech_line_count(SpeechSituation::Ambient, 0u));
}

void test_determinism() {
    int mismatches = 0;
    int outOfRange = 0;

    for (std::uint32_t id = 0; id < 64u; ++id) {
        for (std::size_t si = 0; si < kSpeechSituationCount; ++si) {
            for (std::uint16_t f = 0; f < static_cast<std::uint16_t>(kFactionCount);
                 ++f) {
                const std::uint32_t seed = 0x5EEDu ^ (id * 131u);
                const std::uint16_t a =
                    speech_line_index(id, kAllSituations[si], f, seed);
                const std::uint16_t b =
                    speech_line_index(id, kAllSituations[si], f, seed);
                if (a != b) ++mismatches;
                if (a >= kSpeechLineCount) ++outOfRange;

                // A fresh memory must reproduce the pure pick exactly: nothing about
                // the anti-repeat may perturb a first utterance.
                SpeechMemory m1, m2;
                std::uint16_t i1 = 0xFFFFu, i2 = 0xFFFFu;
                const char* s1 =
                    speech_say(m1, id, kAllSituations[si], f, seed, &i1);
                const char* s2 =
                    speech_say(m2, id, kAllSituations[si], f, seed, &i2);
                if (i1 != a || i2 != a || s1 != s2) ++mismatches;
            }
        }
    }
    CHECK(mismatches == 0);
    CHECK(outOfRange == 0);
}

void test_seed_varies() {
    int weakCells = 0;
    int cellsWithNoAlternative = 0;

    for (std::size_t si = 0; si < kSpeechSituationCount; ++si) {
        for (std::uint16_t f = 0; f < static_cast<std::uint16_t>(kFactionCount); ++f) {
            int changed = 0;
            for (std::uint32_t id = 0; id < 128u; ++id) {
                const std::uint16_t a =
                    speech_line_index(id, kAllSituations[si], f, 1u);
                const std::uint16_t b =
                    speech_line_index(id, kAllSituations[si], f, 2u);
                if (a != b) ++changed;
            }
            if (changed < 64) ++weakCells;

            const std::uint16_t base =
                speech_line_index(3u, kAllSituations[si], f, 0u);
            bool found = false;
            for (std::uint32_t seed = 1u; seed < 64u && !found; ++seed)
                if (speech_line_index(3u, kAllSituations[si], f, seed) != base)
                    found = true;
            if (!found) ++cellsWithNoAlternative;
        }
    }
    CHECK(weakCells == 0);
    CHECK(cellsWithNoAlternative == 0);
}

void test_no_repeat() {
    int repeats = 0;
    int nullLines = 0;

    for (std::size_t si = 0; si < kSpeechSituationCount; ++si) {
        for (std::uint16_t f = 0; f < static_cast<std::uint16_t>(kFactionCount); ++f) {
            for (std::uint32_t id = 0; id < 32u; ++id) {
                SpeechMemory mem;
                std::uint16_t prev = 0xFFFFu;
                // Same seed every call, which is the adversarial case: without the
                // anti-repeat this loop would return one identical line eight times.
                for (int turn = 0; turn < 8; ++turn) {
                    std::uint16_t idx = 0xFFFFu;
                    const char* s =
                        speech_say(mem, id, kAllSituations[si], f, 0xABCDu, &idx);
                    if (s == nullptr || s[0] == 0) ++nullLines;
                    if (turn > 0 && idx == prev) ++repeats;
                    prev = idx;
                }
            }
        }
    }
    CHECK(repeats == 0);
    CHECK(nullLines == 0);

    SpeechMemory shared;
    std::uint16_t iA = 0xFFFFu, iB = 0xFFFFu;
    speech_say(shared, 5u, SpeechSituation::Ambient, 0u, 77u, &iA);
    speech_say(shared, 5u + kSpeechMemorySlots, SpeechSituation::Ambient, 0u, 77u,
               &iB);
    CHECK(iB == speech_line_index(5u + kSpeechMemorySlots, SpeechSituation::Ambient,
                                  0u, 77u));
    // ...and the eviction is real: speaker 5 has lost its history, which is the
    // documented degradation of a direct-mapped cache, not a bug.
    CHECK(shared.owner[5] == 5u + kSpeechMemorySlots + 1u);
}

void test_situation_ladder() {
    {
        SpeechContext c;
        CHECK(speech_situation(c) == SpeechSituation::Ambient);
        CHECK(c.needs.seeded == 0);
    }

    // The siren outranks everyone, including a body that is starving, fighting and
    // nearly dead. Nobody gossips through a siren.
    {
        SpeechContext c;
        c.intent = IntentCombat;
        c.hp = 1;
        c.maxHp = 100;
        c.needs.seeded = 1;
        c.needs.food = 0.0f;
        c.samosborPhase = static_cast<std::uint8_t>(SamosborPhase::Warning);
        CHECK(speech_situation(c) == SpeechSituation::Hide);
        c.samosborPhase = static_cast<std::uint8_t>(SamosborPhase::Active);
        CHECK(speech_situation(c) == SpeechSituation::Fog);
    }

    // Events in progress, then states.
    {
        SpeechContext c;
        c.hp = 1;
        c.maxHp = 100;  // wounded by any measure...
        c.intent = IntentCombat;
        CHECK(speech_situation(c) == SpeechSituation::Combat);  // ...but fighting wins
        c.intent = IntentFactionAssault;
        CHECK(speech_situation(c) == SpeechSituation::Combat);
        c.intent = IntentFlee;
        CHECK(speech_situation(c) == SpeechSituation::Fear);
        c.intent = IntentSafety;
        CHECK(speech_situation(c) == SpeechSituation::Fear);
        c.intent = kIntentNone;
        CHECK(speech_situation(c) == SpeechSituation::Wounded);  // now the state shows
    }

    // The wounded threshold is a fraction, not an absolute: exactly half is wounded,
    // one point above it is not.
    {
        SpeechContext c;
        c.maxHp = 100;
        c.hp = 50;
        CHECK(speech_situation(c) == SpeechSituation::Wounded);
        c.hp = 51;
        CHECK(speech_situation(c) == SpeechSituation::Ambient);
        c.maxHp = 40;  // a child-sized pool scales with it
        c.hp = 20;
        CHECK(speech_situation(c) == SpeechSituation::Wounded);
        c.hp = 21;
        CHECK(speech_situation(c) == SpeechSituation::Ambient);
        c.maxHp = 0;  // no pool at all must not divide-by-zero into Wounded
        c.hp = 0;
        CHECK(speech_situation(c) == SpeechSituation::Ambient);
    }

    // Aftermath sits below being hurt and above the needs.
    {
        SpeechContext c;
        c.samosborPhase = static_cast<std::uint8_t>(SamosborPhase::Aftermath);
        CHECK(speech_situation(c) == SpeechSituation::After);
        c.hp = 1;
        c.maxHp = 100;
        CHECK(speech_situation(c) == SpeechSituation::Wounded);
    }

    // The committed intent owns the needs mapping — speech reads the DECISION rather
    // than re-deriving it, so there is only one owner of "this body is hungry".
    {
        SpeechContext c;
        c.intent = IntentEat;
        CHECK(speech_situation(c) == SpeechSituation::Hunger);
        c.intent = IntentDrink;
        CHECK(speech_situation(c) == SpeechSituation::Thirst);
        c.intent = IntentSleep;
        CHECK(speech_situation(c) == SpeechSituation::Sleep);
        c.intent = IntentToilet;
        CHECK(speech_situation(c) == SpeechSituation::Relief);
        c.intent = IntentHeal;
        CHECK(speech_situation(c) == SpeechSituation::Wounded);
        c.intent = IntentSocial;
        CHECK(speech_situation(c) == SpeechSituation::Social);
        c.intent = IntentWork;
        CHECK(speech_situation(c) == SpeechSituation::Work);
        c.intent = IntentPatrol;
        CHECK(speech_situation(c) == SpeechSituation::Work);
        c.intent = IntentWander;
        CHECK(speech_situation(c) == SpeechSituation::Ambient);
    }

    {
        SpeechContext c;
        c.needs.seeded = 1;
        c.needs.food = kNeedMax;
        c.needs.water = kNeedMax;
        c.needs.sleep = kNeedMax;
        CHECK(speech_situation(c) == SpeechSituation::Ambient);  // nothing wrong yet

        c.needs.food = kFoodWarnAt - 0.01f;
        CHECK(speech_situation(c) == SpeechSituation::Hunger);
        c.needs.food = kFoodWarnAt;  // exactly at the edge is NOT yet in the band
        CHECK(speech_situation(c) == SpeechSituation::Ambient);

        c.needs.water = 0.0f;  // empty beats merely-low
        c.needs.food = kFoodWarnAt * 0.9f;
        CHECK(speech_situation(c) == SpeechSituation::Thirst);

        c.needs.water = kNeedMax;
        c.needs.food = kNeedMax;
        c.needs.sleep = 0.0f;
        CHECK(speech_situation(c) == SpeechSituation::Sleep);

        c.needs.sleep = kNeedMax;
        c.needs.pee = kNeedMax;
        CHECK(speech_situation(c) == SpeechSituation::Relief);
        c.needs.pee = 0.0f;
        c.needs.poo = kNeedMax;
        CHECK(speech_situation(c) == SpeechSituation::Relief);
        c.needs.poo = kPooWarnAt;  // at the edge, not past it
        CHECK(speech_situation(c) == SpeechSituation::Ambient);

        c.needs.food = 0.0f;
        c.needs.water = 0.0f;
        CHECK(speech_situation(c) == SpeechSituation::Hunger);

        // And the whole branch stays gated: clear `seeded` and the same starving row
        // answers Ambient again.
        c.needs.seeded = 0;
        CHECK(speech_situation(c) == SpeechSituation::Ambient);
    }
}

void test_faction_routing() {
    int leaks = 0;
    int neverSpecific = 0;

    for (std::size_t si = 0; si < kSpeechSituationCount; ++si) {
        const SpeechSituation s = kAllSituations[si];
        const SpeechBucket& any = speech_bucket(s, kSpeechAnySlot);

        for (std::uint8_t f = 0; f < static_cast<std::uint8_t>(kFactionCount); ++f) {
            const SpeechBucket& mine = speech_bucket(s, f);
            bool sawSpecific = false;

            for (std::uint32_t id = 0; id < 256u; ++id) {
                const std::uint16_t idx = speech_line_index(id, s, f, 0x1234u);
                const bool inMine =
                    mine.count != 0 && idx >= mine.first && idx < mine.first + mine.count;
                const bool inAny =
                    any.count != 0 && idx >= any.first && idx < any.first + any.count;
                if (!inMine && !inAny) ++leaks;
                if (inMine) sawSpecific = true;
            }
            // A faction WITH authored lines must actually reach them; one with none
            // legitimately never does.
            if (mine.count != 0 && !sawSpecific) ++neverSpecific;
        }
    }
    CHECK(leaks == 0);
    CHECK(neverSpecific == 0);

    std::vector<int> hits(kSpeechLineCount, 0);
    for (std::size_t si = 0; si < kSpeechSituationCount; ++si) {
        for (std::uint8_t slot = 0;
             slot < static_cast<std::uint8_t>(kSpeechFactionSlots); ++slot) {
            const SpeechBucket& b = speech_bucket(kAllSituations[si], slot);
            for (std::uint16_t k = 0; k < b.count; ++k) {
                const std::size_t idx = static_cast<std::size_t>(b.first) + k;
                if (idx < kSpeechLineCount) ++hits[idx];
            }
        }
    }
    int notExactlyOnce = 0;
    for (std::size_t i = 0; i < kSpeechLineCount; ++i)
        if (hits[i] != 1) ++notExactlyOnce;
    CHECK(notExactlyOnce == 0);
}

void test_pool_entry() {
    NpcPool pool;
    pool.init();
    const NpcId a = pool.spawn();
    const NpcId b = pool.spawn();
    pool.faction(a) = static_cast<std::uint16_t>(Faction::Liquidators);
    pool.faction(b) = static_cast<std::uint16_t>(Faction::Wild);
    pool.hp(a) = 100;
    pool.max_hp(a) = 100;
    pool.hp(b) = 10;
    pool.max_hp(b) = 100;

    SpeechMemory mem;
    SpeechContext ca;
    ca.hp = pool.hp(a);
    ca.maxHp = pool.max_hp(a);
    ca.intent = IntentWork;

    SpeechSituation sa = SpeechSituation::Count;
    const char* la = speech_say(mem, pool, a, ca, 0x77u, &sa);
    CHECK(sa == SpeechSituation::Work);
    CHECK(la != nullptr && la[0] != 0);
    // It must agree with the explicit form fed the same faction — i.e. the overload
    // really does read the pool rather than defaulting to Citizens.
    SpeechMemory ref;
    CHECK(std::strcmp(la, speech_say(ref, a, SpeechSituation::Work,
                                     static_cast<std::uint16_t>(Faction::Liquidators),
                                     0x77u)) == 0);

    SpeechContext cb;
    cb.hp = pool.hp(b);
    cb.maxHp = pool.max_hp(b);
    SpeechSituation sb = SpeechSituation::Count;
    const char* lb = speech_say(mem, pool, b, cb, 0x77u, &sb);
    CHECK(sb == SpeechSituation::Wounded);
    CHECK(lb != nullptr && lb[0] != 0);

    Registry reg;
    Entity ea = reg.create();
    reg.emplace<NpcRef>(ea, NpcRef{a});
    AiBrain brain;
    brain.currentIntent = IntentSocial;
    reg.emplace<AiBrain>(ea, brain);

    {
        const SpeechContext c = speech_context(reg, pool, a, 0u);
        CHECK(c.intent == IntentSocial);           // read off the embodied entity
        CHECK(c.hp == 100 && c.maxHp == 100);      // read off the pool columns
        CHECK(c.samosborPhase == 0);
        CHECK(speech_situation(c) == SpeechSituation::Social);
    }
    {
        // The phase argument is what makes the samosbor kinds reachable at all.
        const SpeechContext c = speech_context(
            reg, pool, a, static_cast<std::uint8_t>(SamosborPhase::Warning));
        CHECK(speech_situation(c) == SpeechSituation::Hide);
    }
    {
        // A record with no embodied entity (brain dormant, or not yet embodied) gets
        // kIntentNone and falls through to the pool state — here, low HP.
        const SpeechContext c = speech_context(reg, pool, b, 0u);
        CHECK(c.intent == kIntentNone);
        CHECK(c.hp == 10 && c.maxHp == 100);
        CHECK(speech_situation(c) == SpeechSituation::Wounded);
    }
    {
        // The pool's survival clock travels into the context, `seeded` included — so a
        // freshly spawned record does NOT read as starving.
        pool.needs(a) = needs_roll(1234u);
        const SpeechContext c = speech_context(reg, pool, a, 0u);
        CHECK(c.needs.seeded == pool.needs(a).seeded);
        CHECK(c.needs.food == pool.needs(a).food);
    }

    // Situation names are ASCII and total, including the out-of-range guard.
    int named = 0;
    for (std::size_t si = 0; si < kSpeechSituationCount; ++si) {
        const char* n = speech_situation_name(kAllSituations[si]);
        if (n != nullptr && n[0] != 0 && utf8_lead_bytes(n) == 0) ++named;
    }
    CHECK(named == static_cast<int>(kSpeechSituationCount));
    CHECK(std::strcmp(speech_situation_name(SpeechSituation::Count), "?") == 0);

    static_assert(kSpeechCooldownTicks == 3u * static_cast<std::uint32_t>(kSimHz),
                  "the speech cooldown must stay derived from kSimHz");
    static_assert(kSpeechCooldownTicks != kOverhearCooldownTicks,
                  "speech and rumour must not turn over on the same clock");
}

void test_conv_object_k3() {
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();
    Desires desires;

    const NpcId actorId = pool.spawn();
    const Entity actor = reg.create();
    reg.emplace<Transform>(actor, Transform{vec3{10.0f, 10.0f, 2.0f}, 0});
    reg.emplace<NpcRef>(actor, NpcRef{actorId, pool.generation(actorId)});

    CondView view;
    view.body.reg = &reg;
    view.body.pool = &pool;

    CHECK(conv_interact_shell(InteractId::Crate) == ConvShell::Crate);
    CHECK(conv_interact_shell(InteractId::Safe) == ConvShell::Crate);
    CHECK(conv_interact_shell(InteractId::LiftPanel) == ConvShell::Elevator);
    CHECK(conv_interact_shell(InteractId::CashDesk) == ConvShell::Teller);
    CHECK(conv_interact_shell(InteractId::Terminal) == ConvShell::Craft);
    CHECK(conv_interact_shell(InteractId::Workbench) == ConvShell::Craft);
    CHECK(conv_interact_shell(kNoInteract) == ConvShell::None);

    char line[256] = "";
    ConvContext cc;
    cc.cond = &view;
    cc.reg = &reg;
    cc.pool = &pool;
    cc.player = actor;
    cc.npc = kInvalidNpc;
    cc.desires = &desires;
    cc.bus = &bus;
    cc.tick = 100u;
    cc.line = line;
    cc.lineCap = sizeof line;

    ConvState st;
    CHECK(!conv_enter_object(cc, ObjectRef{}, kNoInteract, 0, st));
    CHECK(!reg.all_of<CameraTag>(actor));
    CHECK(conv_enter_object(cc, ObjectRef{}, InteractId::Crate, 0, st));
    CHECK(st.node == 0 && st.interact == InteractId::Crate);

    ConvOption opts[kConvMaxOptions];
    const std::size_t nOpts = conv_options(cc, st, opts, kConvMaxOptions);
    CHECK(nOpts > 0u);
    std::size_t barterIdx = nOpts;
    for (std::size_t i = 0; i < nOpts; ++i) {
        if (opts[i].door == ConvDoor::Barter) {
            barterIdx = i;
            break;
        }
    }
    CHECK(barterIdx < nOpts);
    const ConvStep crateStep = conv_choose(cc, st, barterIdx);
    CHECK(crateStep.chosen && crateStep.shell == ConvShell::Crate);

    CHECK(conv_enter_object(cc, ObjectRef{}, InteractId::LiftPanel, 0, st));
    CHECK(conv_choose(cc, st, barterIdx).shell == ConvShell::Elevator);
    CHECK(conv_enter_object(cc, ObjectRef{}, InteractId::CashDesk, 0, st));
    CHECK(conv_choose(cc, st, barterIdx).shell == ConvShell::Teller);
    CHECK(conv_enter_object(cc, ObjectRef{}, InteractId::Terminal, 0, st));
    CHECK(conv_choose(cc, st, barterIdx).shell == ConvShell::Craft);

    const Entity safeEnt = reg.create();
    const ItemId keyId = item_of_row(1u);
    reg.emplace<NeedItem>(safeEnt, NeedItem{keyId});
    cc.npcBody = safeEnt;
    CHECK(!conv_enter_object(cc, ObjectRef{}, InteractId::Safe, 0, st));
    pool.inventory(actorId).slots[0] = ItemSlot{keyId, 1u};
    CHECK(conv_enter_object(cc, ObjectRef{}, InteractId::Safe, 0, st));
    CHECK(st.interact == InteractId::Safe);

    cc.npcBody = entt::null;
    const ObjectRef itemRef{ObjectKind::Item, 0, 0, item_bits(keyId)};
    CHECK(conv_enter_object(cc, itemRef, kNoInteract, 0, st));
    CHECK(st.item == keyId);
}

void test_conv_doors_k4_k5() {
    Registry reg;
    NpcPool pool;
    pool.init();
    EventBus bus;
    bus.init();
    CraftingState craft;
    craft_init(craft);
    FactionRelations rel = kBaseFactionMatrix;

    const NpcId actorId = pool.spawn();
    const NpcId partnerId = pool.spawn();
    const NpcId thirdId = pool.spawn();
    pool.faction(actorId) = static_cast<std::uint16_t>(Faction::Citizens);
    pool.faction(partnerId) = static_cast<std::uint16_t>(Faction::Liquidators);
    pool.faction(thirdId) = static_cast<std::uint16_t>(Faction::Scientists);

    const Entity actor = reg.create();
    reg.emplace<Transform>(actor, Transform{vec3{10.0f, 12.0f, 4.0f}, 0});
    reg.emplace<NpcRef>(actor, NpcRef{actorId, pool.generation(actorId)});
    const Entity partner = reg.create();
    reg.emplace<Transform>(partner, Transform{vec3{11.0f, 12.0f, 4.0f}, 0});
    reg.emplace<NpcRef>(partner, NpcRef{partnerId, pool.generation(partnerId)});

    ConvContext cc;
    cc.reg = &reg;
    cc.pool = &pool;
    cc.player = actor;
    cc.npcBody = partner;
    cc.npc = partnerId;
    cc.bus = &bus;
    cc.tick = 500u;
    cc.craft = &craft;
    cc.relations = &rel;
    ConvState st;

    CHECK(!conv_door_deed(cc, static_cast<VerbId>(kVerbCount)).published);
    CHECK(bus.size() == 0u);

    const ConvDeedOutcome d1 = conv_door_deed(cc, kVerbStrike);
    CHECK(d1.published && d1.verb == kVerbStrike && d1.victim == pool.handle(partnerId));
    CHECK(bus.size() == 1u && bus.events()[0].type == EventType::Deed);
    CHECK(deed_verb(bus.events()[0].c) == kVerbStrike &&
          bus.events()[0].b == pool.handle(partnerId));

    const ConvDeedOutcome d2 = conv_door_deed(cc, kVerbRob, pool.handle(thirdId), 7u);
    CHECK(d2.published && d2.victim == pool.handle(thirdId) && d2.xp == 7u);
    CHECK(bus.size() == 2u && deed_verb(bus.events()[1].c) == kVerbRob &&
          bus.events()[1].b == pool.handle(thirdId));

    ItemId unknownRecipe = kInvalidItem;
    for (const ItemId id : item_rows()) {
        if ((craft_recipe(id).flags & kCraftDiscoverable) != 0 && !craft_known(craft, id)) {
            unknownRecipe = id;
            break;
        }
    }
    CHECK(unknownRecipe != kInvalidItem);
    const ConvTeachOutcome t1 = conv_door_teach_recipe(cc, st, unknownRecipe);
    CHECK(t1.said == TeachRecipeSaid::Learned && t1.learnedCount == 1u &&
          craft_known(craft, unknownRecipe));
    CHECK(st.item == unknownRecipe && st.n == 1u);
    const ConvTeachOutcome t2 = conv_door_teach_recipe(cc, st, unknownRecipe);
    CHECK(t2.said == TeachRecipeSaid::AlreadyKnown && t2.learnedCount == 0u);

    CHECK(kCraftSourceCount > 1u);
    const std::uint32_t beforeCount = craft_known_count(craft);
    const ConvTeachOutcome ts1 = conv_door_teach_source(cc, st, 1u);
    CHECK(ts1.said == TeachRecipeSaid::Learned && ts1.learnedCount > 0u);
    CHECK(craft_known_count(craft) == beforeCount + ts1.learnedCount);
    const ConvTeachOutcome ts2 = conv_door_teach_source(cc, st, 1u);
    CHECK(ts2.said == TeachRecipeSaid::AlreadyKnown && ts2.learnedCount == 0u);

    cc.craft = nullptr;
    CHECK(conv_door_teach_recipe(cc, st, unknownRecipe).said == TeachRecipeSaid::NoCraft);

    const std::int8_t baseRel =
        rel.at(static_cast<std::uint8_t>(Faction::Citizens),
               static_cast<std::uint8_t>(Faction::Liquidators));
    const ConvRelationOutcome r1 = conv_door_relation(cc, -15);
    CHECK(r1.changed && r1.before == baseRel && r1.after == baseRel - 15);
    CHECK(rel.at(r1.rowA, r1.rowB) == r1.after && rel.at(r1.rowB, r1.rowA) == r1.after);
    const ConvRelationOutcome r2 = conv_door_relation(cc, 20);
    CHECK(r2.changed && r2.before == r1.after && r2.after == r1.after + 20);

    pool.faction(partnerId) = static_cast<std::uint16_t>(Faction::Citizens);
    const ConvRelationOutcome rSelf = conv_door_relation(cc, -30);
    CHECK(!rSelf.changed && rSelf.before == rSelf.after);
}

} // namespace speech_t

void test_speech_all() {
    speech_t::test_bytes();
    speech_t::test_coverage();
    speech_t::test_determinism();
    speech_t::test_seed_varies();
    speech_t::test_no_repeat();
    speech_t::test_situation_ladder();
    speech_t::test_faction_routing();
    speech_t::test_pool_entry();
    speech_t::test_conv_object_k3();
    speech_t::test_conv_doors_k4_k5();
}
