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
layout(location = 2) flat out vec3 vColor;
layout(location = 3) out vec3 vTangent;
layout(location = 4) out float vAcross;
layout(location = 5) flat out uint vMat;

const float kHalfWidth = 0.022;

vec3 nearest_image(vec3 p, vec3 cam, float per) {
    vec3 d = p - cam;
    return cam + d - per * floor(d / per + 0.5);
}

void main() {
    uint chain = uint(gl_InstanceIndex);
    uint s = uint(gl_VertexIndex) / 6u;
    uint corner = uint(gl_VertexIndex) % 6u;
    uint base = chain * 8u;

    if (el.e[chain].z < 0.5) {
        gl_Position = vec4(1e9, 1e9, 1e9, 1.0);
        vWorldPos = vec3(0.0);
        vColor = vec3(0.0);
        vTangent = vec3(0.0, 0.0, 1.0);
        vAcross = 0.0;
        vMat = 0u;
        return;
    }

    vec3 p0 = pb.p[base + s].cur.xyz;
    vec3 p1 = pb.p[base + s + 1u].cur.xyz;

    float per = pc.torus.x;
    vec3 anchor0 = pb.p[base].cur.xyz;
    vec3 shift = nearest_image(anchor0, pc.camPos.xyz, per) - anchor0;
    vec3 w0 = p0 + shift;
    vec3 w1 = p1 + shift;

    vec3 mid = (w0 + w1) * 0.5;
    vec3 viewDir = safe_normalize(mid - pc.camPos.xyz, vec3(0.0, 0.0, 1.0));
    vec3 tangent = safe_normalize(w1 - w0, vec3(0.0, 0.0, 1.0));
    vec3 perpFallback = abs(tangent.z) < 0.9 ? vec3(0.0, 0.0, 1.0)
                                             : vec3(1.0, 0.0, 0.0);
    vec3 sideDir = safe_normalize(cross(tangent, viewDir),
                                  safe_normalize(cross(tangent, perpFallback),
                                                 vec3(1.0, 0.0, 0.0)));
    vec3 side = sideDir * kHalfWidth;

    bool negSide = corner == 0u || corner == 3u || corner == 5u;
    vec3 world = corner == 0u || corner == 3u ? w0 - side
                 : corner == 1u              ? w0 + side
                 : corner == 5u              ? w1 - side
                                             : w1 + side;

    uint matId = min(uint(el.e[chain].z) - 1u, kMatSurfaceCount - 1u);
    gl_Position = pc.viewProj * vec4(world, 1.0);
    vWorldPos = world;
    vColor = kMatAlbedo[matId];
    vTangent = tangent;
    vAcross = negSide ? -1.0 : 1.0;
    vMat = matId;
}
