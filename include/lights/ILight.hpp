#pragma once

#include "../utility/math/math.hpp"
#include "../primitives/iprimitive.hpp"

namespace RayTracer {
    class Scene;

    // Interface implemented by every light source.
    // A light computes its own contribution for a given hit point, so the
    // Scene never needs to know which concrete light types exist.
    class ILight {
        public:
            virtual ~ILight() = default;
            virtual Math::Vector3D illuminate(const HitRecord &hit, const Scene &scene) const = 0;
    };
}
