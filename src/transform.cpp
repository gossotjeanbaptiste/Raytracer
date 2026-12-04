#include "primitives/transform.hpp"
#include "gpu/gpuscene.hpp"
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

static bool parseNumber(const std::string &token, double &value)
{
    std::size_t used = 0;
    try {
        value = std::stod(token, &used);
    } catch (const std::exception &) {
        return false;
    }
    return used == token.size() && std::isfinite(value);
}

bool Transform::applyLine(const std::vector<std::string> &args, std::string &error)
{
    static const char *USAGE = "expected 'transform: rotate|translate|scale x y z', "
        "'transform: shear xy xz yx yz zx zy' or 'transform: matrix m00 m01 m02 m10 m11 m12 m20 m21 m22 [tx ty tz]'";
    if (args.empty()) {
        error = USAGE;
        return false;
    }
    std::vector<double> v;
    for (std::size_t i = 1; i < args.size(); ++i) {
        double value = 0.0;
        if (!parseNumber(args[i], value)) {
            error = "'" + args[i] + "' is not a valid number";
            return false;
        }
        v.push_back(value);
    }
    const std::string &type = args[0];
    if (type == "shear") {
        if (v.size() != 6) {
            error = USAGE;
            return false;
        }
        shear(v[0], v[1], v[2], v[3], v[4], v[5]);
        return true;
    }
    if (type == "matrix") {
        if (v.size() != 9 && v.size() != 12) {
            error = USAGE;
            return false;
        }
        Math::Matrix4 m;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                m.m[r][c] = v[r * 3 + c];
        if (v.size() == 12) {
            m.m[0][3] = v[9];
            m.m[1][3] = v[10];
            m.m[2][3] = v[11];
        }
        if (std::abs(m.determinant3()) < 1e-12) {
            error = "transformation matrix is not invertible";
            return false;
        }
        applyMatrix(m);
        return true;
    }
    if (v.size() != 3) {
        error = USAGE;
        return false;
    }
    Math::Vector3D xyz(v[0], v[1], v[2]);
    if (type == "rotate") {
        rotate(xyz);
    } else if (type == "translate") {
        translate(xyz);
    } else if (type == "scale") {
        if (v[0] == 0.0 || v[1] == 0.0 || v[2] == 0.0) {
            error = "scale factors must not be zero";
            return false;
        }
        setScale(xyz);
    } else {
        error = "unknown transform type '" + type + "'";
        return false;
    }
    return true;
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

bool TransformedPrimitive::encodeGpu(Gpu::Encoder &encoder) const
{
    encoder.pushTransform(toWorld);
    bool ok = primitive->encodeGpu(encoder);
    encoder.popTransform();
    return ok;
}
