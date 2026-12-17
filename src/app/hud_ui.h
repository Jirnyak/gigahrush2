#pragma once
#include <cstddef>
#include <cstdint>
#include "ecs/registry.h"
namespace giga {
namespace game {
class NpcPool;
}
struct HudContext {
    Registry* reg = nullptr;
    game::NpcPool* pool = nullptr;
    Entity player = entt::null;
    // В 3D плоский HUD рвёт стереопару — снимается целиком.
    bool stereo3d = false;
    bool hideCrosshair = false;
    std::uint64_t tick = 0;
    const char* interactPrompt = nullptr;
    const char* deedNote = nullptr;
    const char* speechLine = nullptr;
    bool safeNoFlicker = false;
};
enum class HudSlot : std::uint8_t { SpeechFeed, BottomLeft, Center };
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
