#pragma once

#include "ILight.hpp"

namespace RayTracer {
    // Light coming from infinitely far away along `direction` (direction the light travels).
    // Casts drop shadows.
    class DirectionalLight : public ILight {
        private:
            Math::Vector3D direction;
            Math::Vector3D color;
            double intensity;
        public:
            DirectionalLight(const Math::Vector3D &dir, const Math::Vector3D &col, double intens);
            Math::Vector3D illuminate(const HitRecord &hit, const Scene &scene) const override;
    };
}
