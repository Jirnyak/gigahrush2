#pragma once

#include <cmath>

#include "core/math.h"
#include "sim/anchor.h"

namespace giga {

struct JointTurn {
    vec3 axis{0.0f, 0.0f, 0.0f};
    // рад до края размаха; за краем меньше нуля
    float left = 0.0f;
};

inline quat joint_mid(const quat& parent, const quat& rest) { return quat_mul(parent, rest); }

inline JointTurn joint_turn(const quat& q, const quat& mid, float bend) {
    const quat d = quat_mul(q, quat_conj(mid));
    const vec3 v{d.x, d.y, d.z};
    const float s = length(v);
    if (!(s > 1e-6f)) return {vec3{0.0f, 0.0f, 0.0f}, bend};
    // d и −d — один поворот: без знака w край сработал бы на длинной дуге
    return {v * (std::copysign(1.0f, d.w) / s), bend - 2.0f * std::atan2(s, std::fabs(d.w))};
}

// edge — cos(bend / 2): скалярное кватернионов дешевле угла, а сустав почти всегда внутри размаха
inline bool joint_inside(const quat& q, const quat& mid, float edge) {
    return std::fabs(quat_dot(q, mid)) >= edge;
}

inline quat joint_to_edge(const quat& q, const quat& mid, float bend, float edge) {
    if (joint_inside(q, mid, edge)) return q;
    const JointTurn t = joint_turn(q, mid, bend);
    return quat_normalize(quat_mul(quat_about(t.axis, std::fmin(t.left, 0.0f)), q));
}

// Кратчайшая дуга между двумя позами широкого сустава идёт сквозь запретную зону; дуга через сторону середины — нет
inline vec3 joint_gap(const quat& from, const quat& to, const quat& mid) {
    const quat dq = quat_mul(to, quat_conj(from));
    return quat_dot(from, mid) * quat_dot(to, mid) < 0.0f ? turn_arc(quat{-dq.x, -dq.y, -dq.z, -dq.w})
                                                          : turn_arc(dq);
}

// Импульс края: к концу шага h часть не выйдет за край; stop — уже накопленный за шаг
inline float joint_stop(const JointTurn& t, const vec3& rel, float ii, float stop, float h) {
    return std::fmax(0.0f, stop + (dot(rel, t.axis) - std::fmax(t.left, 0.0f) / h) / ii);
}

}
