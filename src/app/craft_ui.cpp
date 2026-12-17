#include "app/craft_ui.h"
#include "core/text.h"
#include "game/item_table.h"
#include "render/crt_style.h"
#include <imgui.h>
#include <algorithm>
#include <cfloat>
#include <cinttypes>
#include <cstdio>
#include <cstring>

namespace giga {

namespace {

std::size_t utf8_trim_incomplete(char* s, std::size_t len) noexcept {
    if (!s || len == 0u) return 0u;
    const unsigned char last = static_cast<unsigned char>(s[len - 1u]);
    if (last < 0x80u) return len;
    std::size_t i = len - 1u;
    while (i > 0u && (static_cast<unsigned char>(s[i]) & 0xC0u) == 0x80u) --i;
    const unsigned char lead = static_cast<unsigned char>(s[i]);
    std::size_t need = 0u;
    if ((lead & 0xE0u) == 0xC0u) need = 2u;
    else if ((lead & 0xF0u) == 0xE0u) need = 3u;
    else if ((lead & 0xF8u) == 0xF0u) need = 4u;
    if (need > 0u && len - i == need) return len;
    s[i] = '\0';
    return i;
}

const char* station_name(game::InteractId st) {
    return st == game::kNoInteract ? "Полевой (вручную)" : game::interact_def(st).prompt;
}

const char* station_short_badge(game::InteractId st) {
    if (st == game::kNoInteract) return "Полевой";
    if (st == game::interact_row("workbench")) return "Верстак";
    if (st == game::interact_row("lathe")) return "Токарный";
    if (st == game::interact_row("lab_bench")) return "Химстол";
    if (st == game::interact_row("terminal")) return "Терминал";
    return game::interact_def(st).prompt;
}

const char* station_floors_hint(game::InteractId st) {
    if (st == game::interact_row("workbench"))
        return "Хрущи, Падик, Котельная, Рынок, Вентбашня, Криосвод";
    if (st == game::interact_row("lathe"))
        return "Хрущи, Депо, Котельная, Рынок, Метро, Вентбашня, Криосвод";
    if (st == game::interact_row("lab_bench"))
        return "Падик, Спецархив, Гидропоника, Санчасть, Закрытый корпус, Криосвод";
    if (st == game::interact_row("terminal"))
        return "Терминалы на каждом этаже";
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
        case game::CraftFail::DisassemblyStation:    return "Здесь нельзя разобрать";
        case game::CraftFail::NoComposition:         return "Нельзя разобрать";
        case game::CraftFail::NotRepairable:         return "Чинить не нужно";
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

enum class CraftListScope : std::uint8_t {
    All = 0,
    ReadyNow,
    FieldOnly,
    ThisStation,
};

struct RecipeEntry {
    std::uint16_t row = 0;
    std::uint8_t fail = 0;
    std::uint8_t tier = 4;
    std::uint32_t missingUnits = 0;
    bool known = false;
    bool stationOk = false;
};

std::uint64_t hash_craft_view_key(const game::CraftingState& crafting,
                                  const game::Inventory& inv,
                                  game::InteractId station,
                                  CraftListScope scope,
                                  int categoryFilter,
                                  bool showUnknown,
                                  const char* filterText) noexcept {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&](std::uint64_t v) noexcept {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(static_cast<std::uint64_t>(station));
    mix(static_cast<std::uint64_t>(scope));
    mix(static_cast<std::uint64_t>(categoryFilter));
    mix(showUnknown ? 1ull : 0ull);
    for (std::uint32_t m : crafting.mat) mix(m);
    for (std::uint64_t w : crafting.known) mix(w);
    for (int i = 0; i < game::kInvSlots; ++i) {
        const game::ItemSlot& s = inv.slots[i];
        mix((static_cast<std::uint64_t>(game::item_row(s.item)) << 32) |
            (static_cast<std::uint64_t>(s.count) << 16) |
            static_cast<std::uint64_t>(s.charge));
    }
    if (filterText) {
        for (const char* p = filterText; *p != '\0'; ++p)
            mix(static_cast<unsigned char>(*p));
    }
    return h;
}

struct CraftUiState {
    int selectedRecipeId = 1;
    int craftQty = 1;
    char recipeFilter[64] = "";
    bool showUnknown = false;
    CraftListScope scope = CraftListScope::All;
    int categoryFilter = 0;
    int pendingDisSlot = -1;
    bool navScrollPending = false;
    bool keepSelectionAfterCraft = false;
    bool restoreScrollPending = false;
    float savedListScrollY = 0.0f;
    const game::CraftingState* lastCrafting = nullptr;
    game::InteractId lastStation = game::kNoInteract;
    std::uint32_t lastKnownCount = 0u;
    bool listCacheValid = false;
    std::uint64_t listCacheKey = 0u;
    int cachedCountAll = 0;
    int cachedCountReady = 0;
    int cachedCountField = 0;
    int cachedCountHere = 0;
    RecipeEntry cachedVisible[game::kCraftRecipeCount]{};
    int cachedVisibleCount = 0;
    bool batchCacheValid = false;
    std::uint64_t batchCacheKey = 0u;
    int batchCacheRecipeId = 0;
    BatchLimits cachedBatch{};

    void reset() {
        selectedRecipeId = 1;
        craftQty = 1;
        recipeFilter[0] = '\0';
        showUnknown = false;
        scope = CraftListScope::All;
        categoryFilter = 0;
        pendingDisSlot = -1;
        keepSelectionAfterCraft = false;
        restoreScrollPending = false;
        savedListScrollY = 0.0f;
        listCacheValid = false;
        batchCacheValid = false;
    }

    void sync(const game::CraftingState& crafting, game::InteractId station) {
        const std::uint32_t knownCount = game::craft_known_count(crafting);
        if (lastCrafting != &crafting || knownCount < lastKnownCount) {
            reset();
        } else if (lastStation != station) {
            craftQty = 1;
            keepSelectionAfterCraft = false;
            listCacheValid = false;
            batchCacheValid = false;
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
    ImGui::SameLine();
    ImGui::TextColored(crt::kPhosphor, "[%s]", station_short_badge(currentStation));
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
                                    : std::clamp(avail.x * 0.44f, std::min(240.0f, avail.x * 0.46f),
                                                 std::min(420.0f, avail.x * 0.48f));
            const float leftH = stacked ? std::clamp(avail.y * 0.42f, 140.0f, 240.0f) : 0.0f;
            ImGui::BeginChild("RecipeListPane", ImVec2(leftW, leftH), true);
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##filter", "Поиск схемы...", uiState.recipeFilter, sizeof(uiState.recipeFilter));

            const std::uint64_t viewKey = hash_craft_view_key(
                crafting, inv, currentStation, uiState.scope,
                uiState.categoryFilter, uiState.showUnknown, uiState.recipeFilter);
            if (!uiState.listCacheValid || uiState.listCacheKey != viewKey) {
                uiState.listCacheValid = true;
                uiState.listCacheKey = viewKey;
                uiState.cachedCountAll = 0;
                uiState.cachedCountReady = 0;
                uiState.cachedCountField = 0;
                uiState.cachedCountHere = 0;
                uiState.cachedVisibleCount = 0;
                for (const game::ItemId id : game::item_rows()) {
                    const bool isKnown = game::craft_known(crafting, id);
                    if (!uiState.showUnknown && !isKnown) continue;
                    if (uiState.recipeFilter[0] != '\0' &&
                        !text_contains(game::item_name(id), uiState.recipeFilter))
                        continue;
                    if (!recipe_in_category(id, uiState.categoryFilter)) continue;

                    ++uiState.cachedCountAll;
                    const game::CraftRecipe& rec = game::craft_recipe(id);
                    const bool isField = (rec.station == game::kNoInteract);
                    if (isField) ++uiState.cachedCountField;
                    const bool stOk = game::craft_station_ok(rec.station, currentStation);
                    if (stOk) ++uiState.cachedCountHere;
                    const game::CraftFail fail = game::craft_check(crafting, inv, id, currentStation);
                    if (isKnown && fail == game::CraftFail::None) ++uiState.cachedCountReady;

                    if (uiState.scope == CraftListScope::ReadyNow && fail != game::CraftFail::None)
                        continue;
                    if (uiState.scope == CraftListScope::FieldOnly && !isField)
                        continue;
                    if (uiState.scope == CraftListScope::ThisStation && !stOk)
                        continue;

                    std::uint32_t missArr[game::kCraftMaterials] = {};
                    std::uint32_t missSum = 0u;
                    if (isKnown && fail == game::CraftFail::InsufficientMaterials) {
                        game::craft_missing(crafting, id, missArr);
                        for (std::size_t m = 0; m < game::kCraftMaterials; ++m)
                            missSum += missArr[m];
                    }

                    std::uint8_t tier = 4u;
                    if (!isKnown) {
                        tier = 4u;
                    } else if (fail == game::CraftFail::None) {
                        tier = 0u;
                    } else if (stOk && fail == game::CraftFail::InsufficientMaterials) {
                        tier = 1u;
                    } else if (fail == game::CraftFail::InventoryFull) {
                        tier = 2u;
                    } else {
                        tier = 3u;
                    }

                    RecipeEntry& e = uiState.cachedVisible[uiState.cachedVisibleCount++];
                    e.row = game::item_row(id);
                    e.fail = static_cast<std::uint8_t>(fail);
                    e.tier = tier;
                    e.missingUnits = missSum;
                    e.known = isKnown;
                    e.stationOk = stOk;
                }
                std::stable_sort(uiState.cachedVisible,
                                 uiState.cachedVisible + uiState.cachedVisibleCount,
                                 [](const RecipeEntry& a, const RecipeEntry& b) {
                                     if (a.tier != b.tier) return a.tier < b.tier;
                                     if (a.tier == 1u && a.missingUnits != b.missingUnits)
                                         return a.missingUnits < b.missingUnits;
                                     return a.row < b.row;
                                 });
            }
            const int countAll = uiState.cachedCountAll;
            const int countReady = uiState.cachedCountReady;
            const int countField = uiState.cachedCountField;
            const int countHere = uiState.cachedCountHere;

    {
        const ImGuiStyle& st = ImGui::GetStyle();
        const float maxRowX = ImGui::GetWindowContentRegionMax().x;
        auto scope_pill = [&](const char* lbl, CraftListScope sc, bool first, const ImVec4& col) {
            const float bw = ImGui::CalcTextSize(lbl).x + st.FramePadding.x * 2.0f;
            if (!first) {
                const float prevRight =
                    ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
                if (prevRight + st.ItemSpacing.x + bw <= maxRowX)
                    ImGui::SameLine();
            }
            const bool active = (uiState.scope == sc);
            if (active) {
                ImGui::PushStyleColor(ImGuiCol_Button, crt::kTextSelectedBg);
                ImGui::PushStyleColor(ImGuiCol_Text, col);
            }
            if (ImGui::SmallButton(lbl)) {
                uiState.scope = sc;
                uiState.keepSelectionAfterCraft = false;
            }
            if (active) ImGui::PopStyleColor(2);
        };
        char readyLbl[80], fieldLbl[80], hereLbl[80], allLbl[64];
        std::snprintf(readyLbl, sizeof readyLbl, "Можно сейчас (%d)", countReady);
        std::snprintf(fieldLbl, sizeof fieldLbl, "Полевое (%d)", countField);
        std::snprintf(hereLbl, sizeof hereLbl, "Этот станок (%d)", countHere);
        std::snprintf(allLbl, sizeof allLbl, "Все (%d)", countAll);
        scope_pill(readyLbl, CraftListScope::ReadyNow, true, crt::kPhosphor);
        scope_pill(fieldLbl, CraftListScope::FieldOnly, false, crt::kPhosphor);
        scope_pill(hereLbl, CraftListScope::ThisStation, false, crt::kAmber);
        scope_pill(allLbl, CraftListScope::All, false, crt::kText);
    }

    ImGui::Checkbox("Показать неизученные", &uiState.showUnknown);

    for (int f = 0; f < kCategoryFilterCount; ++f) {
        if (f > 0) {
            const float btnW = ImGui::CalcTextSize(kCategoryFilters[f].label).x +
                               ImGui::GetStyle().FramePadding.x * 2.0f;
            const float prevRight =
                ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
            if (prevRight + ImGui::GetStyle().ItemSpacing.x + btnW <=
                ImGui::GetWindowContentRegionMax().x)
                ImGui::SameLine();
        }
        const bool catActive = (uiState.categoryFilter == f);
        if (catActive) ImGui::PushStyleColor(ImGuiCol_Button, crt::kTextSelectedBg);
        if (ImGui::SmallButton(kCategoryFilters[f].label)) {
            uiState.categoryFilter = f;
            uiState.keepSelectionAfterCraft = false;
        }
        if (catActive) ImGui::PopStyleColor();
    }

            ImGui::Separator();
            const float stateColW = std::max({
                ImGui::CalcTextSize("ГОТОВО").x,
                ImGui::CalcTextSize("Полевой").x,
                ImGui::CalcTextSize("Токарный").x,
                ImGui::CalcTextSize("Терминал").x,
                ImGui::CalcTextSize("-999 узл.").x,
            }) + ImGui::GetStyle().CellPadding.x * 2.0f + 4.0f;

            if (ImGui::BeginTable("##Recipes", 2,
                                  ImGuiTableFlags_ScrollY |
                                      ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_SizingStretchProp,
                                  ImVec2(-FLT_MIN, -FLT_MIN))) {
                ImGui::TableSetupColumn("##name", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                ImGui::TableSetupColumn("##state", ImGuiTableColumnFlags_WidthFixed, stateColW);

                const RecipeEntry* visible = uiState.cachedVisible;
                const int visibleCount = uiState.cachedVisibleCount;

                if (uiState.restoreScrollPending && !uiState.navScrollPending) {
                    ImGui::SetScrollY(std::min(uiState.savedListScrollY, ImGui::GetScrollMaxY()));
                    uiState.restoreScrollPending = false;
                }

                if (visibleCount > 0) {
                    bool selPresent = false;
                    for (int k = 0; k < visibleCount; ++k) {
                        if (static_cast<int>(visible[k].row) == uiState.selectedRecipeId) {
                            selPresent = true;
                            break;
                        }
                    }
                    if (!selPresent && !uiState.keepSelectionAfterCraft) {
                        uiState.selectedRecipeId = static_cast<int>(visible[0].row);
                        uiState.craftQty = 1;
                    }
                }

                if (!ImGui::IsAnyItemActive() && visibleCount > 0) {
                    const bool navDown =
                        (ImGui::IsKeyPressed(ImGuiKey_DownArrow, false) ||
                         ImGui::IsKeyPressed(ImGuiKey_S, false) ||
                         ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, false));
                    const bool navUp =
                        (ImGui::IsKeyPressed(ImGuiKey_UpArrow, false) ||
                         ImGui::IsKeyPressed(ImGuiKey_W, false) ||
                         ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp, false));
                    if (navDown || navUp) {
                        const int dir = navDown ? 1 : -1;
                        int pos = -1;
                        for (int k = 0; k < visibleCount; ++k) {
                            if (static_cast<int>(visible[k].row) == uiState.selectedRecipeId) {
                                pos = k;
                                break;
                            }
                        }
                        pos = pos < 0 ? (navDown ? 0 : visibleCount - 1)
                                      : (pos + dir + visibleCount) % visibleCount;
                        uiState.selectedRecipeId = static_cast<int>(visible[pos].row);
                        uiState.craftQty = 1;
                        uiState.keepSelectionAfterCraft = false;
                        uiState.navScrollPending = true;
                    }
                }

                for (int k = 0; k < visibleCount; ++k) {
                    const RecipeEntry& entry = visible[k];
                    const std::uint16_t row = entry.row;
                    const game::ItemId id = game::item_of_row(row);
                    const bool isKnown = entry.known;
                    const game::CraftFail fail = static_cast<game::CraftFail>(entry.fail);
                    const game::CraftRecipe& rec = game::craft_recipe(id);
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
                        uiState.keepSelectionAfterCraft = false;
                        if (uiState.selectedRecipeId != static_cast<int>(row)) {
                            uiState.selectedRecipeId = static_cast<int>(row);
                            uiState.craftQty = 1;
                        }
                    }
                    if (isSelected) {
                        ImGui::SetItemDefaultFocus();
                        if (uiState.navScrollPending) ImGui::SetScrollHereY(0.4f);
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::BeginTooltip();
                        ImGui::TextColored(entry.stationOk ? crt::kPhosphor : crt::kAmber,
                                           "Станция: %s%s", station_short_badge(rec.station),
                                           entry.stationOk ? " (подходит)" : " (нужен другой станок)");
                        if (isKnown && fail == game::CraftFail::InsufficientMaterials) {
                            std::uint32_t miss[game::kCraftMaterials] = {};
                            game::craft_missing(crafting, id, miss);
                            ImGui::Separator();
                            ImGui::TextColored(crt::kDanger, "Не хватает:");
                            for (std::size_t m = 0; m < game::kCraftMaterials; ++m) {
                                if (miss[m] > 0u)
                                    ImGui::TextColored(crt::kDanger, "  %s: -%u",
                                                       game::kCraftAxisNames[m], miss[m]);
                            }
                        } else if (fail == game::CraftFail::None) {
                            ImGui::TextColored(crt::kPhosphor, "Можно собрать прямо сейчас");
                        }
                        ImGui::EndTooltip();
                    }
                    const ImVec2 afterSel = ImGui::GetCursorPos();

                    ImGui::SetCursorPos(cellStart);
                    const ImVec4 nameCol =
                        !isKnown ? crt::kMuted
                                 : (fail == game::CraftFail::None ? crt::kPhosphor : crt::kText);
                    ImGui::PushStyleColor(ImGuiCol_Text, nameCol);
                    ImGui::PushTextWrapPos(cellStart.x + colW);
                    ImGui::TextUnformatted(name);
                    ImGui::PopTextWrapPos();
                    ImGui::PopStyleColor();
                    ImGui::SetCursorPos(afterSel);

                    ImGui::TableSetColumnIndex(1);
                    char stateBuf[96];
                    ImVec4 stateCol = crt::kPhosphorDim;
                    if (!isKnown) {
                        std::snprintf(stateBuf, sizeof stateBuf, "СКРЫТ");
                        stateCol = crt::kMuted;
                    } else if (fail == game::CraftFail::None) {
                        std::snprintf(stateBuf, sizeof stateBuf, "ГОТОВО");
                        stateCol = crt::kPhosphor;
                    } else if (fail == game::CraftFail::StationMismatch) {
                        std::snprintf(stateBuf, sizeof stateBuf, "%s",
                                      station_short_badge(rec.station));
                        stateCol = crt::kMuted;
                    } else if (fail == game::CraftFail::InventoryFull) {
                        std::snprintf(stateBuf, sizeof stateBuf, "СУМКА");
                        stateCol = crt::kDanger;
                    } else {
                        std::snprintf(stateBuf, sizeof stateBuf, "-%u узл.",
                                      static_cast<std::uint32_t>(entry.missingUnits));
                        stateCol = entry.missingUnits <= 2u ? crt::kAmber : crt::kPhosphorDim;
                    }
                    ImGui::TextColored(stateCol, "%s", stateBuf);
                }
                uiState.navScrollPending = false;
                if (visibleCount == 0) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextDisabled(
                        "%s",
                        uiState.scope == CraftListScope::ReadyNow
                            ? "Сейчас нет схем, готовых к сборке"
                            : (uiState.scope == CraftListScope::FieldOnly
                                   ? "Полевых схем по этому фильтру нет"
                                   : (uiState.scope == CraftListScope::ThisStation
                                          ? "Для этого станка схем нет"
                                          : "Схемы не найдены")));
                }
                uiState.savedListScrollY = ImGui::GetScrollY();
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
                    ImGui::TextColored(crt::kPhosphor, "Станция: [%s] · рядом",
                                       station_short_badge(rec.station));
                } else {
                    ImGui::TextColored(crt::kMuted, "Станция: [%s] · нужен другой станок",
                                       station_short_badge(rec.station));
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
                if (!uiState.batchCacheValid || uiState.batchCacheKey != viewKey ||
                    uiState.batchCacheRecipeId != uiState.selectedRecipeId) {
                    uiState.batchCacheValid = true;
                    uiState.batchCacheKey = viewKey;
                    uiState.batchCacheRecipeId = uiState.selectedRecipeId;
                    uiState.cachedBatch = batch_limits(crafting, inv, id, checkResult);
                }
                const BatchLimits& lim = uiState.cachedBatch;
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

                ImGui::Text("Нужные узлы:");
                int matRows = 0;
                char missSummary[256] = {};
                std::size_t missPos = 0u;
                for (std::size_t i = 0; i < game::kCraftMaterials; ++i) {
                    if (cost[i] == 0) continue;
                    ++matRows;
                    const std::uint64_t need =
                        static_cast<std::uint64_t>(cost[i]) * static_cast<std::uint64_t>(qty);
                    const std::uint64_t have = static_cast<std::uint64_t>(crafting.mat[i]);
                    if (need > have && missPos + 4u < sizeof missSummary) {
                        const int w = std::snprintf(
                            missSummary + missPos, sizeof missSummary - missPos,
                            "%s%s -%" PRIu64, missPos > 0u ? ", " : "",
                            game::kCraftAxisNames[i], need - have);
                        if (w > 0) {
                            const std::size_t step = static_cast<std::size_t>(w);
                            if (step >= sizeof missSummary - missPos) {
                                missPos = utf8_trim_incomplete(
                                    missSummary, sizeof missSummary - 1u);
                            } else {
                                missPos += step;
                            }
                        }
                    }
                }
                if (missPos > 0u) {
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextColored(crt::kDanger, "Не хватает: %s", missSummary);
                    ImGui::PopTextWrapPos();
                }
                if (matRows == 0) {
                    ImGui::TextDisabled("Узлы не нужны");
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
                if (maxBatch > 0 && uiState.craftQty > maxBatch) uiState.craftQty = maxBatch;
                if (ImGui::SmallButton("×1")) uiState.craftQty = 1;
                ImGui::SameLine();
                ImGui::BeginDisabled(maxBatch < 2);
                if (ImGui::SmallButton("×5") && maxBatch >= 2)
                    uiState.craftQty = std::min(5, maxBatch);
                ImGui::EndDisabled();
                ImGui::SameLine();
                ImGui::BeginDisabled(maxBatch < 6);
                if (ImGui::SmallButton("×10") && maxBatch >= 6)
                    uiState.craftQty = std::min(10, maxBatch);
                ImGui::EndDisabled();
                ImGui::SameLine();
                char maxLbl[64];
                std::snprintf(maxLbl, sizeof maxLbl, "Все (%d)", std::max(1, maxBatch));
                ImGui::BeginDisabled(maxBatch <= 0);
                if (ImGui::SmallButton(maxLbl) && maxBatch > 0) uiState.craftQty = maxBatch;
                ImGui::EndDisabled();
                if (maxBatch > 0) {
                    if (lim.byBag < lim.byMats)
                        ImGui::SetItemTooltip("Больше не влезет в сумку");
                    else if (lim.limitAxis < game::kCraftMaterials)
                        ImGui::SetItemTooltip("Не хватает узла: %s",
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

                char craftLbl[64];
                std::snprintf(craftLbl, sizeof craftLbl,
                              qty > 1 ? "Собрать ×%d" : "Собрать", qty);
                const bool keyActivate =
                    !ImGui::IsAnyItemActive() &&
                    (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                     ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
                const float primaryW = std::min(
                    detailW,
                    std::max(136.0f, ImGui::CalcTextSize(craftLbl).x +
                                         ImGui::GetStyle().FramePadding.x * 2.0f + 24.0f));
                if ((ImGui::Button(craftLbl, ImVec2(primaryW, 32.0f)) &&
                     req.kind == CraftUiRequest::Kind::None) ||
                    (keyActivate && canCraft && req.kind == CraftUiRequest::Kind::None)) {
                    req.kind = CraftUiRequest::Kind::Craft;
                    req.recipeId = game::item_row(id);
                    req.count = static_cast<std::uint8_t>(qty);
                    uiState.keepSelectionAfterCraft = true;
                    uiState.restoreScrollPending = true;
                }
                if (!canCraft) {
                    ImGui::EndDisabled();
                    if (detailW >= 340.0f) ImGui::SameLine();
                    ImGui::PushTextWrapPos(0.0f);
                    ImGui::TextColored(crt::kDanger, "%s", craft_fail_ru(batchResult));
                    ImGui::PopTextWrapPos();
                } else if (maxBatch > 1) {
                    char allNowLbl[80];
                    std::snprintf(allNowLbl, sizeof allNowLbl, "Собрать все (×%d)", maxBatch);
                    const float allNowW =
                        ImGui::CalcTextSize(allNowLbl).x +
                        ImGui::GetStyle().FramePadding.x * 2.0f + 16.0f;
                    if (primaryW + ImGui::GetStyle().ItemSpacing.x + allNowW <= detailW)
                        ImGui::SameLine();
                    if (ImGui::Button(allNowLbl, ImVec2(std::min(detailW, allNowW), 32.0f)) &&
                        req.kind == CraftUiRequest::Kind::None) {
                        req.kind = CraftUiRequest::Kind::Craft;
                        req.recipeId = game::item_row(id);
                        req.count = static_cast<std::uint8_t>(maxBatch);
                        uiState.keepSelectionAfterCraft = true;
                        uiState.restoreScrollPending = true;
                    }
                }
            } else {
                ImGui::TextDisabled("Выберите схему из списка слева.");
            }
            ImGui::EndChild();

            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Разбор")) {
            ImGui::TextWrapped("Разбирает вещи из сумки на узлы и возвращает половину стоимости.");
            if (!game::interact_disassembles(currentStation)) {
                ImGui::TextColored(crt::kDanger,
                                   "Здесь нечем разбирать: подойдите к верстаку, токарному, химстолу или терминалу.");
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
                const ImGuiStyle& disSt = ImGui::GetStyle();
                const float disBtnColW = std::min(
                    tblW * 0.32f,
                    ImGui::CalcTextSize("Разобрать").x + disSt.FramePadding.x * 2.0f +
                        disSt.CellPadding.x * 2.0f + 8.0f);
                ImGui::TableSetupColumn("№", ImGuiTableColumnFlags_WidthFixed,
                                        std::min(44.0f, tblW * 0.08f));
                ImGui::TableSetupColumn("Предмет", ImGuiTableColumnFlags_WidthStretch, 1.0f);
                ImGui::TableSetupColumn("Штук", ImGuiTableColumnFlags_WidthFixed,
                                        std::min(64.0f, tblW * 0.10f));
                ImGui::TableSetupColumn("Цена", ImGuiTableColumnFlags_WidthFixed,
                                        std::min(92.0f, tblW * 0.14f));
                ImGui::TableSetupColumn("Действие", ImGuiTableColumnFlags_WidthFixed,
                                        disBtnColW);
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

                    char btnId[48];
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
                        ImGui::TextColored(crt::kAmber, "Выход с разбора:");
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
                                               "Редкая вещь: перед разбором попросит подтвердить.");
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
                    ImGui::Text("«%s», 1 шт.", game::item_name(ps.item));
                    ImGui::TextDisabled("Узлы обратно в целую вещь не сложатся.");
                    std::uint32_t pLo[game::kCraftMaterials] = {};
                    std::uint32_t pHi[game::kCraftMaterials] = {};
                    disassemble_yield_range(ps.item, pLo, pHi);
                    ImGui::Separator();
                    ImGui::Text("Получите узлы:");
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
                                           "Записка сгорит целиком, а с ней и нить.");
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
    if (!ImGui::IsAnyItemActive() && !ImGui::GetIO().WantTextInput &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
         ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
        *p_open = false;
    }
    ImGui::End();
    return req;
}

}
