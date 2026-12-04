#include "primitives/limited_cylinder.hpp"
#include "gpu/gpuscene.hpp"
#include <cmath>

using namespace RayTracer;

static constexpr double HIT_EPSILON = 1e-4;

LimitedCylinder::LimitedCylinder(const Math::Point3D &c, double r, double h,
                    const Math::Vector3D &ax, const Math::Vector3D &col)
    : center(c), radius(r), height(h), axis(ax), color(col.x, col.y, col.z, 1.0)
{
    axis = axis * (1.0 / axis.length());
}

LimitedCylinder::LimitedCylinder(const Math::Point3D &c, double r, double h,
                    const Math::Vector3D &ax, const Math::Vector4D &col)
    : center(c), radius(r), height(h), axis(ax), color(col)
{
    axis = axis * (1.0 / axis.length());
}

// Kept for API compatibility: returns the nearest positive root, or -1.
double LimitedCylinder::solveCylinderQuadratic(double a, double b, double c)
{
    double discriminant = b * b - 4.0 * a * c;
    if (discriminant < 0.0 || a < 1e-12)
        return -1.0;
    double sq = std::sqrt(discriminant);
    double t1 = (-b - sq) / (2.0 * a);
    double t2 = (-b + sq) / (2.0 * a);
    if (t1 > HIT_EPSILON)
        return t1;
    return t2 > HIT_EPSILON ? t2 : -1.0;
}

// The cylinder starts at `center` and extends `height` along `axis`, closed by two caps.
HitRecord LimitedCylinder::hit(const Ray &ray) const
{
    HitRecord record;
    record.hit = false;

    Math::Vector3D dir = ray.direction / ray.direction.length();
    Math::Vector3D oc = ray.origin - center;
    Math::Vector3D dirPerp = dir - axis * axis.dot(dir);
    Math::Vector3D ocPerp = oc - axis * axis.dot(oc);

    double bestT = -1.0;
    Math::Vector3D bestNormal;

    // Side surface: test both roots, the nearer one may lie outside the height range.
    double a = dirPerp.dot(dirPerp);
    double b = 2.0 * ocPerp.dot(dirPerp);
    double c = ocPerp.dot(ocPerp) - radius * radius;
    double discriminant = b * b - 4.0 * a * c;
    if (a > 1e-12 && discriminant >= 0.0) {
        double sq = std::sqrt(discriminant);
        double roots[2] = {(-b - sq) / (2.0 * a), (-b + sq) / (2.0 * a)};
        for (double t : roots) {
            if (t <= HIT_EPSILON || (bestT > 0.0 && t >= bestT))
                continue;
            Math::Vector3D local = oc + dir * t;
            double h = local.dot(axis);
            if (h < 0.0 || h > height)
                continue;
            bestT = t;
            bestNormal = local - axis * h;
        }
    }

    // Caps
    double denom = dir.dot(axis);
    if (std::abs(denom) > 1e-12) {
        double capHeights[2] = {0.0, height};
        for (double capH : capHeights) {
            double t = (capH - oc.dot(axis)) / denom;
            if (t <= HIT_EPSILON || (bestT > 0.0 && t >= bestT))
                continue;
            Math::Vector3D local = oc + dir * t;
            Math::Vector3D radial = local - axis * capH;
            if (radial.dot(radial) > radius * radius)
                continue;
            bestT = t;
            bestNormal = capH == 0.0 ? axis * -1.0 : axis;
        }
    }

    if (bestT < 0.0)
        return record;
    record.hit = true;
    record.t = bestT / ray.direction.length();
    record.point = ray.origin + dir * bestT;
    record.normal = bestNormal / bestNormal.length();
    record.color = color;
    return record;
}

bool LimitedCylinder::boundingBox(AABB &box) const
{
    Math::Vector3D r(radius, radius, radius);
    Math::Point3D top = center + axis * height;
    box = AABB(center - r, center + r);
    box.expand(AABB(top - r, top + r));
    return true;
}

bool LimitedCylinder::encodeGpu(Gpu::Encoder &encoder) const
{
    AABB box;
    boundingBox(box);
    return encoder.addObject(Gpu::LIMITED_CYLINDER, color,
        {center.x, center.y, center.z, radius, axis.x, axis.y, axis.z, height}, true, box);
}
