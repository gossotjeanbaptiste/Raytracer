#pragma once

#include "editor/document.hpp"
#include "primitives/iprimitive.hpp"
#include <string>
#include <vector>

// Converts a scene document into what the OpenGL viewport draws:
// triangles already placed in world space (same transforms and pivots as the raytracer),
// a flat colour per object and the scene lights. No OpenGL here, so it can be tested anywhere.
namespace Editor {
    struct DrawItem {
        const Node *node = nullptr;     // node it comes from (for selection)
        std::vector<float> triangles;   // x y z nx ny nz per vertex, 3 vertices per triangle
        std::vector<float> lines;       // x y z per vertex, 2 vertices per segment (proxy boxes)
        float color[4] = {0.8f, 0.8f, 0.8f, 1.0f};
        float specular = 0.0f;
        float shininess = 32.0f;
        RayTracer::AABB bounds;         // world-space bounding box
        bool proxy = false;             // shown as a box (fractals / implicit surfaces without mesh)
    };

    struct ViewLight {
        enum Type { Ambient, Directional, Point } type = Ambient;
        float vector[3] = {0, 0, 0};    // direction the light travels, or position
        float color[3] = {0, 0, 0};     // colour * intensity, 0..1 per channel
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
        RayTracer::AABB bounds;
        std::size_t triangleCount = 0;
        std::vector<std::string> warnings;
    };

    SceneView buildSceneView(const Document &doc);
}
