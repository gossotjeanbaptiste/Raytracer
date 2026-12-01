#pragma once

#include "ILight.hpp"

namespace RayTracer {
    // Omnidirectional light located at `position`. Casts drop shadows.
    class PointLight : public ILight {
        private:
            Math::Point3D position;
            Math::Vector3D color;
            double intensity;
        public:
            PointLight(const Math::Point3D &pos, const Math::Vector3D &col, double intens);
            Math::Vector3D illuminate(const HitRecord &hit, const Scene &scene) const override;
    };
}
