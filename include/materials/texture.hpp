#pragma once

#include "../utility/math/math.hpp"
#include "image.hpp"
#include <memory>

namespace RayTracer {
    namespace Gpu { class Encoder; struct TextureDesc; }

    // How an image is wrapped around an object (texture and normal maps).
    enum class UVMapping { Planar, Spherical, Cylindrical };

    // Interface of every texture. `local` is the hit point in the object's own space
    // (so textures move with transformed objects), u/v come from the UV mapping.
    class ITexture {
        public:
            virtual ~ITexture() = default;
            virtual Math::Vector3D colorAt(const Math::Point3D &local, double u, double v) const = 0;
            virtual bool needsUV() const { return false; }
            // Describes the texture to the GPU raytracer (false: not supported, CPU rendering)
            virtual bool encodeGpu(Gpu::TextureDesc &, Gpu::Encoder &) const { return false; }
    };

    // Procedural 3D chessboard: alternates two colours in cubes of side `size`.
    class ChessboardTexture : public ITexture {
        private:
            Math::Vector3D colorA;
            Math::Vector3D colorB;
            double size;
        public:
            ChessboardTexture(const Math::Vector3D &a, const Math::Vector3D &b, double cellSize);
            Math::Vector3D colorAt(const Math::Point3D &local, double u, double v) const override;
            bool encodeGpu(Gpu::TextureDesc &desc, Gpu::Encoder &encoder) const override;
    };

    // Procedural Perlin noise (turbulence) blending two colours.
    class PerlinTexture : public ITexture {
        private:
            Math::Vector3D colorA;
            Math::Vector3D colorB;
            double scale;
        public:
            PerlinTexture(const Math::Vector3D &a, const Math::Vector3D &b, double noiseScale);
            Math::Vector3D colorAt(const Math::Point3D &local, double u, double v) const override;
            bool encodeGpu(Gpu::TextureDesc &desc, Gpu::Encoder &encoder) const override;

            // Classic improved Perlin noise in [-1, 1]
            static double noise(double x, double y, double z);
            // Sum of |noise| over several octaves, roughly in [0, 1]
            static double turbulence(const Math::Point3D &p, int octaves);
            // The 256-entry permutation table (shared with the editor's shader).
            static const int *permutationTable();
    };

    // Texture read from a PPM image file.
    class ImageTexture : public ITexture {
        private:
            std::shared_ptr<Image> image;
        public:
            explicit ImageTexture(std::shared_ptr<Image> img);
            Math::Vector3D colorAt(const Math::Point3D &local, double u, double v) const override;
            bool encodeGpu(Gpu::TextureDesc &desc, Gpu::Encoder &encoder) const override;
            bool needsUV() const override { return true; }
    };
}
