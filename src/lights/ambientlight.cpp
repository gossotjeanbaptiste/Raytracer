#include "lights/ambientlight.hpp"
#include "gpu/gpuscene.hpp"

using namespace RayTracer;

AmbientLight::AmbientLight(double intens, const Math::Vector3D &col)
    : intensity(intens), color(col)
{
}

LightContribution AmbientLight::illuminate(const HitRecord &, const Scene &, const Math::Vector3D &) const
{
    return LightContribution(color * intensity, Math::Vector3D(0, 0, 0));
}

bool AmbientLight::encodeGpu(Gpu::Encoder &encoder) const
{
    return encoder.addLight(Gpu::AMBIENT, color * intensity, Math::Vector3D(0, 0, 0));
}
