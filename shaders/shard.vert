#version 450
#extension GL_GOOGLE_include_directive : require
#include "volumetric_fog.glsl"

struct Pt {
    vec4 cur;
    vec4 prev;
};
layout(std430, set = 0, binding = 0) readonly buffer Points { Pt p[]; } pb;
layout(std430, set = 0, binding = 1) readonly buffer Elems { vec4 e[]; } el;

const uint kShardBase = 1048576u - 2048u;
const uint kShardElem = 131072u - 1024u;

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

layout(location = 1) out vec3 vWorldPos;
layout(location = 2) flat out vec3 vColor;
layout(location = 3) flat out vec3 vNormal;
layout(location = 4) out vec2 vLocal;
layout(location = 5) flat out float vSeed;

vec3 nearest_image(vec3 p, vec3 cam, float per) {
    vec3 d = p - cam;
    return cam + d - per * floor(d / per + 0.5);
}

void main() {
    uint slot = uint(gl_InstanceIndex);
    uint corner = uint(gl_VertexIndex) % 6u;
    uint base = kShardBase + slot * 2u;
    vec4 elem = el.e[kShardElem + slot];

    float life = pb.p[base].prev.w;
    if (life <= 0.0 || elem.z < 0.5) {
        gl_Position = vec4(1e9, 1e9, 1e9, 1.0);
        vWorldPos = vec3(0.0);
        vColor = vec3(0.0);
        vNormal = vec3(0.0, 0.0, 1.0);
        vLocal = vec2(0.0);
        vSeed = 0.0;
        return;
    }

    float per = pc.torus.x;
    vec3 p0 = pb.p[base].cur.xyz;
    vec3 p1 = pb.p[base + 1u].cur.xyz;
    vec3 shift = nearest_image(p0, pc.camPos.xyz, per) - p0;
    vec3 w0 = p0 + shift;
    vec3 w1 = p1 + shift;

    vec3 mid = (w0 + w1) * 0.5;
    vec3 axisDir = safe_normalize(w1 - w0, vec3(1.0, 0.0, 0.0));

    uint h0 = hash_u32(slot * 0x9e3779b9u + 1u);
    uint h1 = hash_u32(h0 ^ 0x85ebca6bu);
    float sRoll = float(h0 & 0xFFFFu) * (6.2831853 / 65536.0);
    float sWidth = 0.30 + float((h0 >> 16u) & 255u) * (0.28 / 255.0);
    float sShiftA = -0.35 + float((h0 >> 24u) & 255u) * (0.70 / 255.0);
    float sShiftB = -0.35 + float(h1 & 255u) * (0.70 / 255.0);
    float sScale = 0.72 + float((h1 >> 8u) & 255u) * (0.42 / 255.0);
    float sSeed = float((h1 >> 16u) & 0xFFFFu) * (1.0 / 65536.0);

    uint h2 = hash_u32(h1 ^ 0x517cc1b7u);
    vec3 kFreq = vec3(float(int((h2 >> 4u) & 15u) - 8),
                      float(int((h2 >> 8u) & 15u) - 8),
                      float(int((h2 >> 12u) & 15u) - 8));
    float roll = sRoll + dot(p0, kFreq) * (6.2831853 * 16.0 / kTorusMeters);

    float sg = axisDir.z >= 0.0 ? 1.0 : -1.0;
    float onbA = -1.0 / (sg + axisDir.z);
    float onbB = axisDir.x * axisDir.y * onbA;
    vec3 u0 = vec3(1.0 + sg * axisDir.x * axisDir.x * onbA, sg * onbB, -sg * axisDir.x);
    vec3 v0 = vec3(onbB, sg + axisDir.y * axisDir.y * onbA, -axisDir.y);
    vec3 sideDir = safe_normalize(u0 * cos(roll) + v0 * sin(roll), u0);
    vec3 faceN = safe_normalize(cross(axisDir, sideDir), vec3(0.0, 0.0, 1.0));

    float halfL = elem.x * 0.5 * sScale;
    float halfW = elem.x * sWidth * sScale;

    vec2 loc = corner == 0u || corner == 3u ? vec2(-1.0, 0.0)
               : corner == 1u              ? vec2(sShiftA, 1.0)
               : corner == 5u              ? vec2(sShiftB, -1.0)
                                           : vec2(1.0, 0.0);
    float camSide = dot(faceN, pc.camPos.xyz - mid) >= 0.0 ? 1.0 : -1.0;
    vec3 world = mid + axisDir * (loc.x * halfL) + sideDir * (loc.y * halfW)
               + faceN * (camSide * 0.002);

    gl_Position = pc.viewProj * vec4(world, 1.0);
    vWorldPos = world;
    vNormal = faceN;
    vLocal = loc;
    vSeed = sSeed;
    uint rgb = floatBitsToUint(elem.y);
    vColor = vec3(float(rgb & 0xFFu), float((rgb >> 8u) & 0xFFu),
                  float((rgb >> 16u) & 0xFFu)) / 255.0;
}
