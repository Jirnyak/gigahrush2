#pragma once

#include <cstddef>
#include <cstdint>

namespace giga::game {

enum class SteerFail : std::uint8_t {
    None = 0,    // шаг есть
    NoRoute,     // маршрута нет: другая компонента связности либо цель в толще
    StepUp,      // единственный шаг — вдоль гравитации: ступенька и есть выход
    NoBearing,   // шаг есть, но пеленга нет (см. kSteerMinBearing2)
    Edge,        // шаг есть, но за ним обрыв, падение с которого ранит
};

// Ноль — «заявки нет», сильнее — больше: занулённый или битый байт не станет бегством
enum class SteerRank : std::uint8_t {
    None = 0,  // заявки нет
    Walk,      // прогулка: слабейший заявитель, за ним никого
    Noise,     // СЛУХ: идти на услышанное — слабее зрения ПО ПОСТРОЕНИЮ
    Chase,     // погоня моба за жертвой (зрение)
    Errand,
    Patrol,    // наряд
    Fight,
    Flee,      // бегство от опасности: сильнейший
    Count
};
constexpr std::size_t kSteerRankCount = static_cast<std::size_t>(SteerRank::Count);

}
