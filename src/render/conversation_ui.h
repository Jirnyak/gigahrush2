#pragma once

#include <cstddef>
#include <cstdint>

#include "game/conversation.h"

namespace giga {

struct ConvUiRequest {
    int option = -1;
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

struct TellerUiRequest {
    // Enter / кнопка — вся наличка на счёт
    bool depositAll = false;
    // T / кнопка — снять withdrawAmount монетами
    bool withdraw = false;
    // сумма снятия для teller_withdraw_cash
    std::int32_t withdrawAmount = 1000;
    // Esc / кнопка — от стойки
    bool close = false;
};

TellerUiRequest teller_ui_draw(std::int64_t banked, std::int64_t cash,
                               const char* header);

}
