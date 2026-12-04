#pragma once

#include "../utility/camera.hpp"
#include "../utility/rendersettings.hpp"
#include "../utility/scene.hpp"
#include <functional>
#include <string>
#include <vector>

namespace RayTracer {
    // Raytracing on the graphics card: the scene is flattened (gpu/gpuscene.hpp) and rendered by
    // an OpenGL 4.3 compute shader (gpu/shader.cpp) that mirrors the CPU code, in single precision.
    //
    // The OpenGL context is off-screen (gpu/glcompute.hpp) and lives on a thread of its own, made
    // the first time a GPU render is asked: any thread can call render(), the calls are serialized.
    // Each frame is cut into short dispatches (~30 ms), so the driver watchdog never resets the GPU.
    //
    // Nothing here is mandatory: without a graphics card (or OpenGL 4.3, or with a scene part the
    // GPU does not know), render() returns false and the caller renders on the CPU.
    // RAYTRACER_GPU=0 in the environment disables the GPU; RAYTRACER_GPU_DEBUG=1 prints the time of
    // each dispatch and of each frame (encoding, rendering) on stderr.
    namespace Gpu {
        // Called after each dispatch with the fraction of the image done (0..1); false cancels.
        using Progress = std::function<bool(double)>;

        // Whether a graphics card can be used; checked once (the first call creates the context).
        bool available(std::string *reason = nullptr);
        // Name of the graphics card ("" if none)
        std::string deviceName();

        // The whole image, top row first (same layout as renderMultithreaded).
        // False + `error` if the frame could not be rendered on the GPU ("cancelled" if `progress`
        // returned false).
        bool render(const Scene &scene, const Camera &camera, const RenderSettings &settings,
            std::vector<Math::Vector3D> &pixels, std::string &error, const Progress &progress = nullptr);

        // GLSL source of the raytracer (gpu/shader.cpp)
        std::string shaderSource();
    }
}
