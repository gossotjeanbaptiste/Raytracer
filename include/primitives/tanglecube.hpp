#pragma once

#include "iprimitive.hpp"

namespace RayTracer {
    // Tanglecube: x^4 - 5x^2 + y^4 - 5y^2 + z^4 - 5z^2 + 11.8 = 0, scaled by `scale`.
    class Tanglecube : public IPrimitive {
        private:
            Math::Point3D center;
            double scale;
            Math::Vector4D color;
        public:
            Tanglecube(const Math::Point3D &c, double s, const Math::Vector4D &col);
            HitRecord hit(const Ray &ray) const override;
            bool encodeGpu(Gpu::Encoder &encoder) const override;
            bool boundingBox(AABB &box) const override;
    };
}
