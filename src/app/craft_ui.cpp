#include "app/craft_ui.h"
#include "core/text.h"
#include "game/item_table.h"
#include <imgui.h>
#include <cfloat>
#include <cinttypes>
#include <cstdio>

namespace giga {

namespace {

constexpr ImVec4 kPhosphor{0.349f, 0.949f, 0.400f, 1.0f};
constexpr ImVec4 kAmber{0.949f, 0.780f, 0.251f, 1.0f};
constexpr ImVec4 kRed{0.902f, 0.310f, 0.361f, 1.0f};

const char* station_name(game::InteractId st) {
    return st == game::kNoInteract ? "Голыми руками" : game::interact_def(st).prompt;
}

const char* craft_fail_ru(game::CraftFail f) {
    switch (f) {
        case game::CraftFail::None:                  return "";
        case game::CraftFail::UnknownItem:           return "Неизвестный предмет";
        case game::CraftFail::NotLearned:            return "Схема не изучена";
        case game::CraftFail::NotDiscoverable:       return "Схема недоступна";
        case game::CraftFail::StationMismatch:       return "Нужен другой верстак";
        case game::CraftFail::InsufficientMaterials: return "Не хватает узлов";
        case game::CraftFail::InventoryFull:         return "Нет места в сумке";
        case game::CraftFail::EmptySlot:             return "Ячейка пуста";
        case game::CraftFail::DisassemblyStation:    return "Станция не разбирает";
        case game::CraftFail::NoComposition:         return "Нельзя разобрать";
        case game::CraftFail::NotRepairable:         return "Не требует ремонта";
        case game::CraftFail::Count:                 break;
    }
    return "Недоступно";
}

}

CraftUiRequest draw_crafting_window_ui(bool* p_open,
                                       const game::CraftingState& crafting,
                                       const game::Inventory& inv,
                                       const game::Equipped* eq,
                                       game::InteractId currentStation) {
    CraftUiRequest req;
    if (!p_open || !*p_open) return req;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::SetNextWindowSize(ImVec2(820, 560), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("ВЕРСТАК И СБОРКА", p_open)) {
        ImGui::End();
        ImGui::PopStyleVar(2);
        return req;
    }

    static int selectedRecipeId = 1;
    static int craftQty = 1;
    static char recipeFilter[64] = "";
    static bool showOnlyKnown = false;

    ImGui::TextColored(kAmber, "Станция: %s", station_name(currentStation));
    ImGui::Separator();

    ImGui::Text("Запас узлов:");
    if (ImGui::BeginTable("##mat_bank", 4, ImGuiTableFlags_SizingStretchSame)) {
        for (std::size_t i = 0; i < game::kCraftMaterials; ++i) {
            if ((i % 4u) == 0u) ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(static_cast<int>(i % 4u));
            ImGui::Text("%s: %u", game::kCraftAxisNames[i], crafting.mat[i]);
        }
        ImGui::EndTable();
    }
    ImGui::Separator();

    if (ImGui::BeginTabBar("CraftingTabs")) {
        if (ImGui::BeginTabItem("Сборка")) {
            ImGui::BeginChild("RecipeListPane", ImVec2(340, 0), true);
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##filter", "Поиск схемы...", recipeFilter, sizeof(recipeFilter));
            ImGui::Checkbox("Только изученные", &showOnlyKnown);

            ImGui::Separator();
            if (ImGui::BeginListBox("##Recipes", ImVec2(-FLT_MIN, -FLT_MIN))) {
                int shown = 0;
                for (const game::ItemId id : game::item_rows()) {
                    const bool isKnown = game::craft_known(crafting, id);
                    if (showOnlyKnown && !isKnown) continue;

                    const char* name = game::item_name(id);
                    if (recipeFilter[0] != '\0' && !text_contains(name, recipeFilter)) continue;

                    const game::CraftFail fail = game::craft_check(crafting, inv, id, currentStation);
                    const std::uint16_t row = game::item_row(id);

                    char label[256];
                    std::snprintf(label, sizeof(label), "%s [%s]%s##r%" PRIu16,
                                  name, isKnown ? "Изучен" : "Скрыт",
                                  fail == game::CraftFail::None ? " *" : "", row);

                    const bool isSelected = (selectedRecipeId == static_cast<int>(row));
                    if (ImGui::Selectable(label, isSelected)) {
                        selectedRecipeId = static_cast<int>(row);
                    }
                    if (isSelected) ImGui::SetItemDefaultFocus();
                    ++shown;
                }
                if (shown == 0) {
                    ImGui::TextDisabled(showOnlyKnown ? "Изученных схем нет" : "Схемы не найдены");
                }
                ImGui::EndListBox();
            }
            ImGui::EndChild();

            ImGui::SameLine();

            ImGui::BeginChild("RecipeDetailPane", ImVec2(0, 0), true);
            if (selectedRecipeId >= 1 && selectedRecipeId <= static_cast<int>(game::kCraftRecipeCount)) {
                const game::ItemId id = game::item_of_row(static_cast<std::uint32_t>(selectedRecipeId));
                const game::CraftRecipe& rec = game::craft_recipe(id);
                const char* itemName = game::item_name(id);
                const bool known = game::craft_known(crafting, id);
                const game::CraftFail checkResult = game::craft_check(crafting, inv, id, currentStation);

                ImGui::TextColored(kAmber, "%s", itemName);
                ImGui::Text("Станция: %s", station_name(rec.station));
                ImGui::Text("Схема: %s", known ? "Изучена" : "Не изучена");
                ImGui::Separator();

                std::uint32_t missing[game::kCraftMaterials] = {};
                game::craft_missing(crafting, id, missing);
                std::uint32_t cost[game::kCraftMaterials] = {};
                game::craft_cost(id, cost);

                ImGui::Text("Требуемые материалы:");
                int matRows = 0;
                for (std::size_t i = 0; i < game::kCraftMaterials; ++i)
                    if (cost[i] != 0) ++matRows;
                if (matRows == 0) {
                    ImGui::TextDisabled("Узлы не требуются");
                } else if (ImGui::BeginTable("CompTable", 4,
                                             ImGuiTableFlags_BordersInnerH |
                                                 ImGuiTableFlags_RowBg |
                                                 ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("Узел");
                    ImGui::TableSetupColumn("Надо");
                    ImGui::TableSetupColumn("Есть");
                    ImGui::TableSetupColumn("Нехватка");
                    ImGui::TableHeadersRow();

                    for (std::size_t i = 0; i < game::kCraftMaterials; ++i) {
                        if (cost[i] == 0) continue;
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0); ImGui::Text("%s", game::kCraftAxisNames[i]);
                        ImGui::TableSetColumnIndex(1); ImGui::Text("%u", cost[i]);
                        ImGui::TableSetColumnIndex(2); ImGui::Text("%u", crafting.mat[i]);
                        ImGui::TableSetColumnIndex(3);
                        if (missing[i] > 0) {
                            ImGui::TextColored(kRed, "-%u", missing[i]);
                        } else {
                            ImGui::TextColored(kPhosphor, "Хватает");
                        }
                    }
                    ImGui::EndTable();
                }

                ImGui::Separator();
                ImGui::PushItemWidth(180.0f);
                ImGui::SliderInt("Количество", &craftQty, 1, 10);
                ImGui::PopItemWidth();

                const bool canCraft = (checkResult == game::CraftFail::None);
                if (!canCraft) ImGui::BeginDisabled();

                if (ImGui::Button("Собрать", ImVec2(160, 32)) &&
                    req.kind == CraftUiRequest::Kind::None) {
                    req.kind = CraftUiRequest::Kind::Craft;
                    req.recipeId = game::item_row(id);
                    req.count = static_cast<std::uint8_t>(
                        craftQty < 1 ? 1 : (craftQty > 10 ? 10 : craftQty));
                }

                if (!canCraft) {
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextColored(kRed, "%s", craft_fail_ru(checkResult));
                    ImGui::PopTextWrapPos();
                }
            } else {
                ImGui::TextDisabled("Выберите схему из списка слева.");
            }
            ImGui::EndChild();

            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Разбор")) {
            ImGui::Text("Разбор предметов из сумки на базовые узлы.");
            if (!game::interact_disassembles(currentStation)) {
                ImGui::TextColored(kRed, "ОТКАЗ: эта станция не разбирает");
            }
            ImGui::Separator();

            int bagCount = 0;
            for (int slot = 0; slot < game::kInvSlots; ++slot) {
                const game::ItemSlot& s = inv.slots[slot];
                if (game::item_valid(s.item) && s.count > 0) ++bagCount;
            }
            if (bagCount == 0) {
                ImGui::TextDisabled("В сумке нет предметов для разбора.");
            } else if (ImGui::BeginTable("DisassemblyTable", 5, ImGuiTableFlags_ScrollY | ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg, ImVec2(0, 0))) {
                ImGui::TableSetupColumn("№", ImGuiTableColumnFlags_WidthFixed, 44.0f);
                ImGui::TableSetupColumn("Предмет");
                ImGui::TableSetupColumn("Штук", ImGuiTableColumnFlags_WidthFixed, 64.0f);
                ImGui::TableSetupColumn("Цена");
                ImGui::TableSetupColumn("Действие", ImGuiTableColumnFlags_WidthFixed, 124.0f);
                ImGui::TableHeadersRow();

                for (int slot = 0; slot < game::kInvSlots; ++slot) {
                    const game::ItemSlot& s = inv.slots[slot];
                    if (!game::item_valid(s.item) || s.count == 0) continue;

                    const bool isEquipped =
                        eq && (slot == eq->handL || slot == eq->armor ||
                               slot == eq->handR);

                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); ImGui::Text("%d", slot + 1);
                    ImGui::TableSetColumnIndex(1);
                    if (isEquipped)
                        ImGui::Text("%s [НАДЕТО]", game::item_name(s.item));
                    else
                        ImGui::Text("%s", game::item_name(s.item));
                    ImGui::TableSetColumnIndex(2); ImGui::Text("%u", s.count);
                    ImGui::TableSetColumnIndex(3); ImGui::Text("%d ₽", game::item_def(s.item).value);
                    ImGui::TableSetColumnIndex(4);

                    char btnId[32];
                    std::snprintf(btnId, sizeof(btnId), "Разобрать##%d", slot);

                    const bool canDis =
                        game::interact_disassembles(currentStation) &&
                        !isEquipped &&
                        game::craft_cost_total(s.item) > 0u;
                    if (!canDis) ImGui::BeginDisabled();

                    if (ImGui::Button(btnId) &&
                        req.kind == CraftUiRequest::Kind::None) {
                        req.kind = CraftUiRequest::Kind::Disassemble;
                        req.slot = static_cast<std::uint8_t>(slot);
                    }

                    if (!canDis) ImGui::EndDisabled();
                }
                ImGui::EndTable();
            }

            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
    ImGui::PopStyleVar(2);
    return req;
}

}
