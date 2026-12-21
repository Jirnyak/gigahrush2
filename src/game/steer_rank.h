#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

enum class SteerFail : std::uint8_t {
    // шаг есть
    None = 0,
    // маршрута нет: другая компонента связности либо цель в толще
    NoRoute,
    // единственный шаг — вдоль гравитации: ступенька и есть выход
    StepUp,
    // шаг есть, но пеленга нет (см. kSteerMinBearing2)
    NoBearing,
    // шаг есть, но за ним обрыв, падение с которого ранит
    Edge,
};

// Ноль — «заявки нет», сильнее — больше: занулённый или битый байт не станет бегством
enum class SteerRank : std::uint8_t {
    // заявки нет
    None = 0,
    // прогулка: слабейший заявитель, за ним никого
    Walk,
    // СЛУХ: идти на услышанное — слабее зрения ПО ПОСТРОЕНИЮ
    Noise,
    // погоня моба за жертвой (зрение)
    Chase,
    Errand,
    // наряд
    Patrol,
    Fight,
    // бегство от опасности: сильнейший
    Flee,
    Count
};
constexpr std::size_t kSteerRankCount = static_cast<std::size_t>(SteerRank::Count);

}
