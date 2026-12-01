#include "lights/ambientlight.hpp"

using namespace RayTracer;

AmbientLight::AmbientLight(double intens, const Math::Vector3D &col)
    : intensity(intens), color(col)
{
}

Math::Vector3D AmbientLight::illuminate(const HitRecord &, const Scene &) const
{
    return color * intensity;
}
