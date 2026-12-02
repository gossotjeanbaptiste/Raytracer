// GLSL sources of the viewport: main pass (Phong, textures, shadows, reflections) and depth passes.
#include "editor/viewport_internal.hpp"

namespace Editor::ViewportDetail {
    const char *VERTEX_SHADER = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec3 aLocal;
layout(location = 3) in vec3 aLocalNormal;
uniform mat4 uViewProj;
uniform mat4 uModel;      // animation: rest pose -> current position (identity when still)
uniform mat3 uModelNormal;
uniform int uUsePre;      // mirror pass: positions reflected by uPre, shading stays at the original place
uniform mat4 uPre;
uniform int uUseClip;
uniform vec4 uClipPlane;
out vec3 vPos;
out vec3 vNormal;
out vec3 vLocal;
out vec3 vLocalNormal;
void main()
{
    vec4 world = uModel * vec4(aPos, 1.0);
    vPos = world.xyz;
    vNormal = uModelNormal * aNormal;
    vLocal = aLocal;          // material space moves with the object
    vLocalNormal = aLocalNormal;
    if (uUsePre == 1)
        gl_Position = uViewProj * (uPre * world);
    else
        gl_Position = uViewProj * world;
    gl_ClipDistance[0] = uUseClip == 1 ? dot(world, uClipPlane) : 1.0;
}
)";

    // Same lighting and textures as the raytracer (ported from lights/phong.cpp,
    // materials/texture.cpp and materials/materialprimitive.cpp), plus the shadows and
    // reflections of the quality mode.
    const char *FRAGMENT_SHADER = R"(#version 330 core
in vec3 vPos;
in vec3 vNormal;
in vec3 vLocal;
in vec3 vLocalNormal;
out vec4 fragColor;
uniform vec4 uColor;
uniform int uUnlit;
uniform vec3 uEye;
uniform float uSpecular;
uniform float uShininess;
uniform vec3 uAmbient;
uniform int uDirCount;
uniform vec3 uDirDir[8];
uniform vec3 uDirColor[8];
uniform int uPointCount;
uniform vec3 uPointPos[8];
uniform vec3 uPointColor[8];
// Textures
uniform int uTexture;        // 0 none, 1 chessboard, 2 perlin, 3 image
uniform vec3 uColorB;
uniform float uTexScale;
uniform int uMapping;        // 0 planar, 1 spherical, 2 cylindrical
uniform float uUvScale;
uniform vec3 uPivot;
uniform mat3 uMatNormal;
uniform int uHasNormalMap;
uniform float uNormalStrength;
uniform sampler2D uImage;
uniform sampler2D uNormalMap;
uniform sampler2D uPermTex;  // Perlin permutation table (256 x 1)
// Shadows (quality mode)
uniform int uDirShadowCount;
uniform mat4 uDirMat[8];
uniform float uDirTexel[8];
uniform int uPointShadowCount;
uniform float uPointFar[8];
uniform float uPointTexel;   // size of a texel in normalised face coordinates (2 / tile)
uniform vec3 uFaceR[6];
uniform vec3 uFaceU[6];
uniform vec3 uFaceF[6];
uniform int uHasTranslucent;
// Infinite planes cast their shadows analytically (exact everywhere, like the raytracer)
uniform int uPlaneCount;
uniform vec3 uPlanePoint[8];
uniform vec3 uPlaneNormal[8];
uniform float uPlaneTransmit[8];
uniform sampler2DArrayShadow uDirDepth;
uniform sampler2DArrayShadow uDirTransDepth;
uniform sampler2DArray uDirTrans;
uniform sampler2DArrayShadow uPointDepth;
uniform sampler2DArrayShadow uPointTransDepth;
uniform sampler2DArray uPointTrans;
// Reflections (quality mode)
uniform float uReflection;
uniform int uEnvLayer;       // -1: no environment map
uniform vec3 uEnvCenter;
uniform sampler2DArray uEnv;
uniform int uPlanar;         // 1: mirror plane, sample the mirror texture
uniform sampler2D uMirror;
uniform vec2 uViewOrigin;
uniform vec2 uViewSize;

const float PI = 3.14159265358979;

int perm(int i) { return int(texelFetch(uPermTex, ivec2(i & 255, 0), 0).r * 255.0 + 0.5); }
float fade(float t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); }
float grad(int hash, float x, float y, float z)
{
    int h = hash & 15;
    float u = h < 8 ? x : y;
    float v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
    return ((h & 1) == 0 ? u : -u) + ((h & 2) == 0 ? v : -v);
}
float noise(vec3 p)
{
    int X = int(floor(p.x)) & 255, Y = int(floor(p.y)) & 255, Z = int(floor(p.z)) & 255;
    p -= floor(p);
    float u = fade(p.x), v = fade(p.y), w = fade(p.z);
    int A = perm(X) + Y, AA = perm(A) + Z, AB = perm(A + 1) + Z;
    int B = perm(X + 1) + Y, BA = perm(B) + Z, BB = perm(B + 1) + Z;
    return mix(mix(mix(grad(perm(AA), p.x, p.y, p.z), grad(perm(BA), p.x - 1.0, p.y, p.z), u),
                   mix(grad(perm(AB), p.x, p.y - 1.0, p.z), grad(perm(BB), p.x - 1.0, p.y - 1.0, p.z), u), v),
               mix(mix(grad(perm(AA + 1), p.x, p.y, p.z - 1.0), grad(perm(BA + 1), p.x - 1.0, p.y, p.z - 1.0), u),
                   mix(grad(perm(AB + 1), p.x, p.y - 1.0, p.z - 1.0), grad(perm(BB + 1), p.x - 1.0, p.y - 1.0, p.z - 1.0), u), v), w);
}
float turbulence(vec3 p)
{
    float sum = 0.0, frequency = 1.0, amplitude = 1.0, norm = 0.0;
    for (int i = 0; i < 5; ++i) {
        sum += amplitude * abs(noise(p * frequency));
        norm += amplitude;
        frequency *= 2.0;
        amplitude *= 0.5;
    }
    return sum / norm;
}

vec2 computeUV(vec3 p, vec3 n)
{
    vec3 d = p - uPivot;
    if (uMapping == 1) {
        float len = length(d);
        vec3 dir = len > 1e-12 ? d / len : vec3(0.0, 1.0, 0.0);
        return vec2(0.5 + atan(dir.z, dir.x) / (2.0 * PI), 0.5 + asin(clamp(dir.y, -1.0, 1.0)) / PI);
    }
    if (uMapping == 2)
        return vec2(0.5 + atan(d.z, d.x) / (2.0 * PI), d.y / uUvScale);
    vec3 a = abs(n);
    vec2 uv;
    if (a.y >= a.x && a.y >= a.z)
        uv = vec2(d.x, d.z);
    else if (a.x >= a.z)
        uv = vec2(d.z, d.y);
    else
        uv = vec2(d.x, d.y);
    return uv / uUvScale;
}

// ---- Cube faces (point-light shadows, environment maps): same matrices as the C++ side ----
int cubeFace(vec3 v)
{
    vec3 a = abs(v);
    if (a.x >= a.y && a.x >= a.z)
        return v.x > 0.0 ? 0 : 1;
    if (a.y >= a.z)
        return v.y > 0.0 ? 2 : 3;
    return v.z > 0.0 ? 4 : 5;
}

// Normalised coordinates of v (relative to the face origin) through a 90 degree face camera.
vec3 faceProject(vec3 v, int face, float nearZ, float farZ)
{
    float z = dot(v, uFaceF[face]);
    float depth = (farZ + nearZ) / (farZ - nearZ) - 2.0 * farZ * nearZ / ((farZ - nearZ) * z);
    return vec3(dot(v, uFaceR[face]) / z, dot(v, uFaceU[face]) / z, depth);
}

vec2 atlasUV(vec2 ndc, int face, float halfTexel)
{
    vec2 uv = clamp(ndc * 0.5 + 0.5, vec2(halfTexel), vec2(1.0 - halfTexel));
    return (uv + vec2(float(face % 3), float(face / 3))) / vec2(3.0, 2.0);
}

// Light reaching a point: opaque occluders (hardware 2x2 PCF), then transparent ones,
// which let (1 - alpha) of the light through each, like the raytracer.
float lightThrough(sampler2DArrayShadow depthMap, sampler2DArrayShadow transDepth, sampler2DArray trans,
    vec2 uv, float layer, float depth)
{
    float lit = texture(depthMap, vec4(uv, layer, depth));
    if (uHasTranslucent == 1) {
        float inFront = texture(transDepth, vec4(uv, layer, depth)); // 1: nearer than every transparent caster
        float transmitted = texture(trans, vec3(uv, layer)).r;
        lit *= mix(transmitted, 1.0, inFront);
    }
    return lit;
}

// Light left after crossing the planes between q and the light (L = direction to the light).
float planesVisibility(vec3 q, vec3 L, float maxDistance)
{
    float visibility = 1.0;
    for (int k = 0; k < uPlaneCount; ++k) {
        float denom = dot(uPlaneNormal[k], L);
        if (abs(denom) < 1e-6)
            continue;
        float t = dot(uPlaneNormal[k], uPlanePoint[k] - q) / denom;
        if (t > 1e-3 && t < maxDistance)
            visibility *= uPlaneTransmit[k];
    }
    return visibility;
}

float dirVisibility(int i, vec3 p, vec3 n, vec3 L)
{
    if (i >= uDirShadowCount)
        return 1.0;
    vec3 q = p + n * uDirTexel[i] * 1.5; // normal offset ~ CPU shadow epsilon
    float lit = planesVisibility(q, L, 1e30);
    vec4 c = uDirMat[i] * vec4(q, 1.0);
    vec3 ndc = c.xyz / c.w;
    if (abs(ndc.x) > 1.0 || abs(ndc.y) > 1.0 || ndc.z > 1.0)
        return lit; // outside the map: only the planes can shadow
    return lit * lightThrough(uDirDepth, uDirTransDepth, uDirTrans, ndc.xy * 0.5 + 0.5, float(i), ndc.z * 0.5 + 0.5);
}

float pointVisibility(int i, vec3 p, vec3 n, vec3 lightPos)
{
    if (i >= uPointShadowCount)
        return 1.0;
    vec3 q = p + n * length(p - lightPos) * uPointTexel * 1.5;
    vec3 v = q - lightPos;
    float lit = planesVisibility(q, -normalize(v), length(v));
    int face = cubeFace(v);
    vec3 ndc = faceProject(v, face, 0.05, uPointFar[i]);
    if (ndc.z > 1.0)
        return lit;
    return lit * lightThrough(uPointDepth, uPointTransDepth, uPointTrans, atlasUV(ndc.xy, face, uPointTexel * 0.25),
        float(i), ndc.z * 0.5 + 0.5);
}

vec3 environment(vec3 dir)
{
    int face = cubeFace(dir);
    vec3 ndc = faceProject(dir, face, 0.05, 2000.0);
    return texture(uEnv, vec3(atlasUV(ndc.xy, face, 0.5 / 256.0), float(uEnvLayer))).rgb;
}

vec3 contribution(vec3 albedo, vec3 N, vec3 V, vec3 L, vec3 color)
{
    float lambert = max(dot(N, L), 0.0);
    vec3 result = vec3(0.0);
    if (lambert > 0.0) {
        result = color * lambert * albedo;
        if (uSpecular > 0.0) {
            vec3 R = reflect(-L, N);
            result += color * uSpecular * pow(max(dot(R, V), 0.0), uShininess);
        }
    }
    return result;
}

void main()
{
    if (uUnlit == 1) {
        fragColor = uColor;
        return;
    }
    vec3 albedo = uColor.rgb;
    vec3 ln = normalize(vLocalNormal);
    vec2 uv = vec2(0.0);
    if (uTexture == 3 || uHasNormalMap == 1)
        uv = computeUV(vLocal, ln);
    if (uTexture == 1) {
        ivec3 c = ivec3(floor((vLocal + 1e-6) / uTexScale));
        albedo = ((c.x + c.y + c.z) & 1) == 0 ? uColor.rgb : uColorB;
    } else if (uTexture == 2) {
        vec3 q = vLocal * uTexScale;
        float t = 0.5 + 0.5 * sin(q.x + 6.0 * turbulence(q));
        albedo = mix(uColor.rgb, uColorB, t);
    } else if (uTexture == 3) {
        albedo = texture(uImage, vec2(uv.x, 1.0 - uv.y)).rgb;
    }

    vec3 N = normalize(vNormal);
    if (uHasNormalMap == 1) {
        vec3 s = texture(uNormalMap, vec2(uv.x, 1.0 - uv.y)).rgb;
        float x = (s.r * 2.0 - 1.0) * uNormalStrength;
        float y = (s.g * 2.0 - 1.0) * uNormalStrength;
        float z = max(s.b * 2.0 - 1.0, 0.05);
        vec3 t;
        if (uMapping == 0) {
            vec3 a = abs(ln);
            t = (a.y >= a.x && a.y >= a.z) ? vec3(1.0, 0.0, 0.0) : (a.x >= a.z ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0));
        } else {
            vec3 d = vLocal - uPivot;
            t = vec3(-d.z, 0.0, d.x);
        }
        t = t - ln * dot(ln, t);
        if (length(t) < 1e-9)
            t = abs(ln.y) < 0.999 ? normalize(cross(vec3(0.0, 1.0, 0.0), ln)) : normalize(cross(vec3(1.0, 0.0, 0.0), ln));
        t = normalize(t);
        vec3 b = cross(ln, t);
        N = normalize(uMatNormal * normalize(t * x + b * y + ln * z));
    }

    vec3 V = normalize(uEye - vPos);
    if (dot(N, V) < 0.0)
        N = -N;
    vec3 geometric = normalize(vNormal);
    if (dot(geometric, V) < 0.0)
        geometric = -geometric;
    vec3 color = uAmbient * albedo;
    for (int i = 0; i < uDirCount; ++i)
        color += contribution(albedo, N, V, normalize(-uDirDir[i]), uDirColor[i])
            * dirVisibility(i, vPos, geometric, normalize(-uDirDir[i]));
    for (int i = 0; i < uPointCount; ++i)
        color += contribution(albedo, N, V, normalize(uPointPos[i] - vPos), uPointColor[i])
            * pointVisibility(i, vPos, geometric, uPointPos[i]);
    color = min(color, vec3(1.0));
    if (uReflection > 0.0) {
        if (uPlanar == 1)
            color = mix(color, texture(uMirror, (gl_FragCoord.xy - uViewOrigin) / uViewSize).rgb, uReflection);
        else if (uEnvLayer >= 0)
            color = mix(color, environment(reflect(-V, N)), uReflection);
    }
    fragColor = vec4(color, uColor.a);
}
)";

    const char *DEPTH_VERTEX_SHADER = R"(#version 330 core
layout(location = 0) in vec3 aPos;
uniform mat4 uMat;
uniform mat4 uModel;
void main()
{
    gl_Position = uMat * (uModel * vec4(aPos, 1.0));
}
)";

    const char *DEPTH_FRAGMENT_SHADER = R"(#version 330 core
void main()
{
}
)";

    // Transmittance pass: each transparent caster multiplies the stored light by (1 - alpha).
    const char *TRANSMIT_FRAGMENT_SHADER = R"(#version 330 core
uniform float uTransmit;
out vec4 fragColor;
void main()
{
    fragColor = vec4(uTransmit);
}
)";

}
