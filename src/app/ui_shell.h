#pragma once

#include <cstdint>

#include "game/economy.h"
#include "game/npc_pool.h"

namespace giga {

enum class AppScreen : std::uint8_t {
    Intro,    // титульная заставка; любая клавиша -> Menu
    Menu,     // стартовый экран (страницы в UiShell::menuPage)
    Playing,  // сим тикает, ввод у тела (если окно не открыто)
    Pause,    // Esc из игры: сим заморожен, поверх — страницы меню
    RunOver,  // выживших на слое не осталось: сводка RunLedger и перезапуск
};

enum class UiWindow : std::uint8_t {
    None = 0,
    Inventory,     // клеточная сетка ([inventory.md]); торговля — её deal-режим
    Conversation,  // меню взаимодействия с NPC ([conversation.md]) — сменило
                   // окно Vendor: торговец больше не окно, а опция «Торг»
    Craft,         // верстак — то же
    Elevator,      // меню кабины лифта
    Journal,
    Teller,
};

enum class DeathScreenCause : std::uint8_t {
    Unknown = 0,
    Attrition,
    World,
    Monster,
    Human,
    Resident,
    Samosbor,
};

inline const char* death_cause_label_ru(DeathScreenCause cause) {
    switch (cause) {
    case DeathScreenCause::Attrition: return "Истощение организма";
    case DeathScreenCause::World:     return "Гибель от среды сектора";
    case DeathScreenCause::Monster:   return "Растерзан тварью";
    case DeathScreenCause::Human:     return "Погиб в схватке";
    case DeathScreenCause::Resident:  return "Убит жильцом сектора";
    case DeathScreenCause::Samosbor:  return "Поглощён Самосбором";
    case DeathScreenCause::Unknown:   break;
    }
    return "Причина не установлена";
}

inline const char* death_mode_label_ru(game::DeathMode mode) {
    switch (mode) {
    case game::DeathMode::Reload:      return "Откат к сохранению";
    case game::DeathMode::Reincarnate: return "Переселение в соседа";
    case game::DeathMode::IronMan:     return "Одна жизнь";
    }
    return "Откат к сохранению";
}

struct DeathSummary {
    game::DeathMode mode = game::DeathMode::Reload;
    DeathScreenCause cause = DeathScreenCause::Unknown;
    std::int32_t floor = 0;
    std::int32_t deepestFloor = 0;
    std::uint32_t deepestBand = 0;
    std::int32_t accountRub = 0;
    std::uint32_t kills = 0;
    std::uint32_t playerDeaths = 0;
    std::int32_t containerTake = 0;
    std::uint64_t survivedTicks = 0;
    bool hasSavedRun = false;
    bool runDead = false;
    bool houseExtinct = false;
    bool canReincarnate = false;
    bool nextHostNeedsFloorSwitch = false;
    std::int32_t nextHostFloor = 0;
    game::NpcId prevNpcId = game::kInvalidNpc;
    game::NpcId nextHostId = game::kInvalidNpc;
    std::uint16_t nextHostFaction = 0;
    char prevName[64] = {};
    char nextHostName[64] = {};
    // Человеку под кнопкой отката: этаж, здоровье и повод записи снимка.
    char savedRunHint[128] = {};
};

enum class DeathScreenAction : std::uint8_t {
    None = 0,
    Reincarnate,
    ContinueFromSave,
    NewRun,
    MainMenu,
};

struct UiShell {
    AppScreen screen = AppScreen::Intro;
    UiWindow window = UiWindow::None;  // осмысленно только в Playing
    int menuPage = 0;  // 0 root, 1 load, 2 new-game, 3 settings (Menu и Pause)
    const char* settingsTab = nullptr; // одноразовый фокус вкладки настроек ("controls")
    DeathSummary death{};

    bool playing() const { return screen == AppScreen::Playing; }
    bool sim_frozen() const { return screen != AppScreen::Playing; }

    // Гейт ввода в ОДНОМ месте: пока правда была россыпью флагов, каждый
    // новый флаг должен был не забыть вписаться сюда сам.
    bool ui_owns_input() const {
        return screen != AppScreen::Playing || window != UiWindow::None;
    }

    // Одно окно за раз ПО ПОСТРОЕНИЮ: открытие нового закрывает старое,
    // повторное открытие того же — закрывает его (клавиша-тумблер).
    void toggle(UiWindow w) { window = (window == w) ? UiWindow::None : w; }
    void close_window() { window = UiWindow::None; }

    void enter_death_screen(const DeathSummary& summary) {
        death = summary;
        screen = AppScreen::RunOver;
        window = UiWindow::None;
        menuPage = 0;
        settingsTab = nullptr;
    }

    void enter_main_menu() {
        screen = AppScreen::Menu;
        window = UiWindow::None;
        menuPage = 0;
        settingsTab = nullptr;
    }

    void enter_playing() {
        screen = AppScreen::Playing;
        window = UiWindow::None;
        menuPage = 0;
        settingsTab = nullptr;
    }

    DeathScreenAction resolve_death_action(DeathScreenAction action) {
        if (screen != AppScreen::RunOver) return DeathScreenAction::None;
        switch (action) {
        case DeathScreenAction::Reincarnate:
            if (!death.canReincarnate || death.runDead)
                return DeathScreenAction::None;
            return DeathScreenAction::Reincarnate;
        case DeathScreenAction::ContinueFromSave:
            if (death.runDead || !death.hasSavedRun ||
                death.mode != game::DeathMode::Reload)
                return DeathScreenAction::None;
            return DeathScreenAction::ContinueFromSave;
        case DeathScreenAction::NewRun:
            return DeathScreenAction::NewRun;
        case DeathScreenAction::MainMenu:
            enter_main_menu();
            return DeathScreenAction::MainMenu;
        case DeathScreenAction::None:
            break;
        }
        return DeathScreenAction::None;
    }
};

DeathScreenAction draw_death_screen_ui(UiShell& shell,
                                       const char* statusLine = nullptr);

} // namespace giga
