#pragma once

#include "../utility/math/math.hpp"
#include "iprimitive.hpp"
#include <memory>

namespace RayTracer {
    // Scale, then rotation (degrees, around X then Y then Z), then translation.
    // Scale and rotation are applied around `pivot` (the object's own position),
    // so a rotated or scaled object stays in place instead of orbiting the world origin.
    class Transform {
        private:
            Math::Vector3D translation;
            Math::Vector3D rotation;
            Math::Vector3D scale;
            Math::Point3D pivot;

        public:
            Transform() : translation(0, 0, 0), rotation(0, 0, 0), scale(1, 1, 1), pivot(0, 0, 0) {}

            Transform &translate(const Math::Vector3D &t);
            Transform &rotate(const Math::Vector3D &r);
            Transform &setScale(const Math::Vector3D &s);
            Transform &setPivot(const Math::Point3D &p);

            // Local (object) space -> world space
            Math::Point3D apply(const Math::Point3D &point) const;
            Math::Vector3D applyToNormal(const Math::Vector3D &normal) const;

            // World space -> local (object) space
            Math::Point3D inverse(const Math::Point3D &point) const;
            Math::Vector3D inverseDirection(const Math::Vector3D &dir) const;

            bool hasTransform() const;
    };

    // Decorator pattern: wraps any primitive and makes it transformable
    // without the primitive itself knowing about transformations.
    class TransformedPrimitive : public IPrimitive {
        private:
            std::shared_ptr<IPrimitive> primitive;
            Transform transform;

        public:
            TransformedPrimitive(std::shared_ptr<IPrimitive> prim, const Transform &t);

            HitRecord hit(const Ray &ray) const override;
    };
}
