#include "game/sound_cue.h"

#include "core/tick.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/combat.h"
#include "game/noise.h"
#include "game/sound_cue_table.h"

namespace giga::game {

namespace {

std::uint64_t cue_elapsed(const SoundCue& cue, std::uint16_t durTicks) {
    const std::uint32_t at = ms_to_ticks(cue.atMs);
    if (cue.from == CueFrom::Start) return at + 1u;
    return at < durTicks ? durTicks - at : 0u;
}

std::uint16_t cue_item(std::uint16_t begin, std::uint16_t end, std::uint16_t itemRow) {
    if (itemRow == 0u) return 0u;
    for (std::uint16_t i = begin; i < end; ++i)
        if (kSoundCues[i].itemRow == itemRow) return itemRow;
    return 0u;
}

}

std::uint32_t sound_cue_step(Registry& reg, LayerId layer, std::uint64_t tick,
                             NoiseField& noise) {
    std::uint32_t published = 0;
    auto view = reg.view<const Acting, const Transform>(entt::exclude<Dead, Corpse>);
    for (auto e : view) {
        const Transform& tr = view.get<const Transform>(e);
        if (tr.layer != layer) continue;
        for (const ActWindow& w : view.get<const Acting>(e).slot) {
            if (w.durTicks == 0 || w.action >= kSoundCueActions) continue;
            const std::uint64_t el = act_elapsed(w, tick);
            if (el == 0u || el > w.durTicks) continue;
            const std::uint16_t begin = kSoundCueBegin[w.action];
            const std::uint16_t end = kSoundCueBegin[w.action + 1u];
            if (begin == end) continue;
            const ItemId item = act_item(w);
            std::uint16_t want = cue_item(begin, end, item_row(item));
            if (want == 0u) want = cue_item(begin, end, item_row(item_charge_fill(item)));
            for (std::uint16_t i = begin; i < end; ++i) {
                const SoundCue& cue = kSoundCues[i];
                if (cue.itemRow != want || cue_elapsed(cue, w.durTicks) != el) continue;
                if (noise_publish(noise, layer, tr.pos, sound_noise(cue.sound),
                                  noise_actor_token(static_cast<std::uint32_t>(
                                      entt::to_integral(e)))) != 0u)
                    ++published;
            }
        }
    }
    return published;
}

}
