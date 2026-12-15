#pragma once

#include <cstddef>
#include <cstdint>

#include "ecs/registry.h"

namespace giga {

namespace game {
class NpcPool;
struct SamosborState;
struct NeedsTick;
}

struct HudGas {
    std::uint16_t water = 0, gas = 0;
    bool valid = false;
};

struct HudContext {
    Registry* reg = nullptr;
    game::NpcPool* pool = nullptr;
    Entity player = entt::null;
    const game::SamosborState* samosbor = nullptr;
    const game::NeedsTick* needsTick = nullptr;
    HudGas gas;
    // В 3D плоский HUD рвёт стереопару — снимается целиком.
    bool stereo3d = false;
    bool hideCrosshair = false;
    std::uint64_t tick = 0;
    const char* interactPrompt = nullptr;
    const char* deedNote = nullptr;
    const char* speechLine = nullptr;
    const char* rumourLine = nullptr;
    bool sheltered = false;
    bool shelterValid = false;
    const char* keyInteract = "F";
    const char* keyInventory = "I";
    const char* keyJournal = "J";
    const char* keyRelief = "P";
    const char* keyMenu = "Esc";
    const char* activeObjective = nullptr;
    int floorNumber = 0;
    const char* floorName = nullptr;
    bool hasSeenInventory = false;
    bool hasSeenJournal = false;
};

enum class HudSlot : std::uint8_t { TopLeft, TopRight, BottomLeft, BottomRight, Center };

struct HudElement {
    const char* id;
    const char* label;
    HudSlot slot;
    bool on;
    void (*draw)(const HudContext&);
    bool (*live)(const HudContext&) = nullptr;
};

HudElement* hud_elements(std::size_t& count);
void hud_ui_draw(const HudContext& ctx);

}
