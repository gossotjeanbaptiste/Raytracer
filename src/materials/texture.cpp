#include "materials/texture.hpp"
#include "gpu/gpuscene.hpp"
#include <cmath>

using namespace RayTracer;

// ---------------- Chessboard ----------------

ChessboardTexture::ChessboardTexture(const Math::Vector3D &a, const Math::Vector3D &b, double cellSize)
    : colorA(a), colorB(b), size(cellSize)
{
}

Math::Vector3D ChessboardTexture::colorAt(const Math::Point3D &p, double, double) const
{
    // Tiny offset so that faces lying exactly on a cell boundary (e.g. a plane at y = 0) are stable.
    const double e = 1e-6;
    long sum = static_cast<long>(std::floor((p.x + e) / size))
             + static_cast<long>(std::floor((p.y + e) / size))
             + static_cast<long>(std::floor((p.z + e) / size));
    return (sum % 2 == 0) ? colorA : colorB;
}

// ---------------- Perlin noise ----------------

// Ken Perlin's reference permutation (improved noise, 2002).
static const int PERMUTATION[256] = {
    151, 160, 137, 91, 90, 15, 131, 13, 201, 95, 96, 53, 194, 233, 7, 225, 140, 36, 103, 30, 69,
    142, 8, 99, 37, 240, 21, 10, 23, 190, 6, 148, 247, 120, 234, 75, 0, 26, 197, 62, 94, 252, 219,
    203, 117, 35, 11, 32, 57, 177, 33, 88, 237, 149, 56, 87, 174, 20, 125, 136, 171, 168, 68, 175,
    74, 165, 71, 134, 139, 48, 27, 166, 77, 146, 158, 231, 83, 111, 229, 122, 60, 211, 133, 230,
    220, 105, 92, 41, 55, 46, 245, 40, 244, 102, 143, 54, 65, 25, 63, 161, 1, 216, 80, 73, 209, 76,
    132, 187, 208, 89, 18, 169, 200, 196, 135, 130, 116, 188, 159, 86, 164, 100, 109, 198, 173,
    186, 3, 64, 52, 217, 226, 250, 124, 123, 5, 202, 38, 147, 118, 126, 255, 82, 85, 212, 207, 206,
    59, 227, 47, 16, 58, 17, 182, 189, 28, 42, 223, 183, 170, 213, 119, 248, 152, 2, 44, 154, 163,
    70, 221, 153, 101, 155, 167, 43, 172, 9, 129, 22, 39, 253, 19, 98, 108, 110, 79, 113, 224, 232,
    178, 185, 112, 104, 218, 246, 97, 228, 251, 34, 242, 193, 238, 210, 144, 12, 191, 179, 162,
    241, 81, 51, 145, 235, 249, 14, 239, 107, 49, 192, 214, 31, 181, 199, 106, 157, 184, 84, 204,
    176, 115, 121, 50, 45, 127, 4, 150, 254, 138, 236, 205, 93, 222, 114, 67, 29, 24, 72, 243, 141,
    128, 195, 78, 66, 215, 61, 156, 180
};

static int perm(int i)
{
    return PERMUTATION[i & 255];
}

const int *PerlinTexture::permutationTable()
{
    return PERMUTATION;
}

static double fade(double t)
{
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}

static double lerp(double t, double a, double b)
{
    return a + t * (b - a);
}

static double grad(int hash, double x, double y, double z)
{
    int h = hash & 15;
    double u = h < 8 ? x : y;
    double v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
    return ((h & 1) == 0 ? u : -u) + ((h & 2) == 0 ? v : -v);
}

double PerlinTexture::noise(double x, double y, double z)
{
    int X = static_cast<int>(std::floor(x)) & 255;
    int Y = static_cast<int>(std::floor(y)) & 255;
    int Z = static_cast<int>(std::floor(z)) & 255;
    x -= std::floor(x);
    y -= std::floor(y);
    z -= std::floor(z);
    double u = fade(x);
    double v = fade(y);
    double w = fade(z);
    int A = perm(X) + Y;
    int AA = perm(A) + Z;
    int AB = perm(A + 1) + Z;
    int B = perm(X + 1) + Y;
    int BA = perm(B) + Z;
    int BB = perm(B + 1) + Z;

    return lerp(w,
        lerp(v, lerp(u, grad(perm(AA), x, y, z), grad(perm(BA), x - 1, y, z)),
                lerp(u, grad(perm(AB), x, y - 1, z), grad(perm(BB), x - 1, y - 1, z))),
        lerp(v, lerp(u, grad(perm(AA + 1), x, y, z - 1), grad(perm(BA + 1), x - 1, y, z - 1)),
                lerp(u, grad(perm(AB + 1), x, y - 1, z - 1), grad(perm(BB + 1), x - 1, y - 1, z - 1))));
}

double PerlinTexture::turbulence(const Math::Point3D &p, int octaves)
{
    double sum = 0.0;
    double frequency = 1.0;
    double amplitude = 1.0;
    double norm = 0.0;
    for (int i = 0; i < octaves; ++i) {
        sum += amplitude * std::abs(noise(p.x * frequency, p.y * frequency, p.z * frequency));
        norm += amplitude;
        frequency *= 2.0;
        amplitude *= 0.5;
    }
    return sum / norm;
}

PerlinTexture::PerlinTexture(const Math::Vector3D &a, const Math::Vector3D &b, double noiseScale)
    : colorA(a), colorB(b), scale(noiseScale)
{
}

Math::Vector3D PerlinTexture::colorAt(const Math::Point3D &p, double, double) const
{
    Math::Point3D q(p.x * scale, p.y * scale, p.z * scale);
    // Marble-like veins: a sine wave disturbed by turbulence
    double t = 0.5 + 0.5 * std::sin(q.x + 6.0 * turbulence(q, 5));
    return colorA * (1.0 - t) + colorB * t;
}

// ---------------- Image ----------------

ImageTexture::ImageTexture(std::shared_ptr<Image> img)
    : image(std::move(img))
{
}

Math::Vector3D ImageTexture::colorAt(const Math::Point3D &, double u, double v) const
{
    return image->sample(u, v);
}

// ---------------- GPU ----------------

bool ChessboardTexture::encodeGpu(Gpu::TextureDesc &desc, Gpu::Encoder &) const
{
    desc.type = Gpu::CHESSBOARD;
    desc.colorA = colorA;
    desc.colorB = colorB;
    desc.size = size;
    return true;
}

bool PerlinTexture::encodeGpu(Gpu::TextureDesc &desc, Gpu::Encoder &) const
{
    desc.type = Gpu::PERLIN;
    desc.colorA = colorA;
    desc.colorB = colorB;
    desc.size = scale;
    return true;
}

bool ImageTexture::encodeGpu(Gpu::TextureDesc &desc, Gpu::Encoder &encoder) const
{
    desc.type = Gpu::IMAGE_TEXTURE;
    desc.image = encoder.addImage(image);
    return desc.image >= 0;
}
