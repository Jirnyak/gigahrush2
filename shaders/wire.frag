#version 450

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;
    vec4 fog;
    vec4 torus;
} pc;

#define GIGA_VOLUMETRIC_GRID_BINDINGS
#include "volumetric_fog.glsl"

layout(location = 0) in float vFog;
layout(location = 1) in vec3 vWorldPos;
layout(location = 0) out vec4 outColor;

void main() {
    const vec3 cable = vec3(0.16, 0.14, 0.12);
    const float kCylinderAvg = 0.318; // 1/π
    vec3 irr = dressing_light(vWorldPos, vec3(0.0), 0.0, pc.torus.x);
    vec3 lit = cable * (pc.fog.w + irr * kCylinderAvg);
    outColor = vec4(mix(lit, vec3(0.0), vFog), 1.0);
}
