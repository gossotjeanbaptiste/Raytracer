#pragma once

#include "editor/document.hpp"
#include "editor/editing.hpp"
#include "primitives/iprimitive.hpp"
#include "utility/objloader.hpp"
#include <array>
#include <map>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// Converts a scene document into what the OpenGL viewport draws:
// triangles already placed in world space (same transforms and pivots as the raytracer),
// colour / material data and the scene lights. No OpenGL here, so it can be tested anywhere.
namespace Editor {
    // Vertex layout: world position (3), world normal (3), material-space position (3),
    // material-space normal (3). "Material space" = coordinates seen by the raytracer's
    // MaterialPrimitive, so procedural / image textures land exactly where the CPU puts them.
    constexpr int VERTEX_FLOATS = 12;

    struct DrawItem {
        NodePath path;                  // node it comes from (selection, picking)
        int part = 0;                   // several items per node (wireframe colour bands): index
        std::vector<float> triangles;   // VERTEX_FLOATS per vertex, 3 vertices per triangle
        std::vector<float> lines;       // x y z per vertex, 2 vertices per segment
        float color[4] = {0.8f, 0.8f, 0.8f, 1.0f};
        float specular = 0.0f;
        float shininess = 32.0f;
        float reflection = 0.0f;
        bool emissive = false;          // "material: emissive": the colour as is, no lighting
        // Textures (same parameters as the raytracer's materials)
        enum Texture { None = 0, Chessboard = 1, Perlin = 2, Image = 3 } texture = None;
        float colorB[3] = {0, 0, 0};
        float textureScale = 1.0f;      // chessboard cell size / perlin scale
        std::string imagePath;          // resolved path of the image texture
        std::string normalMapPath;      // resolved path of the normal map
        float normalStrength = 1.0f;
        int mapping = 0;                // 0 planar, 1 spherical, 2 cylindrical
        float uvScale = 1.0f;
        float pivot[3] = {0, 0, 0};     // material owner pivot (material space)
        float materialToWorldNormal[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}; // row major 3x3
        RayTracer::AABB bounds;         // world-space bounding box
        bool unbounded = false;         // planes, infinite cylinders / cones
        // Planes reflect with a true mirror image (quality mode)
        bool planar = false;
        float planePoint[3] = {0, 0, 0};
        float planeNormal[3] = {0, 1, 0};

        // Animation. `triangles` stay in the rest pose (t = 0, "animate:" lines at rest); the
        // movement at the current time is `model` (rest world -> current world, row major),
        // applied by the GPU. `bounds`, `planePoint` and `planeNormal` are the current ones,
        // the rest values are kept to recompute them at another time.
        float model[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        float modelNormal[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}; // inverse transpose of the linear part
        bool moving = false;            // model != identity
        bool morphing = false;          // "animate: morph" / "flow": the triangles themselves depend on the time
        RayTracer::AABB restBounds;
        float restPlanePoint[3] = {0, 0, 0};
        float restPlaneNormal[3] = {0, 1, 0};
    };

    struct ViewLight {
        enum Type { Ambient, Directional, Point } type = Ambient;
        float vector[3] = {0, 0, 0};    // direction the light travels, or position
        float color[3] = {0, 0, 0};     // colour * intensity, 0..1 per channel
        NodePath path;
    };

    struct ViewCamera {
        bool valid = false;
        double position[3] = {0, 0, -5};
        double right[3] = {1, 0, 0};
        double up[3] = {0, 1, 0};
        double forward[3] = {0, 0, 1};
        double fov = 60.0;              // vertical, degrees
        int width = 1920;
        int height = 1080;
    };

    struct SceneView {
        std::vector<DrawItem> items;
        std::vector<ViewLight> lights;
        float background[3] = {0, 0, 0};
        ViewCamera camera;
        RayTracer::AABB bounds;         // bounded objects only
        std::size_t triangleCount = 0;
        std::vector<std::string> warnings;
    };

    // Meshes that are slow to build (files, fractals), kept between rebuilds so that dragging
    // a slider does not reload a .obj or re-mesh a fractal at every frame.
    struct MeshCache {
        std::map<std::string, std::vector<std::array<Math::Point3D, 3>>> objFiles;
        std::map<std::string, RayTracer::ObjMesh> objMeshes;       // wireframes: vertices and faces
        std::map<std::string, std::vector<float>> implicitMeshes; // local position + normal (6 floats)
        std::map<std::string, std::array<float, 3>> imageColors;
        void clear() { objFiles.clear(); objMeshes.clear(); implicitMeshes.clear(); imageColors.clear(); }
    };

    // `time`: the "animate:" lines are evaluated at this time (seconds), like the raytracer with
    // RenderSettings::time. `preview`: coarser fractal meshes (while an animation plays, a
    // deforming Mandelbulb is re-meshed at every frame).
    // `onlyMorphing`: only the items whose triangles depend on the time (used to re-mesh them in
    // the background while the rest of the scene just moves with `animateSceneView`).
    SceneView buildSceneView(const Document &doc, MeshCache &cache, double time = 0.0, bool preview = false,
        bool onlyMorphing = false);

    // Moves the items of a view to `time` without rebuilding them (rigid animations only):
    // fills `model`, `moving`, the current bounds / planes and the view bounds. Cheap: only
    // matrices, no triangles. Returns true if something moves.
    bool animateSceneView(const Document &doc, SceneView &view, double time);

    // Animation settings of a document ("animation: DURATION FPS", defaults otherwise).
    struct AnimationInfo {
        bool animated = false;  // at least one "animate:" line
        bool morphs = false;    // at least one "animate: morph" / "flow" line (geometry re-built over time)
        double duration = 4.0;
        double fps = 30.0;
        bool defined = false;   // the scene has an "animation:" line
    };
    AnimationInfo animationInfo(const Document &doc);

    // Closest object hit by a world-space ray (viewport picking).
    std::optional<NodePath> pick(const SceneView &view, const double origin[3], const double direction[3]);

    // Mesh of an implicit surface f(p) = 0 inside a box (surface nets). Exposed for the tests.
    std::vector<float> surfaceNets(const std::function<double(const Math::Vector3D &)> &f,
        const Math::Vector3D &min, const Math::Vector3D &max, int resolution);
}
