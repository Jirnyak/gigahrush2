#include "game/keybind.h"

#include <cstdio>
#include <cstring>

namespace giga::game {

bool KeybindTable::add(const KeyBind& b) {
    if (!b.action || !*b.action) return false;
    if (b.scancode >= kScancodeCount) return false;
    if (count_ >= kMaxBinds) return false;
    if (find(b.action)) return false;
    KeyBind row = b;
    if (!row.command) row.command = "";
    binds_[count_++] = row;
    return true;
}

const KeyBind* KeybindTable::find(const char* action) const {
    if (!action) return nullptr;
    for (std::size_t i = 0; i < count_; ++i)
        if (std::strcmp(binds_[i].action, action) == 0) return &binds_[i];
    return nullptr;
}

const KeyBind* KeybindTable::find_scancode(std::uint16_t sc) const {
    // 0 = SDL_SCANCODE_UNKNOWN (unbound): must never dispatch a command row
    if (sc == 0 || sc >= kScancodeCount) return nullptr;
    for (std::size_t i = 0; i < count_; ++i)
        if (binds_[i].scancode == sc && binds_[i].command[0]) return &binds_[i];
    return nullptr;
}

bool KeybindTable::rebind(const char* action, std::uint16_t sc) {
    if (!action || sc >= kScancodeCount) return false;
    for (std::size_t i = 0; i < count_; ++i) {
        if (std::strcmp(binds_[i].action, action) != 0) continue;
        binds_[i].scancode = sc;
        return true;
    }
    return false;
}

std::uint32_t KeybindTable::conflicts(const char* action) const {
    const KeyBind* self = find(action);
    if (!self || !self->command[0] || self->scancode == 0) return 0;
    std::uint32_t n = 0;
    for (std::size_t i = 0; i < count_; ++i) {
        const KeyBind& b = binds_[i];
        if (&b == self || !b.command[0]) continue;
        if (b.scancode == self->scancode) ++n;
    }
    return n;
}

std::size_t KeybindTable::serialize(char* out, std::size_t cap) const {
    if (!out || cap == 0) return 0;
    std::size_t at = 0;
    out[0] = '\0';
    for (std::size_t i = 0; i < count_; ++i) {
        const int n = std::snprintf(out + at, cap - at, "bind %s %u\n",
                                    binds_[i].action,
                                    static_cast<std::uint32_t>(binds_[i].scancode));
        if (n < 0 || at + static_cast<std::size_t>(n) >= cap) {
            out[at] = '\0';
            break;
        }
        at += static_cast<std::size_t>(n);
    }
    return at;
}

std::uint32_t KeybindTable::parse(const char* text) {
    if (!text) return 0;
    std::uint32_t applied = 0;
    const char* p = text;
    while (*p) {
        const char* eol = p;
        while (*eol && *eol != '\n') ++eol;

        const char* q = p;
        while (q < eol && (*q == ' ' || *q == '\t')) ++q;
        if (q < eol && *q != '#' && *q != '\r' &&
            static_cast<std::size_t>(eol - q) >= 5 &&
            std::memcmp(q, "bind", 4) == 0 && (q[4] == ' ' || q[4] == '\t')) {
            q += 4;
            while (q < eol && (*q == ' ' || *q == '\t')) ++q;
            const char* aBeg = q;
            while (q < eol && *q != ' ' && *q != '\t' && *q != '\r') ++q;
            const std::size_t aLen = static_cast<std::size_t>(q - aBeg);
            while (q < eol && (*q == ' ' || *q == '\t')) ++q;

            if (aLen > 0 && aLen < 64 && q < eol && *q >= '0' && *q <= '9') {
                std::uint32_t sc = 0;
                bool overflow = false;
                while (q < eol && *q >= '0' && *q <= '9') {
                    sc = sc * 10u + static_cast<std::uint32_t>(*q - '0');
                    if (sc >= kScancodeCount) {
                        overflow = true;
                        break;
                    }
                    ++q;
                }
                if (!overflow) {
                    while (q < eol && (*q == ' ' || *q == '\t' || *q == '\r')) ++q;
                    if (q == eol) {
                        char action[64];
                        std::memcpy(action, aBeg, aLen);
                        action[aLen] = '\0';
                        if (rebind(action, static_cast<std::uint16_t>(sc))) ++applied;
                    }
                }
            }
        }
        p = *eol ? eol + 1 : eol;
    }
    return applied;
}

bool keybind_register_defaults(KeybindTable& t) {
    bool ok = true;
    ok &= t.add({"menu", "menu", scan::kEscape, static_cast<std::uint8_t>(kBindAlways | kBindTyping)});
    ok &= t.add({"console", "console", scan::kGrave, static_cast<std::uint8_t>(kBindAlways | kBindTyping)});
    ok &= t.add({"hud", "hud", scan::kF1, kBindAlways});
    ok &= t.add({"inventory", "inventory", scan::kI,
                 static_cast<std::uint8_t>(kBindTyping)});
    ok &= t.add({"journal", "journal", scan::kJ, 0});
    ok &= t.add({"mouselook", "mouselook", scan::kTab, 0});
    ok &= t.add({"fly", "fly", 0, 0});
    ok &= t.add({"interact", "interact", scan::kF, 0});
    ok &= t.add({"relief", "relief", scan::kP, 0});
    ok &= t.add({"save", "save", scan::kF5, 0});
    ok &= t.add({"load", "load", scan::kF9, 0});
    ok &= t.add({"move_fwd", "", scan::kW, 0});
    ok &= t.add({"move_back", "", scan::kS, 0});
    ok &= t.add({"move_left", "", scan::kA, 0});
    ok &= t.add({"move_right", "", scan::kD, 0});
    ok &= t.add({"fly_ascend", "", scan::kE, 0});
    ok &= t.add({"fly_descend", "", scan::kQ, 0});

    ok &= t.add({"fly_descend_alt", "", scan::kLCtrl, 0});
    ok &= t.add({"jump", "", scan::kSpace, 0});
    ok &= t.add({"run", "", scan::kLShift, 0});
    return ok;
}

MoveBinds keybind_move_binds(const KeybindTable& t) {
    MoveBinds m;
    struct Row {
        const char* action;
        std::uint16_t MoveBinds::*slot;
    };
    static constexpr Row kRows[] = {
        {"move_fwd", &MoveBinds::fwd},       {"move_back", &MoveBinds::back},
        {"move_left", &MoveBinds::left},     {"move_right", &MoveBinds::right},
        {"fly_ascend", &MoveBinds::up},      {"fly_descend", &MoveBinds::down},
        {"fly_descend_alt", &MoveBinds::downAlt}, {"jump", &MoveBinds::jump},
        {"run", &MoveBinds::run},
    };
    for (const Row& r : kRows)
        if (const KeyBind* b = t.find(r.action)) m.*(r.slot) = b->scancode;
    return m;
}

} // namespace giga::game
