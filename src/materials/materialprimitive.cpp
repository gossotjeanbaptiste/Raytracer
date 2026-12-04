#include "materials/material.hpp"
#include "gpu/gpuscene.hpp"
#include <cmath>

using namespace RayTracer;

static Math::Vector3D cross(const Math::Vector3D &a, const Math::Vector3D &b)
{
    return Math::Vector3D(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

// Orthonormal tangent frame (T, B) around a unit normal N.
static void tangentFrame(const Math::Vector3D &n, Math::Vector3D &t, Math::Vector3D &b)
{
    Math::Vector3D ref = std::abs(n.y) < 0.999 ? Math::Vector3D(0, 1, 0) : Math::Vector3D(1, 0, 0);
    t = cross(ref, n);
    t /= t.length();
    b = cross(n, t);
}

MaterialPrimitive::MaterialPrimitive(std::shared_ptr<IPrimitive> prim,
    std::shared_ptr<const Material> mat, const Math::Point3D &center)
    : primitive(std::move(prim)), material(std::move(mat)), pivot(center)
{
}

void MaterialPrimitive::computeUV(const HitRecord &record, double &u, double &v) const
{
    Math::Vector3D d = record.point - pivot;
    switch (material->mapping) {
        case UVMapping::Spherical: {
            double len = d.length();
            Math::Vector3D dir = len > 1e-12 ? d / len : Math::Vector3D(0, 1, 0);
            u = 0.5 + std::atan2(dir.z, dir.x) / (2.0 * M_PI);
            v = 0.5 + std::asin(std::clamp(dir.y, -1.0, 1.0)) / M_PI;
            break;
        }
        case UVMapping::Cylindrical:
            u = 0.5 + std::atan2(d.z, d.x) / (2.0 * M_PI);
            v = d.y / material->uvScale;
            break;
        case UVMapping::Planar:
        default: {
            // Project on the plane perpendicular to the dominant axis of the normal.
            Math::Vector3D n = record.normal;
            double ax = std::abs(n.x), ay = std::abs(n.y), az = std::abs(n.z);
            if (ay >= ax && ay >= az) {
                u = d.x; v = d.z;
            } else if (ax >= az) {
                u = d.z; v = d.y;
            } else {
                u = d.x; v = d.y;
            }
            u /= material->uvScale;
            v /= material->uvScale;
            break;
        }
    }
}

void MaterialPrimitive::applyNormalMap(HitRecord &record, double u, double v) const
{
    Math::Vector3D sample = material->normalMap->sample(u, v);
    // RGB in [0, 255] -> tangent-space vector in [-1, 1]
    double x = (sample.x / 255.0 * 2.0 - 1.0) * material->normalStrength;
    double y = (sample.y / 255.0 * 2.0 - 1.0) * material->normalStrength;
    double z = sample.z / 255.0 * 2.0 - 1.0;
    if (z < 0.05)
        z = 0.05;
    // Tangent = direction in which u increases, so the map is not rotated on the surface.
    const Math::Vector3D &N = record.normal;
    Math::Vector3D t;
    if (material->mapping == UVMapping::Planar) {
        double ax = std::abs(N.x), ay = std::abs(N.y), az = std::abs(N.z);
        if (ay >= ax && ay >= az)
            t = Math::Vector3D(1, 0, 0);
        else if (ax >= az)
            t = Math::Vector3D(0, 0, 1);
        else
            t = Math::Vector3D(1, 0, 0);
    } else {
        Math::Vector3D d = record.point - pivot;
        t = Math::Vector3D(-d.z, 0, d.x);
    }
    t = t - N * N.dot(t);
    Math::Vector3D b;
    if (t.length() < 1e-9) {
        tangentFrame(N, t, b);
    } else {
        t /= t.length();
        b = cross(N, t);
    }
    Math::Vector3D n = t * x + b * y + N * z;
    double len = n.length();
    if (len > 1e-12)
        record.normal = n / len;
}

HitRecord MaterialPrimitive::hit(const Ray &ray) const
{
    HitRecord record = primitive->hit(ray);
    if (!record.hit || record.material != nullptr)
        return record;

    record.material = material.get();
    bool needUV = material->normalMap || (material->texture && material->texture->needsUV());
    double u = 0.0, v = 0.0;
    if (needUV)
        computeUV(record, u, v);
    if (material->texture) {
        Math::Vector3D c = material->texture->colorAt(record.point, u, v);
        record.color = Math::Vector4D(c.x, c.y, c.z, record.color.w);
    }
    if (material->normalMap)
        applyNormalMap(record, u, v);
    return record;
}

bool MaterialPrimitive::encodeGpu(Gpu::Encoder &encoder) const
{
    if (!encoder.pushMaterial(*material, pivot))
        return false;
    bool ok = primitive->encodeGpu(encoder);
    encoder.popMaterial();
    return ok;
}
