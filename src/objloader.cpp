#include "utility/objloader.hpp"
#include "primitives/triangle.hpp"
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <vector>

using namespace RayTracer;

static std::runtime_error objError(const std::string &path, int line, const std::string &msg)
{
    return std::runtime_error(path + ":" + std::to_string(line) + ": " + msg);
}

// "12", "12/3", "12//7", "12/3/7" or negative values -> 0-based vertex index
static std::size_t parseVertexRef(const std::string &token, std::size_t vertexCount,
    const std::string &path, int line)
{
    std::string first = token.substr(0, token.find('/'));
    long index = 0;
    std::size_t used = 0;
    try {
        index = std::stol(first, &used);
    } catch (const std::exception &) {
        used = 0;
    }
    if (used == 0 || used != first.size() || index == 0)
        throw objError(path, line, "invalid face vertex '" + token + "'");
    long resolved = index > 0 ? index - 1 : static_cast<long>(vertexCount) + index;
    if (resolved < 0 || resolved >= static_cast<long>(vertexCount))
        throw objError(path, line, "face vertex index out of range '" + token + "'");
    return static_cast<std::size_t>(resolved);
}

ObjMesh RayTracer::loadOBJMesh(const std::string &path, const Math::Point3D &position, double scale)
{
    std::ifstream file(path);
    if (!file.is_open())
        throw std::runtime_error("could not open OBJ file '" + path + "'");

    ObjMesh mesh;
    std::vector<Math::Point3D> &vertices = mesh.vertices;
    std::string line;
    int lineNum = 0;
    while (std::getline(file, line)) {
        ++lineNum;
        std::size_t hash = line.find('#');
        if (hash != std::string::npos)
            line.erase(hash);
        std::istringstream iss(line);
        std::string keyword;
        if (!(iss >> keyword))
            continue;
        if (keyword == "v") {
            double x, y, z;
            if (!(iss >> x >> y >> z))
                throw objError(path, lineNum, "invalid vertex");
            vertices.emplace_back(position.x + x * scale, position.y + y * scale, position.z + z * scale);
        } else if (keyword == "f") {
            std::vector<std::size_t> face;
            for (std::string tok; iss >> tok;)
                face.push_back(parseVertexRef(tok, vertices.size(), path, lineNum));
            if (face.size() < 3)
                throw objError(path, lineNum, "a face needs at least 3 vertices");
            mesh.faces.push_back(std::move(face));
        }
    }
    if (mesh.faces.empty())
        throw std::runtime_error("OBJ file '" + path + "' contains no face");
    return mesh;
}

std::vector<std::array<Math::Point3D, 3>> RayTracer::loadOBJTriangles(const std::string &path,
    const Math::Point3D &position, double scale)
{
    ObjMesh mesh = loadOBJMesh(path, position, scale);
    std::vector<std::array<Math::Point3D, 3>> triangles;
    for (const auto &face : mesh.faces) {
        for (std::size_t i = 1; i + 1 < face.size(); ++i) {
            const Math::Point3D &a = mesh.vertices[face[0]];
            const Math::Point3D &b = mesh.vertices[face[i]];
            const Math::Point3D &c = mesh.vertices[face[i + 1]];
            Math::Vector3D e1 = b - a;
            Math::Vector3D e2 = c - a;
            Math::Vector3D n(e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x);
            if (n.length() < 1e-14)
                continue; // degenerate triangle
            triangles.push_back({a, b, c});
        }
    }
    if (triangles.empty())
        throw std::runtime_error("OBJ file '" + path + "' contains no face");
    return triangles;
}

std::shared_ptr<Group> RayTracer::loadOBJ(const std::string &path, const Math::Point3D &position,
    double scale, const Math::Vector4D &color, bool useBVH)
{
    std::vector<std::shared_ptr<IPrimitive>> primitives;
    for (const auto &tri : loadOBJTriangles(path, position, scale))
        primitives.push_back(std::make_shared<Triangle>(tri[0], tri[1], tri[2], color));
    return std::make_shared<Group>(primitives, useBVH);
}
