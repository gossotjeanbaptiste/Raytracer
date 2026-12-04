#include "primitives/asteroids.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <random>
#include <utility>

using namespace RayTracer;

namespace {
    using Face = std::array<std::size_t, 3>;

    // Unit sphere made of 80 triangles (icosahedron split once): the shape every rock starts from
    struct Rock {
        std::vector<Math::Vector3D> vertices;
        std::vector<Face> faces;
    };

    Math::Vector3D unit(const Math::Vector3D &v)
    {
        return v / v.length();
    }

    const Rock &baseRock()
    {
        static const Rock rock = [] {
            const double g = (1.0 + std::sqrt(5.0)) / 2.0;
            Rock r;
            for (const auto &v : {Math::Vector3D(-1, g, 0), Math::Vector3D(1, g, 0), Math::Vector3D(-1, -g, 0),
                     Math::Vector3D(1, -g, 0), Math::Vector3D(0, -1, g), Math::Vector3D(0, 1, g),
                     Math::Vector3D(0, -1, -g), Math::Vector3D(0, 1, -g), Math::Vector3D(g, 0, -1),
                     Math::Vector3D(g, 0, 1), Math::Vector3D(-g, 0, -1), Math::Vector3D(-g, 0, 1)})
                r.vertices.push_back(unit(v));
            const std::vector<Face> icosahedron = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11},
                {1, 5, 9}, {5, 11, 4}, {11, 10, 2}, {10, 7, 6}, {7, 1, 8}, {3, 9, 4}, {3, 4, 2}, {3, 2, 6},
                {3, 6, 8}, {3, 8, 9}, {4, 9, 5}, {2, 4, 11}, {6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
            std::map<std::pair<std::size_t, std::size_t>, std::size_t> middles;
            auto middle = [&](std::size_t a, std::size_t b) {
                auto key = std::minmax(a, b);
                auto it = middles.find(key);
                if (it != middles.end())
                    return it->second;
                r.vertices.push_back(unit(r.vertices[a] + r.vertices[b]));
                return middles[key] = r.vertices.size() - 1;
            };
            for (const Face &f : icosahedron) {
                std::size_t ab = middle(f[0], f[1]), bc = middle(f[1], f[2]), ca = middle(f[2], f[0]);
                r.faces.push_back({f[0], ab, ca});
                r.faces.push_back({f[1], bc, ab});
                r.faces.push_back({f[2], ca, bc});
                r.faces.push_back({ab, bc, ca});
            }
            return r;
        }();
        return rock;
    }

    // Same numbers on every compiler: the standard distributions are not specified bit for bit
    class Random {
        public:
            explicit Random(unsigned seed) : engine(seed) {}
            double next() { return static_cast<double>(engine() >> 8) / 16777216.0; } // [0, 1)
            double between(double a, double b) { return a + (b - a) * next(); }
        private:
            std::mt19937 engine;
    };

    // Rotation of `v` by `angle` around the unit `axis` (Rodrigues)
    Math::Vector3D rotate(const Math::Vector3D &v, const Math::Vector3D &axis, double angle)
    {
        double c = std::cos(angle), s = std::sin(angle);
        Math::Vector3D cross(axis.y * v.z - axis.z * v.y, axis.z * v.x - axis.x * v.z, axis.x * v.y - axis.y * v.x);
        return v * c + cross * s + axis * (axis.dot(v) * (1.0 - c));
    }
}

std::vector<TubeTriangle> RayTracer::asteroidBelt(const std::vector<double> &v, const AsteroidBelt &belt,
    const WireframeStyle &style)
{
    std::vector<TubeTriangle> triangles;
    if (v.size() < 5 || belt.count <= 0 || belt.size <= 0.0)
        return triangles;
    const Math::Point3D center(v[0], v[1], v[2]);
    const double R = v[3], r = v[4];
    const double orbit = style.flow * M_PI / 180.0;
    const Rock &base = baseRock();
    Random random(belt.seed);
    triangles.reserve(static_cast<std::size_t>(belt.count) * base.faces.size());
    std::vector<Math::Point3D> points(base.vertices.size());
    for (int i = 0; i < belt.count; ++i) {
        // Uniform in the volume of the torus: the outer side of the tube holds more rocks
        double theta, rho, phi;
        do {
            theta = random.between(0.0, 2.0 * M_PI);
            rho = r * std::sqrt(random.next());
            phi = random.between(0.0, 2.0 * M_PI);
        } while (random.next() * (R + r) > R + rho * std::cos(phi));
        // Shape: lumps on each vertex, flattened along three random axes, random size
        double size = belt.size * random.between(0.35, 1.0);
        Math::Vector3D stretch(random.between(0.55, 1.0), random.between(0.55, 1.0), random.between(0.55, 1.0));
        Math::Vector3D spinAxis = unit(Math::Vector3D(random.between(-1, 1), random.between(-1, 1),
            random.between(-1, 1)) + Math::Vector3D(1e-9, 0, 0));
        double spinStart = random.between(0.0, 2.0 * M_PI);
        int turns = static_cast<int>(random.between(1.0, 3.999)) * (random.next() < 0.5 ? -1 : 1); // per orbit
        double shade = random.between(0.7, 1.1);
        // Each rock keeps its colour while the belt orbits (the waves travel with the rocks)
        double wave = waveValue(style, theta / (2.0 * M_PI));
        Math::Vector4D c = waveColor(style, wave);
        Math::Vector4D color(std::min(255.0, c.x * shade), std::min(255.0, c.y * shade), std::min(255.0, c.z * shade), c.w);

        double d = R + rho * std::cos(phi), angle = theta + orbit;
        Math::Vector3D position(d * std::cos(angle), d * std::sin(angle), rho * std::sin(phi));
        for (std::size_t k = 0; k < base.vertices.size(); ++k) {
            const Math::Vector3D &b = base.vertices[k];
            Math::Vector3D lumpy = Math::Vector3D(b.x * stretch.x, b.y * stretch.y, b.z * stretch.z)
                * (size * random.between(0.75, 1.1));
            Math::Vector3D turned = rotate(lumpy, spinAxis, spinStart + turns * orbit);
            points[k] = center + position + turned;
        }
        for (const Face &f : base.faces)
            triangles.push_back({points[f[0]], points[f[1]], points[f[2]], color, wave});
    }
    return triangles;
}
