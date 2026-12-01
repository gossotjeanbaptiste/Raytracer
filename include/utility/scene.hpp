#pragma once

#include <vector>
#include <memory>
#include "../primitives/iprimitive.hpp"
#include "../lights/ILight.hpp"

namespace RayTracer {
    class Scene {
        private:
            std::vector<std::shared_ptr<IPrimitive>> primitives;
            std::vector<std::shared_ptr<ILight>> lights;
            Math::Vector3D backgroundColor;

            Math::Vector3D computeLighting(const HitRecord &record) const;

        public:
            // Offset applied along the normal before casting secondary rays
            // (shadows, ambient occlusion) to avoid self-intersection ("shadow acne").
            static constexpr double SHADOW_EPSILON = 1e-4;
            static constexpr int MAX_DEPTH = 10;

            Scene() : backgroundColor(0, 0, 0) {}

            void addPrimitive(std::shared_ptr<IPrimitive> prim);
            void addLight(std::shared_ptr<ILight> light);
            void setBackgroundColor(const Math::Vector3D &color);
            const Math::Vector3D &getBackgroundColor() const { return backgroundColor; }
            std::size_t primitiveCount() const { return primitives.size(); }
            std::size_t lightCount() const { return lights.size(); }

            // Closest intersection along the ray (hit == false if nothing is hit).
            HitRecord raycast(const Ray &ray) const;

            // Fraction of light reaching the end of the ray (1 = unobstructed, 0 = fully shadowed).
            // Semi-transparent objects let part of the light through.
            double transmittance(const Ray &ray, double maxDistance) const;

            // Full colour seen along a camera ray, including transparency.
            Math::Vector3D traceRay(const Ray &ray, int depth = MAX_DEPTH) const;
    };
}
