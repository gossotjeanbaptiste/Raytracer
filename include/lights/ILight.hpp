#pragma once

#include "../utility/math/math.hpp"
#include "../primitives/iprimitive.hpp"

namespace RayTracer {
    class Scene;
    namespace Gpu { class Encoder; }

    // Light reaching a surface point, split for the Phong reflection model:
    // the diffuse part is multiplied by the object colour, the specular part
    // (highlight) is added on top with the colour of the light.
    struct LightContribution {
        Math::Vector3D diffuse;
        Math::Vector3D specular;

        LightContribution() : diffuse(0, 0, 0), specular(0, 0, 0) {}
        LightContribution(const Math::Vector3D &d, const Math::Vector3D &s) : diffuse(d), specular(s) {}
    };

    // Interface implemented by every light source.
    // A light computes its own contribution for a given hit point, so the
    // Scene never needs to know which concrete light types exist.
    class ILight {
        public:
            virtual ~ILight() = default;
            // `toViewer`: unit vector from the hit point towards the eye (for the specular term).
            virtual LightContribution illuminate(const HitRecord &hit, const Scene &scene,
                const Math::Vector3D &toViewer) const = 0;
            // Describes the light to the GPU raytracer (false: not supported, CPU rendering)
            virtual bool encodeGpu(Gpu::Encoder &) const { return false; }
    };

    // Shared Lambert + Phong computation for lights that have a direction.
    LightContribution phongShading(const HitRecord &hit, const Math::Vector3D &toLight,
        const Math::Vector3D &toViewer, const Math::Vector3D &lightColor, double visibility);
}
