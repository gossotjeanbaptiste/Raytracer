#pragma once

#include "group.hpp"
#include "../utility/objloader.hpp"
#include <memory>

namespace RayTracer {
    // How the edges of an .obj mesh are turned into wires ("material: wireframe", "material: wave",
    // "animate: flow" before an "obj:" line).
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

    // A cage of thin cylinders along the edges, with a small sphere at each vertex, in a BVH.
    //
    // A tube stored ring by ring (each quad joins two neighbour vertices of a ring to the same two
    // of the next ring, like scenes/assets/torus_knot.obj) gets rings around the tube and rails
    // along it, and can have waves and flow: the vertices slide towards the next rings
    // (interpolated) and the colours, taken at the same shifted position, travel with them.
    // The loop is seamless when the distance travelled is a whole number of waves.
    // Any other mesh gets one wire per face edge (no waves, no flow).
    // Throws std::runtime_error if the style cannot be applied to the mesh.
    std::shared_ptr<Group> buildWireframe(const ObjMesh &mesh, const WireframeStyle &style, bool useBVH);
}
