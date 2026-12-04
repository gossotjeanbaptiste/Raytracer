#pragma once

#include "../utility/math/math.hpp"
#include "../utility/math/matrix4.hpp"
#include "iprimitive.hpp"
#include <memory>
#include <string>
#include <vector>

namespace RayTracer {
    // Accumulates the "transform:" lines that precede a primitive (or a group).
    //
    // Linear operations (rotate, scale, shear, matrix) are composed in the order they
    // are written and act around the object's own position (`pivot`), so a rotated or
    // scaled object stays in place instead of orbiting the world origin.
    // Translations simply add up.
    //
    // Final local -> world matrix:  M = T(pivot + translation) * L * T(-pivot)
    class Transform {
        private:
            Math::Matrix4 linear;        // rotation / scale / shear / user matrix part
            Math::Vector3D translation;
            Math::Point3D pivot;
            bool identity = true;

        public:
            Transform() : translation(0, 0, 0), pivot(0, 0, 0) {}

            Transform &translate(const Math::Vector3D &t);
            Transform &rotate(const Math::Vector3D &degrees);
            Transform &setScale(const Math::Vector3D &s);
            Transform &shear(double xy, double xz, double yx, double yz, double zx, double zy);
            // 3x3 linear part (row major) + translation
            Transform &applyMatrix(const Math::Matrix4 &matrix);
            Transform &setPivot(const Math::Point3D &p);

            // Applies one "transform:" line, given without the command itself
            // (e.g. {"rotate", "0", "30", "0"}). Shared by the scene parser and the editor.
            // Returns false and fills `error` if the line is invalid.
            bool applyLine(const std::vector<std::string> &args, std::string &error);

            bool hasTransform() const { return !identity; }
            bool isInvertible() const;
            Math::Matrix4 matrix() const;
    };

    // Decorator pattern: wraps any primitive and makes it transformable
    // without the primitive itself knowing about transformations.
    class TransformedPrimitive : public IPrimitive {
        private:
            std::shared_ptr<IPrimitive> primitive;
            Math::Matrix4 toWorld;
            Math::Matrix4 toLocal;
            Math::Matrix4 normalMatrix; // inverse-transpose of the linear part

        public:
            TransformedPrimitive(std::shared_ptr<IPrimitive> prim, const Transform &t);

            HitRecord hit(const Ray &ray) const override;
            bool encodeGpu(Gpu::Encoder &encoder) const override;
            bool boundingBox(AABB &box) const override;
    };
}
