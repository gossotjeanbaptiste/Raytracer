#include "lights/ILight.hpp"
#include "materials/material.hpp"
#include <cmath>

using namespace RayTracer;

LightContribution RayTracer::phongShading(const HitRecord &hit, const Math::Vector3D &toLight,
    const Math::Vector3D &toViewer, const Math::Vector3D &lightColor, double visibility)
{
    double lambert = hit.normal.dot(toLight);
    if (lambert <= 0.0 || visibility <= 0.0)
        return LightContribution();

    LightContribution result(lightColor * (lambert * visibility), Math::Vector3D(0, 0, 0));
    if (hit.material != nullptr && hit.material->specular > 0.0) {
        // Phong: reflect the light direction around the normal and compare with the view direction.
        Math::Vector3D reflected = hit.normal * (2.0 * lambert) - toLight;
        double cosAlpha = reflected.dot(toViewer);
        if (cosAlpha > 0.0) {
            double highlight = hit.material->specular * std::pow(cosAlpha, hit.material->shininess);
            result.specular = lightColor * (highlight * visibility);
        }
    }
    return result;
}
