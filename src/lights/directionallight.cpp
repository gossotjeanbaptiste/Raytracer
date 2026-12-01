#include "lights/directionallight.hpp"
#include "utility/scene.hpp"
#include <algorithm>
#include <limits>

using namespace RayTracer;

DirectionalLight::DirectionalLight(const Math::Vector3D &dir, const Math::Vector3D &col, double intens)
    : direction(dir), color(col), intensity(intens)
{
    direction = direction / direction.length();
}

Math::Vector3D DirectionalLight::illuminate(const HitRecord &hit, const Scene &scene) const
{
    Math::Vector3D toLight = direction * -1.0;
    double diffuse = hit.normal.dot(toLight);
    if (diffuse <= 0.0)
        return Math::Vector3D(0, 0, 0);
    Ray shadowRay(hit.point + hit.normal * Scene::SHADOW_EPSILON, toLight);
    double visibility = scene.transmittance(shadowRay, std::numeric_limits<double>::infinity());
    return color * (intensity * diffuse * visibility);
}
