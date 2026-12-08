#version 450

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;
    vec4 fog;
    vec4 torus;
} pc;

#define GIGA_VOLUMETRIC_GRID_BINDINGS
#include "volumetric_fog.glsl"

layout(location = 1) in vec3 vWorldPos;
layout(location = 0) out vec4 outColor;

void main() {
    const vec3 cable = vec3(0.16, 0.14, 0.12);
    const float kCylinderAvg = 0.318; // 1/π
    vec3 irr = dressing_light(vWorldPos, vec3(0.0), 0.0, pc.torus.x);
    vec3 lit = pow(cable, vec3(kGamma)) *
               (hemi_ambient(vec3(0.0), pc.fog.w) + irr * kCylinderAvg);
    lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y, gl_FragCoord.xy,
                       pc.torus.z);
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               pc.torus.z, pc.torus.w),
                    1.0);
}
