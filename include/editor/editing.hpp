#pragma once

#include "editor/document.hpp"
#include "utility/math/matrix4.hpp"
#include <string>
#include <vector>

// Everything that modifies a Document, without any UI: the editor window and the tests
// both go through these functions.
namespace Editor {
    // A node is identified by its indices from the root (stable across copies of the
    // document, unlike pointers): {3} = 4th root node, {3, 0} = its first child.
    using NodePath = std::vector<int>;

    Node *findNode(Document &doc, const NodePath &path);
    const Node *findNode(const Document &doc, const NodePath &path);
    bool isPrefix(const NodePath &prefix, const NodePath &path);
    // True if the node or one of its ancestors comes from an included file.
    bool isReadOnly(const Document &doc, const NodePath &path);

    // ---------- Numbers ----------
    // "%.6g" without useless zeros ("0.3", "12", "-1.25"), never "-0".
    std::string formatNumber(double value);
    // Writes a number into a line; returns false (and keeps the original text) if unchanged.
    bool setArgNumber(Line &line, std::size_t index, double value);

    // ---------- Inspector schema ----------
    struct Field {
        enum Kind { Vec3, Color, Scalar, Integer } kind = Scalar;
        std::string label;      // French label shown in the inspector
        std::size_t first = 0;  // index of the first value in the line's numbers
        bool optional = false;  // written in [brackets] in the usage (alpha, camera rotation, group pivot)
        double speed = 0.01;    // drag speed
        double min = -1e9, max = 1e9;
    };
    // Usage string of a node ("x y z radius r g b [alpha]"), from the factories or built in.
    std::string usageOf(const Node &node);
    // Index of the first number in the head line (1 for obj:, whose first argument is the path).
    std::size_t numberOffset(const Node &node);
    std::vector<Field> fieldsFromUsage(const std::string &usage);

    // ---------- Creating / removing nodes ----------
    std::vector<std::string> primitiveTypes();
    std::vector<std::string> lightTypes();
    // A new node with sensible default values, placed at `at` when it has a position.
    Node makeNode(const std::string &type, const Math::Point3D &at, const std::string &sourceFile);
    // Inserts after `after` (same parent) or at the end of the scene if `after` is empty.
    NodePath insertNode(Document &doc, const NodePath &after, Node node);
    NodePath duplicateNode(Document &doc, const NodePath &path);
    // Sets the duration (seconds) and fps of the animation: the scene's "animation:" line, added
    // after the camera when there is none. True if the text changed.
    bool setAnimationTiming(Document &doc, double duration, double fps);
    bool removeNode(Document &doc, const NodePath &path);

    // Default arguments of a new "transform:" / "material:" line of the given kind.
    std::vector<std::string> defaultPrefixArgs(const std::string &command, const std::string &kind);

    // ---------- Geometry (same rules as the raytracer) ----------
    // Point around which the node's rotations / scales happen (factory pivot, obj position, group pivot).
    bool nodePivot(const Node &node, Math::Point3D &pivot);
    // Matrix of the node's own "transform:" lines, plus its "animate:" lines evaluated at `time`
    // (identity if none). At time 0 the animations are at rest: the gizmo and every edit work
    // on that rest pose, so an edit never bakes the animation into the transform lines.
    Math::Matrix4 nodeMatrix(const Node &node, double time = 0.0);
    // True if the node or one of its children has "animate:" lines.
    bool isAnimated(const Node &node);
    bool isAnimated(const Document &doc);
    // "animate: morph" arguments suited to the node (Mandelbulb: power, others: their size).
    std::vector<std::string> defaultMorphArgs(const Node &node);
    // Product of the rest-pose matrices of all the ancestors (identity for a root node).
    Math::Matrix4 parentMatrix(const Document &doc, const NodePath &path);

    // Moves a node by `worldDelta` (world units). Returns false if the node cannot move.
    bool translateNode(Document &doc, const NodePath &path, const Math::Vector3D &worldDelta);

    // Rotation (3x3, row major in a Matrix4) and per-axis scale of a node, if its transform
    // lines can be written as "scale" then "rotate". `why` explains a refusal.
    bool getRotationScale(const Document &doc, const NodePath &path, Math::Matrix4 &rotation,
        Math::Vector3D &scale, std::string &why);
    // Rewrites the node's rotate / scale lines as "transform: scale" + "transform: rotate".
    // Translations and line order of other kinds are kept. Returns false if nothing changed.
    bool setRotationScale(Node &node, const Math::Matrix4 &rotation, const Math::Vector3D &scale);

    // Euler angles (degrees) in the engine's order: R = Rz * Ry * Rx.
    Math::Vector3D eulerFromRotation(const Math::Matrix4 &rotation);
}
