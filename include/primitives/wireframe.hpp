#pragma once

#include "group.hpp"
#include "../utility/objloader.hpp"
#include <memory>
#include <string>
#include <vector>

namespace RayTracer {
    // How an .obj mesh is turned into wires ("material: wireframe") and how its colours move
    // ("material: wave", "animate: flow" before an "obj:" line; also without wireframe, see tubeSurface).
    struct WireframeStyle {
        double radius = 0.01;           // wire radius, same units as the mesh vertices
        int ringStep = 1;               // tube meshes: one ring out of N is kept
        Math::Vector4D color;           // wire colour (between the waves)
        int waves = 0;                  // > 0: waves of waveColor along the tube
        Math::Vector3D waveColor;
        double waveSharpness = 1.0;     // narrower crests when larger
        bool flowing = false;           // an "animate: flow" line is given
        double flow = 0.0;              // distance travelled along the tube, in degrees (360 = whole tube)
    };

    // Geometry of the cage: wires along the edges and a joint at each vertex. `wave` is the
    // position in the colour wave (0 = object colour, 1 = crest), used by the editor preview.
    struct WireCage {
        struct Wire {
            Math::Point3D a;
            Math::Point3D b;
            Math::Vector4D color;
            double wave = 0.0;
        };
        struct Joint {
            Math::Point3D position;
            Math::Vector4D color;
            double wave = 0.0;
        };
        std::vector<Wire> wires;
        std::vector<Joint> joints;
    };

    // Wave value (0 = object colour, 1 = crest) at position u along the shape (0..1 = once around),
    // and the colour between the object colour and the wave colour
    double waveValue(const WireframeStyle &style, double u);
    Math::Vector4D waveColor(const WireframeStyle &style, double wave);

    // A tube described ring by ring: rings x sides vertices, ring after ring. The section of a ring
    // is a loop (a tube) or a segment (a strip); a twisted tube joins its last ring to the first one
    // reversed across (the Möbius strip).
    struct TubeMesh {
        std::vector<Math::Point3D> vertices;
        std::size_t sides = 0;
        bool closedAround = true;
        bool twisted = false;
        std::size_t rings() const { return sides > 0 ? vertices.size() / sides : 0; }
    };

    // An .obj mesh as a tube: each quad joins two neighbour vertices of a ring to the same two of
    // the next ring, the last ring to the first (like scenes/assets/torus_knot.obj). False otherwise.
    bool objTube(const ObjMesh &mesh, TubeMesh &tube);
    // The torus and the Möbius strip as tubes, from the values of their scene line (the ones that
    // can flow along themselves). `forWires`: fewer rings and sides, for a readable cage.
    bool primitiveHasTube(const std::string &type);
    bool primitiveTube(const std::string &type, const std::vector<double> &values, bool forWires, TubeMesh &tube);

    // A tube gets rings around it and rails along it, and can have waves and flow: the vertices
    // slide towards the next rings (interpolated) and each ring keeps its colour, so the waves
    // travel with them. The loop is seamless when the distance travelled is a whole
    // number of waves. Any other .obj mesh gets one wire per face edge (no waves, no flow).
    // Throws std::runtime_error if the style cannot be applied to the mesh.
    WireCage wireframeCage(const ObjMesh &mesh, const WireframeStyle &style);
    WireCage wireframeCage(const TubeMesh &tube, const WireframeStyle &style);

    // Without wireframe: the faces of a tube (two triangles per quad), slid by the flow and
    // coloured by the waves like the cage. Throws std::runtime_error if the .obj is not a tube.
    struct TubeTriangle {
        Math::Point3D a;
        Math::Point3D b;
        Math::Point3D c;
        Math::Vector4D color;
        double wave = 0.0;
    };
    std::vector<TubeTriangle> tubeSurface(const ObjMesh &mesh, const WireframeStyle &style);
    std::vector<TubeTriangle> tubeSurface(const TubeMesh &tube, const WireframeStyle &style);
    std::shared_ptr<Group> buildTubeSurface(const std::vector<TubeTriangle> &triangles, bool useBVH);

    // The cage as primitives: thin cylinders for the wires, small spheres at the joints, in a BVH.
    std::shared_ptr<Group> buildWireframe(const WireCage &cage, double radius, bool useBVH);
}
