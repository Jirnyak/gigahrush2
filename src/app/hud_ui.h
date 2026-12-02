#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"

namespace giga {

namespace game {
class NpcPool;
struct StatusSet;
struct SamosborState;
struct NeedsTick;
}

struct HudGas {
    std::uint16_t water = 0, gas = 0;
    bool valid = false;
};

// Всё, что элементы читают. Указатели — на живые объекты кадра; nullptr
// законен (элемент молчит), чтобы харнессы без части систем не падали.
struct HudContext {
    Registry* reg = nullptr;
    game::NpcPool* pool = nullptr;
    Entity player = entt::null;
    const game::StatusSet* status = nullptr;
    const game::SamosborState* samosbor = nullptr;
    const game::NeedsTick* needsTick = nullptr;
    HudGas gas;
    // 3D-режим: плоское стекло худа рисуется ОДИН раз поверх обеих картинок и
    // ломает стереопару — в 3D его снимают целиком ([main.cpp]).
    bool stereo3d = false;
    std::uint64_t tick = 0;
    const char* interactPrompt = nullptr;
    const char* deedNote = nullptr;
    // Подслушанная реплика и проверяемый слух ближайшего NPC — живой канал
    // мира на стекле (не только под дебаг-панелью F1). nullptr = тишина.
    const char* speechLine = nullptr;
    const char* speechSit = nullptr;
    const char* rumourLine = nullptr;
};

// Углы стекла. Center — прицел и алерты; остальное прижато к краям.
enum class HudSlot : std::uint8_t { TopLeft, BottomLeft, BottomRight, Center };

struct HudElement {
    const char* id;    // стабильный ключ: файл настроек и тумблер
    const char* label; // подпись тумблера в Settings → Interface
    HudSlot slot;
    bool on;           // состояние тумблера; настройки приложения, не сейв
    void (*draw)(const HudContext&);
    bool (*live)(const HudContext&) = nullptr;
};

// Таблица элементов — для отрисовки И для страницы настроек (она рисует по
// строке-тумблеру на элемент, не зная, что элементы вообще существуют).
HudElement* hud_elements(std::size_t& count);

// Нарисовать включённые элементы, сгруппированные по слотам. Зовётся только
// в AppScreen::Playing — пауза показывает меню, заставка ничего.
void hud_ui_draw(const HudContext& ctx);

} // namespace giga
