#pragma once
#include <cstddef>
#include <cstdint>
#include "core/math.h"
#include "ecs/registry.h"
namespace giga {
namespace game {
class NpcPool;
}
struct CameraMatrices;
inline constexpr std::size_t kHudNoteCap = 8;
inline constexpr std::size_t kHudNoteTextCap = 256;
struct HudNote {
    Entity anchor = entt::null;
    std::uint32_t key = 0;
    std::uint64_t until = 0;
    char text[kHudNoteTextCap] = {};
};
struct HudNotes {
    HudNote note[kHudNoteCap];
};
struct HudPin {
    vec3 at{0.0f, 0.0f, 0.0f};
    const char* text = nullptr;
};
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
    const CameraMatrices* cam = nullptr;
    const HudPin* pins = nullptr;
    std::size_t pinCount = 0;
};
enum class HudSlot : std::uint8_t { BottomLeft, Center, Anchor };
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
