#pragma once

#include "ILight.hpp"

namespace RayTracer {
    // Ambient light attenuated by how much of the hemisphere above the
    // hit point is blocked by nearby geometry.
    class AmbientOcclusion : public ILight {
        private:
            double intensity;
            Math::Vector3D color;
            int samples;
            double maxDistance;

            static Math::Vector3D randomHemisphereDirection(const Math::Vector3D &normal);

        public:
            AmbientOcclusion(double intens, const Math::Vector3D &col, int numSamples = 16, double maxDist = 10.0);

            // 0 = fully occluded, 1 = fully open
            double calculateOcclusion(const HitRecord &hit, const Scene &scene) const;
            LightContribution illuminate(const HitRecord &hit, const Scene &scene, const Math::Vector3D &toViewer) const override;
            bool encodeGpu(Gpu::Encoder &encoder) const override;
    };
}
