// The GPU raytracer: one compute shader that follows the CPU code step by step
// (Scene::traceRay, the lights, MaterialPrimitive, the primitives' hit functions, renderPixel),
// in single precision. The comments name the CPU function each part mirrors.
//
// The text is split in pieces (compilers limit the length of one string literal). The Perlin
// permutation table comes from PerlinTexture in a buffer (gpurenderer.cpp), so both share it.
#include "gpu/gpurenderer.hpp"
#include <sstream>

namespace {
    const char *const HEADER = R"GLSL(#version 430
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(std430, binding = 0) readonly buffer ObjectBuffer { vec4 objects[]; };
layout(std430, binding = 1) readonly buffer NodeBuffer { vec4 nodes[]; };
layout(std430, binding = 2) readonly buffer TransformBuffer { vec4 xforms[]; };
layout(std430, binding = 3) readonly buffer MaterialBuffer { vec4 materials[]; };
layout(std430, binding = 4) readonly buffer LightBuffer { vec4 lights[]; };
layout(std430, binding = 5) readonly buffer ExtraBuffer { vec4 extra[]; };
layout(std430, binding = 6) readonly buffer TexelBuffer { uint texels[]; };
layout(std430, binding = 7) writeonly buffer PixelBuffer { float pixels[]; };

uniform ivec2 uImageSize;          // width, height of the image (pixels)
layout(std430, binding = 8) buffer CounterBuffer { uint nextItem; }; // pixels taken in this dispatch
layout(std430, binding = 9) readonly buffer PermutationBuffer { int permutation[]; }; // PerlinTexture

uniform ivec2 uBlocks;             // 8x8 blocks across, total number of blocks
uniform int uItemStart;            // first pixel of this dispatch (64 per block, in the shuffled order)
uniform int uItemCount;            // number of pixels of this dispatch
uniform int uBlockStride;          // shuffles the blocks: block = (index * stride) % total
uniform vec3 uCameraOrigin;
uniform vec3 uScreenOffset;        // bottom-left corner of the screen, relative to the camera
uniform vec3 uScreenH;
uniform vec3 uScreenV;
uniform int uSamplesPerAxis;
uniform int uAdaptiveDepth;        // < 0: regular sampling
uniform float uAdaptiveThreshold;
uniform vec3 uBackground;
uniform int uUnboundedCount;
uniform int uNodeCount;
uniform int uLightCount;
uniform uint uSeed;

const int OBJECT_STRIDE = 6;
const int TRANSFORM_STRIDE = 18;
const int MATERIAL_STRIDE = 6;
const int LIGHT_STRIDE = 3;
const int FLAG_LOCAL = 1;

const int SPHERE = 0, PLANE = 1, CYLINDER = 2, CONE = 3, LIMITED_CYLINDER = 4, LIMITED_CONE = 5, DISK = 6,
    TRIANGLE = 7, TORUS = 8, TANGLECUBE = 9, MOBIUS = 10, MANDELBULB = 11, RINGS = 12;
const int AMBIENT = 0, DIRECTIONAL = 1, POINT_LIGHT = 2, OCCLUSION = 3;
const int CHESSBOARD = 1, PERLIN = 2, IMAGE_TEXTURE = 3;
const int PLANAR = 0, SPHERICAL = 1, CYLINDRICAL = 2;

const int MAX_DEPTH = 10;              // Scene::MAX_DEPTH
const float SHADOW_EPSILON = 1e-4;     // Scene::SHADOW_EPSILON
const float PI = 3.14159265358979;
const float INF = 1e30;
)GLSL";

    const char *const COMMON = R"GLSL(
// ---------------- Helpers ----------------

int bitsToInt(float f) { return floatBitsToInt(f); }

// Affine transform stored as three rows (xforms[row .. row + 2])
vec3 xPoint(int row, vec3 p)
{
    return vec3(dot(xforms[row].xyz, p) + xforms[row].w, dot(xforms[row + 1].xyz, p) + xforms[row + 1].w,
        dot(xforms[row + 2].xyz, p) + xforms[row + 2].w);
}

vec3 xVector(int row, vec3 v)
{
    return vec3(dot(xforms[row].xyz, v), dot(xforms[row + 1].xyz, v), dot(xforms[row + 2].xyz, v));
}

vec3 normalizeOrKeep(vec3 v)
{
    float len = length(v);
    return len > 0.0 ? v / len : v;
}

// Offset of the secondary rays: SHADOW_EPSILON, larger far from the origin where single precision
// cannot represent it (identical within 100 units of the origin)
float offsetAt(vec3 p)
{
    vec3 a = abs(p);
    return max(SHADOW_EPSILON, 1e-6 * max(a.x, max(a.y, a.z)));
}

float atan2Safe(float y, float x)
{
    return (x == 0.0 && y == 0.0) ? 0.0 : atan(y, x);
}

// Random numbers for the ambient occlusion (PCG hash)
uint rngState;

float random01()
{
    rngState = rngState * 747796405u + 2891336453u;
    uint w = ((rngState >> ((rngState >> 28u) + 4u)) ^ rngState) * 277803737u;
    return float((w >> 22u) ^ w) * (1.0 / 4294967296.0);
}

// Implicit::boundingSphere, written to keep its precision far from the object
bool boundingSphere(vec3 o, vec3 d, float radius, float minT, out float tStart, out float tEnd)
{
    float b = dot(o, d);
    vec3 h = o - b * d;
    float disc = radius * radius - dot(h, h);
    tStart = 0.0;
    tEnd = 0.0;
    if (disc < 0.0)
        return false;
    float sq = sqrt(disc);
    tStart = max(-b - sq, minT);
    tEnd = -b + sq;
    return tEnd > tStart;
}

// ---------------- Implicit surfaces (implicit_shapes.cpp, torus.cpp) ----------------

float implicitValue(int type, int b, vec3 p)
{
    if (type == TORUS) {
        float R2 = objects[b + 2].w * objects[b + 2].w;
        float r2 = objects[b + 3].x * objects[b + 3].x;
        float k = dot(p, p) + R2 - r2;
        return k * k - 4.0 * R2 * (p.x * p.x + p.y * p.y);
    }
    if (type == TANGLECUBE) {
        vec3 q = p * p;
        return q.x * q.x - 5.0 * q.x + q.y * q.y - 5.0 * q.y + q.z * q.z - 5.0 * q.z + 11.8;
    }
    float R = objects[b + 2].w; // MOBIUS
    return -R * R * p.y + p.x * p.x * p.y + p.y * p.y * p.y - 2.0 * R * p.x * p.z - 2.0 * p.x * p.x * p.z
        - 2.0 * p.y * p.y * p.z + p.y * p.z * p.z;
}

bool implicitAccept(int type, int b, vec3 p)
{
    if (type != MOBIUS)
        return true;
    float R = objects[b + 2].w, w = objects[b + 3].x;
    float dr = sqrt(p.x * p.x + p.y * p.y) - R;
    return dr * dr + p.z * p.z <= w * w;
}

// Implicit::march: fixed steps, bisection of each sign change, first accepted root.
// The march starts from the entry point (o + d * tStart) to keep the precision. Stepping and
// bisection share one loop, so the implicit function is evaluated in one place (GLSL inlines
// every call: one call site keeps the program small).
float march(int type, int b, vec3 o, vec3 d, float tStart, float tEnd, float stepSize)
{
    vec3 start = o + d * tStart;
    float range = tEnd - tStart;
    int steps = clamp(int(ceil(range / stepSize)), 8, 4000);
    float stepLength = range / float(steps);
    float prevT = 0.0, prevF = 0.0;
    float lo = 0.0, hi = 0.0, flo = 0.0, nextT = 0.0, nextF = 0.0;
    bool bisecting = false;
    int k = 0;
    for (int i = 0; i <= steps;) {
        float t = bisecting ? 0.5 * (lo + hi) : stepLength * float(i);
        float value = implicitValue(type, b, start + d * t);
        if (bisecting) {
            // 40 halvings on the CPU; single precision stops shrinking much sooner
            bool exhausted = t == lo || t == hi;
            if ((value > 0.0) == (flo > 0.0)) {
                lo = t;
                flo = value;
            } else {
                hi = t;
            }
            if (++k < 40 && !exhausted)
                continue;
            float root = 0.5 * (lo + hi);
            if (implicitAccept(type, b, start + d * root))
                return tStart + root;
            bisecting = false;
            prevT = nextT;
            prevF = nextF;
            ++i;
        } else if (i > 0 && (prevF > 0.0) != (value > 0.0)) {
            bisecting = true;
            lo = prevT;
            hi = t;
            flo = prevF;
            nextT = t;
            nextF = value;
            k = 0;
        } else {
            prevT = t;
            prevF = value;
            ++i;
        }
    }
    return -1.0;
}

// Mandelbulb::distanceEstimate
float mandelbulbDE(vec3 p, float power, int iterations)
{
    vec3 z = p;
    float dr = 1.0;
    float r = 0.0;
    for (int i = 0; i < iterations; ++i) {
        r = length(z);
        if (r > 2.0)
            break;
        if (r < 1e-12)
            return 0.0;
        float theta = acos(clamp(z.z / r, -1.0, 1.0));
        float phi = atan2Safe(z.y, z.x);
        dr = pow(r, power - 1.0) * power * dr + 1.0;
        float zr = pow(r, power);
        theta *= power;
        phi *= power;
        z = vec3(sin(theta) * cos(phi), sin(phi) * sin(theta), cos(theta)) * zr + p;
    }
    if (r < 1e-12)
        return 0.0;
    return 0.5 * log(r) * r / dr;
}
)GLSL";

    const char *const PRIMITIVES = R"GLSL(
// ---------------- Intersections, in the object's own space ----------------
// Each returns the ray parameter (in units of d, as on the CPU) or -1.

float hitSphere(int b, vec3 o, vec3 d)
{
    vec4 s = objects[b + 2];
    float len = length(d);
    vec3 dn = d / len;
    vec3 oc = o - s.xyz;
    float bq = dot(oc, dn);
    vec3 h = oc - bq * dn;
    float disc = s.w * s.w - dot(h, h);
    if (disc < 0.0)
        return -1.0;
    float sq = sqrt(disc);
    float t = (-bq - sq) / len;
    if (t < 0.001)
        t = (-bq + sq) / len;
    return t > 0.001 ? t : -1.0;
}

float hitPlane(int b, vec3 o, vec3 d)
{
    vec3 n = objects[b + 3].xyz;
    float denom = dot(n, d);
    if (abs(denom) < 1e-6)
        return -1.0;
    float t = dot(objects[b + 2].xyz - o, n) / denom;
    return t > 0.001 ? t : -1.0;
}

// Roots of |op + t * dp| = radius in the plane perpendicular to the axis (unit-direction units)
bool cylinderRoots(vec3 op, vec3 dp, float radius, float minA, out float t1, out float t2)
{
    t1 = -1.0;
    t2 = -1.0;
    float a = dot(dp, dp);
    if (a < minA)
        return false;
    float sa = sqrt(a);
    vec3 u = dp / sa;
    float bq = dot(op, u);
    vec3 h = op - bq * u;
    float disc = radius * radius - dot(h, h);
    if (disc < 0.0)
        return false;
    float sq = sqrt(disc);
    t1 = (-bq - sq) / sa;
    t2 = (-bq + sq) / sa;
    return true;
}

float hitCylinder(int b, vec3 o, vec3 d)
{
    vec4 c = objects[b + 2];
    vec3 axis = objects[b + 3].xyz;
    float len = length(d);
    vec3 dn = d / len;
    vec3 oc = o - c.xyz;
    float t1, t2;
    if (!cylinderRoots(oc - axis * dot(axis, oc), dn - axis * dot(axis, dn), c.w, 1e-6, t1, t2))
        return -1.0;
    float t = t1 > 0.001 ? t1 : t2;
    return t > 0.001 ? t / len : -1.0;
}

float hitCone(int b, vec3 o, vec3 d)
{
    vec4 p = objects[b + 2]; // apex, height
    vec4 q = objects[b + 3]; // axis, base radius
    float len = length(d);
    vec3 dn = d / len;
    vec3 oc = o - p.xyz;
    float cos2 = p.w * p.w / (q.w * q.w + p.w * p.w);
    float dOA = dot(oc, q.xyz), dDA = dot(dn, q.xyz);
    float a = dDA * dDA - cos2;
    float bb = 2.0 * (dOA * dDA - cos2 * dot(oc, dn));
    float c = dOA * dOA - cos2 * dot(oc, oc);
    float disc = bb * bb - 4.0 * a * c;
    if (disc < 0.0 || abs(a) < 1e-6)
        return -1.0;
    float sq = sqrt(disc);
    float t1 = (-bb - sq) / (2.0 * a), t2 = (-bb + sq) / (2.0 * a);
    float t;
    if (t1 > 0.001 && t2 > 0.001)
        t = min(t1, t2);
    else
        t = t1 > 0.001 ? t1 : (t2 > 0.001 ? t2 : -1.0);
    return t > 0.0 ? t / len : -1.0;
}

// part: 0 side, 1 cap at the centre, 2 cap at the other end
float hitLimitedCylinder(int b, vec3 o, vec3 d, out int part)
{
    vec4 c = objects[b + 2]; // centre, radius
    vec4 q = objects[b + 3]; // axis, height
    vec3 axis = q.xyz;
    float len = length(d);
    vec3 dn = d / len;
    vec3 oc = o - c.xyz;
    float best = -1.0;
    part = 0;
    float r0, r1;
    if (cylinderRoots(oc - axis * dot(axis, oc), dn - axis * dot(axis, dn), c.w, 1e-12, r0, r1)) {
        for (int k = 0; k < 2; ++k) {
            float t = k == 0 ? r0 : r1;
            if (t <= 1e-4 || (best > 0.0 && t >= best))
                continue;
            float h = dot(oc + dn * t, axis);
            if (h < 0.0 || h > q.w)
                continue;
            best = t;
            part = 0;
        }
    }
    float denom = dot(dn, axis);
    if (abs(denom) > 1e-12) {
        for (int k = 0; k < 2; ++k) {
            float capH = k == 0 ? 0.0 : q.w;
            float t = (capH - dot(oc, axis)) / denom;
            if (t <= 1e-4 || (best > 0.0 && t >= best))
                continue;
            vec3 radial = oc + dn * t - axis * capH;
            if (dot(radial, radial) > c.w * c.w)
                continue;
            best = t;
            part = 1 + k;
        }
    }
    return best > 0.0 ? best / len : -1.0;
}

// part: 0 side, 1 base
float hitLimitedCone(int b, vec3 o, vec3 d, out int part)
{
    vec4 p = objects[b + 2]; // apex, height
    vec4 q = objects[b + 3]; // axis, base radius
    vec3 axis = q.xyz;
    float len = length(d);
    vec3 dn = d / len;
    vec3 oc = o - p.xyz;
    float cos2 = p.w * p.w / (q.w * q.w + p.w * p.w);
    float dOA = dot(oc, axis), dDA = dot(dn, axis);
    float best = -1.0;
    part = 0;
    float a = dDA * dDA - cos2;
    float bb = 2.0 * (dOA * dDA - cos2 * dot(oc, dn));
    float c = dOA * dOA - cos2 * dot(oc, oc);
    float disc = bb * bb - 4.0 * a * c;
    if (abs(a) > 1e-12 && disc >= 0.0) {
        float sq = sqrt(disc);
        for (int k = 0; k < 2; ++k) {
            float t = (-bb + (k == 0 ? -sq : sq)) / (2.0 * a);
            if (t <= 1e-4 || (best > 0.0 && t >= best))
                continue;
            float m = dot(oc + dn * t, axis);
            if (m < 0.0 || m > p.w)
                continue;
            best = t;
            part = 0;
        }
    }
    if (abs(dDA) > 1e-12) {
        float t = (p.w - dOA) / dDA;
        if (t > 1e-4 && (best < 0.0 || t < best)) {
            vec3 radial = oc + dn * t - axis * p.w;
            if (dot(radial, radial) <= q.w * q.w) {
                best = t;
                part = 1;
            }
        }
    }
    return best > 0.0 ? best / len : -1.0;
}

float hitDisk(int b, vec3 o, vec3 d)
{
    vec4 c = objects[b + 2]; // centre, radius
    vec3 n = objects[b + 3].xyz;
    float len = length(d);
    vec3 dn = d / len;
    float denom = dot(n, dn);
    if (abs(denom) < 1e-6)
        return -1.0;
    float t = dot(c.xyz - o, n) / denom;
    if (!(t > 0.001))
        return -1.0;
    if (length(o + dn * t - c.xyz) > c.w)
        return -1.0;
    return t / len;
}

// Möller-Trumbore in world space (the encoder moved the vertices). The tiny tolerance on the
// barycentric coordinates closes the cracks single precision would open between neighbours.
float hitTriangle(int b, vec3 o, vec3 d)
{
    vec3 p0 = objects[b + 2].xyz, e1 = objects[b + 3].xyz, e2 = objects[b + 4].xyz;
    vec3 h = cross(d, e2);
    float a = dot(e1, h);
    if (abs(a) < 1e-20)
        return -1.0;
    float f = 1.0 / a;
    vec3 s = o - p0;
    float u = f * dot(s, h);
    const float EDGE = 1e-6;
    if (u < -EDGE || u > 1.0 + EDGE)
        return -1.0;
    vec3 q = cross(s, e1);
    float v = f * dot(d, q);
    if (v < -EDGE || u + v > 1.0 + EDGE)
        return -1.0;
    float t = f * dot(e2, q);
    return t > 1e-4 ? t : -1.0;
}

// Torus::hit, Tanglecube::hit, MobiusStrip::hit: bounding sphere, march, bisection
float hitImplicit(int type, int b, vec3 ro, vec3 d)
{
    float len = length(d);
    if (len < 1e-12)
        return -1.0;
    vec3 dn = d / len;
    vec4 c = objects[b + 2];
    float second = objects[b + 3].x;
    float scale = 1.0, radius, step;
    if (type == TORUS) {           // centre, major radius; minor radius
        radius = c.w + second;
        step = second * 0.25;
    } else if (type == TANGLECUBE) { // centre, scale
        scale = c.w;
        radius = 3.6;
        step = 0.04;
    } else {                       // MOBIUS: centre, radius; half width
        radius = c.w + second;
        step = second * 0.05;
    }
    vec3 o = (ro - c.xyz) / scale;
    float tStart, tEnd;
    if (!boundingSphere(o, dn, radius, 1e-4 / scale, tStart, tEnd))
        return -1.0;
    float t = march(type, b, o, dn, tStart, tEnd, step);
    return t < 0.0 ? -1.0 : t * scale / len;
}

// Mandelbulb::hit: sphere tracing with a precision that grows with the distance
float hitMandelbulb(int b, vec3 ro, vec3 d)
{
    float len = length(d);
    if (len < 1e-12)
        return -1.0;
    vec3 dn = d / len;
    vec4 c = objects[b + 2]; // centre, scale
    vec4 q = objects[b + 3]; // power, iterations, bound radius
    vec3 o = (ro - c.xyz) / c.w;
    float tStart, tEnd;
    if (!boundingSphere(o, dn, q.z, 1e-4 / c.w, tStart, tEnd))
        return -1.0;
    vec3 start = o + dn * tStart;
    int iterations = int(q.y);
    float t = tStart;
    for (int i = 0; i < 300 && t < tEnd; ++i) {
        float dist = mandelbulbDE(start + dn * (t - tStart), q.x, iterations);
        if (dist < max(2e-4, 1e-3 * t))
            return t * c.w / len;
        t += dist;
    }
    return -1.0;
}

// PlanetRings::hit (`part`: the sample of the radial profile)
float hitRings(int b, vec3 o, vec3 d, out int part)
{
    vec4 c = objects[b + 2]; // centre, planet radius
    vec4 q = objects[b + 3]; // first, last, profile offset, samples
    part = 0;
    if (abs(d.y) < 1e-12)
        return -1.0;
    float t = (c.y - o.y) / d.y;
    if (t * length(d) < 1e-4)
        return -1.0;
    vec3 p = o + d * t;
    float r = length(p.xz - c.xz) / c.w;
    if (r < q.x || r >= q.y)
        return -1.0;
    int samples = int(q.w);
    int index = min(samples - 1, int((r - q.x) / (q.y - q.x) * float(samples)));
    if (extra[int(q.z) + index].w < 0.01)
        return -1.0; // a gap: the ray goes through
    part = index;
    return t;
}
)GLSL";

    const char *const TRAVERSAL = R"GLSL(
// ---------------- Scene queries (Group::hit, Scene::raycast) ----------------

struct Hit {
    float t;
    int index;
    int part;
};

float intersectObject(int index, vec3 ro, vec3 rd, out int part)
{
    int b = index * OBJECT_STRIDE;
    ivec4 h = floatBitsToInt(objects[b]);
    vec3 o = ro, d = rd;
    if ((h.w & FLAG_LOCAL) != 0) {
        int x = h.y * TRANSFORM_STRIDE;
        o = xPoint(x, ro);
        d = xVector(x, rd);
    }
    part = 0;
    switch (h.x) {
        case SPHERE: return hitSphere(b, o, d);
        case PLANE: return hitPlane(b, o, d);
        case CYLINDER: return hitCylinder(b, o, d);
        case CONE: return hitCone(b, o, d);
        case LIMITED_CYLINDER: return hitLimitedCylinder(b, o, d, part);
        case LIMITED_CONE: return hitLimitedCone(b, o, d, part);
        case DISK: return hitDisk(b, o, d);
        case TRIANGLE: return hitTriangle(b, o, d);
        case TORUS:
        case TANGLECUBE:
        case MOBIUS: return hitImplicit(h.x, b, o, d);
        case MANDELBULB: return hitMandelbulb(b, o, d);
        case RINGS: return hitRings(b, o, d, part);
    }
    return -1.0;
}

// Slab test (AABB::intersect): entry distance or -1
float boxEntry(int node, vec3 o, vec3 invDir, float tMax)
{
    vec3 t0 = (nodes[node * 2].xyz - o) * invDir;
    vec3 t1 = (nodes[node * 2 + 1].xyz - o) * invDir;
    vec3 tNear = min(t0, t1), tFar = max(t0, t1);
    float tmin = max(max(tNear.x, tNear.y), max(tNear.z, 0.0));
    float tmax = min(min(tFar.x, tFar.y), min(tFar.z, tMax));
    return tmax >= tmin ? tmin : -1.0;
}

// Closest object along the ray: the unbounded objects, then the leaves of the BVH (nearer child
// first). One loop walks both, so intersectObject is written once in the program.
Hit raycast(vec3 ro, vec3 rd)
{
    Hit best;
    best.t = INF;
    best.index = -1;
    best.part = 0;
    vec3 safe = mix(rd, vec3(1e-20), lessThan(abs(rd), vec3(1e-20)));
    vec3 invDir = 1.0 / safe;
    // (node, entry distance) pairs: one local memory slot each (the BVH is at most 30 levels deep)
    vec2 stack[32];
    int sp = 0;
    int i = 0, end = uUnboundedCount;
    bool treeStarted = false;
    while (true) {
        if (i < end) {
            int part;
            float t = intersectObject(i, ro, rd, part);
            if (t > 0.0 && t < best.t) {
                best.t = t;
                best.index = i;
                best.part = part;
            }
            ++i;
            continue;
        }
        if (!treeStarted) {
            treeStarted = true;
            float rootT = uNodeCount > 0 ? boxEntry(0, ro, invDir, best.t) : -1.0;
            if (rootT >= 0.0) {
                stack[0] = vec2(0.0, rootT);
                sp = 1;
            }
        }
        // Next leaf of the tree
        bool leaf = false;
        while (sp > 0 && !leaf) {
            --sp;
            if (stack[sp].y > best.t)
                continue;
            int node = int(stack[sp].x);
            ivec2 info = ivec2(floatBitsToInt(nodes[node * 2].w), floatBitsToInt(nodes[node * 2 + 1].w));
            if (info.y > 0) {
                i = info.x;
                end = info.x + info.y;
                leaf = true;
                continue;
            }
            int left = info.x, right = info.x + 1;
            float tl = boxEntry(left, ro, invDir, best.t);
            float tr = boxEntry(right, ro, invDir, best.t);
            vec2 l = vec2(float(left), tl), r = vec2(float(right), tr);
            if (tl >= 0.0 && tr >= 0.0) {
                bool leftFirst = tl <= tr;
                stack[sp] = leftFirst ? r : l;
                stack[sp + 1] = leftFirst ? l : r;
                sp += 2;
            } else if (tl >= 0.0) {
                stack[sp++] = l;
            } else if (tr >= 0.0) {
                stack[sp++] = r;
            }
        }
        if (!leaf)
            break;
    }
    return best;
}

// Opacity of the object hit (the colour's alpha; the ring profile for planet rings)
float alphaOf(Hit h)
{
    int b = h.index * OBJECT_STRIDE;
    if (floatBitsToInt(objects[b].x) == RINGS)
        return extra[int(objects[b + 3].z) + h.part].w;
    return objects[b + 1].w;
}
)GLSL";

    const char *const MATERIALS = R"GLSL(
// ---------------- Surface: normal, colour, material (MaterialPrimitive) ----------------

struct Surface {
    vec3 p;
    vec3 n;
    vec4 color;
    int material;
};

// Normal in the object's own space, as computed by its hit function
vec3 localNormal(int type, int b, vec3 o, vec3 d, vec3 p, int part, inout vec4 color)
{
    vec4 p2 = objects[b + 2], p3 = objects[b + 3];
    if (type == SPHERE)
        return normalize(p - p2.xyz);
    if (type == PLANE || type == DISK)
        return dot(p3.xyz, d) > 0.0 ? -p3.xyz : p3.xyz;
    if (type == CYLINDER) {
        vec3 c = p - p2.xyz;
        return normalize(c - p3.xyz * dot(c, p3.xyz));
    }
    if (type == CONE) {
        float cos2 = p2.w * p2.w / (p3.w * p3.w + p2.w * p2.w);
        vec3 a = p - p2.xyz;
        vec3 n = a * cos2 - p3.xyz * dot(a, p3.xyz);
        return length(n) < 1e-6 ? p3.xyz : normalize(n);
    }
    if (type == LIMITED_CYLINDER) {
        if (part == 1)
            return -p3.xyz;
        if (part == 2)
            return p3.w == 0.0 ? -p3.xyz : p3.xyz;
        vec3 c = p - p2.xyz;
        return normalize(c - p3.xyz * dot(c, p3.xyz));
    }
    if (type == LIMITED_CONE) {
        if (part == 1)
            return p3.xyz;
        float cos2 = p2.w * p2.w / (p3.w * p3.w + p2.w * p2.w);
        vec3 a = p - p2.xyz;
        vec3 n = a * cos2 - p3.xyz * dot(a, p3.xyz);
        return length(n) < 1e-12 ? p3.xyz : normalize(n);
    }
    vec3 g = vec3(0.0, 0.0, 1.0);
    if (type == TORUS) {
        vec3 q = p - p2.xyz;
        float R2 = p2.w * p2.w, r2 = p3.x * p3.x;
        float k = dot(q, q) + R2 - r2;
        g = vec3(4.0 * k * q.x - 8.0 * R2 * q.x, 4.0 * k * q.y - 8.0 * R2 * q.y, 4.0 * k * q.z);
    } else if (type == TANGLECUBE) {
        vec3 q = (p - p2.xyz) / p2.w;
        g = 4.0 * q * q * q - 10.0 * q;
    } else if (type == MOBIUS) {
        vec3 q = p - p2.xyz;
        float R = p2.w;
        g = vec3(2.0 * q.x * q.y - 2.0 * R * q.z - 4.0 * q.x * q.z,
            -R * R + q.x * q.x + 3.0 * q.y * q.y - 4.0 * q.y * q.z + q.z * q.z,
            -2.0 * R * q.x - 2.0 * q.x * q.x - 2.0 * q.y * q.y + 2.0 * q.y * q.z);
    } else if (type == MANDELBULB) {
        vec3 q = (p - p2.xyz) / p2.w;
        int iterations = int(p3.y);
        // Central differences, in a loop: one copy of the distance estimate
        g = vec3(0.0);
        for (int k = 0; k < 6; ++k) {
            vec3 offset = vec3(0.0);
            float h = (k & 1) == 0 ? 1e-4 : -1e-4;
            offset[k >> 1] = h;
            float value = mandelbulbDE(q + offset, p3.x, iterations);
            g[k >> 1] += (k & 1) == 0 ? value : -value;
        }
    } else if (type == RINGS) {
        vec4 c = extra[int(p3.z) + part];
        color = vec4(min(c.rgb, vec3(255.0)), c.w);
        return vec3(0.0, d.y > 0.0 ? -1.0 : 1.0, 0.0);
    }
    float len = length(g);
    return len < 1e-12 ? vec3(0.0, 0.0, 1.0) : g / len;
}

// Image::sample: bilinear, tiling, v = 0 at the bottom
vec3 texel(int offset, int w, int h, int x, int y)
{
    x = x < 0 ? x + w : (x >= w ? x - w : x);
    y = y < 0 ? y + h : (y >= h ? y - h : y);
    uint t = texels[offset + y * w + x];
    return vec3(float(t & 255u), float((t >> 8u) & 255u), float((t >> 16u) & 255u));
}

vec3 sampleImage(int image, vec2 uv)
{
    ivec4 header = floatBitsToInt(extra[image]);
    int w = header.y, h = header.z;
    float u = uv.x - floor(uv.x), v = uv.y - floor(uv.y);
    float x = u * float(w) - 0.5;
    float y = (1.0 - v) * float(h) - 0.5;
    int x0 = int(floor(x)), y0 = int(floor(y));
    float fx = x - float(x0), fy = y - float(y0);
    vec3 top = mix(texel(header.x, w, h, x0, y0), texel(header.x, w, h, x0 + 1, y0), fx);
    vec3 bottom = mix(texel(header.x, w, h, x0, y0 + 1), texel(header.x, w, h, x0 + 1, y0 + 1), fx);
    return mix(top, bottom, fy);
}

// PerlinTexture::noise (improved Perlin noise) and turbulence
int perm(int i) { return permutation[i & 255]; }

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
    vec3 f = floor(p);
    int X = int(f.x) & 255, Y = int(f.y) & 255, Z = int(f.z) & 255;
    float x = p.x - f.x, y = p.y - f.y, z = p.z - f.z;
    float u = fade(x), v = fade(y), w = fade(z);
    int A = perm(X) + Y, AA = perm(A) + Z, AB = perm(A + 1) + Z;
    int B = perm(X + 1) + Y, BA = perm(B) + Z, BB = perm(B + 1) + Z;
    return mix(mix(mix(grad(perm(AA), x, y, z), grad(perm(BA), x - 1.0, y, z), u),
                   mix(grad(perm(AB), x, y - 1.0, z), grad(perm(BB), x - 1.0, y - 1.0, z), u), v),
               mix(mix(grad(perm(AA + 1), x, y, z - 1.0), grad(perm(BA + 1), x - 1.0, y, z - 1.0), u),
                   mix(grad(perm(AB + 1), x, y - 1.0, z - 1.0), grad(perm(BB + 1), x - 1.0, y - 1.0, z - 1.0), u), v),
               w);
}

float turbulence(vec3 p, int octaves)
{
    float sum = 0.0, frequency = 1.0, amplitude = 1.0, norm = 0.0;
    for (int i = 0; i < octaves; ++i) {
        sum += amplitude * abs(noise(p * frequency));
        norm += amplitude;
        frequency *= 2.0;
        amplitude *= 0.5;
    }
    return sum / norm;
}

// MaterialPrimitive::computeUV (d: point relative to the pivot)
vec2 computeUV(int mapping, float uvScale, vec3 d, vec3 n)
{
    if (mapping == SPHERICAL) {
        float len = length(d);
        vec3 dir = len > 1e-12 ? d / len : vec3(0.0, 1.0, 0.0);
        return vec2(0.5 + atan2Safe(dir.z, dir.x) / (2.0 * PI), 0.5 + asin(clamp(dir.y, -1.0, 1.0)) / PI);
    }
    if (mapping == CYLINDRICAL)
        return vec2(0.5 + atan2Safe(d.z, d.x) / (2.0 * PI), d.y / uvScale);
    vec3 a = abs(n);
    vec2 uv;
    if (a.y >= a.x && a.y >= a.z)
        uv = d.xz;
    else if (a.x >= a.z)
        uv = d.zy;
    else
        uv = d.xy;
    return uv / uvScale;
}

// MaterialPrimitive::hit, in the material's space: texture, then normal map
void applyMaterial(int m, vec3 p, inout vec3 n, inout vec4 color)
{
    int mb = m * MATERIAL_STRIDE;
    vec4 m1 = materials[mb + 1], m2 = materials[mb + 2], m3 = materials[mb + 3], m4 = materials[mb + 4];
    int texType = floatBitsToInt(m1.y), mapping = floatBitsToInt(m1.z);
    int image = floatBitsToInt(m3.w), normalMap = floatBitsToInt(m4.w);
    vec3 pivot = m4.xyz;
    vec2 uv = vec2(0.0);
    if (normalMap >= 0 || texType == IMAGE_TEXTURE)
        uv = computeUV(mapping, m1.w, p - pivot, n);
    if (texType == CHESSBOARD) {
        const float e = 1e-6;
        vec3 cell = floor((p + e) / m2.w);
        int sum = int(cell.x) + int(cell.y) + int(cell.z);
        color.rgb = (sum & 1) == 0 ? m2.rgb : m3.rgb;
    } else if (texType == PERLIN) {
        vec3 q = p * m2.w;
        float t = 0.5 + 0.5 * sin(q.x + 6.0 * turbulence(q, 5));
        color.rgb = m2.rgb * (1.0 - t) + m3.rgb * t;
    } else if (texType == IMAGE_TEXTURE) {
        color.rgb = sampleImage(image, uv);
    }
    if (normalMap < 0)
        return;
    // MaterialPrimitive::applyNormalMap
    vec3 s = sampleImage(normalMap, uv);
    float strength = materials[mb + 5].x;
    float x = (s.x / 255.0 * 2.0 - 1.0) * strength;
    float y = (s.y / 255.0 * 2.0 - 1.0) * strength;
    float z = max(s.z / 255.0 * 2.0 - 1.0, 0.05);
    vec3 N = n, t;
    if (mapping == PLANAR) {
        vec3 a = abs(N);
        if (a.y >= a.x && a.y >= a.z)
            t = vec3(1.0, 0.0, 0.0);
        else if (a.x >= a.z)
            t = vec3(0.0, 0.0, 1.0);
        else
            t = vec3(1.0, 0.0, 0.0);
    } else {
        vec3 d = p - pivot;
        t = vec3(-d.z, 0.0, d.x);
    }
    t = t - N * dot(N, t);
    vec3 bt;
    if (length(t) < 1e-9) {
        vec3 ref = abs(N.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        t = normalize(cross(ref, N));
        bt = cross(N, t);
    } else {
        t = normalize(t);
        bt = cross(N, t);
    }
    vec3 mapped = t * x + bt * y + N * z;
    float len = length(mapped);
    if (len > 1e-12)
        n = mapped / len;
}

// The hit point, normal, colour and material in world space: object space -> material space
// (texture, normal map) -> world space, like the chain of decorators on the CPU
Surface surfaceAt(Hit h, vec3 ro, vec3 rd)
{
    int b = h.index * OBJECT_STRIDE;
    ivec4 header = floatBitsToInt(objects[b]);
    int x = header.y * TRANSFORM_STRIDE;
    Surface s;
    s.color = objects[b + 1];
    s.material = header.z;
    vec3 pM, nM;
    if (header.x == TRIANGLE) {
        pM = xPoint(x + 15, ro + rd * h.t);
        nM = vec3(objects[b + 2].w, objects[b + 3].w, objects[b + 4].w);
    } else {
        vec3 o = ro, d = rd;
        if ((header.w & FLAG_LOCAL) != 0) {
            o = xPoint(x, ro);
            d = xVector(x, rd);
        }
        vec3 pL = o + d * h.t;
        vec3 nL = localNormal(header.x, b, o, d, pL, h.part, s.color);
        pM = xPoint(x + 3, pL);
        nM = normalizeOrKeep(xVector(x + 6, nL));
    }
    if (s.material >= 0)
        applyMaterial(s.material, pM, nM, s.color);
    s.p = xPoint(x + 9, pM);
    s.n = normalizeOrKeep(xVector(x + 12, nM));
    return s;
}
)GLSL";

    const char *const SHADING = R"GLSL(
// ---------------- Lights (lights/*.cpp) and Scene::shadeSurface ----------------

vec3 randomHemisphere(vec3 n)
{
    vec3 d = vec3(0.0, 1.0, 0.0);
    for (int i = 0; i < 64; ++i) {
        vec3 c = vec3(random01(), random01(), random01()) * 2.0 - 1.0;
        float l2 = dot(c, c);
        if (l2 <= 1.0 && l2 >= 1e-12) {
            d = c / sqrt(l2);
            break;
        }
    }
    return dot(d, n) < 0.0 ? -d : d;
}

// ---------------- Scene::traceRay as a state machine ----------------
// The colour of a ray is a weighted sum of the surfaces it reaches: transparency and reflection
// only mix the colour of the next rays linearly, so each next ray is stacked with its weight.
// The rays a surface needs (shadow rays of Scene::transmittance, the ambient occlusion samples of
// AmbientOcclusion::calculateOcclusion) are asked one by one: traceStep() casts at most one ray,
// and main() calls it in a single loop. All the threads of a warp therefore cast their rays
// together, whatever each one is doing (shading, shadows, reflections, its next pixel).

const int TRACE_STACK = 16;
const int Q_SURFACE = 0, Q_SHADOW = 1, Q_OCCLUSION = 2;

// Rays waiting (transparency, refraction, reflection): (origin, weight) and (direction, depth),
// packed in vec4 (each element of a local array takes a whole vec4 slot), and the colour so far
vec4 stackA[TRACE_STACK];
vec4 stackB[TRACE_STACK];
int tsp = 0;
vec3 traceSum = vec3(0.0);
// Current query
int query = Q_SURFACE;
bool nextLight = false; // the surface being shaded goes on with its next light
vec3 qO = vec3(0.0), qD = vec3(0.0);
// Surface being shaded (Scene::shadeSurface)
Surface surf;
vec3 rayDirection = vec3(0.0), diffuse = vec3(0.0), highlight = vec3(0.0);
bool front = true, emissive = false;
float weight = 1.0, reflection = 0.0, ior = 0.0, specular = 0.0, shininess = 32.0;
int depth = 0, light = 0;
// Light being evaluated
vec3 lightColor = vec3(0.0), toLight = vec3(0.0);
float lambert = 0.0, maxDistance = 0.0, transmitted = 1.0, travelled = 0.0;
int steps = 0, samples = 0, done = 0, occluded = 0;

void traceBegin(vec3 o, vec3 d)
{
    stackA[0] = vec4(o, 1.0);
    stackB[0] = vec4(d, float(MAX_DEPTH));
    tsp = 1;
    traceSum = vec3(0.0);
    query = Q_SURFACE;
    nextLight = false;
}

// Next light of the surface that needs a ray (ambient lights add up at once); when every light is
// done, the colour of the surface and its next rays (transparency / refraction, reflection)
void advanceLights()
{
    nextLight = false;
    query = -1;
    while (light < uLightCount && query < 0) {
        int lb = light * LIGHT_STRIDE;
        ivec4 info = floatBitsToInt(lights[lb]);
        vec4 c = lights[lb + 1];
        vec3 v = lights[lb + 2].xyz;
        ++light;
        if (info.x == AMBIENT || (info.x == OCCLUSION && info.y <= 0)) {
            diffuse += c.rgb;
            continue;
        }
        qO = surf.p + surf.n * offsetAt(surf.p);
        lightColor = c.rgb;
        if (info.x == OCCLUSION) {
            samples = info.y;
            done = 0;
            occluded = 0;
            maxDistance = c.w;
            qD = randomHemisphere(surf.n);
            query = Q_OCCLUSION;
            continue;
        }
        maxDistance = INF;
        if (info.x == DIRECTIONAL) {
            toLight = -v;
        } else {
            toLight = v - surf.p;
            float lightDistance = length(toLight);
            if (lightDistance < 1e-9) {
                diffuse += c.rgb;
                continue;
            }
            toLight /= lightDistance;
            maxDistance = lightDistance;
        }
        lambert = dot(surf.n, toLight);
        if (lambert <= 0.0)
            continue;
        transmitted = 1.0;
        travelled = 0.0;
        steps = 0;
        qD = toLight;
        query = Q_SHADOW;
    }
    if (query >= 0)
        return;
    vec3 color = emissive ? surf.color.rgb : min(vec3(255.0), diffuse * surf.color.rgb / 255.0 + highlight);
    float keep = reflection > 0.0 ? 1.0 - reflection : 1.0;
    float e = offsetAt(surf.p);
    float alpha = surf.color.a;
    if (alpha < 0.999) {
        vec3 nextO = surf.p + rayDirection * e, nextD = rayDirection;
        if (ior > 0.0) {
            // Snell-Descartes, total internal reflection
            float eta = front ? 1.0 / ior : ior;
            float cosI = -dot(rayDirection, surf.n);
            float k = 1.0 - eta * eta * (1.0 - cosI * cosI);
            if (k < 0.0) {
                nextO = surf.p + surf.n * e;
                nextD = reflect(rayDirection, surf.n);
            } else {
                vec3 refracted = rayDirection * eta + surf.n * (eta * cosI - sqrt(k));
                nextO = surf.p - surf.n * e;
                nextD = refracted / length(refracted);
            }
        }
        traceSum += weight * keep * alpha * color;
        float wNext = weight * keep * (1.0 - alpha);
        if (abs(wNext) > 1e-6 && tsp < TRACE_STACK) {
            stackA[tsp] = vec4(nextO, wNext);
            stackB[tsp] = vec4(nextD, float(depth - 1));
            ++tsp;
        }
    } else {
        traceSum += weight * keep * color;
    }
    if (reflection > 0.0 && abs(weight * reflection) > 1e-6 && tsp < TRACE_STACK) {
        stackA[tsp] = vec4(surf.p + surf.n * e, weight * reflection);
        stackB[tsp] = vec4(reflect(rayDirection, surf.n), float(depth - 1));
        ++tsp;
    }
    query = Q_SURFACE;
}

// One step: at most one raycast. True when the colour of the ray is complete (traceSum).
bool traceStep()
{
    if (nextLight)
        advanceLights();
    if (query == Q_SURFACE) {
        if (tsp == 0)
            return true;
        --tsp;
        qO = stackA[tsp].xyz;
        weight = stackA[tsp].w;
        qD = stackB[tsp].xyz;
        depth = int(stackB[tsp].w);
        if (depth <= 0) {
            traceSum += weight * uBackground;
            return false;
        }
    }

    Hit h = raycast(qO, qD);

    if (query == Q_SURFACE) {
        if (h.index < 0) {
            traceSum += weight * uBackground;
            return false;
        }
        rayDirection = qD / length(qD);
        surf = surfaceAt(h, qO, qD);
        // Face-forward, but remember whether the ray enters the object (refraction)
        front = dot(surf.n, rayDirection) < 0.0;
        if (!front)
            surf.n = -surf.n;
        reflection = 0.0;
        ior = 0.0;
        specular = 0.0;
        shininess = 32.0;
        emissive = false;
        if (surf.material >= 0) {
            vec4 m0 = materials[surf.material * MATERIAL_STRIDE];
            reflection = m0.x;
            ior = m0.y;
            specular = m0.z;
            shininess = m0.w;
            emissive = materials[surf.material * MATERIAL_STRIDE + 1].x > 0.5;
        }
        diffuse = vec3(0.0);
        highlight = vec3(0.0);
        light = emissive ? uLightCount : 0; // self-lit: the lights are ignored
        nextLight = true;
    } else if (query == Q_SHADOW) {
        // Scene::transmittance: semi-transparent blockers let part of the light through
        bool finished = h.index < 0 || travelled + h.t >= maxDistance;
        if (!finished) {
            transmitted *= 1.0 - alphaOf(h);
            if (transmitted < 1e-3) {
                transmitted = 0.0;
                finished = true;
            } else {
                vec3 p = qO + qD * h.t;
                float e = offsetAt(p);
                travelled += h.t + e;
                qO = p + qD * e;
                finished = ++steps >= MAX_DEPTH;
            }
        }
        if (finished) {
            // phongShading
            if (transmitted > 0.0) {
                diffuse += lightColor * (lambert * transmitted);
                if (specular > 0.0) {
                    vec3 reflected = surf.n * (2.0 * lambert) - toLight;
                    float cosAlpha = dot(reflected, -rayDirection);
                    if (cosAlpha > 0.0)
                        highlight += lightColor * (specular * pow(cosAlpha, shininess) * transmitted);
                }
            }
            nextLight = true;
        }
    } else {
        // Ambient occlusion: share of the hemisphere not blocked within maxDistance
        if (h.index >= 0 && h.t < maxDistance)
            ++occluded;
        if (++done < samples) {
            qD = randomHemisphere(surf.n);
        } else {
            diffuse += lightColor * (1.0 - float(occluded) / float(samples));
            nextLight = true;
        }
    }
    return false;
}
)GLSL";

    const char *const MAIN = R"GLSL(
// ---------------- Pixels (multithreading.cpp: renderPixel) ----------------

vec3 cameraRay(float u, float v)
{
    vec3 d = uScreenOffset + uScreenH * u + uScreenV * v;
    return d / length(d);
}

float maxChannelDifference(vec3 a, vec3 b)
{
    vec3 d = abs(a - b);
    return max(d.x, max(d.y, d.z));
}

// renderPixel as a state machine: regular N x N sampling, or the adaptive subdivision
// (adaptiveSquare), whose result is a weighted sum of the leaves of the subdivision.
//   phase 0: the regular samples, or the four corners of the pixel (adaptive)
//   phase 1: centre of the square on top of the stack (leaf, or subdivided)
//   phase 2: middles of its four edges, then its four quarters are stacked
// A square of side 2^-k has the weight 4^-k and k subdivisions less left: only its corner, its size
// and its four corner colours are stacked, in four vec4 (3 squares per level at most, depth <= 6).
const int ADAPTIVE_STACK = 20;

vec4 sq0[ADAPTIVE_STACK], sq1[ADAPTIVE_STACK], sq2[ADAPTIVE_STACK], sq3[ADAPTIVE_STACK];
int asp = 0;

void pushSquare(float x, float y, float size, vec3 a, vec3 b, vec3 c, vec3 d)
{
    sq0[asp] = vec4(x, y, size, a.x);
    sq1[asp] = vec4(a.yz, b.xy);
    sq2[asp] = vec4(b.z, c);
    sq3[asp] = vec4(d, 0.0);
    ++asp;
}

vec3 got[4];
float px = 0.0, py = 0.0, sqX = 0.0, sqY = 0.0, sqSize = 1.0, sqW = 1.0;
int sqDepth = 0, phase = 0, k = 0;
vec3 c00 = vec3(0.0), c10 = vec3(0.0), c01 = vec3(0.0), c11 = vec3(0.0), center = vec3(0.0);
vec3 pixelSum = vec3(0.0);

void pixelBegin(int column, int row)
{
    px = float(column);
    py = float(uImageSize.y - 1 - row); // y from the bottom
    phase = 0;
    k = 0;
    asp = 0;
    pixelSum = vec3(0.0);
}

// Position of the next sample (pixel units); false when the pixel is finished
bool pixelNext(out vec2 pos)
{
    pos = vec2(0.0);
    int n = uSamplesPerAxis;
    if (phase == 0) {
        pos = uAdaptiveDepth >= 0 ? vec2(px + float(k & 1), py + float(k >> 1))
                                  : vec2(px + (float(k % n) + 0.5) / float(n), py + (float(k / n) + 0.5) / float(n));
        return true;
    }
    if (phase == 1) {
        if (asp == 0)
            return false;
        --asp;
        vec4 a = sq0[asp], b = sq1[asp], c = sq2[asp], d = sq3[asp];
        sqX = a.x;
        sqY = a.y;
        sqSize = a.z;
        sqW = sqSize * sqSize;
        sqDepth = uAdaptiveDepth + int(round(log2(sqSize)));
        c00 = vec3(a.w, b.xy);
        c10 = vec3(b.zw, c.x);
        c01 = c.yzw;
        c11 = d.xyz;
        pos = vec2(sqX + sqSize * 0.5, sqY + sqSize * 0.5);
        return true;
    }
    float hs = sqSize * 0.5; // bottom, top, left, right
    pos = k == 0 ? vec2(sqX + hs, sqY)
        : (k == 1 ? vec2(sqX + hs, sqY + sqSize) : (k == 2 ? vec2(sqX, sqY + hs) : vec2(sqX + sqSize, sqY + hs)));
    return true;
}

void pixelFeed(vec3 c)
{
    if (phase == 0) {
        if (uAdaptiveDepth < 0) {
            pixelSum += c;
            if (++k == uSamplesPerAxis * uSamplesPerAxis) {
                pixelSum /= float(k);
                phase = 1; // empty stack: finished
            }
            return;
        }
        got[k] = c;
        if (++k == 4) {
            asp = 0;
            pushSquare(px, py, 1.0, got[0], got[1], got[2], got[3]);
            phase = 1;
        }
    } else if (phase == 1) {
        center = c;
        float diff = max(max(maxChannelDifference(c00, center), maxChannelDifference(c10, center)),
            max(maxChannelDifference(c01, center), maxChannelDifference(c11, center)));
        if (sqDepth <= 0 || diff < uAdaptiveThreshold || asp + 4 > ADAPTIVE_STACK) {
            pixelSum += sqW * ((c00 + c10 + c01 + c11) * 0.125 + center * 0.5);
        } else {
            phase = 2;
            k = 0;
        }
    } else {
        got[k] = c;
        if (++k == 4) {
            vec3 bottom = got[0], top = got[1], left = got[2], right = got[3];
            float hs = sqSize * 0.5;
            pushSquare(sqX, sqY, hs, c00, bottom, left, center);
            pushSquare(sqX + hs, sqY, hs, bottom, c10, center, right);
            pushSquare(sqX, sqY + hs, hs, left, center, c01, top);
            pushSquare(sqX + hs, sqY + hs, hs, center, right, top, c11);
            phase = 1;
        }
    }
}

// Persistent threads: each thread takes the next pixel of the dispatch as soon as it finished
// one, and every iteration of the loop is one step of a ray. A thread whose pixel needs many
// samples (adaptive antialiasing on an edge) no longer keeps the other threads of its warp idle.
// The pixels of a dispatch are 8x8 blocks spread over the image (block = index * stride % total),
// so every dispatch costs about the same (see gpurenderer.cpp: dispatches are kept short for the
// driver watchdog).
void main()
{
    bool tracing = false, havePixel = false;
    ivec2 pixel = ivec2(0);
    while (true) {
        if (!tracing) {
            if (!havePixel) {
                uint item = atomicAdd(nextItem, 1u);
                if (item >= uint(uItemCount))
                    break;
                int index = uItemStart + int(item);
                int block = int((uint(index / 64) * uint(uBlockStride)) % uint(uBlocks.y));
                int inner = index % 64;
                pixel = ivec2(block % uBlocks.x, block / uBlocks.x) * 8 + ivec2(inner % 8, inner / 8);
                if (pixel.x >= uImageSize.x || pixel.y >= uImageSize.y)
                    continue;
                havePixel = true;
                rngState = uint(pixel.y * uImageSize.x + pixel.x) * 9781u + uSeed * 6271u + 1u;
                pixelBegin(pixel.x, pixel.y);
            }
            vec2 pos;
            if (!pixelNext(pos)) {
                int out_ = (pixel.y * uImageSize.x + pixel.x) * 3;
                pixels[out_] = pixelSum.r;
                pixels[out_ + 1] = pixelSum.g;
                pixels[out_ + 2] = pixelSum.b;
                havePixel = false;
                continue;
            }
            traceBegin(uCameraOrigin, cameraRay(pos.x / float(uImageSize.x), pos.y / float(uImageSize.y)));
            tracing = true;
        }
        if (traceStep()) {
            tracing = false;
            pixelFeed(traceSum);
        }
    }
}
)GLSL";
}

std::string RayTracer::Gpu::shaderSource()
{
    std::ostringstream out;
    out << HEADER << COMMON << PRIMITIVES << TRAVERSAL << MATERIALS << SHADING << MAIN;
    return out.str();
}
