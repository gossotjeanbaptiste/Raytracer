#pragma once

#include "iprimitive.hpp"

namespace RayTracer {
    // Möbius strip lying in the XY plane, centre circle of radius `radius`, half-width `halfWidth`.
    // Implicit cubic: -R^2 y + x^2 y + y^3 - 2Rxz - 2x^2 z - 2y^2 z + y z^2 = 0,
    // clipped to the points at most `halfWidth` away from the centre circle.
    class MobiusStrip : public IPrimitive {
        private:
            Math::Point3D center;
            double radius;
            double halfWidth;
            Math::Vector4D color;
        public:
            MobiusStrip(const Math::Point3D &c, double r, double w, const Math::Vector4D &col);
            HitRecord hit(const Ray &ray) const override;
            bool encodeGpu(Gpu::Encoder &encoder) const override;
            bool boundingBox(AABB &box) const override;
    };
}
