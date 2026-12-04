#include "editor/sceneview.hpp"
#include "materials/image.hpp"
#include "materials/planet.hpp"
#include "primitives/animation.hpp"
#include "primitives/mandelbulb.hpp"
#include "primitives/asteroids.hpp"
#include "primitives/wireframe.hpp"
#include "utility/factory.hpp"
#include "utility/objloader.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <set>
#include <sstream>
#include <thread>

using namespace Editor;
using Math::Matrix4;
using Math::Point3D;
using Math::Vector3D;

namespace {
    const double PI = M_PI;
    // Colour bands of a wireframe with waves in the viewport (one draw item each)
    const int WAVE_BANDS = 16;

    Vector3D cross(const Vector3D &a, const Vector3D &b)
    {
        return Vector3D(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
    }

    Vector3D normalized(const Vector3D &v)
    {
        double l = v.length();
        return l > 1e-12 ? v / l : Vector3D(0, 1, 0);
    }

    void basis(const Vector3D &axis, Vector3D &u, Vector3D &v)
    {
        Vector3D ref = std::abs(axis.y) < 0.9 ? Vector3D(0, 1, 0) : Vector3D(1, 0, 0);
        u = normalized(cross(axis, ref));
        v = cross(axis, u);
    }

    Matrix4 transposed3(const Matrix4 &m)
    {
        Matrix4 r;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                r.m[i][j] = m.m[j][i];
        return r;
    }

    // Material owner: the node whose "material:" lines apply (itself, or an enclosing group).
    struct MaterialView {
        bool hasOwn = false;
        bool hasColor = false;
        float color[3] = {0, 0, 0};
        float specular = 0.0f;
        float shininess = 32.0f;
        float reflection = 0.0f;
        bool emissive = false;
        DrawItem::Texture texture = DrawItem::None;
        float colorB[3] = {0, 0, 0};
        float textureScale = 1.0f;
        std::string imagePath;
        std::string normalMapPath;
        float normalStrength = 1.0f;
        int mapping = 0;
        float uvScale = 1.0f;
        // Material space -> world, and the owner's pivot in material space
        Matrix4 ownerToWorld;
        Point3D ownerPivot;
    };

    // Collects triangles for one item: object space -> world, plus material-space copies.
    class MeshWriter {
        public:
            MeshWriter(DrawItem &item, const Matrix4 &toWorld, const MaterialView &mat, bool ownerIsNode)
                : item(item), toWorld(toWorld), normalMatrix(toWorld.inverseAffine().transposed()),
                  worldToMaterial(mat.ownerToWorld.inverseAffine()), materialNormal(transposed3(mat.ownerToWorld)),
                  direct(ownerIsNode)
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

            void surface(int nu, int nv, const std::function<void(double, double, Point3D &, Vector3D &)> &f)
            {
                std::vector<Point3D> p(static_cast<std::size_t>((nu + 1) * (nv + 1)));
                std::vector<Vector3D> n(p.size());
                for (int j = 0; j <= nv; ++j)
                    for (int i = 0; i <= nu; ++i)
                        f(static_cast<double>(i) / nu, static_cast<double>(j) / nv, p[j * (nu + 1) + i], n[j * (nu + 1) + i]);
                for (int j = 0; j < nv; ++j)
                    for (int i = 0; i < nu; ++i) {
                        int a = j * (nu + 1) + i, b = a + 1, c = a + nu + 1, d = c + 1;
                        triangle(p[a], n[a], p[b], n[b], p[d], n[d]);
                        triangle(p[a], n[a], p[d], n[d], p[c], n[c]);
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

            // Pre-built mesh in unit space (6 floats per vertex: position, normal).
            void mesh(const std::vector<float> &data, const Point3D &offset, double scale)
            {
                for (std::size_t i = 0; i + 5 < data.size(); i += 6)
                    vertex(Point3D(offset.x + data[i] * scale, offset.y + data[i + 1] * scale, offset.z + data[i + 2] * scale),
                        Vector3D(data[i + 3], data[i + 4], data[i + 5]));
            }

        private:
            DrawItem &item;
            Matrix4 toWorld;
            Matrix4 normalMatrix;
            Matrix4 worldToMaterial;
            Matrix4 materialNormal;
            bool direct;

            void vertex(const Point3D &p, const Vector3D &n)
            {
                Point3D w = toWorld.transformPoint(p);
                Vector3D wn = normalized(normalMatrix.transformVector(n));
                Point3D mp = direct ? p : worldToMaterial.transformPoint(w);
                Vector3D mn = direct ? normalized(n) : normalized(materialNormal.transformVector(wn));
                item.triangles.insert(item.triangles.end(), {float(w.x), float(w.y), float(w.z), float(wn.x), float(wn.y),
                    float(wn.z), float(mp.x), float(mp.y), float(mp.z), float(mn.x), float(mn.y), float(mn.z)});
                item.bounds.expand(w);
            }
    };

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

    // Thin tube between two points (wireframe preview): no caps, `sides` faces
    void wireTube(MeshWriter &m, const Point3D &a, const Point3D &b, double r, int sides)
    {
        Vector3D axis = b - a;
        if (axis.length() < 1e-12)
            return;
        Vector3D u, v;
        basis(normalized(axis), u, v);
        for (int k = 0; k < sides; ++k) {
            double a0 = 2 * PI * k / sides, a1 = 2 * PI * (k + 1) / sides;
            Vector3D n0 = u * std::cos(a0) + v * std::sin(a0), n1 = u * std::cos(a1) + v * std::sin(a1);
            Point3D p0 = a + n0 * r, p1 = a + n1 * r, q0 = p0 + axis, q1 = p1 + axis;
            m.triangle(p0, n0, p1, n1, q1, n1);
            m.triangle(p0, n0, q1, n1, q0, n0);
        }
    }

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

    bool hasMorph(const Node &n)
    {
        for (const Line &l : n.prefix)
            if (l.command == "animate" && !l.args.empty() && (l.args[0] == "morph" || l.args[0] == "flow"))
                return true;
        return false;
    }

    // The node with its "animate: morph" lines applied to its numbers at `time`.
    bool morphedNode(const Node &n, double time, Node &out)
    {
        if (time == 0.0 || n.kind != NodeKind::Primitive || !hasMorph(n))
            return false;
        std::vector<RayTracer::Morph> morphs;
        RayTracer::Transform unused;
        for (const Line &l : n.prefix) {
            std::string error;
            if (l.command == "animate" && !l.args.empty() && l.args[0] == "morph")
                RayTracer::Animation::applyLine(l.args, time, unused, morphs, error);
        }
        std::vector<double> v;
        const auto *entry = RayTracer::defaultPrimitiveFactory().find(n.type());
        std::string error;
        if (morphs.empty() || !entry || !lineNumbers(n.head, v)
            || !RayTracer::Animation::applyMorphs(morphs, entry->usage, time, v, error))
            return false;
        out = n;
        for (std::size_t i = 0; i < v.size() && i < out.head.args.size(); ++i)
            out.head.args[i] = formatNumber(v[i]);
        out.head.markEdited();
        return true;
    }

    class Builder {
        public:
            Builder(SceneView &view, MeshCache &cache, double time, bool preview, bool onlyMorphing)
                : view(view), cache(cache), time(time), preview(preview), onlyMorphing(onlyMorphing) {}

            void nodes(const std::vector<Node> &list, const NodePath &parentPath, const Matrix4 &parent,
                const MaterialView &inherited, bool inInclude)
            {
                for (std::size_t i = 0; i < list.size(); ++i) {
                    NodePath path = parentPath;
                    path.push_back(static_cast<int>(i));
                    node(list[i], path, parent, inherited, inInclude);
                }
            }

        private:
            SceneView &view;
            MeshCache &cache;
            double time;
            bool preview;
            bool onlyMorphing;

        public:
            std::set<std::string> used; // cache entries used by this build (the others are dropped)

        private:
            static std::string resolve(const Node &n, const std::string &path)
            {
                std::filesystem::path p(path);
                if (p.is_absolute())
                    return path;
                return (std::filesystem::path(n.sourceFile).parent_path() / p).lexically_normal().string();
            }

            void averageImageColor(const std::string &path, float out[3])
            {
                auto it = cache.imageColors.find(path);
                if (it == cache.imageColors.end()) {
                    std::array<float, 3> c = {0.7f, 0.7f, 0.7f};
                    try {
                        auto img = RayTracer::loadTextureImage(path);
                        Vector3D sum(0, 0, 0);
                        for (int j = 0; j < 16; ++j)
                            for (int i = 0; i < 16; ++i)
                                sum += img->sample((i + 0.5) / 16.0, (j + 0.5) / 16.0);
                        sum /= 256.0 * 255.0;
                        c = {float(sum.x), float(sum.y), float(sum.z)};
                    } catch (const std::exception &e) {
                        view.warnings.push_back(e.what());
                    }
                    it = cache.imageColors.emplace(path, c).first;
                }
                for (int k = 0; k < 3; ++k)
                    out[k] = it->second[k];
            }

            static int mappingIndex(const std::string &word)
            {
                return word == "spherical" ? 1 : (word == "cylindrical" ? 2 : 0);
            }

            // Material of a node: its own lines, otherwise the inherited one (innermost wins,
            // like the raytracer's MaterialPrimitive).
            MaterialView material(const Node &n, const MaterialView &inherited, const Matrix4 &nodeToWorld)
            {
                MaterialView m;
                for (const Line &l : n.prefix) {
                    if (l.command != "material" || l.args.empty())
                        continue;
                    m.hasOwn = true;
                    std::vector<double> v;
                    const std::string &type = l.args[0];
                    if (type == "phong" && lineNumbers(l, v, 1) && v.size() == 2) {
                        m.specular = float(v[0]);
                        m.shininess = float(v[1]);
                    } else if (type == "reflection" && lineNumbers(l, v, 1) && v.size() == 1) {
                        m.reflection = float(v[0]);
                    } else if (type == "emissive") {
                        m.emissive = true;
                    } else if ((type == "chessboard" || type == "perlin") && lineNumbers(l, v, 1) && v.size() == 7) {
                        m.texture = type == "chessboard" ? DrawItem::Chessboard : DrawItem::Perlin;
                        for (int c = 0; c < 3; ++c) {
                            m.color[c] = float(v[c] / 255.0);
                            m.colorB[c] = float(v[c + 3] / 255.0);
                        }
                        m.textureScale = float(v[6]);
                        m.hasColor = true;
                    } else if (type == "texture" && l.args.size() == 4) {
                        m.texture = DrawItem::Image;
                        m.imagePath = resolve(n, l.args[1]);
                        m.mapping = mappingIndex(l.args[2]);
                        if (lineNumbers(l, v, 3) && v.size() == 1)
                            m.uvScale = float(v[0]);
                        averageImageColor(m.imagePath, m.color);
                        m.hasColor = true;
                    } else if (type == "planet" && l.args.size() == 2) {
                        m.texture = DrawItem::Image;
                        m.imagePath = "planet:" + l.args[1]; // see RayTracer::loadTextureImage
                        m.mapping = 1;
                        m.uvScale = 1.0f;
                        averageImageColor(m.imagePath, m.color);
                        m.hasColor = true;
                    } else if (type == "normalmap" && l.args.size() == 5) {
                        m.normalMapPath = resolve(n, l.args[1]);
                        m.mapping = mappingIndex(l.args[2]);
                        if (lineNumbers(l, v, 3) && v.size() == 2) {
                            m.uvScale = float(v[0]);
                            m.normalStrength = float(v[1]);
                        }
                    }
                }
                if (!m.hasOwn)
                    return inherited;
                m.ownerToWorld = nodeToWorld;
                Point3D pivot;
                m.ownerPivot = nodePivot(n, pivot) ? pivot : Point3D(0, 0, 0);
                return m;
            }

            void finishItem(DrawItem &item, const std::vector<double> &v, std::size_t colorIndex, const MaterialView &mat)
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
                item.reflection = mat.reflection;
                item.emissive = mat.emissive;
                item.texture = mat.texture;
                for (int c = 0; c < 3; ++c)
                    item.colorB[c] = mat.colorB[c];
                item.textureScale = mat.textureScale;
                item.imagePath = mat.imagePath;
                item.normalMapPath = mat.normalMapPath;
                item.normalStrength = mat.normalStrength;
                item.mapping = mat.mapping;
                item.uvScale = mat.uvScale;
                item.pivot[0] = float(mat.ownerPivot.x);
                item.pivot[1] = float(mat.ownerPivot.y);
                item.pivot[2] = float(mat.ownerPivot.z);
                Matrix4 nm = mat.ownerToWorld.inverseAffine().transposed();
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j)
                        item.materialToWorldNormal[i * 3 + j] = float(nm.m[i][j]);
                view.triangleCount += item.triangles.size() / (VERTEX_FLOATS * 3);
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

            void node(const Node &original, const NodePath &path, const Matrix4 &parent, const MaterialView &inherited,
                bool inInclude)
            {
                // Triangles in the rest pose; the morphs (which change the shape) at `time`.
                Node morphCopy;
                const Node &n = morphedNode(original, time, morphCopy) ? morphCopy : original;
                Matrix4 toWorld = parent * nodeMatrix(n);
                switch (n.kind) {
                    case NodeKind::Setting:
                        if (!inInclude && !onlyMorphing)
                            setting(n);
                        return;
                    case NodeKind::Light:
                        if (!onlyMorphing)
                            light(n, path);
                        return;
                    case NodeKind::Group:
                        nodes(n.children, path, toWorld, material(n, inherited, toWorld), inInclude);
                        return;
                    case NodeKind::Include:
                        nodes(n.children, path, toWorld, material(n, inherited, toWorld), true);
                        return;
                    case NodeKind::Obj:
                        if (!onlyMorphing || hasMorph(n))
                            obj(n, path, toWorld, inherited);
                        return;
                    case NodeKind::Primitive:
                        if (!onlyMorphing || hasMorph(n))
                            primitive(n, path, toWorld, inherited);
                        return;
                    case NodeKind::Orphan:
                        return;
                }
            }

            void setting(const Node &n)
            {
                std::vector<double> v;
                if (!lineNumbers(n.head, v))
                    return;
                if (n.type() == "background" && v.size() == 3) {
                    for (int c = 0; c < 3; ++c)
                        view.background[c] = float(v[c] / 255.0);
                } else if (n.type() == "camera" && (v.size() == 6 || v.size() == 9) && !view.camera.valid) {
                    ViewCamera &cam = view.camera;
                    Vector3D rot = v.size() == 9 ? Vector3D(v[6], v[7], v[8]) : Vector3D(0, 0, 0);
                    auto r = [&](const Vector3D &a) { return a.rotateX(rot.x).rotateY(rot.y).rotateZ(rot.z); };
                    Vector3D f = r(Vector3D(0, 0, 1)), ri = r(Vector3D(1, 0, 0)), up = r(Vector3D(0, 1, 0));
                    cam.position[0] = v[0];
                    cam.position[1] = v[1];
                    cam.position[2] = v[2];
                    cam.forward[0] = f.x; cam.forward[1] = f.y; cam.forward[2] = f.z;
                    cam.right[0] = ri.x; cam.right[1] = ri.y; cam.right[2] = ri.z;
                    cam.up[0] = up.x; cam.up[1] = up.y; cam.up[2] = up.z;
                    cam.fov = v[3];
                    cam.width = int(v[4]);
                    cam.height = int(v[5]);
                    cam.valid = true;
                }
            }

            void light(const Node &n, const NodePath &path)
            {
                std::vector<double> v;
                if (!lineNumbers(n.head, v))
                    return;
                ViewLight l;
                l.path = path;
                const std::string &t = n.type();
                if ((t == "ambient" && v.size() == 4) || (t == "ambientocclusion" && v.size() == 6)) {
                    l.type = ViewLight::Ambient;
                    double k = t == "ambient" ? 1.0 : 0.7;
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

            void obj(const Node &n, const NodePath &path, const Matrix4 &toWorld, const MaterialView &inherited)
            {
                std::vector<double> v;
                if (n.head.args.size() < 5 || !lineNumbers(n.head, v, 1) || v.size() < 7)
                    return;
                Point3D position(v[0], v[1], v[2]);
                double scale = v[3];
                RayTracer::WireframeStyle style;
                bool wire = wireStyle(n, v, 4, style);
                if (wire || style.waves > 0 || style.flowing) {
                    objTube(n, path, toWorld, inherited, v, style, wire);
                    return;
                }
                // Cached once per file (at the origin, scale 1): moving or scaling the object
                // does not reload it. Placement = position + vertex * scale, as in loadOBJ.
                std::string file = resolve(n, n.head.args[0]);
                used.insert("obj|" + file);
                auto it = cache.objFiles.find(file);
                if (it == cache.objFiles.end()) {
                    try {
                        it = cache.objFiles.emplace(file, RayTracer::loadOBJTriangles(file, Point3D(0, 0, 0), 1.0)).first;
                    } catch (const std::exception &e) {
                        view.warnings.push_back(e.what());
                        return;
                    }
                }
                DrawItem item;
                item.path = path;
                MaterialView mat = material(n, inherited, toWorld);
                MeshWriter m(item, toWorld, mat, mat.hasOwn);
                auto place = [&](const Point3D &p) {
                    return Point3D(position.x + p.x * scale, position.y + p.y * scale, position.z + p.z * scale);
                };
                for (const auto &tri : it->second)
                    m.flatTriangle(place(tri[0]), place(tri[1]), place(tri[2]));
                finishItem(item, v, 4, mat);
                addItem(std::move(item));
            }

            // "material: wireframe" / "wave" and "animate: flow" of an obj, torus or mobius node, read
            // like the raytracer does (flow at `time`), colour at `colorIndex`. False if not a wireframe.
            bool wireStyle(const Node &n, const std::vector<double> &v, std::size_t colorIndex,
                RayTracer::WireframeStyle &style)
            {
                bool wire = false;
                for (const Line &l : n.prefix) {
                    std::vector<double> w;
                    const std::string kind = l.args.empty() ? "" : l.args[0];
                    if (l.command == "material" && kind == "wireframe" && lineNumbers(l, w, 1) && !w.empty() && w[0] > 0.0) {
                        wire = true;
                        style.radius = w[0];
                        style.ringStep = w.size() > 1 ? std::max(1, int(w[1])) : 1;
                    } else if (l.command == "material" && kind == "wave" && lineNumbers(l, w, 1) && w.size() == 5) {
                        style.waveColor = Vector3D(w[0], w[1], w[2]);
                        style.waves = std::max(1, int(w[3]));
                        style.waveSharpness = w[4];
                    } else if (l.command == "animate" && kind == "flow") {
                        std::vector<RayTracer::Morph> morphs;
                        RayTracer::Transform unused;
                        std::string error;
                        if (RayTracer::Animation::applyLine(l.args, time, unused, morphs, error) && !morphs.empty()) {
                            style.flowing = true;
                            style.flow += morphs.back().target;
                        }
                    }
                }
                if (colorIndex + 2 < v.size())
                    style.color = Math::Vector4D(v[colorIndex], v[colorIndex + 1], v[colorIndex + 2],
                        colorIndex + 3 < v.size() ? v[colorIndex + 3] : 1.0);
                return wire;
            }

            // Wireframe or solid tube with waves / flow of an obj (cached at the origin, scale 1, placed
            // like loadOBJ: position + vertex * scale; the wire radius is in the units of the file)
            void objTube(const Node &n, const NodePath &path, const Matrix4 &toWorld, const MaterialView &inherited,
                const std::vector<double> &v, const RayTracer::WireframeStyle &style, bool wire)
            {
                std::string file = resolve(n, n.head.args[0]);
                used.insert("objmesh|" + file);
                auto it = cache.objMeshes.find(file);
                RayTracer::WireCage cage;
                std::vector<RayTracer::TubeTriangle> surface;
                try {
                    if (it == cache.objMeshes.end())
                        it = cache.objMeshes.emplace(file, RayTracer::loadOBJMesh(file, Point3D(0, 0, 0), 1.0)).first;
                    if (wire)
                        cage = RayTracer::wireframeCage(it->second, style);
                    else
                        surface = RayTracer::tubeSurface(it->second, style);
                } catch (const std::exception &e) {
                    view.warnings.push_back(e.what());
                    return;
                }
                Point3D position(v[0], v[1], v[2]);
                double scale = v[3];
                bandedTube(n, path, toWorld, inherited, v, 4, style, cage, surface, [&](const Point3D &p) {
                    return Point3D(position.x + p.x * scale, position.y + p.y * scale, position.z + p.z * scale);
                }, style.radius * scale);
            }

            // Torus / mobius with "material: wireframe" or "material: wave": its tube, from the engine
            bool primitiveTube(const Node &n, const NodePath &path, const Matrix4 &toWorld, const MaterialView &inherited,
                const std::vector<double> &v, std::size_t colorIndex)
            {
                RayTracer::WireframeStyle style;
                bool wire = wireStyle(n, v, colorIndex, style);
                // "material: asteroids COUNT SIZE [SEED]": the torus as a belt of rocks
                RayTracer::AsteroidBelt belt;
                for (const Line &l : n.prefix) {
                    std::vector<double> a;
                    if (l.command == "material" && !l.args.empty() && l.args[0] == "asteroids" && lineNumbers(l, a, 1)
                        && (a.size() == 2 || a.size() == 3) && a[0] >= 1 && a[1] > 0)
                        belt = {int(std::min(a[0], 5000.0)), a[1], a.size() == 3 ? unsigned(a[2]) : 1u};
                }
                if (n.type() == "torus" && belt.count > 0 && !wire) {
                    bandedTube(n, path, toWorld, inherited, v, colorIndex, style, {}, RayTracer::asteroidBelt(v, belt, style),
                        [](const Point3D &p) { return p; }, 0.0);
                    return true;
                }
                RayTracer::TubeMesh tube;
                if ((!wire && style.waves == 0) || !RayTracer::primitiveTube(n.type(), v, wire, tube))
                    return false;
                RayTracer::WireCage cage;
                std::vector<RayTracer::TubeTriangle> surface;
                try {
                    if (wire)
                        cage = RayTracer::wireframeCage(tube, style);
                    else
                        surface = RayTracer::tubeSurface(tube, style);
                } catch (const std::exception &e) {
                    view.warnings.push_back(e.what());
                    return true;
                }
                bandedTube(n, path, toWorld, inherited, v, colorIndex, style, cage, surface,
                    [](const Point3D &p) { return p; }, style.radius);
                return true;
            }

            // Wires as thin tubes, or faces. One item per colour band (the waves), always the same
            // number of items so that the bands re-meshed during the playback replace the right ones.
            void bandedTube(const Node &n, const NodePath &path, const Matrix4 &toWorld, const MaterialView &inherited,
                const std::vector<double> &v, std::size_t colorIndex, const RayTracer::WireframeStyle &style,
                const RayTracer::WireCage &cage, const std::vector<RayTracer::TubeTriangle> &surface,
                const std::function<Point3D(const Point3D &)> &place, double radius)
            {
                const int bands = style.waves > 0 ? WAVE_BANDS : 1;
                const int sides = preview ? 4 : 6;
                MaterialView mat = material(n, inherited, toWorld);
                std::vector<DrawItem> items(static_cast<std::size_t>(bands));
                std::vector<MeshWriter> writers;
                writers.reserve(items.size());
                for (DrawItem &item : items) {
                    item.path = path;
                    writers.emplace_back(item, toWorld, mat, mat.hasOwn);
                }
                auto bandOf = [&](double wave) { return static_cast<std::size_t>(std::min(bands - 1, int(wave * bands))); };
                for (const RayTracer::WireCage::Wire &w : cage.wires)
                    wireTube(writers[bandOf(w.wave)], place(w.a), place(w.b), radius, sides);
                for (const RayTracer::TubeTriangle &t : surface)
                    writers[bandOf(t.wave)].flatTriangle(place(t.a), place(t.b), place(t.c));
                for (int b = 0; b < bands; ++b) {
                    DrawItem &item = items[static_cast<std::size_t>(b)];
                    item.part = b;
                    finishItem(item, v, colorIndex, mat);
                    // Colour at the middle of the band, between the object colour and the crest
                    double wave = bands > 1 ? (b + 0.5) / bands : 0.0;
                    const Math::Vector4D &c = style.color;
                    item.color[0] = float((c.x + (style.waveColor.x - c.x) * wave) / 255.0);
                    item.color[1] = float((c.y + (style.waveColor.y - c.y) * wave) / 255.0);
                    item.color[2] = float((c.z + (style.waveColor.z - c.z) * wave) / 255.0);
                    item.morphing = hasMorph(n);
                    addItem(std::move(item));
                }
            }

            const std::vector<float> &implicitMesh(const Node &n, const std::shared_ptr<RayTracer::IPrimitive> &object)
            {
                // Built in unit space and placed afterwards: only the shape parameters matter.
                std::string key = n.type() == "mandelbulb" && n.head.args.size() > 5
                    ? "mandelbulb|" + n.head.args[4] + "|" + n.head.args[5] : n.type();
                bool coarse = preview && hasMorph(n);
                if (coarse)
                    key += "|preview";
                used.insert("implicit|" + key);
                auto it = cache.implicitMeshes.find(key);
                if (it != cache.implicitMeshes.end())
                    return it->second;
                std::vector<float> data;
                if (n.type() == "tanglecube") {
                    data = surfaceNets([](const Vector3D &q) {
                        double x2 = q.x * q.x, y2 = q.y * q.y, z2 = q.z * q.z;
                        return x2 * x2 - 5 * x2 + y2 * y2 - 5 * y2 + z2 * z2 - 5 * z2 + 11.8;
                    }, Vector3D(-3.6, -3.6, -3.6), Vector3D(3.6, 3.6, 3.6), 72);
                } else if (n.type() == "mandelbulb") {
                    auto *bulb = dynamic_cast<RayTracer::Mandelbulb *>(object.get());
                    if (bulb) {
                        // Grid over the whole fractal, with the cell size of the 1.25 box (56 / 96 cells)
                        double r = bulb->boundRadius();
                        int cells = int(std::ceil((coarse ? 56 : 96) * r / 1.25));
                        data = surfaceNets([bulb](const Vector3D &q) { return bulb->distanceEstimate(q) - 0.004; },
                            Vector3D(-r, -r, -r), Vector3D(r, r, r), cells);
                    }
                }
                return cache.implicitMeshes.emplace(key, std::move(data)).first->second;
            }

            void primitive(const Node &n, const NodePath &path, const Matrix4 &toWorld, const MaterialView &inherited)
            {
                std::vector<double> v;
                const auto *entry = RayTracer::defaultPrimitiveFactory().find(n.type());
                if (!entry || !lineNumbers(n.head, v) || v.size() < entry->minArgs || v.size() > entry->maxArgs)
                    return;
                auto created = entry->create(v);
                if (!created.object)
                    return;
                if (RayTracer::primitiveHasTube(n.type())
                    && primitiveTube(n, path, toWorld, inherited, v, colorIndexFromUsage(entry->usage)))
                    return;
                DrawItem item;
                item.path = path;
                MaterialView mat = material(n, inherited, toWorld);
                MeshWriter m(item, toWorld, mat, mat.hasOwn);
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
                    // "Infinite" plane: a grid of quads large enough to reach the horizon.
                    const int cells = 16;
                    const double size = 900.0;
                    for (int j = 0; j < cells; ++j)
                        for (int i = 0; i < cells; ++i) {
                            double u0 = -size + 2 * size * i / cells, u1 = -size + 2 * size * (i + 1) / cells;
                            double v0 = -size + 2 * size * j / cells, v1 = -size + 2 * size * (j + 1) / cells;
                            Point3D q0 = p + a * u0 + b * v0, q1 = p + a * u1 + b * v0, q2 = p + a * u1 + b * v1, q3 = p + a * u0 + b * v1;
                            m.triangle(q0, normal, q1, normal, q2, normal);
                            m.triangle(q0, normal, q2, normal, q3, normal);
                        }
                    item.unbounded = true;
                    // World-space plane (after the node's transform) for the mirror reflection
                    Point3D wp = toWorld.transformPoint(p);
                    Vector3D wn = normalized(toWorld.inverseAffine().transposed().transformVector(normal));
                    item.planar = true;
                    item.planePoint[0] = float(wp.x);
                    item.planePoint[1] = float(wp.y);
                    item.planePoint[2] = float(wp.z);
                    item.planeNormal[0] = float(wn.x);
                    item.planeNormal[1] = float(wn.y);
                    item.planeNormal[2] = float(wn.z);
                } else if (t == "cylinder" || t == "limited_cylinder") {
                    Point3D c(v[0], v[1], v[2]);
                    Vector3D axis = normalized(Vector3D(v[5], v[6], v[7]));
                    if (t == "cylinder") {
                        tube(m, c, axis, v[3], -50.0, 50.0);
                        item.unbounded = true;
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
                        item.unbounded = true;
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
                        p = c + Vector3D((R + r * std::cos(b)) * std::cos(a), (R + r * std::cos(b)) * std::sin(a), r * std::sin(b));
                    });
                } else if (t == "mobius") {
                    Point3D c(v[0], v[1], v[2]);
                    double R = v[3], w = v[4];
                    auto at = [&](double tt, double ss) {
                        return Vector3D((R + ss * std::cos(tt / 2)) * std::cos(tt), (R + ss * std::cos(tt / 2)) * std::sin(tt),
                            ss * std::sin(tt / 2));
                    };
                    m.surface(160, 6, [&](double s, double u, Point3D &p, Vector3D &nn) {
                        double tt = 2 * PI * s, ss = -w + 2 * w * u, e = 1e-4;
                        Vector3D q = at(tt, ss);
                        nn = normalized(cross(at(tt + e, ss) - q, at(tt, ss + e) - q));
                        p = c + q;
                    });
                } else if (t == "tanglecube" || t == "mandelbulb") {
                    m.mesh(implicitMesh(n, created.object), Point3D(v[0], v[1], v[2]), v[3]);
                }
                finishItem(item, v, colorIndexFromUsage(entry->usage), mat);
                item.morphing = hasMorph(n);
                addItem(std::move(item));
                if (t == "sphere")
                    planetRings(n, path, toWorld, v);
            }

            // "material: planet saturn" (and the other ringed planets): one see-through annulus per
            // ring in the equatorial plane, like RayTracer::planetRings
            void planetRings(const Node &n, const NodePath &path, const Matrix4 &toWorld, const std::vector<double> &v)
            {
                std::string name;
                for (const Line &l : n.prefix)
                    if (l.command == "material" && l.args.size() == 2 && l.args[0] == "planet")
                        name = l.args[1];
                const Point3D c(v[0], v[1], v[2]);
                const int segments = 128;
                int part = 1;
                for (const RayTracer::RingBand &band : RayTracer::planetRingBands(name)) {
                    DrawItem item;
                    item.path = path;
                    MaterialView plain;
                    plain.ownerToWorld = toWorld;
                    MeshWriter m(item, toWorld, plain, false);
                    double r0 = band.inner * v[3], r1 = band.outer * v[3];
                    for (int i = 0; i < segments; ++i) {
                        double a0 = 2 * PI * i / segments, a1 = 2 * PI * (i + 1) / segments;
                        Point3D p0 = c + Vector3D(std::cos(a0) * r0, 0, std::sin(a0) * r0);
                        Point3D p1 = c + Vector3D(std::cos(a0) * r1, 0, std::sin(a0) * r1);
                        Point3D p2 = c + Vector3D(std::cos(a1) * r1, 0, std::sin(a1) * r1);
                        Point3D p3 = c + Vector3D(std::cos(a1) * r0, 0, std::sin(a1) * r0);
                        m.flatTriangle(p0, p2, p1);
                        m.flatTriangle(p0, p3, p2);
                    }
                    finishItem(item, v, 4, plain);
                    item.color[0] = float(band.color.x / 255.0);
                    item.color[1] = float(band.color.y / 255.0);
                    item.color[2] = float(band.color.z / 255.0);
                    item.color[3] = float(band.opacity);
                    item.part = part++;
                    item.morphing = hasMorph(n);
                    addItem(std::move(item));
                }
            }

            void addItem(DrawItem item)
            {
                item.restBounds = item.bounds;
                for (int k = 0; k < 3; ++k) {
                    item.restPlanePoint[k] = item.planePoint[k];
                    item.restPlaneNormal[k] = item.planeNormal[k];
                }
                if (!item.unbounded)
                    view.bounds.expand(item.bounds);
                view.items.push_back(std::move(item));
            }
    };
}

SceneView Editor::buildSceneView(const Document &doc, MeshCache &cache, double time, bool preview, bool onlyMorphing)
{
    SceneView view;
    Builder builder(view, cache, time, preview, onlyMorphing);
    builder.nodes(doc.roots, {}, Matrix4::identity(), MaterialView(), false);
    if (onlyMorphing)
        return view; // partial view: the cache is shared with full builds, nothing is dropped
    if (time != 0.0)
        animateSceneView(doc, view, time);
    // Drop meshes no longer used (deleted objects, old fractal parameters): no unbounded growth.
    for (auto it = cache.objFiles.begin(); it != cache.objFiles.end();)
        it = builder.used.count("obj|" + it->first) ? std::next(it) : cache.objFiles.erase(it);
    for (auto it = cache.objMeshes.begin(); it != cache.objMeshes.end();)
        it = builder.used.count("objmesh|" + it->first) ? std::next(it) : cache.objMeshes.erase(it);
    for (auto it = cache.implicitMeshes.begin(); it != cache.implicitMeshes.end();)
        it = builder.used.count("implicit|" + it->first) ? std::next(it) : cache.implicitMeshes.erase(it);
    return view;
}

bool Editor::animateSceneView(const Document &doc, SceneView &view, double time)
{
    // Movement of every node: (world matrix at `time`) * (world matrix at rest)^-1
    std::map<NodePath, Matrix4> motion;
    std::function<void(const std::vector<Node> &, const NodePath &, const Matrix4 &, const Matrix4 &)> walk =
        [&](const std::vector<Node> &list, const NodePath &parentPath, const Matrix4 &rest, const Matrix4 &current) {
            for (std::size_t i = 0; i < list.size(); ++i) {
                Node morphCopy;
                const Node &n = morphedNode(list[i], time, morphCopy) ? morphCopy : list[i];
                if (n.kind == NodeKind::Light || n.kind == NodeKind::Setting || n.kind == NodeKind::Orphan)
                    continue;
                NodePath path = parentPath;
                path.push_back(static_cast<int>(i));
                Matrix4 r = rest * nodeMatrix(n), c = current * nodeMatrix(n, time);
                if (n.kind == NodeKind::Primitive || n.kind == NodeKind::Obj)
                    motion[path] = c * r.inverseAffine();
                else
                    walk(n.children, path, r, c);
            }
        };
    walk(doc.roots, {}, Matrix4::identity(), Matrix4::identity());

    bool anyMoving = false;
    view.bounds = RayTracer::AABB();
    for (DrawItem &item : view.items) {
        auto it = motion.find(item.path);
        Matrix4 m = it != motion.end() ? it->second : Matrix4::identity();
        item.moving = false;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) {
                item.model[i * 4 + j] = float(m.m[i][j]);
                item.moving |= std::abs(m.m[i][j] - (i == j ? 1.0 : 0.0)) > 1e-12;
            }
        Matrix4 nm = m.inverseAffine().transposed();
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                item.modelNormal[i * 3 + j] = float(nm.m[i][j]);
        anyMoving |= item.moving;
        // Current bounds: the 8 corners of the rest box, moved
        item.bounds = RayTracer::AABB();
        const RayTracer::AABB &b = item.restBounds;
        if (b.min.x <= b.max.x)
            for (int c = 0; c < 8; ++c)
                item.bounds.expand(m.transformPoint(Point3D(c & 1 ? b.max.x : b.min.x, c & 2 ? b.max.y : b.min.y,
                    c & 4 ? b.max.z : b.min.z)));
        if (item.planar) {
            Point3D p = m.transformPoint(Point3D(item.restPlanePoint[0], item.restPlanePoint[1], item.restPlanePoint[2]));
            Vector3D n = normalized(nm.transformVector(
                Vector3D(item.restPlaneNormal[0], item.restPlaneNormal[1], item.restPlaneNormal[2])));
            item.planePoint[0] = float(p.x); item.planePoint[1] = float(p.y); item.planePoint[2] = float(p.z);
            item.planeNormal[0] = float(n.x); item.planeNormal[1] = float(n.y); item.planeNormal[2] = float(n.z);
        }
        if (!item.unbounded)
            view.bounds.expand(item.bounds);
    }
    return anyMoving;
}

AnimationInfo Editor::animationInfo(const Document &doc)
{
    AnimationInfo info;
    std::function<void(const std::vector<Node> &, bool)> walk = [&](const std::vector<Node> &list, bool included) {
        for (const Node &n : list) {
            for (const Line &l : n.prefix)
                if (l.command == "animate") {
                    info.animated = true;
                    info.morphs |= !l.args.empty() && (l.args[0] == "morph" || l.args[0] == "flow");
                }
            std::vector<double> v;
            if (!included && n.kind == NodeKind::Setting && n.type() == "animation" && lineNumbers(n.head, v)
                && v.size() == 2 && v[0] > 0 && v[1] >= 1) {
                info.duration = v[0];
                info.fps = v[1];
                info.defined = true;
            }
            walk(n.children, included || n.kind == NodeKind::Include);
        }
    };
    walk(doc.roots, false);
    return info;
}

// ---------------- Surface nets ----------------

std::vector<float> Editor::surfaceNets(const std::function<double(const Vector3D &)> &f, const Vector3D &min,
    const Vector3D &max, int n)
{
    const int p = n + 1;
    Vector3D cell((max.x - min.x) / n, (max.y - min.y) / n, (max.z - min.z) / n);
    auto at = [&](int i, int j, int k) { return Vector3D(min.x + cell.x * i, min.y + cell.y * j, min.z + cell.z * k); };
    auto index = [p](int i, int j, int k) { return (static_cast<std::size_t>(k) * p + j) * p + i; };

    // 1. Sample f on the grid (in parallel: the Mandelbulb estimator is costly)
    std::vector<double> values(static_cast<std::size_t>(p) * p * p);
    unsigned threads = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t)
        pool.emplace_back([&, t]() {
            for (int k = static_cast<int>(t); k < p; k += static_cast<int>(threads))
                for (int j = 0; j < p; ++j)
                    for (int i = 0; i < p; ++i)
                        values[index(i, j, k)] = f(at(i, j, k));
        });
    for (auto &th : pool)
        th.join();

    // 2. One vertex per cell crossed by the surface: average of the edge crossings
    static const int corner[8][3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}, {0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1}};
    static const int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    std::vector<int> cellVertex(static_cast<std::size_t>(n) * n * n, -1);
    std::vector<Vector3D> vertices;
    auto cellIndex = [n](int i, int j, int k) { return (static_cast<std::size_t>(k) * n + j) * n + i; };
    for (int k = 0; k < n; ++k)
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                double v[8];
                int inside = 0;
                for (int c = 0; c < 8; ++c) {
                    v[c] = values[index(i + corner[c][0], j + corner[c][1], k + corner[c][2])];
                    inside += v[c] < 0.0;
                }
                if (inside == 0 || inside == 8)
                    continue;
                Vector3D sum(0, 0, 0);
                int count = 0;
                for (const auto &e : edges) {
                    double a = v[e[0]], b = v[e[1]];
                    if ((a < 0.0) == (b < 0.0))
                        continue;
                    double t = a / (a - b);
                    Vector3D pa = at(i + corner[e[0]][0], j + corner[e[0]][1], k + corner[e[0]][2]);
                    Vector3D pb = at(i + corner[e[1]][0], j + corner[e[1]][1], k + corner[e[1]][2]);
                    sum += pa + (pb - pa) * t;
                    ++count;
                }
                cellVertex[cellIndex(i, j, k)] = static_cast<int>(vertices.size());
                vertices.push_back(sum / count);
            }

    // 3. Normals from the gradient of f
    std::vector<Vector3D> normals(vertices.size());
    double h = std::min({cell.x, cell.y, cell.z}) * 0.5;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const Vector3D &q = vertices[i];
        normals[i] = normalized(Vector3D(f(q + Vector3D(h, 0, 0)) - f(q - Vector3D(h, 0, 0)),
            f(q + Vector3D(0, h, 0)) - f(q - Vector3D(0, h, 0)), f(q + Vector3D(0, 0, h)) - f(q - Vector3D(0, 0, h))));
    }

    // 4. One quad per grid edge crossed by the surface, joining the 4 cells around it
    std::vector<float> out;
    auto emit = [&](int a, int b, int c) {
        for (int idx : {a, b, c}) {
            const Vector3D &q = vertices[static_cast<std::size_t>(idx)];
            const Vector3D &nn = normals[static_cast<std::size_t>(idx)];
            out.insert(out.end(), {float(q.x), float(q.y), float(q.z), float(nn.x), float(nn.y), float(nn.z)});
        }
    };
    static const int offsets[4][2] = {{-1, -1}, {0, -1}, {0, 0}, {-1, 0}};
    for (int axis = 0; axis < 3; ++axis) {
        int u = (axis + 1) % 3, w = (axis + 2) % 3;
        int g[3];
        for (g[2] = 0; g[2] < p; ++g[2])
            for (g[1] = 0; g[1] < p; ++g[1])
                for (g[0] = 0; g[0] < p; ++g[0]) {
                    if (g[axis] >= n || g[u] < 1 || g[w] < 1 || g[u] >= n || g[w] >= n)
                        continue;
                    int h2[3] = {g[0], g[1], g[2]};
                    h2[axis] += 1;
                    double a = values[index(g[0], g[1], g[2])], b = values[index(h2[0], h2[1], h2[2])];
                    if ((a < 0.0) == (b < 0.0))
                        continue;
                    int quad[4];
                    bool ok = true;
                    for (int q = 0; q < 4 && ok; ++q) {
                        int c[3] = {g[0], g[1], g[2]};
                        c[u] += offsets[q][0];
                        c[w] += offsets[q][1];
                        quad[q] = cellVertex[cellIndex(c[0], c[1], c[2])];
                        ok = quad[q] >= 0;
                    }
                    if (!ok)
                        continue;
                    if (a < 0.0) {
                        emit(quad[0], quad[1], quad[2]);
                        emit(quad[0], quad[2], quad[3]);
                    } else {
                        emit(quad[0], quad[2], quad[1]);
                        emit(quad[0], quad[3], quad[2]);
                    }
                }
    }
    return out;
}

// ---------------- Picking ----------------

std::optional<NodePath> Editor::pick(const SceneView &view, const double worldOrigin[3], const double worldDirection[3])
{
    double best = 1e30;
    std::optional<NodePath> result;
    RayTracer::Ray ray(Point3D(worldOrigin[0], worldOrigin[1], worldOrigin[2]),
        Vector3D(worldDirection[0], worldDirection[1], worldDirection[2]));
    for (const DrawItem &item : view.items) {
        if (!item.unbounded && item.bounds.intersect(ray, best) < 0.0)
            continue; // quick rejection with the bounding box
        // Animated item: the triangles are in the rest pose, the ray goes there instead
        // (same distances along the ray: the movement is affine).
        double origin[3] = {worldOrigin[0], worldOrigin[1], worldOrigin[2]};
        double direction[3] = {worldDirection[0], worldDirection[1], worldDirection[2]};
        if (item.moving) {
            Matrix4 m;
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 4; ++j)
                    m.m[i][j] = item.model[i * 4 + j];
            Matrix4 inv = m.inverseAffine();
            Point3D o = inv.transformPoint(Point3D(origin[0], origin[1], origin[2]));
            Vector3D d = inv.transformVector(Vector3D(direction[0], direction[1], direction[2]));
            origin[0] = o.x; origin[1] = o.y; origin[2] = o.z;
            direction[0] = d.x; direction[1] = d.y; direction[2] = d.z;
        }
        const std::vector<float> &t = item.triangles;
        for (std::size_t i = 0; i + 3 * VERTEX_FLOATS <= t.size(); i += 3 * VERTEX_FLOATS) {
            // Moller-Trumbore
            double v0[3] = {t[i], t[i + 1], t[i + 2]};
            double e1[3], e2[3];
            for (int k = 0; k < 3; ++k) {
                e1[k] = t[i + VERTEX_FLOATS + k] - v0[k];
                e2[k] = t[i + 2 * VERTEX_FLOATS + k] - v0[k];
            }
            double pv[3] = {direction[1] * e2[2] - direction[2] * e2[1], direction[2] * e2[0] - direction[0] * e2[2],
                direction[0] * e2[1] - direction[1] * e2[0]};
            double det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
            if (std::abs(det) < 1e-14)
                continue;
            double inv = 1.0 / det;
            double tv[3] = {origin[0] - v0[0], origin[1] - v0[1], origin[2] - v0[2]};
            double u = (tv[0] * pv[0] + tv[1] * pv[1] + tv[2] * pv[2]) * inv;
            if (u < 0.0 || u > 1.0)
                continue;
            double qv[3] = {tv[1] * e1[2] - tv[2] * e1[1], tv[2] * e1[0] - tv[0] * e1[2], tv[0] * e1[1] - tv[1] * e1[0]};
            double w = (direction[0] * qv[0] + direction[1] * qv[1] + direction[2] * qv[2]) * inv;
            if (w < 0.0 || u + w > 1.0)
                continue;
            double dist = (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) * inv;
            if (dist > 1e-6 && dist < best) {
                best = dist;
                result = item.path;
            }
        }
    }
    return result;
}
