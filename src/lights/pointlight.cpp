#include "lights/pointlight.hpp"
#include "gpu/gpuscene.hpp"
#include "utility/scene.hpp"

using namespace RayTracer;

PointLight::PointLight(const Math::Point3D &pos, const Math::Vector3D &col, double intens)
    : position(pos), color(col), intensity(intens)
{
}

LightContribution PointLight::illuminate(const HitRecord &hit, const Scene &scene,
    const Math::Vector3D &toViewer) const
{
    Math::Vector3D toLight = position - hit.point;
    double distance = toLight.length();
    if (distance < 1e-9)
        return LightContribution(color * intensity, Math::Vector3D(0, 0, 0));
    toLight /= distance;
    if (hit.normal.dot(toLight) <= 0.0)
        return LightContribution();
    Ray shadowRay(hit.point + hit.normal * Scene::SHADOW_EPSILON, toLight);
    double visibility = scene.transmittance(shadowRay, distance);
    return phongShading(hit, toLight, toViewer, color * intensity, visibility);
}

bool PointLight::encodeGpu(Gpu::Encoder &encoder) const
{
    return encoder.addLight(Gpu::POINT, color * intensity, Math::Vector3D(position.x, position.y, position.z));
}
