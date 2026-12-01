#pragma once

#include "editor/sceneview.hpp"
#include <vector>

namespace Editor {
    // Viewport camera: either the exact camera of the .cfg (including roll), or an orbit
    // camera driven by the mouse. No OpenGL here (tested without a window).
    class OrbitCamera {
        public:
            double target[3] = {0, 0, 0};
            double yaw = 0.0;      // radians, 0 = looking towards +Z
            double pitch = 0.0;    // radians, positive = looking down
            double distance = 5.0;
            double fov = 60.0;     // vertical, degrees

            bool exactScene = false;   // true while showing the .cfg camera untouched
            ViewCamera scene;          // copy of that camera (used when exactScene)

            // Starts from the scene camera; `focus` is the distance used as orbit centre.
            void setFromScene(const ViewCamera &cam, double focus);
            // Frames a bounding box (keeps the current direction).
            void frame(const RayTracer::AABB &box);
            void orbit(double dx, double dy);
            void pan(double dx, double dy);
            void zoom(double steps);

            // Eye position and orthonormal basis (right, up, forward).
            void basis(double eye[3], double right[3], double up[3], double forward[3]) const;
            // Ray through a point of the view (ndcX, ndcY in [-1, 1], +Y up) for picking.
            void ray(double ndcX, double ndcY, double aspect, double origin[3], double direction[3]) const;

            // Arguments of a "camera:" line reproducing this view (rotation rx = pitch, ry = yaw, rz = 0).
            std::vector<std::string> cameraArgs(int width, int height) const;
    };
}
