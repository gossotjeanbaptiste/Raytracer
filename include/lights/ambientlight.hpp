#pragma once

#include "ILight.hpp"

namespace RayTracer {
    class AmbientLight : public ILight {
        private:
            double intensity;
            Math::Vector3D color;
        public:
            AmbientLight(double intens, const Math::Vector3D &col);
            LightContribution illuminate(const HitRecord &hit, const Scene &scene, const Math::Vector3D &toViewer) const override;
            bool encodeGpu(Gpu::Encoder &encoder) const override;
    };
}
