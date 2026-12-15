#version 450

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;
    vec4 fog;
    vec4 torus;
} pc;

#define GIGA_VOLUMETRIC_GRID_BINDINGS
#include "volumetric_fog.glsl"

layout(location = 0) in vec3 vColor;
layout(location = 1) in vec2 vMisc; // x свечение, y альфа
layout(location = 2) in vec2 vUv;
layout(location = 3) in vec3 vWorldPos;
layout(location = 0) out vec4 outColor;

void main() {
    float r = length(vUv);
    float disc = 1.0 - smoothstep(0.55, 1.0, r);
    float alpha = vMisc.y * disc;
    if (alpha < 0.004) discard;

    const float kSphereAvg = 0.25;
    vec3 albedo = pow(vColor, vec3(kGamma));
    vec3 irr, bounce;
    dressing_light_with_bounce(vWorldPos, vec3(0.0), 0.0, albedo, pc.torus.x,
                               pc.fog.w, irr, bounce);
    vec3 lit = albedo * (bounce + irr * kSphereAvg + vMisc.x);
    lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y, gl_FragCoord.xy,
                       pc.torus.z, pc.torus.x, pc.fog.w);
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               pc.torus.z, pc.torus.w, pc.fog.w),
                    alpha);
}
