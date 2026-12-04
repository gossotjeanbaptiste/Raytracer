#include "primitives/torus.hpp"
#include "gpu/gpuscene.hpp"
#include "primitives/implicit.hpp"
#include <cmath>
#include <algorithm>

using namespace RayTracer;

// The torus lies in the local XY plane (its axis of symmetry is Z), centred on `center`.
//
// Implicit surface: f(p) = (|p|^2 + R^2 - r^2)^2 - 4 R^2 (x^2 + y^2) = 0
//
// Instead of a closed-form quartic solver (numerically fragile, it produced holes
// and needed hacks), we march along the ray inside the bounding sphere, detect a
// sign change of f and refine the root with bisection (shared helper: implicit.hpp).

static constexpr double HIT_EPSILON = 1e-4;

Torus::Torus(const Math::Point3D &centerValue, double majorR, double minorR, const Math::Vector3D &col)
    : center(centerValue), majorRadius(majorR), minorRadius(minorR), color(col.x, col.y, col.z, 1.0)
{
}

Torus::Torus(const Math::Point3D &centerValue, double majorR, double minorR, const Math::Vector4D &col)
    : center(centerValue), majorRadius(majorR), minorRadius(minorR), color(col)
{
}

static double torusFunction(const Math::Vector3D &p, double R2, double r2)
{
    double k = p.dot(p) + R2 - r2;
    return k * k - 4.0 * R2 * (p.x * p.x + p.y * p.y);
}

HitRecord Torus::hit(const Ray &ray) const
{
    HitRecord record;
    record.hit = false;
    record.t = -1.0;

    double dirLen = ray.direction.length();
    if (dirLen < 1e-12)
        return record;
    Math::Vector3D dir = ray.direction / dirLen;
    Math::Vector3D o = ray.origin - center;

    // 1. Bounding sphere of radius R + r, 2. march, 3. bisection (see implicit.hpp)
    double R2 = majorRadius * majorRadius;
    double r2 = minorRadius * minorRadius;
    double tStart, tEnd;
    if (!Implicit::boundingSphere(o, dir, majorRadius + minorRadius, HIT_EPSILON, tStart, tEnd))
        return record;
    auto f = [R2, r2](const Math::Vector3D &p) { return torusFunction(p, R2, r2); };
    double hitT = Implicit::march(f, o, dir, tStart, tEnd, minorRadius * 0.25, Implicit::acceptAll);
    if (hitT < 0.0)
        return record;

    // 4. Normal = gradient of f
    Math::Vector3D p = o + dir * hitT;
    double k = p.dot(p) + R2 - r2;
    Math::Vector3D gradient(
        4.0 * k * p.x - 8.0 * R2 * p.x,
        4.0 * k * p.y - 8.0 * R2 * p.y,
        4.0 * k * p.z
    );
    double gLen = gradient.length();

    record.hit = true;
    record.t = hitT / dirLen;
    record.point = ray.origin + dir * hitT;
    record.normal = gLen < 1e-12 ? Math::Vector3D(0, 0, 1) : gradient / gLen;
    record.color = color;
    return record;
}

bool Torus::boundingBox(AABB &box) const
{
    double outer = majorRadius + minorRadius;
    Math::Vector3D r(outer, outer, minorRadius);
    box = AABB(center - r, center + r);
    return true;
}

bool Torus::encodeGpu(Gpu::Encoder &encoder) const
{
    AABB box;
    boundingBox(box);
    return encoder.addObject(Gpu::TORUS, color, {center.x, center.y, center.z, majorRadius, minorRadius}, true, box);
}
