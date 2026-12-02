#pragma once

#include "editor/sceneview.hpp"
#include <vector>

namespace Editor {
    // Visible volume of the camera (a truncated pyramid). Used to skip objects that are not
    // on screen: only the main view is culled, shadow / reflection passes see everything.
    struct Frustum {
        double eye[3], right[3], up[3], forward[3];
        double tanX = 1.0, tanY = 1.0;   // half-extent of the view at distance 1
        double nearZ = 0.05, farZ = 2000.0;
        // False only if the box is entirely outside one of the 6 planes.
        bool visible(const RayTracer::AABB &box) const;
    };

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

            Frustum frustum(double aspect, double nearZ = 0.05, double farZ = 2000.0) const;

            // Arguments of a "camera:" line reproducing this view (rotation rx = pitch, ry = yaw, rz = 0).
            std::vector<std::string> cameraArgs(int width, int height) const;
    };
}
