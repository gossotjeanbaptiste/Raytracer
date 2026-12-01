#pragma once

#include <string>
#include <utility>
#include <vector>

namespace RayTracer {
    struct RenderSettings {
        int width = 1920;
        int height = 1080;
        int samplesPerAxis = 1;        // "antialiasing: N" -> N*N regular samples per pixel
        bool adaptive = false;         // "antialiasing: adaptive DEPTH THRESHOLD"
        int adaptiveDepth = 0;         // maximum number of subdivisions of a pixel
        double adaptiveThreshold = 0;  // colour difference (0..255) that triggers a subdivision
        bool useBVH = true;            // space partitioning (disable with RAYTRACER_NO_BVH=1)

        // Clustering: "cluster: HOST PORT" lines (ignored when running as a worker)
        std::vector<std::pair<std::string, int>> workers;
        bool ignoreCluster = false;

        // Animation: "animate:" lines are evaluated at `time` (seconds). "animation: DURATION FPS"
        // gives the length of the loop and the frame rate used by "--frames" and the editor.
        double time = 0.0;
        double animationDuration = 4.0;
        double animationFps = 30.0;
        bool animationDefined = false;

        // The editor can open scene pieces made for "include:" (no camera).
        bool requireCamera = true;
    };
}
