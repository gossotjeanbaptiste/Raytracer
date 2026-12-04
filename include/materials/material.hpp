#pragma once

#include "../primitives/iprimitive.hpp"
#include "texture.hpp"
#include "image.hpp"
#include <memory>
#include <string>

namespace RayTracer {
    // Surface properties beyond the flat colour. Declared in the scene file with
    // "material:" lines placed before a primitive (or a group), like "transform:".
    struct Material {
        double reflection = 0.0;       // 0 = matte, 1 = perfect mirror
        double refractionIndex = 0.0;  // 0 = no refraction; otherwise IOR (glass ~1.5), used with alpha < 1
        double specular = 0.0;         // Phong specular coefficient (0 = no highlight)
        double shininess = 32.0;       // Phong exponent

        std::shared_ptr<ITexture> texture;     // replaces the flat colour (alpha is kept)
        std::shared_ptr<Image> normalMap;      // tangent-space normal map
        double normalStrength = 1.0;

        UVMapping mapping = UVMapping::Planar; // used by image texture and normal map
        double uvScale = 1.0;                  // world units covered by one image repetition

        bool emissive = false;                 // self-lit: the colour is shown as is, lights ignored
        std::string planet;                    // "material: planet NAME": a sphere also gets the rings of NAME

        // Read when an obj, torus or mobius is built (see primitives/wireframe.hpp), not when shading.
        double wireRadius = 0.0;               // > 0: the mesh becomes a cage of wires of this radius
        int wireRingStep = 1;                  // tube meshes: one ring out of N is kept
        int waves = 0;                         // > 0: waves of waveColor along the tube
        Math::Vector3D waveColor;
        double waveSharpness = 1.0;            // narrower crests when larger
        int asteroids = 0;                     // > 0: a torus becomes a belt of rocks (primitives/asteroids.hpp)
        double asteroidSize = 0.0;
        unsigned asteroidSeed = 1;

        bool isEmpty() const
        {
            return reflection == 0.0 && refractionIndex == 0.0 && specular == 0.0
                && !texture && !normalMap && !emissive && wireRadius == 0.0 && waves == 0
                && asteroids == 0;
        }
    };

    // Decorator pattern (again): gives a material to any primitive.
    // It sits *inside* the TransformedPrimitive, so the hit point it receives is in the
    // object's local space and textures stick to the object when it moves.
    // An inner material wins over an outer one (a group material is only a default).
    class MaterialPrimitive : public IPrimitive {
        private:
            std::shared_ptr<IPrimitive> primitive;
            std::shared_ptr<const Material> material;
            Math::Point3D pivot; // centre used by the spherical / cylindrical UV mappings

            void computeUV(const HitRecord &record, double &u, double &v) const;
            void applyNormalMap(HitRecord &record, double u, double v) const;

        public:
            MaterialPrimitive(std::shared_ptr<IPrimitive> prim, std::shared_ptr<const Material> mat,
                const Math::Point3D &center);

            HitRecord hit(const Ray &ray) const override;
            bool boundingBox(AABB &box) const override { return primitive->boundingBox(box); }
            bool encodeGpu(Gpu::Encoder &encoder) const override;
    };
}
