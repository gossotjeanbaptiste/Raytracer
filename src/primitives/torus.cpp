#include "primitives/torus.hpp"
#include <cmath>
#include <algorithm>

using namespace RayTracer;

// The torus lies in the local XY plane (its axis of symmetry is Z), centred on `center`.
//
// Implicit surface: f(p) = (|p|^2 + R^2 - r^2)^2 - 4 R^2 (x^2 + y^2) = 0
//
// Instead of a closed-form quartic solver (numerically fragile, it produced holes
// and needed hacks), we march along the ray inside the bounding sphere, detect a
// sign change of f and refine the root with bisection. This is robust and fast
// enough because the bounding sphere rejects almost every ray immediately.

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

    // 1. Bounding sphere of radius R + r
    double boundRadius = majorRadius + minorRadius;
    double b = o.dot(dir);
    double c = o.dot(o) - boundRadius * boundRadius;
    double disc = b * b - c;
    if (disc < 0.0)
        return record;
    double sq = std::sqrt(disc);
    double tStart = std::max(-b - sq, HIT_EPSILON);
    double tEnd = -b + sq;
    if (tEnd <= tStart)
        return record;

    // 2. March with a step much smaller than the tube thickness
    double R2 = majorRadius * majorRadius;
    double r2 = minorRadius * minorRadius;
    double step = minorRadius * 0.25;
    int steps = std::clamp(static_cast<int>(std::ceil((tEnd - tStart) / step)), 8, 2000);
    step = (tEnd - tStart) / steps;

    double prevT = tStart;
    double prevF = torusFunction(o + dir * prevT, R2, r2);
    double hitT = -1.0;
    for (int i = 1; i <= steps; ++i) {
        double t = tStart + step * i;
        double f = torusFunction(o + dir * t, R2, r2);
        if ((prevF > 0.0) != (f > 0.0)) {
            // 3. Bisection refinement
            double lo = prevT;
            double hi = t;
            double flo = prevF;
            for (int k = 0; k < 40; ++k) {
                double mid = 0.5 * (lo + hi);
                double fmid = torusFunction(o + dir * mid, R2, r2);
                if ((fmid > 0.0) == (flo > 0.0)) {
                    lo = mid;
                    flo = fmid;
                } else {
                    hi = mid;
                }
            }
            hitT = 0.5 * (lo + hi);
            break;
        }
        prevT = t;
        prevF = f;
    }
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
    record.t = hitT;
    record.point = ray.origin + dir * hitT;
    record.normal = gLen < 1e-12 ? Math::Vector3D(0, 0, 1) : gradient / gLen;
    record.color = color;
    return record;
}
