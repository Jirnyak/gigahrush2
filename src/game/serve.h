#pragma once

#include <cstdint>
#include <vector>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/demand.h"
#include "game/action_table.h"
#include "game/item_table.h"
#include "game/npc_pool.h"
#include "game/prop_table.h"
#include "game/room.h"
#include "world/level_stack.h"

namespace giga {
class World;
}

namespace giga::game {

class EventBus;

struct ServeTick {
    // тел держит открытое окно деяния
    std::uint32_t holding = 0;
    // деяний начато этим тиком
    std::uint32_t began = 0;
    // окон отдало ВСЁ (последний квант потока)
    std::uint32_t applied = 0;
    // деяний сорвано: тело ушло от дела (закон 5)
    std::uint32_t broke = 0;
    // тел стоит вне комнат: деяние недоступно ПО МЕСТУ
    std::uint32_t corridor = 0;
    // тел в комнате, которой нечего им дать
    std::uint32_t nothing = 0;
    // начато над ПРЕДМЕТОМ ИЗ ЯЩИКА (взят, запас упал)
    std::uint32_t consumed = 0;
    // начато над ПРЕДМЕТОМ СВОЕЙ СУМКИ (взят)
    std::uint32_t bag = 0;
    std::uint32_t puddles = 0;
    // чем именно начинали
    std::uint32_t byVerb[kVerbCount] = {};
    float reliefSum = 0.0f;
};

// Контекст шва: те же четыре вещи, что у любого прохода игрового слоя.
struct ServeCtx {
    Registry& reg;
    NpcPool& pool;
    // не const: расходуемая часть предложения падает
    FloorRooms& fr;
    // nullptr законен: деяние свершится, факт не поедет
    EventBus* bus = nullptr;
    std::uint64_t tick = 0;
    World* world = nullptr;
    std::vector<std::uint32_t>* excreted = nullptr;
};

// ПОЧЕМУ ДВЕРЬ ОТКАЗАЛА — значением, а не тишиной: человеку нужна строка
// («не хочется» и «здесь нечем» — разные ответы), прибору — счётчик.
enum class ServeRefusal : std::uint8_t {
    // окно открыто
    None = 0,
    // слот тела занят: окно идёт или ещё должно свой эффект
    Busy,
    // у глагола нет строки деяния (`kVerbAction`) — это данные
    NoRow,
    // предмета нет в своей сумке
    NoItem,
    // этому бару некуда расти; у облегчения — нечем облегчаться
    Full,
    // место этот глагол не даёт (коридор, пустая комната)
    NoPlace,
};

const char* serve_refusal_text(ServeRefusal r);

ServeRefusal serve_start(const ServeCtx& ctx, Entity e, NpcId id,
                         const vec3& pos, VerbId verb, ItemId item,
                         ServeTick& out,
                         ActionId namedAct = static_cast<ActionId>(kActionCount));

VerbId serve_item_verb(ItemId item);

float serve_flow_total(Registry& reg, const FloorRooms& fr, RoomId room,
                       LayerId layer, VerbId verb);

bool serve_begin(const ServeCtx& ctx, Entity e, NpcId id, const vec3& pos,
                 ServeTick& out);

bool serve_holding(const Registry& reg, Entity e, std::uint64_t tick);

}
