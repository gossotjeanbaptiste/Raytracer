#include "primitives/wireframe.hpp"
#include "primitives/limited_cylinder.hpp"
#include "primitives/sphere.hpp"
#include "primitives/triangle.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

using namespace RayTracer;

namespace {
    const double PI = M_PI;

    // Number of vertices per ring if the mesh is a closed tube stored ring by ring, else 0.
    // Closed: the last ring is joined to the first one (an open tube gets the plain edges).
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
        bool closed = false;
        for (const std::vector<std::size_t> &face : mesh.faces) {
            if (face.size() != 4)
                return 0;
            for (std::size_t k = 0; k < 4; ++k) {
                std::size_t a = face[k], b = face[(k + 1) % 4];
                bool around = a / m == b / m && next(a % m, b % m, m);
                bool along = a % m == b % m && next(a / m, b / m, rings);
                if (!around && !along)
                    return 0;
                closed = closed || (along && std::max(a / m, b / m) - std::min(a / m, b / m) == rings - 1);
            }
        }
        return closed ? m : 0;
    }

    // Wave value (0..1) and colour at curve position u (0..1 = the whole tube)
    double waveAt(const WireframeStyle &style, double u)
    {
        if (style.waves <= 0)
            return 0.0;
        return std::pow(0.5 + 0.5 * std::cos(2.0 * PI * style.waves * u), style.waveSharpness);
    }

    Math::Vector4D colorOf(const WireframeStyle &style, double wave)
    {
        const Math::Vector4D &c = style.color;
        const Math::Vector3D &w = style.waveColor;
        return Math::Vector4D(c.x + (w.x - c.x) * wave, c.y + (w.y - c.y) * wave, c.z + (w.z - c.z) * wave, c.w);
    }

    // The tube with its rings moved by the flow: ring i is taken `shift` rings further along
    // the tube, between two rings of the mesh, and keeps its own colour: the waves travel with
    // the rings (taking the colour of the new place would keep them still).
    class SlidTube {
        public:
            SlidTube(const ObjMesh &mesh, std::size_t sides, const WireframeStyle &style)
                : mesh(mesh), sides(sides), rings(mesh.vertices.size() / sides), style(style),
                  shift(style.flow / 360.0 * static_cast<double>(rings))
            {
            }
            const ObjMesh &mesh;
            const std::size_t sides;
            const std::size_t rings;
            const WireframeStyle &style;
            const double shift; // in rings

            std::vector<Math::Point3D> ring(std::size_t i) const
            {
                double pos = static_cast<double>(i % rings) + shift;
                double base = std::floor(pos);
                double k = pos - base;
                long r = static_cast<long>(base) % static_cast<long>(rings);
                std::size_t r0 = static_cast<std::size_t>(r < 0 ? r + static_cast<long>(rings) : r);
                std::size_t r1 = (r0 + 1) % rings;
                std::vector<Math::Point3D> points(sides);
                for (std::size_t j = 0; j < sides; ++j) {
                    const Math::Point3D &a = mesh.vertices[r0 * sides + j];
                    const Math::Point3D &b = mesh.vertices[r1 * sides + j];
                    points[j] = a + (b - a) * k;
                }
                return points;
            }
            // Wave value of ring `ringPosition` (fractions between two rings), wherever the flow moved it
            double wave(double ringPosition) const
            {
                return waveAt(style, ringPosition / static_cast<double>(rings));
            }
    };

    void tubeCage(const SlidTube &tube, WireCage &cage)
    {
        const std::size_t step = static_cast<std::size_t>(tube.style.ringStep);
        if (tube.rings % step != 0)
            throw std::runtime_error("the " + std::to_string(tube.rings) + " rings of the mesh are not a multiple of "
                "the ring step " + std::to_string(step));
        std::vector<Math::Point3D> current = tube.ring(0);
        for (std::size_t i = 0; i < tube.rings; i += step) {
            std::vector<Math::Point3D> next = tube.ring(i + step);
            double ringWave = tube.wave(static_cast<double>(i));
            double railWave = tube.wave(static_cast<double>(i) + static_cast<double>(step) / 2.0);
            Math::Vector4D ringColor = colorOf(tube.style, ringWave);
            Math::Vector4D railColor = colorOf(tube.style, railWave);
            for (std::size_t j = 0; j < tube.sides; ++j) {
                cage.wires.push_back({current[j], current[(j + 1) % tube.sides], ringColor, ringWave}); // around
                cage.wires.push_back({current[j], next[j], railColor, railWave});                       // along
                cage.joints.push_back({current[j], ringColor, ringWave});
            }
            current = std::move(next);
        }
    }

    // Size of the ring of a tube mesh, or an error naming what needs it
    std::size_t requireTube(const ObjMesh &mesh, const char *what)
    {
        std::size_t sides = tubeRingSize(mesh);
        if (sides == 0)
            throw std::runtime_error(std::string(what) + " need a closed tube mesh stored ring by ring "
                "(quads joining each ring to the next one, the last ring to the first)");
        return sides;
    }

    void edgeCage(const ObjMesh &mesh, const WireframeStyle &style, WireCage &cage)
    {
        std::set<std::pair<std::size_t, std::size_t>> edges;
        for (const std::vector<std::size_t> &face : mesh.faces)
            for (std::size_t k = 0; k < face.size(); ++k) {
                std::size_t a = face[k], b = face[(k + 1) % face.size()];
                edges.insert({std::min(a, b), std::max(a, b)});
            }
        std::vector<bool> used(mesh.vertices.size(), false);
        for (const auto &[a, b] : edges) {
            cage.wires.push_back({mesh.vertices[a], mesh.vertices[b], style.color, 0.0});
            used[a] = used[b] = true;
        }
        for (std::size_t i = 0; i < used.size(); ++i)
            if (used[i])
                cage.joints.push_back({mesh.vertices[i], style.color, 0.0});
    }
}

WireCage RayTracer::wireframeCage(const ObjMesh &mesh, const WireframeStyle &style)
{
    WireCage cage;
    if (tubeRingSize(mesh) > 0 || style.waves > 0 || style.flowing || style.ringStep > 1)
        tubeCage(SlidTube(mesh, requireTube(mesh, "waves, flow and ring step"), style), cage);
    else
        edgeCage(mesh, style, cage);
    return cage;
}

std::vector<TubeTriangle> RayTracer::tubeSurface(const ObjMesh &mesh, const WireframeStyle &style)
{
    SlidTube tube(mesh, requireTube(mesh, "'material: wave' and 'animate: flow'"), style);
    std::vector<TubeTriangle> triangles;
    triangles.reserve(tube.rings * tube.sides * 2);
    std::vector<Math::Point3D> current = tube.ring(0);
    for (std::size_t i = 0; i < tube.rings; ++i) {
        std::vector<Math::Point3D> next = tube.ring(i + 1);
        double wave = tube.wave(static_cast<double>(i) + 0.5);
        Math::Vector4D color = colorOf(style, wave);
        for (std::size_t j = 0; j < tube.sides; ++j) {
            std::size_t k = (j + 1) % tube.sides;
            triangles.push_back({current[j], next[j], next[k], color, wave});
            triangles.push_back({current[j], next[k], current[k], color, wave});
        }
        current = std::move(next);
    }
    return triangles;
}

std::shared_ptr<Group> RayTracer::buildTubeSurface(const ObjMesh &mesh, const WireframeStyle &style, bool useBVH)
{
    std::vector<std::shared_ptr<IPrimitive>> parts;
    for (const TubeTriangle &t : tubeSurface(mesh, style))
        parts.push_back(std::make_shared<Triangle>(t.a, t.b, t.c, t.color));
    return std::make_shared<Group>(std::move(parts), useBVH);
}

std::shared_ptr<Group> RayTracer::buildWireframe(const ObjMesh &mesh, const WireframeStyle &style, bool useBVH)
{
    WireCage cage = wireframeCage(mesh, style);
    std::vector<std::shared_ptr<IPrimitive>> parts;
    parts.reserve(cage.wires.size() + cage.joints.size());
    for (const WireCage::Wire &w : cage.wires) {
        Math::Vector3D d = w.b - w.a;
        double length = d.length();
        if (length > 1e-12)
            parts.push_back(std::make_shared<LimitedCylinder>(w.a, style.radius, length, d, w.color));
    }
    for (const WireCage::Joint &j : cage.joints)
        parts.push_back(std::make_shared<Sphere>(j.position, style.radius, j.color));
    return std::make_shared<Group>(std::move(parts), useBVH);
}
