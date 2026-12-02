#include "game/verb_table.h"

static void test_verbs_canon_shape() {
    CHECK(kVerbCount > 0);
    // The two ends of the patience scale the canon names as LAW, not tuning.
    CHECK(kVerbPatienceE3[kVerbShelter] == 0);
    CHECK(kVerbPatienceE3[kVerbWander] == 1000);
    bool sawZero = false, sawTop = false;
    for (std::size_t v = 0; v < kVerbCount; ++v) {
        CHECK(kVerbPatienceE3[v] <= 1000);
        CHECK(kVerbIds[v] != nullptr && kVerbIds[v][0] != '\0');
        CHECK(kVerbNames[v] != nullptr && kVerbNames[v][0] != '\0');
        sawZero = sawZero || kVerbPatienceE3[v] == 0;
        sawTop = sawTop || kVerbPatienceE3[v] >= 900;
    }
    // The distribution has both a "drop everything" end and a "whenever" end —
    // the reference's shape test (room-balance) reduced to its invariant core.
    CHECK(sawZero);
    CHECK(sawTop);
}

static void test_verbs_tokens_unique() {
    for (std::size_t a = 0; a < kVerbCount; ++a)
        for (std::size_t b = a + 1; b < kVerbCount; ++b)
            CHECK(std::string_view(kVerbIds[a]) != std::string_view(kVerbIds[b]));
}

static void test_verbs_all() {
    test_verbs_canon_shape();
    test_verbs_tokens_unique();
}
