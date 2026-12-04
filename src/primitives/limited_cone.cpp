#include "primitives/limited_cone.hpp"
#include "gpu/gpuscene.hpp"
#include <cmath>

using namespace RayTracer;

static constexpr double HIT_EPSILON = 1e-4;

LimitedCone::LimitedCone(const Math::Point3D &a, double h, double br,
            const Math::Vector3D &ax, const Math::Vector3D &col)
    : apex(a), height(h), baseRadius(br), axis(ax), color(col.x, col.y, col.z, 1.0)
{
    axis = axis * (1.0 / axis.length());
}

LimitedCone::LimitedCone(const Math::Point3D &a, double h, double br,
            const Math::Vector3D &ax, const Math::Vector4D &col)
    : apex(a), height(h), baseRadius(br), axis(ax), color(col)
{
    axis = axis * (1.0 / axis.length());
}

// Kept for API compatibility: returns the nearest positive root, or -1.
double LimitedCone::solveConeQuadratic(double a, double b, double c)
{
    double discriminant = b * b - 4.0 * a * c;
    if (discriminant < 0.0 || std::abs(a) < 1e-12)
        return -1.0;
    double sq = std::sqrt(discriminant);
    double t1 = (-b - sq) / (2.0 * a);
    double t2 = (-b + sq) / (2.0 * a);
    if (t1 > t2)
        std::swap(t1, t2);
    if (t1 > HIT_EPSILON)
        return t1;
    return t2 > HIT_EPSILON ? t2 : -1.0;
}

// Apex at `apex`, opening along `axis` for `height`, closed by a base disk of radius `baseRadius`.
HitRecord LimitedCone::hit(const Ray &ray) const
{
    HitRecord record;
    record.hit = false;

    Math::Vector3D dir = ray.direction / ray.direction.length();
    Math::Vector3D oc = ray.origin - apex;

    double cosSq = (height * height) / (baseRadius * baseRadius + height * height);
    double dotOA = oc.dot(axis);
    double dotDA = dir.dot(axis);

    double bestT = -1.0;
    Math::Vector3D bestNormal;

    // Side surface: test both roots (the nearer one may be on the other nappe or beyond the base).
    double a = dotDA * dotDA - cosSq;
    double b = 2.0 * (dotOA * dotDA - cosSq * oc.dot(dir));
    double c = dotOA * dotOA - cosSq * oc.dot(oc);
    double discriminant = b * b - 4.0 * a * c;
    if (std::abs(a) > 1e-12 && discriminant >= 0.0) {
        double sq = std::sqrt(discriminant);
        double roots[2] = {(-b - sq) / (2.0 * a), (-b + sq) / (2.0 * a)};
        for (double t : roots) {
            if (t <= HIT_EPSILON || (bestT > 0.0 && t >= bestT))
                continue;
            Math::Vector3D local = oc + dir * t;
            double m = local.dot(axis);
            if (m < 0.0 || m > height)
                continue;
            bestT = t;
            // Outward normal of a cone: d * cos^2 - axis * m
            bestNormal = local * cosSq - axis * m;
        }
    }

    // Base cap
    if (std::abs(dotDA) > 1e-12) {
        double t = (height - dotOA) / dotDA;
        if (t > HIT_EPSILON && (bestT < 0.0 || t < bestT)) {
            Math::Vector3D radial = oc + dir * t - axis * height;
            if (radial.dot(radial) <= baseRadius * baseRadius) {
                bestT = t;
                bestNormal = axis;
            }
        }
    }

    if (bestT < 0.0)
        return record;
    record.hit = true;
    record.t = bestT / ray.direction.length();
    record.point = ray.origin + dir * bestT;
    double len = bestNormal.length();
    record.normal = len < 1e-12 ? axis : bestNormal / len;
    record.color = color;
    return record;
}

bool LimitedCone::boundingBox(AABB &box) const
{
    Math::Vector3D r(baseRadius, baseRadius, baseRadius);
    Math::Point3D base = apex + axis * height;
    box = AABB(apex, base - r);
    box.expand(base + r);
    return true;
}

bool LimitedCone::encodeGpu(Gpu::Encoder &encoder) const
{
    AABB box;
    boundingBox(box);
    return encoder.addObject(Gpu::LIMITED_CONE, color,
        {apex.x, apex.y, apex.z, height, axis.x, axis.y, axis.z, baseRadius}, true, box);
}
