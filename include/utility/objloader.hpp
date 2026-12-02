#pragma once

#include "../primitives/group.hpp"
#include <array>
#include <memory>
#include <vector>
#include <string>

namespace RayTracer {
    // Loads a Wavefront .obj mesh as a Group of triangles (stored in a BVH).
    // Supported: "v" and "f" lines, faces written v, v/vt, v//vn or v/vt/vn, negative
    // (relative) indices, polygons with more than 3 vertices (fan triangulation).
    // Every other directive (vt, vn, o, g, s, usemtl, mtllib...) is ignored.
    // Vertices are transformed as: position + vertex * scale.
    // Throws std::runtime_error with "file:line: message" on error.
    // Vertices (already placed) and polygons (0-based vertex indices) of a file, as written.
    struct ObjMesh {
        std::vector<Math::Point3D> vertices;
        std::vector<std::vector<std::size_t>> faces;
    };
    ObjMesh loadOBJMesh(const std::string &path, const Math::Point3D &position, double scale);

    std::shared_ptr<Group> loadOBJ(const std::string &path, const Math::Point3D &position,
        double scale, const Math::Vector4D &color, bool useBVH = true);

    // Same parsing, but returns the raw triangles (used by the editor viewport).
    std::vector<std::array<Math::Point3D, 3>> loadOBJTriangles(const std::string &path,
        const Math::Point3D &position, double scale);
}
