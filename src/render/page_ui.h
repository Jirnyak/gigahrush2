#pragma once

#include <cstddef>
#include <vector>

#include "game/object_ref.h"

namespace giga {

// key — ImGuiKey: заголовок страницы не тянет ImGui к тем, кто её наполняет
struct PageAct {
    const char* label = "";
    int key = 0;
    game::Deed deed{};
};

void page_acts(const PageAct* acts, std::size_t n, std::vector<game::Deed>& out);

}
