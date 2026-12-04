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

    double waveAt(const WireframeStyle &style, double u)
    {
        return waveValue(style, u);
    }

    Math::Vector4D colorOf(const WireframeStyle &style, double wave)
    {
        return waveColor(style, wave);
    }

    // A tube: its rings moved by the flow. Ring i is taken `shift` rings further along the tube,
    // between two rings of the mesh, and keeps its own colour: the waves travel with the rings
    // (taking the colour of the new place would keep them still). Past the last ring the tube starts
    // again at the first one (reversed across for a twisted tube, the Möbius strip).
    class SlidTube {
        public:
            SlidTube(const TubeMesh &mesh, const WireframeStyle &style)
                : mesh(mesh), sides(mesh.sides), rings(mesh.rings()), style(style),
                  shift(style.flow / 360.0 * static_cast<double>(mesh.rings()))
            {
                if (sides < 2 || rings < 3 || mesh.vertices.size() != rings * sides)
                    throw std::runtime_error("invalid tube mesh");
            }
            const TubeMesh &mesh;
            const std::size_t sides;
            const std::size_t rings;
            const WireframeStyle &style;
            const double shift; // in rings

            // Vertex j of ring i, any i (laps around the tube included)
            const Math::Point3D &vertex(long i, std::size_t j) const
            {
                const long n = static_cast<long>(rings);
                long lap = i >= 0 ? i / n : -((-i + n - 1) / n);
                std::size_t r = static_cast<std::size_t>(i - lap * n);
                if (mesh.twisted && lap % 2 != 0)
                    j = sides - 1 - j;
                return mesh.vertices[r * sides + j];
            }
            std::vector<Math::Point3D> ring(std::size_t i) const
            {
                double pos = static_cast<double>(i) + shift;
                double base = std::floor(pos);
                double k = pos - base;
                long r0 = static_cast<long>(base);
                std::vector<Math::Point3D> points(sides);
                for (std::size_t j = 0; j < sides; ++j) {
                    const Math::Point3D &a = vertex(r0, j);
                    const Math::Point3D &b = vertex(r0 + 1, j);
                    points[j] = a + (b - a) * k;
                }
                return points;
            }
            // Edges around a ring: j to j + 1, and the last one to the first when the section is closed
            std::size_t aroundCount() const { return mesh.closedAround ? sides : sides - 1; }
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
            for (std::size_t j = 0; j < tube.aroundCount(); ++j)
                cage.wires.push_back({current[j], current[(j + 1) % tube.sides], ringColor, ringWave}); // around
            for (std::size_t j = 0; j < tube.sides; ++j) {
                cage.wires.push_back({current[j], next[j], railColor, railWave}); // along
                cage.joints.push_back({current[j], ringColor, ringWave});
            }
            current = std::move(next);
        }
    }

    TubeMesh requireObjTube(const ObjMesh &mesh, const char *what)
    {
        TubeMesh tube;
        if (!objTube(mesh, tube))
            throw std::runtime_error(std::string(what) + " need a closed tube mesh stored ring by ring "
                "(quads joining each ring to the next one, the last ring to the first)");
        return tube;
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

double RayTracer::waveValue(const WireframeStyle &style, double u)
{
    if (style.waves <= 0)
        return 0.0;
    return std::pow(0.5 + 0.5 * std::cos(2.0 * PI * style.waves * u), style.waveSharpness);
}

Math::Vector4D RayTracer::waveColor(const WireframeStyle &style, double wave)
{
    const Math::Vector4D &c = style.color;
    const Math::Vector3D &w = style.waveColor;
    return Math::Vector4D(c.x + (w.x - c.x) * wave, c.y + (w.y - c.y) * wave, c.z + (w.z - c.z) * wave, c.w);
}

bool RayTracer::objTube(const ObjMesh &mesh, TubeMesh &tube)
{
    std::size_t sides = tubeRingSize(mesh);
    if (sides == 0)
        return false;
    tube = TubeMesh();
    tube.vertices = mesh.vertices;
    tube.sides = sides;
    return true;
}

bool RayTracer::primitiveHasTube(const std::string &type)
{
    return type == "torus" || type == "mobius";
}

bool RayTracer::primitiveTube(const std::string &type, const std::vector<double> &v, bool forWires, TubeMesh &tube)
{
    if (!primitiveHasTube(type) || v.size() < 5)
        return false;
    // Same surfaces as Torus and MobiusStrip: centred on (x, y, z), in the XY plane.
    // Ring counts divisible by many steps ("material: wireframe RADIUS STEP"); the surface needs
    // more rings than the cage to look smooth with flat triangles.
    const Math::Point3D c(v[0], v[1], v[2]);
    const double R = v[3], r = v[4];
    const bool torus = type == "torus";
    const std::size_t rings = forWires ? 72 : 360;
    tube = TubeMesh();
    tube.sides = torus ? (forWires ? 16 : 96) : (forWires ? 5 : 2); // the strip is straight across
    tube.closedAround = torus;
    tube.twisted = !torus;
    tube.vertices.reserve(rings * tube.sides);
    for (std::size_t i = 0; i < rings; ++i) {
        double t = 2.0 * PI * static_cast<double>(i) / static_cast<double>(rings);
        for (std::size_t j = 0; j < tube.sides; ++j) {
            if (torus) {
                double a = 2.0 * PI * static_cast<double>(j) / static_cast<double>(tube.sides);
                double d = R + r * std::cos(a);
                tube.vertices.emplace_back(c.x + d * std::cos(t), c.y + d * std::sin(t), c.z + r * std::sin(a));
            } else {
                // Across the strip, from -half width to +half width; after one lap, s becomes -s (twist)
                double s = -r + 2.0 * r * static_cast<double>(j) / static_cast<double>(tube.sides - 1);
                double d = R + s * std::cos(t / 2.0);
                tube.vertices.emplace_back(c.x + d * std::cos(t), c.y + d * std::sin(t), c.z + s * std::sin(t / 2.0));
            }
        }
    }
    return true;
}

WireCage RayTracer::wireframeCage(const ObjMesh &mesh, const WireframeStyle &style)
{
    TubeMesh tube;
    if (objTube(mesh, tube))
        return wireframeCage(tube, style);
    if (style.waves > 0 || style.flowing || style.ringStep > 1)
        requireObjTube(mesh, "waves, flow and ring step"); // throws
    WireCage cage;
    edgeCage(mesh, style, cage);
    return cage;
}

WireCage RayTracer::wireframeCage(const TubeMesh &tube, const WireframeStyle &style)
{
    WireCage cage;
    tubeCage(SlidTube(tube, style), cage);
    return cage;
}

std::vector<TubeTriangle> RayTracer::tubeSurface(const ObjMesh &mesh, const WireframeStyle &style)
{
    return tubeSurface(requireObjTube(mesh, "'material: wave' and 'animate: flow'"), style);
}

std::vector<TubeTriangle> RayTracer::tubeSurface(const TubeMesh &mesh, const WireframeStyle &style)
{
    SlidTube tube(mesh, style);
    std::vector<TubeTriangle> triangles;
    triangles.reserve(tube.rings * tube.sides * 2);
    std::vector<Math::Point3D> current = tube.ring(0);
    auto add = [&](const Math::Point3D &a, const Math::Point3D &b, const Math::Point3D &c, const Math::Vector4D &color,
                   double wave) {
        Math::Vector3D e1 = b - a, e2 = c - a;
        Math::Vector3D n(e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x);
        if (n.length() > 1e-14) // degenerate triangles are skipped, as in loadOBJ
            triangles.push_back({a, b, c, color, wave});
    };
    for (std::size_t i = 0; i < tube.rings; ++i) {
        std::vector<Math::Point3D> next = tube.ring(i + 1);
        double wave = tube.wave(static_cast<double>(i) + 0.5);
        Math::Vector4D color = colorOf(style, wave);
        for (std::size_t j = 0; j < tube.aroundCount(); ++j) {
            std::size_t k = (j + 1) % tube.sides;
            add(current[j], next[j], next[k], color, wave);
            add(current[j], next[k], current[k], color, wave);
        }
        current = std::move(next);
    }
    return triangles;
}

std::shared_ptr<Group> RayTracer::buildTubeSurface(const std::vector<TubeTriangle> &triangles, bool useBVH)
{
    std::vector<std::shared_ptr<IPrimitive>> parts;
    parts.reserve(triangles.size());
    for (const TubeTriangle &t : triangles)
        parts.push_back(std::make_shared<Triangle>(t.a, t.b, t.c, t.color));
    return std::make_shared<Group>(std::move(parts), useBVH);
}

std::shared_ptr<Group> RayTracer::buildWireframe(const WireCage &cage, double radius, bool useBVH)
{
    std::vector<std::shared_ptr<IPrimitive>> parts;
    parts.reserve(cage.wires.size() + cage.joints.size());
    for (const WireCage::Wire &w : cage.wires) {
        Math::Vector3D d = w.b - w.a;
        double length = d.length();
        if (length > 1e-12)
            parts.push_back(std::make_shared<LimitedCylinder>(w.a, radius, length, d, w.color));
    }
    for (const WireCage::Joint &j : cage.joints)
        parts.push_back(std::make_shared<Sphere>(j.position, radius, j.color));
    return std::make_shared<Group>(std::move(parts), useBVH);
}
