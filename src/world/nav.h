#pragma once

namespace giga {
namespace nav {

inline constexpr int kNavDir[6][3] = {
    {-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1},
};

static_assert(kNavDir[0][0] == -1 && kNavDir[1][0] == 1 &&
                  kNavDir[4][2] == -1 && kNavDir[5][2] == 1,
              "kNavDir order changed");

}
}
