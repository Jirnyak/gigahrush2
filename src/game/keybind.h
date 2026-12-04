#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

// The subset of USB HID usage codes the default binds need. Values per the HID
// Usage Tables spec (and therefore per SDL_scancode.h, verbatim).
namespace scan {
inline constexpr std::uint16_t kA = 4, kB = 5, kC = 6, kD = 7, kE = 8, kF = 9,
    kG = 10, kH = 11, kI = 12, kJ = 13, kL = 15, kP = 19, kQ = 20, kR = 21, kS = 22,
    kT = 23, kV = 25,
    kW = 26, kX = 27, kZ = 29, kEscape = 41, kTab = 43, kSpace = 44, kLeftBracket = 47,
    kRightBracket = 48, kGrave = 53, kF1 = 58, kF5 = 62, kF9 = 66,
    // Digit row (SDL_SCANCODE_1/2/3). ATTR1 spends unspent points on STR/AGI/INT.
    k1 = 30, k2 = 31, k3 = 32,
    kLCtrl = 224, kLShift = 225;
} // namespace scan

// SDL_SCANCODE_COUNT: ребинд дальше отвергается, битый файл не выйдет за массив клавиш
inline constexpr std::uint16_t kScancodeCount = 512;

// Row flags. Default (0) rows fire only during live play — not while the pause
// menu is up and not while a text field owns the keyboard.
inline constexpr std::uint8_t kBindAlways = 1u << 0; // fires while paused too
inline constexpr std::uint8_t kBindTyping = 1u << 1; // fires while typing too

struct KeyBind {
    const char* action = "";  // stable id: the file key and the menu label
    const char* command = ""; // console line run on press; "" = a HELD axis key
                              // (polled by the input bridge, never dispatched)
    std::uint16_t scancode = 0;
    std::uint8_t flags = 0;
};

class KeybindTable {
public:
    static constexpr std::size_t kMaxBinds = 64;

    // Register a row. Refused (false) on a duplicate action, an empty action,
    // or a full table — first registration wins, same rule as Console::add.
    bool add(const KeyBind& b);

    const KeyBind* find(const char* action) const;

    const KeyBind* find_scancode(std::uint16_t sc) const;

    // Point an existing action at a new key. Unknown action is refused.
    bool rebind(const char* action, std::uint16_t sc);

    // How many OTHER command rows share this row's scancode — a real dispatch
    // ambiguity (only the first fires), surfaced by the menu as a conflict.
    std::uint32_t conflicts(const char* action) const;

    std::size_t count() const { return count_; }
    const KeyBind& at(std::size_t i) const { return binds_[i]; }
    void clear() { count_ = 0; }

    // One "bind <action> <scancode>" line per row. Returns chars written
    // (NUL-terminated, truncated at cap).
    std::size_t serialize(char* out, std::size_t cap) const;

    std::uint32_t parse(const char* text);

private:
    KeyBind binds_[kMaxBinds] = {};
    std::size_t count_ = 0;
};

struct MoveBinds {
    std::uint16_t fwd = scan::kW;
    std::uint16_t back = scan::kS;
    std::uint16_t left = scan::kA;
    std::uint16_t right = scan::kD;
    std::uint16_t up = scan::kE;        // fly ascend (jump key ascends too)
    std::uint16_t down = scan::kQ;      // fly descend
    std::uint16_t downAlt = scan::kLCtrl;
    std::uint16_t jump = scan::kSpace;
    std::uint16_t run = scan::kLShift;  // бег — держать (закон походки)
};

bool keybind_register_defaults(KeybindTable& t);

// The axis rows as a MoveBinds, falling back to the defaults above for any row
// a (stale) table is missing.
MoveBinds keybind_move_binds(const KeybindTable& t);

} // namespace giga::game
