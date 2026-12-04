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

        public:
            // Distance from a point (in units of `scale`, relative to the centre) to the fractal.
            // Public so the editor can build a preview mesh.
            double distanceEstimate(const Math::Vector3D &p) const;
            Mandelbulb(const Math::Point3D &c, double s, double pw, int iter, const Math::Vector4D &col);
            // Radius (in units of `scale`) of a sphere that contains the whole fractal.
            double boundRadius() const;
            HitRecord hit(const Ray &ray) const override;
            bool encodeGpu(Gpu::Encoder &encoder) const override;
            bool boundingBox(AABB &box) const override;
    };
}
