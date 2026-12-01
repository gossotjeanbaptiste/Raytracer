#include "utility/factory.hpp"
#include "primitives/primitives.hpp"
#include "lights/light.hpp"
#include <cmath>

using namespace RayTracer;

using V = std::vector<double>;

// Optional trailing alpha (opacity): 1 = opaque, 0 = fully transparent.
static Math::Vector4D colorAt(const V &v, std::size_t i)
{
    double alpha = v.size() > i + 3 ? v[i + 3] : 1.0;
    return Math::Vector4D(v[i], v[i + 1], v[i + 2], alpha);
}

static bool validRGB(const V &v, std::size_t i)
{
    for (std::size_t k = i; k < i + 3; ++k)
        if (v[k] < 0.0 || v[k] > 255.0)
            return false;
    return true;
}

// Primitive colour: r g b followed by an optional alpha in [0, 1] (always last on the line).
static bool validColor(const V &v, std::size_t i)
{
    if (!validRGB(v, i))
        return false;
    return v.size() <= i + 3 || (v[i + 3] >= 0.0 && v[i + 3] <= 1.0);
}

static bool nonZero(double x, double y, double z)
{
    return x != 0.0 || y != 0.0 || z != 0.0;
}

template <typename T>
static PrimitiveFactory::Creation make(std::shared_ptr<T> obj, const Math::Point3D &pivot)
{
    return PrimitiveFactory::Creation{std::move(obj), pivot};
}

static const PrimitiveFactory::Creation INVALID{nullptr, Math::Point3D()};

static PrimitiveFactory buildPrimitiveFactory()
{
    PrimitiveFactory f;

    f.registerCreator("sphere", 7, 8, "x y z radius r g b [alpha]", [](const V &v) {
        if (v[3] <= 0.0 || !validColor(v, 4)) return INVALID;
        Math::Point3D c(v[0], v[1], v[2]);
        return make(std::make_shared<Sphere>(c, v[3], colorAt(v, 4)), c);
    });
    f.registerCreator("plane", 9, 10, "x y z nx ny nz r g b [alpha]", [](const V &v) {
        if (!nonZero(v[3], v[4], v[5]) || !validColor(v, 6)) return INVALID;
        Math::Point3D p(v[0], v[1], v[2]);
        return make(std::make_shared<Plane>(p, Math::Vector3D(v[3], v[4], v[5]), colorAt(v, 6)), p);
    });
    // The height parameter is kept for format compatibility: the cylinder is infinite.
    f.registerCreator("cylinder", 11, 12, "x y z radius height ax ay az r g b [alpha]", [](const V &v) {
        if (v[3] <= 0.0 || !nonZero(v[5], v[6], v[7]) || !validColor(v, 8)) return INVALID;
        Math::Point3D c(v[0], v[1], v[2]);
        return make(std::make_shared<Cylinder>(c, v[3], Math::Vector3D(v[5], v[6], v[7]), colorAt(v, 8)), c);
    });
    f.registerCreator("limited_cylinder", 11, 12, "x y z radius height ax ay az r g b [alpha]", [](const V &v) {
        if (v[3] <= 0.0 || v[4] <= 0.0 || !nonZero(v[5], v[6], v[7]) || !validColor(v, 8)) return INVALID;
        Math::Point3D c(v[0], v[1], v[2]);
        return make(std::make_shared<LimitedCylinder>(c, v[3], v[4],
            Math::Vector3D(v[5], v[6], v[7]), colorAt(v, 8)), c);
    });
    f.registerCreator("cone", 11, 12, "x y z height base_radius ax ay az r g b [alpha]", [](const V &v) {
        if (v[3] <= 0.0 || v[4] <= 0.0 || !nonZero(v[5], v[6], v[7]) || !validColor(v, 8)) return INVALID;
        Math::Point3D a(v[0], v[1], v[2]);
        return make(std::make_shared<Cone>(a, v[3], v[4], Math::Vector3D(v[5], v[6], v[7]), colorAt(v, 8)), a);
    });
    f.registerCreator("limited_cone", 11, 12, "x y z height base_radius ax ay az r g b [alpha]", [](const V &v) {
        if (v[3] <= 0.0 || v[4] <= 0.0 || !nonZero(v[5], v[6], v[7]) || !validColor(v, 8)) return INVALID;
        Math::Point3D a(v[0], v[1], v[2]);
        return make(std::make_shared<LimitedCone>(a, v[3], v[4],
            Math::Vector3D(v[5], v[6], v[7]), colorAt(v, 8)), a);
    });
    f.registerCreator("disk", 10, 11, "x y z radius nx ny nz r g b [alpha]", [](const V &v) {
        if (v[3] <= 0.0 || !nonZero(v[4], v[5], v[6]) || !validColor(v, 7)) return INVALID;
        Math::Point3D c(v[0], v[1], v[2]);
        return make(std::make_shared<Disk>(c, v[3], Math::Vector3D(v[4], v[5], v[6]), colorAt(v, 7)), c);
    });
    f.registerCreator("triangle", 12, 13, "x1 y1 z1 x2 y2 z2 x3 y3 z3 r g b [alpha]", [](const V &v) {
        if (!validColor(v, 9)) return INVALID;
        Math::Point3D p0(v[0], v[1], v[2]);
        Math::Point3D p1(v[3], v[4], v[5]);
        Math::Point3D p2(v[6], v[7], v[8]);
        Math::Vector3D e1 = p1 - p0;
        Math::Vector3D e2 = p2 - p0;
        Math::Vector3D cross(e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x);
        if (cross.length() < 1e-12) return INVALID; // degenerate triangle
        Math::Point3D centroid((v[0] + v[3] + v[6]) / 3.0, (v[1] + v[4] + v[7]) / 3.0, (v[2] + v[5] + v[8]) / 3.0);
        return make(std::make_shared<Triangle>(p0, p1, p2, colorAt(v, 9)), centroid);
    });
    f.registerCreator("torus", 8, 9, "x y z major_radius minor_radius r g b [alpha]", [](const V &v) {
        if (v[3] <= 0.0 || v[4] <= 0.0 || !validColor(v, 5)) return INVALID;
        Math::Point3D c(v[0], v[1], v[2]);
        return make(std::make_shared<Torus>(c, v[3], v[4], colorAt(v, 5)), c);
    });
    f.registerCreator("tanglecube", 7, 8, "x y z scale r g b [alpha]", [](const V &v) {
        if (v[3] <= 0.0 || !validColor(v, 4)) return INVALID;
        Math::Point3D c(v[0], v[1], v[2]);
        return make(std::make_shared<Tanglecube>(c, v[3], colorAt(v, 4)), c);
    });
    f.registerCreator("mobius", 8, 9, "x y z radius half_width r g b [alpha]", [](const V &v) {
        if (v[3] <= 0.0 || v[4] <= 0.0 || v[4] >= v[3] || !validColor(v, 5)) return INVALID;
        Math::Point3D c(v[0], v[1], v[2]);
        return make(std::make_shared<MobiusStrip>(c, v[3], v[4], colorAt(v, 5)), c);
    });
    f.registerCreator("mandelbulb", 9, 10, "x y z scale power iterations r g b [alpha]", [](const V &v) {
        if (v[3] <= 0.0 || v[4] < 2.0 || v[4] > 16.0 || v[5] < 1.0 || v[5] > 64.0
            || v[5] != std::floor(v[5]) || !validColor(v, 6)) return INVALID;
        Math::Point3D c(v[0], v[1], v[2]);
        return make(std::make_shared<Mandelbulb>(c, v[3], v[4], static_cast<int>(v[5]), colorAt(v, 6)), c);
    });
    return f;
}

static LightFactory::Creation light(std::shared_ptr<ILight> l)
{
    return LightFactory::Creation{std::move(l), Math::Point3D()};
}

static const LightFactory::Creation NO_LIGHT{nullptr, Math::Point3D()};

static LightFactory buildLightFactory()
{
    LightFactory f;

    f.registerCreator("ambient", 4, 4, "intensity r g b", [](const V &v) {
        if (v[0] < 0.0 || !validRGB(v, 1)) return NO_LIGHT;
        return light(std::make_shared<AmbientLight>(v[0], Math::Vector3D(v[1], v[2], v[3])));
    });
    f.registerCreator("directional", 7, 7, "dx dy dz intensity r g b", [](const V &v) {
        if (!nonZero(v[0], v[1], v[2]) || v[3] < 0.0 || !validRGB(v, 4)) return NO_LIGHT;
        return light(std::make_shared<DirectionalLight>(Math::Vector3D(v[0], v[1], v[2]),
            Math::Vector3D(v[4], v[5], v[6]), v[3]));
    });
    f.registerCreator("point", 7, 7, "x y z intensity r g b", [](const V &v) {
        if (v[3] < 0.0 || !validRGB(v, 4)) return NO_LIGHT;
        return light(std::make_shared<PointLight>(Math::Point3D(v[0], v[1], v[2]),
            Math::Vector3D(v[4], v[5], v[6]), v[3]));
    });
    f.registerCreator("ambientocclusion", 6, 6, "intensity r g b samples max_distance", [](const V &v) {
        if (v[0] < 0.0 || !validRGB(v, 1) || v[4] < 1.0 || v[5] <= 0.0) return NO_LIGHT;
        return light(std::make_shared<AmbientOcclusion>(v[0], Math::Vector3D(v[1], v[2], v[3]),
            static_cast<int>(v[4]), v[5]));
    });
    return f;
}

const PrimitiveFactory &RayTracer::defaultPrimitiveFactory()
{
    static const PrimitiveFactory factory = buildPrimitiveFactory();
    return factory;
}

const LightFactory &RayTracer::defaultLightFactory()
{
    static const LightFactory factory = buildLightFactory();
    return factory;
}
