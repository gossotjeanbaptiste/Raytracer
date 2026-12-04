#pragma once

#include "group.hpp"
#include "../utility/objloader.hpp"
#include <memory>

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

    // A tube stored ring by ring (each quad joins two neighbour vertices of a ring to the same two
    // of the next ring, like scenes/assets/torus_knot.obj) gets rings around the tube and rails
    // along it, and can have waves and flow: the vertices slide towards the next rings
    // (interpolated) and each ring keeps its colour, so the waves travel with them.
    // The loop is seamless when the distance travelled is a whole number of waves.
    // Any other mesh gets one wire per face edge (no waves, no flow).
    // Throws std::runtime_error if the style cannot be applied to the mesh.
    WireCage wireframeCage(const ObjMesh &mesh, const WireframeStyle &style);

    // Without wireframe: the faces of a tube mesh (two triangles per quad), slid by the flow and
    // coloured by the waves like the cage. Throws std::runtime_error if the mesh is not a tube.
    struct TubeTriangle {
        Math::Point3D a;
        Math::Point3D b;
        Math::Point3D c;
        Math::Vector4D color;
        double wave = 0.0;
    };
    std::vector<TubeTriangle> tubeSurface(const ObjMesh &mesh, const WireframeStyle &style);
    std::shared_ptr<Group> buildTubeSurface(const ObjMesh &mesh, const WireframeStyle &style, bool useBVH);

    // The cage as primitives: thin cylinders for the wires, small spheres at the joints, in a BVH.
    std::shared_ptr<Group> buildWireframe(const ObjMesh &mesh, const WireframeStyle &style, bool useBVH);
}
