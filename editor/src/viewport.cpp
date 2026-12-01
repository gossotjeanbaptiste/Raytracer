#include "editor/viewport.hpp"
#include "materials/image.hpp"
#include "materials/texture.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

using namespace Editor;

namespace {
    const double PI = 3.14159265358979323846;
    const int ENV_TILE = 256;        // environment maps: 6 faces in a 3 x 2 atlas per object
    const double FACE_NEAR = 0.05;   // near plane of point-light faces and environment faces
    const double ENV_FAR = 2000.0;

    // Texture units (one per sampler: two sampler types must never share a unit)
    enum Unit { U_IMAGE = 0, U_NORMAL, U_DIR_DEPTH, U_DIR_TDEPTH, U_DIR_TRANS, U_POINT_DEPTH, U_POINT_TDEPTH,
        U_POINT_TRANS, U_ENV, U_PERM, U_MIRROR };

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

    // ---- Small row-major 4x4 helpers (uploaded with transpose = GL_TRUE) ----
    struct M4 {
        double m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    };

    M4 mul(const M4 &a, const M4 &b)
    {
        M4 r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) {
                double s = 0;
                for (int k = 0; k < 4; ++k)
                    s += a.m[i][k] * b.m[k][j];
                r.m[i][j] = s;
            }
        return r;
    }

    void toFloat(const M4 &a, float out[16])
    {
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                out[i * 4 + j] = static_cast<float>(a.m[i][j]);
    }

    double dot3(const double a[3], const double b[3])
    {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    }

    void cross3(const double a[3], const double b[3], double out[3])
    {
        out[0] = a[1] * b[2] - a[2] * b[1];
        out[1] = a[2] * b[0] - a[0] * b[2];
        out[2] = a[0] * b[1] - a[1] * b[0];
    }

    void normalize3(double v[3])
    {
        double l = std::sqrt(dot3(v, v));
        if (l > 1e-12)
            for (int i = 0; i < 3; ++i)
                v[i] /= l;
    }

    // Left-handed view (same convention as the viewport camera: +X right, +Y up, +Z forward).
    M4 viewMatrix(const double eye[3], const double forwardIn[3], const double upHint[3])
    {
        double f[3] = {forwardIn[0], forwardIn[1], forwardIn[2]}, r[3], u[3];
        normalize3(f);
        cross3(upHint, f, r);
        if (dot3(r, r) < 1e-12) {
            const double alt[3] = {1, 0, 0};
            cross3(alt, f, r);
        }
        normalize3(r);
        cross3(f, r, u);
        M4 v;
        for (int k = 0; k < 3; ++k) {
            v.m[0][k] = r[k];
            v.m[1][k] = u[k];
            v.m[2][k] = f[k];
        }
        v.m[0][3] = -dot3(r, eye);
        v.m[1][3] = -dot3(u, eye);
        v.m[2][3] = -dot3(f, eye);
        return v;
    }

    M4 perspective(double focal, double aspect, double nearZ, double farZ)
    {
        M4 p;
        p.m[0][0] = focal / aspect;
        p.m[1][1] = focal;
        p.m[2][2] = (farZ + nearZ) / (farZ - nearZ);
        p.m[2][3] = -2.0 * farZ * nearZ / (farZ - nearZ);
        p.m[3][2] = 1.0;
        p.m[3][3] = 0.0;
        return p;
    }

    M4 ortho(double x0, double x1, double y0, double y1, double z0, double z1)
    {
        M4 o;
        o.m[0][0] = 2.0 / (x1 - x0);
        o.m[0][3] = -(x1 + x0) / (x1 - x0);
        o.m[1][1] = 2.0 / (y1 - y0);
        o.m[1][3] = -(y1 + y0) / (y1 - y0);
        o.m[2][2] = 2.0 / (z1 - z0);
        o.m[2][3] = -(z1 + z0) / (z1 - z0);
        return o;
    }

    // The 6 faces used by point-light shadows and environment maps (+X -X +Y -Y +Z -Z).
    // The shader rebuilds the same projection from uFaceR/U/F, so rendering and sampling agree.
    M4 faceView(int face, const double eye[3])
    {
        static const double dirs[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        static const double upY[3] = {0, 1, 0}, upZ[3] = {0, 0, 1};
        return viewMatrix(eye, dirs[face], face == 2 || face == 3 ? upZ : upY);
    }

    GLuint compile(GLenum type, const char *source, std::string &error)
    {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &source, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[4096];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            error = std::string("shader compilation failed: ") + log;
            glDeleteShader(s);
            return 0;
        }
        return s;
    }

    GLuint link(const char *vs, const char *fs, std::string &error)
    {
        GLuint v = compile(GL_VERTEX_SHADER, vs, error);
        if (!v)
            return 0;
        GLuint f = compile(GL_FRAGMENT_SHADER, fs, error);
        if (!f)
            return 0;
        GLuint p = glCreateProgram();
        glAttachShader(p, v);
        glAttachShader(p, f);
        glLinkProgram(p);
        glDeleteShader(v);
        glDeleteShader(f);
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[4096];
            glGetProgramInfoLog(p, sizeof(log), nullptr, log);
            error = std::string("shader link failed: ") + log;
            return 0;
        }
        return p;
    }

    void deleteTexture(GLuint &t)
    {
        if (t)
            glDeleteTextures(1, &t);
        t = 0;
    }

    // 2D texture array: depth (with hardware comparison) or single-channel transmittance.
    GLuint makeArray(int width, int height, int layers, bool depth)
    {
        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D_ARRAY, tex);
        if (depth)
            glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, width, height, layers, 0, GL_DEPTH_COMPONENT,
                GL_UNSIGNED_INT, nullptr);
        else
            glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_R8, width, height, layers, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (depth) {
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
        }
        return tex;
    }
}

// ---------------- Setup ----------------

Viewport::~Viewport()
{
    release();
    releaseTextures();
    releaseQuality();
    for (GLuint p : {program, depthProgram, transmitProgram})
        if (p)
            glDeleteProgram(p);
    deleteTexture(permTexture);
    if (boxVbo)
        glDeleteBuffers(1, &boxVbo);
    if (boxVao)
        glDeleteVertexArrays(1, &boxVao);
}

bool Viewport::init(std::string &error)
{
    program = link(VERTEX_SHADER, FRAGMENT_SHADER, error);
    if (!program)
        return false;
    depthProgram = link(DEPTH_VERTEX_SHADER, DEPTH_FRAGMENT_SHADER, error);
    if (!depthProgram)
        return false;
    transmitProgram = link(DEPTH_VERTEX_SHADER, TRANSMIT_FRAGMENT_SHADER, error);
    if (!transmitProgram)
        return false;

    // Perlin permutation table as a 256 x 1 texture (keeps the uniform budget small)
    const int *perm = RayTracer::PerlinTexture::permutationTable();
    unsigned char bytes[256];
    for (int i = 0; i < 256; ++i)
        bytes[i] = static_cast<unsigned char>(perm[i]);
    glGenTextures(1, &permTexture);
    glBindTexture(GL_TEXTURE_2D, permTexture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 256, 1, 0, GL_RED, GL_UNSIGNED_BYTE, bytes);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    glUseProgram(program);
    const std::pair<const char *, int> samplers[] = {{"uImage", U_IMAGE}, {"uNormalMap", U_NORMAL},
        {"uDirDepth", U_DIR_DEPTH}, {"uDirTransDepth", U_DIR_TDEPTH}, {"uDirTrans", U_DIR_TRANS},
        {"uPointDepth", U_POINT_DEPTH}, {"uPointTransDepth", U_POINT_TDEPTH}, {"uPointTrans", U_POINT_TRANS},
        {"uEnv", U_ENV}, {"uPermTex", U_PERM}, {"uMirror", U_MIRROR}};
    for (const auto &s : samplers)
        glUniform1i(glGetUniformLocation(program, s.first), s.second);
    // Face bases shared by the C++ face matrices and the shader
    double origin[3] = {0, 0, 0};
    for (int f = 0; f < 6; ++f) {
        M4 v = faceView(f, origin);
        for (int k = 0; k < 3; ++k) {
            faceRight[f][k] = float(v.m[0][k]);
            faceUp[f][k] = float(v.m[1][k]);
            faceForward[f][k] = float(v.m[2][k]);
        }
    }
    glUniform3fv(glGetUniformLocation(program, "uFaceR"), 6, &faceRight[0][0]);
    glUniform3fv(glGetUniformLocation(program, "uFaceU"), 6, &faceUp[0][0]);
    glUniform3fv(glGetUniformLocation(program, "uFaceF"), 6, &faceForward[0][0]);
    glUseProgram(0);

    glGenVertexArrays(1, &boxVao);
    glGenBuffers(1, &boxVbo);
    glBindVertexArray(boxVao);
    glBindBuffer(GL_ARRAY_BUFFER, boxVbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    glEnableVertexAttribArray(0);
    glBindVertexArray(0);
    return true;
}

void Viewport::release()
{
    for (GpuItem &g : gpuItems) {
        if (g.vbo)
            glDeleteBuffers(1, &g.vbo);
        if (g.vao)
            glDeleteVertexArrays(1, &g.vao);
    }
    gpuItems.clear();
}

void Viewport::releaseTextures()
{
    for (auto &t : textures)
        if (t.second)
            glDeleteTextures(1, &t.second);
    textures.clear();
}

void Viewport::releaseQuality()
{
    if (msaaFbo)
        glDeleteFramebuffers(1, &msaaFbo);
    if (msaaColor)
        glDeleteRenderbuffers(1, &msaaColor);
    if (msaaDepth)
        glDeleteRenderbuffers(1, &msaaDepth);
    msaaFbo = msaaColor = msaaDepth = 0;
    msaaWidth = msaaHeight = 0;
    if (shadowFbo)
        glDeleteFramebuffers(1, &shadowFbo);
    shadowFbo = 0;
    for (GLuint *t : {&dirDepth, &dirTransDepth, &dirTrans, &pointDepth, &pointTransDepth, &pointTrans, &envArray})
        deleteTexture(*t);
    dirLayers = dirSize = pointLayers = pointTile = 0;
    translucentAllocated = false;
    if (envFbo)
        glDeleteFramebuffers(1, &envFbo);
    if (envDepth)
        glDeleteRenderbuffers(1, &envDepth);
    envFbo = envDepth = 0;
    envLayers = 0;
    for (Mirror &m : mirrors) {
        if (m.fbo)
            glDeleteFramebuffers(1, &m.fbo);
        deleteTexture(m.color);
        if (m.depth)
            glDeleteRenderbuffers(1, &m.depth);
        m = Mirror();
    }
    dirShadowCount = pointShadowCount = 0;
    shadowBytes = envBytes = 0;
    for (GpuItem &g : gpuItems)
        g.envLayer = g.planar = -1;
}

void Viewport::setQuality(bool quality)
{
    if (quality == qualityMode)
        return;
    qualityMode = quality;
    lightingDirty = true;
    if (!quality)
        releaseQuality(); // Ã©conome allocates nothing
}

GLuint Viewport::texture(const std::string &path)
{
    if (path.empty())
        return 0;
    auto it = textures.find(path);
    if (it != textures.end())
        return it->second;
    GLuint tex = 0;
    try {
        auto img = RayTracer::Image::loadPPM(path);
        int w = img->getWidth(), h = img->getHeight();
        std::vector<unsigned char> rgb(static_cast<std::size_t>(w) * h * 3);
        // Row 0 of the GL texture = top row of the image (t = 1 - v in the shader)
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                Math::Vector3D c = img->sample((x + 0.5) / w, 1.0 - (y + 0.5) / h);
                unsigned char *p = &rgb[(static_cast<std::size_t>(y) * w + x) * 3];
                p[0] = static_cast<unsigned char>(std::clamp(std::lround(c.x), 0L, 255L));
                p[1] = static_cast<unsigned char>(std::clamp(std::lround(c.y), 0L, 255L));
                p[2] = static_cast<unsigned char>(std::clamp(std::lround(c.z), 0L, 255L));
            }
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        glGenerateMipmap(GL_TEXTURE_2D); // no shimmering on distant textured surfaces
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    } catch (const std::exception &) {
        tex = 0;
    }
    textures[path] = tex;
    return tex;
}

void Viewport::upload(const SceneView &sceneView)
{
    release();
    view = &sceneView;
    lightingDirty = true;
    for (const DrawItem &item : sceneView.items) {
        GpuItem g;
        g.item = &item;
        g.image = item.texture == DrawItem::Image ? texture(item.imagePath) : 0;
        g.normalMap = texture(item.normalMapPath);
        if (!item.triangles.empty()) {
            glGenVertexArrays(1, &g.vao);
            glGenBuffers(1, &g.vbo);
            glBindVertexArray(g.vao);
            glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(item.triangles.size() * sizeof(float)),
                item.triangles.data(), GL_STATIC_DRAW);
            const GLsizei stride = VERTEX_FLOATS * sizeof(float);
            for (GLuint a = 0; a < 4; ++a) {
                glVertexAttribPointer(a, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void *>(a * 3 * sizeof(float)));
                glEnableVertexAttribArray(a);
            }
            g.vertexCount = static_cast<GLsizei>(item.triangles.size() / VERTEX_FLOATS);
        }
        gpuItems.push_back(g);
    }
    glBindVertexArray(0);
}

void Viewport::moved()
{
    lightingDirty = true;
}

void Viewport::reupload(std::size_t index)
{
    if (index >= gpuItems.size())
        return;
    GpuItem &g = gpuItems[index];
    const DrawItem &item = *g.item;
    if (!g.vao) {
        glGenVertexArrays(1, &g.vao);
        glGenBuffers(1, &g.vbo);
        glBindVertexArray(g.vao);
        glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
        const GLsizei stride = VERTEX_FLOATS * sizeof(float);
        for (GLuint a = 0; a < 4; ++a) {
            glVertexAttribPointer(a, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void *>(a * 3 * sizeof(float)));
            glEnableVertexAttribArray(a);
        }
    }
    glBindVertexArray(g.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(item.triangles.size() * sizeof(float)),
        item.triangles.empty() ? nullptr : item.triangles.data(), GL_STATIC_DRAW);
    g.vertexCount = static_cast<GLsizei>(item.triangles.size() / VERTEX_FLOATS);
    glBindVertexArray(0);
    lightingDirty = true;
}

// ---------------- Drawing ----------------

void Viewport::drawItem(const GpuItem &g, const Pass &pass) const
{
    if (g.vertexCount == 0)
        return;
    const DrawItem &item = *g.item;
    glUniform4fv(glGetUniformLocation(program, "uColor"), 1, item.color);
    glUniform1f(glGetUniformLocation(program, "uSpecular"), item.specular);
    glUniform1f(glGetUniformLocation(program, "uShininess"), item.shininess);
    glUniform1f(glGetUniformLocation(program, "uReflection"), item.reflection);
    glUniform1i(glGetUniformLocation(program, "uUnlit"), 0);
    int tex = item.texture;
    if (tex == DrawItem::Image && !g.image)
        tex = DrawItem::None; // missing file: flat average colour
    glUniform1i(glGetUniformLocation(program, "uTexture"), tex);
    glUniform3fv(glGetUniformLocation(program, "uColorB"), 1, item.colorB);
    glUniform1f(glGetUniformLocation(program, "uTexScale"), item.textureScale);
    glUniform1i(glGetUniformLocation(program, "uMapping"), item.mapping);
    glUniform1f(glGetUniformLocation(program, "uUvScale"), item.uvScale);
    glUniform3fv(glGetUniformLocation(program, "uPivot"), 1, item.pivot);
    glUniformMatrix4fv(glGetUniformLocation(program, "uModel"), 1, GL_TRUE, item.model);
    glUniformMatrix3fv(glGetUniformLocation(program, "uModelNormal"), 1, GL_TRUE, item.modelNormal);
    if (item.moving) {
        // Normal maps: material space -> rest world -> current world
        float m[9];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                m[i * 3 + j] = 0.0f;
                for (int k = 0; k < 3; ++k)
                    m[i * 3 + j] += item.modelNormal[i * 3 + k] * item.materialToWorldNormal[k * 3 + j];
            }
        glUniformMatrix3fv(glGetUniformLocation(program, "uMatNormal"), 1, GL_TRUE, m);
    } else {
        glUniformMatrix3fv(glGetUniformLocation(program, "uMatNormal"), 1, GL_TRUE, item.materialToWorldNormal);
    }
    glUniform1i(glGetUniformLocation(program, "uHasNormalMap"), g.normalMap ? 1 : 0);
    glUniform1f(glGetUniformLocation(program, "uNormalStrength"), item.normalStrength);
    // Reflections: mirror texture for planes (main pass only), environment map for the others
    int envLayer = pass.environment ? g.envLayer : -1;
    bool planar = pass.planar && g.planar >= 0;
    glUniform1i(glGetUniformLocation(program, "uEnvLayer"), envLayer);
    glUniform1i(glGetUniformLocation(program, "uPlanar"), planar ? 1 : 0);
    if (envLayer >= 0) {
        Math::Point3D c = item.bounds.center();
        float center[3] = {float(c.x), float(c.y), float(c.z)};
        glUniform3fv(glGetUniformLocation(program, "uEnvCenter"), 1, center);
    }
    if (planar) {
        glActiveTexture(GL_TEXTURE0 + U_MIRROR);
        glBindTexture(GL_TEXTURE_2D, mirrors[g.planar].color);
    }
    glActiveTexture(GL_TEXTURE0 + U_IMAGE);
    glBindTexture(GL_TEXTURE_2D, g.image);
    glActiveTexture(GL_TEXTURE0 + U_NORMAL);
    glBindTexture(GL_TEXTURE_2D, g.normalMap);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(g.vao);
    glDrawArrays(GL_TRIANGLES, 0, g.vertexCount);
}

void Viewport::setLightUniforms(const double forward[3]) const
{
    float ambient[3] = {0, 0, 0};
    std::vector<float> dirDir, dirColor, pointPos, pointColor;
    for (const ViewLight &l : view->lights) {
        if (l.type == ViewLight::Ambient) {
            for (int c = 0; c < 3; ++c)
                ambient[c] += l.color[c];
        } else if (l.type == ViewLight::Directional && dirDir.size() < MAX_LIGHTS * 3) {
            dirDir.insert(dirDir.end(), l.vector, l.vector + 3);
            dirColor.insert(dirColor.end(), l.color, l.color + 3);
        } else if (l.type == ViewLight::Point && pointPos.size() < MAX_LIGHTS * 3) {
            pointPos.insert(pointPos.end(), l.vector, l.vector + 3);
            pointColor.insert(pointColor.end(), l.color, l.color + 3);
        }
    }
    if (view->lights.empty()) {
        // A headlight, so objects stay visible while editing a scene without lights
        ambient[0] = ambient[1] = ambient[2] = 0.25f;
        dirDir = {float(forward[0]), float(forward[1]), float(forward[2])};
        dirColor = {0.8f, 0.8f, 0.8f};
    }
    glUniform3fv(glGetUniformLocation(program, "uAmbient"), 1, ambient);
    glUniform1i(glGetUniformLocation(program, "uDirCount"), GLint(dirDir.size() / 3));
    if (!dirDir.empty()) {
        glUniform3fv(glGetUniformLocation(program, "uDirDir"), GLsizei(dirDir.size() / 3), dirDir.data());
        glUniform3fv(glGetUniformLocation(program, "uDirColor"), GLsizei(dirColor.size() / 3), dirColor.data());
    }
    glUniform1i(glGetUniformLocation(program, "uPointCount"), GLint(pointPos.size() / 3));
    if (!pointPos.empty()) {
        glUniform3fv(glGetUniformLocation(program, "uPointPos"), GLsizei(pointPos.size() / 3), pointPos.data());
        glUniform3fv(glGetUniformLocation(program, "uPointColor"), GLsizei(pointColor.size() / 3), pointColor.data());
    }
}

int Viewport::drawScene(const float viewProj[16], const double eye[3], const double forward[3], const Pass &pass) const
{
    glUseProgram(program);
    glUniformMatrix4fv(glGetUniformLocation(program, "uViewProj"), 1, GL_TRUE, viewProj);
    float eyeF[3] = {float(eye[0]), float(eye[1]), float(eye[2])};
    glUniform3fv(glGetUniformLocation(program, "uEye"), 1, eyeF);
    setLightUniforms(forward);
    glUniform1i(glGetUniformLocation(program, "uUsePre"), pass.pre ? 1 : 0);
    if (pass.pre)
        glUniformMatrix4fv(glGetUniformLocation(program, "uPre"), 1, GL_TRUE, pass.pre);
    glUniform1i(glGetUniformLocation(program, "uUseClip"), pass.clip ? 1 : 0);
    if (pass.clip)
        glUniform4fv(glGetUniformLocation(program, "uClipPlane"), 1, pass.clipPlane);
    glUniform2f(glGetUniformLocation(program, "uViewOrigin"), pass.viewOrigin[0], pass.viewOrigin[1]);
    glUniform2f(glGetUniformLocation(program, "uViewSize"), pass.viewSize[0], pass.viewSize[1]);
    glActiveTexture(GL_TEXTURE0 + U_PERM);
    glBindTexture(GL_TEXTURE_2D, permTexture);

    // Shadows (quality mode only; counts are 0 otherwise)
    int dirCount = pass.shadows ? dirShadowCount : 0, pointCount = pass.shadows ? pointShadowCount : 0;
    glUniform1i(glGetUniformLocation(program, "uDirShadowCount"), dirCount);
    glUniform1i(glGetUniformLocation(program, "uPointShadowCount"), pointCount);
    glUniform1i(glGetUniformLocation(program, "uHasTranslucent"), pass.shadows && hasTranslucent ? 1 : 0);
    int planes = dirCount > 0 || pointCount > 0 ? planeCount : 0;
    glUniform1i(glGetUniformLocation(program, "uPlaneCount"), planes);
    if (planes > 0) {
        glUniform3fv(glGetUniformLocation(program, "uPlanePoint"), planes, &planePoints[0][0]);
        glUniform3fv(glGetUniformLocation(program, "uPlaneNormal"), planes, &planeNormals[0][0]);
        glUniform1fv(glGetUniformLocation(program, "uPlaneTransmit"), planes, planeTransmit);
    }
    if (dirCount > 0) {
        glUniformMatrix4fv(glGetUniformLocation(program, "uDirMat"), dirCount, GL_TRUE, &dirMatrices[0][0]);
        glUniform1fv(glGetUniformLocation(program, "uDirTexel"), dirCount, dirTexel);
    }
    if (pointCount > 0) {
        glUniform1fv(glGetUniformLocation(program, "uPointFar"), pointCount, pointFar);
        glUniform1f(glGetUniformLocation(program, "uPointTexel"), 2.0f / float(pointTile));
    }
    if (dirCount > 0 || pointCount > 0) {
        const std::pair<int, GLuint> arrays[] = {{U_DIR_DEPTH, dirDepth}, {U_DIR_TDEPTH, dirTransDepth},
            {U_DIR_TRANS, dirTrans}, {U_POINT_DEPTH, pointDepth}, {U_POINT_TDEPTH, pointTransDepth},
            {U_POINT_TRANS, pointTrans}};
        for (const auto &a : arrays) {
            glActiveTexture(GLenum(GL_TEXTURE0 + a.first));
            glBindTexture(GL_TEXTURE_2D_ARRAY, a.second);
        }
    }
    if (pass.environment && envLayers > 0) {
        glActiveTexture(GL_TEXTURE0 + U_ENV);
        glBindTexture(GL_TEXTURE_2D_ARRAY, envArray);
    }
    glActiveTexture(GL_TEXTURE0);

    // Opaque objects first, then transparent ones from back to front without writing depth.
    int drawn = 0;
    std::vector<const GpuItem *> transparent;
    for (std::size_t i = 0; i < gpuItems.size(); ++i) {
        const GpuItem &g = gpuItems[i];
        if (int(i) == pass.exclude)
            continue;
        if (pass.frustum && !g.item->unbounded && !pass.frustum->visible(g.item->bounds))
            continue; // not on screen: not drawn
        ++drawn;
        if (g.item->color[3] < 0.999f)
            transparent.push_back(&g);
        else
            drawItem(g, pass);
    }
    auto distanceOf = [&](const GpuItem *g) {
        Math::Point3D c = g->item->bounds.center();
        double d[3] = {c.x - eye[0], c.y - eye[1], c.z - eye[2]};
        return dot3(d, d);
    };
    std::sort(transparent.begin(), transparent.end(),
        [&](const GpuItem *a, const GpuItem *b) { return distanceOf(a) > distanceOf(b); });
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    for (const GpuItem *g : transparent)
        drawItem(*g, pass);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    return drawn;
}

// ---------------- Quality: shadows ----------------

// The 3 passes of one shadow map (or one face of a point light) into layer `layer`:
// opaque depth, transparent depth, transmittance (product of (1 - alpha)).
void Viewport::shadowPasses(const float viewProj[16], int layer, GLuint depthArray, GLuint transDepthArray,
    GLuint transArray, int vx, int vy, int size) const
{
    glViewport(vx, vy, size, size);
    glEnable(GL_SCISSOR_TEST);
    glScissor(vx, vy, size, size);
    auto depthItems = [&](bool opaque) {
        glUseProgram(depthProgram);
        glUniformMatrix4fv(glGetUniformLocation(depthProgram, "uMat"), 1, GL_TRUE, viewProj);
        GLint model = glGetUniformLocation(depthProgram, "uModel");
        for (const GpuItem &g : gpuItems) {
            float a = g.item->color[3];
            if (g.vertexCount == 0 || g.analyticShadow || (opaque ? a < 0.999f : (a >= 0.999f || a <= 0.0f)))
                continue;
            glUniformMatrix4fv(model, 1, GL_TRUE, g.item->model);
            glBindVertexArray(g.vao);
            glDrawArrays(GL_TRIANGLES, 0, g.vertexCount);
        }
    };
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0, 0, 0);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, depthArray, 0, layer);
    glDrawBuffer(GL_NONE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 3.0f);
    glClear(GL_DEPTH_BUFFER_BIT);
    depthItems(true);
    if (hasTranslucent) {
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, transDepthArray, 0, layer);
        glClear(GL_DEPTH_BUFFER_BIT);
        depthItems(false);
        // Transmittance: every transparent fragment multiplies the stored value by (1 - alpha)
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, 0, 0, 0);
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, transArray, 0, layer);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_POLYGON_OFFSET_FILL);
        glClearColor(1, 1, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ZERO, GL_SRC_COLOR);
        glUseProgram(transmitProgram);
        glUniformMatrix4fv(glGetUniformLocation(transmitProgram, "uMat"), 1, GL_TRUE, viewProj);
        for (const GpuItem &g : gpuItems) {
            float a = g.item->color[3];
            if (g.vertexCount == 0 || g.analyticShadow || a >= 0.999f || a <= 0.0f)
                continue;
            glUniform1f(glGetUniformLocation(transmitProgram, "uTransmit"), 1.0f - a);
            glUniformMatrix4fv(glGetUniformLocation(transmitProgram, "uModel"), 1, GL_TRUE, g.item->model);
            glBindVertexArray(g.vao);
            glDrawArrays(GL_TRIANGLES, 0, g.vertexCount);
        }
        glDisable(GL_BLEND);
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0, 0, 0);
        glDrawBuffer(GL_NONE);
        glEnable(GL_DEPTH_TEST);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_SCISSOR_TEST);
}

void Viewport::renderShadows()
{
    std::vector<const ViewLight *> dirs, points;
    for (const ViewLight &l : view->lights) {
        if (l.type == ViewLight::Directional)
            dirs.push_back(&l);
        else if (l.type == ViewLight::Point)
            points.push_back(&l);
    }
    // Same cap as the lighting: every light drawn by the viewport casts a shadow
    lastStats.lightsOverCap = int(dirs.size()) > MAX_LIGHTS || int(points.size()) > MAX_LIGHTS;
    const RayTracer::AABB &b = view->bounds;
    bool bounded = b.min.x <= b.max.x;
    int nDir = bounded ? std::min(int(dirs.size()), MAX_LIGHTS) : 0;
    int nPoint = std::min(int(points.size()), MAX_LIGHTS);
    // Infinite planes shadow analytically in the shader (exact everywhere, and they would
    // otherwise only shadow inside the maps, which are fitted to the bounded objects).
    planeCount = 0;
    for (GpuItem &g : gpuItems) {
        g.analyticShadow = false;
        if (g.vertexCount == 0 || !g.item->planar || planeCount >= MAX_ANALYTIC_PLANES)
            continue;
        g.analyticShadow = true;
        for (int k = 0; k < 3; ++k) {
            planePoints[planeCount][k] = g.item->planePoint[k];
            planeNormals[planeCount][k] = g.item->planeNormal[k];
        }
        planeTransmit[planeCount] = 1.0f - std::clamp(g.item->color[3], 0.0f, 1.0f);
        ++planeCount;
    }
    hasTranslucent = false;
    for (const GpuItem &g : gpuItems)
        hasTranslucent |= g.vertexCount > 0 && !g.analyticShadow && g.item->color[3] < 0.999f && g.item->color[3] > 0.0f;

    // Resolution adapts to the number of lights to keep the memory reasonable
    int wantDirSize = nDir <= 2 ? 2048 : 1024;
    int wantTile = nPoint <= 2 ? 768 : 512;
    bool realloc = nDir != dirLayers || wantDirSize != dirSize || nPoint != pointLayers || wantTile != pointTile
        || (hasTranslucent && !translucentAllocated);
    if (realloc) {
        for (GLuint *t : {&dirDepth, &dirTransDepth, &dirTrans, &pointDepth, &pointTransDepth, &pointTrans})
            deleteTexture(*t);
        dirLayers = nDir;
        dirSize = wantDirSize;
        pointLayers = nPoint;
        pointTile = wantTile;
        translucentAllocated = hasTranslucent;
        if (nDir > 0) {
            dirDepth = makeArray(dirSize, dirSize, nDir, true);
            if (hasTranslucent) {
                dirTransDepth = makeArray(dirSize, dirSize, nDir, true);
                dirTrans = makeArray(dirSize, dirSize, nDir, false);
            }
        }
        if (nPoint > 0) {
            pointDepth = makeArray(pointTile * 3, pointTile * 2, nPoint, true);
            if (hasTranslucent) {
                pointTransDepth = makeArray(pointTile * 3, pointTile * 2, nPoint, true);
                pointTrans = makeArray(pointTile * 3, pointTile * 2, nPoint, false);
            }
        }
        double perTexelBytes = 4.0 + (translucentAllocated ? 5.0 : 0.0);
        shadowBytes = (double(dirSize) * dirSize * nDir + double(pointTile) * pointTile * 6.0 * nPoint) * perTexelBytes;
    }
    if (!shadowFbo)
        glGenFramebuffers(1, &shadowFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
    glDisable(GL_BLEND);

    double diag = bounded ? (b.max - b.min).length() : 50.0;
    for (int i = 0; i < nDir; ++i) {
        // Orthographic map fitted to the bounded objects only (the 900-unit planes would
        // waste the resolution); receivers behind them are covered by a deep far plane.
        const ViewLight &l = *dirs[i];
        double origin[3] = {0, 0, 0}, dir[3] = {l.vector[0], l.vector[1], l.vector[2]};
        static const double up[3] = {0, 1, 0};
        M4 v = viewMatrix(origin, dir, up);
        double mn[3] = {1e30, 1e30, 1e30}, mx[3] = {-1e30, -1e30, -1e30};
        for (int c = 0; c < 8; ++c) {
            double p[3] = {(c & 1) ? b.max.x : b.min.x, (c & 2) ? b.max.y : b.min.y, (c & 4) ? b.max.z : b.min.z};
            for (int k = 0; k < 3; ++k) {
                double s = v.m[k][0] * p[0] + v.m[k][1] * p[1] + v.m[k][2] * p[2] + v.m[k][3];
                mn[k] = std::min(mn[k], s);
                mx[k] = std::max(mx[k], s);
            }
        }
        double pad = 0.02 * std::max(mx[0] - mn[0], mx[1] - mn[1]) + 0.05;
        toFloat(mul(ortho(mn[0] - pad, mx[0] + pad, mn[1] - pad, mx[1] + pad, mn[2] - diag, mx[2] + 1000.0), v),
            dirMatrices[i]);
        dirTexel[i] = float(std::max(mx[0] - mn[0], mx[1] - mn[1]) / dirSize);
        shadowPasses(dirMatrices[i], i, dirDepth, dirTransDepth, dirTrans, 0, 0, dirSize);
    }
    dirShadowCount = nDir;

    for (int i = 0; i < nPoint; ++i) {
        const ViewLight &l = *points[i];
        double pos[3] = {l.vector[0], l.vector[1], l.vector[2]};
        double farZ = 100.0;
        if (bounded) {
            Math::Point3D c = b.center();
            double d[3] = {c.x - pos[0], c.y - pos[1], c.z - pos[2]};
            farZ = std::max(50.0, std::sqrt(dot3(d, d)) + diag * 2.0);
        }
        pointFar[i] = float(farZ);
        for (int face = 0; face < 6; ++face) {
            float m[16];
            toFloat(mul(perspective(1.0, 1.0, FACE_NEAR, farZ), faceView(face, pos)), m);
            shadowPasses(m, i, pointDepth, pointTransDepth, pointTrans, (face % 3) * pointTile, (face / 3) * pointTile,
                pointTile);
        }
    }
    pointShadowCount = nPoint;
    lastStats.shadowedLights = dirShadowCount + pointShadowCount;
}

// ---------------- Quality: reflections ----------------

// Each reflective object (except planes, which use a true mirror) gets an environment map
// captured from its own centre, without itself.
void Viewport::renderEnvironments()
{
    std::vector<int> reflective;
    for (std::size_t i = 0; i < gpuItems.size(); ++i) {
        GpuItem &g = gpuItems[i];
        g.envLayer = -1;
        if (g.vertexCount > 0 && g.item->reflection > 0.0f && !g.item->planar && int(reflective.size()) < MAX_ENV_OBJECTS)
            reflective.push_back(int(i));
    }
    lastStats.envObjects = int(reflective.size());
    if (reflective.empty())
        return;
    int count = int(reflective.size());
    if (count != envLayers) {
        deleteTexture(envArray);
        glGenTextures(1, &envArray);
        glBindTexture(GL_TEXTURE_2D_ARRAY, envArray);
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, ENV_TILE * 3, ENV_TILE * 2, count, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        envLayers = count;
        envBytes = double(ENV_TILE) * ENV_TILE * 6.0 * 4.0 * count;
    }
    if (!envFbo) {
        glGenFramebuffers(1, &envFbo);
        glGenRenderbuffers(1, &envDepth);
        glBindRenderbuffer(GL_RENDERBUFFER, envDepth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, ENV_TILE * 3, ENV_TILE * 2);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, envFbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, envDepth);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    for (int k = 0; k < count; ++k) {
        int index = reflective[k];
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, envArray, 0, k);
        Math::Point3D c = gpuItems[index].item->bounds.center();
        double center[3] = {c.x, c.y, c.z};
        Pass pass;
        pass.shadows = true;
        pass.exclude = index; // the object does not see itself
        for (int face = 0; face < 6; ++face) {
            M4 fv = faceView(face, center);
            float m[16];
            toFloat(mul(perspective(1.0, 1.0, FACE_NEAR, ENV_FAR), fv), m);
            int tx = (face % 3) * ENV_TILE, ty = (face / 3) * ENV_TILE;
            glViewport(tx, ty, ENV_TILE, ENV_TILE);
            glScissor(tx, ty, ENV_TILE, ENV_TILE);
            glClearColor(view->background[0], view->background[1], view->background[2], 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            double forward[3] = {fv.m[2][0], fv.m[2][1], fv.m[2][2]};
            drawScene(m, center, forward, pass);
        }
        gpuItems[index].envLayer = k;
    }
    glDisable(GL_SCISSOR_TEST);
}

// True mirror image for reflective planes: the scene reflected through the plane, seen by the
// real camera, clipped on the camera's side. Depends on the camera, so redone every frame.
void Viewport::renderMirrors(int width, int height, const float viewProj[16], const double eye[3], const double forward[3])
{
    int count = 0;
    for (std::size_t i = 0; i < gpuItems.size(); ++i) {
        GpuItem &g = gpuItems[i];
        g.planar = -1;
        if (g.vertexCount == 0 || !g.item->planar || g.item->reflection <= 0.0f || count >= MAX_PLANAR)
            continue;
        Mirror &mirror = mirrors[count];
        if (!mirror.fbo) {
            glGenFramebuffers(1, &mirror.fbo);
            glGenTextures(1, &mirror.color);
            glGenRenderbuffers(1, &mirror.depth);
        }
        if (mirror.width != width || mirror.height != height) {
            glBindTexture(GL_TEXTURE_2D, mirror.color);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindRenderbuffer(GL_RENDERBUFFER, mirror.depth);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
            glBindFramebuffer(GL_FRAMEBUFFER, mirror.fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mirror.color, 0);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, mirror.depth);
            mirror.width = width;
            mirror.height = height;
        }
        const float *n = g.item->planeNormal, *p0 = g.item->planePoint;
        double nd = double(n[0]) * p0[0] + double(n[1]) * p0[1] + double(n[2]) * p0[2];
        // Reflection through the plane: x' = x - 2 (n.x - n.p0) n
        float reflectM[16];
        M4 r;
        for (int a = 0; a < 3; ++a) {
            for (int c = 0; c < 3; ++c)
                r.m[a][c] = (a == c ? 1.0 : 0.0) - 2.0 * n[a] * n[c];
            r.m[a][3] = 2.0 * nd * n[a];
        }
        toFloat(r, reflectM);
        double side = double(n[0]) * eye[0] + double(n[1]) * eye[1] + double(n[2]) * eye[2] - nd;
        double sign = side >= 0 ? 1.0 : -1.0;
        double mirroredEye[3], mirroredForward[3];
        for (int a = 0; a < 3; ++a) {
            mirroredEye[a] = eye[a] - 2.0 * side * n[a];
            mirroredForward[a] = forward[a] - 2.0 * (n[0] * forward[0] + n[1] * forward[1] + n[2] * forward[2]) * n[a];
        }
        Pass pass;
        pass.shadows = true;
        pass.environment = true;   // reflective objects seen in the mirror keep their own reflections
        pass.planar = false;       // one bounce: no mirror inside the mirror
        pass.exclude = int(i);
        pass.pre = reflectM;
        pass.clip = true;          // only what is on the camera's side of the plane is reflected
        pass.clipPlane[0] = float(sign * n[0]);
        pass.clipPlane[1] = float(sign * n[1]);
        pass.clipPlane[2] = float(sign * n[2]);
        pass.clipPlane[3] = float(-sign * nd + 1e-4);
        glBindFramebuffer(GL_FRAMEBUFFER, mirror.fbo);
        glViewport(0, 0, width, height);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(view->background[0], view->background[1], view->background[2], 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glEnable(GL_CLIP_DISTANCE0);
        drawScene(viewProj, mirroredEye, mirroredForward, pass);
        glDisable(GL_CLIP_DISTANCE0);
        g.planar = count++;
    }
    lastStats.planarReflectors = count;
}

void Viewport::updateLighting()
{
    auto start = std::chrono::steady_clock::now();
    GLint previous = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous);
    renderShadows();
    renderEnvironments();
    float pixel[4];
    glBindFramebuffer(GL_FRAMEBUFFER, envFbo ? envFbo : 0);
    if (envFbo)
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_FLOAT, pixel); // waits for the GPU (timing)
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(previous));
    lightingDirty = false;
    lastStats.lightingMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    lastStats.textureMB = (shadowBytes + envBytes) / (1024.0 * 1024.0);
}

bool Viewport::ensureMsaa(int width, int height)
{
    if (maxSamples == 0)
        glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
    int samples = std::min(4, maxSamples);
    if (samples < 2)
        return false; // MSAA not available: plain rendering
    if (msaaFbo && msaaWidth == width && msaaHeight == height)
        return true;
    if (!msaaFbo) {
        glGenFramebuffers(1, &msaaFbo);
        glGenRenderbuffers(1, &msaaColor);
        glGenRenderbuffers(1, &msaaDepth);
    }
    glBindRenderbuffer(GL_RENDERBUFFER, msaaColor);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, msaaDepth);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, width, height);
    GLint previous = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous);
    glBindFramebuffer(GL_FRAMEBUFFER, msaaFbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, msaaColor);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, msaaDepth);
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(previous));
    msaaWidth = width;
    msaaHeight = height;
    lastStats.samples = ok ? samples : 0;
    return ok;
}

// ---------------- Main view ----------------

void Viewport::render(int x, int y, int width, int height, const OrbitCamera &camera,
    const std::optional<NodePath> &selection, bool interacting, bool animating)
{
    if (width <= 0 || height <= 0 || !view)
        return;
    lastStats.total = int(gpuItems.size());

    // View * projection for a left-handed camera looking along +forward.
    double eye[3], r[3], u[3], f[3];
    camera.basis(eye, r, u, f);
    double aspect = static_cast<double>(width) / height;
    double focal = 1.0 / std::tan(camera.fov * PI / 360.0);
    const double nearZ = 0.05, farZ = 2000.0;
    M4 v;
    for (int k = 0; k < 3; ++k) {
        v.m[0][k] = r[k];
        v.m[1][k] = u[k];
        v.m[2][k] = f[k];
    }
    v.m[0][3] = -dot3(r, eye);
    v.m[1][3] = -dot3(u, eye);
    v.m[2][3] = -dot3(f, eye);
    float viewProj[16];
    toFloat(mul(perspective(focal, aspect, nearZ, farZ), v), viewProj);
    Frustum frustum = camera.frustum(aspect, nearZ, farZ);

    GLint target = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &target);
    if (qualityMode && lightingDirty && !interacting) {
        if (animating) {
            // Playback: the shadows follow the objects (cheap), the environment maps wait for the
            // end of the playback (lightingDirty stays set).
            renderShadows();
        } else {
            updateLighting(); // shadows / environment maps follow the scene, not the camera
        }
    }
    lastStats.lightingPending = qualityMode && lightingDirty && !animating;
    if (qualityMode)
        renderMirrors(width, height, viewProj, eye, f); // mirror images follow the camera
    else
        lastStats.planarReflectors = 0;
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(target));

    bool msaa = qualityMode && ensureMsaa(width, height);
    if (!msaa)
        lastStats.samples = 0;
    Pass pass;
    pass.shadows = qualityMode;
    pass.environment = qualityMode;
    pass.planar = qualityMode;
    pass.frustum = &frustum;
    pass.viewSize[0] = float(width);
    pass.viewSize[1] = float(height);
    if (msaa) {
        glBindFramebuffer(GL_FRAMEBUFFER, msaaFbo);
        glViewport(0, 0, width, height);
        glDisable(GL_SCISSOR_TEST);
    } else {
        glViewport(x, y, width, height);
        glEnable(GL_SCISSOR_TEST);
        glScissor(x, y, width, height);
        pass.viewOrigin[0] = float(x);
        pass.viewOrigin[1] = float(y);
    }
    glClearColor(view->background[0], view->background[1], view->background[2], 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);
    lastStats.drawn = drawScene(viewProj, eye, f, pass);

    // Selection: yellow bounding box drawn on top
    if (selection) {
        RayTracer::AABB box;
        for (const GpuItem &g : gpuItems)
            if (isPrefix(*selection, g.item->path) && !g.item->unbounded)
                box.expand(g.item->bounds);
        if (box.min.x <= box.max.x) {
            std::vector<float> lines;
            static const int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7},
                {0, 4}, {1, 5}, {2, 6}, {3, 7}};
            for (const auto &e : edges)
                for (int k = 0; k < 2; ++k) {
                    int i = e[k];
                    lines.push_back(float((i & 1) ? box.max.x : box.min.x));
                    lines.push_back(float((i & 2) ? box.max.y : box.min.y));
                    lines.push_back(float((i & 4) ? box.max.z : box.min.z));
                }
            glDisable(GL_DEPTH_TEST);
            float yellow[4] = {1.0f, 0.85f, 0.1f, 1.0f};
            glUniform4fv(glGetUniformLocation(program, "uColor"), 1, yellow);
            glUniform1i(glGetUniformLocation(program, "uUnlit"), 1);
            glUniform1i(glGetUniformLocation(program, "uUsePre"), 0);
            static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            glUniformMatrix4fv(glGetUniformLocation(program, "uModel"), 1, GL_TRUE, identity);
            glBindVertexArray(boxVao);
            glBindBuffer(GL_ARRAY_BUFFER, boxVbo);
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(lines.size() * sizeof(float)), lines.data(), GL_STATIC_DRAW);
            glDrawArrays(GL_LINES, 0, GLsizei(lines.size() / 3));
            glEnable(GL_DEPTH_TEST);
        }
    }
    glBindVertexArray(0);
    glUseProgram(0);
    if (msaa) {
        // Resolve the multisampled image into the target framebuffer, inside the view rectangle
        glBindFramebuffer(GL_READ_FRAMEBUFFER, msaaFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(target));
        glDisable(GL_SCISSOR_TEST);
        glBlitFramebuffer(0, 0, width, height, x, y, x + width, y + height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, GLuint(target));
    }
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
}
