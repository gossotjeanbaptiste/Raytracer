#include "primitives/transform.hpp"

using namespace RayTracer;

static Math::Vector3D rotateForward(const Math::Vector3D &v, const Math::Vector3D &r)
{
    return v.rotateX(r.x).rotateY(r.y).rotateZ(r.z);
}

static Math::Vector3D rotateBackward(const Math::Vector3D &v, const Math::Vector3D &r)
{
    return v.rotateZ(-r.z).rotateY(-r.y).rotateX(-r.x);
}

static Math::Vector3D divideBy(const Math::Vector3D &v, const Math::Vector3D &s)
{
    return Math::Vector3D(
        s.x != 0.0 ? v.x / s.x : v.x,
        s.y != 0.0 ? v.y / s.y : v.y,
        s.z != 0.0 ? v.z / s.z : v.z
    );
}

Transform &Transform::translate(const Math::Vector3D &t)
{
    translation += t;
    return *this;
}

Transform &Transform::rotate(const Math::Vector3D &r)
{
    rotation += r;
    return *this;
}

Transform &Transform::setScale(const Math::Vector3D &s)
{
    scale *= s;
    return *this;
}

Transform &Transform::setPivot(const Math::Point3D &p)
{
    pivot = p;
    return *this;
}

bool Transform::hasTransform() const
{
    return translation.length() > 1e-9 || rotation.length() > 1e-9
        || scale.x != 1.0 || scale.y != 1.0 || scale.z != 1.0;
}

Math::Point3D Transform::apply(const Math::Point3D &point) const
{
    Math::Vector3D v = point - pivot;
    v = rotateForward(v * scale, rotation);
    return pivot + v + translation;
}

Math::Vector3D Transform::applyToNormal(const Math::Vector3D &normal) const
{
    // Normals transform with the inverse-transpose: (R * S)^-T = R * S^-1
    Math::Vector3D n = rotateForward(divideBy(normal, scale), rotation);
    double len = n.length();
    return len > 0.0 ? n / len : n;
}

Math::Point3D Transform::inverse(const Math::Point3D &point) const
{
    Math::Vector3D v = point - pivot - translation;
    v = divideBy(rotateBackward(v, rotation), scale);
    return pivot + v;
}

Math::Vector3D Transform::inverseDirection(const Math::Vector3D &dir) const
{
    return divideBy(rotateBackward(dir, rotation), scale);
}

TransformedPrimitive::TransformedPrimitive(std::shared_ptr<IPrimitive> prim, const Transform &t)
    : primitive(std::move(prim)), transform(t)
{
}

HitRecord TransformedPrimitive::hit(const Ray &ray) const
{
    Ray localRay(transform.inverse(ray.origin), transform.inverseDirection(ray.direction));
    HitRecord record = primitive->hit(localRay);
    if (!record.hit)
        return record;

    // Back to world space. The local `t` is not comparable with other objects
    // (the local direction is scaled and some primitives renormalise it),
    // so recompute it from the world-space hit point.
    record.point = transform.apply(record.point);
    record.normal = transform.applyToNormal(record.normal);
    Math::Vector3D offset = record.point - ray.origin;
    record.t = offset.dot(ray.direction) / ray.direction.dot(ray.direction);
    if (record.t <= 1e-6)
        record.hit = false;
    return record;
}
