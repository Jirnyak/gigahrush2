#include "game/brains/input/input.h"

#include <cstdint>

#include "core/math.h"

namespace giga::game {

namespace {

// Четверть тора 256 м: точка взгляда ближе половины тора, ближайший образ однозначен
constexpr float kLookReachM = 64.0f;

// (1e-4)²: короче — дрожь стика в мёртвой зоне, а не замысел
constexpr float kWishMin2 = 1e-8f;

struct FillPick {
    std::uint8_t cell = kBagNone;
    std::uint32_t charge = 0;
    std::uint32_t limit = 0;
};

// Самая пустая по доле, а не первая неполная: горящий свет неполон всегда и перехватывал бы клавишу
void fill_offer(FillPick& best, std::uint8_t cell, std::uint32_t charge, std::uint32_t limit) {
    if (best.cell == kBagNone || charge * best.limit < best.charge * limit)
        best = FillPick{cell, charge, limit};
}

std::uint8_t fill_cell(const BrainCtx& c, const BrainSelf& s) {
    FillPick best;
    std::uint8_t dry = kBagNone;
    for (int h = 0; h < 2; ++h) {
        const BrainHand hand = brain_hand(c, s, h);
        if (hand.charge >= hand.limit) continue;
        if (hand.spare)
            fill_offer(best, hand.cell, hand.charge, hand.limit);
        else if (dry == kBagNone)
            dry = hand.cell;
    }
    if (best.cell != kBagNone) return best.cell;
    for (int i = 0; i < kInvSlots; ++i) {
        const BrainBag b = brain_bag(c, s, i);
        if (b.worn == EquipSlot::None || b.charge >= b.limit) continue;
        if (b.spare)
            fill_offer(best, static_cast<std::uint8_t>(i), b.charge, b.limit);
        else if (dry == kBagNone)
            dry = static_cast<std::uint8_t>(i);
    }
    return best.cell != kBagNone ? best.cell : dry;
}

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
    } else if (has_button(cmd.buttons, Button::Fill)) {
        if (const std::uint8_t cell = fill_cell(c, s); cell != kBagNone)
            claim_act(s.claim, deed_fill(cell));
    } else if (brain_serving(c, s) >= kVerbCount) {
        for (int h = 0; h < 2; ++h) {
            const BrainHand hand = brain_hand(c, s, h == 1);
            if (hand.verb != HandVerb::Shoot || hand.busy || hand.charge != 0 || !hand.spare)
                continue;
            claim_act(s.claim, deed_fill(hand.cell));
            break;
        }
    }

    if (!(dot(cmd.wish, cmd.wish) > kWishMin2)) {
        brain_go(c, s, SteerRank::Walk, go_hold());
        return;
    }
    brain_go(c, s, SteerRank::Walk,
             go_thrust(cmd.wish, has_button(cmd.buttons, Button::Run) ? s.body.run : s.body.speed));
}

}
