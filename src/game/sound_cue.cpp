#include "game/sound_cue.h"

#include "core/tick.h"
#include "ecs/components.h"
#include "game/action.h"
#include "game/combat.h"
#include "game/noise.h"
#include "game/sound_cue_table.h"

namespace giga::game {

namespace {

bool is_carried_cue(SoundRow r) noexcept {
    switch (r) {
    case SoundRow::Shot:
    case SoundRow::Shot762x39:
    case SoundRow::Shot762x54r:
    case SoundRow::ShotShell:
    case SoundRow::ShotDoublebarrel:
    case SoundRow::ShotSmg:
    case SoundRow::ShotPlasma:
    case SoundRow::ShotGauss:
    case SoundRow::ShotEnergyHeavy:
    case SoundRow::MagOut:
    case SoundRow::MagIn:
    case SoundRow::Bolt:
    case SoundRow::DryFire:
    case SoundRow::PumpRack:
    case SoundRow::MagOutAk:
    case SoundRow::MagInAk:
    case SoundRow::BoltAk:
    case SoundRow::MechAk:
    case SoundRow::MagOutPm:
    case SoundRow::MagInPm:
    case SoundRow::BoltPm:
    case SoundRow::MechPm:
    case SoundRow::Pouch:
    case SoundRow::Eat:
    case SoundRow::Drink:
    case SoundRow::MedBandage:
    case SoundRow::GasmaskBreath:
    case SoundRow::GasCough:
    case SoundRow::PlayerHurt:
    case SoundRow::Scream:
    case SoundRow::StepCloth:
    case SoundRow::CorpseSearch:
    case SoundRow::PsiWhisper:
        return true;
    default:
        return false;
    }
}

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
    if (!noise.quiet()) {
        for (Noise& n : noise.slot) {
            if (n.id == 0u || n.layer != layer || n.actor == kNoiseAnonActor) continue;
            if (!is_carried_cue(static_cast<SoundRow>(n.sound))) continue;
            const Entity e = static_cast<Entity>(n.actor - 1u);
            if (!reg.valid(e)) continue;
            const auto* tr = reg.try_get<const Transform>(e);
            if (!tr || tr->layer != layer) continue;
            n.x = tr->pos.x;
            n.y = tr->pos.y;
            n.z = tr->pos.z;
        }
    }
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
            const std::uint16_t want = cue_item(begin, end, item_row(w.item));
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
