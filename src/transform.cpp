#include "primitives/transform.hpp"
#include <cmath>

using namespace RayTracer;

Transform &Transform::translate(const Math::Vector3D &t)
{
    translation += t;
    identity = false;
    return *this;
}

Transform &Transform::rotate(const Math::Vector3D &degrees)
{
    return applyMatrix(Math::Matrix4::rotation(degrees));
}

Transform &Transform::setScale(const Math::Vector3D &s)
{
    return applyMatrix(Math::Matrix4::scaling(s));
}

Transform &Transform::shear(double xy, double xz, double yx, double yz, double zx, double zy)
{
    return applyMatrix(Math::Matrix4::shear(xy, xz, yx, yz, zx, zy));
}

Transform &Transform::applyMatrix(const Math::Matrix4 &matrix)
{
    Math::Matrix4 lin = matrix;
    Math::Vector3D t(lin.m[0][3], lin.m[1][3], lin.m[2][3]);
    lin.m[0][3] = lin.m[1][3] = lin.m[2][3] = 0.0;
    linear = lin * linear;
    translation += t;
    identity = false;
    return *this;
}

Transform &Transform::setPivot(const Math::Point3D &p)
{
    pivot = p;
    return *this;
}

bool Transform::isInvertible() const
{
    return std::abs(linear.determinant3()) > 1e-12;
}

Math::Matrix4 Transform::matrix() const
{
    Math::Vector3D p(pivot.x, pivot.y, pivot.z);
    return Math::Matrix4::translation(p + translation) * linear * Math::Matrix4::translation(p * -1.0);
}

TransformedPrimitive::TransformedPrimitive(std::shared_ptr<IPrimitive> prim, const Transform &t)
    : primitive(std::move(prim)), toWorld(t.matrix())
{
    toLocal = toWorld.inverseAffine();
    normalMatrix = toLocal.transposed();
}

HitRecord TransformedPrimitive::hit(const Ray &ray) const
{
    Ray localRay(toLocal.transformPoint(ray.origin), toLocal.transformVector(ray.direction));
    HitRecord record = primitive->hit(localRay);
    if (!record.hit)
        return record;

    // Back to world space. Because the local ray is origin' + t * direction' with
    // direction' = L^-1 * direction, the parameter t is the same in both spaces.
    record.point = toWorld.transformPoint(record.point);
    Math::Vector3D n = normalMatrix.transformVector(record.normal);
    double len = n.length();
    record.normal = len > 0.0 ? n / len : n;
    return record;
}

bool TransformedPrimitive::boundingBox(AABB &box) const
{
    AABB local;
    if (!primitive->boundingBox(local))
        return false;
    box = AABB();
    for (int i = 0; i < 8; ++i) {
        Math::Point3D corner(
            (i & 1) ? local.max.x : local.min.x,
            (i & 2) ? local.max.y : local.min.y,
            (i & 4) ? local.max.z : local.min.z
        );
        box.expand(toWorld.transformPoint(corner));
    }
    return true;
}
