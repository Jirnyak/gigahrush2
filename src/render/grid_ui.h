#pragma once

#include <cstdint>

namespace giga {

enum class GridTone : std::uint8_t { Dim, Plain, Mark };

struct GridCell {
    const char* text = "";
    std::uint32_t count = 0;
    GridTone tone = GridTone::Dim;
};

struct GridView {
    int count = 0;
    int cols = 1;
    const void* array = nullptr;
    GridCell (*cell)(const void* array, int i) = nullptr;
    // Порядки показа: первым на экране — больший вес; массив от них не меняется
    const char* const* orders = nullptr;
    int orderCount = 0;
    std::int64_t (*weight)(const void* array, int order, int i) = nullptr;
};

struct GridState {
    int sel = 0;
    // 0 — как лежит в массиве, дальше строки orders
    int order = 0;
};

// Ячейки названы номером в массиве, а не местом на экране; from — сетка, из которой бросили
struct GridHit {
    bool clicked = false;
    const GridState* from = nullptr;
    int cell = -1;
    int to = -1;
};

GridHit grid_draw(const GridView& v, float cellPx, bool focused, GridState& st);

// Сетка — тор: ход за край выходит с другого края; список — сетка в один столбец
int grid_step(int place, int dx, int dy, int cols, int count);

}
