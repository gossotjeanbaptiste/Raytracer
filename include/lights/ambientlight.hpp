#pragma once

#include "ILight.hpp"

namespace RayTracer {
    class AmbientLight : public ILight {
        private:
            double intensity;
            Math::Vector3D color;
        public:
            AmbientLight(double intens, const Math::Vector3D &col);
            Math::Vector3D illuminate(const HitRecord &hit, const Scene &scene) const override;
    };
}
