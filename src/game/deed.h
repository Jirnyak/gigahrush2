#pragma once

#include <cstdint>

#include "core/math.h"
#include "ecs/registry.h"
#include "game/event_bus.h"
#include "game/object_ref.h"

namespace giga::game {

enum class DeedRefusal : std::uint8_t {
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
    // объект дальше досягаемости тела или за стеной
    Far,
    // объект не на якоре или не ведёт ни к чему
    Dead,
    // в объёме вещества стоит тело
    Body,
    // условие замка объекта ложно
    Locked,
    // в принимающий инвентарь не легло ничего
    NoRoom,
    // тело идёт: занятие сорвал бы следующий же тик хода
    Moving,
};

const char* deed_refusal_text(DeedRefusal r);

void deed_publish(EventBus& bus, const Deed& what, Entity actor, const vec3& pos,
                  std::uint64_t tick, std::uint32_t value, std::uint8_t flags = 0);
inline void deed_publish(EventBus& bus, const Deed& what, Entity actor, const vec3& pos,
                         std::uint64_t tick) {
    if (what.verb >= kVerbCount) return;
    deed_publish(bus, what, actor, pos, tick, kVerbXp[what.verb]);
}

}
