#version 450
#extension GL_GOOGLE_include_directive : require
#include "volumetric_fog.glsl"
#include "material_surface.glsl"

struct Pt {
    vec4 cur;
    vec4 prev;
};
layout(std430, set = 0, binding = 0) readonly buffer Points { Pt p[]; } pb;
layout(std430, set = 0, binding = 1) readonly buffer Elems { vec4 e[]; } el;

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
layout(location = 2) out vec3 vNormal;
layout(location = 3) flat out vec3 vColor;
layout(location = 4) out vec2 vUv;
layout(location = 5) flat out uint vMat;

const int W = 8;
const int H = 4;

vec3 nearest_image(vec3 p, vec3 cam, float per) {
    vec3 d = p - cam;
    return cam + d - per * floor(d / per + 0.5);
}

void main() {
    uint sheet = uint(gl_InstanceIndex);
    uint v = uint(gl_VertexIndex);
    uint quad = v / 6u;
    uint corner = v % 6u;
    uint qr = quad / uint(W - 1);
    uint qc = quad % uint(W - 1);
    uint base = pc.clothPointBase + sheet * uint(W * H);

    if (el.e[pc.wireElemCount + sheet].z < 0.5) {
        gl_Position = vec4(1e9, 1e9, 1e9, 1.0);
        vWorldPos = vec3(0.0);
        vNormal = vec3(0.0, 0.0, 1.0);
        vColor = vec3(0.0);
        vUv = vec2(0.0);
        vMat = 0u;
        return;
    }

    uint rr = qr + ((corner == 2u || corner == 4u || corner == 5u) ? 1u : 0u);
    uint cc = qc + ((corner == 1u || corner == 2u || corner == 4u) ? 1u : 0u);
    vec3 p = pb.p[base + rr * uint(W) + cc].cur.xyz;

    vec3 anchor0 = pb.p[base].cur.xyz;
    vec3 shift = nearest_image(anchor0, pc.camPos.xyz, pc.torus.x) - anchor0;
    vec3 world = p + shift;

    uint cL = cc > 0u ? cc - 1u : 0u;
    uint cR = cc + 1u < uint(W) ? cc + 1u : uint(W - 1);
    uint rU = rr > 0u ? rr - 1u : 0u;
    uint rD = rr + 1u < uint(H) ? rr + 1u : uint(H - 1);
    vec3 pL = pb.p[base + rr * uint(W) + cL].cur.xyz;
    vec3 pR = pb.p[base + rr * uint(W) + cR].cur.xyz;
    vec3 pU = pb.p[base + rU * uint(W) + cc].cur.xyz;
    vec3 pD = pb.p[base + rD * uint(W) + cc].cur.xyz;
    vNormal = safe_normalize(cross(pR - pL, pD - pU), vec3(0.0, 0.0, 1.0));

    uint matId = min(uint(el.e[pc.wireElemCount + sheet].z) - 1u, kMatSurfaceCount - 1u);
    gl_Position = pc.viewProj * vec4(world, 1.0);
    vWorldPos = world;
    vColor = kMatAlbedo[matId];
    vUv = vec2(float(cc) / float(W - 1), float(rr) / float(H - 1));
    vMat = matId;
}
