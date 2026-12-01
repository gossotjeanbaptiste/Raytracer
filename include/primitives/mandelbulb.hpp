#pragma once

#include "iprimitive.hpp"

namespace RayTracer {
    // Mandelbulb fractal rendered by distance-estimated ray marching (sphere tracing).
    class Mandelbulb : public IPrimitive {
        private:
            Math::Point3D center;
            double scale;
            double power;
            int iterations;
            Math::Vector4D color;

            double distanceEstimate(const Math::Vector3D &p) const; // in local units
        public:
            Mandelbulb(const Math::Point3D &c, double s, double pw, int iter, const Math::Vector4D &col);
            HitRecord hit(const Ray &ray) const override;
            bool boundingBox(AABB &box) const override;
    };
}
