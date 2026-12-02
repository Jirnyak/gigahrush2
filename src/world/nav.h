#pragma once

#include <cstdint>

namespace giga {
namespace nav {

inline constexpr int kNavDir[6][3] = {
    {-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1},
};

inline constexpr std::uint8_t nav_dir_to_anchor_face(int d) {
    return static_cast<std::uint8_t>(d ^ 1);
}
inline constexpr int anchor_face_to_nav_dir(std::uint8_t face) {
    return face ^ 1;
}
static_assert(kNavDir[0][0] == -1 && kNavDir[1][0] == 1 &&
                  kNavDir[4][2] == -1 && kNavDir[5][2] == 1,
              "kNavDir order changed — nav_dir_to_anchor_face is now wrong");

} // namespace nav
} // namespace giga
