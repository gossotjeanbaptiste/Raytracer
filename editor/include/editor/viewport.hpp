#pragma once

#include "editor/gl.hpp"
#include "editor/sceneview.hpp"
#include <set>
#include <string>
#include <vector>

namespace Editor {
    // Camera used by the viewport. Either the exact camera of the .cfg (including roll),
    // or an orbit camera driven by the mouse.
    class OrbitCamera {
        public:
            double target[3] = {0, 0, 0};
            double yaw = 0.0;      // radians, 0 = looking towards +Z
            double pitch = 0.0;    // radians, positive = looking down
            double distance = 5.0;
            double fov = 60.0;     // vertical, degrees

            // Starts from the scene camera; `focus` is the distance used as orbit centre.
            void setFromScene(const ViewCamera &cam, double focus);
            // Frames a bounding box (keeps the current direction).
            void frame(const RayTracer::AABB &box);
            void orbit(double dx, double dy);
            void pan(double dx, double dy);
            void zoom(double steps);

            // Eye position and orthonormal basis (right, up, forward).
            void basis(double eye[3], double right[3], double up[3], double forward[3]) const;

            bool exactScene = false;   // true while showing the .cfg camera untouched
            ViewCamera scene;          // copy of that camera (used when exactScene)
    };

    class Viewport {
        public:
            ~Viewport();
            bool init(std::string &error);
            void upload(const SceneView &view);
            // Draws inside the given rectangle (OpenGL pixels, origin bottom-left).
            void render(int x, int y, int width, int height, const OrbitCamera &camera,
                const std::set<const Node *> &selection) const;

        private:
            struct GpuItem {
                GLuint vao = 0, vbo = 0;
                GLsizei vertexCount = 0;
                GLuint lineVao = 0, lineVbo = 0;
                GLsizei lineCount = 0;
                const DrawItem *item = nullptr;
            };

            GLuint program = 0;
            GLuint boxVao = 0, boxVbo = 0;
            std::vector<GpuItem> gpuItems;
            const SceneView *view = nullptr;

            void release();
            void drawItem(const GpuItem &g, bool unlitLines) const;
    };
}
