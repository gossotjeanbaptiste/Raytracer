#pragma once

#include <vector>
#include <memory>
#include "../primitives/iprimitive.hpp"
#include "../primitives/group.hpp"
#include "../lights/ILight.hpp"

namespace RayTracer {
    class Scene {
        private:
            std::vector<std::shared_ptr<IPrimitive>> primitives;
            std::shared_ptr<Group> root; // built by build(): BVH over all primitives
            std::vector<std::shared_ptr<ILight>> lights;
            Math::Vector3D backgroundColor;

            Math::Vector3D shadeSurface(const HitRecord &record, const Math::Vector3D &toViewer) const;

        public:
            // Offset applied along the normal before casting secondary rays
            // (shadows, ambient occlusion, reflection, refraction) to avoid self-intersection.
            static constexpr double SHADOW_EPSILON = 1e-4;
            static constexpr int MAX_DEPTH = 10;

            Scene() : backgroundColor(0, 0, 0) {}

            void addPrimitive(std::shared_ptr<IPrimitive> prim);
            void addLight(std::shared_ptr<ILight> light);
            void setBackgroundColor(const Math::Vector3D &color);
            const Math::Vector3D &getBackgroundColor() const { return backgroundColor; }
            std::size_t primitiveCount() const { return primitives.size(); }
            std::size_t lightCount() const { return lights.size(); }
            const std::vector<std::shared_ptr<IPrimitive>> &getPrimitives() const { return primitives; }
            const std::vector<std::shared_ptr<ILight>> &getLights() const { return lights; }

            // Must be called once all primitives are added (the parser does it).
            // `useBVH = false` keeps a plain list, only useful to measure the speed-up.
            void build(bool useBVH = true);

            // Closest intersection along the ray (hit == false if nothing is hit).
            HitRecord raycast(const Ray &ray) const;

            // Fraction of light reaching the end of the ray (1 = unobstructed, 0 = fully shadowed).
            // Semi-transparent objects let part of the light through.
            double transmittance(const Ray &ray, double maxDistance) const;

            // Full colour seen along a ray: lighting, transparency, refraction, reflection.
            Math::Vector3D traceRay(const Ray &ray, int depth = MAX_DEPTH) const;
    };
}
