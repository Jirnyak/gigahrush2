#pragma once

#include <cstdint>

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

struct UiShell {
    AppScreen screen = AppScreen::Intro;
    UiWindow window = UiWindow::None;  // осмысленно только в Playing
    int menuPage = 0;  // 0 root, 1 load, 2 new-game, 3 settings (Menu и Pause)
    const char* settingsTab = nullptr; // одноразовый фокус вкладки настроек ("controls")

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
};

} // namespace giga
