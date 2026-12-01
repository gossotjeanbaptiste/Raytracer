#pragma once

#include "math/math.hpp"
#include "ray.hpp"
#include "../primitives/rectangle.hpp"

namespace RayTracer {
    // Pinhole camera. By default it looks towards +Z; `rotation` (degrees, applied
    // around X, then Y, then Z) turns the view direction.
    class Camera {
        public:
            Math::Point3D origin;
            Rectangle3D screen;

            Camera();
            Camera(const Math::Point3D &position, const Math::Vector3D &rotation,
                double fovDegrees, double aspectRatio);

            // u, v in [0, 1]; (0, 0) is the bottom-left corner of the image.
            Ray ray(double u, double v) const
            {
                Math::Point3D pixelPos = screen.pointAt(u, v);
                Math::Vector3D direction = pixelPos - origin;
                return Ray(origin, direction / direction.length());
            }
    };
}
