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
layout(location = 2) in vec3 vNormal;
layout(location = 0) out vec4 outColor;

void main() {
    const vec3 canvas = vec3(0.26, 0.23, 0.18);
    vec3 N = normalize(vNormal);
    vec3 irr = dressing_light(vWorldPos, N, 1.0, pc.torus.x);
    vec3 facing = faceforward(N, vWorldPos - pc.camPos.xyz, N);
    vec3 lit = pow(canvas, vec3(kGamma)) * (hemi_ambient(facing, pc.fog.w) + irr);
    lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y, gl_FragCoord.xy,
                       pc.torus.z);
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               pc.torus.z, pc.torus.w),
                    1.0);
}
