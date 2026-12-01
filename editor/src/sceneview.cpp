#include "editor/sceneview.hpp"
#include "materials/image.hpp"
#include "primitives/transform.hpp"
#include "utility/factory.hpp"
#include "utility/objloader.hpp"
#include <cmath>
#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <sstream>

using namespace Editor;
using Math::Point3D;
using Math::Vector3D;

namespace {
    const double PI = 3.14159265358979323846;

    Vector3D cross(const Vector3D &a, const Vector3D &b)
    {
        return Vector3D(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
    }

    Vector3D normalized(const Vector3D &v)
    {
        double l = v.length();
        return l > 1e-12 ? v / l : Vector3D(0, 1, 0);
    }

    // Two unit vectors perpendicular to `axis` (and to each other).
    void basis(const Vector3D &axis, Vector3D &u, Vector3D &v)
    {
        Vector3D ref = std::abs(axis.y) < 0.9 ? Vector3D(0, 1, 0) : Vector3D(1, 0, 0);
        u = normalized(cross(axis, ref));
        v = cross(axis, u);
    }

    // Collects triangles in world space for one item.
    class MeshWriter {
        public:
            MeshWriter(DrawItem &item, const Math::Matrix4 &toWorld)
                : item(item), toWorld(toWorld), normalMatrix(toWorld.inverseAffine().transposed())
            {
            }

            void triangle(const Point3D &a, const Vector3D &na, const Point3D &b, const Vector3D &nb,
                const Point3D &c, const Vector3D &nc)
            {
                vertex(a, na);
                vertex(b, nb);
                vertex(c, nc);
            }

            void flatTriangle(const Point3D &a, const Point3D &b, const Point3D &c)
            {
                Vector3D n = normalized(cross(b - a, c - a));
                triangle(a, n, b, n, c, n);
            }

            // Parametric surface p(u, v) sampled on a grid (u in [0,1], v in [0,1]).
            void surface(int nu, int nv, const std::function<void(double, double, Point3D &, Vector3D &)> &f)
            {
                std::vector<Point3D> p(static_cast<std::size_t>((nu + 1) * (nv + 1)));
                std::vector<Vector3D> n(p.size());
                for (int j = 0; j <= nv; ++j)
                    for (int i = 0; i <= nu; ++i)
                        f(static_cast<double>(i) / nu, static_cast<double>(j) / nv, p[j * (nu + 1) + i], n[j * (nu + 1) + i]);
                for (int j = 0; j < nv; ++j) {
                    for (int i = 0; i < nu; ++i) {
                        int a = j * (nu + 1) + i, b = a + 1, c = a + nu + 1, d = c + 1;
                        triangle(p[a], n[a], p[b], n[b], p[d], n[d]);
                        triangle(p[a], n[a], p[d], n[d], p[c], n[c]);
                    }
                }
            }

            void disk(const Point3D &center, const Vector3D &normal, double radius, int segments = 48)
            {
                Vector3D u, v;
                basis(normal, u, v);
                for (int i = 0; i < segments; ++i) {
                    double a0 = 2 * PI * i / segments, a1 = 2 * PI * (i + 1) / segments;
                    Point3D p0 = center + (u * std::cos(a0) + v * std::sin(a0)) * radius;
                    Point3D p1 = center + (u * std::cos(a1) + v * std::sin(a1)) * radius;
                    triangle(center, normal, p0, normal, p1, normal);
                }
            }

            void boxLines(const RayTracer::AABB &local)
            {
                Point3D c[8];
                for (int i = 0; i < 8; ++i)
                    c[i] = Point3D((i & 1) ? local.max.x : local.min.x, (i & 2) ? local.max.y : local.min.y,
                        (i & 4) ? local.max.z : local.min.z);
                static const int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7},
                    {0, 4}, {1, 5}, {2, 6}, {3, 7}};
                for (const auto &e : edges)
                    for (int k = 0; k < 2; ++k) {
                        Point3D w = toWorld.transformPoint(c[e[k]]);
                        item.lines.insert(item.lines.end(), {float(w.x), float(w.y), float(w.z)});
                        item.bounds.expand(w);
                    }
            }

        private:
            DrawItem &item;
            Math::Matrix4 toWorld;
            Math::Matrix4 normalMatrix;

            void vertex(const Point3D &p, const Vector3D &n)
            {
                Point3D w = toWorld.transformPoint(p);
                Vector3D wn = normalized(normalMatrix.transformVector(n));
                item.triangles.insert(item.triangles.end(),
                    {float(w.x), float(w.y), float(w.z), float(wn.x), float(wn.y), float(wn.z)});
                item.bounds.expand(w);
            }
    };

    // Tube between heights h0 and h1 along `axis` (cylinder side).
    void tube(MeshWriter &m, const Point3D &c, const Vector3D &axis, double r, double h0, double h1)
    {
        Vector3D u, v;
        basis(axis, u, v);
        m.surface(48, 1, [&](double s, double t, Point3D &p, Vector3D &n) {
            double a = 2 * PI * s;
            n = u * std::cos(a) + v * std::sin(a);
            p = c + axis * (h0 + (h1 - h0) * t) + n * r;
        });
    }

    // Cone nappe between distances s0 and s1 from the apex (same normal formula as the raytracer).
    void coneNappe(MeshWriter &m, const Point3D &apex, const Vector3D &axis, double height, double baseRadius,
        double s0, double s1)
    {
        Vector3D u, v;
        basis(axis, u, v);
        double slope = baseRadius / height;
        double cosSq = height * height / (height * height + baseRadius * baseRadius);
        m.surface(48, 8, [&](double a01, double t, Point3D &p, Vector3D &n) {
            double a = 2 * PI * a01;
            double s = s0 + (s1 - s0) * t;
            Vector3D radial = u * std::cos(a) + v * std::sin(a);
            Vector3D d = axis * s + radial * (std::abs(s) * slope);
            p = apex + d;
            Vector3D normal = d * cosSq - axis * d.dot(axis);
            n = normal.length() < 1e-9 ? radial : normalized(normal);
        });
    }

    struct MaterialView {
        bool hasOwn = false;
        bool hasColor = false;
        float color[3] = {0, 0, 0};
        float specular = 0.0f;
        float shininess = 32.0f;
    };

    class Builder {
        public:
            explicit Builder(SceneView &view) : view(view) {}

            void nodes(const std::vector<Node> &list, const Math::Matrix4 &parent, const MaterialView &inherited,
                bool inInclude)
            {
                for (const Node &n : list)
                    node(n, parent, inherited, inInclude);
            }

        private:
            SceneView &view;
            std::map<std::string, std::array<float, 3>> imageColors;

            static bool numbers(const Line &line, std::vector<double> &v, std::size_t first = 0)
            {
                return lineNumbers(line, v, first);
            }

            std::string resolve(const Node &n, const std::string &path) const
            {
                std::filesystem::path p(path);
                if (p.is_absolute())
                    return path;
                return (std::filesystem::path(n.sourceFile).parent_path() / p).lexically_normal().string();
            }

            bool averageImageColor(const std::string &path, float out[3])
            {
                auto it = imageColors.find(path);
                if (it == imageColors.end()) {
                    std::array<float, 3> c = {0.7f, 0.7f, 0.7f};
                    try {
                        auto img = RayTracer::Image::loadPPM(path);
                        Vector3D sum(0, 0, 0);
                        for (int j = 0; j < 16; ++j)
                            for (int i = 0; i < 16; ++i)
                                sum += img->sample((i + 0.5) / 16.0, (j + 0.5) / 16.0);
                        sum /= 256.0 * 255.0;
                        c = {float(sum.x), float(sum.y), float(sum.z)};
                    } catch (const std::exception &e) {
                        view.warnings.push_back(e.what());
                    }
                    it = imageColors.emplace(path, c).first;
                }
                for (int k = 0; k < 3; ++k)
                    out[k] = it->second[k];
                return true;
            }

            MaterialView material(const Node &n, const MaterialView &inherited)
            {
                MaterialView m;
                for (const Line &l : n.prefix) {
                    if (l.command != "material" || l.args.empty())
                        continue;
                    m.hasOwn = true;
                    std::vector<double> v;
                    const std::string &type = l.args[0];
                    if (type == "phong" && numbers(l, v, 1) && v.size() == 2) {
                        m.specular = float(v[0]);
                        m.shininess = float(v[1]);
                    } else if ((type == "chessboard" || type == "perlin") && numbers(l, v, 1) && v.size() == 7) {
                        double k = type == "perlin" ? 0.5 : 1.0; // perlin: mix of both colours
                        for (int c = 0; c < 3; ++c)
                            m.color[c] = float((v[c] * k + v[c + 3] * (1.0 - k)) / 255.0);
                        m.hasColor = true;
                    } else if (type == "texture" && l.args.size() >= 2) {
                        m.hasColor = averageImageColor(resolve(n, l.args[1]), m.color);
                    }
                }
                // The raytracer keeps the innermost material only (a group material is a default).
                return m.hasOwn ? m : inherited;
            }

            Math::Matrix4 transform(const Node &n, const Math::Matrix4 &parent, const Point3D &pivot)
            {
                RayTracer::Transform t;
                for (const Line &l : n.prefix) {
                    if (l.command != "transform")
                        continue;
                    std::string error;
                    if (!t.applyLine(l.args, error))
                        view.warnings.push_back(error);
                }
                if (!t.hasTransform() || !t.isInvertible())
                    return parent;
                t.setPivot(pivot);
                return parent * t.matrix();
            }

            void finishItem(DrawItem &item, const std::vector<double> &v, std::size_t colorIndex,
                const MaterialView &mat)
            {
                if (colorIndex + 2 < v.size())
                    for (int c = 0; c < 3; ++c)
                        item.color[c] = float(v[colorIndex + c] / 255.0);
                if (colorIndex + 3 < v.size())
                    item.color[3] = float(v[colorIndex + 3]);
                if (mat.hasColor)
                    for (int c = 0; c < 3; ++c)
                        item.color[c] = mat.color[c];
                item.specular = mat.specular;
                item.shininess = mat.shininess;
                view.triangleCount += item.triangles.size() / 18;
            }

            static std::size_t colorIndexFromUsage(const std::string &usage)
            {
                std::istringstream in(usage);
                std::size_t i = 0;
                for (std::string tok; in >> tok; ++i)
                    if (tok == "r")
                        return i;
                return 0;
            }

            void node(const Node &n, const Math::Matrix4 &parent, const MaterialView &inherited, bool inInclude)
            {
                std::vector<double> v;
                switch (n.kind) {
                    case NodeKind::Setting:
                        if (!inInclude)
                            setting(n);
                        return;
                    case NodeKind::Light:
                        light(n);
                        return;
                    case NodeKind::Group: {
                        numbers(n.head, v);
                        Point3D pivot = v.size() == 3 ? Point3D(v[0], v[1], v[2]) : Point3D(0, 0, 0);
                        nodes(n.children, transform(n, parent, pivot), material(n, inherited), inInclude);
                        return;
                    }
                    case NodeKind::Include:
                        nodes(n.children, transform(n, parent, Point3D(0, 0, 0)), material(n, inherited), true);
                        return;
                    case NodeKind::Obj:
                        obj(n, parent, inherited);
                        return;
                    case NodeKind::Primitive:
                        primitive(n, parent, inherited);
                        return;
                    case NodeKind::Orphan:
                        return;
                }
            }

            void setting(const Node &n)
            {
                std::vector<double> v;
                if (!numbers(n.head, v))
                    return;
                if (n.type() == "background" && v.size() == 3) {
                    for (int c = 0; c < 3; ++c)
                        view.background[c] = float(v[c] / 255.0);
                } else if (n.type() == "camera" && (v.size() == 6 || v.size() == 9) && !view.camera.valid) {
                    ViewCamera &cam = view.camera;
                    Vector3D rot = v.size() == 9 ? Vector3D(v[6], v[7], v[8]) : Vector3D(0, 0, 0);
                    auto r = [&](const Vector3D &a) { return a.rotateX(rot.x).rotateY(rot.y).rotateZ(rot.z); };
                    Vector3D f = r(Vector3D(0, 0, 1)), ri = r(Vector3D(1, 0, 0)), up = r(Vector3D(0, 1, 0));
                    double pos[3] = {v[0], v[1], v[2]};
                    for (int k = 0; k < 3; ++k)
                        cam.position[k] = pos[k];
                    cam.forward[0] = f.x; cam.forward[1] = f.y; cam.forward[2] = f.z;
                    cam.right[0] = ri.x; cam.right[1] = ri.y; cam.right[2] = ri.z;
                    cam.up[0] = up.x; cam.up[1] = up.y; cam.up[2] = up.z;
                    cam.fov = v[3];
                    cam.width = int(v[4]);
                    cam.height = int(v[5]);
                    cam.valid = true;
                }
            }

            void light(const Node &n)
            {
                std::vector<double> v;
                if (!numbers(n.head, v))
                    return;
                ViewLight l;
                const std::string &t = n.type();
                if ((t == "ambient" && v.size() == 4) || (t == "ambientocclusion" && v.size() == 6)) {
                    l.type = ViewLight::Ambient;
                    double k = t == "ambient" ? 1.0 : 0.7; // AO: ambient light minus the occluded part
                    for (int c = 0; c < 3; ++c)
                        l.color[c] = float(v[0] * v[1 + c] / 255.0 * k);
                } else if ((t == "directional" || t == "point") && v.size() == 7) {
                    l.type = t == "directional" ? ViewLight::Directional : ViewLight::Point;
                    for (int c = 0; c < 3; ++c) {
                        l.vector[c] = float(v[c]);
                        l.color[c] = float(v[3] * v[4 + c] / 255.0);
                    }
                } else {
                    return;
                }
                view.lights.push_back(l);
            }

            void obj(const Node &n, const Math::Matrix4 &parent, const MaterialView &inherited)
            {
                std::vector<double> v;
                if (n.head.args.size() < 2 || !numbers(n.head, v, 1) || v.size() < 7)
                    return;
                Point3D position(v[0], v[1], v[2]);
                DrawItem item;
                item.node = &n;
                MeshWriter m(item, transform(n, parent, position));
                try {
                    for (const auto &tri : RayTracer::loadOBJTriangles(resolve(n, n.head.args[0]), position, v[3]))
                        m.flatTriangle(tri[0], tri[1], tri[2]);
                } catch (const std::exception &e) {
                    view.warnings.push_back(e.what());
                    return;
                }
                finishItem(item, v, 4, material(n, inherited));
                addItem(std::move(item), true);
            }

            void primitive(const Node &n, const Math::Matrix4 &parent, const MaterialView &inherited)
            {
                std::vector<double> v;
                const auto *entry = RayTracer::defaultPrimitiveFactory().find(n.type());
                if (!entry || !numbers(n.head, v) || v.size() < entry->minArgs || v.size() > entry->maxArgs)
                    return;
                auto created = entry->create(v);
                if (!created.object)
                    return;
                DrawItem item;
                item.node = &n;
                MeshWriter m(item, transform(n, parent, created.pivot));
                bool bounded = true;
                const std::string &t = n.type();
                if (t == "sphere") {
                    Point3D c(v[0], v[1], v[2]);
                    double r = v[3];
                    m.surface(48, 24, [&](double s, double u, Point3D &p, Vector3D &nn) {
                        double a = 2 * PI * s, b = PI * u;
                        nn = Vector3D(std::sin(b) * std::cos(a), std::cos(b), std::sin(b) * std::sin(a));
                        p = c + nn * r;
                    });
                } else if (t == "plane") {
                    Point3D p(v[0], v[1], v[2]);
                    Vector3D normal = normalized(Vector3D(v[3], v[4], v[5])), a, b;
                    basis(normal, a, b);
                    double s = 900.0; // "infinite" plane: large enough to reach the horizon
                    Point3D q0 = p + (a + b) * -s, q1 = p + (a - b) * s, q2 = p + (a + b) * s, q3 = p + (b - a) * s;
                    m.triangle(q0, normal, q1, normal, q2, normal);
                    m.triangle(q0, normal, q2, normal, q3, normal);
                    bounded = false;
                } else if (t == "cylinder" || t == "limited_cylinder") {
                    Point3D c(v[0], v[1], v[2]);
                    Vector3D axis = normalized(Vector3D(v[5], v[6], v[7]));
                    if (t == "cylinder") {
                        tube(m, c, axis, v[3], -50.0, 50.0);
                        bounded = false;
                    } else {
                        tube(m, c, axis, v[3], 0.0, v[4]);
                        m.disk(c, axis * -1.0, v[3]);
                        m.disk(c + axis * v[4], axis, v[3]);
                    }
                } else if (t == "cone" || t == "limited_cone") {
                    Point3D apex(v[0], v[1], v[2]);
                    Vector3D axis = normalized(Vector3D(v[5], v[6], v[7]));
                    if (t == "cone") {
                        double len = 40.0 * v[3];
                        coneNappe(m, apex, axis, v[3], v[4], -len, 0.0);
                        coneNappe(m, apex, axis, v[3], v[4], 0.0, len);
                        bounded = false;
                    } else {
                        coneNappe(m, apex, axis, v[3], v[4], 0.0, v[3]);
                        m.disk(apex + axis * v[3], axis, v[4]);
                    }
                } else if (t == "disk") {
                    m.disk(Point3D(v[0], v[1], v[2]), normalized(Vector3D(v[4], v[5], v[6])), v[3]);
                } else if (t == "triangle") {
                    m.flatTriangle(Point3D(v[0], v[1], v[2]), Point3D(v[3], v[4], v[5]), Point3D(v[6], v[7], v[8]));
                } else if (t == "torus") {
                    Point3D c(v[0], v[1], v[2]);
                    double R = v[3], r = v[4];
                    m.surface(64, 24, [&](double s, double u, Point3D &p, Vector3D &nn) {
                        double a = 2 * PI * s, b = 2 * PI * u;
                        nn = Vector3D(std::cos(b) * std::cos(a), std::cos(b) * std::sin(a), std::sin(b));
                        p = c + Vector3D((R + r * std::cos(b)) * std::cos(a), (R + r * std::cos(b)) * std::sin(a),
                            r * std::sin(b));
                    });
                } else if (t == "mobius") {
                    Point3D c(v[0], v[1], v[2]);
                    double R = v[3], w = v[4];
                    auto at = [&](double tt, double ss) {
                        return Vector3D((R + ss * std::cos(tt / 2)) * std::cos(tt),
                            (R + ss * std::cos(tt / 2)) * std::sin(tt), ss * std::sin(tt / 2));
                    };
                    m.surface(160, 6, [&](double s, double u, Point3D &p, Vector3D &nn) {
                        double tt = 2 * PI * s, ss = -w + 2 * w * u, e = 1e-4;
                        Vector3D q = at(tt, ss);
                        nn = normalized(cross(at(tt + e, ss) - q, at(tt, ss + e) - q));
                        p = c + q;
                    });
                } else {
                    // Tanglecube, Mandelbulb...: shown as their bounding box for now.
                    RayTracer::AABB local;
                    if (created.object->boundingBox(local))
                        m.boxLines(local);
                    item.proxy = true;
                }
                finishItem(item, v, colorIndexFromUsage(entry->usage), material(n, inherited));
                addItem(std::move(item), bounded);
            }

            void addItem(DrawItem item, bool bounded)
            {
                if (bounded)
                    view.bounds.expand(item.bounds);
                view.items.push_back(std::move(item));
            }
    };
}

SceneView Editor::buildSceneView(const Document &doc)
{
    SceneView view;
    Builder builder(view);
    builder.nodes(doc.roots, Math::Matrix4::identity(), MaterialView(), false);
    return view;
}
