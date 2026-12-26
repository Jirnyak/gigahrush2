#include "game/debt.h"

#include <algorithm>

#include "game/body_kind.h"
#include "game/verb_table.h"

namespace giga::game {

namespace {

std::uint32_t body_no(Entity e) { return static_cast<std::uint32_t>(entt::to_integral(e)); }

bool living(const Registry& reg, Entity e) {
    return e != entt::null && reg.valid(e) && reg.all_of<BodyKind>(e);
}

// на деяние ложится не больше шестнадцати новых счетов: делят самые близкие убитому
constexpr int kHeirs = 16;

struct Heir {
    std::uint32_t who;
    int near;
};

bool closer(const Heir& a, const Heir& b) {
    return a.near != b.near ? a.near > b.near : a.who < b.who;
}

void owe_heirs(const Registry& reg, const NpcPool& pool, PairBook& book, const PerceiveWorld& world,
               Entity dead, Entity doer, std::uint32_t rest, std::uint64_t tick) {
    Heir heir[kHeirs];
    int n = 0;
    pairs_each(book, body_no(dead), [&](const PairView& v) {
        const Heir h{v.other, v.theirs};
        if (h.near <= 0 || h.who == body_no(doer) || !living(reg, static_cast<Entity>(h.who)))
            return;
        if (n == kHeirs && !closer(h, heir[n - 1])) return;
        int at = n == kHeirs ? n - 1 : n++;
        for (; at > 0 && closer(h, heir[at - 1]); --at) heir[at] = heir[at - 1];
        heir[at] = h;
    });
    std::uint64_t whole = 0;
    int saw = 0;
    for (int i = 0; i < n; ++i)
        if (body_seen(reg, pool, world, static_cast<Entity>(heir[i].who), doer, tick)) {
            heir[saw++] = heir[i];
            whole += static_cast<std::uint64_t>(heir[i].near);
        }
    if (whole == 0u) return;
    std::uint32_t given = 0;
    std::uint32_t share[kHeirs];
    for (int i = 0; i < saw; ++i) {
        share[i] = static_cast<std::uint32_t>(std::uint64_t{rest} *
                                              static_cast<std::uint64_t>(heir[i].near) / whole);
        given += share[i];
    }
    // целые доли недобирают остаток: лишние единицы идут ближайшим по порядку
    for (int i = 0; given < rest; i = (i + 1) % saw, ++given) ++share[i];
    for (int i = 0; i < saw; ++i) (void)pairs_owe(book, heir[i].who, body_no(doer), share[i], tick);
}

}

void debt_step(const Registry& reg, const NpcPool& pool, const EventBus& bus, PairBook& book,
               const PerceiveWorld& world, std::uint64_t tick) {
    for (std::uint32_t s = bus.deeds_begin(); s != bus.deeds_end(); ++s) {
        const Fact& f = bus.deed(s);
        const VerbId verb = f.what.verb;
        if (verb >= kVerbCount || f.outcome != DeedRefusal::None) continue;
        const Entity over = bus.deed_over(s);
        if (verb == kVerbKill) {
            // счёт убитого уходит с ним: удары того же тика уже осуждены, его пары больше не нужны
            if (over != entt::null) pairs_forget(book, body_no(over));
            continue;
        }
        if (!kVerbHarm[verb] || f.value == 0u) continue;
        const Entity doer = bus.deed_actor(s);
        if (!living(reg, doer) || over == entt::null || over == doer || !reg.valid(over)) continue;
        if (living(reg, over)) {
            // не увидел деятеля — нет долга: касание и слух говорят «что и откуда», но не «кто»
            if (body_seen(reg, pool, world, over, doer, tick))
                (void)pairs_owe(book, body_no(over), body_no(doer), f.value, tick);
            continue;
        }
        const std::int32_t owes = -pairs_view(book, body_no(over), body_no(doer)).owed;
        const std::uint32_t met =
            owes > 0 ? std::min(f.value, static_cast<std::uint32_t>(owes)) : 0u;
        if (met != 0u)
            pairs_put(book, body_no(over),
                      PairView{body_no(doer), static_cast<std::int32_t>(met)});
        if (f.value > met) owe_heirs(reg, pool, book, world, over, doer, f.value - met, tick);
    }
}

}
