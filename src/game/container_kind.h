// Вид контейнера — словарь, который читают и ящики ([game/container.h]), и
// правила этажа модуля (`FloorSpec::crates`, [game/floor_spec.h]). Отдельный
// заголовок потому, что container.h включает floor_gen.h -> floor_spec.h, и
// enum в container.h давал бы правилам этажа цикл включений.
#pragma once

#include <cstdint>

namespace giga::game {

// What kind of container this is. Ordered by the value slice it may hold, which is
// also the order the generator weights them in.
enum class ContainerKind : std::uint8_t {
    // Corridors and lobbies. Bandages, water, a few rounds. Never a jackpot, at any
    // depth — the reference keeps public containers low at every tier on purpose.
    PublicBox = 0,
    // Inside a room. The ordinary find, and the bulk of what a floor yields.
    RoomStash,
    // Rarer, worth crossing a floor for. Where the depth band actually bites.
    Safe,
    // Ammo and a weapon. Which floors roll it is the MODULE's data
    // (`FloorSpec::crates`), not a branch on a floor kind.
    WeaponCrate,
    Count
};

} // namespace giga::game
