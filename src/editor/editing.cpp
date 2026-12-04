#include "editor/editing.hpp"
#include "primitives/animation.hpp"
#include "primitives/transform.hpp"
#include "utility/factory.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <sstream>

using namespace Editor;
using Math::Matrix4;
using Math::Point3D;
using Math::Vector3D;

// ---------------- Paths ----------------

const Node *Editor::findNode(const Document &doc, const NodePath &path)
{
    const std::vector<Node> *list = &doc.roots;
    const Node *node = nullptr;
    for (int index : path) {
        if (index < 0 || index >= static_cast<int>(list->size()))
            return nullptr;
        node = &(*list)[static_cast<std::size_t>(index)];
        list = &node->children;
    }
    return node;
}

Node *Editor::findNode(Document &doc, const NodePath &path)
{
    return const_cast<Node *>(findNode(static_cast<const Document &>(doc), path));
}

bool Editor::isPrefix(const NodePath &prefix, const NodePath &path)
{
    return prefix.size() <= path.size() && std::equal(prefix.begin(), prefix.end(), path.begin());
}

bool Editor::isReadOnly(const Document &doc, const NodePath &path)
{
    const Node *n = findNode(doc, path);
    return !n || n->readOnly;
}

static std::vector<Node> *containerOf(Document &doc, const NodePath &path)
{
    if (path.size() <= 1)
        return &doc.roots;
    Node *parent = findNode(doc, NodePath(path.begin(), path.end() - 1));
    return parent ? &parent->children : nullptr;
}

// ---------------- Numbers ----------------

std::string Editor::formatNumber(double value)
{
    if (std::abs(value) < 5e-13)
        return "0";
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.6g", value);
    return buffer;
}

bool Editor::setArgNumber(Line &line, std::size_t index, double value)
{
    std::string text = formatNumber(value);
    if (index >= line.args.size())
        return false;
    // Keep the original spelling ("72.0", "1.50") when the value did not really change.
    try {
        if (formatNumber(std::stod(line.args[index])) == text)
            return false;
    } catch (const std::exception &) {
    }
    line.args[index] = text;
    line.markEdited();
    return true;
}

// ---------------- Inspector schema ----------------

std::string Editor::usageOf(const Node &node)
{
    const std::string &t = node.type();
    switch (node.kind) {
        case NodeKind::Primitive:
            if (const auto *e = RayTracer::defaultPrimitiveFactory().find(t))
                return e->usage;
            return "";
        case NodeKind::Light:
            if (const auto *e = RayTracer::defaultLightFactory().find(t))
                return e->usage;
            return "";
        case NodeKind::Setting:
            if (t == "camera")
                return "x y z fov width height [rx ry rz]";
            if (t == "background")
                return "r g b";
            if (t == "animation")
                return "duration fps";
            return "";
        case NodeKind::Obj:
            return "x y z scale r g b [alpha]";
        case NodeKind::Group:
            return "[x y z]";
        default:
            return "";
    }
}

std::size_t Editor::numberOffset(const Node &node)
{
    return node.kind == NodeKind::Obj ? 1 : 0;
}

static std::string stripBrackets(const std::string &s)
{
    std::string r;
    for (char c : s)
        if (c != '[' && c != ']')
            r += c;
    return r;
}

std::vector<Field> Editor::fieldsFromUsage(const std::string &usage)
{
    static const std::map<std::string, std::string> scalarLabels = {
        {"radius", "Rayon"}, {"height", "Hauteur"}, {"base_radius", "Rayon de base"},
        {"major_radius", "Grand rayon"}, {"minor_radius", "Petit rayon"}, {"scale", "Échelle"},
        {"power", "Puissance"}, {"iterations", "Itérations"}, {"half_width", "Demi-largeur"},
        {"intensity", "Intensité"}, {"samples", "Échantillons"}, {"max_distance", "Distance max"},
        {"duration", "Durée (s)"}, {"fps", "Images par seconde"},
        {"fov", "Champ de vision (°)"}, {"width", "Largeur (px)"}, {"alpha", "Opacité (alpha)"}};
    std::vector<std::string> tokens;
    std::istringstream in(usage);
    for (std::string t; in >> t;)
        tokens.push_back(t);
    bool camera = usage.find("fov") != std::string::npos;

    std::vector<Field> fields;
    std::size_t valueIndex = 0;
    for (std::size_t i = 0; i < tokens.size();) {
        std::string a = stripBrackets(tokens[i]);
        bool optional = tokens[i][0] == '[';
        Field f;
        f.first = valueIndex;
        f.optional = optional;
        // Three coordinates: x y z, nx ny nz, x1 y1 z1, [rx ry rz]...
        if (i + 2 < tokens.size()) {
            std::string b = stripBrackets(tokens[i + 1]), c = stripBrackets(tokens[i + 2]);
            auto split = [](const std::string &s, char axis, std::string &prefix, std::string &suffix) {
                std::size_t p = s.find(axis);
                if (p == std::string::npos)
                    return false;
                prefix = s.substr(0, p);
                suffix = s.substr(p + 1);
                return true;
            };
            std::string pa, sa, pb, sb, pc, sc;
            if (split(a, 'x', pa, sa) && split(b, 'y', pb, sb) && split(c, 'z', pc, sc)
                && pa == pb && pb == pc && sa == sb && sb == sc) {
                f.kind = Field::Vec3;
                if (!sa.empty())
                    f.label = "Sommet " + sa;
                else if (pa.empty())
                    f.label = optional ? "Pivot" : "Position";
                else if (pa == "n")
                    f.label = "Normale";
                else if (pa == "a")
                    f.label = "Axe";
                else if (pa == "d")
                    f.label = "Direction";
                else if (pa == "r") {
                    f.label = "Rotation (°)";
                    f.speed = 0.5;
                } else
                    f.label = pa;
                fields.push_back(f);
                i += 3;
                valueIndex += 3;
                continue;
            }
            if (a == "r" && b == "g" && c == "b") {
                f.kind = Field::Color;
                f.label = "Couleur";
                fields.push_back(f);
                i += 3;
                valueIndex += 3;
                continue;
            }
        }
        auto it = scalarLabels.find(a);
        f.label = it != scalarLabels.end() ? it->second : a;
        if (a == "height" && camera)
            f.label = "Hauteur (px)";
        bool integer = a == "iterations" || a == "samples" || (camera && (a == "width" || a == "height"));
        f.kind = integer ? Field::Integer : Field::Scalar;
        if (a == "alpha") {
            f.min = 0.0;
            f.max = 1.0;
            f.speed = 0.005;
        } else if (a == "fov") {
            f.min = 1.0;
            f.max = 179.0;
            f.speed = 0.2;
        } else if (a == "intensity") {
            f.min = 0.0;
            f.max = 10.0;
            f.speed = 0.005;
        } else if (integer) {
            f.min = 1.0;
            f.max = a == "iterations" ? 64.0 : (a == "samples" ? 256.0 : 16384.0);
            f.speed = 0.2;
        } else if (a == "power") {
            f.min = 1.0;
            f.max = 16.0;
            f.speed = 0.02;
        } else {
            f.min = 0.0001;
            f.speed = 0.005;
        }
        fields.push_back(f);
        ++i;
        ++valueIndex;
    }
    return fields;
}

// ---------------- Creating nodes ----------------

std::vector<std::string> Editor::primitiveTypes()
{
    return RayTracer::defaultPrimitiveFactory().names();
}

std::vector<std::string> Editor::lightTypes()
{
    return RayTracer::defaultLightFactory().names();
}

Node Editor::makeNode(const std::string &type, const Point3D &at, const std::string &sourceFile)
{
    auto f = [](double v) { return formatNumber(v); };
    std::string x = f(at.x), y = f(at.y), z = f(at.z);
    std::string args;
    NodeKind kind = NodeKind::Primitive;
    if (type == "sphere")
        args = x + " " + y + " " + z + " 0.5 200 200 200";
    else if (type == "plane")
        args = x + " " + y + " " + z + " 0 1 0 200 200 200";
    else if (type == "cylinder" || type == "limited_cylinder")
        args = x + " " + y + " " + z + " 0.3 1 0 1 0 200 200 200";
    else if (type == "cone" || type == "limited_cone")
        args = x + " " + f(at.y + 1) + " " + z + " 1 0.4 0 -1 0 200 200 200";
    else if (type == "disk")
        args = x + " " + y + " " + z + " 0.5 0 1 0 200 200 200";
    else if (type == "triangle")
        args = f(at.x - 0.5) + " " + y + " " + z + " " + f(at.x + 0.5) + " " + y + " " + z + " " + x + " "
            + f(at.y + 0.8) + " " + z + " 200 200 200";
    else if (type == "torus")
        args = x + " " + y + " " + z + " 0.6 0.2 200 200 200";
    else if (type == "tanglecube")
        args = x + " " + y + " " + z + " 0.3 200 200 200";
    else if (type == "mobius")
        args = x + " " + y + " " + z + " 1 0.35 200 200 200";
    else if (type == "mandelbulb")
        args = x + " " + y + " " + z + " 1 8 8 200 200 200";
    else if (type == "ambient") {
        args = "0.2 255 255 255";
        kind = NodeKind::Light;
    } else if (type == "directional") {
        args = "-1 -1 1 0.7 255 255 255";
        kind = NodeKind::Light;
    } else if (type == "point") {
        args = x + " " + f(at.y + 2) + " " + z + " 0.6 255 255 255";
        kind = NodeKind::Light;
    } else if (type == "ambientocclusion") {
        args = "0.5 255 255 255 16 1";
        kind = NodeKind::Light;
    } else if (type == "group") {
        kind = NodeKind::Group;
    }
    Node node;
    node.kind = kind;
    node.sourceFile = sourceFile;
    node.head.command = type;
    std::istringstream in(args);
    for (std::string tok; in >> tok;)
        node.head.args.push_back(tok);
    if (kind == NodeKind::Group) {
        node.end.command = "end";
        node.end.raw = "end:";
    }
    return node;
}

NodePath Editor::insertNode(Document &doc, const NodePath &after, Node node)
{
    NodePath anchor = after;
    // Never insert inside an included file: insert after the include itself.
    while (!anchor.empty() && isReadOnly(doc, anchor))
        anchor.pop_back();
    if (anchor.empty()) {
        doc.roots.push_back(std::move(node));
        return {static_cast<int>(doc.roots.size()) - 1};
    }
    std::vector<Node> *list = containerOf(doc, anchor);
    if (!list)
        return {};
    int index = anchor.back() + 1;
    list->insert(list->begin() + index, std::move(node));
    NodePath result = anchor;
    result.back() = index;
    return result;
}

bool Editor::setAnimationTiming(Document &doc, double duration, double fps)
{
    // The line read by animationInfo: the first one outside the included files
    std::function<Node *(std::vector<Node> &)> find = [&](std::vector<Node> &list) -> Node * {
        for (Node &n : list) {
            if (n.kind == NodeKind::Setting && n.type() == "animation")
                return &n;
            if (n.kind == NodeKind::Group)
                if (Node *found = find(n.children))
                    return found;
        }
        return nullptr;
    };
    Node *node = find(doc.roots);
    if (!node) {
        Node created;
        created.kind = NodeKind::Setting;
        created.sourceFile = doc.path;
        created.head.command = "animation";
        created.head.args = {formatNumber(duration), formatNumber(fps)};
        NodePath after;
        for (std::size_t i = 0; i < doc.roots.size(); ++i)
            if (doc.roots[i].kind == NodeKind::Setting && doc.roots[i].type() == "camera")
                after = {static_cast<int>(i)};
        if (after.empty()) // no camera: first line of the scene
            doc.roots.insert(doc.roots.begin(), std::move(created));
        else
            insertNode(doc, after, std::move(created));
        return true;
    }
    if (node->head.args.size() != 2)
        node->head.args.resize(2, "1");
    bool changed = setArgNumber(node->head, 0, duration);
    changed |= setArgNumber(node->head, 1, fps);
    return changed;
}

NodePath Editor::duplicateNode(Document &doc, const NodePath &path)
{
    const Node *n = findNode(doc, path);
    if (!n || n->readOnly)
        return {};
    Node copy = *n;
    if (!copy.head.comments.empty())
        copy.head.comments.clear();
    if (!copy.prefix.empty())
        copy.prefix.front().comments.clear();
    return insertNode(doc, path, std::move(copy));
}

bool Editor::removeNode(Document &doc, const NodePath &path)
{
    const Node *n = findNode(doc, path);
    if (!n || n->readOnly)
        return false;
    std::vector<Node> *list = containerOf(doc, path);
    list->erase(list->begin() + path.back());
    return true;
}

std::vector<std::string> Editor::defaultPrefixArgs(const std::string &command, const std::string &kind)
{
    static const std::map<std::string, std::string> transforms = {
        {"rotate", "0 0 0"}, {"translate", "0 0 0"}, {"scale", "1 1 1"}, {"shear", "0 0 0 0 0 0"},
        {"matrix", "1 0 0 0 1 0 0 0 1"}};
    static const std::map<std::string, std::string> materials = {
        {"reflection", "0.5"}, {"refraction", "1.5"}, {"phong", "0.8 50"},
        {"chessboard", "240 240 240 30 30 30 0.5"}, {"perlin", "245 245 240 70 70 90 2"},
        {"texture", "assets/bricks.ppm planar 1"}, {"normalmap", "assets/bricks_normal.ppm planar 1 1"},
        {"emissive", ""}, {"wireframe", "0.01 2"}, {"wave", "255 205 90 6 3"}, {"asteroids", "400 0.08 1"}, {"planet", "earth"}};
    static const std::map<std::string, std::string> animations = {
        {"rotate", "0 45 0"}, {"translate", "0 0.2 0"}, {"oscillate", "0 0.5 0 2"}, {"swing", "0 0 20 2"},
        {"pulse", "0.1 1"}, {"morph", "scale 2 4"}, {"flow", "10"}};
    const auto &table = command == "transform" ? transforms : command == "animate" ? animations : materials;
    std::vector<std::string> args = {kind};
    auto it = table.find(kind);
    if (it != table.end()) {
        std::istringstream in(it->second);
        for (std::string tok; in >> tok;)
            args.push_back(tok);
    }
    return args;
}

// ---------------- Geometry ----------------

bool Editor::nodePivot(const Node &node, Point3D &pivot)
{
    std::vector<double> v;
    switch (node.kind) {
        case NodeKind::Primitive: {
            const auto *e = RayTracer::defaultPrimitiveFactory().find(node.type());
            if (!e || !lineNumbers(node.head, v) || v.size() < e->minArgs || v.size() > e->maxArgs)
                return false;
            auto created = e->create(v);
            if (!created.object)
                return false;
            pivot = created.pivot;
            return true;
        }
        case NodeKind::Obj:
            if (node.head.args.size() < 4 || !lineNumbers(node.head, v, 1))
                return false;
            pivot = Point3D(v[0], v[1], v[2]);
            return true;
        case NodeKind::Group:
            lineNumbers(node.head, v);
            pivot = v.size() == 3 ? Point3D(v[0], v[1], v[2]) : Point3D(0, 0, 0);
            return true;
        case NodeKind::Include:
            pivot = Point3D(0, 0, 0);
            return true;
        default:
            return false;
    }
}

static RayTracer::Transform transformOf(const Node &node, double time, bool animated)
{
    RayTracer::Transform t;
    std::vector<RayTracer::Morph> morphs;
    for (const Line &l : node.prefix) {
        std::string error;
        if (l.command == "transform")
            t.applyLine(l.args, error);
        else if (animated && l.command == "animate")
            RayTracer::Animation::applyLine(l.args, time, t, morphs, error);
    }
    return t;
}

bool Editor::isAnimated(const Node &node)
{
    for (const Line &l : node.prefix)
        if (l.command == "animate")
            return true;
    for (const Node &c : node.children)
        if (isAnimated(c))
            return true;
    return false;
}

bool Editor::isAnimated(const Document &doc)
{
    for (const Node &n : doc.roots)
        if (isAnimated(n))
            return true;
    return false;
}

std::vector<std::string> Editor::defaultMorphArgs(const Node &node)
{
    std::string usage = usageOf(node);
    // The parameter people want to see change: the Mandelbulb power, otherwise the first size.
    for (const char *name : {"power", "radius", "minor_radius", "scale", "height", "half_width"}) {
        int index = RayTracer::Animation::paramIndex(usage, name);
        std::vector<double> v;
        if (index >= 0 && lineNumbers(node.head, v, numberOffset(node)) && static_cast<std::size_t>(index) < v.size()) {
            double target = std::string(name) == "power" ? (v[index] > 5 ? 3.0 : 8.0) : v[index] * 1.5;
            return {"morph", name, formatNumber(target), "4"};
        }
    }
    return defaultPrefixArgs("animate", "morph");
}

Matrix4 Editor::nodeMatrix(const Node &node, double time)
{
    RayTracer::Transform t = transformOf(node, time, time != 0.0);
    Point3D pivot;
    if (!t.hasTransform() || !t.isInvertible() || !nodePivot(node, pivot))
        return Matrix4::identity();
    t.setPivot(pivot);
    return t.matrix();
}

Matrix4 Editor::parentMatrix(const Document &doc, const NodePath &path)
{
    Matrix4 m;
    for (std::size_t depth = 1; depth < path.size(); ++depth) {
        const Node *ancestor = findNode(doc, NodePath(path.begin(), path.begin() + static_cast<long>(depth)));
        if (ancestor)
            m = m * nodeMatrix(*ancestor, 0.0);
    }
    return m;
}

bool Editor::translateNode(Document &doc, const NodePath &path, const Vector3D &worldDelta)
{
    Node *node = findNode(doc, path);
    if (!node || node->readOnly)
        return false;
    // Lights and the camera are not affected by groups: their coordinates are world ones.
    bool global = node->kind == NodeKind::Light || node->kind == NodeKind::Setting;
    Vector3D d = global ? worldDelta : parentMatrix(doc, path).inverseAffine().transformVector(worldDelta);
    std::vector<double> v;
    auto shift = [&](std::size_t first) {
        bool changed = false;
        for (int k = 0; k < 3; ++k)
            changed |= setArgNumber(node->head, first + k, v[first - numberOffset(*node) + k] + (k == 0 ? d.x : k == 1 ? d.y : d.z));
        return changed;
    };
    switch (node->kind) {
        case NodeKind::Primitive:
            if (!lineNumbers(node->head, v) || v.size() < 3)
                return false;
            if (node->type() == "triangle" && v.size() >= 9) {
                bool c = shift(0);
                c |= shift(3);
                c |= shift(6);
                return c;
            }
            return shift(0);
        case NodeKind::Obj:
            if (!lineNumbers(node->head, v, 1) || v.size() < 3)
                return false;
            return shift(1);
        case NodeKind::Light:
            if (node->type() != "point" || !lineNumbers(node->head, v) || v.size() < 3)
                return false;
            return shift(0);
        case NodeKind::Setting:
            if (node->type() != "camera" || !lineNumbers(node->head, v) || v.size() < 3)
                return false;
            return shift(0);
        case NodeKind::Group:
        case NodeKind::Include: {
            // A group's pivot is only a rotation centre: moving it would not move anything.
            for (Line &l : node->prefix) {
                if (l.command == "transform" && !l.args.empty() && l.args[0] == "translate" && l.args.size() == 4) {
                    std::vector<double> t;
                    if (!lineNumbers(l, t, 1))
                        return false;
                    bool c = setArgNumber(l, 1, t[0] + d.x);
                    c |= setArgNumber(l, 2, t[1] + d.y);
                    c |= setArgNumber(l, 3, t[2] + d.z);
                    return c;
                }
            }
            if (std::abs(d.x) + std::abs(d.y) + std::abs(d.z) < 1e-12)
                return false;
            Line l;
            l.command = "transform";
            l.args = {"translate", formatNumber(d.x), formatNumber(d.y), formatNumber(d.z)};
            node->prefix.push_back(l);
            return true;
        }
        default:
            return false;
    }
}

// Linear part (3x3) of a node's rotate / scale lines, or false if other linear lines exist.
static bool linearPart(const Node &node, Matrix4 &linear, std::string &why)
{
    RayTracer::Transform t;
    for (const Line &l : node.prefix) {
        if (l.command != "transform" || l.args.empty())
            continue;
        const std::string &k = l.args[0];
        if (k == "shear" || k == "matrix") {
            why = "ligne « transform: " + k + " » : modifiez-la dans l'inspecteur";
            return false;
        }
        if (k == "rotate" || k == "scale") {
            std::string error;
            t.applyLine(l.args, error);
        }
    }
    linear = t.matrix(); // pivot at the origin and no translation: pure 3x3
    return true;
}

static bool splitRotationScale(const Matrix4 &l, Matrix4 &rotation, Vector3D &scale, std::string &why)
{
    Vector3D c[3];
    for (int j = 0; j < 3; ++j)
        c[j] = Vector3D(l.m[0][j], l.m[1][j], l.m[2][j]);
    double s[3] = {c[0].length(), c[1].length(), c[2].length()};
    for (int i = 0; i < 3; ++i)
        for (int j = i + 1; j < 3; ++j)
            if (std::abs(c[i].dot(c[j])) > 1e-6 * s[i] * s[j]) {
                why = "rotation et échelle non séparables (échelle appliquée après une rotation)";
                return false;
            }
    if (l.determinant3() < 0)
        s[0] = -s[0];
    rotation = Matrix4();
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            rotation.m[i][j] = l.m[i][j] / s[j];
    scale = Vector3D(s[0], s[1], s[2]);
    return true;
}

bool Editor::getRotationScale(const Document &doc, const NodePath &path, Matrix4 &rotation, Vector3D &scale,
    std::string &why)
{
    const Node *node = findNode(doc, path);
    if (!node)
        return false;
    if (node->readOnly) {
        why = "objet d'un fichier importé (lecture seule)";
        return false;
    }
    if (node->kind != NodeKind::Primitive && node->kind != NodeKind::Obj && node->kind != NodeKind::Group
        && node->kind != NodeKind::Include) {
        why = "pas de rotation pour ce type de ligne";
        return false;
    }
    // A sheared or non-uniformly scaled parent would turn rotations into shears.
    for (std::size_t depth = 1; depth < path.size(); ++depth) {
        const Node *a = findNode(doc, NodePath(path.begin(), path.begin() + static_cast<long>(depth)));
        Matrix4 lin;
        std::string w;
        Matrix4 r;
        Vector3D s;
        if (!a || !linearPart(*a, lin, w) || !splitRotationScale(lin, r, s, w)
            || std::abs(std::abs(s.x) - std::abs(s.y)) > 1e-9 || std::abs(std::abs(s.y) - std::abs(s.z)) > 1e-9) {
            why = "un groupe parent a un shear, une matrice ou une échelle non uniforme";
            return false;
        }
    }
    Matrix4 lin;
    return linearPart(*node, lin, why) && splitRotationScale(lin, rotation, scale, why);
}

Vector3D Editor::eulerFromRotation(const Matrix4 &r)
{
    const double toDeg = 180.0 / M_PI;
    double sy = std::clamp(-r.m[2][0], -1.0, 1.0);
    double rx, ry, rz;
    if (std::abs(sy) < 0.9999999) {
        ry = std::asin(sy);
        rx = std::atan2(r.m[2][1], r.m[2][2]);
        rz = std::atan2(r.m[1][0], r.m[0][0]);
    } else {
        // Gimbal lock (ry = +-90): the X and Z rotations are the same axis, put everything in X.
        ry = std::asin(sy);
        rz = 0.0;
        rx = std::atan2(-r.m[1][2], r.m[1][1]);
    }
    return Vector3D(rx * toDeg, ry * toDeg, rz * toDeg);
}

bool Editor::setRotationScale(Node &node, const Matrix4 &rotation, const Vector3D &scale)
{
    Matrix4 lin, r0;
    Vector3D s0;
    std::string why;
    if (!linearPart(node, lin, why) || !splitRotationScale(lin, r0, s0, why))
        return false;
    bool same = std::abs(s0.x - scale.x) < 1e-9 && std::abs(s0.y - scale.y) < 1e-9 && std::abs(s0.z - scale.z) < 1e-9;
    for (int i = 0; i < 3 && same; ++i)
        for (int j = 0; j < 3; ++j)
            same = same && std::abs(r0.m[i][j] - rotation.m[i][j]) < 1e-9;
    if (same)
        return false;

    std::vector<Line> replacement;
    if (std::abs(scale.x - 1) > 1e-9 || std::abs(scale.y - 1) > 1e-9 || std::abs(scale.z - 1) > 1e-9) {
        Line l;
        l.command = "transform";
        l.args = {"scale", formatNumber(scale.x), formatNumber(scale.y), formatNumber(scale.z)};
        replacement.push_back(l);
    }
    Vector3D e = eulerFromRotation(rotation);
    if (std::abs(e.x) > 1e-9 || std::abs(e.y) > 1e-9 || std::abs(e.z) > 1e-9) {
        Line l;
        l.command = "transform";
        l.args = {"rotate", formatNumber(e.x), formatNumber(e.y), formatNumber(e.z)};
        replacement.push_back(l);
    }
    std::vector<Line> prefix;
    bool inserted = false;
    for (Line &l : node.prefix) {
        bool linearLine = l.command == "transform" && !l.args.empty() && (l.args[0] == "rotate" || l.args[0] == "scale");
        if (!linearLine) {
            prefix.push_back(std::move(l));
            continue;
        }
        if (!inserted) {
            if (!replacement.empty())
                replacement.front().comments = l.comments; // keep the comment above
            prefix.insert(prefix.end(), replacement.begin(), replacement.end());
            inserted = true;
        }
    }
    if (!inserted) {
        // Before the "animate:" lines: the rest pose comes first, the animation moves it.
        auto at = std::find_if(prefix.begin(), prefix.end(), [](const Line &l) { return l.command == "animate"; });
        if (at != prefix.end() && !replacement.empty()) {
            replacement.front().comments = std::move(at->comments);
            at->comments.clear();
        }
        prefix.insert(at, replacement.begin(), replacement.end());
    }
    node.prefix = std::move(prefix);
    return true;
}
