#include "primitives/tanglecube.hpp"
#include "gpu/gpuscene.hpp"
#include "primitives/mobius.hpp"
#include "primitives/mandelbulb.hpp"
#include "primitives/implicit.hpp"
#include <cmath>

using namespace RayTracer;

static constexpr double HIT_EPSILON = 1e-4;

// Fills the record from a hit at distance `dist` along the unit direction.
static HitRecord makeRecord(const Ray &ray, const Math::Vector3D &dir, double dirLen, double dist,
    const Math::Vector3D &gradient, const Math::Vector4D &color)
{
    HitRecord record;
    double len = gradient.length();
    record.hit = true;
    record.t = dist / dirLen;
    record.point = ray.origin + dir * dist;
    record.normal = len < 1e-12 ? Math::Vector3D(0, 0, 1) : gradient / len;
    record.color = color;
    return record;
}

// ---------------- Tanglecube ----------------

Tanglecube::Tanglecube(const Math::Point3D &c, double s, const Math::Vector4D &col)
    : center(c), scale(s), color(col)
{
}

static double tangle(const Math::Vector3D &q)
{
    double x2 = q.x * q.x, y2 = q.y * q.y, z2 = q.z * q.z;
    return x2 * x2 - 5.0 * x2 + y2 * y2 - 5.0 * y2 + z2 * z2 - 5.0 * z2 + 11.8;
}

HitRecord Tanglecube::hit(const Ray &ray) const
{
    HitRecord record;
    double dirLen = ray.direction.length();
    if (dirLen < 1e-12)
        return record;
    Math::Vector3D dir = ray.direction / dirLen;
    // Work in the unit tanglecube space: q = (p - center) / scale
    Math::Vector3D o = (ray.origin - center) / scale;
    double tStart, tEnd;
    // The surface fits in a sphere of radius 2.005 * sqrt(3) ~ 3.48
    if (!Implicit::boundingSphere(o, dir, 3.6, HIT_EPSILON / scale, tStart, tEnd))
        return record;
    double t = Implicit::march(tangle, o, dir, tStart, tEnd, 0.04, Implicit::acceptAll);
    if (t < 0.0)
        return record;
    Math::Vector3D q = o + dir * t;
    Math::Vector3D gradient(4 * q.x * q.x * q.x - 10 * q.x, 4 * q.y * q.y * q.y - 10 * q.y,
        4 * q.z * q.z * q.z - 10 * q.z);
    return makeRecord(ray, dir, dirLen, t * scale, gradient, color);
}

bool Tanglecube::boundingBox(AABB &box) const
{
    double r = 3.6 * scale;
    box = AABB(center - Math::Vector3D(r, r, r), center + Math::Vector3D(r, r, r));
    return true;
}

// ---------------- Möbius strip ----------------

MobiusStrip::MobiusStrip(const Math::Point3D &c, double r, double w, const Math::Vector4D &col)
    : center(c), radius(r), halfWidth(w), color(col)
{
}

HitRecord MobiusStrip::hit(const Ray &ray) const
{
    HitRecord record;
    double dirLen = ray.direction.length();
    if (dirLen < 1e-12)
        return record;
    Math::Vector3D dir = ray.direction / dirLen;
    Math::Vector3D o = ray.origin - center;
    const double R = radius;
    auto f = [R](const Math::Vector3D &p) {
        return -R * R * p.y + p.x * p.x * p.y + p.y * p.y * p.y - 2 * R * p.x * p.z
            - 2 * p.x * p.x * p.z - 2 * p.y * p.y * p.z + p.y * p.z * p.z;
    };
    const double w = halfWidth;
    // The cubic surface is infinite: keep only the points close enough to the centre circle.
    auto onStrip = [R, w](const Math::Vector3D &p) {
        double rho = std::sqrt(p.x * p.x + p.y * p.y);
        double dr = rho - R;
        return dr * dr + p.z * p.z <= w * w;
    };
    double tStart, tEnd;
    if (!Implicit::boundingSphere(o, dir, R + w, HIT_EPSILON, tStart, tEnd))
        return record;
    double t = Implicit::march(f, o, dir, tStart, tEnd, w * 0.05, onStrip);
    if (t < 0.0)
        return record;
    Math::Vector3D p = o + dir * t;
    Math::Vector3D gradient(
        2 * p.x * p.y - 2 * R * p.z - 4 * p.x * p.z,
        -R * R + p.x * p.x + 3 * p.y * p.y - 4 * p.y * p.z + p.z * p.z,
        -2 * R * p.x - 2 * p.x * p.x - 2 * p.y * p.y + 2 * p.y * p.z
    );
    return makeRecord(ray, dir, dirLen, t, gradient, color);
}

bool MobiusStrip::boundingBox(AABB &box) const
{
    double r = radius + halfWidth;
    box = AABB(center - Math::Vector3D(r, r, halfWidth), center + Math::Vector3D(r, r, halfWidth));
    return true;
}

// ---------------- Mandelbulb ----------------

Mandelbulb::Mandelbulb(const Math::Point3D &c, double s, double pw, int iter, const Math::Vector4D &col)
    : center(c), scale(s), power(pw), iterations(iter), color(col)
{
}

// For z^n + c the set lies within 2^(1 / (n - 1)) of the centre (1.56 is reached at n = 2, 1.09
// at n = 8), and never beyond the escape radius 2. At least 1.25: the bound used before, kept so
// that the usual powers (5 and more) render exactly as they did.
double Mandelbulb::boundRadius() const
{
    double bound = power > 1.0 ? std::pow(2.0, 1.0 / (power - 1.0)) : 2.0;
    return std::max(1.25, std::min(2.0, bound));
}

double Mandelbulb::distanceEstimate(const Math::Vector3D &p) const
{
    Math::Vector3D z = p;
    double dr = 1.0;
    double r = 0.0;
    for (int i = 0; i < iterations; ++i) {
        r = z.length();
        if (r > 2.0)
            break;
        if (r < 1e-12)
            return 0.0;
        double theta = std::acos(std::clamp(z.z / r, -1.0, 1.0));
        double phi = std::atan2(z.y, z.x);
        dr = std::pow(r, power - 1.0) * power * dr + 1.0;
        double zr = std::pow(r, power);
        theta *= power;
        phi *= power;
        z = Math::Vector3D(std::sin(theta) * std::cos(phi), std::sin(phi) * std::sin(theta),
            std::cos(theta)) * zr + p;
    }
    if (r < 1e-12)
        return 0.0;
    return 0.5 * std::log(r) * r / dr;
}

HitRecord Mandelbulb::hit(const Ray &ray) const
{
    HitRecord record;
    double dirLen = ray.direction.length();
    if (dirLen < 1e-12)
        return record;
    Math::Vector3D dir = ray.direction / dirLen;
    Math::Vector3D o = (ray.origin - center) / scale;
    double tStart, tEnd;
    if (!Implicit::boundingSphere(o, dir, boundRadius(), HIT_EPSILON / scale, tStart, tEnd))
        return record;

    // Sphere tracing: the distance estimate is a safe step towards the surface.
    // The precision grows with the distance travelled (finer detail than a pixel
    // only adds noise and costs time).
    double t = tStart;
    bool found = false;
    for (int i = 0; i < 300 && t < tEnd; ++i) {
        double d = distanceEstimate(o + dir * t);
        double surfaceEpsilon = std::max(2e-4, 1e-3 * t); // t = distance from the ray origin

        if (d < surfaceEpsilon) {
            found = true;
            break;
        }
        t += d;
    }
    if (!found)
        return record;
    Math::Vector3D p = o + dir * t;
    const double h = 1e-4;
    Math::Vector3D gradient(
        distanceEstimate(p + Math::Vector3D(h, 0, 0)) - distanceEstimate(p - Math::Vector3D(h, 0, 0)),
        distanceEstimate(p + Math::Vector3D(0, h, 0)) - distanceEstimate(p - Math::Vector3D(0, h, 0)),
        distanceEstimate(p + Math::Vector3D(0, 0, h)) - distanceEstimate(p - Math::Vector3D(0, 0, h))
    );
    return makeRecord(ray, dir, dirLen, t * scale, gradient, color);
}

bool Mandelbulb::boundingBox(AABB &box) const
{
    double r = boundRadius() * scale;
    box = AABB(center - Math::Vector3D(r, r, r), center + Math::Vector3D(r, r, r));
    return true;
}

bool Tanglecube::encodeGpu(Gpu::Encoder &encoder) const
{
    AABB box;
    boundingBox(box);
    return encoder.addObject(Gpu::TANGLECUBE, color, {center.x, center.y, center.z, scale}, true, box);
}

bool MobiusStrip::encodeGpu(Gpu::Encoder &encoder) const
{
    AABB box;
    boundingBox(box);
    return encoder.addObject(Gpu::MOBIUS, color, {center.x, center.y, center.z, radius, halfWidth}, true, box);
}

bool Mandelbulb::encodeGpu(Gpu::Encoder &encoder) const
{
    AABB box;
    boundingBox(box);
    return encoder.addObject(Gpu::MANDELBULB, color,
        {center.x, center.y, center.z, scale, power, static_cast<double>(iterations), boundRadius()}, true, box);
}
