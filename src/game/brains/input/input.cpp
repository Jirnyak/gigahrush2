#include "game/brains/input/input.h"

#include <cstdint>

#include "core/math.h"

namespace giga::game {

namespace {

// Четверть тора 256 м: точка взгляда ближе половины тора, ближайший образ однозначен
constexpr float kLookReachM = 64.0f;

// (1e-4)²: короче — дрожь стика в мёртвой зоне, а не замысел
constexpr float kWishMin2 = 1e-8f;

}

void input_think(BrainCtx& c, BrainSelf& s) {
    if (s.command == nullptr) return;
    const PlayerCommand& cmd = *s.command;
    if (dot(cmd.look, cmd.look) > 0.0f)
        brain_aim(c, s, s.body.eye + cmd.look * kLookReachM, false);
    const std::uint8_t hands = static_cast<std::uint8_t>(
        (has_button(cmd.buttons, Button::HandL) ? 1u : 0u) |
        (has_button(cmd.buttons, Button::HandR) ? 2u : 0u) |
        (has_button(cmd.buttons, Button::ThrowBag) ? 4u : 0u));
    if (hands != 0) brain_hands(c, s, hands);
    if (cmd.act.verb < kVerbCount) {
        claim_act(s.claim, cmd.act);
    } else if (brain_serving(c, s) >= kVerbCount) {
        for (int h = 0; h < 2; ++h) {
            const BrainHand hand = brain_hand(c, s, h == 1);
            if (hand.verb != HandVerb::Shoot || hand.busy || hand.charge != 0 || !hand.spare)
                continue;
            claim_act(s.claim, deed_reload(h == 1));
            break;
        }
    }

    if (!(dot(cmd.wish, cmd.wish) > kWishMin2)) {
        brain_go(c, s, SteerRank::Walk, go_hold());
        return;
    }
    // Занятие прерывает заявка сильнее дела: тело с вводом уходит с него своим ходом
    const SteerRank rank = brain_serving(c, s) < kVerbCount ? SteerRank::Patrol : SteerRank::Walk;
    brain_go(c, s, rank,
             go_thrust(cmd.wish, has_button(cmd.buttons, Button::Run) ? s.body.run : s.body.speed));
}

}
