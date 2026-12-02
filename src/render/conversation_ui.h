#pragma once

#include <cstddef>
#include <cstdint>

#include "game/conversation.h"
#include "game/dice.h"

namespace giga {

// Заявка окна: пустой id — ничего; wantClose — Esc/«уйти» мышью.
struct ConvUiRequest {
    const char* optionId = nullptr;
    bool wantClose = false;
};

// Межкадровое состояние — только курсор.
struct ConvUiState {
    int sel = 0;
};

// `header` — кто перед тобой («ЖИТЕЛЬ / ГРАЖДАНЕ»), `line` — последняя
// реплика (nullptr = ещё молчали), `options`/`n` — готовая проекция меню.
ConvUiRequest conversation_ui_draw(ConvUiState& st, const char* header,
                                   const char* line,
                                   const game::ConvOption* options,
                                   std::size_t n);

struct DiceUiRequest {
    bool roll = false;       // Enter в ходе игрока
    bool hold = false;       // T — стоп, ход партнёра
    bool surrender = false;  // Esc в живой партии — сдача (платная!)
    bool close = false;      // Enter/Esc по окончании
};

DiceUiRequest dice_ui_draw(const game::DiceGame& g, const char* header);

struct TellerUiRequest {
    bool depositAll = false;            // Enter / кнопка — вся наличка на счёт
    bool withdraw = false;              // T / кнопка — снять withdrawAmount монетами
    std::int32_t withdrawAmount = 1000; // сумма снятия для teller_withdraw_cash
    bool close = false;                 // Esc / кнопка — от стойки
};

TellerUiRequest teller_ui_draw(std::int64_t banked, std::int64_t cash,
                               const char* header);

} // namespace giga
