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
layout(location = 2) in vec3 vNormal;
layout(location = 0) out vec4 outColor;

void main() {
    const vec3 canvas = vec3(0.26, 0.23, 0.18);
    vec3 N = normalize(vNormal);
    vec3 irr = dressing_light(vWorldPos, N, 1.0, pc.torus.x);
    vec3 lit = canvas * (pc.fog.w + irr);
    outColor = vec4(mix(lit, vec3(0.0), vFog), 1.0);
}
