#include "app/craft_ui.h"
#include "core/text.h"
#include "game/item_table.h"
#include "render/crt_style.h"
#include <imgui.h>
#include <algorithm>
#include <cfloat>
#include <cinttypes>
#include <cstdio>

namespace giga {

namespace {

const char* station_name(game::InteractId st) {
    return st == game::kNoInteract ? "Голыми руками" : game::interact_def(st).prompt;
}

const char* station_floors_hint(game::InteractId st) {
    if (st == game::interact_row("workbench"))
        return "#6 Хрущи, #4 Падик, #7 Котельная, #14 Базар и др.";
    if (st == game::interact_row("lathe"))
        return "#6 Хрущи, #2 Депо, #7 Котельная, #14 Базар, #-1 Метро";
    if (st == game::interact_row("lab_bench"))
        return "#4 Падик, #8 Архив, #9 Гидропоника, #12 Санчасть";
    if (st == game::interact_row("terminal"))
        return "#6 Хрущи, #4 Падик, #8 Архив, #12 Санчасть, #13 Подстанция";
    return nullptr;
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

void disassemble_yield_range(game::ItemId id, std::uint32_t* lo, std::uint32_t* hi) {
    std::uint32_t cost[game::kCraftMaterials] = {};
    game::craft_cost(id, cost);
    for (std::size_t i = 0; i < game::kCraftMaterials; ++i) {
        lo[i] = cost[i] / 2u;
        hi[i] = (cost[i] + 1u) / 2u;
    }
}

bool item_is_gift_of_seam(game::ItemId id) {
    static const char* kGiftIds[] = {"seam_heart_clamp", "veretar_lens", "copper_anchor_belt"};
    const char* idStr = game::kItemIdStrs[static_cast<std::size_t>(game::item_row(id)) - 1];
    for (const char* gift : kGiftIds)
        if (text_eq(idStr, gift)) return true;
    return false;
}

bool disassemble_needs_confirm(game::ItemId id) {
    return game::item_is_document(id) || item_is_gift_of_seam(id);
}

inline constexpr std::uint8_t kCatAny = 0xFFu;
struct CategoryFilter {
    const char* label;
    std::uint8_t cat;
    bool restOf;
};
inline constexpr CategoryFilter kCategoryFilters[] = {
    {"Все",      kCatAny, true},
    {"Оружие",   static_cast<std::uint8_t>(game::ItemCategory::Weapon), false},
    {"Патроны",  static_cast<std::uint8_t>(game::ItemCategory::Ammo), false},
    {"Медицина", static_cast<std::uint8_t>(game::ItemCategory::Medicine), false},
    {"Экипировка", static_cast<std::uint8_t>(game::ItemCategory::Tool), false},
    {"Разное",   kCatAny, true},
};
inline constexpr int kCategoryFilterCount =
    static_cast<int>(sizeof(kCategoryFilters) / sizeof(kCategoryFilters[0]));

bool recipe_in_category(game::ItemId id, int filter) {
    if (filter <= 0 || filter >= kCategoryFilterCount) return true;
    const std::uint8_t cat = game::item_def(id).category;
    const CategoryFilter& f = kCategoryFilters[filter];
    if (!f.restOf) return cat == f.cat;
    return !(cat == static_cast<std::uint8_t>(game::ItemCategory::Weapon) ||
             cat == static_cast<std::uint8_t>(game::ItemCategory::Ammo) ||
             cat == static_cast<std::uint8_t>(game::ItemCategory::Medicine) ||
             cat == static_cast<std::uint8_t>(game::ItemCategory::Tool));
}

struct BatchLimits {
    int byMats = 0;
    int byBag = 0;
    int maxBatch = 0;
    std::size_t limitAxis = game::kCraftMaterials;
};

BatchLimits batch_limits(const game::CraftingState& crafting,
                         const game::Inventory& inv,
                         game::ItemId id,
                         game::CraftFail checkResult) {
    BatchLimits lim;
    if (checkResult != game::CraftFail::None) return lim;
    std::uint32_t cost[game::kCraftMaterials] = {};
    game::craft_cost(id, cost);
    int fit = 25;
    for (std::size_t i = 0; i < game::kCraftMaterials; ++i) {
        if (cost[i] == 0u) continue;
        const int axisFit = static_cast<int>(crafting.mat[i] / cost[i]);
        if (axisFit < fit) {
            fit = axisFit;
            lim.limitAxis = i;
        }
    }
    lim.byMats = fit;
    game::Inventory probe = inv;
    for (int q = 0; q < fit; ++q) {
        if (game::inventory_give(probe, id, 1) != 0) break;
        ++lim.byBag;
    }
    lim.maxBatch = lim.byBag;
    return lim;
}

struct CraftUiState {
    int selectedRecipeId = 1;
    int craftQty = 1;
    char recipeFilter[64] = "";
    bool showOnlyKnown = true;
    bool showOnlyCraftable = false;
    int categoryFilter = 0;
    int pendingDisSlot = -1;
    bool navScrollPending = false;
    const game::CraftingState* lastCrafting = nullptr;
    game::InteractId lastStation = game::kNoInteract;
    std::uint32_t lastKnownCount = 0u;

    void reset() {
        selectedRecipeId = 1;
        craftQty = 1;
        recipeFilter[0] = '\0';
        showOnlyKnown = true;
        showOnlyCraftable = false;
        categoryFilter = 0;
        pendingDisSlot = -1;
    }

    void sync(const game::CraftingState& crafting, game::InteractId station) {
        const std::uint32_t knownCount = game::craft_known_count(crafting);
        if (lastCrafting != &crafting || knownCount < lastKnownCount) {
            reset();
        } else if (lastStation != station) {
            craftQty = 1;
        }
        lastCrafting = &crafting;
        lastStation = station;
        lastKnownCount = knownCount;
    }
};

}

CraftUiRequest draw_crafting_panel_ui(const game::CraftingState& crafting,
                                      const game::Inventory& inv,
                                      const game::Equipped* eq,
                                      game::InteractId currentStation) {
    CraftUiRequest req;
    static CraftUiState uiState{};
    uiState.sync(crafting, currentStation);

    const game::ItemId selItem =
        (uiState.selectedRecipeId >= 1 &&
         uiState.selectedRecipeId <= static_cast<int>(game::kCraftRecipeCount))
            ? game::item_of_row(static_cast<std::uint32_t>(uiState.selectedRecipeId))
            : game::kInvalidItem;
    std::uint32_t selCost[game::kCraftMaterials] = {};
    if (game::item_valid(selItem)) game::craft_cost(selItem, selCost);
    const int bankQty = std::clamp(uiState.craftQty, 1, 25);

    ImGui::TextColored(crt::kAmber, "Станция: %s", station_name(currentStation));
    if (const char* stationHint = station_floors_hint(currentStation))
        ImGui::SetItemTooltip("%s: %s", station_name(currentStation), stationHint);
    if (ImGui::CollapsingHeader("Запас узлов")) {
        const int bankCols = ImGui::GetContentRegionAvail().x < 400.0f ? 2 : 4;
        if (ImGui::BeginTable("##mat_bank", bankCols, ImGuiTableFlags_SizingStretchSame)) {
            for (std::size_t i = 0; i < game::kCraftMaterials; ++i) {
                if ((static_cast<int>(i) % bankCols) == 0) ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(static_cast<int>(i) % bankCols);
                const std::uint64_t need =
                    static_cast<std::uint64_t>(selCost[i]) * static_cast<std::uint64_t>(bankQty);
                const std::uint64_t have = static_cast<std::uint64_t>(crafting.mat[i]);
                if (need > have) {
                    ImGui::TextColored(crt::kDanger, "%s: %u (-%" PRIu64 ")",
                                       game::kCraftAxisNames[i], crafting.mat[i], need - have);
                } else if (game::item_valid(selItem) && need > 0u) {
                    ImGui::TextColored(crt::kPhosphor, "%s: %u", game::kCraftAxisNames[i],
                                       crafting.mat[i]);
                } else {
                    ImGui::TextColored(crt::kText, "%s: %u", game::kCraftAxisNames[i],
                                       crafting.mat[i]);
                }
            }
            ImGui::EndTable();
        }
    }
    ImGui::Separator();

    if (ImGui::BeginTabBar("CraftingTabs")) {
        if (ImGui::BeginTabItem("Сборка")) {
            const ImVec2 avail = ImGui::GetContentRegionAvail();
            const bool stacked = avail.x < 460.0f;
            const float leftW = stacked
                                    ? 0.0f
                                    : std::clamp(avail.x * 0.42f, std::min(220.0f, avail.x * 0.45f), 360.0f);
            const float leftH = stacked ? std::clamp(avail.y * 0.42f, 140.0f, 240.0f) : 0.0f;
            ImGui::BeginChild("RecipeListPane", ImVec2(leftW, leftH), true);
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##filter", "Поиск схемы...", uiState.recipeFilter, sizeof(uiState.recipeFilter));
            ImGui::Checkbox("Только изученные", &uiState.showOnlyKnown);
            ImGui::Checkbox("Только доступные сейчас", &uiState.showOnlyCraftable);

            for (int f = 0; f < kCategoryFilterCount; ++f) {
                if (f > 0) {
                    const float btnW = ImGui::CalcTextSize(kCategoryFilters[f].label).x +
                                       ImGui::GetStyle().FramePadding.x * 2.0f;
                    if (ImGui::GetCursorPosX() + btnW >
                        ImGui::GetWindowContentRegionMax().x)
                        ImGui::NewLine();
                    else
                        ImGui::SameLine();
                }
                const bool catActive = (uiState.categoryFilter == f);
                if (catActive) ImGui::PushStyleColor(ImGuiCol_Button, crt::kTextSelectedBg);
                if (ImGui::SmallButton(kCategoryFilters[f].label)) uiState.categoryFilter = f;
                if (catActive) ImGui::PopStyleColor();
            }

            ImGui::Separator();
            if (ImGui::BeginTable("##Recipes", 2,
                                  ImGuiTableFlags_ScrollY |
                                      ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_SizingStretchProp,
                                  ImVec2(-FLT_MIN, -FLT_MIN))) {
                ImGui::TableSetupColumn("##name", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                ImGui::TableSetupColumn("##state", ImGuiTableColumnFlags_WidthFixed,
                                        ImGui::CalcTextSize("СТАНОК").x +
                                            ImGui::GetStyle().CellPadding.x * 2.0f);
                std::uint16_t visibleRows[game::kCraftRecipeCount];
                std::uint8_t visibleFail[game::kCraftRecipeCount];
                int visibleCount = 0;
                for (const game::ItemId id : game::item_rows()) {
                    const bool isKnown = game::craft_known(crafting, id);
                    if (uiState.showOnlyKnown && !isKnown) continue;

                    if (uiState.recipeFilter[0] != '\0' &&
                        !text_contains(game::item_name(id), uiState.recipeFilter))
                        continue;
                    if (!recipe_in_category(id, uiState.categoryFilter)) continue;

                    const game::CraftFail fail = game::craft_check(crafting, inv, id, currentStation);
                    if (uiState.showOnlyCraftable && fail != game::CraftFail::None) continue;
                    visibleRows[visibleCount] = game::item_row(id);
                    visibleFail[visibleCount] = static_cast<std::uint8_t>(fail);
                    ++visibleCount;
                }

                if (!ImGui::IsAnyItemActive() && visibleCount > 0) {
                    const bool navDown =
                        (ImGui::IsKeyPressed(ImGuiKey_DownArrow, false) ||
                         ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, false));
                    const bool navUp = (ImGui::IsKeyPressed(ImGuiKey_UpArrow, false) ||
                                        ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp, false));
                    if (navDown || navUp) {
                        const int dir = navDown ? 1 : -1;
                        int pos = -1;
                        for (int k = 0; k < visibleCount; ++k) {
                            if (static_cast<int>(visibleRows[k]) == uiState.selectedRecipeId) {
                                pos = k;
                                break;
                            }
                        }
                        pos = pos < 0 ? (navDown ? 0 : visibleCount - 1)
                                      : (pos + dir + visibleCount) % visibleCount;
                        uiState.selectedRecipeId = static_cast<int>(visibleRows[pos]);
                        uiState.navScrollPending = true;
                    }
                }

                for (int k = 0; k < visibleCount; ++k) {
                    const std::uint16_t row = visibleRows[k];
                    const game::ItemId id = game::item_of_row(row);
                    const bool isKnown = game::craft_known(crafting, id);
                    const game::CraftFail fail = static_cast<game::CraftFail>(visibleFail[k]);
                    const char* name = game::item_name(id);
                    const bool isSelected = (uiState.selectedRecipeId == static_cast<int>(row));

                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    const float colW = std::max(60.0f, ImGui::GetContentRegionAvail().x);
                    const float textH = ImGui::CalcTextSize(name, nullptr, false, colW).y;
                    const float rowH = std::max(ImGui::GetTextLineHeight(), textH);
                    const ImVec2 cellStart = ImGui::GetCursorPos();

                    char selId[24];
                    std::snprintf(selId, sizeof(selId), "##r%" PRIu16, row);
                    if (ImGui::Selectable(selId, isSelected,
                                          ImGuiSelectableFlags_SpanAllColumns |
                                              ImGuiSelectableFlags_AllowOverlap,
                                          ImVec2(0.0f, rowH))) {
                        uiState.selectedRecipeId = static_cast<int>(row);
                    }
                    if (isSelected) {
                        ImGui::SetItemDefaultFocus();
                        if (uiState.navScrollPending) ImGui::SetScrollHereY(0.4f);
                    }
                    const ImVec2 afterSel = ImGui::GetCursorPos();

                    ImGui::SetCursorPos(cellStart);
                    ImGui::PushStyleColor(ImGuiCol_Text, isKnown ? crt::kText : crt::kMuted);
                    ImGui::PushTextWrapPos(cellStart.x + colW);
                    ImGui::TextUnformatted(name);
                    ImGui::PopTextWrapPos();
                    ImGui::PopStyleColor();
                    ImGui::SetCursorPos(afterSel);

                    ImGui::TableSetColumnIndex(1);
                    const char* stateLabel =
                        !isKnown ? "СКРЫТ"
                                 : (fail == game::CraftFail::None
                                        ? "ГОТОВО"
                                        : (fail == game::CraftFail::StationMismatch ? "СТАНОК" : "УЗЛЫ"));
                    const ImVec4 stateCol =
                        !isKnown ? crt::kMuted
                                 : (fail == game::CraftFail::None
                                        ? crt::kPhosphor
                                        : (fail == game::CraftFail::StationMismatch ? crt::kAmber
                                                                                    : crt::kPhosphorDim));
                    ImGui::TextColored(stateCol, "%s", stateLabel);
                }
                uiState.navScrollPending = false;
                if (visibleCount == 0) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextDisabled("%s", uiState.showOnlyCraftable
                                                  ? "Нет схем для сборки"
                                                  : (uiState.showOnlyKnown ? "Изученных схем нет" : "Схемы не найдены"));
                }
                ImGui::EndTable();
            }
            ImGui::EndChild();

            if (!stacked) ImGui::SameLine();

            ImGui::BeginChild("RecipeDetailPane", ImVec2(0, 0), true);
            const game::ItemId id = selItem;
            if (game::item_valid(id)) {
                const game::CraftRecipe& rec = game::craft_recipe(id);
                const char* itemName = game::item_name(id);
                const bool known = game::craft_known(crafting, id);
                const game::CraftFail checkResult = game::craft_check(crafting, inv, id, currentStation);
                const bool stationOk = (rec.station == game::kNoInteract || rec.station == currentStation);
                int qty = std::clamp(uiState.craftQty, 1, 25);

                ImGui::PushTextWrapPos(0.0f);
                ImGui::TextColored(crt::kAmber, "%s", itemName);
                if (stationOk) {
                    ImGui::TextColored(crt::kPhosphor, "Станция: %s [ПОДХОДИТ]", station_name(rec.station));
                } else {
                    ImGui::TextColored(crt::kDanger, "Станция: %s [НУЖЕН ДРУГОЙ СТАНОК]", station_name(rec.station));
                    if (const char* hint = station_floors_hint(rec.station)) {
                        ImGui::TextColored(crt::kAmber, "Где найти: %s", hint);
                    }
                }
                ImGui::TextColored(known ? crt::kPhosphorDim : crt::kDanger,
                                   "Схема: %s", known ? "Изучена" : "Не изучена");
                ImGui::PopTextWrapPos();
                ImGui::Separator();

                std::uint32_t cost[game::kCraftMaterials] = {};
                game::craft_cost(id, cost);
                const BatchLimits lim = batch_limits(crafting, inv, id, checkResult);
                const int maxBatch = lim.maxBatch;
                std::uint64_t matRubOne = 0;
                for (std::size_t i = 0; i < game::kCraftMaterials; ++i)
                    matRubOne += static_cast<std::uint64_t>(cost[i]) * game::kCraftAxisPrice[i];
                const std::uint64_t matRubTotal = matRubOne * static_cast<std::uint64_t>(qty);
                const std::int64_t itemValTotal =
                    static_cast<std::int64_t>(game::item_def(id).value) * static_cast<std::int64_t>(qty);
                const std::int64_t diffVal = itemValTotal - static_cast<std::int64_t>(matRubTotal);
                ImGui::PushTextWrapPos(0.0f);
                if (matRubTotal == 0u) {
                    ImGui::TextColored(crt::kPhosphor, "Цена предмета: %lld ₽",
                                       static_cast<long long>(itemValTotal));
                } else if (diffVal > 0) {
                    ImGui::TextColored(crt::kPhosphor,
                                       "Узлы: %" PRIu64 " ₽  |  Цена: %lld ₽  (ВЫГОДНО +%lld ₽)",
                                       matRubTotal, static_cast<long long>(itemValTotal),
                                       static_cast<long long>(diffVal));
                } else if (diffVal < 0) {
                    ImGui::TextColored(crt::kAmber,
                                       "Узлы: %" PRIu64 " ₽  |  Цена: %lld ₽  (ПЕРЕПЛАТА +%lld ₽)",
                                       matRubTotal, static_cast<long long>(itemValTotal),
                                       static_cast<long long>(-diffVal));
                } else {
                    ImGui::TextColored(crt::kPhosphorDim,
                                       "Узлы: %" PRIu64 " ₽  |  Цена: %lld ₽  (в ноль)",
                                       matRubTotal, static_cast<long long>(itemValTotal));
                }
                ImGui::PopTextWrapPos();
                ImGui::Separator();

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
                        const std::uint64_t need =
                            static_cast<std::uint64_t>(cost[i]) * static_cast<std::uint64_t>(qty);
                        const std::uint64_t have = static_cast<std::uint64_t>(crafting.mat[i]);
                        const std::uint64_t miss = need > have ? need - have : 0u;
                        const ImVec4 rowCol = miss > 0u ? crt::kDanger : crt::kText;
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0); ImGui::TextColored(rowCol, "%s", game::kCraftAxisNames[i]);
                        ImGui::TableSetColumnIndex(1); ImGui::TextColored(rowCol, "%" PRIu64, need);
                        ImGui::TableSetColumnIndex(2); ImGui::Text("%u", crafting.mat[i]);
                        ImGui::TableSetColumnIndex(3);
                        if (miss > 0u) {
                            ImGui::TextColored(crt::kDanger, "-%" PRIu64, miss);
                        } else {
                            ImGui::TextColored(crt::kPhosphor, "Хватает");
                        }
                    }
                    ImGui::EndTable();
                }

                ImGui::Separator();
                const float detailW = ImGui::GetContentRegionAvail().x;
                if (ImGui::SmallButton("×1")) uiState.craftQty = 1;
                ImGui::SameLine();
                if (ImGui::SmallButton("×5")) uiState.craftQty = 5;
                ImGui::SameLine();
                char maxLbl[32];
                std::snprintf(maxLbl, sizeof maxLbl, "Макс (%d)", std::max(1, maxBatch));
                ImGui::BeginDisabled(maxBatch <= 0);
                if (ImGui::SmallButton(maxLbl) && maxBatch > 0) uiState.craftQty = maxBatch;
                ImGui::EndDisabled();
                if (maxBatch > 0) {
                    if (lim.byBag < lim.byMats)
                        ImGui::SetItemTooltip("Дальше упирается сумка");
                    else if (lim.limitAxis < game::kCraftMaterials)
                        ImGui::SetItemTooltip("Упёрлись в узел: %s",
                                              game::kCraftAxisNames[lim.limitAxis]);
                }
                ImGui::PushItemWidth(std::min(180.0f, std::max(80.0f, detailW - 104.0f)));
                ImGui::SliderInt("Количество", &uiState.craftQty, 1, 25);
                ImGui::PopItemWidth();
                uiState.craftQty = std::clamp(uiState.craftQty, 1, 25);
                qty = uiState.craftQty;

                game::CraftFail batchResult = checkResult;
                if (batchResult == game::CraftFail::None && qty > lim.byMats)
                    batchResult = game::CraftFail::InsufficientMaterials;
                if (batchResult == game::CraftFail::None && qty > lim.byBag)
                    batchResult = game::CraftFail::InventoryFull;

                const bool canCraft = (batchResult == game::CraftFail::None);
                if (!canCraft) ImGui::BeginDisabled();

                char craftLbl[32];
                std::snprintf(craftLbl, sizeof craftLbl,
                              qty > 1 ? "Собрать ×%d" : "Собрать", qty);
                const bool keyActivate =
                    !ImGui::IsAnyItemActive() &&
                    (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                     ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
                if ((ImGui::Button(craftLbl,
                                   ImVec2(std::min(160.0f, std::max(96.0f, detailW)), 32.0f)) &&
                     req.kind == CraftUiRequest::Kind::None) ||
                    (keyActivate && canCraft && req.kind == CraftUiRequest::Kind::None)) {
                    req.kind = CraftUiRequest::Kind::Craft;
                    req.recipeId = game::item_row(id);
                    req.count = static_cast<std::uint8_t>(qty);
                }

                if (!canCraft) {
                    ImGui::EndDisabled();
                    if (detailW >= 340.0f) ImGui::SameLine();
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextColored(crt::kDanger, "%s", craft_fail_ru(batchResult));
                    ImGui::PopTextWrapPos();
                }
            } else {
                ImGui::TextDisabled("Выберите схему из списка слева.");
            }
            ImGui::EndChild();

            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Разбор")) {
            ImGui::TextWrapped("Разбор предметов из сумки на базовые узлы (возврат ~50%% стоимости по осям).");
            if (!game::interact_disassembles(currentStation)) {
                ImGui::TextColored(crt::kDanger,
                                   "На этом месте разбор невозможен — подойдите к верстаку, токарке, лабстолу или терминалу.");
            }
            ImGui::Separator();

            int bagCount = 0;
            for (int slot = 0; slot < game::kInvSlots; ++slot) {
                const game::ItemSlot& s = inv.slots[slot];
                if (game::item_valid(s.item) && s.count > 0) ++bagCount;
            }
            if (bagCount == 0) {
                ImGui::TextDisabled("В сумке нет предметов для разбора.");
            } else if (ImGui::BeginTable("DisassemblyTable", 5,
                                         ImGuiTableFlags_ScrollY |
                                             ImGuiTableFlags_Borders |
                                             ImGuiTableFlags_RowBg |
                                             ImGuiTableFlags_SizingStretchProp,
                                         ImVec2(0, 0))) {
                const float tblW = ImGui::GetContentRegionAvail().x;
                ImGui::TableSetupColumn("№", ImGuiTableColumnFlags_WidthFixed,
                                        std::min(44.0f, tblW * 0.08f));
                ImGui::TableSetupColumn("Предмет", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                ImGui::TableSetupColumn("Штук", ImGuiTableColumnFlags_WidthFixed,
                                        std::min(64.0f, tblW * 0.10f));
                ImGui::TableSetupColumn("Цена", ImGuiTableColumnFlags_WidthFixed,
                                        std::min(92.0f, tblW * 0.14f));
                ImGui::TableSetupColumn("Действие", ImGuiTableColumnFlags_WidthFixed,
                                        std::min(124.0f, tblW * 0.22f));
                ImGui::TableHeadersRow();

                for (int slot = 0; slot < game::kInvSlots; ++slot) {
                    const game::ItemSlot& s = inv.slots[slot];
                    if (!game::item_valid(s.item) || s.count == 0) continue;

                    const bool isEquipped = eq && game::equip_holds(*eq, slot);

                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); ImGui::Text("%d", slot + 1);
                    ImGui::TableSetColumnIndex(1);
                    if (isEquipped)
                        ImGui::TextWrapped("%s [НАДЕТО]", game::item_name(s.item));
                    else
                        ImGui::TextWrapped("%s", game::item_name(s.item));
                    ImGui::TableSetColumnIndex(2); ImGui::Text("%u", s.count);
                    ImGui::TableSetColumnIndex(3); ImGui::Text("%d ₽", game::item_def(s.item).value);
                    ImGui::TableSetColumnIndex(4);

                    char btnId[32];
                    std::snprintf(btnId, sizeof(btnId), "Разобрать##%d", slot);

                    const bool protectedItem = disassemble_needs_confirm(s.item);
                    const bool canDis =
                        (game::interact_disassembles(currentStation) &&
                         !isEquipped &&
                         game::craft_cost_total(s.item) > 0u);
                    if (!canDis) ImGui::BeginDisabled();

                    if (ImGui::Button(btnId) &&
                        req.kind == CraftUiRequest::Kind::None) {
                        if (protectedItem) {
                            uiState.pendingDisSlot = slot;
                            ImGui::OpenPopup("Разобрать навсегда?###dis_confirm");
                        } else {
                            req.kind = CraftUiRequest::Kind::Disassemble;
                            req.slot = static_cast<std::uint8_t>(slot);
                        }
                    }

                    if (!canDis) ImGui::EndDisabled();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) &&
                        game::craft_cost_total(s.item) > 0u) {
                        std::uint32_t dLo[game::kCraftMaterials] = {};
                        std::uint32_t dHi[game::kCraftMaterials] = {};
                        disassemble_yield_range(s.item, dLo, dHi);
                        ImGui::BeginTooltip();
                        ImGui::TextColored(crt::kAmber, "Выход при разборе (~50%%):");
                        for (std::size_t i = 0; i < game::kCraftMaterials; ++i) {
                            if (dLo[i] == 0u && dHi[i] == 0u) continue;
                            if (dLo[i] == dHi[i])
                                ImGui::Text("%s: +%u", game::kCraftAxisNames[i], dLo[i]);
                            else
                                ImGui::Text("%s: +%u..%u", game::kCraftAxisNames[i], dLo[i], dHi[i]);
                        }
                        if (protectedItem) {
                            ImGui::Separator();
                            ImGui::TextColored(crt::kDanger,
                                               "Уникальная вещь — спросит подтверждение.");
                        }
                        ImGui::EndTooltip();
                    }
                }
                ImGui::EndTable();
            }

            if (uiState.pendingDisSlot >= 0 &&
                ImGui::BeginPopupModal("Разобрать навсегда?###dis_confirm", nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize)) {
                const int pSlot = uiState.pendingDisSlot;
                const game::ItemSlot& ps = inv.slots[pSlot];
                if (!game::item_valid(ps.item) || ps.count == 0) {
                    uiState.pendingDisSlot = -1;
                    ImGui::CloseCurrentPopup();
                    ImGui::EndPopup();
                } else {
                    const bool psGift = item_is_gift_of_seam(ps.item);
                    ImGui::Text("«%s» — 1 шт.", game::item_name(ps.item));
                    ImGui::TextDisabled("Обратной сборки из узлов не будет.");
                    std::uint32_t pLo[game::kCraftMaterials] = {};
                    std::uint32_t pHi[game::kCraftMaterials] = {};
                    disassemble_yield_range(ps.item, pLo, pHi);
                    ImGui::Separator();
                    ImGui::Text("Выход (~50%%):");
                    for (std::size_t i = 0; i < game::kCraftMaterials; ++i) {
                        if (pLo[i] == 0u && pHi[i] == 0u) continue;
                        if (pLo[i] == pHi[i])
                            ImGui::Text("  %s: +%u", game::kCraftAxisNames[i], pLo[i]);
                        else
                            ImGui::Text("  %s: +%u..%u", game::kCraftAxisNames[i], pLo[i], pHi[i]);
                    }
                    ImGui::Separator();
                    if (psGift)
                        ImGui::TextColored(crt::kDanger,
                                           "Дар Шва. Шва не отпускает своё дважды.");
                    else
                        ImGui::TextColored(crt::kDanger,
                                           "Записка сгорит целиком — с ней уйдёт и нить.");
                    if (ImGui::Button("Разобрать") &&
                        req.kind == CraftUiRequest::Kind::None) {
                        req.kind = CraftUiRequest::Kind::Disassemble;
                        req.slot = static_cast<std::uint8_t>(pSlot);
                        uiState.pendingDisSlot = -1;
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Отмена")) {
                        uiState.pendingDisSlot = -1;
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }
            }

            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    return req;
}

CraftUiRequest draw_crafting_window_ui(bool* p_open,
                                       const game::CraftingState& crafting,
                                       const game::Inventory& inv,
                                       const game::Equipped* eq,
                                       game::InteractId currentStation) {
    CraftUiRequest req;
    if (!p_open || !*p_open) return req;

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float maxW = std::max(320.0f, vp->WorkSize.x - 16.0f);
    const float maxH = std::max(260.0f, vp->WorkSize.y - 16.0f);
    const float initW = std::clamp(vp->WorkSize.x * 0.72f, std::min(560.0f, maxW), std::min(880.0f, maxW));
    const float initH = std::clamp(vp->WorkSize.y * 0.78f, std::min(420.0f, maxH), std::min(620.0f, maxH));
    ImGui::SetNextWindowPos(
        ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
               vp->WorkPos.y + vp->WorkSize.y * 0.5f),
        ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(initW, initH), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(420.0f, maxW), std::min(260.0f, maxH)),
                                        ImVec2(maxW, maxH));
    if (!ImGui::Begin("ВЕРСТАК И СБОРКА###craft_station_win", p_open)) {
        ImGui::End();
        return req;
    }
    req = draw_crafting_panel_ui(crafting, inv, eq, currentStation);
    ImGui::End();
    return req;
}

}
