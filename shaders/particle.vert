#version 450
#extension GL_GOOGLE_include_directive : require
#include "volumetric_fog.glsl"

struct Pt {
    vec4 cur;
    vec4 prev;
};
layout(std430, set = 0, binding = 0) readonly buffer Points { Pt p[]; } pb;
// Aux bank: [pid*3+0] colorSize, [pid*3+1] phys, [pid*3+2] meta(lifeTotal).
layout(std430, set = 0, binding = 4) readonly buffer Aux { vec4 a[]; } ax;

// LOCKSTEP with gpu::kParticlePointBase (render/verlet_pass.h).
const uint kParticleBase = 1048576u;

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 camPos;
    vec4 fog;
    vec4 torus;
    uint clothPointBase;
    uint wireElemCount;
    uint pad0;
    uint pad1;
} pc;

layout(location = 0) flat out vec3 vColor;
layout(location = 1) flat out vec4 vMisc;
layout(location = 2) out vec2 vUv;
layout(location = 3) out vec3 vWorldPos;
layout(location = 4) flat out uint vKind;
layout(location = 5) flat out vec3 vRight;
layout(location = 6) flat out vec3 vUp;

vec3 nearest_image(vec3 p, vec3 cam, float per) {
    vec3 d = p - cam;
    return cam + d - per * floor(d / per + 0.5);
}

void main() {
    uint id = uint(gl_VertexIndex) / 6u;
    uint corner = uint(gl_VertexIndex) % 6u;
    uint i = kParticleBase + id;

    float life = pb.p[i].prev.w;
    if (life <= 0.0) {
        gl_Position = vec4(1e9, 1e9, 1e9, 1.0);
        vColor = vec3(0.0);
        vMisc = vec4(0.0);
        vUv = vec2(0.0);
        vWorldPos = vec3(0.0);
        vKind = 0u;
        vRight = vec3(1.0, 0.0, 0.0);
        vUp = vec3(0.0, 0.0, 1.0);
        return;
    }

    vec4 colorSize = ax.a[id * 3u + 0u];
    vec4 phys = ax.a[id * 3u + 1u];
    vec3 curPos = pb.p[i].cur.xyz;
    vec3 prevPos = pb.p[i].prev.xyz;
    vec3 centre = nearest_image(curPos, pc.camPos.xyz, pc.torus.x);
    float halfEdge = colorSize.w * 0.5;
    float em = emissive_of_byte(phys.w);

    float lifeTotal = max(ax.a[id * 3u + 2u].x, 1e-3);
    float lifeFrac = clamp(life / lifeTotal, 0.0, 1.0);
    float age = 1.0 - lifeFrac;

    uint ph = hash_u32(id * 0x9e3779b9u + 1u);
    float seed = float(ph >> 8u) * (1.0 / 16777216.0);

    bool isSpark = em > 0.25;
    bool isBlood = !isSpark && phys.z <= 0.01 && colorSize.r > 0.25
                && colorSize.g < 0.08 && colorSize.b < 0.08;
    bool isDust = !isSpark && !isBlood && phys.x < 0.6 && phys.z <= 0.01;
    uint kind = isSpark ? 1u : (isBlood ? 2u : (isDust ? 0u : 3u));

    vec3 viewDir = safe_normalize(centre - pc.camPos.xyz, vec3(0.0, 1.0, 0.0));
    vec3 upRef = abs(viewDir.z) > 0.99 ? vec3(1.0, 0.0, 0.0)
                                       : vec3(0.0, 0.0, 1.0);
    vec3 rightDir = safe_normalize(cross(viewDir, upRef), vec3(1.0, 0.0, 0.0));
    vec3 upDir = safe_normalize(cross(rightDir, viewDir), vec3(0.0, 0.0, 1.0));

    vec2 c = corner == 0u || corner == 3u ? vec2(-1.0, -1.0)
             : corner == 1u              ? vec2(1.0, -1.0)
             : corner == 5u              ? vec2(-1.0, 1.0)
                                         : vec2(1.0, 1.0);

    float halfW = halfEdge;
    float halfL = halfEdge;
    vec3 axisX = rightDir;
    vec3 axisY = upDir;
    float alpha = clamp(lifeFrac / 0.33, 0.0, 1.0);

    if (isSpark) {
        vec3 stepVel = wrap_nearest(curPos - prevPos, pc.torus.x);
        vec3 projVel = stepVel - viewDir * dot(stepVel, viewDir);
        float pLen = length(projVel);
        halfW = halfEdge * 0.22;
        if (pLen > 1e-4) {
            axisY = projVel * (1.0 / pLen);
            axisX = safe_normalize(cross(viewDir, axisY), rightDir);
            halfL = clamp(pLen * 1.8, halfEdge * 0.50, halfEdge * 2.60);
        } else {
            halfL = halfEdge * 0.50;
        }
        alpha = clamp(lifeFrac / 0.40, 0.0, 1.0);
    } else if (isBlood) {
        vec3 stepVel = wrap_nearest(curPos - prevPos, pc.torus.x);
        float speed = length(stepVel) * 60.0;
        vec3 projVel = stepVel - viewDir * dot(stepVel, viewDir);
        float pLen = length(projVel);
        if (speed > 1.2 && pLen > 1e-4) {
            axisY = projVel * (1.0 / pLen);
            axisX = safe_normalize(cross(viewDir, axisY), rightDir);
            float stretch = clamp((speed - 1.2) * 0.25, 0.0, 1.0);
            halfW = halfEdge * mix(0.55, 0.30, stretch);
            halfL = clamp(halfEdge * (0.65 + speed * 0.32), halfW, halfEdge * 2.40);
        } else {
            halfW = halfEdge * 0.48;
            halfL = halfEdge * 0.48;
        }
        alpha = clamp(lifeFrac / 0.28, 0.0, 1.0);
    } else if (isDust) {
        float ang = seed * 6.2831853;
        float ca = cos(ang);
        float sa = sin(ang);
        axisX = rightDir * ca + upDir * sa;
        axisY = -rightDir * sa + upDir * ca;
        float expand = 0.72 + age * 1.15;
        halfW = halfEdge * expand;
        halfL = halfEdge * expand;
        float fadeIn = smoothstep(0.0, 0.08, age);
        alpha = clamp(fadeIn * lifeFrac * lifeFrac * 0.76, 0.0, 0.76);
    }

    vec3 world = centre + axisX * (c.x * halfW) + axisY * (c.y * halfL);
    gl_Position = pc.viewProj * vec4(world, 1.0);

    vColor = colorSize.rgb;
    vMisc = vec4(em, alpha, lifeFrac, seed);
    vUv = c;
    vWorldPos = world;
    vKind = kind;
    vRight = axisX;
    vUp = axisY;
}
