#include "lights/directionallight.hpp"
#include "gpu/gpuscene.hpp"
#include "utility/scene.hpp"
#include <limits>

using namespace RayTracer;

DirectionalLight::DirectionalLight(const Math::Vector3D &dir, const Math::Vector3D &col, double intens)
    : direction(dir), color(col), intensity(intens)
{
    direction = direction / direction.length();
}

LightContribution DirectionalLight::illuminate(const HitRecord &hit, const Scene &scene,
    const Math::Vector3D &toViewer) const
{
    Math::Vector3D toLight = direction * -1.0;
    if (hit.normal.dot(toLight) <= 0.0)
        return LightContribution();
    Ray shadowRay(hit.point + hit.normal * Scene::SHADOW_EPSILON, toLight);
    double visibility = scene.transmittance(shadowRay, std::numeric_limits<double>::infinity());
    return phongShading(hit, toLight, toViewer, color * intensity, visibility);
}

bool DirectionalLight::encodeGpu(Gpu::Encoder &encoder) const
{
    return encoder.addLight(Gpu::DIRECTIONAL, color * intensity, direction);
}
