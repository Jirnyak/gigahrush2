#include "render/grid_ui.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <numeric>
#include <vector>

#include <imgui.h>

#include "core/wrap.h"
#include "render/crt_style.h"
#include "render/imgui_layer.h"

namespace giga {

namespace {

constexpr const char* kDragType = "GRID_CELL";

struct Drag {
    const GridState* from;
    int cell;
};

std::vector<int> shown_order(const GridView& v, int order) {
    std::vector<int> at(static_cast<std::size_t>(v.count));
    std::iota(at.begin(), at.end(), 0);
    if (order > 0 && v.weight != nullptr)
        std::stable_sort(at.begin(), at.end(), [&](int a, int b) {
            return v.weight(v.array, order - 1, a) > v.weight(v.array, order - 1, b);
        });
    return at;
}

bool pressed(ImGuiKey k) { return !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(k); }

void step_cursor(const GridView& v, int& place) {
    const int dx = static_cast<int>(pressed(ImGuiKey_RightArrow)) -
                   static_cast<int>(pressed(ImGuiKey_LeftArrow));
    const int dy = static_cast<int>(pressed(ImGuiKey_DownArrow)) -
                   static_cast<int>(pressed(ImGuiKey_UpArrow));
    place = grid_step(grid_step(place, dx, 0, v.cols, v.count), 0, dy, v.cols, v.count);
}

void order_line(const GridView& v, bool focused, GridState& st) {
    if (v.orderCount <= 0) return;
    char label[96];
    std::snprintf(label, sizeof label, "Порядок: %s%s###order",
                  st.order == 0 ? "как лежит" : v.orders[st.order - 1], focused ? " [X]" : "");
    if (ImGui::SmallButton(label) || (focused && pressed(ImGuiKey_X)))
        st.order = (st.order + 1) % (v.orderCount + 1);
}

ImU32 ink_of(GridTone t) {
    switch (t) {
        case GridTone::Mark: return crt::kAmberU32;
        case GridTone::Plain: return crt::kPhosphorU32;
        case GridTone::Dim: break;
    }
    return crt::kPhosphorDimU32;
}

void draw_cell(const GridCell& c, const ImVec2& a, const ImVec2& b, bool here) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ink = ink_of(c.tone);
    dl->AddRectFilled(a, b, crt::kCellBgU32);
    dl->AddRect(a, b, here ? crt::kPhosphorU32 : crt::kCellEdgeU32, 0.0f, 0, here ? 2.0f : 1.0f);
    dl->PushClipRect(a, b, true);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(a.x + 3.0f, a.y + 2.0f), ink, c.text,
                nullptr, b.x - a.x - 6.0f);
    if (c.count > 1u) {
        char n[16];
        std::snprintf(n, sizeof n, "%u", c.count);
        const ImVec2 sz = ImGui::CalcTextSize(n);
        const ImVec2 p(b.x - sz.x - 3.0f, b.y - sz.y - 2.0f);
        dl->AddRectFilled(ImVec2(p.x - 2.0f, p.y), b, crt::kCellBgU32);
        dl->AddText(p, ink, n);
    }
    dl->PopClipRect();
}

void drag_cell(const GridState& st, const GridCell& c, int cell, GridHit& hit) {
    if (c.text[0] != '\0' && ImGui::BeginDragDropSource()) {
        const Drag d{&st, cell};
        ImGui::SetDragDropPayload(kDragType, &d, sizeof d);
        ImGui::TextUnformatted(c.text);
        ImGui::EndDragDropSource();
    }
    if (!ImGui::BeginDragDropTarget()) return;
    if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload(kDragType)) {
        Drag d{};
        std::memcpy(&d, p->Data, sizeof d);
        hit.from = d.from;
        hit.cell = d.cell;
        hit.to = cell;
    }
    ImGui::EndDragDropTarget();
}

}

int grid_step(int place, int dx, int dy, int cols, int count) {
    const int rows = (count + cols - 1) / cols;
    int x = place % cols;
    int y = place / cols;
    // Последний ряд неполон: шаг идёт дальше тем же ходом, иначе курсор встал бы за концом массива
    do {
        x = wrapi(x + dx, cols);
        y = wrapi(y + dy, rows);
    } while (y * cols + x >= count);
    return y * cols + x;
}

GridHit grid_draw(const GridView& v, float cellPx, bool focused, GridState& st) {
    GridHit hit;
    if (v.count <= 0 || v.cols <= 0 || v.cell == nullptr) return hit;
    st.sel = std::clamp(st.sel, 0, v.count - 1);
    st.order = std::clamp(st.order, 0, v.orderCount);
    ImGui::PushID(&st);
    order_line(v, focused, st);
    const std::vector<int> at = shown_order(v, st.order);
    if (focused) {
        int place = static_cast<int>(std::find(at.begin(), at.end(), st.sel) - at.begin());
        step_cursor(v, place);
        st.sel = at[static_cast<std::size_t>(place)];
    }
    const ImVec2 top = ImGui::GetCursorScreenPos();
    const float side = cellPx - 3.0f;
    ImFont* small = gpu::imgui_font_small();
    if (small) ImGui::PushFont(small);
    for (int p = 0; p < v.count; ++p) {
        const int cell = at[static_cast<std::size_t>(p)];
        const ImVec2 a(top.x + static_cast<float>(p % v.cols) * cellPx,
                       top.y + static_cast<float>(p / v.cols) * cellPx);
        const GridCell c = v.cell(v.array, cell);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID(cell);
        if (ImGui::InvisibleButton("cell", ImVec2(side, side))) {
            st.sel = cell;
            hit.clicked = true;
        }
        drag_cell(st, c, cell, hit);
        ImGui::PopID();
        draw_cell(c, a, ImVec2(a.x + side, a.y + side), focused && cell == st.sel);
    }
    if (small) ImGui::PopFont();
    const int rows = (v.count + v.cols - 1) / v.cols;
    ImGui::SetCursorScreenPos(top);
    ImGui::Dummy(ImVec2(static_cast<float>(v.cols) * cellPx, static_cast<float>(rows) * cellPx));
    ImGui::PopID();
    return hit;
}

}
