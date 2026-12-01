#include "lights/pointlight.hpp"
#include "utility/scene.hpp"

using namespace RayTracer;

PointLight::PointLight(const Math::Point3D &pos, const Math::Vector3D &col, double intens)
    : position(pos), color(col), intensity(intens)
{
}

Math::Vector3D PointLight::illuminate(const HitRecord &hit, const Scene &scene) const
{
    Math::Vector3D toLight = position - hit.point;
    double distance = toLight.length();
    if (distance < 1e-9)
        return color * intensity;
    toLight /= distance;
    double diffuse = hit.normal.dot(toLight);
    if (diffuse <= 0.0)
        return Math::Vector3D(0, 0, 0);
    Ray shadowRay(hit.point + hit.normal * Scene::SHADOW_EPSILON, toLight);
    double visibility = scene.transmittance(shadowRay, distance);
    return color * (intensity * diffuse * visibility);
}
