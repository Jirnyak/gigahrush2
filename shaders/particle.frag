#version 450
#extension GL_GOOGLE_include_directive : require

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

const float kParticleNearFade = 0.35; // м — плавный спад альфы у лица (0 жёстких квадратов в упор)

void main() {
    float r = length(vUv);
    float isHot = step(0.25, vMisc.x);
    float edgeLo = mix(0.45, 0.15, isHot);
    float disc = 1.0 - smoothstep(edgeLo, 1.0, r);
    float alpha = vMisc.y * disc;
    vec3 toCam = wrap_nearest(vWorldPos - pc.camPos.xyz, pc.torus.x);
    alpha *= smoothstep(0.0, kParticleNearFade, length(toCam));
    if (alpha < 0.004) discard;

    vec3 albedo = safe_pow3(vColor, kGamma);
    vec3 irr, bounce;
    dressing_light_with_bounce(vWorldPos, vec3(0.0), 0.0, albedo, pc.torus.x,
                               pc.fog.w, irr, bounce);
    float hotCore = isHot * (1.0 - smoothstep(0.0, 0.55, r));
    vec3 hotTint = mix(albedo, vec3(1.0, 0.94, 0.80), hotCore * 0.72);
    vec3 lit = albedo * (bounce + irr * kSphereAvg)
             + hotTint * (vMisc.x * (1.0 + 1.15 * hotCore));
    lit = eye_transmit(lit, vWorldPos, pc.camPos.xyz, pc.fog.y, gl_FragCoord.xy,
                       pc.torus.z, pc.torus.x, pc.fog.w);
    outColor = vec4(eye_encode(lit, vWorldPos, pc.camPos.xyz, pc.fog.x, pc.fog.y,
                               pc.torus.z, pc.torus.w, pc.fog.w),
                    alpha);
}
