#include "primitives/wireframe.hpp"
#include "primitives/limited_cylinder.hpp"
#include "primitives/sphere.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

using namespace RayTracer;

namespace {
    const double PI = 3.14159265358979323846;

    class CageBuilder {
        public:
            explicit CageBuilder(double radius) : radius(radius) {}

            void wire(const Math::Point3D &a, const Math::Point3D &b, const Math::Vector4D &color)
            {
                Math::Vector3D d = b - a;
                double length = d.length();
                if (length > 1e-12)
                    parts.push_back(std::make_shared<LimitedCylinder>(a, radius, length, d, color));
            }

            void joint(const Math::Point3D &p, const Math::Vector4D &color)
            {
                parts.push_back(std::make_shared<Sphere>(p, radius, color));
            }

            std::vector<std::shared_ptr<IPrimitive>> parts;

        private:
            double radius;
    };

    // Number of vertices per ring if the mesh is a tube stored ring by ring, else 0.
    std::size_t tubeRingSize(const ObjMesh &mesh)
    {
        const std::size_t n = mesh.vertices.size();
        const std::vector<std::size_t> &first = mesh.faces.front();
        if (first.size() != 4)
            return 0;
        // The second vertex of the first quad is the same side of the next ring
        std::size_t m = (first[1] + n - first[0]) % n;
        m = std::min(m, n - m);
        if (m < 3 || n % m != 0 || n / m < 3)
            return 0;
        const std::size_t rings = n / m;
        auto next = [](std::size_t a, std::size_t b, std::size_t count) {
            return (a + 1) % count == b || (b + 1) % count == a;
        };
        for (const std::vector<std::size_t> &face : mesh.faces) {
            if (face.size() != 4)
                return 0;
            for (std::size_t k = 0; k < 4; ++k) {
                std::size_t a = face[k], b = face[(k + 1) % 4];
                bool around = a / m == b / m && next(a % m, b % m, m);
                bool along = a % m == b % m && next(a / m, b / m, rings);
                if (!around && !along)
                    return 0;
            }
        }
        return m;
    }

    Math::Vector4D waveColorAt(const WireframeStyle &style, double u)
    {
        if (style.waves <= 0)
            return style.color;
        double wave = std::pow(0.5 + 0.5 * std::cos(2.0 * PI * style.waves * u), style.waveSharpness);
        const Math::Vector4D &c = style.color;
        const Math::Vector3D &w = style.waveColor;
        return Math::Vector4D(c.x + (w.x - c.x) * wave, c.y + (w.y - c.y) * wave, c.z + (w.z - c.z) * wave, c.w);
    }

    void buildTube(const ObjMesh &mesh, std::size_t sides, const WireframeStyle &style, CageBuilder &cage)
    {
        const std::size_t rings = mesh.vertices.size() / sides;
        const std::size_t step = static_cast<std::size_t>(style.ringStep);
        if (rings % step != 0)
            throw std::runtime_error("the " + std::to_string(rings) + " rings of the mesh are not a multiple of the "
                "ring step " + std::to_string(step));
        const double shift = style.flow / 360.0 * static_cast<double>(rings); // in rings

        // Ring i moved by `shift` rings along the tube, between two rings of the mesh
        auto slid = [&](std::size_t i) {
            double pos = static_cast<double>(i) + shift;
            double base = std::floor(pos);
            double k = pos - base;
            long r = static_cast<long>(base) % static_cast<long>(rings);
            std::size_t r0 = static_cast<std::size_t>(r < 0 ? r + static_cast<long>(rings) : r);
            std::size_t r1 = (r0 + 1) % rings;
            std::vector<Math::Point3D> ring(sides);
            for (std::size_t j = 0; j < sides; ++j) {
                const Math::Point3D &a = mesh.vertices[r0 * sides + j];
                const Math::Point3D &b = mesh.vertices[r1 * sides + j];
                ring[j] = a + (b - a) * k;
            }
            return ring;
        };
        auto position = [&](double ring) { return (ring + shift) / static_cast<double>(rings); };

        std::vector<Math::Point3D> current = slid(0);
        const std::vector<Math::Point3D> first = current;
        for (std::size_t i = 0; i < rings; i += step) {
            std::vector<Math::Point3D> next = i + step < rings ? slid(i + step) : first;
            Math::Vector4D ringColor = waveColorAt(style, position(static_cast<double>(i)));
            Math::Vector4D railColor = waveColorAt(style, position(static_cast<double>(i) + step / 2.0));
            for (std::size_t j = 0; j < sides; ++j) {
                cage.wire(current[j], current[(j + 1) % sides], ringColor); // around the tube
                cage.wire(current[j], next[j], railColor);                  // along the tube
                cage.joint(current[j], ringColor);
            }
            current = std::move(next);
        }
    }

    void buildEdges(const ObjMesh &mesh, const WireframeStyle &style, CageBuilder &cage)
    {
        std::set<std::pair<std::size_t, std::size_t>> edges;
        for (const std::vector<std::size_t> &face : mesh.faces)
            for (std::size_t k = 0; k < face.size(); ++k) {
                std::size_t a = face[k], b = face[(k + 1) % face.size()];
                edges.insert({std::min(a, b), std::max(a, b)});
            }
        std::vector<bool> used(mesh.vertices.size(), false);
        for (const auto &[a, b] : edges) {
            cage.wire(mesh.vertices[a], mesh.vertices[b], style.color);
            used[a] = used[b] = true;
        }
        for (std::size_t i = 0; i < used.size(); ++i)
            if (used[i])
                cage.joint(mesh.vertices[i], style.color);
    }
}

std::shared_ptr<Group> RayTracer::buildWireframe(const ObjMesh &mesh, const WireframeStyle &style, bool useBVH)
{
    CageBuilder cage(style.radius);
    std::size_t sides = tubeRingSize(mesh);
    if (sides > 0) {
        buildTube(mesh, sides, style, cage);
    } else {
        if (style.waves > 0 || style.flowing || style.ringStep > 1)
            throw std::runtime_error("waves, flow and ring step need a tube mesh stored ring by ring "
                "(quads joining each ring to the next one)");
        buildEdges(mesh, style, cage);
    }
    return std::make_shared<Group>(std::move(cage.parts), useBVH);
}
